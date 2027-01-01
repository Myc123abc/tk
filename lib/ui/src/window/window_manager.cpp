module;

#include <shellscalingapi.h>
#include <windowsx.h>
#include <imm.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <optional>
#include <ranges>
#include <string>
#include <utility>

module tk.window;

import :window_manager;
import :monitor;
import :compositor;
import :config;
import tk.renderer;
import tk.async;
import tk.ui.input_system;
import tk.ui.context;
import tk.ui.input_types;
import tk.ui.window_config;
import tk.error_handling;
import tk.rect;
import tk.base;
import tk.clock;

using namespace tk;
using namespace tk::ui;
using namespace tk::renderer;

namespace {

auto to_64_bits(uint x, uint y) noexcept
{
  return static_cast<uint64>(x) << 32 | y;
}

auto to_32_bits(uint64 x) noexcept -> std::pair<uint, uint>
{
  return { static_cast<uint>(x >> 32), static_cast<uint>(x & 0xffffffff) };
}

auto fit_to_work_area(Rect rect, Rect work_area) noexcept -> Rect
{
  assert(!rect.empty() && !work_area.empty());
  auto const extent = float2
  {
    std::min(rect.width(), work_area.width()),
    std::min(rect.height(), work_area.height()),
  };
  auto const pos = float2
  {
    std::clamp(rect.left, work_area.left, work_area.right - extent.x),
    std::clamp(rect.top, work_area.top, work_area.bottom - extent.y),
  };
  return { pos, pos + extent };
}

void set_cursor(tk::window::ResizeType type, bool text_cursor) noexcept
{
  using enum tk::window::ResizeType;
  auto cursor = text_cursor ? IDC_IBEAM : IDC_ARROW;
  switch (type)
  {
  case top:
  case bottom:
    cursor = IDC_SIZENS;
    break;
  case left:
  case right:
    cursor = IDC_SIZEWE;
    break;
  case right_top:
  case left_bottom:
    cursor = IDC_SIZENESW;
    break;
  case left_top:
  case right_bottom:
    cursor = IDC_SIZENWSE;
    break;
  case none:
    break;
  }
  SetCursor(LoadCursorA(nullptr, cursor));
}

auto key_pair(WPARAM w_param, LPARAM l_param) noexcept -> std::pair<Key, Key>
{
  auto key          = static_cast<Key>(w_param);
  auto specific_key = key;

  switch (w_param)
  {
  case VK_SHIFT:
  {
    auto scan_code = static_cast<UINT>((l_param >> 16) & 0xff);
    specific_key = static_cast<Key>(MapVirtualKeyW(scan_code, MAPVK_VSC_TO_VK_EX));
    break;
  }
  case VK_CONTROL:
    specific_key = (l_param & (1LL << 24)) ? Key::Right_Control : Key::Left_Control;
    break;
  case VK_MENU:
    specific_key = (l_param & (1LL << 24)) ? Key::Right_Alt : Key::Left_Alt;
    break;
  }

  return { key, specific_key };
}

auto is_modifier_down(Key key) noexcept -> bool
{
  switch (key)
  {
  case Key::Shift:
    return (GetAsyncKeyState(VK_LSHIFT) & 0x8000) ||
           (GetAsyncKeyState(VK_RSHIFT) & 0x8000);
  case Key::Control:
    return (GetAsyncKeyState(VK_LCONTROL) & 0x8000) ||
           (GetAsyncKeyState(VK_RCONTROL) & 0x8000);
  case Key::Alt:
    return (GetAsyncKeyState(VK_LMENU) & 0x8000) ||
           (GetAsyncKeyState(VK_RMENU) & 0x8000);
  default:
    return false;
  }
}

}

namespace tk::window {

void WindowManager::init() noexcept
{
  g_compositor.init();
  _idle_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);

