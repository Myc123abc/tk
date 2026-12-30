module;

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

export module tk.ui.text.engine;

import tk.object_pool;
import tk.base;
import tk.hash;
import tk.rect;
import tk.singleton;
import tk.string_id;
import tk.ui;
import tk.ui.text.font;
import tk.ui.text.font_registry;
import tk.ui.text.glyph_store;
import tk.ui.text.handle;
import tk.ui.text.parse_result;
import tk.ui.text.types;

export namespace tk::ui {

inline auto get_text_id(StringLiteral text, std::string_view family = {}, FontStyle style = {}, TextDirection direction = {}, float tracking = {}, float limit_len = {}, std::string_view language = {}, std::span<TextStyleRange const> styles = {}) noexcept
{
  auto style_keys = std::vector<uint64>{};
  style_keys.reserve(styles.size() * 3);
  for (auto const& range : styles)
  {
    style_keys.push_back(range.begin);
    style_keys.push_back(range.end);
    style_keys.push_back(static_cast<uint64>(range.style));
  }
  auto const style_bytes = std::as_bytes(std::span{ style_keys });
  auto const style_key   = style_bytes.empty() ? std::string_view{} : std::string_view{ reinterpret_cast<char const*>(style_bytes.data()), style_bytes.size() };
  return hash(text.id(), family.size(), family, style, direction, tracking, limit_len, language.size(), language, style_key);
}

// Coordinates font resolution, shaping, layout, glyph availability, and parse
// result caching. Specialized components own their respective algorithms; this
// class controls their ordering and asynchronous result lifecycle.
class TextEngine : public Singleton<TextEngine>
{
  friend class Singleton<TextEngine>;

  TextEngine() = default;
  ~TextEngine() = default;

public:
  using GlyphOrientation = tk::ui::GlyphOrientation;
  using ShapedGlyph      = tk::ui::ShapedGlyph;
  using ParseResult      = TextParseResult;

  static auto is_sideways(GlyphOrientation orientation) noexcept
  {
    return tk::ui::is_sideways(orientation);
  }

  static auto uses_vertical_shaping(uint codepoint) noexcept -> bool;

  void init() noexcept;
  void destroy() noexcept;

  auto load_font(std::string const& path) noexcept -> std::expected<FontInfo, FontLoadErrorType>;
  auto load_fonts(std::span<std::string const> paths) noexcept -> std::vector<std::expected<FontInfo, FontLoadErrorType>>;
  void cache_glyphs(std::string_view text, std::string_view family, FontStyle style, bool shape_text, std::string_view language) noexcept;
  void queue_glyph_uploads(std::string_view text, TextConfig const& cfg, GlyphKeySet& glyphs) noexcept;
  auto glyph_uploads_ready(GlyphKeySet const& glyphs) const noexcept -> bool;

  using ParseResultPool       = ObjectPool<ParseResult, 32, TextParseResultHandleTag>;
  using TextParseResultHandle = ui::TextParseResultHandle;

  auto parse(StringLiteral text, std::string_view family, FontStyle style, TextDirection direction, float tracking, float limit_len, std::string_view language = {}, std::span<TextStyleRange const> styles = {}) noexcept -> TextParseResultHandle;

  auto& get_parse_result(TextParseResultHandle handle) const noexcept { return _parse_result_pool[handle]; }
  auto find_parse_result(uint64 text_id) const noexcept -> std::optional<TextParseResultHandle>;
  auto parse_revision() const noexcept { return _parse_revision; }

  auto get_bounding_rect(StringLiteral text, std::string_view family = {}, FontStyle style = {}, TextDirection direction = {}, float tracking = {}, float limit_len = {}, std::string_view language = {}) noexcept -> std::optional<Rect>;

  void update() noexcept;
  auto has_pending_glyphs() const noexcept
  {
    auto const state = _glyph_store.cache_progress().state;
    return !_generating_results.empty() || state == GlyphCacheState::generating || state == GlyphCacheState::saving;
  }
  auto glyph_cache_progress() const noexcept { return _glyph_store.cache_progress(); }
  void cancel_glyph_cache_generation() noexcept;
  void clear_pending_copy_glyphs() noexcept;
  void postprocess() noexcept;

  auto const& get_glyph_info(GlyphKey const& key) const noexcept { return _glyph_store.info(key); }
  auto glyph_atlas(uint index) const noexcept { return _glyph_store.atlas(index); }

private:
  using ParseResultMap      = std::unordered_map<uint64, TextParseResultHandle>;
  using MissingTextEntries  = std::vector<std::pair<uint64, TextParseResultHandle>>;

  auto shape_glyphs(std::string_view text, FontStyleKey style, TextDirection direction, std::string_view language, std::span<TextStyleRange const> styles, auto&& consume) noexcept -> ResolvedText;
  void queue_pending_missing_glyphs() noexcept;
  void reload_missing_glyphs() noexcept;
  void remove_missing_glyphs(FontStyleKey key) noexcept;

  FontRegistry                                                      _font_registry;
  TextShaper                                                        _shaper;
  GlyphStore                                                        _glyph_store;
  FontStyleMap<MissingTextEntries>                                  _cached_texts_with_missing_glyphs;
  ParseResultMap                                                    _cached_text_parse_results;
  ParseResultPool                                                   _parse_result_pool;
  uint64                                                            _parse_revision{};
  std::vector<TextParseResultHandle>                                _discard_text_parse_result_handles;
  std::unordered_set<TextParseResultHandle>                         _generating_results;
  std::unordered_map<TextParseResultHandle, DeferredVerticalLayout> _deferred_vertical_layouts;
};

auto& g_text_engine = TextEngine::instance();

}
