module;

extern "C"
{
#include <grapheme.h>
}

#include <cassert>
#include <string_view>
#include <vector>

export module tk.ui.text.grapheme_iterator;

import tk.base;

export namespace tk {

// Positions are UTF-8 byte offsets with exclusive range ends. Advance from a
// known grapheme boundary. The source text must outlive this helper and its views.
class GraphemeIterator
{
public:
  GraphemeIterator(std::string_view text) noexcept
    : _text(text)
  {
    assert(!text.empty());
  }

  auto begin() const noexcept { return 0u;           }
  auto end()   const noexcept { return _text.size(); }

  auto next(uint beg) const noexcept -> uint
  {
    assert(beg < _text.size());
    auto const text = _text.substr(beg);
    // Adjacent ASCII code points always break except for CRLF.
    if (text.size() >= 2 && static_cast<unsigned char>(text[0]) < 0x80 &&
        static_cast<unsigned char>(text[1]) < 0x80)
      return beg + (text[0] == '\r' && text[1] == '\n' ? 2u : 1u);

    auto const size = grapheme_next_character_break_utf8(text.data(), text.size());
    // Consume the remaining bytes if the input starts with a truncated sequence.
    return beg + static_cast<uint>(size ? size : text.size());
  }

  auto grapheme(uint beg, uint end) const noexcept
  {
    assert(beg <= end && end <= _text.size());
    return _text.substr(beg, end - beg);
  }

private:
  std::string_view _text;
};

auto get_grapheme_offsets(std::string_view text) noexcept
{
  auto offsets = std::vector<uint>{ 0 };
  if (!text.empty())
  {
    auto iterator = GraphemeIterator{ text };
    for (auto i = iterator.begin(); i < iterator.end();)
    {
      i = iterator.next(i);
      offsets.push_back(i);
    }
  }
  return offsets;
}

}
