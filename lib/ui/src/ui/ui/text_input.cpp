module;

#include <windows.h>
#include <icu.h>
#include <wordbreak.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <span>

module tk.ui;

import :text;
import :ui.util;
import tk.base;
import tk.error_handling;
import tk.flag;
import tk.log;
import tk.rect;
import tk.renderer;
import tk.string_id;
import tk.ui.context;
import tk.ui.input_system;
import tk.ui.text.config;
import tk.ui.text.engine;
import tk.ui.text.grapheme_iterator;
import tk.ui.text.parse_result;
import tk.unicode;

namespace tk::ui {
namespace {

struct EditState
{
  // TODO: Store edit deltas (position, removed and inserted text, and caret/selection state).
  // Group consecutive typing into one undo step and cap history by memory usage.
  struct Snapshot
  {
    std::string     value;
    uint            caret{};
    uint            anchor{};
    TextStyleRanges styles;
  };

  Snapshot             current;
  std::deque<Snapshot> undo;
  std::deque<Snapshot> redo;
  float                scroll{};
  bool                 dragging{};

  auto grapheme_offsets() noexcept -> std::vector<uint> const&
  {
    if (_grapheme_offsets.empty())
      _grapheme_offsets = get_grapheme_offsets(current.value);
    return _grapheme_offsets;
  }

  auto word_offsets() noexcept -> std::vector<uint> const&;

  void replace(uint first, uint last, std::string_view replacement)
  {
    if (first == last && replacement.empty()) return;
    save(undo);
    redo.clear();
    current.value.replace(first, last - first, replacement);
    invalidate_offsets();
    current.caret = current.anchor = first + static_cast<uint>(replacement.size());
    if (!current.styles.ranges().empty())
      replace_styles(first, last, current.caret);
  }

  void restore(bool forward)
  {
    auto& source = forward ? redo : undo;
    if (source.empty()) return;
    save(forward ? undo : redo);
    current = std::move(source.back());
    source.pop_back();
    invalidate_offsets();
  }

  void set_styles(TextStyleRanges const& styles)
  {
    save(undo);
    redo.clear();
    current.styles = styles;
  }

private:
  std::vector<uint> _grapheme_offsets;
  std::vector<uint> _word_offsets;

  void replace_styles(uint first, uint last, uint inserted_end)
  {
    auto        styles  = std::vector<TextStyleRange>{};
    auto const& offsets = grapheme_offsets();
    auto append = [&](size_t begin, size_t end, FontStyle style)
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
    for (auto const& range : current.styles.ranges())
    {
      if (range.begin >= first) break;
      append(range.begin, std::min<size_t>(range.end, first), range.style);
      if (range.end >= first) inherited = range.style;
    }
    if (inherited) append(first, inserted_end, *inherited);
    for (auto const& range : current.styles.ranges())
      if (range.end > last)
        append(inserted_end + (std::max<size_t>(range.begin, last) - last),
          inserted_end + (range.end - last), range.style);
    current.styles = TextStyleRanges{ std::move(styles) };
  }

  void invalidate_offsets() noexcept
  {
    _grapheme_offsets.clear();
    _word_offsets.clear();
  }

