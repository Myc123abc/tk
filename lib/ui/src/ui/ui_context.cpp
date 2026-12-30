module;

#include <windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <chrono>
#include <cmath>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

module tk.ui.context;

import tk.error_handling;
import tk.clock;
import tk.renderer;
import tk.ui.input_system;
import tk.ui.config;
import tk.ui.text.config;
import tk.ui.text.engine;
import tk.window;

using namespace tk::renderer;
using namespace tk::window;

namespace tk::ui {

namespace {

constexpr auto Viewport_Zoom_Factor        = 1.1f;
constexpr auto Window_Active_Response_Time = 200ms;

}

auto is_caps_locked() noexcept -> bool
{
  return GetKeyState(VK_CAPITAL) & 0b1;
}

////////////////////////////////////////////////////////////////////////////////
///                             UIContext
////////////////////////////////////////////////////////////////////////////////

void UIContext::init() noexcept
{
  _frame_start.reset();
  _next_wakeup = TimePoint::max();
  _was_idle    = false;
  _delta_time  = {};
  _fullscreen_window = g_wnd_mgr.create_fullscreen_window();
  g_text_engine.init();
  FrameData::init();
}

void UIContext::destroy() noexcept
{
  g_text_engine.destroy();
  close_window();
  g_wnd_mgr.close_fullscreen_window();
}

auto UIContext::begin(StringID name, std::optional<float2> extent, std::optional<float2> pos, bool* is_closed, WindowConfig const& cfg, WindowContext* owner, bool modal) noexcept -> bool
{
  err_if(_call_begin, "begin is called but end not be called");
  if (!_frame_start) _frame_start = Clock::now();
  _call_begin           = true;
  _is_window_closed_ptr = is_closed;

  auto begin_measurement = [&]
  {
    auto cursor_pos = window::get_cursor_pos();
    auto monitor    = _wnd_ctx->init_pos
      ? window::Monitor{ Rect{ *_wnd_ctx->init_pos, *_wnd_ctx->init_pos + float2{ 1, 1 } } }
      : window::Monitor{ POINT{ cursor_pos.x, cursor_pos.y } };
    auto const initial_pos = _wnd_ctx->init_pos.value_or(float2{ cursor_pos.x, cursor_pos.y });
    // Measure parent and subwindow content in separate logical windows.
    auto const depth = _parent_windows.size();
    if (_measurement_windows.size() <= depth)
      _measurement_windows.resize(depth + 1);
    auto& measurement = _measurement_windows[depth];
    auto const initial_extent = _wnd_ctx->init_extent.value_or(float2{ 1, 1 });
    measurement.init_logical(initial_pos.x, initial_pos.y, initial_extent.x, initial_extent.y, monitor.scale());
    measurement.cfg()                       = cfg;
    _wnd                                    = &measurement;
    _wnd_ctx->monitor_work_rect             = monitor.work_rect();
    _wnd_ctx->content_bounds                = {};
    _wnd_ctx->auto_size_waiting_for_content = false;
  };

  auto const [it, inserted] = _wnd_ctxs.try_emplace(WindowKey{ owner, name });
  _wnd_ctx = &it->second;
  if (inserted)
  {
    _wnd_ctx->name          = name;
    _wnd_ctx->owner         = owner;
    _wnd_ctx->modal         = modal;
    _wnd_ctx->can_be_closed = is_closed;
    _wnd_ctx->auto_size     = !extent.has_value();
    _wnd_ctx->init_extent   = extent;
    _wnd_ctx->init_pos      = pos;
  }
  else
    err_if(_wnd_ctx->modal != modal, "window modality must stay the same while open");

  if (_wnd_ctx->handle)
    _wnd = g_wnd_mgr.get_window(_wnd_ctx->handle);
  else if (_wnd_ctx->init_extent && (!owner || owner->handle))
    create_current_window(_wnd_ctx->init_pos, *_wnd_ctx->init_extent, cfg);
  else
    begin_measurement();
  _wnd_ctx->is_called = true;
  _wnd_ctx->animation_timestamp.reset();

  update_window_config(cfg);

  if (is_closed)
    *is_closed = _wnd_ctx->is_closed;

  // fullscreen process
  fullscreen_process();

  _cursor_pos_on_window     = float2(_wnd->cursor_pos());
  _can_hover_current_window =
    _wnd->handle()                     &&
    IsWindowEnabled(_wnd->handle())    &&
    cursor_on_window == _wnd->handle() &&
    !_wnd->is_move_from_maximize()     &&
    Rect{ 0, 0, _wnd->width(), _wnd->height() }.contains(_cursor_pos_on_window);

  if (is_use_title_bar_now())
    set_render_pos(0, Title_Bar_Height);
  else
    set_render_pos(0, 0);

  _wnd->clear_interaction_areas();
  _wnd_ctx->frame_data.clear();
  if (_wnd_ctx->handle && cfg.background_color.a > 0)
    ui::set_background(cfg.background_color);
  if (_wnd->is_fullscreen())
    _wnd->add_move_invalid_area({ 0, 0, static_cast<LONG>(_wnd->width()), static_cast<LONG>(_wnd->height()) });
  return !_wnd_ctx->is_closed;
}

void UIContext::create_current_window(std::optional<float2> pos, float2 extent, WindowConfig const& cfg) noexcept
{
  auto const owner_handle = _wnd_ctx->owner ? _wnd_ctx->owner->handle : nullptr;
  _wnd_ctx->handle = g_wnd_mgr.create_window(pos, extent.x, extent.y, cfg, owner_handle);
  _wnd             = g_wnd_mgr.get_window(_wnd_ctx->handle);
  _wnd_handles.emplace(_wnd_ctx->handle, _wnd_ctx);

  if (_wnd_ctx->modal)
  {
    auto& owner = *_wnd_ctx->owner;
    if (++owner.modal_children == 1)
      EnableWindow(owner.handle, FALSE);
  }
}

void UIContext::begin_sub(StringID name, std::optional<float2> extent, std::optional<float2> pos, bool* is_closed, SubWindowConfig const& cfg) noexcept
{
  check_draw();
  err_if(draw_title_bar || !_scissor_area_stack.empty() || !_viewport_stack.empty() || _custom_transform_depth || !_id_stack.empty(),
    "begin_sub requires the parent window body and balanced drawing scopes");
  err_if(is_closed && is_closed == _is_window_closed_ptr, "begin_sub requires a separate is_closed flag");

  auto& parent = *_wnd_ctx;
  _parent_windows.push_back({ _wnd, &parent, _is_window_closed_ptr, _cursor_pos_on_window,
                              _can_hover_current_window, std::exchange(_user_title_bar_draw_func, {}),
                              std::exchange(_close_requested_handler, {}) });
  if (!pos) pos = float2(_wnd->pos()) + float2{ 24, 36 };
  _call_begin = false;
  begin(name, extent, pos, is_closed, cfg.window, &parent, cfg.modal);
}

void UIContext::end_sub() noexcept
{
  err_if(_parent_windows.empty(), "end_sub called without begin_sub");
  auto& parent = _parent_windows.back();

  end();

  _wnd                      = parent.window;
  _wnd_ctx                  = parent.context;
  _is_window_closed_ptr     = parent.is_window_closed_ptr;
  _cursor_pos_on_window     = parent.cursor_pos;
  _can_hover_current_window = parent.can_hover && IsWindowEnabled(_wnd_ctx->handle);
  _user_title_bar_draw_func = std::move(parent.title_bar);
  _close_requested_handler  = std::move(parent.close_requested_handler);
  _call_begin               = true;
  _parent_windows.pop_back();
}

void UIContext::update_window_config(WindowConfig const& cfg) noexcept
{
  if (!_wnd_ctx->handle)
  {
    _wnd->cfg() = cfg;
    return;
  }
  auto& wnd_cfg = _wnd->cfg();
  if (cfg.backdrop.style != ui::BackdropStyle::none)
  {
    if (_wnd_ctx->first_time_call) goto label_end;
    if (wnd_cfg.backdrop.style == ui::BackdropStyle::none)
      g_wnd_mgr.init_blur_window(_wnd_ctx->handle, cfg.backdrop);
    else
      g_wnd_mgr.update_blur_window(_wnd_ctx->handle, cfg.backdrop);
  }
  else
  {
    if (wnd_cfg.backdrop.style != ui::BackdropStyle::none)
      g_wnd_mgr.remove_blur_window(_wnd_ctx->handle);
  }
label_end:
  wnd_cfg = cfg;
}

void UIContext::fullscreen_process() noexcept
{
  if (_wnd_ctx->set_fullscreen)
  {
    // fullscreen window
    if (!_wnd->is_fullscreen())
      _wnd->fullscreen();
  }
  else
  {
    // restore window
    if (_wnd->is_fullscreen())
      _wnd->restore_fullscreen();
  }
}

void UIContext::end() noexcept
{
  err_if(!_call_begin, "begin is not called but end is called");
  err_if(!_scissor_area_stack.empty(), "scissor_area_begin is called but scissor_area_end not be called");
  err_if(!_viewport_stack.empty(), "viewport_begin is called but viewport_end not be called");
  err_if(_custom_transform_depth != 0, "transform_end not be called");
  err_if(!_id_stack.empty(), "push_id is called but pop_id not be called");
  if (_wnd_ctx->auto_size && !_wnd_ctx->handle && !_wnd_ctx->auto_size_waiting_for_content &&
      (!_wnd_ctx->owner || _wnd_ctx->owner->handle))
  {
    auto padding = _wnd->cfg().auto_size_padding;
    auto desired = _wnd_ctx->content_bounds.right_bottom() + float2{ std::max(0.f, padding.x), std::max(0.f, padding.y) };
    if (is_use_title_bar_now()) desired.y += Title_Bar_Height;

    auto max_extent = float2
    {
      (_wnd_ctx->monitor_work_rect.width()  - _wnd->shadow_thickness() * 2) / _wnd->scale(),
      (_wnd_ctx->monitor_work_rect.height() - _wnd->shadow_thickness() * 2) / _wnd->scale(),
    };
    desired.x = std::min(desired.x, max_extent.x);
    desired.y = std::min(desired.y, max_extent.y);

    auto const cfg = _wnd->cfg();
    create_current_window(_wnd_ctx->init_pos, desired, cfg);
    _wnd->cfg() = cfg;
  }
  if (_wnd_ctx->handle)
    _wnd_ctx->first_time_call = false;
  if (is_use_title_bar_now())
    add_title_bar();

  _wnd_ctx->handles_close_requests = static_cast<bool>(_close_requested_handler);
  if (std::exchange(_wnd_ctx->close_requested, false) && !_wnd_ctx->is_closed)
  {
    auto handler = std::exchange(_close_requested_handler, {});
    _wnd_ctx->is_closed = !handler || handler();
  }
  if (_is_window_closed_ptr && _wnd_ctx->is_closed)
    *_is_window_closed_ptr = true;
  if (_wnd_ctx->is_closed) request_animation_frame();

  _user_title_bar_draw_func = {};
  _close_requested_handler = {};
  _is_window_closed_ptr    = {};
  _call_begin              = {};
}

void UIContext::register_item(Rect rect) noexcept
{
  if (!_wnd_ctx || !_wnd_ctx->auto_size || !_wnd_ctx->first_time_call || rect.empty()) return;
  _wnd_ctx->content_bounds.expand(rect.left_top());
  _wnd_ctx->content_bounds.expand(rect.right_bottom());
}

void UIContext::draw_on_title_bar(std::move_only_function<void(float2)>&& func) noexcept
{
  err_if(!func, "draw_on_title_bar function is empty");
  err_if(static_cast<bool>(_user_title_bar_draw_func), "draw_on_title_bar can only be called once per window update");
  _user_title_bar_draw_func = std::move(func);
}

void UIContext::on_close_requested(std::move_only_function<bool()>&& handler) noexcept
{
  err_if(!handler, "on_close_requested handler is empty");
  err_if(static_cast<bool>(_close_requested_handler), "on_close_requested can only be called once per window update");
  _close_requested_handler = std::move(handler);
}

void UIContext::request_window_close(HWND handle) noexcept
{
  auto const it = _wnd_handles.find(handle);
  if (it == _wnd_handles.end()) return;

  auto& ctx = *it->second;
  request_animation_frame();
  if (ctx.handles_close_requests)
    ctx.close_requested = true;
  else
    ctx.is_closed = true;
}

void UIContext::check_draw() const noexcept
{
  err_if(!_call_begin, "not called begin to draw something");
}

void UIContext::close_window() noexcept
{
  auto closing = std::vector<std::pair<std::size_t, WindowKey>>{};
  for (auto const& [key, ctx] : _wnd_ctxs)
  {
    auto keep  = ctx.is_called;
    auto depth = 0uz;
    for (auto owner = ctx.owner; owner; owner = owner->owner)
    {
      keep &= owner->is_called;
      ++depth;
    }
    if (!keep) closing.emplace_back(depth, key);
  }

  // Retire owned windows before Windows destroys them with their owner.
  std::ranges::sort(closing, std::greater{}, &std::pair<std::size_t, WindowKey>::first);
  for (auto const& [depth, key] : closing)
  {
    auto const it = _wnd_ctxs.find(key);
    auto& ctx = it->second;
    if (ctx.handle)
    {
      if (ctx.modal)
      {
        auto& owner = *ctx.owner;
        if (--owner.modal_children == 0)
        {
          EnableWindow(owner.handle, TRUE);
          if (owner.is_called && GetForegroundWindow() == ctx.handle)
            SetActiveWindow(owner.handle);
        }
      }
      _wnd_handles.erase(ctx.handle);
      g_wnd_mgr.close_window(ctx.handle);
    }
    cursor_on_window = {};
    _wnd_ctxs.erase(it);
  }

  for (auto& ctx : _wnd_ctxs | std::views::values)
    ctx.is_called = false;
}

void UIContext::fullscreen_window() noexcept
{
  if (_wnd_ctx->set_fullscreen || _wnd->is_moving_or_resizing()) return;
  _wnd_ctx->set_fullscreen = true;
}

void UIContext::restore_fullscreen_window() noexcept
{
  if (!_wnd_ctx->set_fullscreen) return;
  _wnd_ctx->set_fullscreen = false;
}

void UIContext::preprocess_render() noexcept
{
  close_window();
  g_text_engine.update();
}

void UIContext::render() noexcept
{
  preprocess_render();

  // process window render datas
  for (auto& wnd_ctx : _wnd_ctxs | std::views::values)
  {
    if (!wnd_ctx.handle || (wnd_ctx.owner && !IsWindowVisible(wnd_ctx.handle))) continue;

    auto handle = wnd_ctx.handle;
    auto data   = &wnd_ctx.frame_data;

    _wnd = g_wnd_mgr.get_window(handle);
    data->set_aa_scale(_wnd->scale());

    if (!_wnd->is_resizing())
    {
      data->set_cull_rect(_wnd->content_rect());
      data->add_scissor_rect(_wnd->content_rect());
      if (!_wnd->is_fullscreen() && !_wnd->is_maximized())
        window_shadow_wireframe_process(wnd_ctx, *_wnd, _wnd->shadow_rect());
      data->build_render_cmds();
      g_renderer.submit({ .handle = handle, .frame_data = data, .redraw_mode = _wnd->cfg().redraw_mode });
    }
    else
    {
      if (wnd_ctx.need_clear)
      {
        wnd_ctx.need_clear = false;
        g_renderer.submit({ handle });
        g_renderer.need_vsync();
      }
      data->set_window_pos(_wnd->real_pos());
      data->set_cull_rect(_wnd->rect());
      data->add_scissor_rect(_wnd->rect());
      window_shadow_wireframe_process(wnd_ctx, *_wnd, _wnd->real_rect());
      data->build_render_cmds();
      if (_wnd->cfg().backdrop.style != ui::BackdropStyle::none)
        g_renderer.submit({ _fullscreen_window, data, handle, _wnd->rect() });
      else
        g_renderer.submit({ _fullscreen_window, data });
    }
  }
  if (_fullscreen_window_need_clear)
  {
    _fullscreen_window_need_clear = false;
    g_renderer.submit({ _fullscreen_window });
    g_renderer.need_vsync();
  }

  postprocess_render();
}

void UIContext::clear_state() noexcept
{
  mouse_down_window     = {};
  mouse_up_window       = {};
  mouse_down_window_pos = {};
  mouse_up_window_pos   = {};
  is_move_from_maximize = {};
  _btn_state            = {};
  is_last_mouse_up      = {};
}

void UIContext::clear_state_unfocused_window() noexcept
{
  clear_state();
  _dragging_viewport_id = {};
}

void UIContext::postprocess_render() noexcept
{
  g_input_sys.finish_text_input_frame();
  for (auto& window : _wnd_ctxs | std::views::values)
    std::erase_if(window.select_list_layouts, [this](auto const& entry) { return entry.second.last_frame != _frame_index; });
  auto cursor_pos = get_cursor_pos();

  // clear state
  _ids.clear();
  if (mouse_up_window_pos) clear_state();

  // update cursor hovered widget id
  if (!_hovered_widget_ids.empty())
  {
    // Hit testing resolves the topmost widget for the following frame.
    if (_prev_hovered_widget_id != _last_hovered_widget_id) request_animation_frame();
    _prev_hovered_widget_id = _last_hovered_widget_id;
    _hovered_widget_ids.clear();
  }

  // update mouse state
  auto mouse_left_button_state = g_input_sys[Key::Mouse_Left_Button];
  auto wnds                    = g_wnd_mgr.windows_view();
  if (cursor_on_window)
  {
    auto wnd = g_wnd_mgr.get_window(cursor_on_window);
    if (mouse_left_button_state == KeyState::down || mouse_left_button_state == KeyState::double_click)
    {
      mouse_down_window = wnd->handle();
      mouse_down_window_pos = wnd->cursor_pos();
      if (!is_move_from_maximize)
        is_move_from_maximize = wnd->is_move_from_maximize();
    }
    else if (mouse_left_button_state == KeyState::up)
    {
      // Buttons consume the release position during the next draw.
      request_animation_frame();
      mouse_up_window = wnd->handle();
      mouse_up_window_pos = wnd->cursor_pos();
    }
  }
  else if (mouse_left_button_state == KeyState::up && mouse_down_window_pos)
    clear_state();

  if (mouse_left_button_state == KeyState::up)
  {
    _dragging_viewport_id = {};
    if (_btn_state.scrollbar_grab_offset) _btn_state = {};
  }

  // update button state
  if (_btn_state.id)
  {
    if (!Rect{ _btn_state.left_top, _btn_state.right_bottom }.contains(cursor_pos))
      _btn_state.move_out = true;
  }

  // Clear unnecessary viewport infos
  for (auto it = _viewport_infos.begin(); it != _viewport_infos.end();)
  {
    auto& cnt = it->second.call_cnt;
    if (cnt == 0)
      it = _viewport_infos.erase(it);
    else
    {
      --cnt;
      ++it;
    }
  }
}

void UIContext::window_shadow_wireframe_process(WindowContext& wnd_ctx, Window const& wnd, Rect scissor_rect) noexcept
{
  auto const& cfg = wnd.cfg();
  if (!cfg.display_window_shadow && !cfg.wireframe_color)
    return;

  auto data = &wnd_ctx.frame_data;
  auto col  = float4{};

  auto get_wireframe_color = [&] -> std::optional<float4>
  {
    if (cfg.wireframe_color)
    {
      auto tmp_wnd_ctx = _wnd_ctx;
      _wnd_ctx = &wnd_ctx;

      auto color = cfg.wireframe_color.value();
      if (cfg.display_wireframe_only_active)
      {
        auto ratio = ping_pong(wnd.is_active(), generic_id("tk::ui::render::draw_wire_frame"), Window_Active_Response_Time);
        color.a = cfg.wireframe_color.value().a * ratio;
      }

      _wnd_ctx = tmp_wnd_ctx;

      return color;
    }
    return {};
  };

  data->set_window_shadow(scissor_rect, wnd.real_extent(), wnd.shadow_thickness(), {}, cfg.display_window_shadow ? 5 : 0, 15, get_wireframe_color());
}

auto UIContext::add_mouse_left_button_state(size_t id, float2 left_top, float2 right_bottom) noexcept -> bool
{
  check_draw();
  if (!_btn_state.id)
    _btn_state = { id, left_top + _wnd->pos(), right_bottom + _wnd->pos() };
  return _btn_state.id == id;
}

auto UIContext::is_cursor_move_out(size_t id) noexcept -> bool
{
  return _btn_state.id != id ? false : _btn_state.move_out;
}

void UIContext::render_on(float x, float y, std::move_only_function<void()>&& func) noexcept
{
  assert(func);
  auto org_pos = g_ctx.get_render_pos();
  g_ctx.set_render_pos(x, y);
  func();
  g_ctx.set_render_pos(org_pos.x - Window_Shadow_Thickness, org_pos.y - Window_Shadow_Thickness);
}

auto UIContext::is_hover_on(size_t id, Rect rc) noexcept -> bool
{
  if (!can_hover_current_window()) return false;

  auto const& wnd = window();
  rc = intersect(rc, { 0, 0, wnd->width(), wnd->height() });
  if (rc.empty()) return false;

  auto p = cursor_pos_on_window();
  if (!rc.adjust_right_bottom(float2(-1)).contains(p)) return false;

  _hovered_widget_ids.emplace(id);
  _last_hovered_widget_id = id;
  return id == _prev_hovered_widget_id;
}

auto UIContext::cursor_pos_for_widget() const noexcept -> float2
{
  check_draw();
  auto cursor = cursor_pos_on_window() / _wnd->scale();
  if (is_use_title_bar_now() && !draw_title_bar)
    cursor.y -= Title_Bar_Height;
  return cursor;
}

auto UIContext::widget_to_client(float2 pos) const noexcept -> float2
{
  pos = (pos + get_render_pos()) * _wnd->scale();
  if (!_viewport_stack.empty()) pos = _viewport_stack.back().transform * pos;
  return pos - _wnd->content_pos();
}

auto UIContext::client_to_widget(float2 pos) const noexcept -> float2
{
  pos += _wnd->content_pos();
  if (!_viewport_stack.empty())
    pos = _viewport_stack.back().transform.inverse().value_or(Matrix{}) * pos;
  return pos / _wnd->scale() - get_render_pos();
}

auto UIContext::register_widget(Rect rect, bool blocks_window_move) noexcept -> Rect
{
  check_draw();
  err_if(has_custom_transform(), "widgets cannot be used inside transform_beg()/transform_end()");
  register_item(rect);

  auto const hit = widget_client_rect(rect);
  if (blocks_window_move && !hit.empty())
    _wnd->add_move_invalid_area(hit);
  return hit;
}

auto UIContext::widget_client_rect(Rect rect) const noexcept -> Rect
{
  auto const scale  = _wnd->scale();
  auto const origin = get_render_pos() * scale - _wnd->content_pos();
  return widget_hit_rect(rect * scale + origin);
}

auto UIContext::widget_hit_rect(Rect rect) const noexcept -> Rect
{
  auto const window_rect = Rect{ 0, 0, _wnd->width(), _wnd->height() };
  if (!_viewport_stack.empty())
  {
    auto const& viewport    = _viewport_stack.back();
    auto const  content_pos = _wnd->content_pos();
    auto const  frame_rect  = rect + content_pos;
    rect = viewport.transform.transform_bounds(frame_rect) + -content_pos;
    rect = intersect(rect, viewport.interaction_rect);
  }

  rect = intersect(rect, window_rect);
  if (_scissor_area_stack.empty()) return rect;

  // Scissors use render coordinates, while widget hit tests use client coordinates.
  auto scissor_rect = _scissor_area_stack.back();
  if (_wnd->is_resizing())
    scissor_rect += -float2(_wnd->pos());
  else
    scissor_rect += -_wnd->content_pos();
  return intersect(rect, scissor_rect);
}

void UIContext::add_move_invalid_area(Rect rect) noexcept
{
  check_draw();

  if (is_use_title_bar_now() && !draw_title_bar)
    rect.adjust_left_top({ 0, Title_Bar_Height }).adjust_right_bottom({ 0, Title_Bar_Height });

  rect = widget_hit_rect(rect * _wnd->scale());
  auto clipped = intersect(rect, { 0, 0, static_cast<float>(_wnd->width()), static_cast<float>(_wnd->height()) });
  if (!clipped.empty())
    _wnd->add_move_invalid_area(clipped);
}

void UIContext::add_title_bar() noexcept
{
  auto btn_width   = Title_Bar_Button_Width;
  auto btn_height  = Title_Bar_Height;
  auto icon_width  = static_cast<float>(Title_Bar_Button_Icon_Width);
  auto icon_height = static_cast<float>(Title_Bar_Button_Icon_Height);

  auto is_active        = _wnd->is_active();
  auto value            = ping_pong(is_active, generic_id("tk::ui::update_title_bar_background_color"), Window_Active_Response_Time);
  auto background_color = lerp(0xffffffff, 0xeeeeeeff, value);

  auto btn_mouse_down_color       = 0xb0b0b0ff;
  auto btn_hovered_color          = is_active ? 0xcececeff : 0xddddddff;
  auto close_btn_mouse_down_color = 0xea6a75ff;
  auto close_btn_hovered_color    = is_active ? 0xe81123ff : 0xe81123ff;

  auto scale = _wnd->scale();
  auto w     = _wnd->width()  / scale;
  auto h     = _wnd->height() / scale;

  auto const& cfg          = _wnd->cfg();
  auto const show_maximize = cfg.display_maximize_button && !cfg.no_resize;
  auto const btn_count     = cfg.display_minimize_button + show_maximize + cfg.display_close_button;
  auto const buttons_x     = w - btn_width * btn_count;

  set_render_pos(0, 0);

  draw_title_bar = true;

  ui::rectangle({}, { w, btn_height }, background_color);
  ui::add_move_invalid_area({ 0, btn_height }, { w, h });

  // title bar, can be double click to maximize window
  if (button("tk::ui::title_bar", 0, 0, w, btn_height, false).double_click && !cfg.no_resize)
    _wnd->is_maximized() ? _wnd->restore() : _wnd->maximize();

  // user title bar draw
  if (_user_title_bar_draw_func)
    _user_title_bar_draw_func({ std::max(0.f, buttons_x), btn_height });

  auto const button_style = ButtonConfig
  {
    .color              = background_color,
    .hover_color        = btn_hovered_color,
    .click_color        = btn_mouse_down_color,
    .hover_in_duration  = 200ms,
    .hover_out_duration = 200ms,
  };

  // minimize button
  if (cfg.display_minimize_button && button("tk::ui::title_bar_minimize_button", buttons_x, 0, btn_width, btn_height, button_style, ButtonIconConfig{
    [] (float width, float height, Color col) { ui::line({ 0, height / 2 }, { width, height / 2 }, col, 1); }, icon_width, icon_height, 0x395063ff, 0x395063ff }))
    _wnd->minimize();

  // maximize / restore button
  auto const maximize_x = w - btn_width * (1 + cfg.display_close_button);
  if (show_maximize && button("tk::ui::title_bar_maximize_restore_button", maximize_x, 0, btn_width, btn_height, button_style, ButtonIconConfig{
    [&] (float width, float height, Color col)
    {
      if (_wnd->is_maximized())
      {
        auto padding_x = width / 5;
        auto padding_y = width / 5;
        ui::discard_beg([=] { ui::rectangle({ 0, padding_y }, { width - padding_x, height }); });
        ui::rectangle({ padding_x, 0 }, { width, height - padding_y }, col, 1);
        ui::discard_end();
        ui::rectangle({ 0, padding_y }, { width - padding_x, height }, col, 1);
      }
      else
        ui::rectangle({}, { width, height }, col, 1);
    },
    icon_width, icon_height, 0x395063ff, 0x395063ff }))
      _wnd->is_maximized() ? _wnd->restore() : _wnd->maximize();

  // close button
  auto close_style = button_style;
  close_style.hover_color = close_btn_hovered_color;
  close_style.click_color = close_btn_mouse_down_color;
  if (cfg.display_close_button && button("tk::ui::title_bar_close_button", w - btn_width, 0, btn_width, btn_height, close_style, ButtonIconConfig{
    [] (float width, float height, Color col)
    {
      ui::line({}, { width, height }, col);
      ui::line({ width, 0 }, { 0, height }, col);
    }, icon_width, icon_height, 0x395063ff, 0xffffffff }))
    _wnd_ctx->close_requested = true;

  if (btn_count)
    ui::add_move_invalid_area({ buttons_x, 0 }, { w, btn_height });
  draw_title_bar = false;
}

void UIContext::push_id(StringID name) noexcept
{
  check_draw();
  _id_stack.emplace_back(get_id(name));
}

void UIContext::pop_id() noexcept
{
  err_if(_id_stack.empty(), "pop_id called without push_id");
  _id_stack.pop_back();
}

auto UIContext::generic_id(StringID name) noexcept -> size_t
{
  return register_id(get_id(name));
}

auto UIContext::generic_id(StringID kind, StringLiteral label) noexcept -> size_t
{
  return register_id(get_id(kind, label.id()));
}

auto UIContext::register_id(size_t id) noexcept -> size_t
{
  err_if(!_ids.emplace(id).second, "cannot duplicate id");
  return id;
}

auto UIContext::get_tween(size_t id, Microseconds forward_dur, Microseconds reverse_dur, Tween::Ease ease) noexcept -> Tween*
{
  auto const [it, inserted] = _tweens.try_emplace(id);
  if (inserted)
    it->second.init(forward_dur, reverse_dur, {}, ease);
  return &it->second;
}

void UIContext::remove_tween(size_t id) noexcept
{
  err_if(!_tweens.contains(id), "remove an unexist color tween");
  _tweens.erase(id);
}

void UIContext::reset_tween(size_t id) noexcept
{
  if (_tweens.contains(id)) _tweens[id].reset();
}

auto UIContext::ping_pong(bool b, size_t id, Microseconds forward_dur, Microseconds reverse_dur, Tween::Ease ease) noexcept -> double
{
  Tween* tween = nullptr;
  if (b)
    tween = get_tween(id, forward_dur, reverse_dur, ease);
  else
  {
    auto const it = _tweens.find(id);
    if (it == _tweens.end()) return 0.;
    tween = &it->second;
  }

  if (b)
  {
    if (!tween->is_finished())
    {
      if (tween->is_reversed())
        tween->reverse();
      tween->start();
    }
  }
  else
  {
    if (tween->is_finished())
    {
      tween->reverse();
      tween->start();
    }
    else if (tween->is_started() && !tween->is_reversed())
      tween->reverse();
  }

  tween->update();

  auto value = tween->get();

  if (tween->is_finished() && tween->is_reversed())
    g_ctx.remove_tween(id);

  return value;
}

auto UIContext::image(std::string_view path, float2 left_top, float2 right_bottom, uint8 alpha, std::optional<ImageConfig> cfg) noexcept -> std::expected<void, ImageLoadErrorType>
{
  check_draw();

  auto res = g_img_mgr.try_load(path, right_bottom.x - left_top.x, right_bottom.y - left_top.y);
  if (res)
  {
    auto img = res.value();
    std::array<float2, 4> uvs{ { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } } };
    if (cfg)
    {
      if (cfg->blur_cfg.is<ImageConfig::Blur>())
      {
        auto ext  = right_bottom - left_top;
        auto blur = cfg->blur_cfg.get<ImageConfig::Blur>();
        img = g_img_mgr.blur(img, ext, blur.sigma, blur.cnt);
        uvs[2]   = ext / g_img_mgr[img].extent();
        uvs[1].x = uvs[2].x;
        uvs[3].y = uvs[2].y;
      }
    }
    if (cfg && cfg->rounding_cfg && cfg->rounding_cfg->radius > 0)
      frame_data()->add_image_rounded(img, left_top, right_bottom, alpha, uvs, cfg->rounding_cfg->radius, cfg->rounding_cfg->flags);
    else
      frame_data()->add_image(img, left_top, right_bottom, alpha, uvs);
    return {};
  }
  return std::unexpected(res.error());
}

