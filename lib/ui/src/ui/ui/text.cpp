module;

#include <algorithm>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

module tk.ui;

import :text;
import :ui.util;
import tk.base;
import tk.rect;
import tk.string_id;
import tk.ui.context;
import tk.ui.text.engine;
import tk.ui.text.font;
import tk.ui.text.glyph_cacher;
import tk.ui.text.ideographs;
import tk.error_handling;
import tk.unicode;

namespace tk::ui {

TextStyleRanges::TextStyleRanges(std::vector<TextStyleRange>&& ranges) noexcept : _ranges(std::move(ranges))
{
  auto previous_end = size_t{};
  for (auto const& range : _ranges)
  {
    err_if(range.begin < previous_end || range.begin >= range.end,
      "text style ranges must be sorted, nonempty and nonoverlapping");
    previous_end = range.end;
  }
}

void TextStyleRanges::set(uint2 range, FontStyle style) noexcept
{
  replace(range, style);
}

void TextStyleRanges::clear(uint2 range) noexcept
{
  replace(range, {});
}

void TextStyleRanges::replace(uint2 range, std::optional<FontStyle> style) noexcept
{
  auto const begin = static_cast<size_t>(range.x);
  auto const end   = static_cast<size_t>(range.y);
  err_if(begin > end, "text style range begins after its end");
  if (begin == end) return;

  auto updated = std::vector<TextStyleRange>{};
  updated.reserve(_ranges.size() + 2);
  auto append = [&](size_t begin, size_t end, FontStyle style)
  {
    if (begin >= end) return;
    if (!updated.empty() && updated.back().end == begin && updated.back().style == style)
      updated.back().end = end;
    else
      updated.push_back({ begin, end, style });
  };
  for (auto const& old : _ranges)
    append(old.begin, std::min(old.end, begin), old.style);
  if (style) append(begin, end, *style);
  for (auto const& old : _ranges)
    append(std::max(old.begin, end), old.end, old.style);
  _ranges = std::move(updated);
}

struct GlyphUploadBatch::State
{
  GlyphKeySet glyphs;
};

GlyphUploadBatch::GlyphUploadBatch()                   noexcept                      = default;
GlyphUploadBatch::~GlyphUploadBatch()                  noexcept                      = default;
GlyphUploadBatch::GlyphUploadBatch(GlyphUploadBatch&&) noexcept                      = default;
auto GlyphUploadBatch::operator=(GlyphUploadBatch&&)   noexcept -> GlyphUploadBatch& = default;

void GlyphUploadBatch::add(std::string_view text, TextConfig const& cfg) noexcept
{
  if (text.empty()) return;
  if (!_state) _state = std::make_unique<State>();
  g_text_engine.queue_glyph_uploads(text, cfg, _state->glyphs);
}

auto GlyphUploadBatch::ready() const noexcept -> bool
{
  return !_state || g_text_engine.glyph_uploads_ready(_state->glyphs);
}

auto load_font(std::string const& path) noexcept -> std::expected<FontInfo, FontLoadErrorType>
{
  return g_text_engine.load_font(path);
}

auto load_fonts(std::span<std::string const> paths) noexcept -> std::vector<std::expected<FontInfo, FontLoadErrorType>>
{
  return g_text_engine.load_fonts(paths);
}

namespace {

auto draw_text(StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg, std::span<TextStyleRange const> styles, std::optional<size_t> id = {}) noexcept -> TextResult
{
  if (text.empty())
  {
    if (id) g_ctx.frame_data()->clear_text_fallback(*id);
    return {};
  }
  auto const item_pos = pos;
  util::adjust_pos(pos);
  util::adjust_scale(size);
  auto result = g_ctx.text(text, pos, size, color, cfg, id, styles);
  g_ctx.register_item({ item_pos, item_pos + result.extent });
  return result;
}

}

auto text(StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg) noexcept -> TextResult
{
  return draw_text(text, pos, size, color, cfg, {});
}

auto text(StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> TextResult
{
  return draw_text(text, pos, size, color, cfg, styles);
}

auto text(StringID name, StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg) noexcept -> TextResult
{
  g_ctx.check_draw();
  return draw_text(text, pos, size, color, cfg, {}, g_ctx.generic_id(name));
}

auto text(StringID name, StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> TextResult
{
  g_ctx.check_draw();
  return draw_text(text, pos, size, color, cfg, styles, g_ctx.generic_id(name));
}

auto text(StringLiteral text, float size, TextConfig const& cfg) noexcept -> TextResult
{
  return ui::text(text, size, cfg, {});
}

auto text(StringLiteral text, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> TextResult
{
  if (text.empty()) return {};
  util::adjust_scale(size);
  auto result = g_ctx.text(text, {}, size, {}, cfg, {}, styles);
  g_ctx.register_item({ float2{}, result.extent });
  return result;
}

auto get_text_bounding_rect(StringLiteral text, float size, TextConfig const& cfg) noexcept -> std::optional<Rect>
{
  if (text.empty()) return {};
  util::adjust_scale(size);
  return g_ctx.get_text_bounding_rect(text, size, cfg);
}

namespace {

auto load_cache_font(std::string_view path) noexcept -> std::optional<FontInfo>
{
  // Readers still need the font registered for on-demand rendering.
  auto font = load_font(std::string{ path });
  err_if(!font, "failed to load font {} for glyph cache generation", path);
  if (g_glyph_cacher.preload_complete() && !g_glyph_cacher.writable()) return {};
  return std::move(*font);
}

}

void generate_glyphs_cache(std::string_view path, std::string_view chars, std::string_view language) noexcept
{
  err_if(chars.empty(), "chars is empty for generating glyphs cache");
  if (auto font = load_cache_font(path))
    g_text_engine.cache_glyphs(chars, font->family, font->style, true, language);
}

void generate_glyphs_cache(std::string_view path, std::span<uint8> chars, std::string_view language) noexcept
{
  generate_glyphs_cache(path, std::string_view{ reinterpret_cast<char const*>(chars.data()), chars.size() }, language);
}

void generate_glyphs_cache(std::string_view path, std::span<Language const> langs) noexcept
{
  err_if(langs.empty(), "langs is empty for generating glyphs cache");
  auto font = load_cache_font(path);
  if (!font) return;
  auto chars = std::string{};

  for (auto lang : langs)
  {
    switch (lang)
    {
    case Language::en:
      for (auto codepoint = 0x20u; codepoint <= 0xFFu; ++codepoint)
        append_codepoint(chars, codepoint);
    break;

    case Language::zh_cn:
      chars.append(Chinese_Common_Ideographs);
    break;

    case Language::jp:
      chars.append(Japanese_Common_Ideographs);
    break;

    case Language::ko:
      for (auto codepoint = 0x3131u; codepoint <= 0x3163u; ++codepoint)
        append_codepoint(chars, codepoint);
      chars.append(Korean_Common_Syllables);
    break;

    case Language::zh_tw:
      chars.append(Traditional_Chinese_Common_Ideographs);
    break;

    case Language::ru:
      append_codepoint(chars, 0x0401u);
      for (auto codepoint = 0x0410u; codepoint <= 0x044Fu; ++codepoint)
        append_codepoint(chars, codepoint);
      append_codepoint(chars, 0x0451u);
    break;

    default:
      err_if(true, "unsupport language for generating glyphs cache");
    }
  }
  g_text_engine.cache_glyphs(chars, font->family, font->style, false, {});
}

auto glyph_cache_progress() noexcept -> GlyphCacheProgress
{
  return g_text_engine.glyph_cache_progress();
}

}
