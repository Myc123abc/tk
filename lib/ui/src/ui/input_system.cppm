module;

#include <array>
#include <bitset>
#include <optional>
#include <string>
#include <vector>
#include <windows.h>

export module tk.ui.input_system;

import tk.base;
import tk.flag;
import tk.singleton;
import tk.ui.input_types;

export namespace tk::ui {

class InputSystem : public Singleton<InputSystem>
{
  friend class Singleton<InputSystem>;

  InputSystem() = default;
  ~InputSystem() = default;

public:
  auto operator[](Key key) const noexcept -> Flag<KeyState>
  {
    return _keys[index(key)].state;
  }

  void update() noexcept;
  auto has_active_keys() const noexcept { return _active_keys.any(); }
  void release_all() noexcept;

  void key_down(Key key, bool repeat = false) noexcept;
  void key_up(Key key) noexcept;

  struct MouseRelease
  {
    HWND window;
    int2 pos;
  };
  void release_left_mouse_button(HWND window, int2 pos) noexcept;
  auto const& left_mouse_release() const noexcept { return _left_mouse_release; }

  struct TextEvent
  {
    Key         key{};
    uint        codepoint{};
    bool        shift{};
    bool        control{};
    std::string ime_commit;
  };

  void record_typed_character(HWND window, wchar_t unit) noexcept;
  void queue_text_codepoint(HWND window, uint codepoint) noexcept;
  void record_text_input_command(HWND window, Key key, bool shift, bool control) noexcept;
  void set_text_click_info(HWND window, int2 pos) noexcept;
  void blur_text_input() noexcept;
  void finish_text_input_frame() noexcept;

  void update_ime_position(int2 composition, int2 candidate) noexcept;
  void ime_language_changed(HWND window) noexcept;
  void start_ime_composition(HWND window) noexcept;
  void end_ime_composition(HWND window) noexcept;
  auto update_ime_composition(HWND window, LPARAM flags) noexcept -> bool;

  HWND                   text_focus_window{};
  size_t                 text_focus_id{};
  bool                   text_focus_seen{};
  bool                   ime_composing{};
  std::string            ime_preedit;
  uint                   ime_caret{};
  std::optional<uint>    ime_candidate_caret;
  HWND                   text_click_window{};
  int2                   text_click_pos{};
  size_t                 text_click_event_offset{};
  HWND                   text_event_window{};
  std::vector<TextEvent> text_events;

  void add_mouse_move_delta(int2 delta) noexcept { _mouse_move_delta += delta; }
  auto mouse_move_delta() const noexcept { return _mouse_move_delta; }

  void add_mouse_wheel_delta(float delta) noexcept { _mouse_wheel_delta += delta; }
  auto mouse_wheel_delta() const noexcept { return _mouse_wheel_delta; }
  void add_horizontal_mouse_wheel_delta(float delta) noexcept { _horizontal_mouse_wheel_delta += delta; }
  auto horizontal_mouse_wheel_delta() const noexcept { return _horizontal_mouse_wheel_delta; }

private:
  struct IMEPosition
  {
    int2 composition;
    int2 candidate;

    auto operator==(IMEPosition const&) const noexcept -> bool = default;
  };

  void apply_ime_position() noexcept;

  struct KeyContext
  {
    KeyState state{};
    bool     release_pending{};
  };

  static constexpr auto Key_Count = size_t{ 256 };

  static constexpr auto index(Key key) noexcept -> size_t
  {
    return static_cast<size_t>(key);
  }

  std::array<KeyContext, Key_Count> _keys;
  std::bitset<Key_Count>            _active_keys;
  int2                              _mouse_move_delta{};
  float                             _mouse_wheel_delta{};
  float                             _horizontal_mouse_wheel_delta{};
  std::optional<MouseRelease>       _left_mouse_release;
  wchar_t                           _high_surrogate{};
  std::optional<IMEPosition>        _ime_position;
  HKL                               _positioned_ime_layout{};
};

auto& g_input_sys = InputSystem::instance();

}
