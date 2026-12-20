module;

#include <cassert>
#include <span>
#include <coroutine>
#include <memory>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

module tk.ui.text.glyph_cacher;

import tk.async;
import tk.binary_file_format;
import tk.compressor;
import tk.error_handling;
import tk.file_system;
import tk.flag;
import tk.base;
import tk.string_id;

namespace tk::ui {

namespace {

constexpr auto Cache_Path              = StringLiteral{ ".cache\\glyphs.bin" };
constexpr auto Magic_Text              = StringID{ "tk::ui::glyph_cacher::glyph_cache_file" };
constexpr auto Write_Batch_Size        = 256uz;
constexpr auto Recent_Glyph_Byte_Limit = 16uz * 1024 * 1024;
constexpr auto Preload_Decode_Workers  = 4uz;

auto open_cache_file() noexcept
{
  // Keep write access for the lifetime of the first process's handle.
  auto opened = g_file_sys.open(Cache_Path, File::Access::read | File::Access::write, File::Share::read);
  if (!opened && opened.error().is<FileLoadError::open_failed>() &&
      opened.error().get<FileLoadError::open_failed>().sharing_violation)
    return g_file_sys.open(Cache_Path, File::Access::read, File::Share::read | File::Share::write);
  return opened;
}

auto retained_bytes(GlyphCacheField const& glyph) noexcept -> std::size_t
{
  return sizeof(GlyphCacheField) + glyph.pixels->capacity();
}

}

void GlyphCacher::init() noexcept
{
  auto opened = open_cache_file();
  if (!opened)
    opened.error().visit
    (
      [](FileLoadError::unexist) { err_if(true, "Glyph cache disappeared during read-only open"); },
      [](FileLoadError::open_failed const& error) { err_if(true, error.message); }
    );
  _file = *opened;
  _preload_task = preload();
}

auto GlyphCacher::preload() noexcept -> Task<>
{
  auto compressed = std::vector<uint8>{};
  {
    auto guard = co_await _file->lock(FileLock::shared);
    compressed = co_await _file->read();
  }
  if (!compressed.empty())
  {
    auto data = co_await g_compressor.decompression_zstd_parallel(compressed, Preload_Decode_Workers);
    co_await g_thread_pool.run([this, data = std::move(data)] mutable
    {
      deserialize(data);
    });
  }
}

void GlyphCacher::deserialize(std::span<uint8> data) noexcept
{
  auto file_fmt = BinaryFileFormat{};
  file_fmt.set_magic(Magic_Text);
  file_fmt.read(data);
  file_fmt.read_magic();
  while (!file_fmt.is_read_data_empty())
  {
    auto [header, data] = file_fmt.read_field<GlyphCacheHeader>();
    _cached_glyph_keys.emplace(header.key);
    _preload_glyphs[header.key] = { header.extent, header.pos_offset, data | std::ranges::to<std::vector<uint8>>() };
  }
}

void GlyphCacher::destroy() noexcept
{
  wait_preload();
  flush();
  _file = nullptr;
  _recent_lookup.clear();
  _recent_glyphs.clear();
  _recent_bytes = 0;
}

void GlyphCacher::wait_preload() noexcept
{
  if (!preload_complete())
    _preload_task.wait();
}

void GlyphCacher::flush() noexcept
{
  finish_write_cache();
  start_write_cache();
  finish_write_cache();
}

void serialize(BinaryFileFormat& fmt, std::span<GlyphCacheField> glyphs, bool has_magic) noexcept
{
  if (!has_magic) fmt.set_magic(Magic_Text);
  for (auto const& [header, glyph] : glyphs)
    fmt.append(header, *glyph);
  fmt.build();
}

auto GlyphCacher::write_cache_batch(std::vector<GlyphCacheField> glyphs) noexcept -> Task<>
{
  auto bytes = co_await g_thread_pool.run([&glyphs, has_magic = _file->size() != 0]
  {
    auto fmt = BinaryFileFormat{};
    serialize(fmt, glyphs, has_magic);
    return g_compressor.compression(fmt.data());
  });
  auto guard = co_await _file->lock(FileLock::exclusive);
  co_await _file->append(std::move(bytes));
}

void GlyphCacher::start_write_cache() noexcept
{
  if (_write_task || _glyphs.empty()) return;
  _write_task.emplace(write_cache_batch(std::exchange(_glyphs, {})));
}

void GlyphCacher::finish_write_cache() noexcept
{
  if (!_write_task) return;
  _write_task->wait();
  _write_task.reset();
}

auto GlyphCacher::update(bool flush_pending) noexcept -> bool
{
  if (_write_task && _write_task->is_completed())
    _write_task.reset();
  if (flush_pending || _glyphs.size() >= Write_Batch_Size)
    start_write_cache();
  return _write_task.has_value();
}

auto GlyphCacher::take_bitmap(GlyphKey key) noexcept -> std::optional<MSDFBitmap>
{
  assert(preload_complete());
  auto bitmap = MSDFBitmap{};
  bitmap.glyph_key = key;

  if (auto const it = _recent_lookup.find(key); it != _recent_lookup.end())
  {
    auto const glyph = it->second;
    bitmap.shared_data = glyph->pixels;
    bitmap.extent      = glyph->header.extent;
    bitmap.pos_offset  = glyph->header.pos_offset;
    remove_recent_bitmap(glyph);
    return bitmap;
  }

  auto const it = _preload_glyphs.find(key);
  if (it == _preload_glyphs.end()) return {};

  bitmap.data       = std::move(it->second.bitmap);
  bitmap.extent     = it->second.extent;
  bitmap.pos_offset = it->second.pos_offset;
  _preload_glyphs.erase(it);
  return bitmap;
}

void GlyphCacher::retain_bitmap(GlyphCacheField const& glyph) noexcept
{
  auto const bytes = retained_bytes(glyph);
  if (bytes > Recent_Glyph_Byte_Limit) return;

  while (_recent_bytes > Recent_Glyph_Byte_Limit - bytes)
    remove_recent_bitmap(_recent_glyphs.begin());

  auto const it = _recent_glyphs.insert(_recent_glyphs.end(), glyph);
  _recent_lookup.emplace(glyph.header.key, it);
  _recent_bytes += bytes;
}

void GlyphCacher::remove_recent_bitmap(RecentGlyphs::iterator glyph) noexcept
{
  _recent_bytes -= retained_bytes(*glyph);
  _recent_lookup.erase(glyph->header.key);
  _recent_glyphs.erase(glyph);
}

void GlyphCacher::store(MSDFBitmap& bitmap, bool retain) noexcept
{
  // Color glyphs depend on bitmap strike data and visible-alpha bounds, so regenerate them.
  if (!writable() || bitmap.is_color || !_cached_glyph_keys.emplace(bitmap.glyph_key).second) return;

  auto glyph = GlyphCacheField
  {
    { bitmap.glyph_key, bitmap.extent, bitmap.pos_offset },
    std::make_shared<std::vector<uint8> const>(std::move(bitmap.data))
  };
  // The writer and atlas upload can both read this immutable buffer.
  if (retain) retain_bitmap(glyph);
  _glyphs.emplace_back(std::move(glyph));
}

void GlyphCacher::store(PendingCopyGlyphsInfoType& info) noexcept
{
  for (auto& bitmap_infos : info | std::views::values)
    for (auto& [bitmap, _] : bitmap_infos)
      store(bitmap, false);
}

void GlyphCacher::store_pregenerated(std::vector<MSDFBitmap>& bitmaps) noexcept
{
  for (auto& bitmap : bitmaps)
    store(bitmap, true);
}

}
