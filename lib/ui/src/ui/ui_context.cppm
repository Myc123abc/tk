module;

#include <windows.h>

#include <cassert>
#include <chrono>
#include <deque>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

export module tk.ui.context;

import tk.base;
import tk.clock;
import tk.error_handling;
import tk.hash;
import tk.rect;
import tk.renderer;
import tk.singleton;
import tk.string_id;
import tk.ui;
import tk.window;

using namespace tk::window;

export namespace tk::ui {

auto is_caps_locked() noexcept -> bool;

struct SelectListLayout
{
  auto get(std::span<StringLiteral const> items, SelectListConfig const& cfg) noexcept -> TextLayout&;

  uint64 last_frame{};

private:
  std::vector<std::string> _labels;
  std::vector<uint64>      _label_ids;
  std::string              _family;
  TextLayout               _layout;
  FontStyle                _style{};
  TextLayout::Alignment    _alignment{};
  float                    _text_size{};
  float                    _width{};
  float                    _padding_y{};
  uint64                   _parse_revision{};
};

struct WindowContext
{
  WindowContext() = default;
  WindowContext(HWND handle) noexcept : handle(handle) {}

  StringID                                     name{};
  HWND                                         handle{};
  WindowContext*                               owner{};
  bool                                         modal{};
  std::size_t                                  modal_children{};
  bool                                         is_called{};
  bool                                         can_be_closed{};
  bool                                         handles_close_requests{};
  bool                                         close_requested{};
  bool                                         is_closed{};
  float2                                       render_pos{};
  bool                                         need_clear{};
  bool                                         set_fullscreen{};
  bool                                         first_time_call{ true };
  bool                                         auto_size{};
  bool                                         auto_size_waiting_for_content{};
  std::optional<float2>                        init_extent;
  std::optional<float2>                        init_pos;
  std::optional<TimePoint>                     animation_timestamp;
  Rect                                         monitor_work_rect;
  Rect                                         content_bounds;
  FrameData                                    frame_data;
  std::unordered_map<size_t, float2>           scroll_offsets;
  std::unordered_map<size_t, SelectListLayout> select_list_layouts;
};

class UIContext : public Singleton<UIContext>
{
  friend class Singleton<UIContext>;
  friend struct WindowContext;
  friend class Tween;

  UIContext() = default;
  ~UIContext() = default;

public:
  void init() noexcept;
  void destroy() noexcept;

  void close_window() noexcept;

  auto begin(StringID name, std::optional<float2> extent, std::optional<float2> pos, bool* is_closed, WindowConfig const& cfg, WindowContext* owner = {}, bool modal = false) noexcept -> bool;
  void end() noexcept;
  void begin_sub(StringID name, std::optional<float2> extent, std::optional<float2> pos, bool* is_closed, SubWindowConfig const& cfg) noexcept;
  void end_sub() noexcept;

  void check_draw() const noexcept;

  void render() noexcept;

  auto is_hover_on(size_t id, Rect rc) noexcept -> bool;
  auto is_hover_on(size_t id, float2 left_top, float2 right_bottom) noexcept { return is_hover_on(id, { left_top, right_bottom }); }
  auto register_widget(Rect rect, bool blocks_window_move = true) noexcept -> Rect;
  auto widget_client_rect(Rect rect) const noexcept -> Rect;
  auto widget_to_client(float2 pos) const noexcept -> float2;
  auto client_to_widget(float2 pos) const noexcept -> float2;
  void add_move_invalid_area(Rect rect) noexcept;
  void register_item(Rect rect) noexcept;
  void custom_transform_beg() noexcept { ++_custom_transform_depth; }
  void custom_transform_end() noexcept { err_if(_custom_transform_depth == 0, "transform_end called without transform_beg"); --_custom_transform_depth; }
  auto has_custom_transform() const noexcept { return _custom_transform_depth != 0; }

  void set_render_pos(float x, float y) noexcept { _wnd_ctx->render_pos = { x + Window_Shadow_Thickness, y + Window_Shadow_Thickness }; }
  auto get_render_pos() const noexcept { return _wnd_ctx->render_pos; }
  // Raw physical pixels for window-space hit testing.
  auto cursor_pos_on_window() const noexcept { return _cursor_pos_on_window; }
  // Logical widget coordinates after DPI/title-bar conversion, without undoing
  // viewport or custom transforms.
  auto cursor_pos_for_widget() const noexcept -> float2;
  auto can_hover_current_window() const noexcept { return _can_hover_current_window; }

