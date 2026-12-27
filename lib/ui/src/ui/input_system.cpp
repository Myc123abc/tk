module;

#include <windows.h>
#include <imm.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module tk.ui.input_system;

import tk.unicode;

namespace {

auto is_mouse_button(tk::ui::Key key) noexcept -> bool
{
  using enum tk::ui::Key;
  return key == Mouse_Left_Button   ||
         key == Mouse_Right_Button  ||
         key == Mouse_Middle_Button ||
         key == Mouse_X1_Button     ||
         key == Mouse_X2_Button;
}

auto read_ime_string(HIMC ime, DWORD kind) -> std::optional<std::wstring>
{
  auto const bytes = ImmGetCompositionStringW(ime, kind, nullptr, 0);
  if (bytes < 0) return {};
  auto text = std::wstring(bytes / sizeof(wchar_t), L'\0');
  if (bytes && ImmGetCompositionStringW(ime, kind, text.data(), bytes) != bytes) return {};
  return text;
}

auto ime_target_end(HIMC ime, size_t cursor, size_t length) -> size_t
{
  if (cursor >= length) return cursor;

  auto attributes = std::vector<BYTE>(length);
  if (ImmGetCompositionStringW(ime, GCS_COMPATTR, attributes.data(), static_cast<DWORD>(length)) != static_cast<LONG>(length))
    return cursor;

  auto const is_target = [](BYTE attribute)
  {
    attribute &= 0x0f;
    return attribute == ATTR_TARGET_CONVERTED || attribute == ATTR_TARGET_NOTCONVERTED;
  };
  // Some IMEs report the start of the selected clause as their cursor.
  // Draw the insertion caret after that clause while the user chooses a candidate.
  if (cursor > 0 && is_target(attributes[cursor - 1])) return cursor;
  while (cursor < length && is_target(attributes[cursor])) ++cursor;
  return cursor;
}

}

