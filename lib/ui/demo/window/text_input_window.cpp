module;

#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

module tk.ui.demo.window.text_input_window;

import tk.base;
import tk.rect;
import tk.string_id;
import tk.ui;

using namespace tk;

namespace {

auto const Background = ui::Color{ 0xf5f8f7ff };
auto const Ink        = ui::Color{ 0x182824ff };
auto const Muted      = ui::Color{ 0x4b625aff };
auto const Green      = ui::Color{ 0x25705aff };
auto const Blue       = ui::Color{ 0x265cb3ff };
auto const Red        = ui::Color{ 0xb3413bff };
auto const Border     = ui::Color{ 0xc6d4ceff };
auto const White      = ui::Color{ 0xffffffff };
auto const Selection  = ui::Color{ 0x91d2bb75 };
constexpr float Left  = 36.f;
constexpr float Width = 688.f;

struct FormatSelection
{
  ui::TextStyleRanges* styles;
  uint2                bytes;
};

auto reserve_slider(StringID id, std::string_view label, float2 pos, float& value) -> uint
{
  static auto const config = ui::SliderConfig{
    .bar_color = Border,
    .bar_hover_color = 0xadbfb6ff,
    .progress_color = Green,
    .rounding = true,
    .draw_cfg = ui::SliderConfig::CircleKnob(4.f, 7.f, Green, 0x3d8d74ff),
  };
  ui::slider(id, pos.x, pos.y + 19.f, 316.f, 20.f, 0.f, 10.f, value, config);
  auto const count = static_cast<uint>(std::lround(value));
  auto const caption = std::format("{}   {}", label, count);
  ui::text(caption, pos, 15.f, Ink);
  return count;
}

void draw_field_border(float2 pos, float2 extent, ui::TextInputResult const& result)
{
  if (result.selection)
    ui::rectangle(result.selection->left_top(), result.selection->right_bottom(), Selection);
  for (auto const& line : result.selection_lines)
    ui::rectangle(line.left_top(), line.right_bottom(), Selection);
  ui::rectangle(pos, pos + extent, result.is_actived ? Green : Border, result.is_actived ? 2.f : 1.f, 6.f);
}

}

