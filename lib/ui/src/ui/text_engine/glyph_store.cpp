module;

#include <algorithm>
#include <cassert>
#include <iterator>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

module tk.ui.text.glyph_store;

import tk.async;
import tk.error_handling;
import tk.renderer;
import tk.ui;
import tk.ui.text.config;
import tk.ui.text.font_registry;
import tk.ui.text.glyph_cacher;

#define check(x, msg) err_if(static_cast<bool>(x), "[GlyphStore] {}", msg)

using namespace tk::renderer;

namespace tk::ui {

namespace {

constexpr auto Glyph_Max_Concurrent_Generation_Tasks   = 2uz;
constexpr auto Glyphs_Per_Generation_Task              = 4uz;
constexpr auto Glyphs_Per_Cache_Task                   = 8uz;

}

void GlyphStore::init() noexcept
{
  _current_glyph_atlas_idx = {};
  _packer.reset({ Glyph_Atlas_Width, Glyph_Atlas_Height });
  _glyph_atlas.emplace_back(
    g_img_mgr.create(Glyph_Atlas_Width, Glyph_Atlas_Height, ImageFormat::rgba8_unorm, ImageType::srv));
}

void GlyphStore::destroy() noexcept
{
  for (auto handle : _glyph_atlas)
    g_img_mgr.destroy(handle);
  _glyph_atlas.clear();
  _glyph_infos.clear();
  _unuploaded_glyphs.clear();
  _ungenerated_glyphs.clear();
  _cache_ungenerated_glyphs.clear();
  _cache_generating_glyphs.clear();
  _cache_visible_glyphs.clear();
  _cache_state = GlyphCacheState::idle;
  _cache_total = 0;
  _pending_copy_glyphs.clear();
  _pending_copy_cached_glyphs.clear();
  _generate_bitmap_tasks.clear();
  _generate_cache_task.reset();
}

auto GlyphStore::emplace(GlyphKey key) noexcept -> bool
{
  if (_glyph_infos.contains(key))
    return false;

  if (_unuploaded_glyphs.emplace(key).second && !_cache_generating_glyphs.contains(key))
  {
    if (_cache_ungenerated_glyphs.erase(key))
      _cache_visible_glyphs.emplace(key);
    _ungenerated_glyphs.emplace(key);
  }
  return true;
}

void GlyphStore::add_glyph_cache(GlyphKey key) noexcept
{
  if (_glyph_infos.contains(key) || _unuploaded_glyphs.contains(key) || _cache_generating_glyphs.contains(key))
    return;
  if (_cache_ungenerated_glyphs.emplace(key).second)
  {
    if (_cache_state == GlyphCacheState::ready)
      _cache_total = 0;
    ++_cache_total;
    _cache_state = GlyphCacheState::generating;
  }
}

auto GlyphStore::cache_progress() const noexcept -> GlyphCacheProgress
{
  auto const pending = _cache_ungenerated_glyphs.size() + _cache_generating_glyphs.size() + _cache_visible_glyphs.size();
  return { _cache_state, _cache_total - pending, _cache_total };
}

auto GlyphStore::calc_glyph_pos(float2 extent) noexcept -> std::pair<uint, float2>
{
  check(extent.x > Glyph_Atlas_Width || extent.y > Glyph_Atlas_Height,
        "too big glyph sdf bitmap, cannot be stored in glyph atlas");

  if (auto res = _packer.add(extent.x, extent.y); res)
    return { _current_glyph_atlas_idx, res.value() };

  ++_current_glyph_atlas_idx;
  _glyph_atlas.emplace_back(
    g_img_mgr.create(Glyph_Atlas_Width, Glyph_Atlas_Height, ImageFormat::rgba8_unorm, ImageType::srv));

  _packer.reset({ Glyph_Atlas_Width, Glyph_Atlas_Height });
  auto res = _packer.add(extent.x, extent.y);
  assert(res);
  return { _current_glyph_atlas_idx, res.value() };
}

void GlyphStore::submit_bitmap_generation_tasks(FontRegistry const& fonts) noexcept
{
  if (_ungenerated_glyphs.empty()) return;

  auto const task_limit = std::min(Glyph_Max_Concurrent_Generation_Tasks, g_thread_pool.size());
  auto active_task_count = _generate_bitmap_tasks.size() + static_cast<size_t>(_generate_cache_task.has_value());
  while (!_ungenerated_glyphs.empty() && active_task_count < task_limit)
  {
    auto glyphs = std::vector<std::pair<Font*, GlyphKey>>{};
    glyphs.reserve(std::min(Glyphs_Per_Generation_Task, _ungenerated_glyphs.size()));
    for (auto it = _ungenerated_glyphs.begin();
         it != _ungenerated_glyphs.end() && glyphs.size() < Glyphs_Per_Generation_Task;)
    {
      glyphs.emplace_back(fonts.font(it->font_key), *it);
      it = _ungenerated_glyphs.erase(it);
    }

    _generate_bitmap_tasks.emplace_back(g_thread_pool.run([glyphs = std::move(glyphs)]
    {
      auto bitmaps = std::vector<MSDFBitmap>{};
      bitmaps.reserve(glyphs.size());
      for (auto const& [font, key] : glyphs)
        bitmaps.emplace_back(font->generate_bitmap(key.glyph_index, key));
      return bitmaps;
    }));
    ++active_task_count;
  }
}

void GlyphStore::submit_cache_generation_task(FontRegistry const& fonts) noexcept
{
  if (_generate_cache_task || _cache_ungenerated_glyphs.empty() || !_unuploaded_glyphs.empty() || !_generate_bitmap_tasks.empty())
    return;

  auto glyphs = std::vector<std::pair<Font*, GlyphKey>>{};
  glyphs.reserve(std::min(Glyphs_Per_Cache_Task, _cache_ungenerated_glyphs.size()));
  while (!_cache_ungenerated_glyphs.empty() && glyphs.size() < Glyphs_Per_Cache_Task)
  {
    auto const it  = _cache_ungenerated_glyphs.begin();
    auto const key = *it;
    _cache_ungenerated_glyphs.erase(it);
    if (g_glyph_cacher.contains(key))
      continue;

    _cache_generating_glyphs.emplace(key);
    glyphs.emplace_back(fonts.font(key.font_key), key);
  }
  if (glyphs.empty()) return;

  _generate_cache_task.emplace(g_thread_pool.run([glyphs = std::move(glyphs)]
  {
    auto bitmaps = std::vector<MSDFBitmap>{};
    bitmaps.reserve(glyphs.size());
    for (auto const& [font, key] : glyphs)
      bitmaps.emplace_back(font->generate_bitmap(key.glyph_index, key));
    return bitmaps;
  }));
}

auto GlyphStore::upload_bitmaps() noexcept -> bool
{
  auto generated = PendingCopyGlyphsInfoType{};

  for (auto it = _generate_bitmap_tasks.begin(); it < _generate_bitmap_tasks.end();)
  {
    if (it->is_completed())
    {
      for (auto& bitmap : it->take_result())
      {
        auto [glyph_atlas_idx, copy_pos] = calc_glyph_pos(bitmap.extent);
        generated[glyph_atlas_idx].emplace_back(std::move(bitmap), copy_pos);
      }
      it = _generate_bitmap_tasks.erase(it);
    }
    else
      ++it;
  }

  if (_generate_cache_task && _generate_cache_task->is_completed())
  {
    auto cache_only = std::vector<MSDFBitmap>{};
    for (auto& bitmap : _generate_cache_task->take_result())
    {
      _cache_generating_glyphs.erase(bitmap.glyph_key);
      if (_unuploaded_glyphs.contains(bitmap.glyph_key))
      {
        _cache_visible_glyphs.emplace(bitmap.glyph_key);
        auto [glyph_atlas_idx, copy_pos] = calc_glyph_pos(bitmap.extent);
        generated[glyph_atlas_idx].emplace_back(std::move(bitmap), copy_pos);
      }
      else
        cache_only.emplace_back(std::move(bitmap));
    }
    _generate_cache_task.reset();
    g_glyph_cacher.store_pregenerated(cache_only);
  }

  if (generated.empty()) return false;
  upload_bitmaps(generated);
  retain_bitmaps(_pending_copy_glyphs, std::move(generated));
  return true;
}

auto GlyphStore::upload_cached_bitmaps(FontRegistry const& fonts) noexcept -> bool
{
  auto generated = PendingCopyGlyphsInfoType{};
  for (auto it = _ungenerated_glyphs.begin(); it != _ungenerated_glyphs.end();)
  {
    auto key  = *it;
    auto font = fonts.font(key.font_key);
    if (font->has_color_glyphs())
    {
      ++it;
      continue;
    }

    if (auto bitmap = g_glyph_cacher.take_bitmap(key))
    {
      auto const visible = font->get_glyph_bounds(key.glyph_index);
      bitmap->visible_offset = visible.left_top() - bitmap->pos_offset;
      bitmap->visible_extent = visible.extent();
      auto [glyph_atlas_idx, copy_pos] = calc_glyph_pos(bitmap->extent);
      generated[glyph_atlas_idx].emplace_back(std::move(*bitmap), copy_pos);

      it = _ungenerated_glyphs.erase(it);
    }
    else
      ++it;
  }

  if (generated.empty()) return false;
  upload_bitmaps(generated);
  retain_bitmaps(_pending_copy_cached_glyphs, std::move(generated));
  return true;
}

void GlyphStore::retain_bitmaps(PendingCopyGlyphsInfoType& destination, PendingCopyGlyphsInfoType&& source) noexcept
{
  for (auto& [atlas_idx, bitmaps] : source)
  {
    auto& pending = destination[atlas_idx];
    pending.insert(pending.end(), std::make_move_iterator(bitmaps.begin()), std::make_move_iterator(bitmaps.end()));
  }
}

void GlyphStore::upload_bitmaps(PendingCopyGlyphsInfoType const& info) noexcept
{
  if (info.empty()) return;
  for (auto const& [glyph_atlas_idx, bitmap_infos] : info)
  {
    for (auto const& [bitmap, pos] : bitmap_infos)
    {
      auto res = _glyph_infos.emplace(bitmap.glyph_key, GlyphInfo{
        glyph_atlas_idx, pos, bitmap.extent, bitmap.pos_offset,
        bitmap.visible_offset, bitmap.visible_extent, bitmap.is_color });
      assert(res.second);
    }

    auto bitmap_copy_infos = bitmap_infos
      | std::views::filter([](auto const& bitmap_info) { return !bitmap_info.first.empty(); })
      | std::views::transform([](auto const& bitmap_info)
        { return BitmapCopyInfo{ bitmap_info.first.to_bitmap_view(), bitmap_info.second }; })
      | std::ranges::to<std::vector<BitmapCopyInfo>>();
    g_copy_engine.copy(std::move(bitmap_copy_infos), _glyph_atlas[glyph_atlas_idx]);
  }
}

auto GlyphStore::update(FontRegistry const& fonts) noexcept -> bool
{
  // Cached glyphs must be resolved before generation starts, otherwise startup
  // requests regenerate and append glyphs that are still being deserialized.
  if (!g_glyph_cacher.preload_complete())
    return false;

  auto const cache_active   = _cache_state == GlyphCacheState::generating || _cache_state == GlyphCacheState::saving;
  auto const flush_pending  = cache_active && cache_progress().completed == _cache_total;
  auto const writes_pending = g_glyph_cacher.update(flush_pending);
  if (flush_pending)
    _cache_state = writes_pending ? GlyphCacheState::saving : GlyphCacheState::ready;

  auto have_bitmaps_upload = false;
  have_bitmaps_upload |= upload_cached_bitmaps(fonts);
  have_bitmaps_upload |= upload_bitmaps();

  if (have_bitmaps_upload)
    for (auto it = _unuploaded_glyphs.begin(); it != _unuploaded_glyphs.end();)
      _glyph_infos.contains(*it) ? it = _unuploaded_glyphs.erase(it) : ++it;

  submit_bitmap_generation_tasks(fonts);
  submit_cache_generation_task(fonts);

  return have_bitmaps_upload;
}

void GlyphStore::cancel_cache_generation() noexcept
{
  _cache_ungenerated_glyphs.clear();
  if (!_generate_cache_task) return;

  auto bitmaps = _generate_cache_task->take_result();
  _generate_cache_task.reset();
  _cache_generating_glyphs.clear();
  g_glyph_cacher.store_pregenerated(bitmaps);
}

void GlyphStore::clear_pending_copy_glyphs() noexcept
{
  g_glyph_cacher.store(_pending_copy_glyphs);
  if (!_cache_visible_glyphs.empty())
  {
    for (auto const& bitmaps : _pending_copy_glyphs | std::views::values)
      for (auto const& [bitmap, pos] : bitmaps)
        _cache_visible_glyphs.erase(bitmap.glyph_key);
    for (auto const& bitmaps : _pending_copy_cached_glyphs | std::views::values)
      for (auto const& [bitmap, pos] : bitmaps)
        _cache_visible_glyphs.erase(bitmap.glyph_key);
  }
  _pending_copy_glyphs.clear();
  _pending_copy_cached_glyphs.clear();
}

}
