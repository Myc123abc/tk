module tk.performance_monitor;

import :context;

namespace tk::perf {

void enable() noexcept
{
  g_pm_ctx.enable();
}

void disable() noexcept
{
  g_pm_ctx.disable();
}

void set_frame_limit_enabled(bool enabled) noexcept
{
  g_pm_ctx.set_frame_limit_enabled(enabled);
}

void set_precise_pacing(bool enabled) noexcept
{
  g_pm_ctx.set_precise_pacing(enabled);
}

void show() noexcept
{
  g_pm_ctx.show();
}

}
