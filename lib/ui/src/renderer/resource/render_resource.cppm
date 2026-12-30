module;

#include <windows.h>

#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <optional>
#include <vector>

export module tk.renderer:render_resource;

import :image_manager;
import :buffer;
import :config;
import :frame_data;
import tk.renderer.shader_type;

export namespace tk::renderer {

class Command;

class FrameBuffer
{
public:
  void init() noexcept;

  void destroy() noexcept
  {
    g_buf_pool.destroy(_vertices_indices_buffer);
  }

  auto clear() noexcept -> FrameBuffer&
  {
    g_buf_pool[_vertices_indices_buffer].clear();
    return *this;
  }

  void upload(Command const* cmd, ui::FrameData const* data) noexcept;

  auto vertice_indices_buf_handle() const noexcept { return _vertices_indices_buffer; }

private:
  BufferHandle _vertices_indices_buffer;
};

class RenderResource
{
public:
  RenderResource()                                 = default;
  ~RenderResource()                                = default;
  RenderResource(RenderResource const&)            = delete;
  RenderResource(RenderResource&&)                 = default;
  RenderResource& operator=(RenderResource const&) = delete;
  RenderResource& operator=(RenderResource&&)      = delete;

  static constexpr auto Render_Target_Format = ImageFormat::rgba8_unorm;

  void init(HWND handle, uint width, uint height) noexcept;
  void destroy() noexcept;

  void resize(uint width, uint height) noexcept;

  [[nodiscard]] auto acquire_frame(bool wait) noexcept -> bool;
  auto frame_latency_handle() const noexcept { return _swapchain_waitable_obj; }
  void wait_for_frame_completion() noexcept;

  auto can_skip_frame(ui::FrameData const& data) noexcept -> bool;
  void remember_frame(ui::FrameData const& data, bool adaptive) noexcept;
  void forget_frame() noexcept
  {
    _last_frame.reset();
    _changed_frames = 0;
  }

  void render_begin() noexcept;
  void render_end() noexcept;

  void present(bool vsync) const noexcept;

  auto& current_frame() noexcept { return _frames[_frame_index]; }
  auto  render_target() noexcept { return current_frame().image; }
  auto  depth_stencil() noexcept { return _dsv_image;            }

private:
  struct Frame
  {
    ImageHandle                                    image;
    ImageHandle                                    swapchain_image;
    FrameBuffer                                    buffer;
    uint64                                         fence_value{};
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> cmd_alloc;
  };

  struct RenderedFrame
  {
    struct SampledImage
    {
      ImageHandle handle;
      uint64      revision;
    };

    std::vector<Vertex>                 vertices;
    std::vector<uint16>                 indices;
    std::vector<ui::RenderCmd>          commands;
    std::vector<SampledImage>           sampled_images;
    std::optional<ui::WindowShadowInfo> shadow;
    float2                              window_pos{};
    std::optional<size_t>               changing_vertex;
  };

  auto matches_last_frame(ui::FrameData const& data) const noexcept -> bool;

  uint                                        _changed_frames{};
  std::optional<RenderedFrame>                _last_frame;
  std::array<Frame, Frame_Count>              _frames;
  ImageHandle                                 _dsv_image;

  Microsoft::WRL::ComPtr<IDXGISwapChain4>     _swapchain;
  HANDLE                                      _swapchain_waitable_obj;
  Microsoft::WRL::ComPtr<IDCompositionTarget> _comp_target;
  Microsoft::WRL::ComPtr<IDCompositionVisual> _comp_visual;

  uint                                        _frame_index{};
};

}
