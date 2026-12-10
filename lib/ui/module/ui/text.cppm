module;

#include <string>
#include <string_view>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <vector>
#include <optional>

export module tk.ui:text;

import tk.ui.color;
import tk.base;
import tk.string_id;
import tk.variant;
import tk.rect;

export namespace tk::ui {

enum class FontStyle
{
  regular,
  italic,
  bold,
  italic_bold,
};

// Half-open UTF-8 byte range. Both offsets must be grapheme boundaries.
struct TextStyleRange
{
  std::size_t begin{};
  std::size_t end{};
  FontStyle   style{};
  auto operator==(TextStyleRange const&) const noexcept -> bool = default;
};

class TextStyleRanges
{
public:
  TextStyleRanges() noexcept = default;
  // Take ownership of sorted, nonempty, nonoverlapping ranges.
  explicit TextStyleRanges(std::vector<TextStyleRange>&& ranges) noexcept;

  // Edit a half-open UTF-8 byte range. The caller supplies grapheme boundaries.
  void set(uint2 range, FontStyle style) noexcept;
  void clear(uint2 range) noexcept;
  auto ranges() const noexcept -> std::span<TextStyleRange const> { return _ranges; }

  auto operator==(TextStyleRanges const&) const noexcept -> bool = default;

private:
  void replace(uint2 range, std::optional<FontStyle> style) noexcept;

  std::vector<TextStyleRange> _ranges;
};

enum class TextDirection
{
  horizontal,
  vertical,
};

struct FontInfo
{
  std::string family;
  FontStyle   style;
};

namespace FontLoadError {

struct unexist {};
struct freetype_err { uint8 code{}; };

using Type = Variant<unexist, freetype_err>;

}

using FontLoadErrorType = FontLoadError::Type;

/**
 * load font
 * @return font info
 */
auto load_font(std::string const& path) noexcept -> std::expected<FontInfo, FontLoadErrorType>;

/**
 * load fonts in parallel
 * @return font info or error for each input path, in input order
 */
auto load_fonts(std::span<std::string const> paths) noexcept -> std::vector<std::expected<FontInfo, FontLoadErrorType>>;

struct TextConfig
{
  std::string_view family;
  FontStyle        style{};
  TextDirection    direction{};
  Color            outer_color;
  float            outline_width{ 0.15f };
  bool             pos_as_baseline{};
  float            tracking{};  // Additional spacing between grapheme clusters.
  float            limit_len{}; // 0 disables wrapping; positive limits are clamped to the widest grapheme cluster.
  std::string_view language{};  // BCP 47 tag such as "ja" or "zh-Hans". Empty uses the process locale.
};

struct TextResult
{
  float2 extent;
  float  ascender{};
};

/**
 * Queue scene text on the UI thread after loading its fonts. Use the same text
 * and shaping settings for drawing. Keep calling tk::update() until ready().
 */
class GlyphUploadBatch
{
public:
  GlyphUploadBatch()                   noexcept;
  ~GlyphUploadBatch()                  noexcept;
  GlyphUploadBatch(GlyphUploadBatch&&) noexcept;
  auto operator=(GlyphUploadBatch&&)   noexcept -> GlyphUploadBatch&;

  // Queue glyphs over several frames. Text submitted for drawing takes priority.
  void add(std::string_view text, TextConfig const& cfg = {}) noexcept;

