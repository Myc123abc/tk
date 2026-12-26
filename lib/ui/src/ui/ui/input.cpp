module tk.ui;

import :input;
import tk.ui.context;
import tk.ui.input_system;

namespace tk::ui {

auto GetKeyResult::is_uppercase() const noexcept -> bool
{
  if (is_caps_locked()) return !get_key(Key::Shift).has_down();
  return get_key(Key::Shift).has_down();
}

auto get_key(Key key) noexcept -> GetKeyResult
{
  g_ctx.check_draw();
  if (g_ctx.window()->is_active())
    return { g_input_sys[key] };
  return {};
}

auto get_mouse_wheel_delta() noexcept -> float
{
  g_ctx.check_draw();
  if (g_ctx.window()->is_active())
    return g_input_sys.mouse_wheel_delta();
  return {};
}

auto get_horizontal_mouse_wheel_delta() noexcept -> float
{
  g_ctx.check_draw();
  if (g_ctx.window()->is_active())
    return g_input_sys.horizontal_mouse_wheel_delta();
  return {};
}

}
