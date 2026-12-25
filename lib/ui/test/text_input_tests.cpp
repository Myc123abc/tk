module;

#include <windows.h>

#include <cmath>
#include <chrono>
#include <cstdio>
#include <deque>
#include <optional>
#include <string>
#include <vector>

module tk.ui;

import :text;
import :ui.text_input;
import tk.clock;
import tk.ui.input_system;
import tk.ui.text.engine;
import tk.ui.text.grapheme_iterator;
import tk.ui.text.parse_result;
import tk.unicode;

namespace tk::ui {

using namespace text_edit;

extern "C" bool tk_test_text_input() noexcept
{
  auto passed = true;
  auto check = [&](bool condition, char const* name)
  {
    if (!condition)
    {
      std::fprintf(stderr, "Text input test failed: %s\n", name);
      passed = false;
    }
  };
  check(caret_blink_visible(0, 500, false) && caret_blink_visible(499, 500, false) &&
    !caret_blink_visible(500, 500, false) && caret_blink_visible(1000, 500, false),
    "caret starts visible and alternates at the system blink interval");
  check(caret_blink_visible(500, 500, true) && caret_blink_visible(500, 0, false) &&
    caret_blink_visible(500, INFINITE, false), "caret stays visible during IME composition or when blinking is unavailable");
  if (!load_font("assets/font/NotoSansJP-Regular.ttf") ||
      !load_font("assets/font/NotoSansJP-Bold.ttf"))
  {
    check(false, "load test fonts");
    return false;
  }
  constexpr auto size = 18.f;
  auto config = TextConfig{};
  auto source_code_pro = load_font("assets/font/SourceCodePro-Regular.ttf");
  if (source_code_pro) config.family = source_code_pro->family;

  auto descenders = std::string{ "gyp" };
  auto input_line = make_input_line_layout(descenders, { 0, 1, 2, 3 }, size, config, {});
  auto area_line  = make_area_layout(descenders, size, config, {});
  check(input_line.height > size && input_line.height == area_line.rows.front().height,
    "single-line selection uses the font line height, including descenders");

  auto hard = make_area_layout("a\r\nb\n\n", size, config, {});
  check(hard.rows.size() == 4 && hard.paragraphs.size() == 4, "CRLF, blank line and trailing newline");
  if (hard.rows.size() != 4 || hard.paragraphs.size() != 4) return false;
  check(hard.rows[1].stops.front().byte == 3 && hard.rows.back().stops.front().byte == 6, "hard line byte offsets");
  check(g_text_engine.get_parse_result(hard.paragraphs.front().handle).clusters.size() == 1, "paragraph shaping stops at newline");
  check(g_text_engine.get_parse_result(hard.paragraphs[1].handle).clusters.size() == 1, "middle paragraph excludes following lines");
  check(hard.row_at(hard.rows[1].top + 1.f) == 1 && nearest_stop(hard.rows[1], 0.f).byte == 3, "mouse row and column mapping");
  auto const hard_selection = area_selection_rects(hard, { 1, 6 }, {}, { 0, 0, 200, hard.extent.y }, 6.f);
  check(hard_selection.size() == 3 && hard_selection.front().right - hard_selection.front().left == 6.f,
    "selection includes CRLF and the selected blank line");
  auto const visible_selection = area_selection_rects(hard, { 0, 6 }, { 0, -hard.rows[1].top },
    { 0, 0, 200, hard.rows[1].height }, 6.f);
  check(visible_selection.size() == 1 && visible_selection.front().top == 0.f, "selection clips to the scrolled viewport");

  auto unwrapped = make_area_layout("mmmm", size, config, {});
  check(unwrapped.rows.size() == 1 && unwrapped.rows[0].stops.size() == 5, "unwrapped paragraph caret stops");
  if (unwrapped.rows.size() != 1 || unwrapped.rows[0].stops.size() != 5) return false;
  config.limit_len = stop_x(unwrapped.rows[0], 2) + .1f;
  auto wrapped = make_area_layout("mmmm", size, config, {});
  check(wrapped.rows.size() == 2, "soft wrapping");
  if (wrapped.rows.size() != 2) return false;
  auto const boundary = wrapped.rows[1].stops.front().byte;
  check(boundary == wrapped.rows[0].stops.back().byte &&
    std::abs(stop_x(wrapped.rows[0], boundary) - stop_x(unwrapped.rows[0], boundary)) < .01f, "soft wrap preserves both caret locations");
  constexpr uint wrapped_offsets[] = { 0, 1, 2, 3, 4 };
  auto selected_at_wrap = block_caret_offset(wrapped_offsets, boundary, 0);
  check(wrapped.row_for(selected_at_wrap, {}) == 0 && selected_at_wrap + 1 == boundary,
    "a forward block selection ending at a soft wrap covers the previous row's last grapheme");
  auto const wrap_selection = area_selection_rects(wrapped, { 0, boundary + 1 }, {}, { 0, 0, 200, wrapped.extent.y }, 6.f);
  check(wrap_selection.size() == 2 && wrap_selection.front().right == wrapped.rows[0].stops.back().x,
    "soft-wrapped selection has no newline marker");
  auto underline = area_selection_rects(wrapped, { 0, boundary + 1 }, {},
    { 0, 0, 200, wrapped.rows[1].top + wrapped.rows[1].height - 2.f }, 6.f, 1.f);
  check(underline.size() == 1 && underline.front().bottom == wrapped.rows[0].height &&
    underline.front().top == underline.front().bottom - 1.f, "clipping hides the offscreen preedit underline without moving it");

  auto state = EditState{};
  auto value = std::string{};
  value = "mmmm";
  state.current.caret = state.current.anchor = boundary;
  state.caret_row = 0;
  move_area_caret(state, value, { .key = Key::Right }, wrapped);
  check(state.current.caret == boundary && state.caret_row == 1, "right crosses the wrap before advancing the byte");
  move_area_caret(state, value, { .key = Key::Left }, wrapped);
  check(state.current.caret == boundary && state.caret_row == 0, "left reaches the preceding visual line end");
  move_area_caret(state, value, { .key = Key::Home }, wrapped);
  check(state.current.caret == 0, "Home uses the visual line");
  move_area_caret(state, value, { .key = Key::End }, wrapped);
  check(state.current.caret == boundary && state.caret_row == 0, "End uses the visual line");

  config.limit_len = 0.f;
  state = {};
  value = "aaaaaa\naa\naaaaaa";
  state.current.caret = state.current.anchor = 4;
  auto lines = make_area_layout(value, size, config, {});
  move_area_caret(state, value, { .key = Key::Down, .shift = true }, lines);
  check(state.current.caret == 9 && state.current.anchor == 4, "Shift+Down selects into a shorter line");
  move_area_caret(state, value, { .key = Key::Down, .shift = true }, lines);
  check(state.current.caret == 14 && state.current.anchor == 4, "vertical movement remembers the preferred column");

  state = {};
  value = "ab\ncd";
  state.current.styles.set({ 0, 5 }, FontStyle::bold);
  auto const original_styles = state.current.styles;
  state.current.anchor = 1;
  state.current.caret = 4;
  edit(state, value, { .key = Key::Return }, nullptr, true, 4);
  check(value == "a\nd" && state.current.caret == 2 && state.current.anchor == 2 &&
    state.current.styles.ranges().size() == 1 && state.current.styles.ranges()[0].end == 3, "Enter replaces a cross-line selection and updates styles");
  edit(state, value, { .key = Key::Z }, nullptr, true, 4);
  check(value == "ab\ncd" && state.current.styles == original_styles &&
    state.current.anchor == 1 && state.current.caret == 4, "undo restores selection, text and styles");
  edit(state, value, { .key = Key::Y }, nullptr, true, 4);
  check(value == "a\nd", "redo restores the newline edit");
  edit(state, value, { .key = Key::Backspace }, nullptr, true, 4);
  check(value == "ad", "Backspace joins hard lines");

  state = {};
  value = "hello   world";
  state.current.caret = state.current.anchor = 5;
  edit(state, value, { .key = Key::Right, .control = true }, nullptr, false, 4);
  check(state.current.caret == 13, "Ctrl+Right moves across whitespace and the next word");
  edit(state, value, { .key = Key::Left, .control = true }, nullptr, false, 4);
  check(state.current.caret == 8, "Ctrl+Left moves to the start of the word");
  edit(state, value, { .key = Key::Backspace, .control = true }, nullptr, false, 4);
  check(value == "world", "Ctrl+Backspace deletes the preceding space and word together");
  edit(state, value, { .key = Key::Z }, nullptr, false, 4);
  state.current.caret = state.current.anchor = 5;
  edit(state, value, { .key = Key::Delete, .control = true }, nullptr, false, 4);
  check(value == "helloworld" && state.current.caret == 5, "Ctrl+Delete stops after whitespace");
  edit(state, value, { .key = Key::Delete, .control = true }, nullptr, false, 4);
  check(value == "hello", "Ctrl+Delete removes the remaining word from inside it");
  value = "a\n  b";
  state.current.caret = state.current.anchor = 1;
  edit(state, value, { .key = Key::Delete, .control = true }, nullptr, true, 4);
  check(value == "ab", "Ctrl+Delete removes multiline whitespace without deleting the next word");

  auto unicode = make_area_layout("é\n日本", size, config, {});
  check(unicode.rows.size() == 2 && unicode.rows[0].stops.size() == 2 && unicode.rows[0].stops.back().byte == 3 &&
    unicode.rows[1].stops.back().byte == 10, "UTF-8 caret stops preserve combining clusters and Japanese byte offsets");
  check(get_grapheme_offsets("A\r\né👩🏽‍💻🇯🇵क्षZ") == std::vector<uint>{ 0, 1, 3, 6, 21, 29, 38, 39 },
    "graphemes keep CRLF, combining marks, emoji, flags and Indic conjuncts together");
  check(get_grapheme_offsets("A\xf0\x9f") == std::vector<uint>{ 0, 1, 3 },
    "grapheme iteration consumes a truncated UTF-8 suffix");
  auto const replacement = next_codepoint("�", 0);
  auto const truncated = next_codepoint("\xf0\x9f", 0);
  check(replacement.valid && replacement.size == 3 && replacement.codepoint == 0xfffd &&
    !truncated.valid && truncated.size == 2 && truncated.codepoint == 0xfffd,
    "UTF-8 decoding distinguishes a literal replacement character from malformed input");
  auto block_line = make_input_line_layout("éW", { 0, 3, 4 }, size, config, {});
  auto const& positions = block_line.positions;
  constexpr uint block_offsets[] = { 0, 3, 4 };
  check(block_caret_offset(block_offsets, 3, 0) == 0 &&
    block_caret_offset(block_offsets, 0, 3) == 0 &&
    block_caret_offset(block_offsets, 4, 0) == 3 &&
    block_caret_offset(block_offsets, 3, 3) == 3,
    "the block covers the active selected grapheme in both directions and uses the insertion point without a selection");
  check(caret_cell_width(positions[0], positions[1], 9.f) == positions[1] - positions[0] &&
    caret_cell_width(positions[1], positions[2], 9.f) == positions[2] - positions[1] &&
    positions[1] > positions[0] && positions[2] > positions[1],
    "the block follows actual grapheme advances, including a combining sequence");
  check(caret_cell_width(positions.back(), positions.back(), 9.f) == 9.f &&
    caret_cell_width(0.f, 0.f, 9.f) == 9.f, "the block has a visible width at line ends and on empty lines");
  check(follow_caret_scroll(0.f, 100.f, { 96.f, 106.f }) == 6.f &&
    follow_caret_scroll(6.f, 100.f, { 120.f, 130.f }) == 30.f &&
    follow_caret_scroll(30.f, 100.f, { 24.f, 34.f }) == 24.f,
    "horizontal caret following reveals the full block after character and word moves in either direction");
  check(follow_caret_scroll(7.f, 100.f, { 20.f, 30.f }) == 7.f &&
    follow_caret_scroll(0.f, 4.f, { 10.f, 20.f }) == 10.f,
    "caret scrolling keeps a visible block still and prioritizes its leading edge in a narrow viewport");
  check(follow_caret_scroll(0.f, 100.f, { 96.f, 97.f }) == 0.f &&
    follow_caret_scroll(0.f, 100.f, { 96.f, 97.f }, { 0.f, 12.f }) == 9.f &&
    follow_caret_scroll(30.f, 100.f, { 24.f, 34.f }, { 8.f, 0.f }) == 16.f,
    "a line can stay at the edge, and reserves reveal context on either side");
  check(follow_caret_scroll(0.f, 40.f, { 30.f, 40.f }, { 0.f, 20.f }) == 20.f &&
    follow_caret_scroll(0.f, 10.f, { 0.f, 8.f }, { 0.f, 20.f }) == 0.f,
    "row context is revealed only when it fits beside the caret");
  check(normalize_pasted_text("a\r\nb\rc\nd\t", true, 4) == "a\nb\nc\nd    " &&
    normalize_pasted_text("a\r\nb\rc\nd\t", false, 2) == "a b c d  " &&
    normalize_pasted_text("a\tb", false, 0) == "ab" &&
    normalize_pasted_text("日\u0085👩🏽‍💻\u2028尾\xf0\x9f", true, 4) == "日👩🏽‍💻\n尾�",
    "paste normalizes line endings, expands tabs, filters controls and preserves printable Unicode");

  auto& input = g_input_sys;
  check(to_string(L"", 0).empty() && to_string(L"\u65e5\U00020bb7", 0) == "日𠮷",
    "IME conversion handles an empty caret prefix and a supplementary character");
  auto const window = GetDesktopWindow();
  input.text_focus_window = window;
  input.record_text_input_command(window, Key::Return, false, false);
  input.record_typed_character(window, L'\r');
  check(input.text_events.size() == 1 && input.text_events.front().key == Key::Return, "Enter queues exactly one edit event");
  state = {};
  value.clear();
  for (auto event : input.text_events)
    edit(state, value, event, window, true, 4);
  check(value == "\n" && state.current.caret == 1, "queued Enter creates one newline and advances the caret");
  input.ime_composing = true;
  input.record_text_input_command(window, Key::Return, false, false);
  check(input.text_events.size() == 1, "IME composition consumes Enter");
  input.ime_composing = false;
  input.update();
  state = {};
  value = "abc";
  state.current.caret = 2;
  state.current.anchor = 1;
  state.current.styles.set({ 0, 2 }, FontStyle::bold);
  edit(state, value, { .ime_commit = "日本𠮷" }, window, false, 4);
  check(value == "a日本𠮷c" && state.current.caret == 11 && state.current.anchor == 11,
    "an IME result replaces the selection as one UTF-8 edit");
  edit(state, value, { .key = Key::Z }, window, false, 4);
  check(value == "abc" && state.current.caret == 2 && state.current.anchor == 1 &&
    state.current.styles.ranges().size() == 1 &&
    state.current.styles.ranges().front().end == 2, "one undo restores the IME replacement and its selection and styling");
  edit(state, value, { .key = Key::Y }, window, false, 4);
  check(value == "a日本𠮷c", "one redo reapplies the full IME result");
  input.record_text_input_command(window, Key::Tab, false, false);
  input.record_typed_character(window, L'\t');
  check(input.text_events.size() == 1 && input.text_events.front().key == Key::Tab, "Tab queues exactly one edit event");
  state = {};
  value = "ab";
  state.current.caret = 1;
  for (auto event : input.text_events)
    edit(state, value, event, window, false, 0);
  check(value == "ab" && state.current.anchor == 0, "disabled Tab leaves the selection intact");
  for (auto event : input.text_events)
    edit(state, value, event, window, false, 2);
  check(value == "  b" && state.current.caret == 2, "Tab replaces the selection with the configured spaces");
  edit(state, value, { .key = Key::Z }, nullptr, false, 2);
  check(value == "ab" && state.current.caret == 1 && state.current.anchor == 0, "Tab expansion is undoable");
  state.current.styles.set({ 0, 1 }, FontStyle::bold);
  state.set_styles({});
  check(state.undo_text_bytes() == 0, "style-only edits store no text");
  state.restore(value, false);
  check(value == "ab" && state.current.styles.ranges().size() == 1, "style-only undo leaves the buffer intact");
  state.restore(value, true);
  check(value == "ab" && state.current.styles.ranges().empty(), "style-only redo leaves the buffer intact");
  input.blur_text_input();
  input.update();
  return passed;
}

extern "C" bool tk_benchmark_text_input() noexcept
{
  constexpr auto buffer_size = 4u * 1024u * 1024u;
  constexpr auto edits       = 128u;
  constexpr auto history_cap = 64u;
  auto snapshot_value        = std::string(buffer_size, 'a');
  auto snapshot_ms           = 0.0;
  auto snapshot_bytes        = size_t{};
  snapshot_value.reserve(buffer_size + edits);
  {
    auto history = std::deque<std::string>{};
    auto start   = Clock::now();
    for (auto i = 0u; i < edits; ++i)
    {
      if (history.size() == history_cap) history.pop_front();
      history.push_back(snapshot_value);
      snapshot_value.push_back('b');
    }
    snapshot_ms = Clock::elapsed(start);
    for (auto const& snapshot : history) snapshot_bytes += snapshot.size();
  }

  auto value = std::string(buffer_size, 'a');
  auto state = EditState{};
  value.reserve(buffer_size + edits);
  auto start = Clock::now();
  for (auto i = 0u; i < edits; ++i)
  {
    auto end = static_cast<uint>(value.size());
    state.replace(value, end, end, "b");
  }
  auto delta_ms    = Clock::elapsed(start);
  auto delta_bytes = state.undo_text_bytes();
  std::printf("4 MiB buffer, %u single-byte appends, %u undo entries\n", edits, history_cap);
  std::printf("Full snapshots: %.3f ms, %zu bytes of undo text\n", snapshot_ms, snapshot_bytes);
  std::printf("Edit deltas:    %.3f ms, %zu bytes of undo text\n", delta_ms, delta_bytes);

  if (value != snapshot_value || delta_bytes != history_cap) return false;
  for (auto i = 0u; i <= history_cap; ++i)
    state.restore(value, false);
  if (value.size() != buffer_size + edits - history_cap) return false;
  for (auto i = 0u; i < history_cap; ++i)
    state.restore(value, true);
  return value == snapshot_value;
}

}