auto UIContext::text(StringLiteral text, float2 pos, float size, Color inner_color, TextConfig const& cfg, std::optional<size_t> id, std::span<TextStyleRange const> styles) noexcept -> TextResult
{
  assert(!text.empty());
  check_draw();

  auto draw_scale    = size / FT_Pixel_Size;
  auto scale         = draw_scale / _wnd->scale();
  auto tracking      = cfg.tracking / scale;
  auto limit         = cfg.limit_len / scale;
  auto result_handle = g_text_engine.parse(text, cfg.family, cfg.style, cfg.direction, tracking, limit, cfg.language, styles);
  auto const& result = g_text_engine.get_parse_result(result_handle);
  if (_wnd_ctx->auto_size && _wnd_ctx->first_time_call && !result.generate_complete())
    _wnd_ctx->auto_size_waiting_for_content = true;
  auto ascender      = result.ascender * scale;
  auto extent        = result.extent   * scale;

  if (inner_color.a)
  {
    auto fallback = std::optional<FrameData::TextFallback>{};
    if (id)
      fallback = FrameData::TextFallback{ *id, get_text_id(text, cfg.family, cfg.style, cfg.direction, tracking, limit, cfg.language, styles) };
    frame_data()->add_text(result_handle, pos, draw_scale, inner_color, cfg.outer_color, cfg.outline_width * _wnd->scale(), cfg.pos_as_baseline, fallback);
  }

  return { extent, ascender };
}