void TextInputWindow::draw() noexcept
{
  static auto const input_font = ui::TextConfig{ .family = "Source Code Pro" };
  static auto block = false;
  static auto blink = true;
  static auto wrap = false;
  static auto color = Green;
  static auto left_reserve = 0.f;
  static auto right_reserve = 0.f;
  static auto top_reserve = 0.f;
  static auto bottom_reserve = 0.f;
  static auto single = std::string{
    "The lantern went out at midnight. Follow the long line to see how the caret and its neighbors scroll into view."
  };
  static auto multi = std::string{
    "The first line is deliberately long. Use Right and Ctrl+Right to reveal text beyond the edge.\n"
    "The next line has room for a short note.\n"
    "Use Up and Down to reveal neighboring rows.\n"
    "Try Shift+Arrow or drag across a passage.\n"
    "Inline IME works here too. 中文 / 日本語\n"
    "The cursor scrolls with the selected shape.\n"
    "Select a different caret color above.\n"
    "The last row lets you test the bottom edge."
  };
  static auto single_styles = ui::TextStyleRanges{};
  static auto multi_styles  = ui::TextStyleRanges{};
  static auto selection     = std::optional<FormatSelection>{};
  static auto const checkbox = ui::CheckBoxConfig{
    .thickness = 2.f, .inset = 2.f, .color = Green,
    .text_size = 16.f, .text_color = Ink,
  };

  ui::set_background(Background);
  ui::draw_on_title_bar([](float2) { ui::text("TK UI", { 13, 7 }, 15.f, Ink); });
  ui::text("Text input playground", { Left, 23 }, 34.f, Ink);
  ui::text("Use arrow keys to see how much surrounding text stays visible.", { Left, 69 }, 17.f, Muted);
  ui::check_box("block", "Block caret", { Left, 106 }, block, checkbox);
  ui::check_box("blink", "Blink", { 183, 106 }, blink, checkbox);
  ui::check_box("wrap", "Wrap lines", { 275, 106 }, wrap, checkbox);
  ui::text("Caret color", { 439, 106 }, 16.f, Ink);
  auto swatch = [&](StringID id, float x, ui::Color tint)
  {
    auto const pos = float2{ x, 105 };
    auto const extent = float2{ 24, 20 };
    if (ui::button(id, pos.x, pos.y, extent.x, extent.y, tint, tint)) color = tint;
    if (color == tint) ui::rectangle(pos - float2{ 3 }, pos + extent + float2{ 3 }, Ink, 1.f);
  };
  swatch("green", 554.f, Green);
  swatch("blue", 592.f, Blue);
  swatch("red", 630.f, Red);

  auto const left = reserve_slider("left reserve", "Left characters", { Left, 146 }, left_reserve);
  auto const right = reserve_slider("right reserve", "Right characters", { 407, 146 }, right_reserve);
  auto const top = reserve_slider("top reserve", "Rows above", { Left, 195 }, top_reserve);
  auto const bottom = reserve_slider("bottom reserve", "Rows below", { 407, 195 }, bottom_reserve);

  ui::text("Selection style", { Left, 248 }, 16.f, Ink);
  auto const style_extent = float2{ 84, 28 };
  auto const style_areas  = std::array
  {
    Rect{ 160.f, 242.f, style_extent }, Rect{ 249.f, 242.f, style_extent },
    Rect{ 338.f, 242.f, style_extent }, Rect{ 427.f, 242.f, style_extent },
  };
  auto style_button = [&](StringID id, StringLiteral label, Rect area, ui::FontStyle style)
  {
    if (!ui::button_text(id, label, area.left_top(), style_extent, 15, Ink, 0xe2ebe7ff, 0xd1dfd8ff, Border) || !selection)
      return;

    if (style == ui::FontStyle::regular)
      selection->styles->clear(selection->bytes);
    else
      selection->styles->set(selection->bytes, style);
  };
  style_button("format regular",     "Regular",     style_areas[0], ui::FontStyle::regular);
  style_button("format bold",        "Bold",        style_areas[1], ui::FontStyle::bold);
  style_button("format italic",      "Italic",      style_areas[2], ui::FontStyle::italic);
  style_button("format bold italic", "Bold Italic", style_areas[3], ui::FontStyle::italic_bold);

  auto caret_color = color;
  if (block) caret_color.a *= .4f;
  auto const options = ui::TextInputOptions{
    .padding = { 12.f, 8.f },
    .caret = ui::TextCaretConfig{ .style = block ? ui::TextCaretStyle::block : ui::TextCaretStyle::line,
      .color = caret_color, .blink = blink },
    .caret_reserve = { .left = left, .right = right, .top = top, .bottom = bottom },
    .focus_retaining_areas = style_areas,
  };

  auto const single_pos = float2{ Left, 314 };
  auto const single_extent = float2{ Width, 47 };
  ui::text("Single line", { Left, 289 }, 17.f, Ink);
  ui::rectangle(single_pos, single_pos + single_extent, White, 0.f, 6.f);
  auto const single_result = ui::text_input(single_pos, single_extent, 20.f, Ink, single, input_font, single_styles, options);
  draw_field_border(single_pos, single_extent, single_result);

  auto const multi_pos = float2{ Left, 402 };
  auto const multi_extent = float2{ Width, 137 };
  ui::text("Multiline", { Left, 377 }, 17.f, Ink);
  ui::rectangle(multi_pos, multi_pos + multi_extent, White, 0.f, 6.f);
  auto const multi_result = ui::text_area(multi_pos, multi_extent, 20.f, Ink, multi, input_font, multi_styles, wrap, options);
  draw_field_border(multi_pos, multi_extent, multi_result);

  selection.reset();
  if (multi_result.selection_bytes)
    selection = FormatSelection{ &multi_styles, *multi_result.selection_bytes };
  else if (!multi_result.is_actived && single_result.selection_bytes)
    selection = FormatSelection{ &single_styles, *single_result.selection_bytes };
}
