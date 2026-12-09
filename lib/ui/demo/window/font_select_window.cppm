export module tk.ui.demo.window.font_select_window;

import tk.base;
import tk.ui;
import tk.ui.demo.font;
import tk.ui.demo.window.base;
import tk.ui.demo.window.common;

using namespace tk;

export class FontSelectWindow : public BaseWindow<FontSelectWindow>
{
public:
  using BaseWindow<FontSelectWindow>::BaseWindow;

  void draw() noexcept;
};

export inline FontSelectWindow font_select_window("font select window", {}, {}, wnd_cfg);
