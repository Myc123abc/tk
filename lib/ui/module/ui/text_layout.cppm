module;

#include <span>
#include <vector>
#include <string_view>

export module tk.ui:text_layout;

import :text;
import tk.ui.color;
import tk.base;
import tk.string_id;

export namespace tk::ui {

class TextLayout
{
public:
  enum class Direction
  {
    horizontal,
    vertical,
  };

  enum class TextOrder
  {
    forward,
    reverse,
  };

  enum class Alignment
  {
    center,
    left,
    right,
  };

  TextLayout() = default;

  TextLayout(std::span<StringLiteral const> texts, std::string_view family = {}, FontStyle style = {}, TextDirection direction = {}, std::string_view language = {}) noexcept;

  auto adjust_size(float size) noexcept -> TextLayout&;

  // Width is per label before padding. Zero uses the widest label.
  auto alignment(Alignment align = {}, Direction direction = {}, TextOrder order = {}, float width = 0) noexcept -> TextLayout&;

  void ignore_text(uint idx) noexcept { _texts.at(idx).ignore = true; }
  auto adjust_ratios(std::span<float> ratios) noexcept -> TextLayout&;

  void render() const noexcept;

  auto set_pos(float2 pos)          noexcept -> TextLayout& { _pos           = pos;      return *this; }
  auto set_pos(float x, float y)    noexcept -> TextLayout& { _pos           = { x, y }; return *this; }
  auto set_padding(float2 padding)  noexcept -> TextLayout& { _padding       = padding;  return *this; }
  auto set_padding_x(float padding) noexcept -> TextLayout& { _padding.x     = padding;  return *this; }
  auto set_padding_y(float padding) noexcept -> TextLayout& { _padding.y     = padding;  return *this; }
  auto set_color(Color color)       noexcept -> TextLayout& { _inner_color   = color;    return *this; }
  auto set_outer_color(Color color) noexcept -> TextLayout& { _outer_color   = color;    return *this; }
  auto set_outline_width(float w)   noexcept -> TextLayout& { _outline_width = w;        return *this; }

  auto& texts()         const noexcept { return _texts;         }
  auto  pos()           const noexcept { return _pos;           }
  auto  extent()        const noexcept { return _extent;        }
  auto  width()         const noexcept { return _extent.x;      }
  auto  height()        const noexcept { return _extent.y;      }
  auto  scale()         const noexcept { return _scale;         }
  auto  color()         const noexcept { return _inner_color;   }
  auto  outer_color()   const noexcept { return _outer_color;   }
  auto  outline_width() const noexcept { return _outline_width; }

  auto  unit_width()    const noexcept { return _max_width  + _padding.x; }
  auto  unit_height()   const noexcept { return _max_height + _padding.y; }

private:
  struct Text
  {
    std::string_view text;
    float2           pos;
    float2           extent;
    uint64           handle;
    bool             ignore{};
  };
  std::vector<Text> _texts;
  float2            _pos;
  float2            _extent;
  float             _scale{};

  Color             _inner_color;
  Color             _outer_color;
  float             _outline_width{};

  float             _max_width{};
  float             _max_height{};
  float2            _padding;
  Direction         _direction{};
  TextOrder         _text_order{};
};

}
