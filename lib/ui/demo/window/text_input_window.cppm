export module tk.ui.demo.window.text_input_window;

import tk.base;
import tk.ui;
import tk.ui.demo.window.base;
import tk.ui.demo.window.common;

using namespace tk;

export class TextInputWindow : public BaseWindow<TextInputWindow>
{
public:
  using BaseWindow<TextInputWindow>::BaseWindow;

  void draw() noexcept;
};

export inline TextInputWindow text_input_window("Text input playground", float2{ 760, 594 }, {}, wnd_cfg);
