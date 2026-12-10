module;

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

module tk.ui;

import :geometry;
import :text;
import :ui.text_input;
import :ui.util;
import tk.base;
import tk.error_handling;
import tk.flag;
import tk.hash;
import tk.rect;
import tk.renderer;
import tk.string_id;
import tk.ui.context;
import tk.ui.input_system;
import tk.ui.text.config;
import tk.ui.text.engine;
import tk.ui.text.grapheme_iterator;

namespace tk::ui {
namespace {

using namespace text_edit;

auto ime_client_point(HWND window, float2 pos) noexcept -> int2
{
  // Widget hit testing excludes the shadow. IMM expects HWND client coordinates.
  auto screen = g_ctx.widget_to_client(pos) + g_ctx.window()->pos();
  auto point  = POINT{ static_cast<LONG>(screen.x), static_cast<LONG>(screen.y) };
  ScreenToClient(window, &point);
  return { point.x, point.y };
}

auto edit_text_field(float2 pos, float2 extent, float size, Color color, std::string& value, TextConfig const& cfg,
  std::optional<std::reference_wrapper<TextStyleRanges>> style_ranges, bool multiline, bool wrap, TextInputOptions const& options) noexcept -> TextInputResult
{
  err_if(extent.x <= 0 || extent.y <= 0 || size <= 0, "invalid extent or size of text_input()");

  auto& input = g_input_sys;

  // get base information
  auto hit      = g_ctx.register_widget({ pos, pos + extent });
  auto window   = g_ctx.window();
  auto handle   = window->handle();
  auto value_id = reinterpret_cast<uint64>(&value);
  auto id       = g_ctx.get_id(StringID{ multiline ? hash(value_id, multiline) : value_id });
  auto hovered  = g_ctx.can_hover_current_window() && !hit.empty() && hit.contains(g_ctx.cursor_pos_on_window());

  if (handle && !hit.empty()) window->add_text_cursor_area(hit);

  // get focuse information
  // focused is keyboard focuse
  auto focused   = handle && input.text_focus_window == handle && input.text_focus_id == id;
  auto click_pos = float2{ input.text_click_pos };
  auto clicked   = handle && input.text_click_window == handle && GetFocus() == handle &&
    !hit.empty() && hit.contains(click_pos) && !window->is_moving_or_resizing();

  // Clear text focus on an outside click or when the window loses keyboard focus.
  if (focused && ((input.text_click_window && !clicked) || GetFocus() != handle))
  {
    input.blur_text_input();
    focused = false;
  }

  // focuse on current text input
  static auto state         = EditState{};
  static auto state_window  = HWND{};
  static auto state_id      = size_t{};
  static auto state_text_id = uint64{};

  auto literal = StringLiteral{ value };
  auto styles  = style_ranges ? style_ranges->get().ranges() : std::span<TextStyleRange const>{};

  auto same_value          = state_window == handle && state_id == id && state_text_id == literal.id();
  auto styles_changed      = style_ranges && same_value && state.current.styles != style_ranges->get();
  auto activated           = clicked && !focused;
  auto restoring_selection = styles_changed && !focused && !input.text_focus_window && state.current.caret != state.current.anchor && GetFocus() == handle;
  if (styles_changed)
    state.set_styles(style_ranges->get());
  if (activated || restoring_selection)
  {
    input.blur_text_input();
    input.text_focus_window = handle;
    input.text_focus_id     = id;
    if (activated && !styles_changed && !(multiline && same_value))
    {
      state         = {};
      state_text_id = {};
    }
    state.dragging          = false;
    state_window            = handle;
    state_id                = id;
    focused                 = true;
  }

  auto padding      = float2{ std::clamp(options.padding.x, 0.f, extent.x / 4.f), std::clamp(options.padding.y, 0.f, extent.y / 4.f) };
  auto top          = pos.y + padding.y;
  auto left         = pos.x + padding.x;
  auto width        = extent.x - 2 * padding.x;
  auto inner        = Rect{ left, top, left + width, pos.y + extent.y - padding.y };
  auto scroll       = float2{};
  auto caret_x      = 0.f;
  auto anchor_x     = 0.f;
  auto line_height  = size;
  auto changed      = styles_changed;
  auto format       = cfg;
  auto area         = std::optional<AreaLayout>{};
  auto line         = InputLineLayout{};
  auto follow_caret = clicked || restoring_selection;

  // use same text config for text input
  format.direction       = TextDirection::horizontal;
  format.limit_len       = wrap ? width : 0.f;
  format.pos_as_baseline = false;

  if (focused)
  {
    input.text_focus_seen = true;

    // update to current string content
    if (state_text_id != literal.id() || !std::ranges::equal(state.current.styles.ranges(), styles))
    {
      state         = {};
      state_text_id = literal.id();
      if (style_ranges) state.current.styles = style_ranges->get();
      state.current.caret = state.current.anchor = static_cast<uint>(value.size());
    }
    auto text_revision = state.text_revision;

    // cursor click or drug select text
    auto mouse = input[Key::Mouse_Left_Button];
    if (!input.ime_composing && (clicked || (state.dragging && (mouse.contains(KeyState::down) || mouse == KeyState::up))))
    {
      auto const& offsets = state.grapheme_offsets(value);
      auto        point   = g_ctx.client_to_widget(clicked ? click_pos : g_ctx.cursor_pos_on_window());
      auto        x       = point.x - left + state.scroll.x;
      if (multiline)
      {
        area = make_area_layout(value, size, format, styles);
        auto row = area->row_at(point.y - top + state.scroll.y);
        state.current.caret = nearest_stop(area->rows[row], x).byte;
        state.caret_row     = row;
        state.preferred_x.reset();
        follow_caret = true;
      }
      else
      {
        line = make_input_line_layout(value, offsets, size, format, styles);
        auto nearest = std::min_element(line.positions.begin(), line.positions.end(), [=](float a, float b)
        {
          return std::abs(x - a) < std::abs(x - b);
        });
        state.current.caret = offsets[nearest - line.positions.begin()];
      }
      if (clicked && GetKeyState(VK_SHIFT) >= 0) state.current.anchor = state.current.caret;
    }
    state.dragging = !input.ime_composing && (clicked || state.dragging) && mouse.contains(KeyState::down);

    // process keyboard response
    if (!restoring_selection && input.text_event_window == handle)
      for (auto i = activated ? input.text_click_event_offset : size_t{}; i < input.text_events.size(); ++i)
      {
        auto const& event = input.text_events[i];
        if (event.key == Key::Escape || (event.key == Key::Return && !multiline))
        {
          input.blur_text_input();
          focused = false;
          break;
        }
        if (multiline && !event.codepoint &&
            (event.key == Key::Up || event.key == Key::Down ||
              (!event.control && (event.key == Key::Home || event.key == Key::End || event.key == Key::Left || event.key == Key::Right))))
        {
          if (!area) area = make_area_layout(value, size, format, state.current.styles.ranges());
          move_area_caret(state, value, event, *area);
        }
        else
        {
          edit(state, value, event, handle, multiline, options.tab_spaces);
          area.reset();
          state.caret_row.reset();
          state.preferred_x.reset();
        }
        follow_caret = true;
      }

    if (text_revision != state.text_revision)
    {
      literal  = StringLiteral{ value };
      changed |= state_text_id != literal.id();
      state_text_id = literal.id();
    }
    if (style_ranges && style_ranges->get() != state.current.styles)
    {
      style_ranges->get() = state.current.styles;
      styles              = style_ranges->get().ranges();
      changed             = true;
    }

  }

  // Lay out the pending replacement with the same shaping and styles as a real edit.
  auto        preview         = std::string{};
  auto        preview_styles  = TextStyleRanges{};
  auto        preview_offsets = std::vector<uint>{};
  auto        composition     = std::optional<uint2>{};
  auto const* display         = &value;
  auto        caret_byte      = state.current.caret;
  if (focused && !input.ime_preedit.empty())
  {
    auto const& offsets = state.grapheme_offsets(value);
    auto first = *std::lower_bound(offsets.begin(), offsets.end(), std::min(state.current.caret, state.current.anchor));
    auto last  = *std::lower_bound(offsets.begin(), offsets.end(), std::max(state.current.caret, state.current.anchor));
    auto end   = first + static_cast<uint>(input.ime_preedit.size());
    preview = value;
    preview.replace(first, last - first, input.ime_preedit);
    preview_offsets = get_grapheme_offsets(preview);
    preview_styles  = styles_after_replace(state.current.styles, preview_offsets, first, last, end);
    styles          = preview_styles.ranges();
    display         = &preview;
    literal         = StringLiteral{ preview };
    caret_byte      = first + input.ime_caret;
    composition     = uint2{ *std::prev(std::upper_bound(preview_offsets.begin(), preview_offsets.end(), first)),
      *std::lower_bound(preview_offsets.begin(), preview_offsets.end(), end) };
    area.reset();
    line         = {};
    follow_caret = true;
  }

  auto owns_selection = !composition && state_window == handle && state_id == id &&
    state_text_id == literal.id() && state.current.caret != state.current.anchor;
  auto caret_row = composition ? std::nullopt : state.caret_row;
  if (!multiline && (focused || owns_selection))
  {
    auto const& offsets       = composition ? preview_offsets : state.grapheme_offsets(value);
    auto        visible_width = std::max(0.f, width - 1.f);
    if (line.positions.empty() || changed) line = make_input_line_layout(*display, offsets, size, format, styles);
    line_height = line.height;
    caret_x     = line.positions[std::lower_bound(offsets.begin(), offsets.end(), caret_byte) - offsets.begin()];
    if (owns_selection)
      anchor_x = line.positions[std::lower_bound(offsets.begin(), offsets.end(), state.current.anchor) - offsets.begin()];
    scroll.x    = state.scroll.x;
    if (focused)
      scroll.x = std::clamp(scroll.x, std::max(0.f, caret_x - visible_width), std::max(0.f, caret_x));
    scroll.x     = std::min(scroll.x, std::max(0.f, line.positions.back() - visible_width));
    if (!composition) state.scroll = scroll;
  }

  if (multiline)
  {
    // adjust scroll
    if (!area) area = make_area_layout(*display, size, format, styles);
    if (focused || same_value)
    {
      auto visible_height = inner.bottom - inner.top;
      auto max_x          = std::max(0.f, area->extent.x - width + 1.f);
      auto max_y          = std::max(0.f, area->extent.y - visible_height);
      scroll.x = std::clamp(state.scroll.x, 0.f, max_x);
      scroll.y = std::clamp(state.scroll.y, 0.f, max_y);
      if (focused && (follow_caret || changed))
      {
        auto const& offsets = composition ? preview_offsets : state.grapheme_offsets(value);
        auto        byte    = *std::lower_bound(offsets.begin(), offsets.end(), caret_byte);
        auto const& row     = area->rows[area->row_for(byte, caret_row)];
        auto        x       = stop_x(row, byte);
        scroll.x = std::clamp(scroll.x, std::max(0.f, x - width + 1.f), std::max(0.f, x));
        scroll.x = std::min(scroll.x, max_x);
        scroll.y = std::clamp(std::max(scroll.y, row.top + row.height - visible_height), 0.f, std::min(row.top, max_y));
      }
      if (hovered)
      {
        auto wheel = input.mouse_wheel_delta() * size * std::max(0.f, options.wheel_scroll_speed);
        if (GetKeyState(VK_SHIFT) < 0)
          scroll.x = std::clamp(scroll.x - wheel, 0.f, max_x);
        else
          scroll.y = std::clamp(scroll.y - wheel, 0.f, max_y);
      }
      if (!composition) state.scroll = scroll;
    }
  }
  else
    top += std::max(0.f, (inner.bottom - inner.top - line_height) / 2.f);

  // render text
  auto text_x = left - scroll.x;
  if (multiline && color.a)
  {
    auto dpi   = window->scale();
    auto scale = size / FT_Pixel_Size * dpi;
    for (auto i = size_t{}; i < area->paragraphs.size(); ++i)
    {
      auto const& paragraph    = area->paragraphs[i];
      auto        paragraph_id = hash(id, i);
      if (!paragraph.handle)
      {
        g_ctx.frame_data()->clear_text_fallback(paragraph_id);
        continue;
      }
      auto y       = top + paragraph.top - scroll.y;
      auto clipped = intersect(inner, { left, y, left + width, top + paragraph.bottom - scroll.y });
      if (clipped.empty()) continue;
      auto text_pos = float2{ text_x, y };
      util::adjust_pos(text_pos);
      auto clip_rect = util::to_render_rect(clipped.left_top(), clipped.right_bottom() - clipped.left_top());
      g_ctx.frame_data()->add_text(paragraph.handle, text_pos, scale, color, format.outer_color, format.outline_width * dpi,
        false, FrameData::TextFallback{ paragraph_id, paragraph.text_id, scroll.x * dpi }, clip_rect);
    }
  }
  else if (display->empty())
    g_ctx.frame_data()->clear_text_fallback(id);
  else if (color.a && !multiline)
  {
    auto dpi       = window->scale();
    auto scale     = size / FT_Pixel_Size;
    auto tracking  = format.tracking / scale;
    auto text_id   = get_text_id(literal, format.family, format.style, format.direction, tracking, 0, format.language, styles);
    auto handle    = g_text_engine.parse(literal, format.family, format.style, format.direction, tracking, 0, format.language, styles);
    line_height = std::max(size, g_text_engine.get_parse_result(handle).extent.y * scale);
    top         = inner.top + std::max(0.f, (inner.bottom - inner.top - line_height) / 2.f);
    auto text_pos  = float2{ text_x, top };
    auto clip_rect = util::to_render_rect(inner.left_top(), inner.right_bottom() - inner.left_top());
    util::adjust_pos(text_pos);
    g_ctx.frame_data()->add_text(handle, text_pos, scale * dpi, color, format.outer_color, format.outline_width * dpi,
      false, FrameData::TextFallback{ id, text_id, scroll.x * dpi }, clip_rect);
  }

  if (composition && color.a)
  {
    auto const thickness = 1.f / window->scale();
    auto draw_underline = [&](Rect rect)
    {
      if (!rect.empty()) rectangle(rect.left_top(), rect.right_bottom(), color);
    };
    if (multiline)
      for (auto rect : area_selection_rects(*area, *composition, { text_x, top - scroll.y }, inner, size * .4f, thickness))
        draw_underline(rect);
    else
    {
      auto first  = std::lower_bound(preview_offsets.begin(), preview_offsets.end(), composition->x) - preview_offsets.begin();
      auto last   = std::lower_bound(preview_offsets.begin(), preview_offsets.end(), composition->y) - preview_offsets.begin();
      auto bottom = top + line_height;
      draw_underline(intersect(inner, { text_x + line.positions[first], bottom - thickness, text_x + line.positions[last], bottom }));
    }
  }

  // Return caret and selection geometry for caller-drawn UI, and update the IME position.
  auto result = TextInputResult{ .is_actived = focused, .is_hovered = hovered, .changed = changed };
  if (owns_selection)
  {
    auto const& offsets = state.grapheme_offsets(value);
    auto        first   = *std::lower_bound(offsets.begin(), offsets.end(), std::min(state.current.caret, state.current.anchor));
    auto        last    = *std::lower_bound(offsets.begin(), offsets.end(), std::max(state.current.caret, state.current.anchor));
    if (first != last) result.selection_bytes = uint2{ first, last };
  }
  if (result.selection_bytes)
  {
    if (multiline)
      result.selection_lines = area_selection_rects(*area, *result.selection_bytes, { text_x, top - scroll.y }, inner, size * .4f);
    else
    {
      auto x         = text_x + caret_x;
      auto anchor    = text_x + anchor_x;
      auto selection = intersect(inner, { std::min(x, anchor), inner.top, std::max(x, anchor), inner.bottom });
      if (!selection.empty()) result.selection = selection;
    }
  }
  if (focused && multiline)
  {
    auto const& clip    = inner;
    auto const& offsets = composition ? preview_offsets : state.grapheme_offsets(value);
    auto        byte    = *std::lower_bound(offsets.begin(), offsets.end(), caret_byte);
    auto const& row     = area->rows[area->row_for(byte, caret_row)];
    auto        x       = text_x + stop_x(row, byte);
    auto        y       = top + row.top - scroll.y;
    auto        caret   = intersect(clip, { x, y, x + 1.f, y + row.height });
    if (!caret.empty()) result.caret = caret;
    auto ime_x      = std::clamp(x, clip.left, clip.right);
    auto ime_top    = std::clamp(y, clip.top, clip.bottom);
    auto ime_bottom = std::clamp(y + row.height, clip.top, clip.bottom);
    input.update_ime_position(ime_client_point(handle, { ime_x, ime_top }), ime_client_point(handle, { ime_x, ime_bottom }));
  }
  else if (focused)
  {
    auto bottom    = std::min(inner.bottom, top + line_height);
    auto x         = text_x + caret_x;
    auto clip      = Rect{ left, top, left + width, bottom };
    auto caret     = intersect(clip, { x, top, x + 1.f, bottom });
    if (!caret.empty()) result.caret = caret;
    input.update_ime_position(ime_client_point(handle, { x, top }), ime_client_point(handle, { x, bottom }));
  }
  return result;
}

}

auto text_input(float2 pos, float2 extent, float size, Color color, std::string& value, TextConfig const& cfg,
  std::optional<std::reference_wrapper<TextStyleRanges>> styles, TextInputOptions const& options) noexcept -> TextInputResult
{
  return edit_text_field(pos, extent, size, color, value, cfg, styles, false, false, options);
}

auto text_area(float2 pos, float2 extent, float size, Color color, std::string& value, TextConfig const& cfg,
  std::optional<std::reference_wrapper<TextStyleRanges>> styles, bool wrap, TextInputOptions const& options) noexcept -> TextInputResult
{
  return edit_text_field(pos, extent, size, color, value, cfg, styles, true, wrap, options);
}

}
