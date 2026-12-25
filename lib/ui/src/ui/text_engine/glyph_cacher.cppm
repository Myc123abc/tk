module;

#include <cassert>
#include <list>
#include <optional>
#include <span>
#include <vector>

export module tk.ui.text.glyph_cacher;

import tk.async;
import tk.base;
import tk.file_system;
import tk.singleton;
import tk.ui.text.font;
import tk.ui.text.glyph;

export namespace tk::ui {

struct GlyphCacheHeader
{
  GlyphKey key;
  uint2    extent;
  float2   pos_offset;
};

struct GlyphCacheField
{
  GlyphCacheHeader   header;
  SharedGlyphPixels  pixels;
};

struct PreloadGlyphData
{
  uint2              extent;
  float2             pos_offset;
  std::vector<uint8> bitmap;
};

// Persistent cache for generated monochrome glyph bitmaps. Preload is
// asynchronous, but generation must wait for it to complete so cached keys are
// not regenerated and appended again.
class GlyphCacher : public Singleton<GlyphCacher>
{
  friend class Singleton<GlyphCacher>;

  GlyphCacher() = default;
  ~GlyphCacher() = default;

public:
  void init() noexcept;
  void destroy() noexcept;

  auto writable() const noexcept -> bool { return preload_complete() && _file && _file->writable(); }

  auto preload_complete() const noexcept -> bool
  {
    return _preload_task.is_completed();
  }

  auto take_bitmap(GlyphKey key) noexcept -> std::optional<MSDFBitmap>;

  auto contains(GlyphKey const& key) const noexcept
  {
    assert(preload_complete());
    return _cached_glyph_keys.contains(key);
  }

  auto update(bool flush_pending = false) noexcept -> bool;
  void store(PendingCopyGlyphsInfoType& info) noexcept;
  void store_pregenerated(std::vector<MSDFBitmap>& bitmaps) noexcept;

private:
  void wait_preload() noexcept;
  void flush() noexcept;
  auto preload() noexcept -> Task<>;
  auto write_cache_batch(std::vector<GlyphCacheField> glyphs) noexcept -> Task<>;
  void start_write_cache() noexcept;
  void finish_write_cache() noexcept;
  void store(MSDFBitmap& bitmap, bool retain) noexcept;
  void deserialize(std::span<uint8> data) noexcept;

private:
  using RecentGlyphs = std::list<GlyphCacheField>;
  void retain_bitmap(GlyphCacheField const& glyph) noexcept;
  void remove_recent_bitmap(RecentGlyphs::iterator glyph) noexcept;

  std::vector<GlyphCacheField>        _glyphs;
  File*                               _file{};
  GlyphKeyMap<PreloadGlyphData>       _preload_glyphs;
  RecentGlyphs                        _recent_glyphs;
  GlyphKeyMap<RecentGlyphs::iterator> _recent_lookup;
  std::size_t                         _recent_bytes{};
  GlyphKeySet                         _cached_glyph_keys;
  Task<>                              _preload_task;
  std::optional<Task<>>               _write_task;
};

auto& g_glyph_cacher = GlyphCacher::instance();

}
