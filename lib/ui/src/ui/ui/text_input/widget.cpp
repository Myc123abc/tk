module;

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module tk.ui;

import :common;
import :geometry;
import :scrollbar;
import :text;
import :ui.text_input;
import :ui.util;
import tk.base;
import tk.clock;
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

struct IMEPreview
{
  std::string       text;
  std::vector<uint> offsets;
  TextStyleRanges   styles;
  uint2             range;
  uint64            text_id{};
};

auto make_ime_preview(std::string const& value, std::string_view preedit, uint first, uint last, TextStyleRanges const& styles) -> IMEPreview
{
  auto       preview = IMEPreview{};
  auto const end     = first + static_cast<uint>(preedit.size());
  preview.text    = value;
  preview.text.replace(first, last - first, preedit);
  preview.text_id = StringLiteral{ preview.text }.id();
  preview.offsets = get_grapheme_offsets(preview.text);
  preview.styles  = styles_after_replace(styles, preview.offsets, first, last, end);
  preview.range   = { *std::prev(std::upper_bound(preview.offsets.begin(), preview.offsets.end(), first)),
    *std::lower_bound(preview.offsets.begin(), preview.offsets.end(), end) };
  return preview;
}

struct IMEAreaPreview
{
  uint64     key;
  IMEPreview preview;
  AreaLayout layout;
};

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

  constexpr auto area_kind = StringID{ "text_area" };

  // get base information
  auto       hit                  = g_ctx.register_widget({ pos, pos + extent });
  auto       window               = g_ctx.window();
  auto       handle               = window->handle();
  auto const value_name           = StringID{ reinterpret_cast<uint64>(&value) };
  auto const id                   = multiline ? g_ctx.get_id(value_name, area_kind) : g_ctx.get_id(value_name);
  auto       hovered              = g_ctx.can_hover_current_window() && !hit.empty() && hit.contains(g_ctx.cursor_pos_on_window());
  auto const padding              = float2{ std::clamp(options.padding.x, 0.f, extent.x / 4.f), std::clamp(options.padding.y, 0.f, extent.y / 4.f) };
  auto       top                  = pos.y + padding.y;
  auto const left                 = pos.x + padding.x;
  auto       width                = extent.x - 2 * padding.x;
  auto       bottom               = pos.y + extent.y - padding.y;
  auto       scrollbar_cfg        = multiline ? options.scrollbar : std::nullopt;
  auto const horizontal_scrollbar = scrollbar_cfg && scrollbar_cfg->thickness > 0.f && !wrap;
  auto       text_hit             = hit;
  float2*    scroll_offset        = nullptr;

  if (scrollbar_cfg && scrollbar_cfg->thickness > 0.f)
  {
    scrollbar_cfg->thickness = std::min(scrollbar_cfg->thickness, width / 2.f);
    if (horizontal_scrollbar)
    {
      scrollbar_cfg->thickness = std::min(scrollbar_cfg->thickness, (bottom - top) / 2.f);
      bottom -= scrollbar_cfg->thickness;
    }
    width         -= scrollbar_cfg->thickness;
    text_hit       = g_ctx.widget_client_rect({ pos.x, pos.y, left + width, horizontal_scrollbar ? bottom : pos.y + extent.y });
    scroll_offset  = &g_ctx.scroll_offset(g_ctx.get_id(value_name, area_kind, StringID{ "scroll" }));
  }
  auto const inner = Rect{ left, top, left + width, bottom };

  if (handle && !text_hit.empty()) window->add_text_cursor_area(text_hit);

  // get focuse information
  // focused is keyboard focuse
  auto       focused       = handle && input.text_focus_window == handle && input.text_focus_id == id;
  auto       click_pos     = float2{ input.text_click_pos };
  auto const clicked_field = handle && input.text_click_window == handle && GetFocus() == handle &&
    !hit.empty() && hit.contains(click_pos) && !window->is_moving_or_resizing();
  auto const clicked = clicked_field && text_hit.contains(click_pos);

  auto const clicked_focus_area = focused && !clicked_field && input.text_click_window == handle &&
    std::ranges::any_of(options.focus_retaining_areas, [&](Rect area)
    {
      auto const region = g_ctx.widget_client_rect(area);
      return !region.empty() && region.contains(click_pos);
    });
  if (focused && ((input.text_click_window && !clicked_field && !clicked_focus_area) || GetFocus() != handle))
  {
    input.blur_text_input();
    focused = false;
  }

  // focuse on current text input
  static auto state         = EditState{};
  static auto state_window  = HWND{};
  static auto state_id      = size_t{};
  static auto state_text_id = uint64{};
  static auto ime_area      = std::optional<IMEAreaPreview>{};
  if (!input.ime_composing) ime_area.reset();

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

  auto scroll          = float2{};
  auto caret_x         = 0.f;
  auto line_height     = size;
  auto changed         = styles_changed;
  auto format          = cfg;
  auto local_area      = std::optional<AreaLayout>{};
  auto line            = InputLineLayout{};
  auto follow_caret    = clicked || restoring_selection;
  auto reserve_on_move = false;

  AreaLayout const* area = {};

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
      follow_caret = true;
      auto const& offsets = state.grapheme_offsets(value);
      auto        point   = g_ctx.client_to_widget(clicked ? click_pos : g_ctx.cursor_pos_on_window());
      auto const  origin  = float2{ left, top } - (scroll_offset ? *scroll_offset : state.scroll);
      auto const  x       = point.x - origin.x;
      if (multiline)
      {
        local_area = make_area_layout(value, size, format, styles);
        area       = &*local_area;
        auto row = area->row_at(point.y - origin.y);
        state.current.caret = nearest_stop(area->rows[row], x).byte;
        state.caret_row     = row;
        state.preferred_x.reset();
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
        auto const horizontal_move = event.key == Key::Home || event.key == Key::End ||
          event.key == Key::Left || event.key == Key::Right;
        auto const vertical_move = multiline && (event.key == Key::Up || event.key == Key::Down);
        if (multiline && !event.codepoint && (vertical_move || (!event.control && horizontal_move)))
        {
          if (!area)
          {
            local_area = make_area_layout(value, size, format, state.current.styles.ranges());
            area       = &*local_area;
          }
          move_area_caret(state, value, event, *area);
        }
        else
        {
          edit(state, value, event, handle, multiline, options.tab_spaces);
          area = nullptr;
          state.caret_row.reset();
          state.preferred_x.reset();
        }
        follow_caret = true;
        reserve_on_move = !event.shift && (horizontal_move || vertical_move);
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
  auto        local_preview   = IMEPreview{};
  auto        preview_offsets = std::span<uint const>{};
  auto        composition     = std::optional<uint2>{};
  auto        preview_id      = uint64{};
  auto const* display         = &value;
  auto        caret_byte      = state.current.caret;
  auto        candidate_byte  = std::optional<uint>{};
  if (focused && !input.ime_preedit.empty())
  {
    auto const& offsets = state.grapheme_offsets(value);
    auto        first   = *std::lower_bound(offsets.begin(), offsets.end(), std::min(state.current.caret, state.current.anchor));
    auto        last    = *std::lower_bound(offsets.begin(), offsets.end(), std::max(state.current.caret, state.current.anchor));
    auto const* preview = &local_preview;
    if (multiline)
    {
      auto const text_key = get_text_id(literal, format.family, format.style, format.direction, format.tracking, format.limit_len, format.language, state.current.styles.ranges());
      auto const key      = hash(text_key, first, last, input.ime_preedit, size, g_text_engine.parse_revision());
      if (!ime_area || ime_area->key != key)
      {
        ime_area.reset();
        auto prepared = make_ime_preview(value, input.ime_preedit, first, last, state.current.styles);
        auto layout   = make_area_layout(prepared.text, size, format, prepared.styles.ranges());
        ime_area = IMEAreaPreview{ key, std::move(prepared), std::move(layout) };
      }
      preview = &ime_area->preview;
      area    = &ime_area->layout;
    }
    else
    {
      local_preview = make_ime_preview(value, input.ime_preedit, first, last, state.current.styles);
      literal       = StringLiteral{ local_preview.text };
      line          = {};
      follow_caret  = true;
    }
    preview_offsets = preview->offsets;
    styles          = preview->styles.ranges();
    display         = &preview->text;
    preview_id      = preview->text_id;
    caret_byte      = first + input.ime_caret;
    if (input.ime_candidate_caret) candidate_byte = first + *input.ime_candidate_caret;
    composition     = preview->range;
  }
  else if (multiline && (focused || same_value))
    state.ime_scroll.reset();

  auto owns_selection = !composition && state_window == handle && state_id == id &&
    state_text_id == literal.id() && state.current.caret != state.current.anchor;
  auto selection_bytes = std::optional<uint2>{};
  if (owns_selection)
  {
    auto const& offsets = state.grapheme_offsets(value);
    auto const  first   = *std::lower_bound(offsets.begin(), offsets.end(), std::min(state.current.caret, state.current.anchor));
    auto const  last    = *std::lower_bound(offsets.begin(), offsets.end(), std::max(state.current.caret, state.current.anchor));
    if (first != last) selection_bytes = uint2{ first, last };
  }
  auto const caret_row        = composition ? std::nullopt : state.caret_row;
  auto const newline_width    = size * .4f;
  auto const empty_cell_width = std::max(1.f, size * .5f);
  auto const empty_advance    = selection_bytes ? 0.f : empty_cell_width;
  auto const use_block        = options.caret && options.caret->style == TextCaretStyle::block && !input.ime_composing;
  auto const reserve          = reserve_on_move && !input.ime_composing ? options.caret_reserve : TextCaretReserve{};
  auto       block_cell       = std::optional<float2>{};
  AreaRow const* area_caret_row = {};
  AreaRow const* block_row      = {};
  auto horizontal_caret_bounds = [&]
  {
    auto bounds = float2{ caret_x, caret_x + 1.f };
    if (use_block && block_cell && block_row == area_caret_row && block_cell->y > block_cell->x)
      bounds = *block_cell;
    return bounds;
  };
  auto horizontal_reserve = [&](auto const& stops, size_t index, auto x_at, float2 bounds)
  {
    if (reserve.left == 0 && reserve.right == 0) return float2{};
    auto const first     = index - std::min<size_t>(index, reserve.left);
    auto const remaining = stops.size() - 1 - index;
    auto const cell_end  = index + (use_block && remaining > 0);
    auto const last      = cell_end + std::min<size_t>(stops.size() - 1 - cell_end, reserve.right);
    return float2{ std::max(0.f, bounds.x - std::invoke(x_at, stops[first])),
      std::max(0.f, std::invoke(x_at, stops[last]) - bounds.y) };
  };
  if (!multiline && (focused || owns_selection))
  {
    auto const& offsets = composition ? local_preview.offsets : state.grapheme_offsets(value);
    if (line.positions.empty() || changed) line = make_input_line_layout(*display, offsets, size, format, styles);
    line_height = line.height;
    auto content_right = line.positions.back() + 1.f;
    scroll.x = state.scroll.x;
    if (focused)
    {
      auto const caret_stop = static_cast<size_t>(std::lower_bound(offsets.begin(), offsets.end(), caret_byte) - offsets.begin());
      caret_x = line.positions[caret_stop];
      if (use_block)
      {
        // The forward selection ends just after its last selected grapheme.
        auto const cell    = selection_bytes && state.current.caret > state.current.anchor ? caret_stop - 1 : caret_stop;
        auto const next    = std::min(cell + 1, line.positions.size() - 1);
        auto const cell_x  = line.positions[cell];
        auto const advance = caret_cell_width(cell_x, line.positions[next], empty_advance);
        block_cell = float2{ cell_x, cell_x + advance };
      }
      auto const bounds = horizontal_caret_bounds();
      auto const extra = horizontal_reserve(line.positions, caret_stop, std::identity{}, bounds);
      content_right = std::max(content_right, bounds.y + extra.y);
      scroll.x      = follow_caret_scroll(scroll.x, width, bounds, extra);
    }
    scroll.x = std::min(scroll.x, std::max(0.f, content_right - width));
    if (!composition) state.scroll = scroll;
  }

  if (multiline)
  {
    // adjust scroll
    if (!area)
    {
      local_area = make_area_layout(*display, size, format, styles);
      area       = &*local_area;
    }
    if (focused || same_value || scroll_offset)
    {
      auto visible_height = inner.bottom - inner.top;
      auto content_width  = area->extent.x + 1.f;
      auto max_y          = std::max(0.f, area->extent.y - visible_height);
      auto caret_bounds   = float2{};
      auto caret_reserve  = float2{};
      auto caret_row_idx  = size_t{};
      if (focused)
      {
        auto const offsets = composition ? preview_offsets : std::span{ state.grapheme_offsets(value) };
        caret_byte     = *std::lower_bound(offsets.begin(), offsets.end(), caret_byte);
        caret_row_idx  = area->row_for(caret_byte, caret_row);
        area_caret_row = &area->rows[caret_row_idx];
        auto const& stops      = area_caret_row->stops;
        auto const  stop       = std::ranges::lower_bound(stops, caret_byte, {}, &AreaStop::byte);
        auto const  caret_stop = std::min<size_t>(stop - stops.begin(), stops.size() - 1);
        caret_x = stops[caret_stop].x;
        if (use_block)
        {
          auto const block_byte = selection_bytes ?
            block_caret_offset(state.grapheme_offsets(value), caret_byte, state.current.anchor) : caret_byte;
          block_row = selection_bytes ? &area->rows[area->row_for(block_byte, {})] : area_caret_row;
          auto const& block_stops = block_row->stops;
          auto const  at          = selection_bytes ? std::ranges::lower_bound(block_stops, block_byte, {}, &AreaStop::byte) :
            block_stops.begin() + caret_stop;
          auto const cell    = at == block_stops.end() ? at - 1 : at;
          auto const next    = cell + 1;
          auto const advance = next == block_stops.end() ? (selection_bytes ? newline_width : empty_cell_width) :
            caret_cell_width(cell->x, next->x, empty_advance);
          block_cell = float2{ cell->x, cell->x + advance };
        }
        caret_bounds  = horizontal_caret_bounds();
        caret_reserve = horizontal_reserve(stops, caret_stop, &AreaStop::x, caret_bounds);
        content_width = std::max(content_width, caret_bounds.y + caret_reserve.y);
      }
      auto const max_x    = std::max(0.f, content_width - width);
      auto const viewport = float2{ width, visible_height };
      scroll = scroll_offset ? *scroll_offset : state.scroll;
      if (composition)
      {
        auto const& previous = state.ime_scroll;
        if (previous) scroll = previous->scroll;
        follow_caret = follow_caret || !previous || previous->text_id != preview_id ||
          previous->caret != caret_byte || previous->viewport != viewport;
      }
      scroll.x = std::clamp(scroll.x, 0.f, max_x);
      scroll.y = std::clamp(scroll.y, 0.f, max_y);
      if (focused && (follow_caret || changed))
      {
        auto const& row         = *area_caret_row;
        auto const  first       = caret_row_idx - std::min<size_t>(caret_row_idx, reserve.top);
        auto const  last        = caret_row_idx + std::min<size_t>(area->rows.size() - 1 - caret_row_idx, reserve.bottom);
        auto const& last_row    = area->rows[last];
        auto const  row_bottom  = row.top + row.height;
        auto const  row_reserve = float2{ row.top - area->rows[first].top, last_row.top + last_row.height - row_bottom };
        scroll.x = follow_caret_scroll(scroll.x, width, caret_bounds, caret_reserve);
        scroll.y = std::min(max_y, follow_caret_scroll(scroll.y, visible_height, { row.top, row_bottom }, row_reserve));
      }
      auto const before_user_scroll = scroll;
      if (hovered)
      {
        auto const step       = size * std::max(0.f, options.wheel_scroll_speed);
        auto       horizontal = wrap ? 0.f : input.horizontal_mouse_wheel_delta();
        if (GetKeyState(VK_SHIFT) < 0)
          horizontal -= input.mouse_wheel_delta();
        else
          scroll.y = std::clamp(scroll.y - input.mouse_wheel_delta() * step, 0.f, max_y);
        scroll.x = std::clamp(scroll.x + horizontal * step, 0.f, max_x);
      }
      if (scroll_offset)
      {
        IDScope scope{ value_name };
        scrollbar("text_area_vertical_scrollbar", { inner.right, top }, visible_height, visible_height, area->extent.y, scroll.y, ScrollbarAxis::vertical, *scrollbar_cfg, hovered);
        if (horizontal_scrollbar)
          scrollbar("text_area_horizontal_scrollbar", { left, inner.bottom }, width, width, content_width, scroll.x, ScrollbarAxis::horizontal, *scrollbar_cfg, hovered);
      }
      if (composition)
        state.ime_scroll = { preview_id, caret_byte, viewport, scroll };
      // Keep automatic preedit scrolling temporary and preserve explicit user scrolling.
      if (!composition || scroll != before_user_scroll)
      {
        if (scroll_offset) *scroll_offset = scroll;
        if (focused || same_value) state.scroll = scroll;
      }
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
      auto        paragraph_id = g_ctx.get_id(value_name, area_kind, i);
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
      for (auto rect : area_selection_rects(*area, *composition, { text_x, top - scroll.y }, inner, newline_width, thickness))
        draw_underline(rect);
    else
    {
      auto first  = std::lower_bound(preview_offsets.begin(), preview_offsets.end(), composition->x) - preview_offsets.begin();
      auto last   = std::lower_bound(preview_offsets.begin(), preview_offsets.end(), composition->y) - preview_offsets.begin();
      auto bottom = top + line_height;
      draw_underline(intersect(inner, { text_x + line.positions[first], bottom - thickness, text_x + line.positions[last], bottom }));
    }
  }

  if (selection_bytes && (options.draw_selection || options.selection_color))
  {
    auto draw_selection = [&](Rect bounds)
    {
      if (options.draw_selection)
        options.draw_selection(bounds);
      else
        rectangle(bounds.left_top(), bounds.right_bottom(), *options.selection_color);
    };
    if (multiline)
    {
      for (auto const& bounds : area_selection_rects(*area, *selection_bytes, { text_x, top - scroll.y }, inner, newline_width))
        draw_selection(bounds);
    }
    else
    {
      auto const& offsets   = state.grapheme_offsets(value);
      auto        first     = std::lower_bound(offsets.begin(), offsets.end(), selection_bytes->x) - offsets.begin();
      auto        last      = std::lower_bound(offsets.begin(), offsets.end(), selection_bytes->y) - offsets.begin();
      auto        x1        = text_x + line.positions[first];
      auto        x2        = text_x + line.positions[last];
      auto        selection = intersect(inner, { std::min(x1, x2), inner.top, std::max(x1, x2), inner.bottom });
      if (!selection.empty()) draw_selection(selection);
    }
  }
  if (focused)
  {
    auto const x                = text_x + caret_x;
    auto const y                = multiline ? top + area_caret_row->top - scroll.y : top;
    auto const bottom           = y + (multiline ? area_caret_row->height : line_height);
    auto       candidate_pos    = float2{ x, y };
    auto       candidate_bottom = bottom;
    if (candidate_byte)
    {
      auto const at = std::lower_bound(preview_offsets.begin(), preview_offsets.end(), *candidate_byte);
      if (multiline)
      {
        auto const& row = area->rows[area->row_for(*at, {})];
        candidate_pos    = { text_x + stop_x(row, *at), top + row.top - scroll.y };
        candidate_bottom = candidate_pos.y + row.height;
      }
      else
        candidate_pos.x = text_x + line.positions[at - preview_offsets.begin()];
    }
    auto const ime_x      = std::clamp(candidate_pos.x,  inner.left, inner.right);
    auto const ime_top    = std::clamp(candidate_pos.y,  inner.top,  inner.bottom);
    auto const ime_bottom = std::clamp(candidate_bottom, inner.top,  inner.bottom);
    input.update_ime_position(ime_client_point(handle, { ime_x, ime_top }), ime_client_point(handle, { ime_x, ime_bottom }));

    auto const now = GetTickCount64();
    if (!state.caret_blink_start || follow_caret || state.caret_was_composing != input.ime_composing)
      state.caret_blink_start = now;
    state.caret_was_composing = input.ime_composing;
    auto const elapsed  = now - state.caret_blink_start;
    auto const interval = GetCaretBlinkTime();
    auto const steady   = input.ime_composing || (options.caret && !options.caret->blink);
    if (!steady && (options.caret || options.draw_caret) && interval && interval != INFINITE)
      request_wakeup_after(Milliseconds{ static_cast<uint>(interval - elapsed % interval) });
    auto const visible  = caret_blink_visible(elapsed, interval, steady);
    if (visible && (options.caret || options.draw_caret))
    {
      auto bounds = Rect{};
      if (block_cell)
      {
        auto const block_y      = block_row ? top + block_row->top - scroll.y : y;
        auto const block_bottom = block_row ? block_y + block_row->height : bottom;
        bounds = intersect(inner, { text_x + block_cell->x, block_y, text_x + block_cell->y, block_bottom });
      }
      auto const block = !bounds.empty();
      if (!block) bounds = intersect(inner, { x, y, x + 1.f, bottom });
      if (!bounds.empty())
      {
        if (options.draw_caret)
          options.draw_caret(bounds);
        else
        {
          auto caret_color = options.caret->color.value_or(color);
          if (block && !options.caret->color) caret_color.a *= .35f;
          if (caret_color.a) rectangle(bounds.left_top(), bounds.right_bottom(), caret_color);
        }
      }
    }
  }
  return { .is_actived = focused, .is_hovered = hovered, .changed = changed, .selection_bytes = selection_bytes };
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
