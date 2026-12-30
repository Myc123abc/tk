module;

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

export module tk.ui.pen;

import tk.base;
import tk.clock;
import tk.hash;
import tk.log;
import tk.rect;
import tk.string_id;
import tk.ui;

export namespace tk::ui {

struct PenConfig
{
  float2 origin{ 24, 24 };
  float2 section_gap{ 20, 20 };

  struct Heading
  {
    float      size{ 16 };
    Color      color{ 0x182824ff };
    TextConfig text{ .family = "Source Code Pro" };
    float2     gap{ 8, 8 };
  } heading;

  struct CheckBox
  {
    CheckBoxConfig style
    {
      .thickness        = 2,
      .inset            = 2,
      .color            = 0x25705aff,
      .text_size        = 16,
      .text_color       = 0x182824ff,
      .hover_text_color = 0x25705aff,
      .click_text_color = 0x124c3bff,
    };
    float2 gap{ 16, 16 };
  } check_box;

  struct SelectList
  {
    SelectListConfig style
    {
      .text_size      = 15,
      .padding        = { 12, 6, 12, 6 },
      .text_color     = 0x182824ff,
      .item_color     = 0xe2ebe7ff,
      .hover_color    = 0xd1dfd8ff,
      .click_color    = 0xc6d4ceff,
      .selected_color = 0x91d2bbff,
      .border_color   = 0xc6d4ceff,
    };
    float2 gap{ 8, 8 };
  } select_list;

  struct Button
  {
    float  text_size{ 15 };
    Color  text_color{ 0x182824ff };
    float2 padding{ 12, 6 };
    float2 gap{ 8, 8 };
    ButtonConfig style
    {
      .color       = 0xe2ebe7ff,
      .hover_color = 0xd1dfd8ff,
      .click_color = 0xc6d4ceff,
    };
  } button;

  struct TextInput
  {
    float2       extent{ 688, 51 };
    float2       area_extent{ 688, 141 };
    float        size{ 20 };
    Color        color{ 0x182824ff };
    Color        focus_color{ 0x25705aff };
    Color        border_color{ 0xc6d4ceff };
    float        border_thickness{ 1.f };
    float        focus_thickness{ 2.f };
    float        border_radius{ 6.f };
    Microseconds focus_duration{ 200ms };
    TextConfig   text{ .family = "Source Code Pro" };
    bool         wrap{ true };
    float2       gap{ 16, 16 };

    TextInputOptions options
    {
      .padding         = { 14, 10 },
      .caret           = TextCaretConfig{ .color = focus_color },
      .selection_color = 0x91d2bb75,
      .scrollbar       = ScrollbarConfig{},
    };
  } text_input;
};

class Pen
{
public:
  enum class Alignment { flow, start, center, end, space_between, space_evenly };

  Pen() = default;
  explicit Pen(PenConfig const& cfg) : _cfg{ cfg } {}

  auto& draw_on_sameline() noexcept
  {
    _draw_vertical = false;
    return *this;
  }

  auto& draw_on_newline() noexcept
  {
    _shared_btn_extent.reset();
    _same_line_pos.reset();
    _draw_vertical = true;
    return *this;
  }

private:
  auto advance_pos() noexcept -> float2
  {
    if (_draw_vertical)
    {
      _pos.y += _next_gap.y;
      return _pos;
    }
    if (_same_line_pos)
      _same_line_pos->x += _next_gap.x;
    else
      _same_line_pos = _pos + float2{ 0, _next_gap.y };
    return *_same_line_pos;
  }

  void adjust_pos(float2 extent) noexcept
  {
    if (_draw_vertical)
    {
      _pos.y += extent.y;
      return;
    }
    _same_line_pos->x += extent.x;
    _pos.y = std::max(_pos.y, _same_line_pos->y + extent.y);
  }

public:
  auto& draw_text(StringLiteral text, Color text_color = color::black, float size = 14.f, TextConfig const& cfg = {}) noexcept
  {
    adjust_pos(ui::text(text, advance_pos(), size, text_color, cfg).extent);
    _next_gap = _cfg.section_gap;
    return *this;
  }

