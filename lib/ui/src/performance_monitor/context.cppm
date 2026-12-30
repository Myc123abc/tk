module;

#include <string>

export module tk.performance_monitor:context;

import :fps;
import tk.clock;
import tk.singleton;

export namespace tk::perf {

class PerformanceMonitorContext : public Singleton<PerformanceMonitorContext>
{
public:
  void enable() noexcept;
  void disable() noexcept { _enabled = false; }

  auto is_enabled() const noexcept { return _enabled; }

  void show() noexcept;

private:
  void update_fps() noexcept;

private:
  bool _enabled{};

  // FPS
  static constexpr auto Target_FPS{ 240 };
  FPS          _fps;
  Microseconds _elapsed{};
  std::string  _fps_text;
  bool         _fps_warning{};
};

auto& g_pm_ctx = PerformanceMonitorContext::instance();

}
