module;

#include <format>
#include <string>

export module tk.ui.demo.window.test_window_1;

import tk.base;
import tk.clock;
import tk.ui;
import tk.performance_monitor;
import tk.ui.demo.window.base;
import tk.ui.demo.window.common;

using namespace tk;

export class TestWindow1 : public BaseWindow<TestWindow1>
{
public:
  using BaseWindow<TestWindow1>::BaseWindow;

  void draw() noexcept;

  void init() noexcept
  {
    fps.init(240);
    fps.start();
  }

  void calc_fps() noexcept
  {
    static auto acc_time = Microseconds{};
    acc_time += ui::delta_time();
    if (acc_time >= 1s)
    {
      fps_text = std::format("{:.0f}", fps.get());
      acc_time = {};
    }
    fps.update();
  }

private:
  void close_confirm_window() noexcept;

private:
  perf::FPS   fps;
  std::string fps_text;
  bool        is_confirm_window_closed{ true };
};

export inline TestWindow1 test_window_1("test window 1", {}, {}, wnd_cfg);
