module;

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

module tk.ui;

import :text;
import :ui.text_input;
import tk.ui.input_system;
import tk.ui.text.engine;
import tk.ui.text.parse_result;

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
  if (!load_font("assets/font/NotoSansJP-Regular.ttf") ||
      !load_font("assets/font/NotoSansJP-Bold.ttf"))
  {
    check(false, "load test fonts");
    return false;
  }
  constexpr auto size = 18.f;
  auto config = TextConfig{};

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
  auto const wrap_selection = area_selection_rects(wrapped, { 0, boundary + 1 }, {}, { 0, 0, 200, wrapped.extent.y }, 6.f);
  check(wrap_selection.size() == 2 && wrap_selection.front().right == wrapped.rows[0].stops.back().x,
    "soft-wrapped selection has no newline marker");

  auto state = EditState{};
  state.current.value = "mmmm";
  state.current.caret = state.current.anchor = boundary;
  state.caret_row = 0;
  move_area_caret(state, { .key = Key::Right }, wrapped);
  check(state.current.caret == boundary && state.caret_row == 1, "right crosses the wrap before advancing the byte");
  move_area_caret(state, { .key = Key::Left }, wrapped);
  check(state.current.caret == boundary && state.caret_row == 0, "left reaches the preceding visual line end");
  move_area_caret(state, { .key = Key::Home }, wrapped);
  check(state.current.caret == 0, "Home uses the visual line");
  move_area_caret(state, { .key = Key::End }, wrapped);
  check(state.current.caret == boundary && state.caret_row == 0, "End uses the visual line");

  config.limit_len = 0.f;
  state = {};
  state.current.value = "aaaaaa\naa\naaaaaa";
  state.current.caret = state.current.anchor = 4;
  auto lines = make_area_layout(state.current.value, size, config, {});
  move_area_caret(state, { .key = Key::Down, .shift = true }, lines);
  check(state.current.caret == 9 && state.current.anchor == 4, "Shift+Down selects into a shorter line");
  move_area_caret(state, { .key = Key::Down, .shift = true }, lines);
  check(state.current.caret == 14 && state.current.anchor == 4, "vertical movement remembers the preferred column");

  state = {};
  state.current.value = "ab\ncd";
  state.current.styles.set({ 0, 5 }, FontStyle::bold);
  auto const original_styles = state.current.styles;
  state.current.anchor = 1;
  state.current.caret = 4;
  edit(state, { .key = Key::Return }, nullptr, true, 4);
  check(state.current.value == "a\nd" && state.current.caret == 2 && state.current.anchor == 2 &&
    state.current.styles.ranges().size() == 1 && state.current.styles.ranges()[0].end == 3, "Enter replaces a cross-line selection and updates styles");
  edit(state, { .key = Key::Z }, nullptr, true, 4);
  check(state.current.value == "ab\ncd" && state.current.styles == original_styles &&
    state.current.anchor == 1 && state.current.caret == 4, "undo restores selection, text and styles");
  edit(state, { .key = Key::Y }, nullptr, true, 4);
  check(state.current.value == "a\nd", "redo restores the newline edit");
  edit(state, { .key = Key::Backspace }, nullptr, true, 4);
  check(state.current.value == "ad", "Backspace joins hard lines");

  state = {};
  state.current.value = "hello   world";
  state.current.caret = state.current.anchor = 5;
  edit(state, { .key = Key::Right, .control = true }, nullptr, false, 4);
  check(state.current.caret == 13, "Ctrl+Right moves across whitespace and the next word");
  edit(state, { .key = Key::Left, .control = true }, nullptr, false, 4);
  check(state.current.caret == 8, "Ctrl+Left moves to the start of the word");
  edit(state, { .key = Key::Backspace, .control = true }, nullptr, false, 4);
  check(state.current.value == "world", "Ctrl+Backspace deletes the preceding space and word together");
  edit(state, { .key = Key::Z }, nullptr, false, 4);
  state.current.caret = state.current.anchor = 5;
  edit(state, { .key = Key::Delete, .control = true }, nullptr, false, 4);
  check(state.current.value == "helloworld" && state.current.caret == 5, "Ctrl+Delete stops after whitespace");
  edit(state, { .key = Key::Delete, .control = true }, nullptr, false, 4);
  check(state.current.value == "hello", "Ctrl+Delete removes the remaining word from inside it");
  state.current.value = "a\n  b";
  state.current.caret = state.current.anchor = 1;
  edit(state, { .key = Key::Delete, .control = true }, nullptr, true, 4);
  check(state.current.value == "ab", "Ctrl+Delete removes multiline whitespace without deleting the next word");

  auto unicode = make_area_layout("é\n日本", size, config, {});
  check(unicode.rows.size() == 2 && unicode.rows[0].stops.size() == 2 && unicode.rows[0].stops.back().byte == 3 &&
    unicode.rows[1].stops.back().byte == 10, "UTF-8 caret stops preserve combining clusters and Japanese byte offsets");
  check(normalize_pasted_text("a\r\nb\rc\nd\t", true, 4) == "a\nb\nc\nd    " &&
    normalize_pasted_text("a\r\nb\rc\nd\t", false, 2) == "a b c d  " &&
    normalize_pasted_text("a\tb", false, 0) == "ab", "paste normalizes line endings and expands tabs");

  auto& input = g_input_sys;
  auto const window = GetDesktopWindow();
  input.text_focus_window = window;
  input.record_text_input_command(window, Key::Return, false, false);
  input.record_typed_character(window, L'\r');
  check(input.text_events.size() == 1 && input.text_events.front().key == Key::Return, "Enter queues exactly one edit event");
  state = {};
  for (auto event : input.text_events)
    edit(state, event, window, true, 4);
  check(state.current.value == "\n" && state.current.caret == 1, "queued Enter creates one newline and advances the caret");
  input.ime_composing = true;
  input.record_text_input_command(window, Key::Return, false, false);
  check(input.text_events.size() == 1, "IME composition consumes Enter");
  input.ime_composing = false;
  input.update();
  input.record_text_input_command(window, Key::Tab, false, false);
  input.record_typed_character(window, L'\t');
  check(input.text_events.size() == 1 && input.text_events.front().key == Key::Tab, "Tab queues exactly one edit event");
  state = {};
  state.current.value = "ab";
  state.current.caret = 1;
  for (auto event : input.text_events)
    edit(state, event, window, false, 0);
  check(state.current.value == "ab" && state.current.anchor == 0, "disabled Tab leaves the selection intact");
  for (auto event : input.text_events)
    edit(state, event, window, false, 2);
  check(state.current.value == "  b" && state.current.caret == 2, "Tab replaces the selection with the configured spaces");
  edit(state, { .key = Key::Z }, nullptr, false, 2);
  check(state.current.value == "ab" && state.current.caret == 1 && state.current.anchor == 0, "Tab expansion is undoable");
  input.blur_text_input();
  input.update();
  return passed;
}

}
