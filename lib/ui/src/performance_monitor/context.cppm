export module tk.performance_monitor:contenxt;

import tk.singleton;

export namespace tk {

class PerformanceMonitorContext : public Singleton<PerformanceMonitorContext>
{
public:
  void enable()  noexcept { _enabled = true;  }
  void disable() noexcept { _enabled = false; }

  auto is_enabled() const noexcept { return _enabled; }

  void show() const noexcept;

private:
  bool _enabled{};
};

auto& g_pm_ctx = PerformanceMonitorContext::instance();

}
