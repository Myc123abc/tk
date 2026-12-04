module;

#include <dxgi1_6.h>

#include <deque>
#include <expected>
#include <list>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

export module tk.renderer:image_manager;

import :image;
import tk.async;
import tk.file_system;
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
  void image_copy_submitted(uint64 fence) noexcept;

  auto blur(ImageHandle handle, float2 ext, float sigma, uint cnt) noexcept -> ImageHandle;
  void tmp_img_used_finish(ImageHandle handle) noexcept;

private:
  struct DecodeRequest
  {
    std::string path;
    uint        width{}, height{};
    bool        require_mipmaps{};
    std::size_t reserved_bytes{};
    File*       file{};
  };

  auto try_start_decode(DecodeRequest& request, bool can_start) noexcept -> std::expected<bool, ui::ImageLoadErrorType>;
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
    ImagePixels data;
    int         w{}, h{};
    std::string err_msg;
    bool        use_mipmap{};
    std::size_t reserved_bytes{};
    File*       failed_file{};
  };
  struct DecodeFailure
  {
    std::string message;
    File*       file{};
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

  std::unordered_map<std::string, Task<LoadResult>> _load_tasks;
  std::unordered_map<std::string, ImageHandle>      _loaded_images;
  std::unordered_map<std::string, ImageInfo>        _image_infos;
  std::unordered_map<std::string, DecodeFailure>    _decoded_failed_images;
  std::deque<DecodeRequest>                         _pending_decodes;
  std::list<PendingUpload>                          _pending_uploads;
  std::size_t                                       _pending_pixel_bytes{};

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
