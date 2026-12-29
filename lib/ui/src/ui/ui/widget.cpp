module;

#include <algorithm>
#include <cassert>
#include <cmath>
#include <functional>
#include <span>

module tk.ui;

import :animation;
import :common;
import :geometry;
import :input;
import :scrollbar;
import :ui.util;
import :text;
import :text_layout;
import :widget;
import tk.base;
import tk.flag;
import tk.hash;
import tk.rect;
import tk.renderer;
import tk.string_id;
import tk.ui.context;
import tk.ui.input_system;
import tk.window;

using namespace tk;
using namespace tk::ui;
using namespace tk::renderer;
using namespace tk::window;

namespace {

auto is_click_on(float2 left_top, float2 right_bottom) noexcept -> bool
{
  ui::g_ctx.check_draw();
  auto window = ui::g_ctx.window();
  if (!window->is_active()             ||
		   window->is_moving_or_resizing() ||
      !ui::g_ctx.mouse_down_window_pos  ||
      !ui::g_ctx.mouse_up_window_pos    ||
       ui::g_ctx.mouse_down_window != ui::g_ctx.mouse_up_window) return false;
  auto rc = Rect{ left_top, right_bottom };
  return !ui::g_ctx.is_move_from_maximize               &&
          rc.contains(ui::g_ctx.mouse_down_window_pos.value()) &&
          rc.contains(ui::g_ctx.mouse_up_window_pos.value());
}

void draw_check_box(float2 pos, float extent, Color color, bool is_checked, ButtonState const& state, CheckBoxConfig const& cfg) noexcept
{
  auto outer_color = state.hovered ? cfg.hover_color.value_or(color) : color;
  if (state.hovered && state.down)
    outer_color = cfg.click_color.value_or(outer_color);
  rectangle(pos, pos + extent, outer_color, cfg.thickness);

  if (!is_checked) return;

  auto thickness   = cfg.thickness + cfg.inset;
  auto inner_color = cfg.inner_color.value_or(color);
  if (state.hovered)
    inner_color = state.down
      ? cfg.click_inner_color.value_or(inner_color)
      : cfg.hover_inner_color.value_or(inner_color);
  rectangle(pos + thickness, pos + extent - thickness, inner_color);
}

}