namespace tk::ui {

void InputSystem::update() noexcept
{
  using enum KeyState;

  text_events.clear();
  text_event_window             = {};
  text_click_window             = {};
  _mouse_move_delta             = {};
  _mouse_wheel_delta            = {};
  _horizontal_mouse_wheel_delta = {};

  for (auto i = 0; i < Key_Count; ++i)
  {
    if (!_active_keys[i]) continue;

    auto  key = static_cast<Key>(i);
    auto& ctx = _keys[i];
    if (ctx.release_pending)
    {
      ctx.state           = up;
      ctx.release_pending = false;
    }
    else if (ctx.state == down || ctx.state == double_click)
      ctx.state = is_mouse_button(key) ? press : down_idle;
    else if (ctx.state == press && !is_mouse_button(key))
      ctx.state = down_idle;
    else if (ctx.state == up || ctx.state == idle)
    {
      ctx = {};
      _active_keys.reset(i);
    }
  }
}

void InputSystem::queue_text_codepoint(HWND window, uint codepoint) noexcept
{
  if (codepoint < 0x20 || (codepoint >= 0x7f && codepoint <= 0x9f) ||
      codepoint == 0x2028 || codepoint == 0x2029 ||
      (codepoint >= 0xd800 && codepoint <= 0xdfff) || codepoint > 0x10ffff) return;
  if (window != text_focus_window && window != text_click_window) return;
  if (text_event_window != window) text_events.clear();
  text_event_window = window;
  text_events.push_back({ .codepoint = codepoint });
}

void InputSystem::record_typed_character(HWND window, wchar_t unit) noexcept
{
  if (unit >= 0xd800 && unit <= 0xdbff)
  {
    _high_surrogate = unit;
    return;
  }

  auto const high = _high_surrogate;
  _high_surrogate = {};
  if (unit < 0xdc00 || unit > 0xdfff)
    queue_text_codepoint(window, unit);
  else if (high)
    queue_text_codepoint(window, 0x10000u + ((high - 0xd800u) << 10) + (unit - 0xdc00u));
}

void InputSystem::record_text_input_command(HWND window, Key key, bool shift, bool control) noexcept
{
  if (ime_composing || (window != text_focus_window && window != text_click_window)) return;
  switch (key)
  {
  case Key::A: case Key::C: case Key::V: case Key::X: case Key::Y: case Key::Z:
    if (!control) return;
    break;
  case Key::Left: case Key::Right: case Key::Up: case Key::Down: case Key::Home: case Key::End:
  case Key::Backspace: case Key::Delete: case Key::Return: case Key::Escape: case Key::Tab:
    break;
  default:
    return;
  }

  if (text_event_window != window) text_events.clear();
  text_event_window = window;
  text_events.push_back({ key, 0, shift, control });
}

void InputSystem::set_text_click_info(HWND window, int2 pos) noexcept
{
  text_click_window       = window;
  text_click_pos          = pos;
  text_click_event_offset = text_event_window == window ? text_events.size() : 0;
}

void InputSystem::update_ime_position(int2 composition, int2 candidate) noexcept
{
  auto const position = IMEPosition{ composition, candidate };
  if (_ime_position && *_ime_position == position) return;

  _ime_position = position;
  apply_ime_position();
}

void InputSystem::ime_language_changed(HWND window) noexcept
{
  if (window != text_focus_window) return;
  end_ime_composition(window);
  apply_ime_position();
}

void InputSystem::start_ime_composition(HWND window) noexcept
{
  if (window != text_focus_window) return;

  ime_composing = true;
  ime_preedit.clear();
  ime_caret     = 1;
  ime_candidate_caret.reset();
  // Refresh a new IME when composition starts so the mode indicator can appear on switch.
  if (_positioned_ime_layout != GetKeyboardLayout(0)) apply_ime_position();
}

void InputSystem::end_ime_composition(HWND window) noexcept
{
  if (window != text_focus_window) return;
  ime_composing = false;
  ime_preedit.clear();
  ime_caret     = 0;
  ime_candidate_caret.reset();
}

auto InputSystem::update_ime_composition(HWND window, LPARAM flags) noexcept -> bool
{
  if (window != text_focus_window) return false;
  if (!flags)
  {
    end_ime_composition(window);
    return true;
  }

  auto const ime = ImmGetContext(window);
  if (!ime) return false;

  // A result and the next preedit can arrive in the same message.
  // Let Windows replace invalid UTF-16 from an IME with U+FFFD.
  constexpr DWORD conversion_flags = 0;
  auto handled = true;
  if (flags & GCS_RESULTSTR)
  {
    ime_preedit.clear();
    ime_caret = 0;
    ime_candidate_caret.reset();
    if (auto result = read_ime_string(ime, GCS_RESULTSTR))
    {
      if (!result->empty())
      {
        if (text_event_window != window) text_events.clear();
        text_event_window = window;
        text_events.push_back({ .ime_commit = to_string(*result, conversion_flags) });
      }
    }
    else
      handled = false;
  }
  if (flags & (GCS_COMPSTR | GCS_CURSORPOS))
    if (auto text = read_ime_string(ime, GCS_COMPSTR))
    {
      ime_composing = true;
      auto       preedit      = to_string(*text, conversion_flags);
      auto const text_changed = preedit != ime_preedit;
      // Preserve the caret when the IME repeats the same text without reporting a caret update.
      if (text_changed || (flags & GCS_CURSORPOS))
      {
        auto const cursor = ImmGetCompositionStringW(ime, GCS_CURSORPOS, nullptr, 0);
        if (cursor >= 0 || text_changed)
        {
          auto units = cursor < 0 ? text->size() : std::min<size_t>(cursor, text->size());
          if (units && units < text->size() && (*text)[units] >= 0xdc00 && (*text)[units] <= 0xdfff)
            --units;
          auto const end = ime_target_end(ime, units, text->size());
          auto byte_offset = [&](size_t count)
          {
            return static_cast<uint>(to_string(std::wstring_view{ *text }.substr(0, count), conversion_flags).size());
          };
          ime_caret           = byte_offset(end);
          ime_candidate_caret = end == units ? std::nullopt : std::optional{ byte_offset(units) };
        }
      }
      ime_preedit = std::move(preedit);
    }
  ImmReleaseContext(window, ime);
  return handled;
}

void InputSystem::apply_ime_position() noexcept
{
  if (!text_focus_window || !_ime_position) return;

  auto const window = text_focus_window;
  auto const layout = GetKeyboardLayout(0);
  _positioned_ime_layout = {};
  if (auto ime = ImmGetContext(window))
  {
    auto const [top, bottom] = *_ime_position;
    auto       composition     = COMPOSITIONFORM{ CFS_FORCE_POSITION, { top.x, top.y } };
    auto       candidate       = CANDIDATEFORM{ 0, CFS_CANDIDATEPOS, { bottom.x, bottom.y } };
    auto const composition_set = ImmSetCompositionWindow(ime, &composition);
    auto const candidate_set   = ImmSetCandidateWindow(ime, &candidate);
    ImmReleaseContext(window, ime);
    if (composition_set && candidate_set) _positioned_ime_layout = layout;
  }
}

void InputSystem::blur_text_input() noexcept
{
  auto const window = text_focus_window;
  auto const cancel = ime_composing;

  end_ime_composition(window);
  text_focus_window      = {};
  text_focus_id          = {};
  text_focus_seen        = false;
  _high_surrogate        = {};
  _positioned_ime_layout = {};
  _ime_position.reset();

  if (window && cancel)
    if (auto ime = ImmGetContext(window))
    {
      ImmNotifyIME(ime, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
      ImmReleaseContext(window, ime);
    }
}

void InputSystem::finish_text_input_frame() noexcept
{
  if (text_focus_window && !text_focus_seen) blur_text_input();
  text_focus_seen = false;
}

void InputSystem::key_down(Key key, bool repeat) noexcept
{
  using enum KeyState;

  if (key == Key::Mouse_Left_Button) _left_mouse_release.reset();

  auto i    = index(key);
  auto& ctx = _keys[i];

  if (is_mouse_button(key))
    ctx.state = repeat ? double_click : down;
  else
    ctx.state = repeat && (ctx.state == down_idle || ctx.state == press) ? press : down;
  ctx.release_pending = false;
  _active_keys.set(i);
}

void InputSystem::key_up(Key key) noexcept
{
  using enum KeyState;

  auto i = index(key);
  if (!_active_keys[i]) return;

  auto& ctx = _keys[i];
  if (ctx.state == down || (ctx.state == press && !is_mouse_button(key)))
    ctx.release_pending = true;
  else
  {
    ctx.state           = up;
    ctx.release_pending = false;
  }
}

void InputSystem::release_left_mouse_button(HWND window, int2 pos) noexcept
{
  _left_mouse_release = MouseRelease{ window, pos };
  key_up(Key::Mouse_Left_Button);
}

void InputSystem::release_all() noexcept
{
  _left_mouse_release.reset();
  for (auto i = 0; i < Key_Count; ++i)
  {
    if (!_active_keys[i]) continue;

    _keys[i].state           = KeyState::up;
    _keys[i].release_pending = false;
  }
}

}
