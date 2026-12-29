module tk.performance_monitor;

import :contenxt;
import tk.ui;
import tk.base;

using namespace tk::ui;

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
    .background_color              = 0x303030D9,
  };
  begin("tk::performance_monitor", {}, float2{ 200, 50 }, {}, wnd_cfg);
  end();
}

}
