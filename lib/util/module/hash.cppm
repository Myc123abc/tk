module;

#include <cstddef>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <type_traits>
#include <stdalign.h>
#include <string_view>

#define XXH_STATIC_LINKING_ONLY
#include <xxhash.h>
#include <constexpr-xxh3.h>

export module tk.hash;

namespace tk {

// SplitMix64 finalizer after combining the running seed and the next word.
inline auto mix_word(uint64_t seed, uint64_t word) noexcept -> uint64_t
{
  auto x = (seed + 0x9e3779b97f4a7c15ULL) ^ (word * 0xd6e8feb86659fd93ULL);
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

template <bool First, typename T>
auto hash_part(uint64_t seed, T const& value) noexcept -> uint64_t
{
  if constexpr (std::is_convertible_v<T const&, std::string_view>)
  {
    auto const str = std::string_view{ value };
    return XXH3_64bits_withSeed(str.data(), str.size(), seed);
  }
  else if constexpr (std::is_trivially_copyable_v<T> && sizeof(T) <= sizeof(uint64_t))
  {
    uint64_t word{};
    std::memcpy(&word, &value, sizeof(T));
    // Zero-extension alone gives equally valued fields of different widths the same word.
    constexpr uint64_t width_tag = sizeof(T) * 0x9e3779b97f4a7c15ULL;
    if constexpr (First) return word ^ width_tag;
    return mix_word(seed ^ width_tag, word);
  }
  else
  {
    static_assert(std::is_trivially_copyable_v<T>, "Type is not hashable");
    return XXH3_64bits_withSeed(&value, sizeof(T), seed);
  }
}

}

export namespace tk {

template <typename T>
consteval auto hash(T const* p, size_t n) noexcept -> uint64_t
{
  return constexpr_xxh3::XXH3_64bits_const(p, n);
}

template <typename T>
auto hash(T const& value) noexcept -> uint64_t
{
  if constexpr (std::is_convertible_v<T const&, std::string_view>)
  {
    auto str = std::string_view{ value };
    return XXH3_64bits(str.data(), str.size());
  }
  else if constexpr (std::is_trivially_copyable_v<T>)
  {
    return XXH3_64bits(&value, sizeof(value));
  }
  else
  {
    static_assert(false, "Type is not hashable");
  }
}

template <typename First, typename Second, typename... Rest>
auto hash(First&& first, Second&& second, Rest&&... rest) noexcept -> uint64_t
{
  auto seed = hash_part<true>(0, first);
  seed = hash_part<false>(seed, second);
  ((seed = hash_part<false>(seed, rest)), ...);
  return seed;
}

struct StringHash
{
  using is_transparent = void;

  auto operator()(std::string_view str) const noexcept -> std::size_t
  {
    return tk::hash(str);
  }
};

template <typename T>
using StringMap = std::unordered_map<std::string, T, StringHash, std::equal_to<>>;
using StringSet = std::unordered_set<std::string, StringHash, std::equal_to<>>;
template <typename T>
using StringViewMap = std::unordered_map<std::string_view, T, StringHash, std::equal_to<>>;
using StringViewSet = std::unordered_set<std::string_view, StringHash, std::equal_to<>>;

}