namespace tk::ui {

auto button(size_t id, float x, float y, float width, float height, bool blocks_window_move = true) noexcept -> ButtonState
{
  assert(std::isfinite(x) && std::isfinite(y) && std::isfinite(width) && std::isfinite(height) && width > 0 && height > 0);

  auto const rect         = ui::g_ctx.register_widget({ x, y, x + width, y + height }, blocks_window_move);
  auto const left_top     = rect.left_top();
  auto const right_bottom = rect.right_bottom();

  auto is_last_mouse_down_id = ui::g_ctx.is_last_mouse_down_id(id);
  if (rect.empty() && !is_last_mouse_down_id) return {};

  auto mouse_left_button_state = get_key(Key::Mouse_Left_Button);

  // when cursor hover on it, it will change color to hovered color
  auto is_hovered  = ui::g_ctx.is_hover_on(id, left_top, right_bottom) && g_wnd_mgr.is_normal_cursor();
  auto is_move_out = ui::g_ctx.is_cursor_move_out(id);
  auto is_down     = is_last_mouse_down_id && mouse_left_button_state.has_down();
  if (is_hovered && (ui::g_ctx.is_last_mouse_up ? false : ui::g_ctx.mouse_down_window_pos.has_value()))
  {
    is_last_mouse_down_id = ui::g_ctx.add_mouse_left_button_state(id, left_top, right_bottom);
    is_down    = is_last_mouse_down_id && mouse_left_button_state.has_down();
    is_hovered = is_down                                                                         &&
                 !is_move_out                                                                    &&
                 Rect{ left_top, right_bottom }.contains(ui::g_ctx.mouse_down_window_pos.value()) &&
                 ui::g_ctx.mouse_down_window == ui::g_ctx.window()->handle();
  }

  auto clicked      = is_hovered && is_last_mouse_down_id && is_click_on(left_top, right_bottom) && !is_move_out;
  auto double_click = is_hovered && mouse_left_button_state.state == KeyState::double_click;
  auto dragged      = is_last_mouse_down_id && mouse_left_button_state.state == KeyState::up;

  return { clicked, double_click, is_hovered, is_move_out, is_down, dragged };
}

auto button(StringID name, float x, float y, float width, float height, bool blocks_window_move) noexcept -> ButtonState
{
  return button(ui::g_ctx.generic_id(name), x, y, width, height, blocks_window_move);
}

static auto draw_button(size_t id, float x, float y, float width, float height, ButtonConfig const& cfg) noexcept -> ButtonState
{
  auto state = button(id, x, y, width, height);

  auto value = ui::g_ctx.ping_pong(state.hovered, id, cfg.hover_in_duration, cfg.hover_out_duration);
  if (cfg.click_color.a && state.move_out) ui::g_ctx.reset_tween(id);
  auto color = lerp(cfg.color, cfg.hover_color, value);

  if (cfg.click_color.a && state.hovered)
  {
    auto state = g_input_sys[Key::Mouse_Left_Button];
    if (state.contains(KeyState::down) || state == KeyState::press)
      color = cfg.click_color;
  }
  ui::rectangle({ x, y }, { x + width, y + height }, color);
  return state;
}

auto button(StringID name, float x, float y, float width, float height, ButtonConfig const& cfg) noexcept -> ButtonState
{
  return draw_button(g_ctx.generic_id(name), x, y, width, height, cfg);
}

static auto draw_text_button(size_t id, StringLiteral label, float2 pos, float2 extent, float text_size, Color text_color, ButtonConfig const& cfg) noexcept -> ButtonState
{
  auto const state       = draw_button(id, pos.x, pos.y, extent.x, extent.y, cfg);
  auto const text_extent = text(label, text_size).extent;
  text(label, pos + (extent - text_extent) * .5f, text_size, text_color);
  return state;
}

auto button_text(StringID name, StringLiteral label, float2 pos, float2 extent, float text_size, Color text_color, ButtonConfig const& cfg) noexcept -> ButtonState
{
  return draw_text_button(g_ctx.generic_id(name), label, pos, extent, text_size, text_color, cfg);
}

auto button_text(StringLiteral label, float2 pos, float2 extent, float text_size, Color text_color, ButtonConfig const& cfg) noexcept -> ButtonState
{
  return draw_text_button(g_ctx.generic_id("tk::ui::button_text", label), label, pos, extent, text_size, text_color, cfg);
}

auto button(StringID name, float x, float y, float width, float height, ButtonConfig const& cfg, ButtonIconConfig const& icon_cfg) noexcept -> ButtonState
{
  auto id    = ui::g_ctx.generic_id(name);
  auto state = button(id, x, y, width, height);

  auto value = ui::g_ctx.ping_pong(state.hovered, id, cfg.hover_in_duration, cfg.hover_out_duration);
  if (cfg.click_color.a && state.move_out) ui::g_ctx.reset_tween(id);
  auto button_color = lerp(cfg.color, cfg.hover_color, value);

  // when mouse down, color also change
  if (cfg.click_color.a && state.hovered)
  {
    auto state = g_input_sys[Key::Mouse_Left_Button];
    if (state.contains(KeyState::down) || state == KeyState::press)
      button_color = cfg.click_color;
  }

  // draw button
  ui::rectangle({ x, y }, { x + width, y + height }, button_color);

  // draw icon
  if (icon_cfg.update_func)
  {
    auto const icon_color = lerp(icon_cfg.color, icon_cfg.hover_color, value);
    auto       x_offset   = (width  - icon_cfg.width)  / 2;
    auto       y_offset   = (height - icon_cfg.height) / 2;

    auto scale  = ui::g_ctx.window()->scale();
    auto icon_x = std::round((x + x_offset) * scale) / scale;
    auto icon_y = std::round((y + y_offset) * scale) / scale;

    ui::g_ctx.render_on(icon_x, icon_y, [&]
    {
      icon_cfg.update_func(icon_cfg.width, icon_cfg.height, icon_color);
    });
  }

  return state;
}

static auto update_check_box(size_t id, float2 pos, float extent, float hit_width, bool& is_checked, CheckBoxConfig const& cfg) noexcept -> ButtonState
{
  auto state = button(id, pos.x, pos.y, hit_width, extent);
  if (state) is_checked = !is_checked;
  draw_check_box(pos, extent, cfg.color, is_checked, state, cfg);
  return state;
}

auto check_box(StringID name, float2 pos, float extent, bool& is_checked, CheckBoxConfig const& cfg) noexcept -> bool
{
  update_check_box(g_ctx.generic_id(name), pos, extent, extent, is_checked, cfg);
  return is_checked;
}

static auto draw_labeled_check_box(size_t id, StringLiteral label, float2 pos, bool& is_checked, CheckBoxConfig const& cfg) noexcept -> float2
{
  auto const text_extent = ui::text(label, cfg.text_size).extent;
  auto const text_offset = text_extent.y + cfg.text_spacing;
  auto const width       = text_offset + text_extent.x;
  auto const hit_width   = cfg.is_text_clickable && text_extent.x > 0 ? std::max(text_extent.y, width) : text_extent.y;
  auto const state       = update_check_box(id, pos, text_extent.y, hit_width, is_checked, cfg);

  auto text_color = state.hovered ? cfg.hover_text_color.value_or(cfg.text_color) : cfg.text_color;
  if (state.hovered && state.down)
    text_color = cfg.click_text_color.value_or(text_color);
  ui::text(label, pos + float2{ text_offset, 0 }, cfg.text_size, text_color);
  return { width, text_extent.y };
}

auto check_box(StringID name, StringLiteral label, float2 pos, bool& is_checked, CheckBoxConfig const& cfg) noexcept -> float2
{
  return draw_labeled_check_box(g_ctx.generic_id(name), label, pos, is_checked, cfg);
}

auto check_box(StringLiteral label, float2 pos, bool& is_checked, CheckBoxConfig const& cfg) noexcept -> float2
{
  return draw_labeled_check_box(g_ctx.generic_id("tk::ui::check_box", label), label, pos, is_checked, cfg);
}

auto SliderConfig::CircleKnob(float bar_thickness, float radius, Color color, Color hover_color) noexcept -> DrawConfig
{
  return { bar_thickness, { radius, radius }, color, hover_color,
    [](float2 pos, float2 ext, Color col) { circle(pos + ext / 2, ext.x / 2, col); } };
}

auto SliderConfig::RectKnob(float bar_thickness, float2 ext, Color color, Color hover_color, float rounding) noexcept -> DrawConfig
{
  return { bar_thickness, ext, color, hover_color,
    [rounding](float2 pos, float2 ext, Color col) { rectangle(pos, pos + ext, col, {}, rounding); } };
}

auto slider(StringID name, float x, float y, float width, float height, float beg, float end, float& v, SliderConfig const& cfg) noexcept -> bool
{
  // promise valid arguments
  assert(std::isfinite(beg) && std::isfinite(end) && beg < end && width > 0 && height > 0);
  assert(cfg.vertical ? height > width : width > height);

  // set valid slider value
  v = std::clamp(v, beg, end);

  // main axis is the sliding direction, cross axis is the bar thickness direction
  auto main_len  = cfg.vertical ? height : width;
  auto cross_len = cfg.vertical ? width  : height;

  // get draw config
  auto knob_len         = 0.f;
  auto bar_thickness    = cross_len;
  auto has_knob         = cfg.draw_cfg.has_value();
  auto knob_color       = Color{};
  auto knob_hover_color = Color{};
  if (has_knob)
  {
    assert(cfg.draw_cfg->bar_thickness > 0 && cfg.draw_cfg->bar_thickness <= cross_len);
    assert(cfg.draw_cfg->knob_extent.x > 0 && cfg.draw_cfg->knob_extent.y > 0);
    assert((cfg.vertical ? cfg.draw_cfg->knob_extent.y : cfg.draw_cfg->knob_extent.x) < main_len);
    assert(cfg.draw_cfg->knob_draw);

    knob_len         = cfg.vertical ? cfg.draw_cfg->knob_extent.y : cfg.draw_cfg->knob_extent.x;
    bar_thickness    = cfg.draw_cfg->bar_thickness;
    knob_color       = cfg.draw_cfg->knob_color;
    knob_hover_color = cfg.draw_cfg->knob_hover_color;
  }

  // get base values
  auto ratio    = (v - beg) / (end - beg);
  auto len      = main_len - knob_len;
  auto offset   = len * ratio;
  auto left_top = cfg.vertical
    ? float2{ x + (width - bar_thickness) / 2, y + knob_len / 2 }
    : float2{ x + knob_len / 2, y + (height - bar_thickness) / 2 };
  auto rounding = cfg.rounding ? bar_thickness / 2 : 0.f;

  // default: horizontal grows left to right, vertical grows bottom to top; reverse flips it
  auto grow_from_min = cfg.vertical == cfg.reverse;
  auto get_knob_pos  = [&](float offset)
  {
    auto main_pos = grow_from_min ? offset : len - offset;
    return cfg.vertical ? float2{ x, y + main_pos } : float2{ x + main_pos, y };
  };

  // get bar and knob button states
  auto knob_pos   = get_knob_pos(offset);
  auto knob_state = ButtonState{};
  auto bar_state  = cfg.is_bar_clickable ? button(name, x, y, width, height) : ButtonState{};
  if (has_knob)
  {
    if (cfg.vertical)
      knob_pos.x = x + (width - cfg.draw_cfg->knob_extent.x) / 2;
    else
      knob_pos.y = y + (height - cfg.draw_cfg->knob_extent.y) / 2;
    knob_state = button(StringID{ hash(name, 0) }, knob_pos.x, knob_pos.y, cfg.draw_cfg->knob_extent.x, cfg.draw_cfg->knob_extent.y);
  }

  // get result color
  auto bar_color      = cfg.bar_color;
  auto progress_color = cfg.progress_color;
  if (bar_state.hovered)
  {
    bar_color = cfg.bar_hover_color;
    if (cfg.progress_hover_color.a)
      progress_color = cfg.progress_hover_color;
  }
  if (knob_state.hovered) knob_color = knob_hover_color;

  // process mouse down
  if (knob_state.down || bar_state.down)
  {
    knob_color = knob_hover_color;
    auto cursor    = ui::g_ctx.cursor_pos_for_widget();
    auto t         = cfg.vertical ? (cursor.y - y - knob_len / 2) / len : (cursor.x - x - knob_len / 2) / len;
    auto cur_ratio = std::clamp(grow_from_min ? t : 1.f - t, 0.f, 1.f);
    v = beg + cur_ratio * (end - beg);
    ratio  = cur_ratio;
    offset = len * ratio;
    auto pos = get_knob_pos(offset);
    if (cfg.vertical) knob_pos.y = pos.y;
    else              knob_pos.x = pos.x;
  }

  // draw progress
  auto right_bottom = left_top + (cfg.vertical ? float2{ bar_thickness, len } : float2{ len, bar_thickness });
  if (progress_color.a)
  {
    auto progress_len = len * ratio;
    rectangle(left_top, right_bottom, bar_color, {}, rounding);
    auto progress_lt = left_top;
    auto progress_rb = right_bottom;
    auto flags       = Flag<CornerFlag>{};
    if (cfg.vertical)
    {
      if (grow_from_min) { progress_rb.y = left_top.y + progress_len;     flags = CornerFlag::top;    }
      else               { progress_lt.y = right_bottom.y - progress_len; flags = CornerFlag::bottom; }
    }
    else
    {
      if (grow_from_min) { progress_rb.x = left_top.x + progress_len;     flags = CornerFlag::left;   }
      else               { progress_lt.x = right_bottom.x - progress_len; flags = CornerFlag::right;  }
    }
    rectangle(progress_lt, progress_rb, progress_color, {}, rounding, progress_len == len ? CornerFlag::all : flags);
  }
  else
    rectangle(left_top, right_bottom, bar_color, {}, rounding);

  // draw knob
  if (has_knob)
    cfg.draw_cfg->knob_draw(knob_pos, cfg.draw_cfg->knob_extent, knob_color);

  return knob_state.dragged || bar_state.dragged;
}

auto scrollbar(StringID name, float2 pos, float track_length, float viewport_size, float content_size,
  float& offset, ScrollbarAxis axis, ScrollbarConfig const& cfg, bool area_hovered) noexcept -> bool
{
  auto const previous   = offset;
  auto const max_offset = std::max(0.f, content_size - viewport_size);
  offset = std::clamp(offset, 0.f, max_offset);
  if (max_offset == 0.f || viewport_size <= 0.f || track_length <= 0.f || cfg.thickness <= 0.f)
    return offset != previous;

  auto const vertical     = axis == ScrollbarAxis::vertical;
  auto const extent       = vertical ? float2{ cfg.thickness, track_length } : float2{ track_length, cfg.thickness };
  auto const min_thumb    = std::clamp(cfg.min_thumb_length, 0.f, std::max(0.f, track_length - 1.f));
  auto const thumb_length = std::max(min_thumb, track_length * (viewport_size / content_size));
  auto const travel       = track_length - thumb_length;
  auto const id           = g_ctx.generic_id(name);
  auto const hit          = g_ctx.register_widget({ pos, pos + extent });
  auto const hovered      = g_ctx.is_hover_on(id, hit) && g_wnd_mgr.is_normal_cursor();
  auto const along_track  = [&](float2 client_pos)
  {
    auto const point = g_ctx.client_to_widget(client_pos) - pos;
    return vertical ? point.y : point.x;
  };
  auto       thumb_start = (offset / max_offset) * travel;
  auto const window      = g_ctx.window();
  auto const click       = float2{ g_input_sys.text_click_pos };
  if (travel > 0.f && window->handle() && g_input_sys.text_click_window == window->handle() &&
      window->is_active() && !window->is_moving_or_resizing() && hit.contains(click) &&
      g_ctx.add_mouse_left_button_state(id, hit.left_top(), hit.right_bottom()))
  {
    auto const relative = along_track(click) - thumb_start;
    g_ctx.scrollbar_grab_offset() = relative >= 0.f && relative <= thumb_length ? relative : thumb_length / 2.f;
  }

  auto const  captured      = g_ctx.is_last_mouse_down_id(id) && g_ctx.scrollbar_grab_offset().has_value();
  auto const  mouse         = get_key(Key::Mouse_Left_Button);
  auto const  dragging      = captured && mouse.has_down();
  auto const& release       = g_input_sys.left_mouse_release();
  auto const  released_here = release && release->window == window->handle();
  if (travel > 0.f && captured && (dragging || (mouse.state == KeyState::up && released_here)))
  {
    auto const pointer = along_track(released_here ? float2{ release->pos } : g_ctx.cursor_pos_on_window());
    thumb_start = std::clamp(pointer - *g_ctx.scrollbar_grab_offset(), 0.f, travel);
    offset      = (thumb_start / travel) * max_offset;
  }

  auto const visibility  = static_cast<float>(g_ctx.ping_pong(area_hovered || hovered || dragging, id, cfg.reveal_duration, cfg.hide_duration));
  auto const tint_id     = g_ctx.get_id(name, StringID{ "scrollbar_tint" });
  auto const tint        = static_cast<float>(g_ctx.ping_pong(hovered || dragging, tint_id, cfg.darken_duration, cfg.lighten_duration));
  auto       track_color = cfg.track_color;
  track_color.a *= visibility;
  auto thumb_color = cfg.thumb_active_color;
  if (!dragging)
  {
    thumb_color    = lerp(cfg.thumb_color, cfg.thumb_hover_color, tint);
    thumb_color.a *= std::lerp(std::clamp(cfg.idle_thumb_opacity, 0.f, 1.f), 1.f, visibility);
  }
  auto const thumb_pos  = pos + (vertical ? float2{ 0, thumb_start } : float2{ thumb_start, 0 });
  auto const thumb_size = vertical ? float2{ cfg.thickness, thumb_length } : float2{ thumb_length, cfg.thickness };
  if (track_color.a) rectangle(pos, pos + extent, track_color);
  if (thumb_color.a) rectangle(thumb_pos, thumb_pos + thumb_size, thumb_color, 0.f, cfg.thickness / 2.f);
  return offset != previous;
}

auto select_list(StringID name, float2 pos, std::span<StringLiteral const> items, int& selected, SelectListConfig const& cfg) noexcept -> SelectListState
{
  if (items.empty() && !(cfg.max_height > 0.f)) return {};
  g_ctx.check_draw();
  auto offset = cfg.max_height > 0.f ? &g_ctx.scroll_offset(g_ctx.get_id(name, StringID{ "select_list_scroll" })).y : nullptr;
  if (items.empty())
  {
    if (offset) *offset = 0.f;
    return {};
  }
  assert(cfg.text_size > 0);

  auto const left   = cfg.padding.x;
  auto const top    = cfg.padding.y;
  auto const right  = cfg.padding.z;
  auto const bottom = cfg.padding.w;

  auto& layout = g_ctx.select_list_layout(g_ctx.get_id(name, StringID{ "select_list_layout" })).get(items, cfg);
  layout.set_color(cfg.text_color).set_pos(pos.x + left, pos.y + (top - bottom) / 2);

  auto const count           = static_cast<int>(items.size());
  auto const width           = left + layout.width() + right;
  auto const height          = layout.unit_height();
  auto const viewport_height = offset ? std::min(cfg.max_height, layout.height()) : layout.height();
  auto const max_offset      = layout.height() - viewport_height;
  auto const scrollbar_width = max_offset > 0.f ? std::max(0.f, cfg.scrollbar.thickness) : 0.f;
  auto       draw_bg         = cfg.item_color.a || cfg.hover_color.a || cfg.click_color.a || cfg.selected_color.a;
  auto       state           = SelectListState{ .extent = { width + scrollbar_width, viewport_height } };

  IDScope scope{ name };
  if (offset)
  {
    auto const hit     = g_ctx.widget_client_rect({ pos, pos + state.extent });
    auto const hovered = g_ctx.can_hover_current_window() && hit.contains(g_ctx.cursor_pos_on_window());
    if (max_offset > 0.f && hovered)
      *offset -= get_mouse_wheel_delta() * height * 3.f;
    *offset = std::clamp(*offset, 0.f, max_offset);
    if (scrollbar_width > 0.f)
    {
      auto const scrollbar_pos = float2{ pos.x + width, pos.y };
      if (cfg.item_color.a)
        rectangle(scrollbar_pos, pos + state.extent, cfg.item_color);
      scrollbar("scrollbar", scrollbar_pos, viewport_height, viewport_height, layout.height(),
        *offset, ScrollbarAxis::vertical, cfg.scrollbar, hovered);
    }
  }
  if (width <= 0.f || height <= 0.f) return state;

  auto const scroll      = offset ? *offset : 0.f;
  auto const first       = max_offset > 0.f ? std::clamp(static_cast<int>(scroll / height), 0, count) : 0;
  auto const last        = max_offset > 0.f ? std::clamp(static_cast<int>(std::ceil((scroll + viewport_height) / height)), first, count) : count;
  auto const view_bottom = pos.y + viewport_height;
  auto const row_y       = [&](int row) { return pos.y + (static_cast<float>(row) * height - scroll); };
  for (auto i = first; i < last; ++i)
  {
    auto const row_top    = std::max(row_y(i), pos.y);
    auto const row_bottom = std::min(row_y(i + 1), view_bottom);
    if (row_bottom <= row_top) continue;
    IDScope item{ i };
    auto color = i == selected && cfg.selected_color.a ? cfg.selected_color : cfg.item_color;
    auto btn   = draw_bg
      ? button("item", pos.x, row_top, width, row_bottom - row_top, ButtonConfig{ .color = color, .hover_color = cfg.hover_color.a ? cfg.hover_color : color, .click_color = cfg.click_color })
      : button("item", pos.x, row_top, width, row_bottom - row_top);
    if (btn.hovered) state.hovered = i;
    if (btn)
    {
      state.clicked = i;
      selected      = i;
    }
  }

  layout.set_pos(layout.pos() - float2{ 0, scroll });
  if (max_offset > 0.f || layout.width() < layout.unit_width())
    g_ctx.render(layout, util::to_render_rect({ pos.x + left, pos.y }, { layout.width(), viewport_height }), first, last - first);
  else
    layout.render();
  if (cfg.border_color.a)
    rectangle(pos, pos + state.extent, cfg.border_color, 1);
  return state;
}

}