  void render_on(float x, float y, std::move_only_function<void()>&& func) noexcept;

  auto generic_id(StringID name) noexcept -> size_t;
  auto generic_id(StringID kind, StringLiteral label) noexcept -> size_t;
  template <typename... Parts>
  auto get_id(StringID name, Parts const&... parts) const noexcept -> size_t
  {
    return scoped_id(name, parts...);
  }
  void push_id(StringID name) noexcept;
  void pop_id() noexcept;
  auto scroll_offset(size_t id) noexcept -> float2& { return _wnd_ctx->scroll_offsets[id]; }
  auto select_list_layout(size_t id) noexcept -> SelectListLayout&
  {
    auto& entry = _wnd_ctx->select_list_layouts[id];
    entry.last_frame = _frame_index;
    return entry;
  }

  auto delta_time()              const noexcept { return _delta_time;  }
  auto last_frame_end()          const noexcept { return _frame_start; }
  auto was_idle()                const noexcept { return _was_idle;    }

  void request_animation_frame() noexcept { _next_wakeup = TimePoint::min(); }
  void request_wakeup_after(Microseconds delay) noexcept;
  auto get_wait_time(Milliseconds limit) const noexcept -> Microseconds;

  auto get_tween(size_t id, Microseconds forward_dur, Microseconds reverse_dur, Tween::Ease ease = {}) noexcept -> Tween*;
  auto get_tween(size_t id, Microseconds dur, Tween::Ease ease = {}) noexcept { return get_tween(id, dur, dur, ease); }
  void remove_tween(size_t id) noexcept;
  void reset_tween(size_t id) noexcept;
  auto ping_pong(bool b, size_t id, Microseconds forward_dur, Microseconds reverse_dur, Tween::Ease ease = {}) noexcept -> double;
  auto ping_pong(bool b, size_t id, Microseconds dur, Tween::Ease ease = {}) noexcept { return ping_pong(b, id, dur, dur, ease); }

  auto image(std::string_view path, float2 left_top, float2 right_bottom, uint8 alpha, std::optional<ImageConfig> cfg) noexcept -> std::expected<void, ImageLoadErrorType>;
  auto text(StringLiteral text, float2 pos, float size, Color inner_color, TextConfig const& cfg, std::optional<size_t> id = {}, std::span<TextStyleRange const> styles = {}) noexcept -> TextResult;
  auto get_text_bounding_rect(StringLiteral text, float size, TextConfig const& cfg) noexcept -> std::optional<Rect>;
  void render(TextLayout const& layout, std::optional<Rect> clip_rect = {}, size_t first = 0, size_t count = std::dynamic_extent) noexcept;

  void fullscreen_window() noexcept;
  void restore_fullscreen_window() noexcept;

  auto is_use_title_bar_now() const noexcept { return _wnd->cfg().display_title_bar && !_wnd->is_fullscreen(); }
  void draw_on_title_bar(std::move_only_function<void(float2)>&& func) noexcept;
  void on_close_requested(std::move_only_function<bool()>&& handler) noexcept;

  auto get_window_context(HWND handle) noexcept { return _wnd_handles.at(handle); }
  void clear_fullscreen_window() noexcept { _fullscreen_window_need_clear = true; }
  void request_window_close(HWND handle) noexcept;
  void clear_state() noexcept;
  void clear_state_unfocused_window() noexcept;

  auto window() const noexcept { return _wnd; }
  auto frame_data() noexcept { return &_wnd_ctx->frame_data; }

  void postprocess(bool idle) noexcept;

  void scissor_area_begin(Rect rect) noexcept;
  void scissor_area_end() noexcept;
  void viewport_begin(StringID name, Rect rect) noexcept;
  void viewport_end();

private:
  auto widget_hit_rect(Rect rect) const noexcept -> Rect;
  void create_current_window(std::optional<float2> pos, float2 extent, WindowConfig const& cfg) noexcept;
  void update_window_config(WindowConfig const& cfg) noexcept;

  void preprocess_render() noexcept;
  void postprocess_render() noexcept;

