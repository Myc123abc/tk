module;

#include <algorithm>
#include <cmath>

export module tk.ui.color;

import tk.base;

export namespace tk::ui {

struct Color
{
private:
  static constexpr auto inv_255 = 1.f / 255;

public:
  Color() = default;

  // Packed 0xRRGGBBAA.
  constexpr Color(uint color) noexcept
  {
    r = static_cast<float>((color >> 24) & 0xFF) * inv_255;
    g = static_cast<float>((color >> 16) & 0xFF) * inv_255;
    b = static_cast<float>((color >> 8 ) & 0xFF) * inv_255;
    a = static_cast<float>((color      ) & 0xFF) * inv_255;
  }

  Color(float4 color) noexcept
    : r(color.x), g(color.y), b(color.z), a(color.w) {}

  Color(float r, float g, float b, float a) noexcept
    : r(r), g(g), b(b), a(a) {}

  operator float4() const noexcept { return { r, g, b, a }; }

  // Packed 0xRRGGBB with opacity clamped to [0, 1]. Defaults to fully opaque.
  [[nodiscard]] static constexpr auto rgb(uint packed_rgb, float opacity = 1.f) noexcept -> Color
  {
    auto color = Color{ packed_rgb << 8 };
    color.a = std::clamp(opacity, 0.f, 1.f);
    return color;
  }

  auto to_uint() const noexcept -> uint
  {
    auto to_u8 = [](float x) noexcept -> uint
    {
      x = std::clamp(x, 0.f, 1.f);
      return std::lround(x * 255);
    };
   return
      to_u8(r) << 24 |
      to_u8(g) << 16 |
      to_u8(b) <<  8 |
      to_u8(a);
  }

  auto operator==(Color col) const noexcept { return r == col.r && g == col.g && b == col.b && a == col.a; }
  auto operator!=(Color col) const noexcept { return !operator==(col); }

  float r{}, g{}, b{}, a{};
};

namespace color {

// Packed RGBA values use the 0xRRGGBBAA layout.
inline constexpr Color transparent{ 0x00000000u };
inline constexpr Color black      { 0x000000ffu };
inline constexpr Color white      { 0xffffffffu };
inline constexpr Color dark_gray  { 0x404040ffu };
inline constexpr Color gray       { 0x808080ffu };
inline constexpr Color light_gray { 0xd3d3d3ffu };

inline constexpr Color red        { 0xff0000ffu };
inline constexpr Color orange     { 0xffa500ffu };
inline constexpr Color yellow     { 0xffff00ffu };
inline constexpr Color green      { 0x008000ffu };
inline constexpr Color lime       { 0x00ff00ffu };
inline constexpr Color teal       { 0x008080ffu };
inline constexpr Color cyan       { 0x00ffffffu };
inline constexpr Color blue       { 0x0000ffffu };
inline constexpr Color purple     { 0x800080ffu };
inline constexpr Color magenta    { 0xff00ffffu };
inline constexpr Color pink       { 0xffc0cbffu };

}

}
