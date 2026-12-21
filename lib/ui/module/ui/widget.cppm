module;

#include <functional>
#include <optional>
#include <string_view>
#include <span>

export module tk.ui:widget;

import :text;
import :text_layout;
import tk.ui.color;
import tk.base;
import tk.string_id;

export namespace tk::ui {

struct ButtonState
{
  bool clicked{};
  bool double_click{};
  bool hovered{};
  bool move_out{};
  bool down{};
  bool dragged{};

  constexpr operator bool() const noexcept
  {
    return clicked;
  }  
};

/**
 * a button feature can custom shape
 * @param name name cannot be duplicate in the window
 * @param blocks_window_move whether pressing the button prevents window dragging
 * @return button state
 */
auto button(StringID name, float x, float y, float width, float height, bool blocks_window_move = true) noexcept -> ButtonState;

/**
 * normal button
 * @param name name cannot be duplicate in the window
 * @return button state
 */
auto button(
  StringID name,
  float    x,
  float    y,
  float    width,
  float    height,
  Color    color,
  Color    hover_color,
  Color    click_color = {}) noexcept -> ButtonState;

// Draw a button with a centered text label.
auto button_text(
  StringID      name,
  StringLiteral label,
  float2        pos,
  float2        extent,
  float         text_size,
  Color         text_color,
  Color         color,
  Color         hover_color,
  Color         click_color = {}) noexcept -> ButtonState;

// Derive the ID from the label and widget kind within the current ID scope.
auto button_text(StringLiteral label, float2 pos, float2 extent, float text_size,
                 Color text_color, Color color, Color hover_color,
                 Color click_color = {}) noexcept -> ButtonState;

/**
 * draw a button, can draw an icon in the center of button
 * default have a color lerp animation when cursor hover on button and leave on it
 * @param name name cannot be duplicate in the window
 * @param icon_update_func the function be called for draw icon by ui draw api,
 *                         Color is used for icon color lerp changed,
 * @return button state
 */
auto button(
  StringID                                 name,
  float                                    x,
  float                                    y,
  float                                    width,
  float                                    height,
  Color                                    button_color,
  Color                                    button_hover_color,
  Color                                    mouse_down_color,
  std::function<void(float, float, Color)> icon_update_func,
  float                                    icon_width,
  float                                    icon_height,
  Color                                    icon_color,
  Color                                    icon_hover_color) noexcept -> ButtonState;

struct CheckBoxConfig
{
  float                thickness{ 4 };
  float                inset{ 2 };
  Color                color;
  std::optional<Color> inner_color;
  std::optional<Color> hover_color;
  std::optional<Color> hover_inner_color;
  std::optional<Color> click_color;
  std::optional<Color> click_inner_color;
  float                text_size{};
  Color                text_color;
  float                text_spacing{ 4 };
};

/**
 * draw a checkbox.
 * @return checked value
 */
auto check_box(StringID name, float2 pos, float extent, bool& is_checked, CheckBoxConfig const& cfg = {}) noexcept -> bool;

/**
 * Draw a checkbox with text on its right.
 * @param name name cannot be duplicate in the window
 * @param pos left top of the entire control
 * @return extent of the checkbox and label
 */
auto check_box(StringID name, StringLiteral label, float2 pos, bool& is_checked, CheckBoxConfig const& cfg = {}) noexcept -> float2;

// Derive the ID from the label and widget kind within the current ID scope.
auto check_box(StringLiteral label, float2 pos, bool& is_checked, CheckBoxConfig const& cfg = {}) noexcept -> float2;

struct SliderConfig
{
  Color bar_color;
  Color bar_hover_color;
  Color progress_color;
  Color progress_hover_color;
  bool  is_bar_clickable{ true };
  bool  rounding{};
  bool  vertical{};
  bool  reverse{};

  struct DrawConfig
  {
    float  bar_thickness{};
    float2 knob_extent;
    Color  knob_color;
    Color  knob_hover_color;
    std::function<void(float2, float2, Color)> knob_draw;
  };
  std::optional<DrawConfig> draw_cfg;

  static auto CircleKnob(float bar_thickness, float radius, Color color, Color hover_color) noexcept -> DrawConfig;
  static auto RectKnob(float bar_thickness, float2 ext, Color color, Color hover_color, float rounding) noexcept -> DrawConfig;
};

/**
 * draw a slider.
 * horizontal grows left to right, vertical grows bottom to top, reverse flips it
 * @param name name cannot be duplicate in the window
 * @param beg minimum value
 * @param end maximum value
 * @param v slider value, clamped to [beg, end]
 * @return whether the slider was released after dragging
 */
auto slider(StringID name, float x, float y, float width, float height, float beg, float end, float& v, SliderConfig const& cfg) noexcept -> bool;

struct SelectListConfig
{
  float                 text_size{ 14 };
  float                 width{};     // content width excluding padding, 0 fits the widest label
  float4                padding{};   // left, top, right, bottom
  std::string_view      family;
  FontStyle             style{};
  Color                 text_color{ 0x000000ff };
  Color                 item_color{};
  Color                 hover_color;
  Color                 click_color;    // alpha 0 disables the click color
  Color                 selected_color; // background of the selected item, alpha 0 disables the highlight
  Color                 border_color{};
  TextLayout::Alignment align{ TextLayout::Alignment::left };
};

struct SelectListState
{
  int    hovered{ -1 };  // hovered item index, -1 if none
  int    clicked{ -1 };  // clicked item index this frame, -1 if none
  float2 extent;         // extent of the whole list

  constexpr operator bool() const noexcept
  {
    return clicked >= 0;
  }
};

/**
 * draw a vertical list of text items, a clicked item becomes the selected one.
 * it only draws the list itself, so it can be the body of a combo box or a popup menu.
 * @param name name cannot be duplicate in the window
 * @param pos left top of the list
 * @param items item texts, empty list draws nothing
 * @param selected selected index, -1 for no selection, updated when an item is clicked
 * @return select list state
 */
auto select_list(StringID name, float2 pos, std::span<StringLiteral const> items, int& selected, SelectListConfig const& cfg = {}) noexcept -> SelectListState;

}
