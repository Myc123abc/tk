module;

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <limits>

export module tk.ui.demo.fps;

import tk.base;
import tk.clock;
import tk.ui;

export namespace tk {

class Fps
{
public:
  Fps() noexcept = default;
  Fps(Fps const&) = delete;
  auto operator=(Fps const&) -> Fps& = delete;
  ~Fps() noexcept { if (_timer) CloseHandle(_timer); }

  void init(int target_fps) noexcept
  {
    _interval = target_fps > 0 ? Nanoseconds{ 1'000'000'000 / target_fps } : Clock::duration{};
    if (!_timer && _interval.count())
      _timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
  }

  void update() noexcept
  {
    if (_interval.count())
      fps_limit();
    calc_fps();
  }

  auto get() const noexcept { return _fps; }

  void start() noexcept
  {
    _deadline = Clock::now() + _interval;
  }

private:
  void calc_fps() noexcept
  {
    auto delta = ui::delta_time() / 1000'000;
    _accum += delta - _deltas[_idx];
    _deltas[_idx] = delta;
    _idx = (_idx + 1) % _countof(_deltas);
    _cnt = std::min(_cnt + 1, static_cast<uint>(_countof(_deltas)));
    _fps = _accum > 0.f ? 1.f / (_accum / _cnt) : std::numeric_limits<float>::max();
  }

  void fps_limit() noexcept
  {
    auto const remaining = _deadline - Clock::now();
    if (remaining > Clock::duration::zero())
    {
      LARGE_INTEGER due{};
      due.QuadPart = -std::max<long long>(1, duration_count<Nanoseconds, long long>(remaining) / 100);
      if (_timer && SetWaitableTimer(_timer, &due, 0, nullptr, nullptr, FALSE))
        WaitForSingleObject(_timer, INFINITE);
      else
        std::this_thread::sleep_until(_deadline);
    }

    // Preserve cadence across small wake-up delays. Skip missed frames after a stall.
    _deadline += _interval;
    auto const now = Clock::now();
    if (_deadline <= now) _deadline = now + _interval;
  }

private:
  float  _fps{};
  float  _deltas[60]{};
  uint   _idx{};
  float  _accum{};
  uint   _cnt{};

  HANDLE          _timer{};
  Clock::duration _interval{};
  TimePoint       _deadline{};
};

}
