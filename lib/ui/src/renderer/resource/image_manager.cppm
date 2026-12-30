module;

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <atomic>
#include <chrono>
#include <expected>
#include <list>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

export module tk.renderer:image_manager;

import :image;
import tk.async;
import tk.clock;
import tk.file_system;
import tk.hash;
import tk.object_pool;
import tk.renderer.image_handle;
import tk.ui.image_error;
import tk.singleton;

export namespace tk::renderer {

using ImagePoolType = ObjectPool<Image, Image_Pool_Init_Capacity, ImageHandleTag>;

class ImageManager : public Singleton<ImageManager>
{
public:
  auto create(uint width , uint height, ImageFormat format, Flag<ImageType> types, bool use_mipmap = false) noexcept -> ImageHandle;

  auto create(IDXGISwapChain1* swapchain, uint index) noexcept
  {
    auto handle = _pool.alloc();
    _pool[handle].init(swapchain, index);
    return handle;
  }

  auto create(float width, float height, Image const& src) noexcept
  {
    auto handle = _pool.alloc();
    _pool[handle].init(width, height, src);
    return handle;
  }

  auto destroy(ImageHandle handle) noexcept
  {
    _pool[handle].destroy();
    _pool.free(handle);
  }

  void destroy() noexcept;

  auto& operator[](ImageHandle handle) noexcept { return _pool[handle]; }
  auto get(ImageHandle handle) noexcept { return _pool.get(handle); }

  auto extent(std::string_view path) noexcept -> std::expected<float2, ui::ImageLoadErrorType>;
  auto try_load(std::string_view path, uint w, uint h, bool require_mipmaps = false) noexcept -> std::expected<ImageHandle, ui::ImageLoadErrorType>;
  void update() noexcept;
  auto has_pending_loads() const noexcept
  {
    return !_load_tasks.empty() || !_pending_decodes.empty() || !_pending_uploads.empty();
  }
  void image_copy_submitted(uint64 fence) noexcept;

  auto blur(ImageHandle handle, float2 ext, float sigma, uint cnt) noexcept -> ImageHandle;
  void tmp_img_used_finish(ImageHandle handle) noexcept;

private:
  struct DecodeRequest
  {
    std::string                 path;
    uint                        width{}, height{};
    bool                        require_mipmaps{};
    bool                        extent_only{};
    File*                       file{};
    uint2                       extent{};
    std::optional<FileLoadTask> file_load_task;
  };

  auto queue_request(std::string_view path, uint width, uint height, bool require_mipmaps, bool extent_only) noexcept -> ui::ImageLoadErrorType;
  auto advance_request(DecodeRequest& request) noexcept -> bool;
  auto try_start_decode(DecodeRequest& request) noexcept -> bool;
  void update_image_uploads() noexcept;
  auto find_tmp_image(uint width, uint height, ImageFormat fmt, Flag<ImageType> types) noexcept -> ImageHandle;

private:
  ImagePoolType _pool;

  struct FreeImagePixels
  {
    void operator()(uint8* data) const noexcept;
  };
  using ImagePixels = std::unique_ptr<uint8, FreeImagePixels>;

  struct LoadResult
  {
    ImagePixels                            data;
    Microsoft::WRL::ComPtr<ID3D12Resource> texture;
    uint2                                  extent{};
    bool                                   use_mipmap{};
    std::size_t                            reserved_bytes{};
    File*                                  failed_file{};
    std::string                            err_msg;
  };
  struct LoadFailure
  {
    static constexpr auto Check_Interval = Seconds{ 1 };

    ui::ImageLoadErrorType error;
    File*                  file{};
    TimePoint              next_check = Clock::now() + Check_Interval;

    auto should_retry() noexcept -> bool
    {
      auto const now = Clock::now();
      if (now < next_check) return false;
      next_check = now + Check_Interval;
      // Open failures have no file to check, so retry the open directly.
      return !file || file->is_updated();
    }
  };
  struct ImageInfo
  {
    uint2 extent;
    bool  use_mipmap{};
    bool  uploading{};
  };
  struct PendingUpload
  {
    std::string path;
    ImagePixels pixels;
    uint2       extent;
    bool        use_mipmap{};
    ImageHandle image;
    uint        next_row{};
    uint64      copy_fence{};
    bool        copy_queued{};
    bool        mipmaps_queued{};
  };

  void publish_image_upload(PendingUpload const& upload) noexcept;

  StringMap<Task<LoadResult>>   _load_tasks;
  StringMap<ImageHandle>        _loaded_images;
  StringMap<ImageInfo>          _image_infos;
  StringMap<LoadFailure>        _load_failures;
  std::list<DecodeRequest>      _pending_decodes;
  StringViewMap<DecodeRequest*> _pending_by_path;
  std::list<PendingUpload>      _pending_uploads;
  std::atomic<std::size_t>      _pending_encoded_bytes{};
  std::size_t                   _pending_pixel_bytes{};

  struct BlurImage
  {
    ImageHandle image;
    uint2       extent;
    float       sigma{};
    uint        cnt{};
    bool        used{};
  };

  std::unordered_map<ImageHandle, bool>      _tmp_imgs;
  std::unordered_map<ImageHandle, BlurImage> _blur_imgs;
  std::vector<ImageHandle>                   _destroy_blur_imgs;
};

auto& g_img_mgr = ImageManager::instance();

}
