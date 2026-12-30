module;

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <thread>

export module tk.performance_monitor:fps;

import tk.base;
import tk.clock;
import tk.ui;

export namespace tk::perf {

class FPS
{
public:
  FPS() noexcept = default;
  FPS(FPS const&) = delete;
  auto operator=(FPS const&) -> FPS& = delete;
  ~FPS() noexcept { if (_timer) CloseHandle(_timer); }

  void init(int target_fps, bool precise = false) noexcept
  {
    _interval = target_fps > 0 ? Nanoseconds{ 1'000'000'000 / target_fps } : Clock::duration{};
    _precise  = precise;
    if (!_timer && _interval.count())
      _timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
  }

  void update() noexcept
  {
    _wake_delay = {};
    if (_interval.count())
      fps_limit();
    calc_fps();
  }

  auto get() const noexcept { return _fps; }
  auto frame_time_ms() const noexcept { return _cnt ? 1000.f * _accum / _cnt : 0.f; }
  auto wake_delay() const noexcept { return _wake_delay; }

  void reset_samples() noexcept
  {
    std::ranges::fill(_deltas, 0.f);
    _fps   = {};
    _idx   = {};
    _accum = {};
    _cnt   = {};
  }

  void start() noexcept
  {
    _deadline = Clock::now() + _interval;
  }

private:
  void calc_fps() noexcept
  {
    auto delta = duration_count<Seconds>(ui::delta_time());
    if (delta <= 0) return;
    _accum += delta - _deltas[_idx];
    _deltas[_idx] = delta;
    _idx = (_idx + 1) % _countof(_deltas);
    _cnt = std::min(_cnt + 1, static_cast<uint>(_countof(_deltas)));
    _fps = _accum > 0.f ? _cnt / _accum : 0.f;
  }

  void fps_limit() noexcept
  {
    auto now = Clock::now();
    if (now < _deadline)
    {
      // Leave a short margin for the scheduler to wake the thread.
      auto const spin_budget = _precise ? std::min(_interval / 8, Clock::duration{ 750us }) : Clock::duration{};
      auto const wake_at     = _deadline - spin_budget;
      if (auto const sleep_time = wake_at - now; sleep_time > Clock::duration::zero())
      {
        LARGE_INTEGER due{};
        due.QuadPart = -std::max<long long>(1, duration_count<Nanoseconds, long long>(sleep_time) / 100);
        if (!_timer || !SetWaitableTimer(_timer, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(_timer, INFINITE) != WAIT_OBJECT_0)
          std::this_thread::sleep_until(wake_at);
        now = Clock::now();
      }

      while (_precise && now < _deadline)
      {
        YieldProcessor();
        now = Clock::now();
      }
      if (now > _deadline)
        _wake_delay = std::chrono::duration_cast<Microseconds>(now - _deadline);
    }

    // Preserve cadence across small wake-up delays. Skip missed frames after a stall.
    _deadline += _interval;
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
  Microseconds    _wake_delay{};
  bool            _precise{};
};

}
