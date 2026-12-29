module;

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <print>

export module tk.error_handling;

import tk.log;

[[noreturn]] inline void exit_fatal(std::FILE* stream) noexcept
{
  std::fflush(stream);
  // Fatal errors can leave workers running, so skip static destructors.
  std::_Exit(EXIT_FAILURE);
}

export namespace tk {

[[noreturn]] inline void exit(std::string_view msg) noexcept
{
  std::println("{}", msg);
  exit_fatal(stdout);
}

template <typename... T>
[[noreturn]] inline void exit(std::format_string<T...> const fmt, T&&... args) noexcept
{
  std::println(fmt, std::forward<T>(args)...);
  exit_fatal(stdout);
}

inline void exit_if(bool b, std::string_view msg) noexcept
{
  if (b) [[unlikely]] exit(msg);
}

template <typename... T>
inline void exit_if(bool b, std::format_string<T...> const fmt, T&&... args) noexcept
{
  if (b) [[unlikely]] exit(fmt, std::forward<T>(args)...);
}

inline void err_if(bool b, std::string_view msg) noexcept
{
  if (b) [[unlikely]]
  {
    error(msg);
    exit_fatal(stderr);
  }
}

template <typename... T>
inline void err_if(bool b, std::format_string<T...> const fmt, T&&... args) noexcept
{
  if (b) [[unlikely]]
  {
    error(fmt, std::forward<T>(args)...);
    exit_fatal(stderr);
  }
}

inline void err_if(HRESULT hr, std::string_view msg) noexcept
{
  err_if(FAILED(hr), msg);
}

template <typename... T>
inline void err_if(HRESULT hr, std::format_string<T...> const fmt, T&&... args) noexcept
{
  err_if(FAILED(hr), fmt, std::forward<T>(args)...);
}

}