  auto& draw_heading(StringLiteral text) noexcept
  {
    auto const& cfg = _cfg.heading;
    adjust_pos(ui::text(text, advance_pos(), cfg.size, cfg.color, cfg.text).extent);
    _next_gap = cfg.gap;
    return *this;
  }

  // Reserve the same space while the image loads and return ui::image's status.
  auto draw_image(std::string_view path, float2 extent) noexcept
  {
    auto const pos    = advance_pos();
    auto       result = ui::image(path, pos, pos + extent);
    adjust_pos(extent);
    _next_gap = _cfg.section_gap;
    return result;
  }

  auto& draw_on_titlebar(StringLiteral text, float2 extent, std::string_view icon_path = {}) noexcept
  {
    constexpr auto font_size    = 12.f;
    constexpr auto left_padding = 8.f;
    constexpr auto icon_size    = 16.f;
    constexpr auto icon_gap     = 6.f;
    auto text_x = left_padding;
    if (!icon_path.empty() && extent.x > 0 && extent.y > 0)
    {
      auto const icon_pos = float2{ left_padding, (extent.y - icon_size) / 2 };
      auto       result   = ui::image(icon_path, icon_pos, icon_pos + float2{ icon_size, icon_size });
      if (!result && !result.error().is<ImageLoadError::loading>())
      {
        static auto warned_icons = StringSet{};
        if (!warned_icons.contains(icon_path))
        {
          warned_icons.emplace(icon_path);
          result.error().visit(
            [&](ImageLoadError::unexist) { warn("Title-bar icon does not exist: {}", icon_path); },
            [&](ImageLoadError::decode_failed const& error) { warn("Could not load title-bar icon {}: {}", icon_path, error.msg); },
            [](ImageLoadError::loading) {}
          );
        }
      }
      text_x += icon_size + icon_gap;
    }

    auto const& heading    = _cfg.heading;
    auto const text_height = ui::text(text, font_size, heading.text).extent.y;
    auto const top         = std::max(0.f, (extent.y - text_height) / 2);
    ui::text(text, { text_x, top }, font_size, heading.color, heading.text);
    return *this;
  }

  auto draw_select_list(StringID name, std::span<StringLiteral const> items, int& selected) noexcept -> SelectListState
  {
    auto state = select_list(name, advance_pos(), items, selected, _cfg.select_list.style);
    adjust_pos(state.extent);
    _next_gap = _cfg.select_list.gap;
    return state;
  }

  auto& draw_check_box(StringLiteral text, bool& is_checked) noexcept
  {
    auto const& cfg = _cfg.check_box;
    adjust_pos(check_box(text, advance_pos(), is_checked, cfg.style));
    _next_gap = cfg.gap;
    return *this;
  }

private:
  template <typename Items, typename Label>
  void measure_button_extent(Items const& items, Label label) noexcept
  {
    auto const& cfg = _cfg.button;
    _shared_btn_extent.reset();
    for (auto const& item : items)
    {
      auto ext = ui::text(label(item), cfg.text_size).extent;
      _shared_btn_extent = max(_shared_btn_extent.value_or(float2{}), ext);
    }
    if (_shared_btn_extent)
      *_shared_btn_extent += cfg.padding * 2.f;
  }

public:
  template <typename Items>
  auto& set_button_extent(Items const& items) noexcept
  {
    measure_button_extent(items, [](auto const& item) { auto const& [label, _] = item; return label; });
    return *this;
  }

  // Explicit alignment uses the remaining row width and preserves the pen direction.
  template <std::size_t N>
  auto draw_buttons(StringLiteral const (&labels)[N], Alignment align = Alignment::flow) noexcept -> std::array<ButtonState, N>
  {
    auto const prev_btn_extent = _shared_btn_extent;
    auto const temporary_row   = _draw_vertical && align != Alignment::flow;
    measure_button_extent(labels, std::identity{});
    auto gap = _cfg.button.gap.x;
    if (align != Alignment::flow)
    {
      if (temporary_row) draw_on_sameline();
      auto const start = advance_pos();
      auto const width = ui::window_drawable_extent().x - _cfg.origin.x - start.x;
      auto const space = width - N * _shared_btn_extent->x;
      auto const extra = std::max(0.f, space - (N - 1) * gap);
      auto offset = 0.f;
      switch (align)
      {
      case Alignment::center: offset = extra / 2; break;
      case Alignment::end:    offset = extra;     break;
      case Alignment::space_between:
        if constexpr (N > 1) gap += extra / (N - 1);
        break;
      case Alignment::space_evenly:
        offset = std::min(extra / 2, space / (N + 1));
        offset = std::max(0.f, offset);
        gap    = std::max(gap, offset);
        break;
      default: break;
      }
      _next_gap.x = offset;
    }
    std::array<ButtonState, N> states{};
    for (std::size_t i = 0; i < N; ++i)
    {
      if (i) _next_gap.x = gap;
      states[i] = draw_button(labels[i]);
    }
    if (temporary_row) draw_on_newline();
    _shared_btn_extent = prev_btn_extent;
    return states;
  }