  // enable DPI awareness
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // register window class
  auto wnd_class = WNDCLASSEXW{};
  wnd_class.cbSize        = sizeof(wnd_class);
  wnd_class.hInstance     = GetModuleHandleW(nullptr);
  wnd_class.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
  wnd_class.lpszClassName = Auxiliary_Class;
  wnd_class.lpfnWndProc   = DefWindowProcW;
  err_if(!RegisterClassExW(&wnd_class), "failed register class");
  wnd_class.style         = CS_DBLCLKS;
  wnd_class.lpszClassName = Window_Class;
  wnd_class.lpfnWndProc   = wnd_proc;
  err_if(!RegisterClassExW(&wnd_class), "failed register class");
  wnd_class.style         = {};
  wnd_class.lpszClassName = Blur_Class;
  wnd_class.lpfnWndProc   = blur_wnd_proc;
  err_if(!RegisterClassExW(&wnd_class), "failed register class");
}

auto WindowManager::message_process() noexcept -> bool
{
  g_input_sys.update();
  return dispatch_messages();
}

auto WindowManager::wait_for_messages(Microseconds timeout) noexcept -> bool
{
  if (g_input_sys.has_active_keys() || _resizing) return false;

  HANDLE handles[] = { g_main_thread.event(), _idle_timer };
  DWORD  count     = 1;
  DWORD fallback = INFINITE;
  if (timeout != Microseconds::max())
  {
    auto const delay = std::min(timeout, Microseconds{ Milliseconds{ INFINITE - 1 } });
    // Negative due times are relative, in 100 ns units.
    LARGE_INTEGER due{};
    due.QuadPart = -delay.count() * 10;
    if (_idle_timer && SetWaitableTimer(_idle_timer, &due, 0, nullptr, nullptr, FALSE))
      count = 2;
    else
      fallback = static_cast<DWORD>(std::chrono::ceil<Milliseconds>(delay).count());
  }

  auto const result = MsgWaitForMultipleObjectsEx(count, handles, fallback, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
  if (count == 2 && result != WAIT_OBJECT_0 + 1) CancelWaitableTimer(_idle_timer);
  // Deliver input before the next begin(), without advancing key state twice.
  if (result == WAIT_OBJECT_0 + count) dispatch_messages();
  return result != WAIT_FAILED;
}

auto WindowManager::dispatch_messages() noexcept -> bool
{
  auto received = false;
  MSG msg{};
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
  {
    received = true;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
    message_process(msg);
  }
  update_cursor();
  return received;
}

void WindowManager::destroy() noexcept
{
  if (_idle_timer) CloseHandle(std::exchange(_idle_timer, nullptr));
  g_compositor.destroy();
}

LRESULT CALLBACK WindowManager::blur_wnd_proc(HWND handle, UINT msg, WPARAM w_param, LPARAM l_param) noexcept
{
  static auto& wnd_mgr   = WindowManager::instance();
  static auto& wnds      = wnd_mgr._windows;
  static auto& blur_wnds = wnd_mgr._blur_windows;

  switch (msg)
  {
  case WM_CLOSE:
    return 0;
    
  case WM_WINDOWPOSCHANGED:
  {
    // avoid window hide lead other blur windows z-order changed
    if (blur_wnds.contains(handle))
      wnds[blur_wnds[handle]].keep_blur_window_behind();
    break;
  }
  }

  return DefWindowProcW(handle, msg, w_param, l_param);
}

LRESULT CALLBACK WindowManager::wnd_proc(HWND handle, UINT msg, WPARAM w_param, LPARAM l_param) noexcept
{
  static auto& wnd_mgr = WindowManager::instance();
  static auto& windows = wnd_mgr._windows;

  static auto last_cursor_pos                    = get_cursor_pos();
  static auto left_button_down_window_cursor_pos = int2{};
  static auto left_button_down_resize_type       = ResizeType{};
  static auto left_button_down                   = false;

  static auto finish_moving_or_resizing = [&](HWND handle)
  {
    ReleaseCapture();
    ClipCursor(nullptr);

    left_button_down = false;

    if (windows.contains(handle))
    {
      auto& window = windows[handle];
      if (window.is_moving())
      {
        window.move_end();
        return true;
      }
      else if (window.is_resizing())
      {
        window.resize_end();
        g_wnd_mgr._resizing = false;
        return true;
      }
    }
    return false;
  };

  switch (msg)
  {
  case WM_CLOSE:
  {
    ui::g_ctx.request_window_close(handle);
    return 0;
  }

  case WM_SHOWWINDOW:
  {
    // Keep a subwindow's separate blur window in sync with its visibility.
    auto const it = windows.find(handle);
    if (it != windows.end() && GetWindow(handle, GW_OWNER) && it->second._blur_window)
    {
      ShowWindow(it->second._blur_window, w_param ? SW_SHOWNOACTIVATE : SW_HIDE);
      if (w_param) it->second.keep_blur_window_behind();
    }
    break;
  }

  case WM_DISPLAYCHANGE:
  {
    wnd_mgr._update_monitors = true;
    return 0;
  }

  case WM_DPICHANGED:
  {
    auto it = windows.find(handle);
    if (it == windows.end()) break;

    auto& window              = it->second;
    auto const scale          = LOWORD(w_param) / 96.f;
    auto const suggested_rect = Rect{ *reinterpret_cast<RECT const*>(l_param) };
    auto const monitor        = Monitor{ handle };
    auto const work_area      = monitor.work_rect();

    if (window.is_maximized() || window.is_fullscreen())
    {
      auto const backup_pos = window._backup_rect.left_top();
      window._backup_rect = fit_to_work_area({ backup_pos, backup_pos + window._backup_rect.extent() * (scale / window.scale()) }, work_area);
    }

    window.set_monitor(monitor.name());
    // Keep the model, render targets, and blur window in sync with Windows.
    if (window.is_maximized())
      window.update_by_rect(work_area, scale);
    else if (window.is_fullscreen())
      window.update_by_rect(monitor.rect(), scale);
    else
    {
      // Keep visible content on screen; the transparent shadow may extend outside.
      auto const shadow = float2(static_cast<LONG>(Window_Shadow_Thickness * scale));
      auto const client_rect = Rect{ suggested_rect.left_top() + shadow, suggested_rect.right_bottom() - shadow };
      window.update_by_rect(fit_to_work_area(client_rect, work_area), scale);
    }

    // A DPI change can occur inside move_with_pos(), before the next drag step.
    if (left_button_down && GetCapture() == handle)
      left_button_down_window_cursor_pos = window.cursor_pos();
    return 0;
  }

  case WM_SETFOCUS:
  case WM_SIZE:
  case WM_MOVE:
  {
    if (windows.contains(handle))
      windows[handle].keep_blur_window_behind();
    break;
  }

  case WM_ACTIVATE:
  {
    ui::g_ctx.request_animation_frame();
    if (LOWORD(w_param) == WA_INACTIVE)
    {
      finish_moving_or_resizing(handle);
      g_input_sys.release_all();
      if (GetAsyncKeyState(VK_LBUTTON) >= 0)
        ui::g_ctx.clear_state_unfocused_window();
    }

    if (windows.contains(handle))
      windows[handle].keep_blur_window_behind();
    break;
  }

  case WM_SYSCOMMAND:
  {
    if (w_param == SC_RESTORE)
    {
      if (windows.contains(handle))
      {
        auto& wnd = windows[handle];
        if (wnd._blur_window)
        {
          ShowWindow(wnd._blur_window, SW_RESTORE);
          wnd.keep_blur_window_behind();
        }
      }
    }
    break;
  }

  case WM_WINDOWPOSCHANGED:
  {
    if (windows.contains(handle))
      windows[handle].keep_blur_window_behind();

    if (IsIconic(handle)) return 0;
    auto info = reinterpret_cast<WINDOWPOS*>(l_param);
    wnd_mgr._window_change_size[handle] = { info->x, info->y, info->cx + info->x, info->cy + info->y };
    return 0;
  }

  case WM_KEYDOWN:
  case WM_SYSKEYDOWN:
  {
    auto repeat = (l_param & (1LL << 30)) != 0;
    auto [key, specific_key] = key_pair(w_param, l_param);
    g_input_sys.key_down(key, repeat);
    if (specific_key != key)
      g_input_sys.key_down(specific_key, repeat);
    if (msg == WM_KEYDOWN)
      g_input_sys.record_text_input_command(handle, key, GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0);
    break;
  }

  case WM_CHAR:
    g_input_sys.record_typed_character(handle, static_cast<wchar_t>(w_param));
    return 0;

  case WM_UNICHAR:
    if (w_param == UNICODE_NOCHAR) return TRUE;
    if (w_param <= 0x10ffff) g_input_sys.queue_text_codepoint(handle, static_cast<uint>(w_param));
    return 0;

  case WM_IME_SETCONTEXT:
    // The widget draws the preedit. Keep the default candidate and status UI.
    l_param &= ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW);
    break;

  case WM_IME_STARTCOMPOSITION:
    if (g_input_sys.text_focus_window == handle)
    {
      g_input_sys.start_ime_composition(handle);
      return 0;
    }
    break;

  case WM_IME_COMPOSITION:
    // The widget owns the preedit and queues the result as one edit. The default
    // procedure still handles notifications and standalone WM_IME_CHAR messages.
    if (g_input_sys.update_ime_composition(handle, l_param))
      return 0;
    break;

  case WM_IME_ENDCOMPOSITION:
    if (g_input_sys.text_focus_window == handle)
    {
      g_input_sys.end_ime_composition(handle);
      return 0;
    }
    break;

  case WM_INPUTLANGCHANGE:
    g_input_sys.ime_language_changed(handle);
    break;

  case WM_KILLFOCUS:
    ui::g_ctx.request_animation_frame();
    if (g_input_sys.text_focus_window == handle) g_input_sys.blur_text_input();
    break;

  case WM_KEYUP:
  case WM_SYSKEYUP:
  {
    auto [key, specific_key] = key_pair(w_param, l_param);
    g_input_sys.key_up(specific_key);
    if (specific_key == key || !is_modifier_down(key))
      g_input_sys.key_up(key);
    break;
  }

  case WM_RBUTTONDBLCLK:
  case WM_RBUTTONDOWN:
  {
    if (msg == WM_RBUTTONDBLCLK)
      g_input_sys.key_down(Key::Mouse_Right_Button, true);
    else
      g_input_sys.key_down(Key::Mouse_Right_Button);
    break;
  }

  case WM_RBUTTONUP:
  {
    g_input_sys.key_up(Key::Mouse_Right_Button);
    break;
  }

  case WM_MBUTTONDBLCLK:
  case WM_MBUTTONDOWN:
  {
    if (msg == WM_MBUTTONDBLCLK)
      g_input_sys.key_down(Key::Mouse_Middle_Button, true);
    else
      g_input_sys.key_down(Key::Mouse_Middle_Button);
    break;
  }

  case WM_MBUTTONUP:
  {
    g_input_sys.key_up(Key::Mouse_Middle_Button);
    break;
  }

  case WM_XBUTTONDBLCLK:
  case WM_XBUTTONDOWN:
  {
    auto key = GET_XBUTTON_WPARAM(w_param) == XBUTTON1 ? Key::Mouse_X1_Button : Key::Mouse_X2_Button;
    if (msg == WM_XBUTTONDBLCLK)
      g_input_sys.key_down(key, true);
    else
      g_input_sys.key_down(key);
    return TRUE;
  }

  case WM_XBUTTONUP:
  {
    auto key = GET_XBUTTON_WPARAM(w_param) == XBUTTON1 ? Key::Mouse_X1_Button : Key::Mouse_X2_Button;
    g_input_sys.key_up(key);
    return TRUE;
  }

  case WM_MOUSEWHEEL:
  case WM_MOUSEHWHEEL:
  {
    auto delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(w_param)) / WHEEL_DELTA;
    if (msg == WM_MOUSEHWHEEL)
      g_input_sys.add_horizontal_mouse_wheel_delta(delta);
    else
      g_input_sys.add_mouse_wheel_delta(delta);
    return 0;
  }

  case WM_LBUTTONDBLCLK:
  case WM_LBUTTONDOWN:
  {
    auto is_double_click = msg == WM_LBUTTONDBLCLK;
    if (is_double_click)
      g_input_sys.key_down(Key::Mouse_Left_Button, true);
    else
      g_input_sys.key_down(Key::Mouse_Left_Button);

    auto& window = windows[handle];
    last_cursor_pos                    = get_cursor_pos();
    left_button_down_window_cursor_pos = window.cursor_pos();

    auto click = POINT{ GET_X_LPARAM(l_param), GET_Y_LPARAM(l_param) };
    ClientToScreen(handle, &click);
    g_input_sys.set_text_click_info(handle, int2{ click.x, click.y } - int2{ window.pos() });

    SetCapture(handle);

    // only moving in cursor valid areas
    if (!window._move_from_maximize &&
      std::ranges::any_of(window._move_invalid_areas, [](auto rect) { return rect.contains_bounding(left_button_down_window_cursor_pos); }))
      break;

    if (is_double_click)
      break;

    left_button_down_resize_type = window.get_resize_type(left_button_down_window_cursor_pos);
    left_button_down             = true;
    break;
  }

  case WM_MOUSEMOVE:
  {
    // Re-arming during an idle wait can immediately post another WM_MOUSELEAVE.
    auto tracking = TRACKMOUSEEVENT{ sizeof(TRACKMOUSEEVENT), TME_LEAVE, handle, 0 };
    TrackMouseEvent(&tracking);

    auto& window     = wnd_mgr._windows[handle];
    auto  cursor_pos = window.cursor_pos();
    auto const& cfg  = window._cfg;

    // update window mode for mouse pass through
    if (!cfg.mouse_pass_through && !window.is_resizing() && !window.is_moving() &&
        !wnd_mgr._using_mouse_pass_through_windows.contains(handle) &&
        window.is_mouse_pass_through_area())
    {
      auto style = GetWindowLong(handle, GWL_EXSTYLE);
      SetWindowLongPtrA(handle, GWL_EXSTYLE, style | WS_EX_TRANSPARENT | WS_EX_LAYERED);
      wnd_mgr._using_mouse_pass_through_windows.emplace(handle); 
      if (!wnd_mgr._timer_mouse_pass_through)
        wnd_mgr._timer_mouse_pass_through = SetTimer(nullptr, 0, USER_TIMER_MINIMUM, nullptr);
    }

    auto pos = get_cursor_pos();
    g_input_sys.add_mouse_move_delta(pos - last_cursor_pos);
    if (left_button_down)
    {
      // limit cursor move area
      auto rect = get_virtual_workarea_rect();
      auto rc   = rect.to_RECT();
      ClipCursor(&rc);

      // moving
      if (left_button_down_resize_type == ResizeType::none)
      {
        if (!cfg.no_move)
        {
          if (window.is_maximized())
          {
            auto pos = window.move_from_maximize();
            left_button_down_window_cursor_pos.x  = pos.x;
            left_button_down_window_cursor_pos.y += pos.y;
          }
          auto move_pos = pos - left_button_down_window_cursor_pos;
          window.move_with_pos(move_pos.x, move_pos.y);
          // resize window when moving window between different scale of monitors
          wnd_mgr.update_monitor(handle, pos, left_button_down_window_cursor_pos);
        }
      }
      // resizing
      else
      {
        if (!cfg.no_resize)
        {
          g_wnd_mgr._resizing = true;
          auto offset = pos - last_cursor_pos;
          window.adjust_offset(left_button_down_resize_type, pos, offset.x, offset.y);
          window.resize(left_button_down_resize_type, offset.x, offset.y);
        }
      }
    }
    last_cursor_pos = pos;
    break;
  }

  case WM_LBUTTONUP:
  {
    auto point = POINT{ GET_X_LPARAM(l_param), GET_Y_LPARAM(l_param) };
    ClientToScreen(handle, &point);
    g_input_sys.release_left_mouse_button(handle, int2{ point.x, point.y } - windows[handle].pos());

    if (finish_moving_or_resizing(handle))
      ui::g_ctx.clear_state_unfocused_window();
    else
      ui::g_ctx.is_last_mouse_up = true;
    break;
  }

  case WM_CANCELMODE:
  {
    finish_moving_or_resizing(handle);
    g_input_sys.release_all();
    if (g_input_sys.text_focus_window == handle) g_input_sys.blur_text_input();
    ui::g_ctx.clear_state_unfocused_window();
    break;
  }

  case WM_SETCURSOR: return true;

  }

  return DefWindowProcW(handle, msg, w_param, l_param);
}

