module;

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <d3d12.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <expected>
#include <limits>
#include <ranges>
#include <string>
#include <string_view>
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
import tk.ui.image_error;

using namespace tk::ui;

namespace tk::renderer {

namespace {

constexpr auto Image_Upload_Bytes_Per_Update = 4uz * 1024 * 1024;
constexpr auto Pending_Image_Pixel_Budget    = 64uz * 1024 * 1024;

constexpr auto pixel_bytes(uint width, uint height) noexcept -> std::size_t
{
  return static_cast<std::size_t>(width) * height * 4;
}

constexpr auto can_reserve_pixels(std::size_t reserved, std::size_t requested) noexcept -> bool
{
  // Preserve support for oversized images by decoding them alone.
  return !reserved || (reserved < Pending_Image_Pixel_Budget && requested <= Pending_Image_Pixel_Budget - reserved);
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
  _pending_decodes.clear();
  _load_tasks.clear();
  _loaded_images.clear();
  _tmp_imgs.clear();
  _blur_imgs.clear();
  _destroy_blur_imgs.clear();
  _image_infos.clear();
  _decoded_failed_images.clear();
  _image_chunk_queued  = false;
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
  auto filename = std::string{ path };
  if (auto info = _image_infos.find(filename); info != _image_infos.end())
    return info->second.extent;

  int w{}, h{};
  if (!stbi_info(filename.c_str(), &w, &h, nullptr))
  {
    if (!g_file_sys.exists(filename)) return std::unexpected(ImageLoadError::unexist{});
    return std::unexpected(ImageLoadError::decode_failed{ "Could not read image header" });
  }
  if (w <= 0 || h <= 0 ||
      w > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || h > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)
    return std::unexpected(ImageLoadError::decode_failed{ "Unsupported image dimensions" });

  auto const [info, _] = _image_infos.emplace(std::move(filename), ImageInfo{ { static_cast<uint>(w), static_cast<uint>(h) } });
  return info->second.extent;
}

auto ImageManager::try_load(std::string_view path, uint width, uint height, bool require_mipmaps) noexcept -> std::expected<ImageHandle, ImageLoadErrorType>
{
  auto filename = std::string{ path };
  auto loaded   = _loaded_images.find(filename);
  auto info     = _image_infos.find(filename);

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

  if (auto failed = _decoded_failed_images.find(filename); failed != _decoded_failed_images.end())
  {
    if (failed->second.file->is_updated())
      _decoded_failed_images.erase(failed);
    else
      return loaded_image_or_error(ImageLoadError::decode_failed{ failed->second.message });
  }

  if ((info != _image_infos.end() && info->second.uploading) || _load_tasks.contains(filename))
    return loaded_image_or_error(ImageLoadError::loading{});

  if (auto queued = std::ranges::find(_pending_decodes, filename, &DecodeRequest::path);
      queued != _pending_decodes.end())
  {
    queued->require_mipmaps |= require_mipmaps;
    return loaded_image_or_error(ImageLoadError::loading{});
  }

  auto request = DecodeRequest{ std::move(filename), width, height, require_mipmaps };
  auto started = try_start_decode(request, _pending_decodes.empty());
  if (!started) return loaded_image_or_error(std::move(started.error()));
  if (!*started) _pending_decodes.emplace_back(std::move(request));
  return loaded_image_or_error(ImageLoadError::loading{});
}

auto ImageManager::try_start_decode(DecodeRequest& request, bool can_start) noexcept -> std::expected<bool, ImageLoadErrorType>
{
  if (!can_start) return false;
  auto decode_failed = [&](char const* message)
  {
    request.file->release_data();
    auto const [it, _] = _decoded_failed_images.emplace(request.path, DecodeFailure{ message, request.file });
    return std::unexpected(ImageLoadError::decode_failed{ it->second.message });
  };

  if (!request.file)
  {
    auto opened = g_file_sys.open(request.path, true);
    if (!opened)
    {
      if (opened.error().is<FileLoadError::unexist>()) return std::unexpected(ImageLoadError::unexist{});
      return std::unexpected(ImageLoadError::decode_failed{std::move(opened.error().get<FileLoadError::open_failed>().message) });
    }
    request.file = *opened;
    if (request.file->size() > std::numeric_limits<int>::max())
      return decode_failed("Encoded image exceeds the decoder size limit");
    request.file->read();
  }
  if (!request.file->is_complete()) return false;

  auto const* encoded = request.file->data<stbi_uc>();
  auto const  size    = static_cast<int>(request.file->size());
  int w{}, h{};
  if (!size || !stbi_info_from_memory(encoded, size, &w, &h, nullptr) || w <= 0 || h <= 0 ||
      w > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || h > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)
    return decode_failed("Invalid image header or unsupported texture dimensions");
  auto const reserved_bytes = pixel_bytes(w, h);
  request.reserved_bytes = reserved_bytes;
  if (!can_reserve_pixels(_pending_pixel_bytes, reserved_bytes))
    return false;

  _pending_pixel_bytes += reserved_bytes;
  _load_tasks.emplace(request.path, g_thread_pool.run([file = request.file, size, width = request.width, height = request.height,
      require_mipmaps = request.require_mipmaps, reserved_bytes, expected_width = w, expected_height = h]() mutable
  {
    auto fail = [&](char const* message)
    {
      return LoadResult{ .err_msg = message ? message : "Image decode failed", .reserved_bytes = reserved_bytes, .failed_file = file };
    };
    int w{}, h{};
    auto data = ImagePixels{ stbi_load_from_memory(file->data(), size, &w, &h, nullptr, 4) };
    file->release_data();
    if (!data) return fail(stbi_failure_reason());
    if (w != expected_width || h != expected_height)
      return fail("Image dimensions changed during decode");

    auto const use_mipmap = require_mipmaps ||
      (width && height && (width <= static_cast<uint>(w) / 2 || height <= static_cast<uint>(h) / 2));
    return LoadResult{ std::move(data), w, h, {}, use_mipmap, reserved_bytes };
  }));
  return true;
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

  // Collect decoded images before scheduling GPU uploads.
  for (auto it = _load_tasks.begin(); it != _load_tasks.end();)
  {
    if (it->second.is_completed())
    {
      auto path = it->first;
      auto [data, w, h, msg, use_mipmap, reserved_bytes, failed_file] = it->second.take_result();
      it = _load_tasks.erase(it);
      if (!data)
      {
        _pending_pixel_bytes -= reserved_bytes;
        auto res = _decoded_failed_images.emplace(std::move(path), DecodeFailure{ std::move(msg), failed_file });
        assert(res.second);
        continue;
      }
      auto const extent = uint2{ w, h };
      auto& info = _image_infos[path];
      if (!_loaded_images.contains(path)) info.extent = extent;
      info.uploading = true;
      _pending_uploads.emplace_back(std::move(path), std::move(data), extent, use_mipmap);
    }
    else ++it;
  }
  update_image_uploads();

  // Let the oldest blocked request claim the next available budget.
  while (!_pending_decodes.empty())
  {
    auto& request = _pending_decodes.front();
    if (!can_reserve_pixels(_pending_pixel_bytes, request.reserved_bytes)) break;
    auto started = try_start_decode(request, true);
    if (started ? !*started : started.error().is<ImageLoadError::loading>()) break;
    _pending_decodes.pop_front();
  }
}

void ImageManager::update_image_uploads() noexcept
{
  if (_pending_uploads.empty()) return;
  auto& upload = _pending_uploads.front();
  if (upload.copy_fence > g_copy_engine.fence_completed_value()) return;

  if (upload.next_row == upload.extent.y)
  {
    if (!_pool[upload.image].mipmap_descs().empty())
    {
      if (!upload.mipmaps_queued)
      {
        g_comp_engine.add_generate_mipmap_image(upload.image);
        upload.mipmaps_queued = true;
      }
      return;
    }
    if (auto it = _loaded_images.find(upload.path); it != _loaded_images.end())
    {
      auto old = std::exchange(it->second, upload.image);
      g_renderer.add_frame_render_complete_func([this, old] { destroy(old); });
    }
    else
      _loaded_images.emplace(upload.path, upload.image);
    _image_infos.at(upload.path) = { upload.extent, upload.use_mipmap };
    _pending_uploads.pop_front();
    return;
  }

  if (!upload.image)
  {
    upload.image = _pool.alloc();
    _pool[upload.image].init(upload.extent.x, upload.extent.y, ImageFormat::rgba8_unorm, ImageType::srv, upload.use_mipmap);
  }
  auto const row_pitch = upload.extent.x * 4;
  auto const padded_pitch = align(row_pitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
  auto const rows = static_cast<uint>(std::min<std::size_t>(upload.extent.y - upload.next_row,
    std::max(1uz, Image_Upload_Bytes_Per_Update / padded_pitch)));
  auto const pixels = upload.pixels.get() + static_cast<std::size_t>(upload.next_row) * row_pitch;
  g_copy_engine.copy(std::vector{ BitmapCopyInfo{ { pixels, upload.extent.x, rows, row_pitch }, { 0, upload.next_row } } }, upload.image);
  upload.next_row += rows;
  _image_chunk_queued = true;
}

void ImageManager::image_copy_submitted(uint64 fence) noexcept
{
  if (!_image_chunk_queued) return;
  auto& upload = _pending_uploads.front();
  upload.copy_fence = fence;
  // The final chunk now lives in GPU staging memory.
  if (upload.next_row == upload.extent.y)
  {
    upload.pixels.reset();
    _pending_pixel_bytes -= pixel_bytes(upload.extent.x, upload.extent.y);
  }
  _image_chunk_queued = false;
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
