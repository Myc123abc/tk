module tk.performance_monitor;

import :contenxt;
import tk.ui;
import tk.base;
import tk.window;

using namespace tk::ui;
using namespace tk::window;

namespace tk {

void PerformanceMonitorContext::show() const noexcept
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

  begin("tk::performance_monitor", {}, extent, pos, wnd_cfg);
  end();
}

}