  // All requested glyphs can be used by the renderer, including queued GPU copies.
  auto ready() const noexcept -> bool;

private:
  struct State;
  std::unique_ptr<State> _state;
};

/**
 * draw text
 * @param pos left top of text
 * @return text parse result
 */
auto text(StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg = {}) noexcept -> TextResult;

// Lay out the whole string together. Supply sorted, nonempty, nonoverlapping
// ranges. Uncovered text uses cfg.style. Load fonts for each requested style.
auto text(StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> TextResult;

// Keep this text instance's last ready layout while the current glyphs load.
// The name must be unique in the current UI ID scope and stable across edits.
// The result describes the current layout. Empty text clears the fallback.
auto text(StringID name, StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg = {}) noexcept -> TextResult;
auto text(StringID name, StringLiteral text, float2 pos, float size, Color color, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> TextResult;

/**
 * get parse result of text with sepcific config
 * @return text parse result
 */
auto text(StringLiteral text, float size, TextConfig const& cfg = {}) noexcept -> TextResult;
auto text(StringLiteral text, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> TextResult;

enum class TextCaretStyle
{
  line,
  block,
};

struct TextCaretConfig
{
  TextCaretStyle       style{ TextCaretStyle::line };
  // Defaults to the text color, with reduced opacity for a block.
  std::optional<Color> color;
  bool                 blink{ true };
};

struct TextCaretReserve
{
  // Graphemes on the current visual row.
  uint left{};
  uint right{};
  // Visual rows above and below the caret in text_area().
  uint top{};
  uint bottom{};
};

struct TextInputOptions
{
  // Symmetric insets in UI units. Each axis is clamped to [0, extent / 4].
  float2 padding{ 4.f, 3.f };
  // Font sizes per mouse-wheel detent in text_area(). Zero disables wheel scrolling.
  float wheel_scroll_speed{ 3.f };
  // Spaces per typed or pasted tab. Zero ignores Tab and strips pasted tabs.
  uint tab_spaces{ 4 };
  // Supply a configuration to let the widget draw and scroll to that caret.
  // When empty, the caller draws the caret and scrolling follows the line.
  std::optional<TextCaretConfig> caret;
  // Extra context to reveal on keyboard movement without extending a selection.
  TextCaretReserve caret_reserve;
  // Clicks in these widget-space regions keep this field's keyboard focus.
  std::span<Rect const> focus_retaining_areas;
};

struct TextInputResult
{
  bool is_actived{}; // The field has keyboard focus.
  bool is_hovered{};
  bool changed{};
  // Clipped line and block bounds in UI coordinates during both blink phases.
  std::optional<Rect>  caret;
  // Empty during IME composition, which uses the line caret.
  std::optional<Rect> block_caret;
  std::optional<Rect> selection;
  // UTF-8 byte range for the last active field's selection. x is inclusive, y exclusive.
  std::optional<uint2> selection_bytes;
  // Visible selection rectangles for text_area(), one per selected line.
  std::vector<Rect> selection_lines;
  // Shared blink visibility for both caret shapes.
  bool caret_visible{};

  // Preserve the value-changed check for existing callers.
  operator bool() const noexcept { return changed; }
};

/**
 * Edit and draw single-line UTF-8 text. Enter and Escape release keyboard focus.
 * Draw backgrounds before calling and use the result to draw the border and
 * selection. Set options.caret for built-in painting, or use the returned
 * caret bounds and caret_visible to draw your own.
 * @param pos Top-left position of the input field in UI coordinates.
 * @param extent Width and height of the input field. Both must be positive.
 * @param size Font size in UI units. Must be positive.
 * @param color Text color.
 * @param value Editable UTF-8 string. Keep the same string object across frames.
 * @param cfg Font, shaping, and outline settings. Text input uses horizontal,
 * single-line layout and positions text relative to the field's top left.
 * @param styles Optional editable style ranges on grapheme boundaries.
 * Inserted text inherits the style immediately
 * before the edit, or cfg.style at the start. Replacing the ranges on the last
 * active field without changing its text creates an undo step.
 * @param options Field padding, tab expansion, caret painting, and scroll reserves.
 * @return Focus, hover, and change status, plus optional visible caret and
 * selection bounds in UI coordinates. Conversion to bool reports whether the
 * value or style ranges changed.
 */
auto text_input(float2 pos, float2 extent, float size, Color color, std::string& value, TextConfig const& cfg = {},
  std::optional<std::reference_wrapper<TextStyleRanges>> styles = {}, TextInputOptions const& options = {}) noexcept -> TextInputResult;

// Edit multiline UTF-8 text. Enter inserts a newline and Escape releases focus.
// Soft wrapping uses the field width. Set wrap to false for horizontal scrolling.
// Use the caret bounds and selection_lines from the result to draw the caret and selection highlight.
auto text_area(float2 pos, float2 extent, float size, Color color, std::string& value, TextConfig const& cfg = {},
  std::optional<std::reference_wrapper<TextStyleRanges>> styles = {}, bool wrap = true, TextInputOptions const& options = {}) noexcept -> TextInputResult;

/**
 * Get bounding rectangle of the text in specific size.
 * @return bounding rectangle if text generation complete.
 */
auto get_text_bounding_rect(StringLiteral text, float size, TextConfig const& cfg = {}) noexcept -> std::optional<Rect>;

/**
 * Queue low-priority disk-cache generation for glyphs produced by UTF-8 text.
 * Visible text generation takes priority, and generated glyphs are not uploaded
 * to the atlas until rendered.
 * @param chars UTF-8 encoded text
 * @param language BCP 47 tag used for shaping, or empty to use the process locale
 */
void generate_glyphs_cache(std::string_view path, std::string_view chars, std::string_view language = {}) noexcept;

/**
 * Queue low-priority disk-cache generation for glyphs produced by UTF-8 bytes.
 * @param chars UTF-8 encoded text
 * @param language BCP 47 tag used for shaping, or empty to use the process locale
 */
void generate_glyphs_cache(std::string_view path, std::span<uint8> chars, std::string_view language = {}) noexcept;

enum class Language
{
  en,
  zh_cn,
  zh_tw,
  jp,
  ko,
  ru,
};

/**
 * Queue low-priority disk-cache generation for supported common characters.
 * Traditional Chinese uses CLDR 48's primary and auxiliary exemplars for Taiwan.
 * Russian includes the 33 uppercase and lowercase letters of the Russian alphabet.
 * Korean includes compatibility jamo and the 2,350 KS X 1001 Hangul syllables.
 * @param langs languages to include
 */
void generate_glyphs_cache(std::string_view path, std::span<Language const> langs) noexcept;

enum class GlyphCacheState
{
  idle,
  generating,
  saving,
  ready,
};

struct GlyphCacheProgress
{
  GlyphCacheState state{};
  std::size_t     completed{};
  std::size_t     total{};
};

/**
 * Poll queued glyph-cache work on the UI thread. Keep calling tk::update() to
 * advance background generation and saving. Counts include cache hits. Ready
 * means the current requests have been handled and their cache writes finished.
 */
auto glyph_cache_progress() noexcept -> GlyphCacheProgress;

}
