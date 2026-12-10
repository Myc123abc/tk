module;

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

module tk.ui;

import :text;
import :ui.text_input;
import tk.base;
import tk.rect;
import tk.string_id;
import tk.ui.input_system;
import tk.ui.text.config;
import tk.ui.text.engine;
import tk.ui.text.grapheme_iterator;
import tk.ui.text.parse_result;
import tk.unicode;

namespace tk::ui::text_edit {

auto AreaLayout::row_at(float y) const noexcept -> size_t
{
  auto row = std::ranges::upper_bound(rows, y, {}, &AreaRow::top);
  return row == rows.begin() ? 0 : static_cast<size_t>(row - rows.begin() - 1);
}

auto AreaLayout::row_for(uint byte, std::optional<size_t> hint) const noexcept -> size_t
{
  if (hint && *hint < rows.size() && byte >= rows[*hint].stops.front().byte && byte <= rows[*hint].stops.back().byte)
    return *hint;
  auto row = std::ranges::upper_bound(rows, byte, {}, [](auto const& row) { return row.stops.front().byte; });
  return row == rows.begin() ? 0 : static_cast<size_t>(row - rows.begin() - 1);
}

auto make_input_line_layout(std::string const& value, std::vector<uint> const& offsets, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> InputLineLayout
{
  auto  layout    = InputLineLayout{ std::vector<float>(offsets.size()), size };
  auto& positions = layout.positions;

  if (value.empty()) return layout;

  auto        scale  = size / FT_Pixel_Size;
  auto        handle = g_text_engine.parse(value, cfg.family, cfg.style, cfg.direction, cfg.tracking / scale, 0, cfg.language, styles);
  auto const& result = g_text_engine.get_parse_result(handle);
  auto        pen    = result.layout_offset.x * scale;

  layout.height     = std::max(size, result.extent.y * scale);
  positions.front() = pen;

  auto stop = size_t{};
  for (auto i = size_t{}; i < result.clusters.size();)
  {
    auto end = i + 1;
    while (end < result.clusters.size() && result.clusters[end] == result.clusters[i]) ++end;
    auto start_x = pen;
    for (; i < end; ++i) pen += result.advances[i].x * scale;

    auto byte_end = end < result.clusters.size() ? result.clusters[end] : offsets.back();
    auto last     = stop;
    while (last + 1 < offsets.size() && offsets[last + 1] <= byte_end) ++last;
    // A shaped ligature can span more than one editable grapheme.
    for (auto j = stop + 1; j <= last; ++j)
      positions[j] = std::lerp(start_x, pen, static_cast<float>(j - stop) / (last - stop));
    stop = last;
  }
  std::fill(positions.begin() + stop + 1, positions.end(), pen);
  return layout;
}

auto follow_caret_scroll(float scroll, float viewport_extent, float2 bounds, float2 reserve) noexcept -> float
{
  auto const max_scroll = std::max(0.f, bounds.x);
  auto const min_scroll = std::clamp(bounds.y - viewport_extent, 0.f, max_scroll);
  // Keep the caret in view even when there is no room for all the requested context.
  auto const reserved_min = std::clamp(bounds.y + reserve.y - viewport_extent, min_scroll, max_scroll);
  auto const reserved_max = std::clamp(bounds.x - reserve.x, reserved_min, max_scroll);
  return std::clamp(scroll, reserved_min, reserved_max);
}

auto block_caret_offset(std::span<uint const> offsets, uint caret, uint anchor) noexcept -> uint
{
  if (caret <= anchor) return caret;
  auto const stop = std::ranges::lower_bound(offsets, caret);
  return stop == offsets.begin() ? caret : stop[-1];
}

auto nearest_stop(AreaRow const& row, float x) noexcept -> AreaStop
{
  return *std::ranges::min_element(row.stops, {}, [x](auto const& stop) { return std::abs(stop.x - x); });
}

auto stop_x(AreaRow const& row, uint byte) noexcept -> float
{
  auto stop = std::ranges::lower_bound(row.stops, byte, {}, &AreaStop::byte);
  return stop != row.stops.end() ? stop->x : row.stops.back().x;
}

auto area_selection_rects(AreaLayout const& layout, uint2 selection, float2 origin, Rect clip, float newline_width, float underline) -> std::vector<Rect>
{
  auto rectangles = std::vector<Rect>{};
  for (auto i = layout.row_at(clip.top - origin.y); i < layout.rows.size(); ++i)
  {
    auto const& row = layout.rows[i];
    auto        y   = origin.y + row.top;
    if (y >= clip.bottom) break;
    auto begin           = row.stops.front().byte;
    auto end             = row.stops.back().byte;
    auto selects_newline = i + 1 < layout.rows.size() && end < layout.rows[i + 1].stops.front().byte &&
      selection.x <= end && selection.y > end;
    if (!selects_newline && (selection.x >= end || selection.y <= begin)) continue;
    auto first_x = origin.x + stop_x(row, std::max(selection.x, begin));
    auto last_x  = origin.x + stop_x(row, std::min(selection.y, end));
    if (selects_newline) last_x += newline_width;
    auto bottom = y + row.height;
    auto rect   = intersect(clip, { std::min(first_x, last_x), underline > 0.f ? std::max(y, bottom - underline) : y, std::max(first_x, last_x), bottom });
    if (!rect.empty()) rectangles.push_back(rect);
  }
  return rectangles;
}

auto make_area_layout(std::string_view value, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> AreaLayout
{
  auto layout       = AreaLayout{};
  auto scale        = size / FT_Pixel_Size;
  auto tracking     = cfg.tracking / scale;
  auto limit        = cfg.limit_len / scale;
  auto blank_height = std::optional<float>{};

  auto add_paragraph = [&](uint begin, uint end)
  {
    auto top       = layout.extent.y;
    auto paragraph = AreaParagraph{ top, top + size, {} };
    if (begin == end)
    {
      if (!blank_height)
      {
        auto handle = g_text_engine.parse(" ", cfg.family, cfg.style, cfg.direction, 0.f, 0.f, cfg.language);
        auto height = g_text_engine.get_parse_result(handle).extent.y * scale;
        blank_height = height > 0.f ? height : size;
      }
      paragraph.bottom = top + *blank_height;
      layout.rows.push_back({ top, *blank_height, { { begin, 0 } } });
    }
    else
    {
      // StringLiteral's view is NUL-terminated, so isolate the paragraph.
      auto text         = std::string{ value.substr(begin, end - begin) };
      auto local_styles = std::vector<TextStyleRange>{};
      for (auto const& range : styles)
      {
        if (range.end <= begin) continue;
        if (range.begin >= end) break;
        local_styles.push_back({ std::max<size_t>(range.begin, begin) - begin, std::min<size_t>(range.end, end) - begin, range.style });
      }
      auto literal = StringLiteral{ text };
      paragraph.text_id = get_text_id(literal, cfg.family, cfg.style, cfg.direction, tracking, limit, cfg.language, local_styles);
      paragraph.handle = g_text_engine.parse(literal, cfg.family, cfg.style, cfg.direction, tracking, limit, cfg.language, local_styles);
      auto const& result  = g_text_engine.get_parse_result(paragraph.handle);
      auto        offsets = get_grapheme_offsets(text);
      auto        height  = result.extent.y * scale;
      for (auto advance : result.advances)
        if (advance.y != 0.f)
        {
          height = advance.y * scale;
          break;
        }
      height = height > 0.f ? height : size;

      auto origin  = result.layout_offset.x * scale;
      auto x       = origin;
      auto row_top = top;
      layout.rows.push_back({ row_top, height, { { begin, x } } });
      auto stop = size_t{ 1 };
      auto wrap = size_t{};
      for (auto i = size_t{}; i < result.clusters.size();)
      {
        auto next = i + 1;
        while (next < result.clusters.size() && result.clusters[next] == result.clusters[i]) ++next;
        auto start_x   = x;
        auto line_jump = result.advances[next - 1].y != 0.f;
        for (; i < next; ++i) x += result.advances[i].x * scale;
        if (line_jump) x = origin + result.horizontal_wrap_ends[wrap++] * scale;
        auto byte_end = next < result.clusters.size() ? result.clusters[next] : offsets.back();
        auto last     = stop;
        while (last < offsets.size() && offsets[last] <= byte_end) ++last;
        for (auto j = stop; j < last; ++j)
          layout.rows.back().stops.push_back({ begin + offsets[j], std::lerp(start_x, x, static_cast<float>(j - stop + 1) / (last - stop)) });
        stop = last;
        if (line_jump)
        {
          row_top += height;
          x = origin;
          layout.rows.push_back({ row_top, height, { { begin + byte_end, x } } });
        }
      }
      for (; stop < offsets.size(); ++stop)
        layout.rows.back().stops.push_back({ begin + offsets[stop], x });
      paragraph.bottom = std::max(row_top + height, top + result.extent.y * scale);
      layout.extent.x = std::max(layout.extent.x, result.extent.x * scale);
    }
    layout.extent.y = paragraph.bottom;
    layout.paragraphs.push_back(paragraph);
  };

  auto begin = 0u;
  for (auto i = 0u; i < value.size();)
  {
    auto cp  = next_codepoint(value, i);
    auto end = i;
    i += cp.size;
    if (cp.codepoint != '\n' && cp.codepoint != '\r' && cp.codepoint != 0x2028 && cp.codepoint != 0x2029)
      continue;
    if (cp.codepoint == '\r' && i < value.size() && value[i] == '\n') ++i;
    add_paragraph(begin, end);
    begin = i;
  }
  add_paragraph(begin, static_cast<uint>(value.size()));
  return layout;
}

void move_area_caret(EditState& state, std::string_view value, InputSystem::TextEvent const& event, AreaLayout const& layout)
{
  auto&       caret   = state.current.caret;
  auto const& offsets = state.grapheme_offsets(value);
  caret = *std::lower_bound(offsets.begin(), offsets.end(), caret);
  state.current.anchor = *std::lower_bound(offsets.begin(), offsets.end(), state.current.anchor);
  auto row = layout.row_for(caret, state.caret_row);
  if (event.key == Key::Left || event.key == Key::Right)
  {
    state.preferred_x.reset();
    auto left = event.key == Key::Left;
    if (!event.shift && caret != state.current.anchor)
    {
      caret = left ? std::min(caret, state.current.anchor) : std::max(caret, state.current.anchor);
      row = layout.row_for(caret, {});
    }
    else if (left && row > 0 && layout.rows[row].stops.front().byte == caret &&
             layout.rows[row - 1].stops.back().byte == caret)
      --row;
    else if (!left && row + 1 < layout.rows.size() && layout.rows[row].stops.back().byte == caret &&
             layout.rows[row + 1].stops.front().byte == caret)
      ++row;
    else
    {
      auto stop = std::lower_bound(offsets.begin(), offsets.end(), caret);
      if (left && stop != offsets.begin()) --stop;
      if (!left && stop + 1 != offsets.end()) ++stop;
      caret = *stop;
      row = layout.row_for(caret, row);
    }
  }
  else if (event.key == Key::Up || event.key == Key::Down)
  {
    if (!state.preferred_x) state.preferred_x = stop_x(layout.rows[row], caret);
    if (event.key == Key::Up && row > 0) --row;
    if (event.key == Key::Down && row + 1 < layout.rows.size()) ++row;
    caret = nearest_stop(layout.rows[row], *state.preferred_x).byte;
  }
  else
  {
    state.preferred_x.reset();
    auto const& stops = layout.rows[row].stops;
    caret = event.key == Key::Home ? stops.front().byte : stops.back().byte;
  }
  state.caret_row = row;
  if (!event.shift) state.current.anchor = caret;
}

}
