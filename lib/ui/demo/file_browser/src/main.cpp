#include <print>

import tk.base;
import tk.ui;
import tk.ui.pen;

using namespace tk;

int main()
{
  auto is_closed = false;

  tk::init();

  while (!is_closed)
  {
    if (ui::begin("file browser", &is_closed, float2{ 900, 600 }))
    {
      ui::draw_on_title_bar([] (float2 extent) { ui::Pen{}.draw_on_titlebar("File Browser", extent, "file-browser.png"); });
    }
    ui::end();

    tk::update();
  }

  tk::destroy();
}
