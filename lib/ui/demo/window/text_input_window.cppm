module;

#include <vector>
#include <string>

export module tk.ui.demo.window.text_input_window;

import tk.base;
import tk.ui;
import tk.ui.demo.window.base;
import tk.ui.demo.window.common;
import tk.rect;

using namespace tk;

export class TextInputWindow : public BaseWindow<TextInputWindow>
{
public:
  using BaseWindow<TextInputWindow>::BaseWindow;

  void draw() noexcept;

private:
  bool                 _use_block_caret{};
  bool                 _use_blink_caret{};
  bool                 _use_wrap_text{};
  ui::FontStyle        _font_style{};
  std::vector<Rect>    _focus_retaining_areas;
  std::string          _single_str;
  std::string          _multi_str;
  ui::TextStyleRanges  _single_style_ranges;
  ui::TextStyleRanges  _multi_style_ranges;
  ui::TextStyleRanges* _selected_style_ranges{};
  uint2                _selected_bytes;
};

export inline TextInputWindow text_input_window("Text input playground", {}, {}, []
{
  auto cfg = wnd_cfg;
  cfg.auto_size_padding = { 24, 24 };
  return cfg;
}());