void WindowManager::update_cursor() noexcept
{
  if (_resizing) return;
  if (GetAsyncKeyState(VK_LBUTTON) < 0) return;

  auto const handle = get_cursor_on_window();
  if (ui::g_ctx.cursor_on_window != handle) ui::g_ctx.request_animation_frame();
  ui::g_ctx.cursor_on_window = handle;
  if (handle)
  {
    auto const& window = _windows[handle];
    auto const  pos    = window.cursor_pos();
    _cursor_type = window.get_resize_type(pos);
    auto const text_cursor = _cursor_type == ResizeType::none && !window._text_cursor_areas.empty() &&
      IsWindowEnabled(handle) &&
      std::ranges::any_of(window._text_cursor_areas, [pos](Rect const& rect) { return rect.contains(pos); });
    set_cursor(_cursor_type, text_cursor);
  }
}

void WindowManager::resize_blur_window(HWND handle, Rect rect) noexcept
{
  if (_windows.contains(handle))
    _windows[handle].resize_blur_window(rect);
}

void WindowManager::update_monitor(HWND handle, float2 cursor_pos, int2& left_button_down_window_cusor_pos) noexcept
{
  auto& window  = _windows[handle];
  auto  monitor = Monitor{ handle };
  if (monitor.name() != window.monitor())
  {
    window.set_monitor(monitor.name());
    auto  scale  = monitor.scale();
    auto  ratio  = scale / window.scale();
    if (ratio != 1.f)
    {
      // update left_button_down_window_cursor_pos for next move window is right
      left_button_down_window_cusor_pos = { left_button_down_window_cusor_pos.x * ratio, left_button_down_window_cusor_pos.y * ratio };
      window.resize_by_scale(scale, ratio, cursor_pos, left_button_down_window_cusor_pos);
    }
  }
}

