module;

#include <windows.h>

#include <atomic>
#include <coroutine>
#include <mutex>
#include <utility>
#include <vector>

export module tk.async:main_thread;

import tk.error_handling;
import tk.singleton;

export namespace tk {

class MainThread : public Singleton<MainThread>
{
public:
  void init() noexcept
  {
    _wake_pending.store(false, std::memory_order_relaxed);
    // Auto-reset preserves a notification arriving just before the UI waits.
    _event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    err_if(!_event, "failed to create main thread event");
  }

  void destroy() noexcept
  {
    CloseHandle(std::exchange(_event, nullptr));
  }

  auto event() const noexcept { return _event; }
  void wake() noexcept
  {
    if (!_wake_pending.exchange(true, std::memory_order_release)) SetEvent(_event);
  }

  [[nodiscard]] auto switch_to() noexcept
  {
    struct Awaiter
    {
      MainThread& thread;

      auto await_ready() const noexcept { return false; }
      void await_suspend(std::coroutine_handle<> handle) const noexcept
      {
        auto& main = thread;
        bool first;
        {
          auto lock = std::lock_guard{ main._mutex };
          first = main._queue.empty();
          main._queue.push_back(handle);
        }
        // resume_coroutines() drains the whole batch in one update.
        if (first) main.wake();
      }
      void await_resume() const noexcept {}
    };
    return Awaiter{ *this };
  }

  void resume_coroutines() noexcept
  {
    // Re-arm before draining the queue and polling tasks. Later completions
    // must be able to signal the next update, even while this one runs.
    _wake_pending.exchange(false, std::memory_order_acquire);
    auto ready = std::vector<std::coroutine_handle<>>{};
    {
      auto lock = std::lock_guard{ _mutex };
      ready.swap(_queue);
    }
    for (auto handle : ready) handle.resume();
  }

private:
  HANDLE                               _event{};
  std::atomic_bool                     _wake_pending{};
  std::mutex                           _mutex;
  std::vector<std::coroutine_handle<>> _queue;
};

auto& g_main_thread = MainThread::instance();

inline void wake_main_thread() noexcept { g_main_thread.wake(); }

}
