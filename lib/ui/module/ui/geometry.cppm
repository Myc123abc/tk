export module tk.ui:geometry;

import :common;
import tk.ui.color;
import tk.base;
import tk.flag;

export namespace tk::ui {

/**
 * draw a rectangle
 * @param rounding corner radius
 * @param flags rounded corner selection
 */
void rectangle(float2 left_top, float2 right_bottom, Color color = {}, float thickness = {}, float rounding = {}, Flag<CornerFlag> flags = CornerFlag::all) noexcept;

// draw a triangle (clockwise)
void triangle(float2 p0, float2 p1, float2 p2, Color color = {}, float thickness = {}) noexcept;

// draw a circle
void circle(float2 center, float radius, Color color = {}, float thickness = {}) noexcept;

// draw a line
void line(float2 p0, float2 p1, Color color = {}, float thickness = 1.f) noexcept;

/**
 * draw an arc
 * @param ccw whether counter clockwise
 */
void arc(float2 center, float2 p0, float2 p1, bool ccw, Color color = {}, float thickness = 1.f) noexcept;

// draw a quad bezier
void quad_bezier(float2 p0, float2 p1, float2 p2, Color color = {}, float thickness = 1.f) noexcept;

// draw a cubic bezier
void cubic_bezier(float2 p0, float2 p1, float2 p2, float2 p3, Color color = {}, float thickness = 1.f) noexcept;

}