void WindowManager::update_fullscreen_window() noexcept
{
  auto rect = get_virtual_screen_rect();
  if (rect == g_wnd_mgr._fullscreen_window._rect)
    return;

  _fullscreen_window._rect = rect;
  _fullscreen_window.update_by_rect();
  g_renderer.resize_window_resource(_fullscreen_window._handle, _fullscreen_window._width, _fullscreen_window._height);
  SetWindowPos(_fullscreen_window._handle, 0, _fullscreen_window._x, g_wnd_mgr._fullscreen_window._y,
    _fullscreen_window._width, _fullscreen_window._height, SWP_NOZORDER | SWP_NOACTIVATE);
}

auto WindowManager::create_fullscreen_window() noexcept -> HWND
{
  assert(!_fullscreen_window._handle);
  auto rect = get_virtual_screen_rect();
  auto width  = rect.right  - rect.left;
  auto height = rect.bottom - rect.top;
  _fullscreen_window.init_auxiliary(0, 0, width, height);
  return _fullscreen_window._handle;
}

auto WindowManager::create_window(std::optional<float2> pos, uint width, uint height, ui::WindowConfig const& cfg, HWND owner) noexcept -> HWND
{
  // init window and set handle
  auto window = Window{};
  window.init(pos, width, height, cfg, owner);
  
  if (cfg.backdrop.style != ui::BackdropStyle::none)
    _blur_windows.emplace(window._blur_window, window._handle);

  auto h = window._handle;

  // store window
  _windows.emplace(window._handle, std::move(window));

  return h;
}