  void add_title_bar() noexcept;
  void fullscreen_process() noexcept;
  void window_shadow_wireframe_process(WindowContext& wnd_ctx, Window const& wnd, Rect scissor_rect) noexcept;

private:
  template <typename... Parts>
  auto scoped_id(Parts const&... parts) const noexcept -> size_t
  {
    // The top of the stack already contains the window and enclosing scopes.
    if (!_id_stack.empty())
      return hash(_id_stack.back(), parts...);
    // Before auto-size measurement creates a window, use its scoped name.
    if (!_wnd_ctx->handle)
      return hash(_wnd_ctx->owner, _wnd_ctx->name, parts...);
    return hash(_wnd_ctx->handle, parts...);
  }
  auto register_id(size_t id) noexcept -> size_t;

  //
  // misc
  //
  struct WindowKey
  {
    WindowContext* owner{};
    StringID       name{};

    auto operator==(WindowKey const&) const noexcept -> bool = default;
  };

  struct WindowKeyHash
  {
    auto operator()(WindowKey const& key) const noexcept -> std::size_t { return hash(key.owner, key.name); }
  };

  std::unordered_map<WindowKey, WindowContext, WindowKeyHash> _wnd_ctxs;
  std::unordered_map<HWND, WindowContext*>                    _wnd_handles;

  Window*            _wnd{};
  std::deque<Window> _measurement_windows;
  WindowContext*     _wnd_ctx{};
  HWND               _fullscreen_window{};
  bool               _fullscreen_window_need_clear{};

  bool                     _call_begin{};
  uint                     _custom_transform_depth{};
  Microseconds             _delta_time{};
  std::optional<TimePoint> _frame_start;
  TimePoint                _next_wakeup{ TimePoint::max() };
  bool                     _was_idle{};
  uint64                   _frame_index{};
  float2                   _cursor_pos_on_window{};
  bool                     _can_hover_current_window{};

  std::move_only_function<void(float2)> _user_title_bar_draw_func;
  std::move_only_function<bool()>       _close_requested_handler;
  bool*                                 _is_window_closed_ptr{};

  struct ParentWindowScope
  {
    Window*                               window;
    WindowContext*                        context;
    bool*                                 is_window_closed_ptr;
    float2                                cursor_pos;
    bool                                  can_hover;
    std::move_only_function<void(float2)> title_bar;
    std::move_only_function<bool()>       close_requested_handler;
  };
  std::vector<ParentWindowScope> _parent_windows;

public:
  //
  // widget ids
  //
  std::unordered_set<size_t>        _hovered_widget_ids;
  size_t                            _last_hovered_widget_id{};
  size_t                            _prev_hovered_widget_id{};
  std::unordered_map<size_t, Tween> _tweens;
  std::unordered_set<size_t>        _ids;
  std::vector<size_t>               _id_stack;  // seeds pushed by push_id, innermost at back

  //
  // mouse state
  //
public:
  HWND                cursor_on_window{};
  HWND                mouse_down_window{};
  HWND                mouse_up_window{};
  std::optional<int2> mouse_down_window_pos;
  std::optional<int2> mouse_up_window_pos;
  bool                is_move_from_maximize{};
  bool                draw_title_bar{};
  bool                is_last_mouse_up{};

  //
  // button state
  //
private:
  struct ButtonState
  {
    size_t               id{};
    float2               left_top{};
    float2               right_bottom{};
    bool                 move_out{};
    std::optional<float> scrollbar_grab_offset;
  } _btn_state;
public:
  auto add_mouse_left_button_state(size_t id, float2 left_top, float2 right_bottom) noexcept -> bool;
  auto is_cursor_move_out(size_t id) noexcept -> bool;
  auto is_last_mouse_down_id(size_t id) const noexcept { return _btn_state.id == id; }
  auto scrollbar_grab_offset() noexcept -> std::optional<float>& { return _btn_state.scrollbar_grab_offset; }

  //
  // Shape Operation
  //
private:
  std::vector<Rect> _scissor_area_stack;

  struct ViewPortInfo
  {
    float2 offset;
    float  scale{ 1 };
    uint call_cnt{};
  };

  struct ViewportScope
  {
    Rect   rect;
    Rect   screen_rect;
    Rect   interaction_rect;
    Matrix transform;
    bool   using_transform{};
  };

  std::unordered_map<uint64, ViewPortInfo> _viewport_infos;
  std::vector<ViewportScope>               _viewport_stack;
  size_t                                   _dragging_viewport_id{};
};

auto& g_ctx = UIContext::instance();

}