auto UIContext::get_text_bounding_rect(StringLiteral text, float size, TextConfig const& cfg) noexcept -> std::optional<Rect>
{
  assert(!text.empty());
  check_draw();
  auto const scale = size / FT_Pixel_Size / _wnd->scale();
  if (auto res = g_text_engine.get_bounding_rect(text, cfg.family, cfg.style, cfg.direction, cfg.tracking / scale, cfg.limit_len / scale, cfg.language))
    return res.value() * (size / FT_Pixel_Size / _wnd->scale());
  return {};
}

auto SelectListLayout::get(std::span<StringLiteral const> items, SelectListConfig const& cfg) noexcept -> TextLayout&
{
  auto const padding_y     = cfg.padding.y + cfg.padding.w;
  auto const revision      = g_text_engine.parse_revision();
  auto const items_changed = !std::ranges::equal(items, _label_ids, {}, &StringLiteral::id);
  if (!items_changed && _family == cfg.family && _style == cfg.style && _alignment == cfg.align &&
      _text_size == cfg.text_size && _width == cfg.width && _padding_y == padding_y && _parse_revision == revision)
    return _layout;

  if (items_changed)
  {
    _labels.clear();
    _label_ids.clear();
    _labels.reserve(items.size());
    _label_ids.reserve(items.size());
    for (auto item : items)
    {
      _labels.emplace_back(item.view());
      _label_ids.push_back(item.id());
    }
  }

  auto labels = std::vector<StringLiteral>{};
  labels.reserve(_labels.size());
  for (auto const& label : _labels) labels.emplace_back(label);
  _layout = TextLayout{ labels, cfg.family, cfg.style };
  _layout.adjust_size(cfg.text_size).set_padding_y(padding_y)
    .alignment(cfg.align, TextLayout::Direction::vertical, {}, cfg.width);
  _family         = cfg.family;
  _style          = cfg.style;
  _alignment      = cfg.align;
  _text_size      = cfg.text_size;
  _width          = cfg.width;
  _padding_y      = padding_y;
  _parse_revision = revision;
  return _layout;
}

