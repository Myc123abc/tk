module;

#include <cstddef>
#include <tuple>
#include <utility>

export module tk.tuple;

export namespace tk {

template <typename... Ts>
struct Tuple : std::tuple<Ts...>
{
  using std::tuple<Ts...>::tuple;

  template <std::size_t I>
  constexpr decltype(auto) get(this auto&& self) noexcept
  {
    return std::get<I>(std::forward<decltype(self)>(self));
  }

  template <typename F>
  constexpr decltype(auto) apply(F&& func) noexcept
  {
    return std::apply(
      std::forward<F>(func),
      static_cast<std::tuple<Ts...>&>(*this));
  }
};

}
