module;

#include <functional>
#include <cstdint>
#include <optional>

export module tk.ui:tween;

import :common;
import tk.base;
import tk.clock;

export namespace tk::ui {

class Tween
{
public:
  Tween()                        = default;
  ~Tween()                       = default;
  Tween(Tween const&)            = delete;
  Tween(Tween&&)                 = delete;
  Tween& operator=(Tween const&) = delete;
  Tween& operator=(Tween&&)      = delete;

  enum class Mode
  {
    none,
    loop,
  };

  static double linear(double x) noexcept { return x; }

  using Ease = std::function<double(double)>;

  auto init(Microseconds forward_dur, Microseconds reverse_dur, Mode mode = {}, Ease ease = linear) noexcept -> Tween&;
  auto init(Microseconds dur, Mode mode = {}, Ease ease = linear) noexcept -> Tween&;

  auto start() noexcept -> Tween&;
  auto reset() noexcept -> Tween&;
  auto update() noexcept -> Tween&;
  auto update(double delta) noexcept -> Tween&;
  auto reverse() noexcept -> Tween&;

  auto is_not_started() const noexcept { return _state == State::not_started; }
  auto is_started()     const noexcept { return _state == State::started;     }
  auto is_finished()    const noexcept { return _state == State::finished;    }
  auto is_reversed()    const noexcept { return _reversed;                    }
  auto get()            const noexcept { return _y;                           }

private:
  struct FrameStamp;
  static auto get_frame_stamp() noexcept -> FrameStamp;

  void sample(double phase, double elapsed) noexcept;

  double                _forward_dur{};
  double                _reverse_dur{};
  double                _anchor_time{};
  double                _anchor_phase{};
  double                _last_frame_time{};
  std::optional<uint64> _last_frame_index;
  double                _x{};
  double                _y{};
  Ease                  _ease;

  enum class State
  {
    not_started,
    started,
    finished,
  };
  State _state{};
  bool  _reversed{};

  Mode _mode{};
};

class LoopTrigger
{
public:
  LoopTrigger()                              = default;
  ~LoopTrigger()                             = default;
  LoopTrigger(LoopTrigger const&)            = delete;
  LoopTrigger(LoopTrigger&&)                 = delete;
  LoopTrigger& operator=(LoopTrigger const&) = delete;
  LoopTrigger& operator=(LoopTrigger&&)      = delete;

  void init(Microseconds dur, bool b) noexcept;

  void update(Microseconds delta = ui::delta_time()) noexcept;

  constexpr operator bool() const noexcept { return _b; }

private:
  Microseconds _dur{};
  Microseconds _time{};
  bool         _b{};
};

}
