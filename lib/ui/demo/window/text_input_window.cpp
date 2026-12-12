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
import tk.tuple;

using namespace tk;

auto ink_color     = ui::Color{ 0x182824ff };
auto green_color   = ui::Color{ 0x25705aff };
auto txt_cfg       = ui::TextConfig{ .family = "Source Code Pro" };
auto check_box_cfg = ui::CheckBoxConfig
{
  .thickness  = 2,
  .inset      = 2,
  .color      = green_color,
  .text_size  = 16,
  .text_color = ink_color,
};

void TextInputWindow::draw() noexcept
{
  ui::set_background(0xf5f8f7ff);
  ui::draw_on_title_bar([](float2) { ui::text("text input test", { 13, 7 }, 15.f, ink_color); });

  constexpr auto heading_gap  = 8.f;
  constexpr auto section_gap  = 20.f;
  constexpr auto checkbox_gap = 16.f;
  constexpr auto button_gap   = 8.f;
  constexpr auto button_pad   = float2{ 12, 6 };
  constexpr auto button_size  = 15.f;
  constexpr auto field_gap    = 16.f;
  constexpr auto single_size  = float2{ 688, 51 };
  constexpr auto multi_size   = float2{ 688, 141 };

  auto pos = float2{ 24, 24 };

  //
  // draw text properties selection part
  //
  pos.y += ui::text("Set text properties", pos, 16, ink_color, txt_cfg).extent.y + heading_gap;

  auto tmp_pos = pos;
  auto ext     = ui::check_box("Block caret", "Block caret", tmp_pos, _use_block_caret, check_box_cfg);
  tmp_pos.x   += ext.x + checkbox_gap;
  tmp_pos.x   += ui::check_box("Blink caret", "Blink caret", tmp_pos, _use_blink_caret, check_box_cfg).x + checkbox_gap;
  ui::check_box("Wrap text", "Wrap text", tmp_pos, _use_wrap_text, check_box_cfg);
  pos.y       += ext.y + section_gap;

  //
  // text font style change part
  //
  pos.y += ui::text("Set font style", pos, 16, ink_color, txt_cfg).extent.y + heading_gap;
  tmp_pos = pos;

  static constexpr auto button_texts = std::array<Tuple<StringID, std::string_view, ui::FontStyle>, 4>
  {
    {
      { "font style regular",     "regular",     ui::FontStyle::regular     },
      { "font style bold",        "bold",        ui::FontStyle::bold        },
      { "font style italic",      "italic",      ui::FontStyle::italic      },
      { "font style bold italic", "bold italic", ui::FontStyle::italic_bold },
    }
  };

  auto extent = float2{};
  for (auto const& txt : button_texts)
    extent = max(ui::text(txt.get<1>(), button_size).extent, extent);
  extent += button_pad * 2.f;

  _focus_retaining_areas.reserve(button_texts.size());
  for (auto const& txt : button_texts)
  {
    if (_focus_retaining_areas.size() != button_texts.size())
      _focus_retaining_areas.emplace_back(tmp_pos, tmp_pos + extent);
    // click button then change the selection text font style
    if (ui::button_text(txt.get<0>(), txt.get<1>(), tmp_pos, extent, button_size, ink_color, 0xe2ebe7ff, 0xd1dfd8ff, 0xc6d4ceff))
    {
      auto style = txt.get<2>();
      if (style == ui::FontStyle::regular)
        _selected_style_ranges->clear(_selected_bytes);
      else
        _selected_style_ranges->set(_selected_bytes, style);
    }
    tmp_pos.x += extent.x + button_gap;
  }
  pos.y += extent.y + section_gap;

  //
  // draw text input
  //
  auto txt_input_opt = ui::TextInputOptions
  {
    .padding = { 14, 10 },
    .caret   = ui::TextCaretConfig
    {
      .style = _use_block_caret ? ui::TextCaretStyle::block : ui::TextCaretStyle::line,
      .color = green_color,
      .blink = _use_blink_caret,
    },
    .caret_reserve         = {},
    .focus_retaining_areas = _focus_retaining_areas,
  };

  auto draw_txt_input_res = [](StringID border_id, float2 pos, float2 extent, ui::TextInputResult const& res)
  {
    if (res.selection)
      ui::rectangle(res.selection->left_top(), res.selection->right_bottom(), 0x91d2bb75);
    for (auto const& line : res.selection_lines)
      ui::rectangle(line.left_top(), line.right_bottom(), 0x91d2bb75);
    auto const focus        = static_cast<float>(ui::ping_pong(border_id, res.is_actived, 200'000));
    auto const border_color = ui::lerp(0xc6d4ceff, green_color, focus);
    ui::rectangle(pos, pos + extent, border_color, 1.f + focus, 6.f);
  };

  auto single_res = ui::text_input(pos, single_size, 20, ink_color, _single_str, txt_cfg, _single_style_ranges, txt_input_opt);
  draw_txt_input_res("single-line focus border", pos, single_size, single_res);
  pos.y += single_size.y + field_gap;

  auto multi_res = ui::text_area(pos, multi_size, 20, ink_color, _multi_str, txt_cfg, _multi_style_ranges, _use_wrap_text, txt_input_opt);
  draw_txt_input_res("multiline focus border", pos, multi_size, multi_res);

  if (multi_res.selection_bytes)
  {
    _selected_style_ranges = &_multi_style_ranges;
    _selected_bytes        = multi_res.selection_bytes.value();
  }
  else if (!multi_res.is_actived && single_res.selection_bytes)
  {
    _selected_style_ranges = &_single_style_ranges;
    _selected_bytes        = single_res.selection_bytes.value();
  }
}
