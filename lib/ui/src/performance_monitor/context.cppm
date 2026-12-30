module;

#include <deque>
#include <optional>
#include <string>
#include <vector>

export module tk.performance_monitor:context;

import :fps;
import tk.clock;
import tk.singleton;

export namespace tk::perf {

class PerformanceMonitorContext : public Singleton<PerformanceMonitorContext>
{
public:
  void enable() noexcept;
  void disable() noexcept;

  void set_frame_limit_enabled(bool enabled) noexcept;
  void set_precise_pacing(bool enabled) noexcept;

  auto is_enabled() const noexcept { return _enabled; }

  void show() noexcept;

private:
  void update_fps() noexcept;
  void reset_fps() noexcept;
  void restart_frame_limiter() noexcept;

private:
  bool _enabled{};
  bool _frame_limit_enabled{ true };
  bool _precise_pacing{};

  // FPS
  FPS                      _fps;
  Microseconds             _elapsed{};
  std::string              _fps_text;
  std::string              _pacing_text;
  std::string              _wait_text;
  std::string              _update_text;
  std::optional<TimePoint> _slow_since;
  bool                     _fps_warning{};

  struct FrameSample
  {
    Microseconds elapsed;
    Microseconds wake;
    Microseconds acquire;
    Microseconds present;
    Microseconds start_interval;
    Microseconds update_time;
  };

  std::optional<TimePoint>  _update_start;
  Microseconds              _start_interval{};
  std::deque<FrameSample>   _frame_samples;
  Microseconds              _frame_time_sum{};
  std::vector<Microseconds> _percentile_samples;
};

auto& g_pm_ctx = PerformanceMonitorContext::instance();

}
