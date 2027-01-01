module;

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <d3d12.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <coroutine>
#include <expected>
#include <limits>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

module tk.renderer;

import :image_manager;
import :engine.copy_engine;
import :engine.compute_engine;
import tk.align;
import tk.async;
import tk.file_system;
import tk.flag;
import tk.ui;

using namespace tk::ui;

namespace tk::renderer {

namespace {

constexpr auto Image_Upload_Bytes_Per_Turn   = 1uz  * 1024 * 1024;
constexpr auto Pending_Image_Pixel_Budget    = 64uz * 1024 * 1024;
constexpr auto Pending_Image_Encoded_Budget  = 64uz * 1024 * 1024;

constexpr auto valid_extent(int w, int h) noexcept -> bool
{
  return w > 0 && h > 0 && w <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION && h <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
}

constexpr auto pixel_bytes(uint width, uint height) noexcept -> std::size_t
{
  return static_cast<std::size_t>(width) * height * 4;
}

constexpr auto can_reserve(std::size_t reserved, std::size_t requested, std::size_t budget) noexcept -> bool
{
  // Allow one oversized file or decoded image when its budget is empty.
  return !reserved || (reserved < budget && requested <= budget - reserved);
}

// Reads and decodes reserve memory before allocation. Workers return the
// reservation only after releasing the corresponding buffer.
auto reserve_bytes(std::atomic<std::size_t>& used, std::size_t bytes, std::size_t budget) noexcept -> bool
{
  auto current = used.load();
  while (can_reserve(current, bytes, budget))
    if (used.compare_exchange_weak(current, current + bytes)) return true;
  return false;
}

auto read_image(std::string const& path, std::atomic<std::size_t>& used) noexcept -> FileLoadTask
{
  auto opened = co_await g_file_sys.open(path, true);
  if (!opened) co_return opened;
  auto file = *opened;
  if (file->size() > std::numeric_limits<int>::max())
  {
    file->release_data();
    co_return std::unexpected(FileLoadError::open_failed{ "Encoded image exceeds the decoder size limit" });
  }
  // When the budget is full, keep the handle and retry without reopening it.
  if (reserve_bytes(used, file->size(), Pending_Image_Encoded_Budget)) co_await file->async_read();
  co_return file;
}

auto resume_read(File* file) noexcept -> FileLoadTask
{
  co_await g_thread_pool.switch_to();
  co_return co_await file->async_read();
}

}

void ImageManager::FreeImagePixels::operator()(uint8* data) const noexcept
{
  stbi_image_free(data);
}

void ImageManager::destroy() noexcept
{
  for (auto const& upload : _pending_uploads)
    if (upload.image) destroy(upload.image);
  for (auto const& [_, handle] : _loaded_images) destroy(handle);
  for (auto const& [handle, _] : _tmp_imgs) destroy(handle);
  for (auto const& [_, img] : _blur_imgs) destroy(img.image);
  for (auto img : _destroy_blur_imgs) destroy(img);

  _pending_uploads.clear();
  // IOCP may still be completing reads after the worker pool stops.
  for (auto& request : _pending_decodes)
  {
    if (request.file_load_task)
    {
      if (auto read = request.file_load_task->take_result()) (*read)->release_data();
    }
    else if (request.file) request.file->release_data();
  }
  _pending_by_path.clear();
  _pending_decodes.clear();
  _pending_encoded_bytes = 0;
  _loaded_images.clear();
  _tmp_imgs.clear();
  _blur_imgs.clear();
  _destroy_blur_imgs.clear();
  _image_infos.clear();
  _load_failures.clear();
  _pending_pixel_bytes = 0;
}

auto ImageManager::create(uint width , uint height, ImageFormat format, Flag<ImageType> types, bool use_mipmap) noexcept -> ImageHandle
{
  auto handle = _pool.alloc();
  _pool[handle].init(width, height, format, types, use_mipmap);
  if (use_mipmap) g_comp_engine.add_generate_mipmap_image(handle);
  return handle;
}

auto ImageManager::extent(std::string_view path) noexcept -> std::expected<float2, ImageLoadErrorType>
{
  if (auto info = _image_infos.find(path); info != _image_infos.end())
    return info->second.extent;

  return std::unexpected(queue_request(path, 0, 0, false, true));
}

auto ImageManager::try_load(std::string_view path, uint width, uint height, bool require_mipmaps) noexcept -> std::expected<ImageHandle, ImageLoadErrorType>
{
  auto loaded = _loaded_images.find(path);
  auto info   = _image_infos.find(path);

  if (loaded != _loaded_images.end())
  {
    assert(info != _image_infos.end());
    auto const extent = info->second.extent;
    auto const wants_mipmaps = require_mipmaps || (width && height && (width <= extent.x / 2 || height <= extent.y / 2));
    if (info->second.use_mipmap || !wants_mipmaps)
      return loaded->second;
  }

  auto loaded_image_or_error = [&](ImageLoadErrorType error) -> std::expected<ImageHandle, ImageLoadErrorType>
  {
    if (loaded != _loaded_images.end() && !require_mipmaps)
      return loaded->second;
    return std::unexpected(std::move(error));
  };

  if (info != _image_infos.end() && info->second.uploading)
    return loaded_image_or_error(ImageLoadError::loading{});

  return loaded_image_or_error(queue_request(path, width, height, require_mipmaps, false));
}

auto ImageManager::queue_request(std::string_view path, uint width, uint height, bool require_mipmaps, bool extent_only) noexcept -> ImageLoadErrorType
{
  if (auto failed = _load_failures.find(path); failed != _load_failures.end())
  {
    if (!failed->second.should_retry()) return failed->second.error;
    _load_failures.erase(failed);
  }

  if (auto it = _pending_by_path.find(path); it == _pending_by_path.end())
  {
    auto& pending = _pending_decodes.emplace_back(std::string{ path }, width, height, require_mipmaps, extent_only);
    _pending_by_path.emplace(pending.path, &pending);
    pending.file_load_task.emplace(read_image(pending.path, _pending_encoded_bytes).then(wake_main_thread));
  }
  else if (!extent_only)
  {
    auto* queued = it->second;
    if (queued->extent_only)
    {
      queued->extent_only = false;
      queued->width       = width;
      queued->height      = height;
    }
    queued->require_mipmaps |= require_mipmaps;
  }
  return ImageLoadError::loading{};
}

// Return true once this request has finished or handed its bytes to the decoder.
auto ImageManager::advance_request(DecodeRequest& request) noexcept -> bool
{
  if (request.extent.x)
  {
    if (!request.extent_only) return try_start_decode(request);
    auto const bytes = request.file->size();
    request.file->release_data();
    _pending_encoded_bytes -= bytes;
    // An earlier request may have been blocked on the encoded-byte budget.
    if (_pending_decodes.size() > 1) ui::request_animation_frame();
    return true;
  }

  if (!request.file_load_task)
  {
    // The file is already open and was waiting for encoded memory.
    if (!reserve_bytes(_pending_encoded_bytes, request.file->size(), Pending_Image_Encoded_Budget)) return false;
    request.file_load_task.emplace(resume_read(request.file).then(wake_main_thread));
  }
  if (!request.file_load_task->is_completed()) return false;

  auto read = request.file_load_task->take_result();
  // Extents and failures become observable after the application built its UI.
  ui::request_animation_frame();
  request.file_load_task.reset();
  if (!read)
  {
    if (read.error().is<FileLoadError::unexist>())
      _load_failures.emplace(request.path, LoadFailure{ ImageLoadError::unexist{} });
    else
      _load_failures.emplace(request.path, LoadFailure{ ImageLoadError::decode_failed{ std::move(read.error().get<FileLoadError::open_failed>().message) } });
    return true;
  }
  request.file = *read;
  // A nonempty file without a buffer is still waiting for encoded memory.
  if (request.file->size() && !request.file->data()) return false;

  int w{}, h{};
  auto const size = static_cast<int>(request.file->size());
  if (!size || !stbi_info_from_memory(request.file->data(), size, &w, &h, nullptr) || !valid_extent(w, h))
  {
    request.file->release_data();
    _pending_encoded_bytes -= size;
    if (!_loaded_images.contains(request.path)) _image_infos.erase(request.path);
    _load_failures.emplace(request.path, LoadFailure{ ImageLoadError::decode_failed{ "Invalid image header or unsupported texture dimensions" }, request.file });
    return true;
  }
  request.extent = uint2{ w, h };
  _image_infos.try_emplace(request.path, ImageInfo{ request.extent });
  // An extent-only request keeps its data until the next UI update.
  return !request.extent_only && try_start_decode(request);
}

auto ImageManager::try_start_decode(DecodeRequest& request) noexcept -> bool
{
  auto const w     = request.extent.x;
  auto const h     = request.extent.y;
  auto const bytes = pixel_bytes(w, h);
  if (!reserve_bytes(_pending_pixel_bytes, bytes, Pending_Image_Pixel_Budget)) return false;
  _image_infos.at(request.path).uploading = true;
  auto const mipmaps = request.require_mipmaps || (request.width && request.height && (request.width <= w / 2 || request.height <= h / 2));
  decode(request.path, request.file, request.extent, mipmaps);
  return true;
}

// Shutdown joins the worker pool and drains the main-thread queue before teardown.
auto ImageManager::decode(std::string path, File* file, uint2 expected, bool use_mipmap) noexcept -> DetachedTask
{
  co_await g_thread_pool.switch_to();
  auto const size = static_cast<int>(file->size());
  int w{}, h{};
  auto data = ImagePixels{ stbi_load_from_memory(file->data(), size, &w, &h, nullptr, 4) };
  file->release_data();
  _pending_encoded_bytes -= size;
  if (!data || uint2{ w, h } != expected)
  {
    auto const reason  = data ? "Image dimensions changed during decode" : stbi_failure_reason();
    auto       message = std::string{ reason ? reason : "Image decode failed" };
    data.reset();
    _pending_pixel_bytes -= pixel_bytes(expected.x, expected.y);
    co_await g_main_thread.switch_to();
    if (_loaded_images.contains(path)) _image_infos.at(path).uploading = false;
    else _image_infos.erase(path);
    _load_failures.emplace(std::move(path), LoadFailure{ ImageLoadError::decode_failed{ std::move(message) }, file });
    ui::request_animation_frame();
    co_return;
  }

  auto texture = Image::create_gpu_resource(w, h, ImageFormat::rgba8_unorm, ImageType::srv, use_mipmap);
  co_await g_main_thread.switch_to();
  auto image = _pool.alloc();
  _pool[image].init(w, h, ImageFormat::rgba8_unorm, ImageType::srv, use_mipmap, std::move(texture));
  if (!_loaded_images.contains(path)) _image_infos.at(path).extent = expected;
  _pending_uploads.emplace_back(std::move(path), std::move(data), expected, use_mipmap, image);
}

void ImageManager::update() noexcept
{
  for (auto it = _blur_imgs.begin(); it != _blur_imgs.end();)
  {
    auto& info = it->second;
    if (!info.used)
    {
      _destroy_blur_imgs.emplace_back(info.image);
      it = _blur_imgs.erase(it);
    }
    else
    {
      info.used = false;
      ++it;
    }
  }
  if (!_destroy_blur_imgs.empty())
    g_renderer.add_frame_render_complete_func([imgs = std::move(_destroy_blur_imgs)]
      { for (auto img : imgs) g_img_mgr.destroy(img); });
  update_image_uploads();

  // Visit each request once so a slow read or retained extent never stops its peers.
  for (auto it = _pending_decodes.begin(); it != _pending_decodes.end();)
  {
    if (advance_request(*it))
    {
      _pending_by_path.erase(it->path);
      it = _pending_decodes.erase(it);
    }
    else ++it;
  }
}

void ImageManager::update_image_uploads() noexcept
{
  if (_pending_uploads.empty()) return;
  auto const completed_fence = g_copy_engine.fence_completed_value();

  for (auto it = _pending_uploads.begin(); it != _pending_uploads.end();)
  {
    auto& upload = *it;
    if (upload.next_row != upload.extent.y || upload.copy_fence > completed_fence)
    {
      ++it;
      continue;
    }
    if (_pool[upload.image].mipmap_descs().empty())
    {
      publish_image_upload(upload);
      ui::request_animation_frame();
      it = _pending_uploads.erase(it);
      continue;
    }
    if (!upload.mipmaps_queued)
    {
      g_comp_engine.add_generate_mipmap_image(upload.image);
      // Descriptors are released by a frame callback after this update's
      // publication pass. Run another pass when that frame retires.
      g_renderer.add_frame_render_complete_func(ui::request_animation_frame);
      upload.mipmaps_queued = true;
    }
    ++it;
  }

  auto budget             = Image_Upload_Bytes_Per_Update;
  auto turns_without_copy = _pending_uploads.size();
  auto turn_budget  = turns_without_copy == 1 ? budget : Image_Upload_Bytes_Per_Turn;
  while (budget && turns_without_copy)
  {
    auto& upload = _pending_uploads.front();
    if (upload.next_row == upload.extent.y || upload.copy_fence > completed_fence)
      --turns_without_copy;
    else
    {
      auto const row_pitch    = upload.extent.x * 4;
      auto const padded_pitch = align(row_pitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
      auto const placement    = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
      auto const turn_bytes   = std::min(budget, turn_budget) / placement * placement;
      auto const rows         = static_cast<uint>(std::min<std::size_t>(upload.extent.y - upload.next_row, turn_bytes / padded_pitch));
      // Give this image the first turn next update if the remaining budget can't fit a row.
      if (!rows) break;

      auto const pixels = upload.pixels.get() + static_cast<std::size_t>(upload.next_row) * row_pitch;
      g_copy_engine.copy(std::vector{ BitmapCopyInfo{ { pixels, upload.extent.x, rows, row_pitch }, { 0, upload.next_row } } }, upload.image);
      upload.next_row   += rows;
      upload.copy_queued = true;
      budget            -= align(padded_pitch * rows, placement);
      turns_without_copy = _pending_uploads.size();
    }
    _pending_uploads.splice(_pending_uploads.end(), _pending_uploads, _pending_uploads.begin());
  }
}

void ImageManager::publish_image_upload(PendingUpload const& upload) noexcept
{
  if (auto it = _loaded_images.find(upload.path); it != _loaded_images.end())
  {
    auto old = std::exchange(it->second, upload.image);
    g_renderer.add_frame_render_complete_func([this, old] { destroy(old); });
  }
  else
    _loaded_images.emplace(upload.path, upload.image);
  _image_infos.at(upload.path) = { upload.extent, upload.use_mipmap };
}

void ImageManager::image_copy_submitted(uint64 fence) noexcept
{
  auto submitted = false;
  for (auto& upload : _pending_uploads)
  {
    if (!upload.copy_queued) continue;
    submitted          = true;
    upload.copy_queued = false;
    upload.copy_fence  = fence;
    // The final chunk now lives in GPU staging memory.
    if (upload.next_row == upload.extent.y)
    {
      auto const bytes = pixel_bytes(upload.extent.x, upload.extent.y);
      if (bytes >= Image_Upload_Bytes_Per_Update)
      {
        // Freeing a large allocation can take several milliseconds. A queued
        // decode may be waiting for this memory even after the copy fence fires.
        g_thread_pool.submit([this, pixels = std::move(upload.pixels), bytes] mutable
        {
          pixels.reset();
          _pending_pixel_bytes -= bytes;
          wake_main_thread();
        });
      }
      else
      {
        upload.pixels.reset();
        _pending_pixel_bytes -= bytes;
      }
    }
  }
  if (submitted) g_copy_engine.set_event_on_completion(fence, g_main_thread.event());
}

auto ImageManager::blur(ImageHandle handle, float2 ext, float sigma, uint cnt) noexcept -> ImageHandle
{
  auto const& src   = g_img_mgr[handle];
  auto const  fmt   = src.format();
  auto const  types = ImageType::srv | ImageType::uav | ImageType::rtv;

  auto extent = uint2
  {
    std::max(1u, static_cast<uint>(std::ceil(ext.x))),
    std::max(1u, static_cast<uint>(std::ceil(ext.y))),
  };

  auto should_blur = false;
  if (!_blur_imgs.contains(handle))
  {
    _blur_imgs[handle] =
    {
      .image  = create(extent.x, extent.y, fmt, types),
      .extent = extent,
      .sigma  = sigma,
      .cnt    = cnt,
      .used   = true,
    };
    should_blur = true;
  }

  auto& info = _blur_imgs[handle];
  info.used = true;
  auto& blur_img = g_img_mgr[info.image];
  if (blur_img.width() < extent.x || blur_img.height() < extent.y)
  {
    auto old_img = info.image;
    info.image = create(extent.x, extent.y, fmt, types);
    _destroy_blur_imgs.emplace_back(old_img);
    should_blur = true;
  }

  if (info.extent != extent || info.sigma != sigma || info.cnt != cnt)
    should_blur = true;

  if (should_blur)
  {
    auto tmp_img_h = find_tmp_image(extent.x, extent.y, fmt, types);
    info.extent = extent;
    info.sigma  = sigma;
    info.cnt    = cnt;
    g_comp_engine.blur(handle, info.image, tmp_img_h, ext, sigma, cnt);
  }

  return info.image;
}

auto ImageManager::find_tmp_image(uint width, uint height, ImageFormat fmt, Flag<ImageType> types) noexcept -> ImageHandle
{
  // have idle tmp images, find a suitable one
  if (auto it = std::ranges::find_if(_tmp_imgs, [&](auto const& pair)
      {
        if (pair.second) return false;
        auto const& tmp_img = g_img_mgr[pair.first];
        return tmp_img.width() >= width && tmp_img.height() >= height && tmp_img.format() == fmt && tmp_img.types() == types;
      }); it != _tmp_imgs.end())
  {
    // find sutiable tmp image, use it
    it->second = true;
    return it->first;
  }

  // reuse any idle tmp image by recreating it with the requested format/type
  if (auto it = std::ranges::find_if(_tmp_imgs, [&](auto const& pair) { return !pair.second; });
      it != _tmp_imgs.end())
  {
    it->second = true;
    g_img_mgr[it->first].init(width, height, fmt, types);
    return it->first;
  }

  // otherwise, create a new one
  auto handle = create(width, height, fmt, types);
  _tmp_imgs.emplace(handle, true);
  return handle;
}

void ImageManager::tmp_img_used_finish(ImageHandle handle) noexcept
{
  assert(_tmp_imgs.contains(handle));
  auto& is_used = _tmp_imgs[handle];
  assert(is_used);
  is_used = false;
}

}