void WindowManager::init_blur_window(HWND handle, ui::Backdrop const& backdrop) noexcept
{
  assert(_windows.contains(handle));
  auto& wnd = _windows[handle];
  wnd.init_blur_window(backdrop);
  _blur_windows.emplace(wnd._blur_window, wnd._handle);
}

void WindowManager::update_blur_window(HWND handle, ui::Backdrop const& backdrop) noexcept
{
  assert(_windows.contains(handle));
  _windows[handle].update_blur_window(backdrop);
}

void WindowManager::close_window(HWND handle) noexcept
{
  assert(_windows.contains(handle));
  _windows[handle].destroy();
  if (auto blur_window = _windows[handle]._blur_window)
    _blur_windows.erase(blur_window);
  _windows.erase(handle);
  _using_mouse_pass_through_windows.erase(handle);
  _window_change_size.erase(handle);
}

void WindowManager::close_fullscreen_window() const noexcept
{
  assert(_fullscreen_window._handle);
  _fullscreen_window.destroy();
}

void WindowManager::destroy_window(HWND handle, HWND blur_handle) const noexcept
{
  if (blur_handle)
    DestroyWindow(blur_handle);
  DestroyWindow(handle);
}

void WindowManager::remove_blur_window(HWND handle) noexcept
{
  assert(_windows.contains(handle));
  auto& wnd = _windows[handle];
  wnd.remove_blur_window();
  _blur_windows.erase(wnd._blur_window);
}