void UIContext::render(TextLayout const& layout, std::optional<Rect> clip_rect, size_t first, size_t count) noexcept
{
  check_draw();
  auto const dpi_scale  = _wnd->scale();
  auto const scale      = dpi_scale * layout.scale();
  auto const layout_pos = layout.pos() + _wnd_ctx->render_pos;
  for (auto const& [text, text_pos, _, handle, ignore] : std::span{ layout.texts() }.subspan(first, count))
  {
    if (ignore || !layout.color().a) continue;
    auto const h = std::bit_cast<TextEngine::TextParseResultHandle>(handle);
    frame_data()->add_text(h, (layout_pos + text_pos) * dpi_scale, scale, layout.color(), layout.outer_color(), layout.outline_width() * dpi_scale, false, {}, clip_rect);
  }
}

void UIContext::request_wakeup_after(Microseconds delay) noexcept
{
  if (delay <= 0us) return request_animation_frame();
  if (_next_wakeup == TimePoint::min()) return;

  auto const now = Clock::now();
  if (delay <= std::chrono::duration_cast<Microseconds>(TimePoint::max() - now))
    _next_wakeup = std::min(_next_wakeup, now + delay);
}

auto UIContext::get_wait_time(Milliseconds limit) const noexcept -> Microseconds
{
  if (limit <= 0ms || _next_wakeup == TimePoint::min()) return 0us;
  auto const maximum = limit > std::chrono::duration_cast<Milliseconds>(Microseconds::max())
    ? Microseconds::max() : Microseconds{ limit };
  if (_next_wakeup == TimePoint::max()) return maximum;

  auto const now = Clock::now();
  if (_next_wakeup <= now) return 0us;
  return std::min(maximum, std::chrono::ceil<Microseconds>(_next_wakeup - now));
}

