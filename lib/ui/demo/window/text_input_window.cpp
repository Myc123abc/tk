module;

#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>

module tk.ui.demo.window.text_input_window;

import tk.base;
import tk.rect;
import tk.string_id;
import tk.ui;
import tk.ui.pen;

using namespace tk;

auto ink_color     = ui::Color{ 0x182824ff };

void TextInputWindow::draw() noexcept
{
  ui::set_background(0xf5f8f7ff);
  ui::draw_on_title_bar([](float2) { ui::text("text input test", { 13, 7 }, 15.f, ink_color); });

  auto pen = ui::Pen{};

  //
  // draw text properties selection part
  //
  pen.draw_heading("Set text properties");
  pen.draw_on_sameline();
  pen.draw_check_box("Block caret", _use_block_caret)
     .draw_check_box("Blink caret", _use_blink_caret)
     .draw_check_box("Wrap text", _use_wrap_text);
  pen.draw_on_newline();
  pen.next_section();

  //
  // text font style change part
  //
  pen.draw_heading("Set font style");

  static constexpr auto button_texts = std::array<std::pair<StringLiteral, ui::FontStyle>, 4>
  {
    {
      { "regular",     ui::FontStyle::regular     },
      { "bold",        ui::FontStyle::bold        },
      { "italic",      ui::FontStyle::italic      },
      { "bold italic", ui::FontStyle::italic_bold },
    }
  };

  // click button then change the selection text font style
  _focus_retaining_areas.clear();
  _focus_retaining_areas.reserve(button_texts.size());
  pen.draw_on_sameline().set_button_extent(button_texts);
  for (auto const& [label, style] : button_texts)
  {
    if (pen.draw_button(label) && _selected_style_ranges)
      style == ui::FontStyle::regular
        ? _selected_style_ranges->clear(_selected_bytes)
        : _selected_style_ranges->set(_selected_bytes, style);
    _focus_retaining_areas.push_back(pen.last_button_rect());
  }
  pen.draw_on_newline();
  pen.next_section();

  //
  // draw text input
  //
  pen.set_text_caret(_use_block_caret ? ui::TextCaretStyle::block : ui::TextCaretStyle::line, _use_blink_caret)
     .set_text_wrap(_use_wrap_text)
     .retain_text_focus(_focus_retaining_areas);
  auto single_res = pen.draw_text_input(_single_str, _single_style_ranges);
  auto multi_res  = pen.draw_text_area(_multi_str, _multi_style_ranges);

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
