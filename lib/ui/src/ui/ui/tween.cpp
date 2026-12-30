module;

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

module tk.ui;

import :common;
import :tween;
import tk.base;
import tk.clock;
import tk.ui.context;

namespace tk::ui {

struct Tween::FrameStamp
{
  double        time_us{};
  std::uint64_t index{};
};

auto Tween::get_frame_stamp() noexcept -> FrameStamp
{
  auto time = g_ctx._frame_start.value_or(TimePoint{});
  if (g_ctx._call_begin)
  {
    // Sample once during window drawing, after any work needed to open the window.
    auto& sample = g_ctx._wnd_ctx->animation_timestamp;
    if (!sample) sample = Clock::now();
    time = *sample;
  }
  return { Clock::since_epoch<Microseconds>(time), g_ctx._frame_index };
}

auto Tween::init(Microseconds forward_dur, Microseconds reverse_dur, Mode mode, Ease ease) noexcept -> Tween&
{
  _forward_dur = static_cast<double>(forward_dur.count());
  _reverse_dur = static_cast<double>(reverse_dur.count());
  _mode        = mode;
  _ease        = ease ? ease : linear;
  _last_frame_index.reset();
  return *this;
}

auto Tween::init(Microseconds dur, Mode mode, Ease ease) noexcept -> Tween&
{
  return init(dur, dur, mode, ease);
}

auto Tween::start() noexcept -> Tween&
{
  if (_state != State::started) _last_frame_index.reset();
  _state = State::started;
  return *this;
}

auto Tween::reset() noexcept -> Tween&
{
  _state    = State::not_started;
  _y        = 0.0;
  _x        = 0.0;
  _reversed = false;
  _last_frame_index.reset();
  return *this;
}

auto Tween::update() noexcept -> Tween&
{
  if (_mode == Mode::loop && _state != State::started) start();
  if (_state != State::started) return *this;

  auto const frame = get_frame_stamp();
  if (_last_frame_index == frame.index) return *this;

  // A tween that wasn't updated on intervening frames resumes at its last phase.
  if (!_last_frame_index || frame.index != *_last_frame_index + 1)
  {
    _anchor_time  = frame.time_us;
    _anchor_phase = _x;
  }
  else
    sample(_anchor_phase, frame.time_us - _anchor_time);

  _last_frame_time  = frame.time_us;
  _last_frame_index = frame.index;
  if (is_started()) request_animation_frame();
  return *this;
}

auto Tween::update(double delta) noexcept -> Tween&
{
  _last_frame_index.reset();
  if (_mode == Mode::loop && _state != State::started) start();
  if (_state == State::started) sample(_x, delta);
  if (is_started()) request_animation_frame();
  return *this;
}

auto Tween::reverse() noexcept -> Tween&
{
  if (_last_frame_index)
  {
    _anchor_time  = _last_frame_time;
    _anchor_phase = _x;
  }
  _reversed = !_reversed;
  if (_state == State::finished) _state = State::not_started;
  return *this;
}

void Tween::sample(double phase, double elapsed) noexcept
{
  auto const duration = _reversed ? _reverse_dur : _forward_dur;
  auto const advance  = duration ? elapsed / duration : 1.0;
  _x = phase + (_reversed ? -advance : advance);
  if (_mode == Mode::loop && duration > 0)
    _x -= std::floor(_x);
  else
  {
    _x = std::clamp(_x, 0.0, 1.0);
    if (_mode != Mode::loop && (_reversed ? _x == 0.0 : _x == 1.0))
      _state = State::finished;
  }
  _y = _ease(_x);
}

void LoopTrigger::init(Microseconds dur, bool b) noexcept
{
  _dur  = std::max(dur, Microseconds{});
  _time = {};
  _b    = b;
}

void LoopTrigger::update(Microseconds delta) noexcept
{
  if (_dur == Microseconds{})
  {
    if (delta > Microseconds{}) _b = !_b;
    request_animation_frame();
    return;
  }
  _time += delta;
  if (_time >= _dur)
  {
    // Two intervals restore the original state.
    _time %= 2 * _dur;
    if (_time >= _dur)
    {
      _b     = !_b;
      _time -= _dur;
    }
  }
  request_wakeup_after(_dur - _time);
}

}