void UIContext::postprocess(bool idle) noexcept
{
  _next_wakeup = TimePoint::max();
  _was_idle    = idle;
  g_text_engine.postprocess();

  // tk::update() ends here, after presentation. Share one delta across the next frame.
  auto const now = Clock::now();
  _delta_time  = std::chrono::duration_cast<Microseconds>(now - _frame_start.value_or(now));
  _frame_start = now;
  ++_frame_index;
}

void UIContext::scissor_area_begin(Rect rect) noexcept
{
  auto const is_resizing = _wnd->is_resizing();
  auto const content_rect = is_resizing ? _wnd->rect() : _wnd->content_rect();
  auto const current_rect = _scissor_area_stack.empty() ? content_rect : _scissor_area_stack.back();
  frame_data()->add_scissor_rect(current_rect);

  if (!_viewport_stack.empty())
  {
    auto const& viewport = _viewport_stack.back();
    rect = rect == viewport.rect ? viewport.screen_rect : viewport.transform.transform_bounds(rect);
  }
  if (is_resizing) rect += _wnd->real_pos();
  rect = intersect(rect, current_rect);
  rect = Rect{ rect.to_RECT() };
  _scissor_area_stack.emplace_back(rect);
  frame_data()->cull_rect_beg(rect);
}

void UIContext::scissor_area_end() noexcept
{
  assert(!_scissor_area_stack.empty());
  frame_data()->cull_rect_end();
  frame_data()->add_scissor_rect(_scissor_area_stack.back());
  _scissor_area_stack.pop_back();
}

