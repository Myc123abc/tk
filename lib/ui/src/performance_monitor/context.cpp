module;

#include <algorithm>
#include <chrono>
#include <format>

module tk.performance_monitor;

import :context;
import tk.ui;
import tk.ui.pen;
import tk.base;
import tk.clock;
import tk.log;
import tk.renderer;
import tk.ui.context;
import tk.window;
import tk.ui.color;

using namespace tk::ui;
using namespace tk::window;
using namespace tk::renderer;

namespace tk::perf {

constexpr auto Target_FPS{ 240 };

void PerformanceMonitorContext::enable() noexcept
{
  if (_enabled) return;

  _enabled = true;
  restart_frame_limiter();
  g_renderer.measure_frame_waits(true);
}

void PerformanceMonitorContext::disable() noexcept
{
  _enabled = false;
  g_renderer.measure_frame_waits(false);
  reset_fps();
}

void PerformanceMonitorContext::set_frame_limit_enabled(bool enabled) noexcept
{
  if (_frame_limit_enabled == enabled) return;

  _frame_limit_enabled = enabled;
  if (_enabled) restart_frame_limiter();
}

void PerformanceMonitorContext::set_precise_pacing(bool enabled) noexcept
{
  if (_precise_pacing == enabled) return;

  _precise_pacing = enabled;
  if (_enabled && _frame_limit_enabled) restart_frame_limiter();
}

void PerformanceMonitorContext::restart_frame_limiter() noexcept
{
  if (!_fps_text.empty())
    info("{} | {} | {} | {}", _fps_text, _pacing_text, _wait_text, _update_text);

  _fps.init(_frame_limit_enabled ? Target_FPS : 0, _precise_pacing);
  if (_frame_limit_enabled) _fps.start();
  reset_fps();
}

void PerformanceMonitorContext::reset_fps() noexcept
{
  _fps_warning = false;
  _slow_since.reset();
  _elapsed = {};
  _update_start.reset();
  _start_interval = {};
  _frame_samples.clear();
  _frame_time_sum = {};
  _percentile_samples.clear();
  _fps_text.clear();
  _pacing_text.clear();
  _wait_text.clear();
  _update_text.clear();
}

void PerformanceMonitorContext::show() noexcept
{
  if (!_enabled) return;

  static auto wnd_cfg = WindowConfig
  {
    .display_title_bar             = false,
    .display_window_shadow         = false,
    .wireframe_color               = {},
    .display_wireframe_only_active = {},
    .no_resize                     = true,
    .no_move                       = true,
    .mouse_pass_through            = true,
    .show_in_taskbar               = false,
    .always_on_top                 = true,
    .background_color              = 0x303030D9,
  };

  static auto extent = float2{ 360, 84 };
  static auto pos    = float2{ get_virtual_screen_rect().width() - extent.x, 0 };

  update_fps();

  if (begin("tk::performance_monitor", {}, extent, pos, wnd_cfg))
  {
    auto pen = Pen{ { .origin = { 12, 8 }, .section_gap = {} } };
    pen.draw_text(_fps_text, _fps_warning ? ui::color::red : ui::color::green)
       .draw_text(_pacing_text, ui::color::white, 12.f)
       .draw_text(_wait_text, ui::color::white, 12.f)
       .draw_text(_update_text, ui::color::white, 12.f);
  }
  end();
}

void PerformanceMonitorContext::update_fps() noexcept
{
  if (g_ctx.was_idle())
  {
    reset_fps();
    _fps.reset_samples();
    _fps_text = "Idle";
    return;
  }

  // Allow 8% above the target frame time before warning, and 3.2% when recovering.
  constexpr auto warning_frame_time  = Microseconds{ 1s } * 108 / (Target_FPS * 100);
  constexpr auto recovery_frame_time = Microseconds{ 1s } * 1032 / (Target_FPS * 1000);

  // The limiter and renderer timings here belong to the completed update.
  auto const wake = _fps.wake_delay();
  auto const waits = g_renderer.frame_wait_times();
  auto const completed_at = g_ctx.last_frame_end();
  _fps.update();
  auto const started_at = Clock::now();
  auto const delta = delta_time();
  _elapsed += delta;
  if (!_update_start)
    _fps.reset_samples();
  else if (completed_at && _start_interval > Microseconds{} && delta > Microseconds{})
  {
    auto const update_time = std::chrono::duration_cast<Microseconds>(*completed_at - *_update_start);
    _frame_samples.push_back({ delta, wake, waits.acquire, waits.present, _start_interval, update_time });
    _frame_time_sum += delta;
    while (_frame_time_sum - _frame_samples.front().elapsed >= 1s)
    {
      _frame_time_sum -= _frame_samples.front().elapsed;
      _frame_samples.pop_front();
    }
  }
  if (_update_start)
    _start_interval = std::chrono::duration_cast<Microseconds>(started_at - *_update_start);
  _update_start = started_at;

  auto const frame_time = _fps.frame_time_ms();
  if (frame_time <= duration_count<Milliseconds, float>(warning_frame_time))
    _slow_since.reset();
  else if (!_slow_since)
    _slow_since = Clock::now();

  auto const fps = _fps.get();
  if (!_frame_samples.empty() && fps > 0 && (_fps_text.empty() || _elapsed >= 100ms))
  {
    if (frame_time < duration_count<Milliseconds, float>(recovery_frame_time))
      _fps_warning = false;
    else if (_slow_since && Clock::now() - *_slow_since >= 500ms)
      _fps_warning = true;

    auto slow_frames = size_t{};
    auto wake_total = Microseconds{};
    auto acquire_total = Microseconds{};
    auto present_total = Microseconds{};
    for (auto const& sample : _frame_samples)
    {
      if (sample.elapsed <= warning_frame_time) continue;
      ++slow_frames;
      wake_total += sample.wake;
      acquire_total += sample.acquire;
      present_total += sample.present;
    }
    auto const slow_percent = 100.0 * slow_frames / _frame_samples.size();
    auto wait_samples = slow_frames;
    if (!wait_samples)
    {
      wait_samples = _frame_samples.size();
      for (auto const& sample : _frame_samples)
      {
        wake_total += sample.wake;
        acquire_total += sample.acquire;
        present_total += sample.present;
      }
    }

    auto const p95_ms = [&](Microseconds FrameSample::* metric)
    {
      _percentile_samples.clear();
      for (auto const& sample : _frame_samples)
        _percentile_samples.push_back(sample.*metric);
      auto const p95_index = _percentile_samples.size() - 1 - _percentile_samples.size() / 20;
      auto const p95 = _percentile_samples.begin() + p95_index;
      std::nth_element(_percentile_samples.begin(), p95, _percentile_samples.end());
      return duration_count<Milliseconds>(*p95);
    };

    auto cap_mode = "off";
    if (_frame_limit_enabled)
      cap_mode = _precise_pacing ? "on (precise)" : "on (normal)";
    _fps_text    = std::format("{:.0f} FPS  |  {:.2f} ms  |  Cap {}", fps, frame_time, cap_mode);
    _pacing_text = std::format("Slow {:.1f}%  |  p95 {:.2f} ms", slow_percent, p95_ms(&FrameSample::elapsed));
    _wait_text   = std::format("{} avg ms: Wake {:.2f} | Acquire {:.2f} | Present {:.2f}",
      slow_frames ? "Slow" : "All",
      duration_count<Milliseconds>(wake_total) / wait_samples,
      duration_count<Milliseconds>(acquire_total) / wait_samples,
      duration_count<Milliseconds>(present_total) / wait_samples);
    _update_text = std::format("p95 ms: Start interval {:.2f} | Update work {:.2f}",
      p95_ms(&FrameSample::start_interval), p95_ms(&FrameSample::update_time));
    _elapsed     = {};
  }
}

}