void WindowManager::message_process(MSG const& msg) noexcept
{
  if (msg.message == WM_TIMER)
  {
    if (msg.wParam == _timer_mouse_pass_through)
    {
      // update window mouse pass through state
      for (auto it = _using_mouse_pass_through_windows.begin(); it != _using_mouse_pass_through_windows.end();)
      {
        auto handle = *it;
        if (!_windows[handle].is_mouse_pass_through_area())
        {
          SetWindowLongPtrA(handle, GWL_EXSTYLE, GetWindowLong(handle, GWL_EXSTYLE) & ~(WS_EX_TRANSPARENT | WS_EX_LAYERED));
          it = _using_mouse_pass_through_windows.erase(it);
        }
        else
          ++it;
      }
      if (_using_mouse_pass_through_windows.empty())
      {
        KillTimer(nullptr, _timer_mouse_pass_through);
        _timer_mouse_pass_through = {};
      }
    }
  }

  update_monitors();

  // reset window position avoid OS move window
  if (!_window_change_size.empty())
  {
    for (auto [handle, rect] : _window_change_size)
    {
      if (!_windows.contains(handle)) continue;
      auto& window = _windows[handle];
      if (window.real_rect() != rect)
      {
        // the suck Windows operate system in some device have wrong monitor change process
        // when monitor change, the rcWork and rcMonitor is not same at first time
        // so I must recheck the right rcWork to promise my maximize window is correct
        auto mi = Monitor{ handle };
        if (window.is_maximized() && window._rect == mi.rect() && mi.rect() != mi.work_rect())
          window.update_by_rect(mi.work_rect(), mi.scale());
        else
          window.reset_pos_size();
      }
    }
    _window_change_size.clear();
  }
}

