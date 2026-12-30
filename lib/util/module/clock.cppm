module;

#include <chrono>

export module tk.clock;

export namespace tk {

using std::chrono::operator<=>;
using std::chrono::operator==;

using std::chrono_literals::operator""h;
using std::chrono_literals::operator""min;
using std::chrono_literals::operator""s;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""us;
using std::chrono_literals::operator""ns;

using Seconds      = std::chrono::seconds;
using Milliseconds = std::chrono::milliseconds;
using Microseconds = std::chrono::microseconds;
using Nanoseconds  = std::chrono::nanoseconds;

template <typename Unit = Milliseconds, typename Rep = double, typename SourceRep, typename SourcePeriod>
constexpr auto duration_count(std::chrono::duration<SourceRep, SourcePeriod> duration) noexcept -> Rep
{
  return std::chrono::duration_cast<std::chrono::duration<Rep, typename Unit::period>>(duration).count();
}

class Clock : public std::chrono::steady_clock
{
public:
  template <typename Unit = Milliseconds, typename Rep = double>
  static auto elapsed(time_point start, time_point end = now()) noexcept -> Rep
  {
    return duration_count<Unit, Rep>(end - start);
  }

  template <typename Unit = Milliseconds, typename Rep = double>
  static auto since_epoch(time_point time) noexcept -> Rep
  {
    return elapsed<Unit, Rep>(time_point{}, time);
  }
};

using TimePoint = Clock::time_point;

}
