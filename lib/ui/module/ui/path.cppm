export module tk.ui:path;

import tk.ui.color;
import tk.base;
import tk.string_id;

export namespace tk::ui {

/**
 * start to draw a path
 * @param p0 start point
 */
void path_begin(float2 p0) noexcept;

// path line
void path_line_to(float2 p1) noexcept;

/**
 * path arc
 * @param ccw whether counter clockwise
 */
void path_arc_to(float2 center, float2 p1, bool ccw) noexcept;

// path bezier quad draw
void path_quad_bezier_to(float2 p1, float2 p2) noexcept;

// path bezier cubic draw
void path_cubic_bezier_to(float2 p1, float2 p2, float2 p3) noexcept;

/**
 * path draw end
 * @param close close with a line
 */
void path_end(bool close = true, Color color = {}, float thickness = {}) noexcept;

/// start collecting closed shapes for a union boolean operation
void union_beg() noexcept;

/**
 * start collecting closed shapes for a cached filled union
 * @param cache_id stable ID for this logical union within the current window
 */
void union_beg(StringID cache_id) noexcept;

// draw union result of collected closed shapes
void union_end(Color color = {}, float thickness = {}) noexcept;

}
