module;

#include <format>

module tk.performance_monitor;

import :context;
import tk.ui;
import tk.ui.pen;
import tk.base;
import tk.clock;
import tk.window;
import tk.ui.color;

using namespace tk::ui;
using namespace tk::window;

namespace tk::perf {

void PerformanceMonitorContext::enable() noexcept
{
  _enabled = true;
  _fps.init(Target_FPS);
}

void PerformanceMonitorContext::show() noexcept
{
  if (!_enabled) return;

  static auto wnd_cfg = WindowConfig
  {
    .display_title_bar             = false,
    .display_window_shadow         = false,
    .wireframe_color               = {},
    .display_wireframe_only_active = {},
    .no_resize                     = true,
    .no_move                       = true,
    .mouse_pass_through            = true,
    .show_in_taskbar               = false,
    .always_on_top                 = true,
    .background_color              = 0x303030D9,
  };

  static auto extent = float2{ 200, 50 };
  static auto pos    = float2{ get_virtual_screen_rect().width() - extent.x, 0 };

  update_fps();

  if (begin("tk::performance_monitor", {}, extent, pos, wnd_cfg))
  {
    auto pen = Pen{ { .origin = { 12, 14 } } };
    pen.draw_text(_fps_text, _fps_warning ? ui::color::red : ui::color::green);
  }
  end();
}

void PerformanceMonitorContext::update_fps() noexcept
{
  _fps.update();
  _elapsed += delta_time();
  auto const fps = _fps.get();
  if (fps > 0 && (_fps_text.empty() || _elapsed >= 100ms))
  {
    constexpr auto warning_fps  = Target_FPS * .99f;
    constexpr auto recovery_fps = Target_FPS * .995f;
    _fps_warning = fps < (_fps_warning ? recovery_fps : warning_fps);
    _fps_text    = std::format("{:.0f} FPS  |  {:.2f} ms", fps, _fps.frame_time_ms());
    _elapsed     = {};
  }
}

}