void WindowManager::update_monitors() noexcept
{
  if (!_update_monitors) return;

  _update_monitors = false;

  // update windows
  for (auto& [handle, window] : _windows)
  {
    auto rect            = RECT{};
    auto monitor         = Monitor{ handle };
    auto is_same_monitor = window.monitor() == monitor.name();

    // minimize window process
    if (IsIconic(handle))
    {
      ShowWindow(handle, SW_SHOWNOACTIVATE);
      GetWindowRect(handle, &rect);
      window.cancel_fullscreen_maximize(rect, monitor.scale());
      window.minimize();
      window.set_monitor(monitor.name());
      continue;
    }

    GetWindowRect(handle, &rect);

    // maximize window process
    if (window.is_maximized())
    {
      if (is_same_monitor)
      {
        // because some device OS get rect not really the monitor's rcWork,
        // so I need to get it manually
        window.update_by_rect(Monitor{ rect }.work_rect(), monitor.scale());
        continue;
      }
    }

    // fullscreen window process
    if (window.is_fullscreen())
    {
      if (is_same_monitor)
      {
        window.update_by_rect(Monitor{ rect }.rect(), monitor.scale());
        continue;
      }
    }
    
    // check whether the monitor of the window is removed
    if (!is_same_monitor)
    {
      if (window.is_maximized())
        window.cancel_maximize(rect, monitor.scale());
      else if (window.is_fullscreen())
        window.cancel_fullscreen(rect, monitor.scale());
      else
        window.update_by_real_rect(rect, monitor.scale());

      // update monitor
      window.set_monitor(monitor.name());
      continue;
    }

    // resize window if scale or rect changed
    if (monitor.scale() != window.scale() || window.real_rect() != rect)
      window.update_by_real_rect(rect, monitor.scale());
  }
  update_fullscreen_window();
}

auto WindowManager::get_cursor_on_window() noexcept -> HWND
{
  auto pos = get_cursor_pos();
  for (auto top = GetTopWindow(nullptr); top; top = GetWindow(top, GW_HWNDNEXT))
  {
    if (!IsWindowVisible(top) || !Rect{ top }.contains(pos))
      continue;

    auto ex_style = static_cast<DWORD>(GetWindowLongPtrW(top, GWL_EXSTYLE));
    if (top == _fullscreen_window._handle || _blur_windows.contains(top) || (ex_style & WS_EX_TRANSPARENT))
      continue;

    if (_windows.contains(top))
      return top;

    return {};
  }

  return {};
}

}
