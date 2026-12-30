#include <print>

import tk.base;
import tk.ui;
import tk.ui.pen;
import tk.performance_monitor;

using namespace tk;

int main()
{
  auto is_closed = false;
  auto frame_limit_enabled = true;
  auto precise_pacing = false;

  tk::init();

  perf::enable();

  while (!is_closed)
  {
    perf::show();

    if (ui::begin("file browser", &is_closed, float2{ 900, 600 }))
    {
      if (ui::get_key(ui::Key::F7).is_down())
      {
        precise_pacing = !precise_pacing;
        perf::set_precise_pacing(precise_pacing);
      }
      if (ui::get_key(ui::Key::F8).is_down())
      {
        frame_limit_enabled = !frame_limit_enabled;
        perf::set_frame_limit_enabled(frame_limit_enabled);
      }
      ui::draw_on_title_bar([] (float2 extent) { ui::Pen{}.draw_on_titlebar("File Browser", extent, "file-browser.png"); });
    }
    ui::end();

    tk::update();
  }

  tk::destroy();
}
