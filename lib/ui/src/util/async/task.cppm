module;

#include <atomic>
#include <coroutine>
#include <exception>
#include <functional>
#include <utility>
#include <optional>
#include <mutex>
#include <condition_variable>
#include <assert.h>

export module tk.async:task;

import tk.error_handling;

export namespace tk {

// Starts immediately and destroys its own frame on completion. The caller
// must keep referenced objects alive across every suspension.
struct DetachedTask
{
  struct promise_type
  {
    auto get_return_object() const noexcept -> DetachedTask { return {}; }
    auto initial_suspend() const noexcept -> std::suspend_never { return {}; }
    auto final_suspend() const noexcept -> std::suspend_never { return {}; }
    void return_void() const noexcept {}
    void unhandled_exception() const noexcept { std::terminate(); }
  };
};

template <typename T>
struct PromiseReturn
{
  std::optional<T> result;

  template <typename U>
  requires std::convertible_to<U, T>
  void return_value(U&& value)
  {
    result.emplace(std::forward<U>(value));
  }
};

template<>
struct PromiseReturn<void>
{
  void return_void() noexcept {}
};

template <typename T = void>
class Task
{
public:
  Task()                       = default;
  Task(Task const&)            = delete;
  Task& operator=(Task const&) = delete;

  Task(Task&& task) noexcept
    : _handle(std::exchange(task._handle, {})) {}
  
  auto operator=(Task&& task) noexcept -> Task&
  {
    if (this != &task)
    {
      reset();
      _handle = std::exchange(task._handle, {});
    }
    return *this;
  }

  void reset() noexcept
  {
    if (_handle)
    {
      // A poll can observe completion before final_suspend has released the
      // promise mutex. Wait for its last access before destroying the frame.
      {
        auto& promise = _handle.promise();
        auto lock = std::lock_guard{ promise.mutex };
        err_if(!promise.completed.load(std::memory_order_relaxed), "Cannot reset an unfinished task");
      }
      _handle.destroy();
      _handle = {};
    }
  }

  struct promise_type;
  using Handle = std::coroutine_handle<promise_type>;

  Task(Handle handle) noexcept : _handle(handle) {}
  ~Task() noexcept { reset(); }

  struct promise_type : PromiseReturn<T>
  {
    auto get_return_object() noexcept -> Task { return Handle::from_promise(*this); }
    auto initial_suspend() const noexcept -> std::suspend_never { return {}; }
    auto final_suspend() const noexcept { return FinalAwaiter{}; }
    void unhandled_exception() const noexcept { exit("failed to run coroutine which happened exception."); }

    std::mutex                      mutex;
    std::condition_variable         cv;
    std::coroutine_handle<>         continuation{};
    std::move_only_function<void()> notify;
    std::atomic_bool                completed;
  };

  struct Awaiter
  {
    Handle handle{};

    auto await_ready() const noexcept
    {
      return handle.promise().completed.load(std::memory_order_acquire);
    }

    auto await_suspend(std::coroutine_handle<> h) noexcept
    {
      auto& promise = handle.promise();
      auto  lock    = std::lock_guard{ promise.mutex };

      if (promise.completed.load(std::memory_order_acquire)) return false;

      assert(!promise.continuation);
      promise.continuation = h;
      return true;
    }

    auto await_resume() const noexcept -> T
    {
      auto& promise = handle.promise();
      if constexpr (!std::is_void_v<T>)
      {
        assert(promise.result);
        auto value = std::move(*promise.result);
        promise.result.reset();
        return value;
      }
    }
  };

  auto operator co_await() noexcept
  {
    return Awaiter{ _handle };
  }

  auto is_completed() const noexcept -> bool
  {
    assert(_handle);
    return _handle.promise().completed.load(std::memory_order_acquire);
  }

  // Observe completion without consuming the result. Keep the returned task
  // alive as usual. An already completed task invokes the observer inline.
  [[nodiscard]] auto then(std::move_only_function<void()> callback) && noexcept -> Task
  {
    auto& promise = _handle.promise();
    {
      auto lock = std::lock_guard{ promise.mutex };
      if (!promise.completed.load(std::memory_order_relaxed))
      {
        if (promise.notify)
          callback = [first = std::move(promise.notify), next = std::move(callback)] mutable
          {
            first();
            next();
          };
        promise.notify = std::move(callback);
        return std::move(*this);
      }
    }
    callback();
    return std::move(*this);
  }

  struct FinalAwaiter
  {
    auto await_ready() const noexcept { return false; }

    auto await_suspend(Handle h) const noexcept -> std::coroutine_handle<>
    {
      auto& promise = h.promise();
      auto  handle  = std::coroutine_handle<>{};
      auto  notify  = std::move_only_function<void()>{};
      {
        auto lock = std::lock_guard{ promise.mutex };
        handle = std::exchange(promise.continuation, {});
        notify = std::move(promise.notify);
        promise.completed.store(true, std::memory_order_release);
        promise.cv.notify_all();
      }
      // The owner can destroy the frame once the mutex is released.
      if (notify) notify();
      return handle ? handle : std::noop_coroutine();
    }

    void await_resume() const noexcept {}
  };

  void wait() const noexcept
  {
    assert(_handle);
    auto& promise = _handle.promise();
    auto  lock    = std::unique_lock{ promise.mutex };
    promise.cv.wait(lock, [&] { return promise.completed.load(std::memory_order_acquire); });
  }

  auto take_result() const noexcept -> T
  {
    wait();
    auto& promise = _handle.promise();
    if constexpr (!std::is_void_v<T>)
    {
      assert(promise.result);
      auto value = std::move(*promise.result);
      promise.result.reset();
      return value;
    }
  }

private:
  Handle _handle{};
};

}