  auto last_button_rect() const noexcept -> Rect const& { return _last_btn_rect; }
  auto draw_button(StringLiteral text) noexcept -> ButtonState
  {
    auto const& cfg = _cfg.button;
    auto ext = _shared_btn_extent ? *_shared_btn_extent : ui::text(text, cfg.text_size).extent;
    auto pos = advance_pos();
    _last_btn_rect = Rect{ pos, pos + ext };
    auto res = ui::button_text(text, pos, ext, cfg.text_size, cfg.text_color, cfg.style);
    adjust_pos(ext);
    _next_gap = cfg.gap;
    return res;
  }

  auto& set_text_caret(TextCaretStyle style, bool blink) noexcept
  {
    auto& caret = _cfg.text_input.options.caret;
    if (!caret) caret.emplace().color = _cfg.text_input.focus_color;
    caret->style = style;
    caret->blink = blink;
    return *this;
  }

  auto& set_text_wrap(bool wrap) noexcept
  {
    _cfg.text_input.wrap = wrap;
    return *this;
  }

  auto& retain_text_focus(std::span<Rect const> areas) noexcept
  {
    _cfg.text_input.options.focus_retaining_areas = areas;
    return *this;
  }

  auto draw_text_input(std::string& value, std::optional<std::reference_wrapper<TextStyleRanges>> styles = {}) noexcept -> TextInputResult
  {
    auto const& cfg = _cfg.text_input;
    auto pos = advance_pos();
    auto res = ui::text_input(pos, cfg.extent, cfg.size, cfg.color, value, cfg.text, styles, cfg.options);
    draw_text_input_border(value, pos, cfg.extent, res.is_actived);
    adjust_pos(cfg.extent);
    _next_gap = cfg.gap;
    return res;
  }

  auto draw_text_area(std::string& value, std::optional<std::reference_wrapper<TextStyleRanges>> styles = {}) noexcept -> TextInputResult
  {
    auto const& cfg = _cfg.text_input;
    auto pos = advance_pos();
    auto res = ui::text_area(pos, cfg.area_extent, cfg.size, cfg.color, value, cfg.text, styles, cfg.wrap, cfg.options);
    draw_text_input_border(value, pos, cfg.area_extent, res.is_actived);
    adjust_pos(cfg.area_extent);
    _next_gap = cfg.gap;
    return res;
  }

  auto& next_section() noexcept
  {
    _shared_btn_extent.reset();
    _next_gap = _cfg.section_gap;
    return *this;
  }

private:
  void draw_text_input_border(std::string const& value, float2 pos, float2 extent, bool active) noexcept
  {
    auto const& cfg = _cfg.text_input;
    auto id        = StringID{ reinterpret_cast<uint64>(&value) };
    auto focus     = static_cast<float>(ui::ping_pong(id, active, cfg.focus_duration));
    auto color     = ui::lerp(cfg.border_color, cfg.focus_color, focus);
    auto thickness = std::lerp(cfg.border_thickness, cfg.focus_thickness, focus);
    ui::rectangle(pos, pos + extent, color, thickness, cfg.border_radius);
  }

  PenConfig             _cfg;
  bool                  _draw_vertical{ true };
  float2                _pos{ _cfg.origin };
  std::optional<float2> _same_line_pos;
  float2                _next_gap;
  std::optional<float2> _shared_btn_extent;
  Rect                  _last_btn_rect;
};

}
