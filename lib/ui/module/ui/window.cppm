module;

#include <optional>
#include <functional>

export module tk.ui:window;

import tk.ui.color;
import tk.ui.window_config;
import tk.base;
import tk.string_id;

export namespace tk::ui {

/**
 * get cursor position
 * @return cursor position
 */
auto get_cursor_pos() noexcept -> float2;

/**
 * get cursor position on window
 * @return cursor position
 */
auto get_cursor_pos_on_window() noexcept -> float2;

/**
 * begin a window
 * @param name unique name among top-level windows
 * @param extent window client extent; controls determine it when omitted
 * @param pos window position; the system chooses it when omitted
 * @param is_closed make the window can be closed if is_closed is not nullptr,
 *                  and this is only a flag to indicate whether the window is closed,
 *                  if you want to close the window, stop call the begin and end of this window
 */
void begin(StringID name, std::optional<float2> extent = {}, std::optional<float2> pos = {}, bool* is_closed = {}, WindowConfig const& cfg = {}) noexcept;

// end a window
void end() noexcept;

struct SubWindowConfig
{
  WindowConfig window{ .display_title_bar = true, .display_window_shadow = true };
  bool         modal{ true };
};

/**
 * Begin an owned window inside its parent's begin()/end() scope. Names are
 * unique within each parent. Omitting extent sizes the subwindow to its
 * content when it opens. Balance drawing scopes before calling. Use
 * is_closed to receive the subwindow's close state, and stop submitting the
 * subwindow when you want it closed. Pair each call with end_sub(). Owned
 * windows follow their parent's minimize and close.
 */
void begin_sub(StringID name, std::optional<float2> extent = {}, std::optional<float2> pos = {}, bool* is_closed = {}, SubWindowConfig const& cfg = {}) noexcept;
// End the subwindow's drawing scope and report its close state through is_closed.
void end_sub() noexcept;

// Call after begin() or begin_sub(), before drawing the window contents.
void set_background(Color color) noexcept;

/**
 * Draw on the current window's title bar during end().
 * The callback origin is the title bar's left-top corner.
 * @param func receives the drawable title bar extent excluding window controls
 */
void draw_on_title_bar(std::move_only_function<void(float2)>&& func) noexcept;

/**
 * Register a close callback for the current window update. The callback runs
 * once during end() for a title-bar or native close request. Return true to
 * accept the request or false to keep the window open. Register each frame and
 * draw any confirmation window during the regular window update.
 */
void on_close_requested(std::move_only_function<bool()>&& handler) noexcept;

/**
 * set cursor move invalid area
 * every frame rendering will be reset
 */
void add_move_invalid_area(float2 left_top, float2 right_bottom) noexcept;

/**
 * get window extent in current update function of window
 * @return extent of window
 */
auto window_extent() noexcept -> float2;

/**
 * get window position in current update function of window
 * @return position of window
 */
auto window_pos() noexcept -> float2;

/**
 * get window extent in current update function of window
 * @return extent of window without titlebar
 */
auto window_drawable_extent() noexcept -> float2;

/**
 * whether current window is maximized
 * @return is window fullscreen
 */
auto is_maximized_window() noexcept -> bool;

// maximize window
void maximize_window() noexcept;

/**
 * whether current window is fullscreen
 * @return is window fullscreen
 */
auto is_fullscreen_window() noexcept -> bool;

// fullscreen window
void fullscreen_window() noexcept;

// restore window if fullscreen
void restore_fullscreen_window() noexcept;

}
