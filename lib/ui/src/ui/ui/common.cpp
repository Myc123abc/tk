module tk.ui;

import :common;
import tk.clock;
import tk.string_id;
import tk.ui.context;

namespace tk::ui {

auto delta_time() noexcept -> Microseconds
{
  return g_ctx.delta_time();
}

void request_animation_frame() noexcept
{
  g_ctx.request_animation_frame();
}

void request_wakeup_after(Microseconds delay) noexcept
{
  g_ctx.request_wakeup_after(delay);
}

void push_id(StringID name) noexcept
{
  g_ctx.push_id(name);
}

void pop_id() noexcept
{
  g_ctx.pop_id();
}

}