void UIContext::viewport_begin(StringID name, Rect rect) noexcept
{
  auto const parent_transform = _viewport_stack.empty() ? Matrix{} : _viewport_stack.back().transform;
  auto const screen_rect      = parent_transform.transform_bounds(rect);
  auto       cull_rect        = screen_rect;
  if (_wnd->is_resizing())
    cull_rect += _wnd->real_pos();
  frame_data()->cull_rect_beg(cull_rect);

  auto id = generic_id(name);

  auto& info = _viewport_infos[id];
  info.call_cnt += 1;

  // Because viewport operation only run on non-resizing window,
  // so we not need to process resizing process for rect.

  auto const content_pos      = _wnd->content_pos();
  auto       interaction_rect = screen_rect + -content_pos;
  if (!_viewport_stack.empty())
    interaction_rect = intersect(interaction_rect, _viewport_stack.back().interaction_rect);
  auto const is_hovered = is_hover_on(id, interaction_rect);

  auto const cursor_pos        = _cursor_pos_on_window + content_pos;
  auto const parent_inverse    = parent_transform.inverse().value_or(Matrix{});
  auto const parent_cursor_pos = parent_inverse * cursor_pos;

  auto mouse_state = g_input_sys[Key::Mouse_Left_Button];
  if (!_dragging_viewport_id && is_hovered && mouse_state == KeyState::down)
    _dragging_viewport_id = id;
  if (_dragging_viewport_id == id)
  {
    auto const previous_cursor_pos = cursor_pos - float2(g_input_sys.mouse_move_delta());
    info.offset += parent_cursor_pos - parent_inverse * previous_cursor_pos;
  }

  if (is_hovered && _wnd->is_active())
  {
    auto wheel_delta = g_input_sys.mouse_wheel_delta();
    if (wheel_delta)
    {
      auto scale_ratio   = std::pow(Viewport_Zoom_Factor, wheel_delta);
      auto new_scale     = std::min(info.scale * scale_ratio, Viewport_Max_Scale);
      auto applied_ratio = new_scale / info.scale;
      info.offset = parent_cursor_pos + (info.offset - parent_cursor_pos) * applied_ratio;
      info.scale  = new_scale;
    }
  }

  auto const viewport_transform = Matrix::ScaleTranslate(info.scale, info.offset);
  auto const using_transform    = !viewport_transform.empty();
  if (using_transform)
    frame_data()->transform_beg(viewport_transform);

  _viewport_stack.emplace_back(ViewportScope
  {
    .rect             = rect,
    .screen_rect      = screen_rect,
    .interaction_rect = interaction_rect,
    .transform        = viewport_transform * parent_transform,
    .using_transform  = using_transform,
  });
}

void UIContext::viewport_end()
{
  err_if(_viewport_stack.empty(), "viewport_begin is not called but viewport_end is called");
  if (_viewport_stack.back().using_transform)
    frame_data()->transform_end();
  _viewport_stack.pop_back();
  frame_data()->cull_rect_end();
}

}
