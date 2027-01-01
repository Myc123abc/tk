module;

#include <d3d12.h>

#include <algorithm>
#include <cassert>
#include <iterator>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

module tk.ui.text.glyph_store;

import tk.async;
import tk.align;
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
constexpr auto Preload_Upload_Bytes_Per_Frame          = 1024uz * 1024;
constexpr auto Preload_Cache_Lookups_Per_Frame         = 256uz;

auto generate_bitmaps(std::vector<std::pair<Font*, GlyphKey>> glyphs) noexcept
{
  return g_thread_pool.run([glyphs = std::move(glyphs)]
  {
    auto bitmaps = std::vector<MSDFBitmap>{};
    bitmaps.reserve(glyphs.size());
    for (auto const& [font, key] : glyphs)
      bitmaps.emplace_back(font->generate_bitmap(key.glyph_index, key));
    return bitmaps;
  }).then(wake_main_thread);
}

auto reserve_preload_upload(MSDFBitmap const& bitmap, std::size_t& budget) noexcept -> bool
{
  if (bitmap.empty()) return true;
  auto const row_pitch = align(static_cast<std::size_t>(bitmap.extent.x) * 4, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
  auto const bytes     = align(row_pitch * bitmap.extent.y, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
  // A glyph larger than the budget still needs a turn in an otherwise empty frame.
  if (bytes > budget && budget != Preload_Upload_Bytes_Per_Frame) return false;
  budget -= std::min(bytes, budget);
  return true;
}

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
  _preload_glyphs.clear();
  _preload_cache_requests.clear();
  _preload_ungenerated.clear();
  _deferred_preload_bitmaps.clear();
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

  if (_preload_glyphs.erase(key))
  {
    if (_preload_cache_requests.erase(key) || _preload_ungenerated.erase(key))
      _ungenerated_glyphs.emplace(key);
  }
  queue_glyph(key, _ungenerated_glyphs);
  return true;
}

void GlyphStore::preload(GlyphKey key) noexcept
{
  if (_glyph_infos.contains(key) || _unuploaded_glyphs.contains(key)) return;
  _preload_glyphs.emplace(key);
  queue_glyph(key, _preload_cache_requests);
}

void GlyphStore::queue_glyph(GlyphKey key, GlyphKeySet& requests) noexcept
{
  if (_unuploaded_glyphs.emplace(key).second && !_cache_generating_glyphs.contains(key))
  {
    if (_cache_ungenerated_glyphs.erase(key))
      _cache_visible_glyphs.emplace(key);
    requests.emplace(key);
  }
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
  auto const task_limit = std::min(Glyph_Max_Concurrent_Generation_Tasks, g_thread_pool.size());
  auto active_task_count = _generate_bitmap_tasks.size() + static_cast<size_t>(_generate_cache_task.has_value());
  while (active_task_count < task_limit)
  {
    auto& requests = _ungenerated_glyphs.empty() && !active_task_count && _deferred_preload_bitmaps.empty()
      ? _preload_ungenerated : _ungenerated_glyphs;
    if (requests.empty()) break;

    auto glyphs = std::vector<std::pair<Font*, GlyphKey>>{};
    glyphs.reserve(std::min(Glyphs_Per_Generation_Task, requests.size()));
    for (auto it = requests.begin();
         it != requests.end() && glyphs.size() < Glyphs_Per_Generation_Task;)
    {
      glyphs.emplace_back(fonts.font(it->font_key), *it);
      it = requests.erase(it);
    }

    _generate_bitmap_tasks.emplace_back(generate_bitmaps(std::move(glyphs)));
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

  _generate_cache_task.emplace(generate_bitmaps(std::move(glyphs)));
}

auto GlyphStore::upload_bitmaps(std::size_t& preload_budget) noexcept -> bool
{
  auto generated = PendingCopyGlyphsInfoType{};
  auto pack = [&](MSDFBitmap& bitmap)
  {
    auto [glyph_atlas_idx, copy_pos] = calc_glyph_pos(bitmap.extent);
    generated[glyph_atlas_idx].emplace_back(std::move(bitmap), copy_pos);
  };
  auto stage = [&](MSDFBitmap& bitmap)
  {
    if (_preload_glyphs.contains(bitmap.glyph_key))
      _deferred_preload_bitmaps.emplace_back(std::move(bitmap));
    else
      pack(bitmap);
  };

  for (auto it = _generate_bitmap_tasks.begin(); it < _generate_bitmap_tasks.end();)
  {
    if (it->is_completed())
    {
      for (auto& bitmap : it->take_result())
        stage(bitmap);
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
        stage(bitmap);
      }
      else
        cache_only.emplace_back(std::move(bitmap));
    }
    _generate_cache_task.reset();
    g_glyph_cacher.store_pregenerated(cache_only);
  }

  for (auto it = _deferred_preload_bitmaps.begin(); it != _deferred_preload_bitmaps.end();)
  {
    if (_preload_glyphs.contains(it->glyph_key) && !reserve_preload_upload(*it, preload_budget))
    {
      ++it;
      continue;
    }
    pack(*it);
    it = _deferred_preload_bitmaps.erase(it);
  }

  if (generated.empty()) return false;
  upload_bitmaps(generated);
  retain_bitmaps(_pending_copy_glyphs, std::move(generated));
  return true;
}

auto GlyphStore::upload_cached_bitmaps(FontRegistry const& fonts, GlyphKeySet& requests, std::size_t* preload_budget) noexcept -> bool
{
  auto generated = PendingCopyGlyphsInfoType{};
  auto lookups = 0uz;
  for (auto it = requests.begin(); it != requests.end() && (!preload_budget || lookups++ < Preload_Cache_Lookups_Per_Frame);)
  {
    auto key  = *it;
    auto font = fonts.font(key.font_key);
    auto bitmap = font->has_color_glyphs() ? std::nullopt : g_glyph_cacher.take_bitmap(key);
    if (bitmap)
    {
      auto const visible = font->get_glyph_bounds(key.glyph_index);
      bitmap->visible_offset = visible.left_top() - bitmap->pos_offset;
      bitmap->visible_extent = visible.extent();
      it = requests.erase(it);
      if (preload_budget && !reserve_preload_upload(*bitmap, *preload_budget))
      {
        _deferred_preload_bitmaps.emplace_back(std::move(*bitmap));
        break;
      }
      auto [glyph_atlas_idx, copy_pos] = calc_glyph_pos(bitmap->extent);
      generated[glyph_atlas_idx].emplace_back(std::move(*bitmap), copy_pos);
      if (preload_budget && !*preload_budget) break;
    }
    else if (preload_budget)
    {
      _preload_ungenerated.emplace(key);
      it = requests.erase(it);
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
      _unuploaded_glyphs.erase(bitmap.glyph_key);
      _preload_glyphs.erase(bitmap.glyph_key);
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

  auto const before = cache_progress();
  // Startup requests can arrive before the asynchronous open resolves write access.
  if (_cache_state == GlyphCacheState::generating && !g_glyph_cacher.writable())
  {
    _cache_ungenerated_glyphs.clear();
    _cache_visible_glyphs.clear();
    _cache_total = 0;
    _cache_state = GlyphCacheState::idle;
  }

  auto const cache_active   = _cache_state == GlyphCacheState::generating || _cache_state == GlyphCacheState::saving;
  auto const flush_pending  = cache_active && cache_progress().completed == _cache_total;
  auto const writes_pending = g_glyph_cacher.update(flush_pending);
  if (flush_pending)
    _cache_state = writes_pending ? GlyphCacheState::saving : GlyphCacheState::ready;

  auto preload_budget      = Preload_Upload_Bytes_Per_Frame;
  auto have_bitmaps_upload = upload_cached_bitmaps(fonts, _ungenerated_glyphs);
  have_bitmaps_upload |= upload_bitmaps(preload_budget);
  if (preload_budget && _deferred_preload_bitmaps.empty())
    have_bitmaps_upload |= upload_cached_bitmaps(fonts, _preload_cache_requests, &preload_budget);

  submit_bitmap_generation_tasks(fonts);
  submit_cache_generation_task(fonts);

  // The UI was already built. Publish progress and keep budgeted preload
  // work moving even when no more worker notifications are due.
  auto const after = cache_progress();
  if (have_bitmaps_upload || before.state != after.state || before.completed != after.completed ||
      !_preload_cache_requests.empty() || !_deferred_preload_bitmaps.empty())
    request_animation_frame();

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
