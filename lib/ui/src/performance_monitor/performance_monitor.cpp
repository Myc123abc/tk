module tk.performance_monitor;

import :contenxt;

namespace tk {

void enable_performance_monitor() noexcept
{
  g_pm_ctx.enable();
}

void disable_performance_monitor() noexcept
{
  g_pm_ctx.disable();
}

void show_performance_monitor() noexcept
{
  g_pm_ctx.show();
}

}
