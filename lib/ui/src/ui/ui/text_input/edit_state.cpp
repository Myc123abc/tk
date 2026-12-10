module;

#include <windows.h>
#include <icu.h>
#include <wordbreak.h>

#include <algorithm>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module tk.ui;

import :text;
import :ui.text_input;
import tk.base;
import tk.log;
import tk.ui.input_system;
import tk.ui.text.grapheme_iterator;
import tk.unicode;

namespace tk::ui::text_edit {

EditState::EditState() = default;
EditState::~EditState() = default;
auto EditState::operator=(EditState&&) -> EditState& = default;

auto EditState::grapheme_offsets(std::string_view value) noexcept -> std::vector<uint> const&
{
  if (_grapheme_offsets.empty())
    _grapheme_offsets = get_grapheme_offsets(value);
  return _grapheme_offsets;
}

void EditState::replace(std::string& value, uint first, uint last, std::string_view replacement)
{
  if (first == last && replacement.empty()) return;
  auto delta = EditDelta{ first, value.substr(first, last - first), std::string{ replacement }, current };
  _redo.clear();
  value.replace(first, last - first, delta.inserted);
  ++text_revision;
  invalidate_offsets();
  current.caret = current.anchor = first + static_cast<uint>(replacement.size());
  if (!current.styles.ranges().empty())
    current.styles = styles_after_replace(current.styles, grapheme_offsets(value), first, last, current.caret);
  save(_undo, std::move(delta));
}

void EditState::restore(std::string& value, bool forward)
{
  auto& source = forward ? _redo : _undo;
  if (source.empty()) return;
  auto delta = std::move(source.back());
  source.pop_back();
  if (!delta.inserted.empty() || !delta.removed.empty())
  {
    value.replace(delta.first, delta.inserted.size(), delta.removed);
    ++text_revision;
    invalidate_offsets();
    std::swap(delta.inserted, delta.removed);
  }
  std::swap(current, delta.previous);
  save(forward ? _undo : _redo, std::move(delta));
}

void EditState::set_styles(TextStyleRanges const& styles)
{
  save(_undo, { .previous = current });
  _redo.clear();
  current.styles = styles;
}

auto EditState::undo_text_bytes() const noexcept -> size_t
{
  auto bytes = size_t{};
  for (auto const& delta : _undo)
    bytes += delta.removed.size() + delta.inserted.size();
  return bytes;
}

auto styles_after_replace(TextStyleRanges const& current, std::span<uint const> offsets, uint first, uint last, uint inserted_end) -> TextStyleRanges
{
  auto        styles  = std::vector<TextStyleRange>{};
  auto        append  = [&](size_t begin, size_t end, FontStyle style)
  {
    if (begin >= end) return;
    // If an edit joins graphemes, the style at the new cluster's first byte wins.
    begin = *std::lower_bound(offsets.begin(), offsets.end(), begin);
    end   = *std::lower_bound(offsets.begin(), offsets.end(), end);
    if (begin == end) return;
    if (!styles.empty() && styles.back().end == begin && styles.back().style == style)
      styles.back().end = end;
    else
      styles.push_back({ begin, end, style });
  };
  auto inherited = std::optional<FontStyle>{};
  for (auto const& range : current.ranges())
  {
    if (range.begin >= first) break;
    append(range.begin, std::min<size_t>(range.end, first), range.style);
    if (range.end >= first) inherited = range.style;
  }
  if (inherited) append(first, inserted_end, *inherited);
  for (auto const& range : current.ranges())
    if (range.end > last)
      append(inserted_end + (std::max<size_t>(range.begin, last) - last),
        inserted_end + (range.end - last), range.style);
  return TextStyleRanges{ std::move(styles) };
}

void EditState::invalidate_offsets() noexcept
{
  _grapheme_offsets.clear();
  _word_offsets.clear();
}

void EditState::save(std::deque<EditDelta>& history, EditDelta delta)
{
  if (history.size() == 64) history.pop_front();
  history.push_back(std::move(delta));
}

auto get_word_offsets(std::string_view value, std::span<uint const> offsets) -> std::vector<uint>
{
  if (value.empty()) return { 0 };

  static thread_local auto iterator = std::unique_ptr<UBreakIterator, decltype(&ubrk_close)>{ nullptr, &ubrk_close };
  auto status = U_ZERO_ERROR;
  if (!iterator) iterator.reset(ubrk_open(UBRK_WORD, "", nullptr, 0, &status));

  if (iterator)
  {
    UText source = UTEXT_INITIALIZER;
    auto text = std::unique_ptr<UText, decltype(&utext_close)>{
      utext_openUTF8(&source, value.data(), value.size(), &status), &utext_close };
    if (U_SUCCESS(status)) ubrk_setUText(iterator.get(), text.get(), &status);

    if (U_SUCCESS(status))
    {
      // ICU applies word dictionaries to Chinese and Japanese automatically.
      auto words = std::vector<uint>{ 0 };
      for (auto offset = ubrk_next(iterator.get()); offset != UBRK_DONE; offset = ubrk_next(iterator.get()))
        if (std::binary_search(offsets.begin(), offsets.end(), static_cast<uint>(offset)))
          words.push_back(offset);

      // ICU borrows the string bytes even after the temporary UText closes.
      // Detach before the editor can modify or destroy the string.
      static constexpr UChar empty_text[] = { 0 };
      status = U_ZERO_ERROR;
      ubrk_setText(iterator.get(), empty_text, 0, &status);
      if (U_FAILURE(status)) iterator.reset();
      return words;
    }
    iterator.reset();
  }

  static thread_local auto warned = false;
  if (!warned)
  {
    warn("ICU word segmentation failed ({}). Using libunibreak.", u_errorName(status));
    warned = true;
  }

  auto breaks = std::vector<char>(value.size());
  set_wordbreaks_utf8(reinterpret_cast<utf8_t const*>(value.data()), value.size(), nullptr, breaks.data());

  // Keep every word boundary on an editable grapheme boundary.
  auto words = std::vector<uint>{ 0 };
  for (auto stop : offsets)
    if (stop && (stop == offsets.back() || breaks[stop - 1] == WORDBREAK_BREAK))
      words.push_back(stop);

  return words;
}

auto EditState::word_offsets(std::string_view value) noexcept -> std::vector<uint> const&
{
  if (_word_offsets.empty())
    _word_offsets = get_word_offsets(value, grapheme_offsets(value));
  return _word_offsets;
}

auto word_target(std::string_view value, std::span<uint const> words, uint caret, bool forward) -> uint
{
  auto is_space = [&](uint start) { return u_isUWhiteSpace(next_codepoint(value, start).codepoint); };

  if (forward)
  {
    auto end = std::upper_bound(words.begin(), words.end(), caret);
    while (end != words.end() && is_space(end[-1])) ++end;
    return end == words.end() ? words.back() : *end;
  }

  auto start = std::lower_bound(words.begin(), words.end(), caret);
  while (start != words.begin())
    if (!is_space(*--start)) return *start;
  return 0;
}

void edit(EditState& state, std::string& value, InputSystem::TextEvent const& event, HWND window, bool multiline, uint tab_spaces)
{
  auto&       [caret, anchor, styles] = state.current;
  auto const& offsets                 = state.grapheme_offsets(value);
  auto        at                      = std::lower_bound(offsets.begin(), offsets.end(), caret);

  caret  = *at;
  anchor = *std::lower_bound(offsets.begin(), offsets.end(), anchor);

  auto first = std::min(caret, anchor);
  auto last  = std::max(caret, anchor);
  auto prev  = at == offsets.begin() ? caret : at[-1];
  auto next  = at + 1 == offsets.end() ? caret : at[1];

  auto adjacent_stop = [&](bool forward)
  {
    if (event.control) return word_target(value, state.word_offsets(value), caret, forward);
    return forward ? next : prev;
  };
  auto move = [&](uint position)
  {
    caret = position;
    if (!event.shift) anchor = caret;
  };

  if (!event.ime_commit.empty())
  {
    state.replace(value, first, last, event.ime_commit);
    return;
  }

  // process the typed character
  if (event.codepoint)
  {
    auto inserted = std::string{};
    append_codepoint(inserted, event.codepoint);
    state.replace(value, first, last, inserted);
    return;
  }

  // process edit commands
  switch (event.key)
  {
  case Key::Return:
    state.replace(value, first, last, "\n");
    break;
  case Key::Tab:
    if (tab_spaces && !event.control && !event.shift)
      state.replace(value, first, last, std::string(tab_spaces, ' '));
    break;
  case Key::Left:
    move(!event.control && !event.shift && first != last ? first : adjacent_stop(false));
    break;
  case Key::Right:
    move(!event.control && !event.shift && first != last ? last : adjacent_stop(true));
    break;
  case Key::Home:
    move(0);
    break;
  case Key::End:
    move(offsets.back());
    break;
  case Key::Backspace:
    state.replace(value, first != last ? first : adjacent_stop(false), last, {});
    break;
  case Key::Delete:
  {
    auto end = last;
    if (first == last)
    {
      end = next;
      if (event.control && at + 1 != offsets.end())
      {
        auto stop = at;
        while (stop + 1 != offsets.end() && u_isUWhiteSpace(next_codepoint(value, *stop).codepoint))
          ++stop;
        if (stop != at)
          end = *stop;
        else
        {
          auto const& words    = state.word_offsets(value);
          auto        boundary = std::upper_bound(words.begin(), words.end(), caret);
          end = boundary == words.end() ? offsets.back() : *boundary;
        }
      }
    }
    state.replace(value, first, end, {});
    break;
  }
  case Key::A:
    anchor = 0;
    caret  = offsets.back();
    break;
  case Key::C:
  case Key::X:
    if (first == last) break;
    if (copy_text(window, std::string_view{ value }.substr(first, last - first)) && event.key == Key::X)
      state.replace(value, first, last, {});
    break;
  case Key::V:
    if (auto pasted = paste_text(window, multiline, tab_spaces); !pasted.empty()) state.replace(value, first, last, pasted);
    break;
  case Key::Z:
    state.restore(value, event.shift);
    break;
  case Key::Y:
    state.restore(value, true);
    break;
  default:
    break;
  }
}

}
