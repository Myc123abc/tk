module;

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

export module tk.window:window;

import :compositor;
import :config;
import tk.base;
import tk.rect;
import tk.ui.window_config;

export namespace tk::window {

enum class ResizeType
{
  none,
  left_top,
  right_top,
  left_bottom,
  right_bottom,
  left,
  right,
  top,
  bottom,
};

class Window
{
  friend class WindowManager;
public:
  Window()                         = default;
  ~Window()                        = default;
  Window(Window const&)            = default;
  Window(Window&&)                 = default;
  Window& operator=(Window const&) = default;
  Window& operator=(Window&&)      = default;

  void init(std::optional<float2> pos, uint width, uint height, ui::Backdrop const& backdrop, HWND owner) noexcept;
  void init_logical(int x, int y, uint width, uint height, float scale) noexcept;
  void init_auxiliary(int x, int y, uint width, uint height) noexcept;
  void destroy() const noexcept;
  
  auto shadow_thickness() const noexcept -> LONG { return Window_Shadow_Thickness * _scale; }
  auto resize_thickness() const noexcept -> LONG { return Window_Resize_Thickness * _scale; }
  auto real_x()      const noexcept -> int      { return _x      - shadow_thickness();     }
  auto real_y()      const noexcept -> int      { return _y      - shadow_thickness();     }
  auto real_width()  const noexcept -> uint { return _width  + shadow_thickness() * 2; }
  auto real_height() const noexcept -> uint { return _height + shadow_thickness() * 2; }
  auto real_rect()   const noexcept { return Rect{ _rect.left   - shadow_thickness(),
                                                   _rect.top    - shadow_thickness(),
                                                   _rect.right  + shadow_thickness(),
                                                   _rect.bottom + shadow_thickness() }; }
  auto rect() const noexcept { return _rect; }
  auto resize_rect() const noexcept { return Rect{ _rect.left   - resize_thickness(),
                                                   _rect.top    - resize_thickness(),
                                                   _rect.right  + resize_thickness(),
                                                   _rect.bottom + resize_thickness() }; }
 
  auto content_pos() const noexcept { return float2(shadow_thickness()); }
  auto content_rect() const noexcept { return Rect{ shadow_thickness(),
                                                    shadow_thickness(),
                                                    _width  + shadow_thickness(),
                                                    _height + shadow_thickness() }; }
  auto shadow_rect() const noexcept { return Rect{ 0, 0, _width + shadow_thickness() * 2, _height + shadow_thickness() * 2 }; }

  auto contains_point(int2 p) const noexcept -> bool;

  auto handle() const noexcept { return _handle; }
  auto pos() const noexcept { return int2{ _x, _y }; }
  auto real_pos() const noexcept { return float2 { _x - shadow_thickness(), _y - shadow_thickness() }; }
  auto cursor_pos() const noexcept -> int2;
  auto real_cursor_pos() const noexcept -> int2;

  auto real_extent() const noexcept { return uint2{ _width + shadow_thickness() * 2, _height + shadow_thickness() * 2 }; }

  auto is_active() const noexcept { return IsWindowEnabled(_handle) && GetForegroundWindow() == _handle; }
  auto is_mouse_pass_through_area() const noexcept -> bool;

  auto x() const noexcept { return _x; }
  auto y() const noexcept { return _y; }
  auto width() const noexcept { return _width; }
  auto height() const noexcept { return _height; }
  auto scale() const noexcept { return _scale; }

  auto is_fullscreen() const noexcept { return _fullscreen; }
  auto is_maximized() const noexcept { return _maximized; }
  auto is_moving() const noexcept { return _moving; }
  auto is_resizing() const noexcept { return _resizing; }
  auto is_moving_or_resizing() const noexcept { return _moving || _resizing; }
  auto is_move_from_maximize() const noexcept { return _move_from_maximize; }
  void move_with_pos(int x, int y) noexcept;
  auto move_from_maximize() noexcept -> int2;
  void move_end() noexcept;
  void adjust_offset(ResizeType type, int2 point, int& dx, int& dy) const noexcept;
  void resize(ResizeType type, int dx, int dy) noexcept;
  void resize_end() noexcept;
  void resize_by_scale(float scale, float ratio, float2 cursor_pos, float2 left_button_down_window_cusor_pos) noexcept;
  void reset_pos_size() noexcept;
  void update_by_real_rect(Rect rect, float scale) noexcept;
  void update_by_rect(Rect rect, float scale) noexcept;

  void maximize() noexcept;
  void minimize() noexcept;
  void cancel_maximize(Rect rect, float scale) noexcept;
  void restore() noexcept;
  void fullscreen() noexcept;
  void restore_fullscreen() noexcept;
  void cancel_fullscreen(Rect rect, float scale) noexcept;
  void cancel_fullscreen_maximize(Rect rect, float scale) noexcept;

  auto get_resize_type(int2 p) const noexcept -> ResizeType;

  auto monitor() const noexcept { return _monitor; }
  auto set_monitor(std::string monitor) noexcept { _monitor = monitor; }

  void add_move_invalid_area(Rect rect) noexcept;
  void add_text_cursor_area(Rect rect) noexcept;
  void clear_interaction_areas() noexcept
  {
    _move_invalid_areas.clear();
    _text_cursor_areas.clear();
  }

  auto& cfg() noexcept { return _cfg; }
  auto& cfg() const noexcept { return _cfg; }

private:
  void update_by_rect() noexcept;
  void update_rect() noexcept;
  auto cursor_valid_area()  const noexcept -> Rect;

  void left_offset(int dx)   noexcept;
  void top_offset(int dy)    noexcept;
  void right_offset(int dx)  noexcept;
  void bottom_offset(int dy) noexcept;
  
  auto min_width() const noexcept { return Window_Min_Width * _scale; }
  auto min_height() const noexcept { return Window_Min_Height * _scale; }

  void init_blur_window(ui::Backdrop const& backdrop) noexcept;
  void update_blur_window(ui::Backdrop const& backdrop) noexcept;
  void keep_blur_window_behind() const noexcept;
  void keep_blur_window_behind_move() const noexcept;
  void keep_blur_window_behind_resize() const noexcept;
  void resize_blur_window(Rect rect) const noexcept;
  void remove_blur_window() noexcept;
  void resize_window() const noexcept;
  void move_window() const noexcept;
public:
  void show_blur_window(HWND backdrop) const noexcept;

private:
  int                  _x{};
  int                  _y{};
  uint                 _width{};
  uint                 _height{};
  HWND                 _handle{};
  float                _scale{ 1.f };
  bool                 _fullscreen{};
  bool                 _maximized{};
  bool                 _moving{};
  bool                 _move_from_maximize{};
  bool                 _resizing{};
  Rect                 _rect{};
  Rect                 _backup_rect{};
  std::string          _monitor{};
  std::vector<Rect>    _move_invalid_areas;
  std::vector<Rect>    _text_cursor_areas;
  HWND                 _blur_window{};
  Compositor::Resource _blur_res{};
  ui::WindowConfig     _cfg{};
};

}
