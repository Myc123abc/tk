module;

#include <windows.h>

#include <algorithm>
#include <cassert>
#include <optional>

module tk.window;

import :monitor;
import :config;
import :window_manager;
import tk.error_handling;
import tk.renderer;
import tk.ui.context;
import tk.ui.window_config;
import tk.base;
import tk.rect;

using namespace tk::ui;
using namespace tk::renderer;

namespace tk::window {

void Window::init_logical(int x, int y, uint width, uint height, float scale) noexcept
{
  _x       = x;
  _y       = y;
  _width   = width  * scale;
  _height  = height * scale;
  _scale   = scale;
  update_rect();
}

void Window::init(std::optional<float2> pos, uint width, uint height, ui::WindowConfig const& cfg, HWND owner) noexcept
{
  constexpr auto window_style = WS_POPUP | WS_MINIMIZEBOX;
  DWORD          ex_style     = WS_EX_NOREDIRECTIONBITMAP;
  if (cfg.mouse_pass_through) ex_style |= WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
  if (!cfg.show_in_taskbar)   ex_style |= WS_EX_TOOLWINDOW;
  if (cfg.always_on_top)      ex_style |= WS_EX_TOPMOST;

  if (pos)
  {
    auto const x = static_cast<int>(pos->x);
    auto const y = static_cast<int>(pos->y);
    auto const monitor = Monitor{ { x, y, static_cast<LONG>(x + width), static_cast<LONG>(y + height) } };

    _monitor = monitor.name();
    _scale   = monitor.scale();
    _x       = x;
    _y       = y;
    _width   = width  * _scale;
    _height  = height * _scale;
    update_rect();

    _handle = CreateWindowExW(ex_style, WindowManager::Window_Class, nullptr, window_style,
      real_x(), real_y(), real_width(), real_height(), owner, 0, GetModuleHandleW(nullptr), 0);
    err_if(!_handle, "failed to create window");

    // Allow the top and left edges of the monitor's work area.
    auto const work_area = monitor.work_rect();
    if (x < work_area.left || x >= work_area.right || y < work_area.top || y >= work_area.bottom)
    {
      _x = work_area.left;
      _y = work_area.top;
      update_rect();
      SetWindowPos(_handle, 0, real_x(), real_y(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
  }
  else
  {
    _handle = CreateWindowExW(ex_style, WindowManager::Window_Class, nullptr, WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, owner, 0, GetModuleHandleW(nullptr), 0);
    err_if(!_handle, "failed to create window");

    auto system_rect = RECT{};
    err_if(!GetWindowRect(_handle, &system_rect), "failed to get system window position");
    auto const monitor = Monitor{ Rect{ system_rect } };

    _monitor = monitor.name();
    _scale   = monitor.scale();
    _x       = system_rect.left + shadow_thickness();
    _y       = system_rect.top  + shadow_thickness();
    _width   = width  * _scale;
    _height  = height * _scale;
    update_rect();

    SetWindowLongPtrW(_handle, GWL_STYLE, window_style);
    err_if(!SetWindowPos(_handle, 0, real_x(), real_y(), real_width(), real_height(),
      SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE), "failed to apply system window position");
  }

  // create window render resource
  g_renderer.create_window_resource(_handle, real_width(), real_height());

  init_blur_window(cfg.backdrop);

  ShowWindow(_handle, cfg.mouse_pass_through ? SW_SHOWNOACTIVATE : SW_SHOW);
}

void Window::init_blur_window(ui::Backdrop const& backdrop) noexcept
{
  if (backdrop.style == ui::BackdropStyle::none) return;

  _blur_window = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
    WindowManager::Blur_Class, nullptr, WS_POPUP, _x, _y, _width, _height, 0, 0, GetModuleHandleW(nullptr), 0);
  err_if(!_handle, "failed to create window");
  
  // INFO: don't make blur window owned host as follow
  // SetWindowLongPtr(hwndBlur, GWLP_HWNDPARENT, (LONG_PTR)hwndHost);
  // this seem make dwm reset z-order lead g_wnd_mgr.blur_wnd_proc's WM_WINDOWPOSCHANGED's keep_blur_window_behind invalid.
  // lead blinking reappear!!!

  _blur_res = g_compositor.create_resource(_blur_window, backdrop);

  // show blur window after first frame present complete
  g_renderer.show_blur_window(_handle, _blur_window);
}

void Window::update_blur_window(ui::Backdrop const& backdrop) noexcept
{
  _blur_res.update(backdrop);
}

void Window::init_auxiliary(int x, int y, uint width, uint height) noexcept
{
  _x      = x;
  _y      = y;
  _width  = width;
  _height = height;
  update_rect();

  _handle = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
    WindowManager::Auxiliary_Class, nullptr, WS_POPUP, x, y, width, height, 0, 0, GetModuleHandleW(nullptr), 0);
  err_if(!_handle, "failed to create window");

  // create window render resource
  g_renderer.create_window_resource(_handle, width, height);

  ShowWindow(_handle, SW_SHOW);
}

void Window::update_by_rect() noexcept
{
  _x      = _rect.left;
  _y      = _rect.top;
  _width  = _rect.right  - _rect.left;
  _height = _rect.bottom - _rect.top;
}

void Window::update_rect() noexcept
{
  _rect = Rect{ _x, _y, _x + _width, _y + _height };
}

void Window::add_move_invalid_area(Rect rect) noexcept
{
  if (rect.empty()) return;

  for (auto const& area : _move_invalid_areas)
    if (area.contains(rect)) return;

  for (size_t index = 0; index < _move_invalid_areas.size();)
  {
    if (rect.contains(_move_invalid_areas[index]))
      _move_invalid_areas.erase(_move_invalid_areas.begin() + index);
    else
      ++index;
  }

  _move_invalid_areas.emplace_back(rect);
}

void Window::add_text_cursor_area(Rect rect) noexcept
{
  assert(_handle && !rect.empty());
  _text_cursor_areas.push_back(rect);
}

void Window::destroy() const noexcept
{
  if (_blur_window)
    ShowWindow(_blur_window, SW_HIDE);
  ShowWindow(_handle, SW_HIDE);
  g_renderer.destroy_window_resource(_handle, _blur_window);
}

auto Window::cursor_pos() const noexcept -> int2
{
  auto pos = get_cursor_pos();
  return { pos.x - _x, pos.y - _y };
}

auto Window::real_cursor_pos() const noexcept -> int2
{
  return cursor_pos() + int2{ Window_Shadow_Thickness };
}

auto Window::cursor_valid_area() const noexcept -> Rect
{
  auto rect = _rect;
  rect.left   -= resize_thickness();
  rect.top    -= resize_thickness();
  rect.right  += resize_thickness();
  rect.bottom += resize_thickness();
  return rect;
}

auto Window::is_mouse_pass_through_area() const noexcept -> bool
{
  auto rect = cursor_valid_area();
  auto pos  = get_cursor_pos();
  return !rect.contains(pos);
}

auto Window::contains_point(int2 p) const noexcept -> bool
{
  return resize_rect().contains(p);
}

auto Window::move_from_maximize() noexcept -> int2
{
  auto y       = 0;
  auto pos     = cursor_pos();
  auto ratio_x = static_cast<float>(pos.x) / _width;

  _move_from_maximize = true;
  _moving             = true;
  _maximized          = false;
  _width              = _backup_rect.right  - _backup_rect.left;
  _height             = _backup_rect.bottom - _backup_rect.top;
  _x                  = get_cursor_pos().x - _width * ratio_x;
  
  auto limit = Window_Y_Pos_Moving_From_Maximize * _scale;
  if (pos.y < limit)
  {
    _y -= limit;
    y = limit;
  }

  update_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();

  return { cursor_pos().x, y };
}

void Window::move_with_pos(int x, int y) noexcept
{
  _x = x;
  _y = y;
  _moving = true;
  update_rect();
  move_window();
}

void Window::move_window() const noexcept
{
  if (_blur_window)
  {
    auto info = BeginDeferWindowPos(2);
    info = DeferWindowPos(info, _handle, nullptr, real_x(), real_y(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    info = DeferWindowPos(info, _blur_window, _handle, _x, _y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    EndDeferWindowPos(info);
  }
  else
    SetWindowPos(_handle, nullptr, real_x(), real_y(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Window::move_end() noexcept
{
  _moving             = false;
  _move_from_maximize = false;
}

void Window::reset_pos_size() noexcept
{
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::update_by_rect(Rect rect, float scale) noexcept
{
  _rect  = rect;
  _scale = scale;
  update_by_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::update_by_real_rect(Rect rect, float scale) noexcept
{
  _scale  = scale;
  _x      = rect.left + shadow_thickness();
  _y      = rect.top  + shadow_thickness();
  _width  = (rect.right  - rect.left) - shadow_thickness() * 2;
  _height = (rect.bottom - rect.top)  - shadow_thickness() * 2;
  update_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::adjust_offset(ResizeType type, int2 point, int& dx, int& dy) const noexcept
{
  using enum ResizeType;
  switch (type)
  {
  case none:
    break;

  case left_top:
    if (_width  == min_width()  && point.x > _rect.left) dx = 0;
    if (_height == min_height() && point.y > _rect.top)  dy = 0;
    break;

  case right_top:
    if (_width  == min_width()  && point.x < _rect.right) dx = 0;
    if (_height == min_height() && point.y > _rect.top)   dy = 0;
    break;

  case left_bottom:
    if (_width  == min_width()  && point.x > _rect.left)   dx = 0;
    if (_height == min_height() && point.y < _rect.bottom) dy = 0;
    break;

  case right_bottom:
    if (_width  == min_width()  && point.x < _rect.right)  dx = 0;
    if (_height == min_height() && point.y < _rect.bottom) dy = 0;
    break;

  case left:
    if (_width == min_width() && point.x > _rect.left) dx = 0;
    break;

  case right:
    if (_width == min_width() && point.x < _rect.right) dx = 0;
    break;

  case top:
    if (_height == min_height() && point.y > _rect.top) dy = 0;
    break;

  case bottom:
    if (_height == min_height() && point.y < _rect.bottom) dy = 0;
    break;
  }
}

void Window::resize(ResizeType type, int dx, int dy) noexcept
{
  using enum ResizeType;
  switch (type)
  {
  case none:
    return;

  case left_top:
    left_offset(dx);
    top_offset(dy);
    break;

  case right_top:
    right_offset(dx);
    top_offset(dy);
    break;

  case left_bottom:
    left_offset(dx);
    bottom_offset(dy);
    break;

  case right_bottom:
    right_offset(dx);
    bottom_offset(dy);
    break;

  case left:
    left_offset(dx);
    break;

  case right:
    right_offset(dx);
    break;

  case top:
    top_offset(dy);
    break;

  case bottom:
    bottom_offset(dy);
    break;
  }
  update_by_rect();

  if (!_resizing)
  {
    _resizing = true;
    auto ctx = ui::g_ctx.get_window_context(_handle);
    ctx->need_clear = true;
  }
}

void Window::resize_end() noexcept
{
  _resizing = false;
  ui::g_ctx.clear_fullscreen_window();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  g_renderer.clear_blur_resize_data();
  resize_window();
}

void Window::resize_window() const noexcept
{
  if (_blur_window)
  {
    auto info = BeginDeferWindowPos(2);
    info = DeferWindowPos(info, _handle, nullptr, real_x(), real_y(), real_width(), real_height(), SWP_NOZORDER | SWP_NOACTIVATE);
    info = DeferWindowPos(info, _blur_window, _handle, _x, _y, _width, _height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    EndDeferWindowPos(info);
  }
  else
    SetWindowPos(_handle, nullptr, real_x(), real_y(), real_width(), real_height(), SWP_NOZORDER | SWP_NOACTIVATE);
}

void Window::resize_by_scale(float scale, float ratio, float2 cursor_pos, float2 left_button_down_window_cusor_pos) noexcept
{
  _x       = cursor_pos.x - left_button_down_window_cusor_pos.x;
  _y       = cursor_pos.y - left_button_down_window_cusor_pos.y;
  _width  *= ratio;
  _height *= ratio;
  _scale   = scale;

  update_rect();

  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::left_offset(int dx) noexcept
{
  auto rc = get_virtual_screen_rect();

  LONG new_left = _rect.left + dx;

  // enforce min width
  LONG max_left = _rect.right - min_width();

  // prevent moving past desktop
  LONG min_left = rc.left;

  new_left = std::clamp(new_left, min_left, max_left);

  auto p = get_cursor_pos();
  if (dx < 0 && new_left < p.x)
    new_left = std::min((LONG)p.x, max_left);

  _rect.left = new_left;
}

void Window::top_offset(int dy) noexcept
{
  auto rc = get_virtual_screen_rect();

  LONG new_top = _rect.top + dy;

  LONG max_top = _rect.bottom - min_height();
  LONG min_top = rc.top;

  new_top = std::clamp(new_top, min_top, max_top);

  auto p = get_cursor_pos();
  if (dy < 0 && new_top < p.y)
    new_top = std::min((LONG)p.y, max_top);

  _rect.top = new_top;
}

void Window::right_offset(int dx) noexcept
{
  auto rc = get_virtual_screen_rect();

  LONG new_right = _rect.right + dx;

  LONG min_right = _rect.left + min_width();
  LONG max_right = rc.right;

  new_right = std::clamp(new_right, min_right, max_right);

  auto p = get_cursor_pos();
  if (dx > 0 && new_right > p.x)
    new_right = std::max((LONG)p.x, min_right);

  _rect.right = new_right;
}

void Window::bottom_offset(int dy) noexcept
{
  auto rc = get_virtual_screen_rect();

  LONG new_bottom = _rect.bottom + dy;

  LONG min_bottom = _rect.top + min_height();
  LONG max_bottom = rc.bottom;

  new_bottom = std::clamp(new_bottom, min_bottom, max_bottom);

  auto p = get_cursor_pos();
  if (dy > 0 && new_bottom > p.y)
    new_bottom = std::max((LONG)p.y, min_bottom);

  _rect.bottom = new_bottom;
}

void Window::maximize() noexcept
{
  _maximized   = true;
  _backup_rect = _rect;
  _rect        = Monitor{ _handle }.work_rect();
  update_by_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::minimize() noexcept
{
  if (_blur_window)
    ShowWindow(_blur_window, SW_MINIMIZE);
  ShowWindow(_handle, SW_MINIMIZE);
}

void Window::cancel_maximize(Rect rect, float scale) noexcept
{
  _maximized = false;
  update_by_real_rect(rect, scale);
  keep_blur_window_behind_resize();
}

void Window::cancel_fullscreen(Rect rect, float scale) noexcept
{
  _fullscreen = false;
  update_by_real_rect(rect, scale);
  keep_blur_window_behind_resize();
}

void Window::cancel_fullscreen_maximize(Rect rect, float scale) noexcept
{
  auto monitor = Monitor{ rect.to_RECT() };
  if (_maximized)  rect = monitor.work_rect();
  if (_fullscreen) rect = monitor.rect();
  _maximized  = false;
  _fullscreen = false; 
  update_by_real_rect(rect, scale);
  keep_blur_window_behind_resize();
}

void Window::restore() noexcept
{
  _maximized = false;
  _rect      = _backup_rect;
  update_by_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::fullscreen() noexcept
{
  _maximized   = false;
  _fullscreen  = true;
  _backup_rect = _rect;
  _rect        = Monitor{ _handle }.rect();
  update_by_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

void Window::restore_fullscreen() noexcept
{
  _fullscreen = false;
  _rect       = _backup_rect;
  update_by_rect();
  g_renderer.resize_window_resource(_handle, real_width(), real_height());
  resize_window();
}

auto Window::get_resize_type(int2 p) const noexcept -> ResizeType
{
  using enum ResizeType;

  if (_maximized) return none;

  auto in_l = [](auto v, auto min, auto max) noexcept
  {
    return v >= min && v < max;
  };
  auto in_r = [](auto v, auto min, auto max) noexcept
  {
    return v > min && v <= max;
  };

  auto left_side   = in_l(p.x, -resize_thickness(), 0);
  auto right_side  = in_r(p.x, _width, _width + resize_thickness());
  auto top_side    = in_l(p.y, -resize_thickness(), 0);
  auto bottom_side = in_r(p.y, _height, _height + resize_thickness());

  if (top_side)
  {
    if (left_side)  return left_top;
    if (right_side) return right_top;
    return top;
  }
  if (bottom_side)
  {
    if (left_side)  return left_bottom;
    if (right_side) return right_bottom;
    return bottom;
  }
  if (left_side)  return left;
  if (right_side) return right;
  return none;
}

void Window::show_blur_window(HWND backdrop) const noexcept
{
  if (_blur_window != backdrop || !IsWindowVisible(_handle)) return;
  ShowWindow(_blur_window, SW_SHOW);
  keep_blur_window_behind();
}

void Window::keep_blur_window_behind() const noexcept
{
  if (_blur_window)
    SetWindowPos(_blur_window, _handle, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void Window::keep_blur_window_behind_move() const noexcept
{
  if (_blur_window)
    SetWindowPos(_blur_window, _handle, _x, _y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void Window::keep_blur_window_behind_resize() const noexcept
{
  if (_blur_window)
    SetWindowPos(_blur_window, _handle, _x, _y, _width, _height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void Window::resize_blur_window(Rect rect) const noexcept
{
  SetWindowPos(_blur_window, _handle, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void Window::remove_blur_window() noexcept
{
  ShowWindow(_blur_window, SW_HIDE);
  DestroyWindow(_blur_window);
  _blur_window = {};
}

}