  void save(std::deque<Snapshot>& history)
  {
    if (history.size() == 64) history.pop_front();
    history.push_back(current);
  }
};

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

auto EditState::word_offsets() noexcept -> std::vector<uint> const&
{
  if (_word_offsets.empty())
    _word_offsets = get_word_offsets(current.value, grapheme_offsets());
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

void warn_clipboard_error(std::string_view operation, std::string_view function, DWORD code) noexcept
{
  if (code == ERROR_SUCCESS)
  {
    warn("Clipboard {} failed in {}. Windows did not provide an error code.", operation, function);
    return;
  }
  auto const error = std::error_code{ static_cast<int>(code), std::system_category() };
  warn("Clipboard {} failed in {} (Win32 {}): {}", operation, function, code, error.message());
}

auto copy_text(HWND window, std::string_view selected) -> bool
{
  auto const wide  = to_wstring(selected);
  auto const bytes = (wide.size() + 1) * sizeof(wchar_t);
  if (!OpenClipboard(window))
  {
    warn_clipboard_error("copy", "OpenClipboard", GetLastError());
    return false;
  }

  auto copied = false;
  if (auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes))
  {
    if (auto buffer = GlobalLock(memory))
    {
      std::memcpy(buffer, wide.c_str(), bytes);
      GlobalUnlock(memory);
      if (!EmptyClipboard())
        warn_clipboard_error("copy", "EmptyClipboard", GetLastError());
      else if (!SetClipboardData(CF_UNICODETEXT, memory))
        warn_clipboard_error("copy", "SetClipboardData", GetLastError());
      else
        copied = true;
    }
    else
      warn_clipboard_error("copy", "GlobalLock", GetLastError());

    if (!copied) GlobalFree(memory);
  }
  else
    warn_clipboard_error("copy", "GlobalAlloc", GetLastError());

  if (!CloseClipboard()) warn_clipboard_error("copy", "CloseClipboard", GetLastError());
  return copied;
}

auto read_clipboard_text(HGLOBAL memory) -> std::string
{
  auto const size = GlobalSize(memory);
  if (size == 0)
  {
    warn_clipboard_error("paste", "GlobalSize", GetLastError());
    return {};
  }

  auto const buffer = static_cast<wchar_t const*>(GlobalLock(memory));
  if (!buffer)
  {
    warn_clipboard_error("paste", "GlobalLock", GetLastError());
    return {};
  }

  auto value = std::string{};
  auto const limit = buffer + size / sizeof(wchar_t);
  auto const end   = std::find(buffer, limit, L'\0');
  if (end == limit)
    warn("Clipboard paste failed. Unicode text is missing its terminator.");
  else if (!std::in_range<int>(end - buffer))
    warn("Clipboard paste failed. Unicode text is too large to convert.");
  else if (end != buffer)
  {
    auto const count = static_cast<int>(end - buffer);
    auto const bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, count, nullptr, 0, nullptr, nullptr);
    if (bytes == 0)
      warn_clipboard_error("paste", "WideCharToMultiByte", GetLastError());
    else
    {
      value.resize(bytes);
      if (!WideCharToMultiByte(CP_UTF8, 0, buffer, count, value.data(), bytes, nullptr, nullptr))
      {
        warn_clipboard_error("paste", "WideCharToMultiByte", GetLastError());
        value.clear();
      }
    }
  }
  GlobalUnlock(memory);
  return value;
}

auto paste_text(HWND window) -> std::string
{
  if (!OpenClipboard(window))
  {
    warn_clipboard_error("paste", "OpenClipboard", GetLastError());
    return {};
  }

  auto value = std::string{};
  if (IsClipboardFormatAvailable(CF_UNICODETEXT))
  {
    if (auto memory = GetClipboardData(CF_UNICODETEXT))
      value = read_clipboard_text(memory);
    else
      warn_clipboard_error("paste", "GetClipboardData", GetLastError());
  }
  if (!CloseClipboard()) warn_clipboard_error("paste", "CloseClipboard", GetLastError());

  auto single_line = std::string{};
  for (auto i = 0u; i < value.size();)
  {
    auto const cp = next_codepoint(value, i);
    i += cp.size;
    if (cp.codepoint == '\r' && i < value.size() && value[i] == '\n') continue;
    if (cp.codepoint == '\r' || cp.codepoint == '\n' || cp.codepoint == '\t' ||
        cp.codepoint == 0x2028 || cp.codepoint == 0x2029)
      single_line.push_back(' ');
    else if (cp.codepoint >= 0x20 && (cp.codepoint < 0x7f || cp.codepoint > 0x9f))
      append_codepoint(single_line, cp.codepoint);
  }
  return single_line;
}

void edit(EditState& state, InputSystem::TextEvent event, HWND window)
{
  auto& [value, caret, anchor, _] = state.current;
  auto const& offsets = state.grapheme_offsets();
  auto const  at      = std::lower_bound(offsets.begin(), offsets.end(), caret);
  caret  = *at;
  anchor = *std::lower_bound(offsets.begin(), offsets.end(), anchor);
  auto const first = std::min(caret, anchor);
  auto const last  = std::max(caret, anchor);
  auto const prev  = at == offsets.begin() ? caret : at[-1];
  auto const next  = at + 1 == offsets.end() ? caret : at[1];
  auto adjacent_stop = [&](bool forward)
  {
    if (event.control) return word_target(value, state.word_offsets(), caret, forward);
    return forward ? next : prev;
  };
  auto move = [&](uint position)
  {
    caret = position;
    if (!event.shift) anchor = caret;
  };

  // process the typed character
  if (event.codepoint)
  {
    auto inserted = std::string{};
    append_codepoint(inserted, event.codepoint);
    state.replace(first, last, inserted);
    return;
  }

  // process edit commands
  switch (event.key)
  {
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
    state.replace(first != last ? first : adjacent_stop(false), last, {});
    break;
  case Key::Delete:
    state.replace(first, first != last ? last : adjacent_stop(true), {});
    break;
  case Key::A:
    anchor = 0;
    caret  = offsets.back();
    break;
  case Key::C:
  case Key::X:
    if (first == last) break;
    if (copy_text(window, std::string_view{ value }.substr(first, last - first)) && event.key == Key::X)
      state.replace(first, last, {});
    break;
  case Key::V:
    if (auto pasted = paste_text(window); !pasted.empty()) state.replace(first, last, pasted);
    break;
  case Key::Z:
    state.restore(event.shift);
    break;
  case Key::Y:
    state.restore(true);
    break;
  default:
    break;
  }
}

auto caret_positions(std::string const& value, std::vector<uint> const& offsets, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept
{
  auto positions = std::vector<float>(offsets.size());

  if (value.empty()) return positions;

  auto const  scale  = size / FT_Pixel_Size;
  auto const  handle = g_text_engine.parse(value, cfg.family, cfg.style, cfg.direction, cfg.tracking / scale, 0, cfg.language, styles);
  auto const& result = g_text_engine.get_parse_result(handle);
  auto        pen    = result.layout_offset.x * scale;

  positions.front() = pen;

  auto stop = size_t{};
  for (auto i = size_t{}; i < result.clusters.size();)
  {
    auto end = i + 1;
    while (end < result.clusters.size() && result.clusters[end] == result.clusters[i]) ++end;
    auto const start_x = pen;
    for (; i < end; ++i) pen += result.advances[i].x * scale;

    auto const byte_end = end < result.clusters.size() ? result.clusters[end] : offsets.back();
    auto last = stop;
    while (last + 1 < offsets.size() && offsets[last + 1] <= byte_end) ++last;
    // A shaped ligature can span more than one editable grapheme.
    for (auto j = stop + 1; j <= last; ++j)
      positions[j] = std::lerp(start_x, pen, static_cast<float>(j - stop) / (last - stop));
    stop = last;
  }
  std::fill(positions.begin() + stop + 1, positions.end(), pen);
  return positions;
}

auto ime_client_point(HWND window, float2 pos) noexcept -> int2
{
  // Widget hit testing excludes the shadow. IMM expects HWND client coordinates.
  auto const screen = g_ctx.widget_to_client(pos) + g_ctx.window()->pos();
  auto point = POINT{ static_cast<LONG>(screen.x), static_cast<LONG>(screen.y) };
  ScreenToClient(window, &point);
  return { point.x, point.y };
}

}

auto text_input(float2 pos, float2 extent, float size, Color color, std::string& value, TextConfig const& cfg,
  std::optional<std::reference_wrapper<TextStyleRanges>> style_ranges) noexcept -> TextInputResult
{
  err_if(extent.x <= 0 || extent.y <= 0 || size <= 0, "invalid extent or size of text_input()");

  auto& input = g_input_sys;

  // get base information
  auto const hit     = g_ctx.register_widget({ pos, pos + extent });
  auto const window  = g_ctx.window();
  auto const handle  = window->handle();
  auto const id      = g_ctx.get_id(StringID{ reinterpret_cast<uint64>(&value) });
  auto const hovered = g_ctx.can_hover_current_window() && !hit.empty() && hit.contains(g_ctx.cursor_pos_on_window());

  if (handle && !hit.empty()) window->add_text_cursor_area(hit);

  // get focuse information
  // focused is keyboard focuse
  auto focused = handle && input.text_focus_window == handle && input.text_focus_id == id;
  auto const click_pos = float2{ input.text_click_pos };
  auto const clicked   = handle && input.text_click_window == handle && GetFocus() == handle &&
    !hit.empty() && hit.contains(click_pos) && !window->is_moving_or_resizing();

  // Clear text focus on an outside click or when the window loses keyboard focus.
  if (focused && ((input.text_click_window && !clicked) || GetFocus() != handle))
  {
    input.blur_text_input();
    focused = false;
  }

  // focuse on current text input
  static auto state        = EditState{};
  static auto state_window = HWND{};
  static auto state_id     = size_t{};

  auto styles = style_ranges ? style_ranges->get().ranges() : std::span<TextStyleRange const>{};

  auto const same_value          = state_window == handle && state_id == id && state.current.value == value;
  auto const styles_changed      = style_ranges && same_value && state.current.styles != style_ranges->get();
  auto const activated           = clicked && !focused;
  auto const restoring_selection = styles_changed && !focused && !input.text_focus_window && state.current.caret != state.current.anchor && GetFocus() == handle;
  if (styles_changed)
    state.set_styles(style_ranges->get());
  if (activated || restoring_selection)
  {
    input.blur_text_input();
    input.text_focus_window = handle;
    input.text_focus_id     = id;
    if (activated && !styles_changed) state = {};
    state.dragging          = false;
    state_window            = handle;
    state_id                = id;
    focused                 = true;
  }

  auto const pad      = std::min(5.f, extent.x / 4.f);
  auto const top      = pos.y + std::max(0.f, (extent.y - size) / 2.f);
  auto const bottom   = std::min(pos.y + extent.y, top + size);
  auto const left     = pos.x + pad;
  auto const width    = extent.x - 2 * pad;
  auto       scroll   = 0.f;
  auto       caret_x  = 0.f;
  auto       anchor_x = 0.f;
  auto       changed  = styles_changed;
  auto       format   = cfg;

  // use same text config for text input
  format.direction       = TextDirection::horizontal;
  format.limit_len       = 0;
  format.pos_as_baseline = false;

  if (focused)
  {
    input.text_focus_seen = true;

    // update to current string content
    if (state.current.value != value || !std::ranges::equal(state.current.styles.ranges(), styles))
    {
      state               = {};
      // TODO: is this worse if string too big?
      // let make text_input can multiple lines text input
      // impl a text edit feature, this will have huge content for a file content to edit
      state.current.value = value;
      if (style_ranges) state.current.styles = style_ranges->get();
      state.current.caret = state.current.anchor = static_cast<uint>(value.size());
    }

    auto positions = std::vector<float>{};
    // cursor click or drug select text
    auto const mouse = input[Key::Mouse_Left_Button];
    if (clicked || (state.dragging && mouse.contains(KeyState::down)))
    {
      auto const& offsets = state.grapheme_offsets();
      positions = caret_positions(value, offsets, size, format, styles);
      auto const  point     = g_ctx.client_to_widget(clicked ? click_pos : g_ctx.cursor_pos_on_window());
      auto const  x         = point.x - left + state.scroll;
      auto nearest = std::min_element(positions.begin(), positions.end(), [=](float a, float b)
      {
        return std::abs(x - a) < std::abs(x - b);
      });
      state.current.caret = offsets[nearest - positions.begin()];
      if (clicked && GetKeyState(VK_SHIFT) >= 0) state.current.anchor = state.current.caret;
    }
    state.dragging = (clicked || state.dragging) && mouse.contains(KeyState::down);

    // process keyboard response
    if (!restoring_selection && input.text_event_window == handle)
      for (auto i = activated ? input.text_click_event_offset : size_t{}; i < input.text_events.size(); ++i)
      {
        auto const event = input.text_events[i];
        if (event.key == Key::Return || event.key == Key::Escape)
        {
          input.blur_text_input();
          focused = false;
          break;
        }
        edit(state, event, handle);
      }

    // replace text content if changed
    if (state.current.value != value)
    {
      value   = state.current.value;
      changed = true;
    }
    if (style_ranges && style_ranges->get() != state.current.styles)
    {
      style_ranges->get() = state.current.styles;
      styles              = style_ranges->get().ranges();
      changed             = true;
    }

    // calculate draw position information
    if (focused)
    {
      auto const& offsets       = state.grapheme_offsets();
      auto const  visible_width = std::max(0.f, width - 1.f);
      if (positions.empty() || changed) positions = caret_positions(value, offsets, size, format, styles);
      caret_x      = positions[std::lower_bound(offsets.begin(), offsets.end(), state.current.caret) - offsets.begin()];
      anchor_x     = positions[std::lower_bound(offsets.begin(), offsets.end(), state.current.anchor) - offsets.begin()];
      scroll       = std::clamp(state.scroll, std::max(0.f, caret_x - visible_width), std::max(0.f, caret_x));
      scroll       = std::min(scroll, std::max(0.f, positions.back() - visible_width));
      state.scroll = scroll;
    }
  }

  auto const text_x = left - scroll;
  if (value.empty())
    g_ctx.frame_data()->clear_text_fallback(id);
  else if (color.a)
  {
    auto text_pos = float2{ text_x, top };
    util::adjust_pos(text_pos);
    auto const dpi       = window->scale();
    auto const scale     = size / FT_Pixel_Size;
    auto const literal   = StringLiteral{ value };
    auto const tracking  = format.tracking / scale;
    auto const text_id   = get_text_id(literal, format.family, format.style, format.direction, tracking, 0, format.language, styles);
    auto const handle    = g_text_engine.parse(literal, format.family, format.style, format.direction, tracking, 0, format.language, styles);
    auto const clip_rect = util::to_render_rect({ left, pos.y }, { width, extent.y });
    g_ctx.frame_data()->add_text(handle, text_pos, scale * dpi, color, format.outer_color, format.outline_width * dpi,
      false, FrameData::TextFallback{ id, text_id, scroll * dpi }, clip_rect);
  }

  auto result = TextInputResult{ .is_actived = focused, .is_hovered = hovered, .changed = changed };
  if (state_window == handle && state_id == id && state.current.value == value && state.current.caret != state.current.anchor)
  {
    auto const& offsets = state.grapheme_offsets();
    auto const  first   = *std::lower_bound(offsets.begin(), offsets.end(), std::min(state.current.caret, state.current.anchor));
    auto const  last    = *std::lower_bound(offsets.begin(), offsets.end(), std::max(state.current.caret, state.current.anchor));
    if (first != last) result.selection_bytes = uint2{ first, last };
  }
  if (focused)
  {
    auto const x         = text_x + caret_x;
    auto const clip      = Rect{ left, top, left + width, bottom };
    auto const caret     = intersect(clip, { x, top, x + 1.f, bottom });
    auto const anchor    = text_x + anchor_x;
    auto const selection = intersect(clip, { std::min(x, anchor), top, std::max(x, anchor), bottom });
    if (!caret.empty())     result.caret     = caret;
    if (!selection.empty()) result.selection = selection;
    input.update_ime_position(ime_client_point(handle, { x, top }), ime_client_point(handle, { x, bottom }));
  }
  return result;
}

}
