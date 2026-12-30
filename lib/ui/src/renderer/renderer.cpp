module;

#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <ranges>
#include <utility>

module tk.renderer;

import :core;
import :engine.compute_engine;
import :engine.graphics_engine;
import :engine.copy_engine;
import :descriptor_heap_manager;
import :line_coverage_atlas;
import :pipeline_system;
import :context;
import :frame_data;
import tk.ui.context;
import tk.ui.window_config;
import tk.async;
import tk.clock;
import tk.error_handling;
import tk.flag;
import tk.renderer.shader_type;
import tk.window;

using namespace tk::window;

namespace tk::renderer {

namespace {

constexpr auto Default_Image_Init_Width  = 512;
constexpr auto Default_Image_Init_Height = 512;
constexpr auto Cancel_Vsync_Duration     = 200ms;

}

void Renderer::init() noexcept
{
  g_core.init();
  g_pipe_sys.init();
  g_desc_heap_mgr.init();
  g_graphics_engine.init();
  g_comp_engine.init();
  g_copy_engine.init(); 

  init_images();
}

void Renderer::init_images() noexcept
{
  _discard_image   = g_img_mgr.create(Default_Image_Init_Width, Default_Image_Init_Height, ImageFormat::r8_unorm,                ImageType::rtv | ImageType::srv);
  _composite_image = g_img_mgr.create(Default_Image_Init_Width, Default_Image_Init_Height, RenderResource::Render_Target_Format, ImageType::rtv | ImageType::srv);
  g_line_coverage_atlas.init();
}

void Renderer::destroy_images() noexcept
{
  g_line_coverage_atlas.destroy();
  g_img_mgr.destroy(_discard_image);
  g_img_mgr.destroy(_composite_image);
}

void Renderer::render() noexcept
{
  message_process();
  process_render();
}

void Renderer::wait_idle() noexcept
{
  g_graphics_engine.wait_idle();
  g_copy_engine.wait_idle();
  g_comp_engine.wait_idle();
}

void Renderer::destroy() noexcept
{
  push_tmp_frame_render_complete_funcs();
  while (!_frame_render_complete_funcs.empty())
    message_process();

  destroy_images();

  // destroy render resources
  for (auto& res : _res | std::views::values) res.destroy();

  g_img_mgr.destroy();

  g_graphics_engine.destroy();
  g_comp_engine.destroy();
  g_copy_engine.destroy();
}

void Renderer::create_window_resource(HWND handle, uint width, uint height) noexcept
{
  err_if(_res.contains(handle), "failed to create window render resource, it's already exist");
  auto res = RenderResource{};
  res.init(handle, width, height);
  _res.emplace(handle, std::move(res));
}

void Renderer::destroy_window_resource(HWND handle, HWND blur_handle) noexcept
{
  err_if(!_res.contains(handle), "failed to destroy window render resource, it's unexist");
  add_frame_render_complete_func([handle = handle, blur_handle = blur_handle, res = std::move(_res[handle])] mutable
  {
    res.destroy();
    g_wnd_mgr.destroy_window(handle, blur_handle);
  });
  _res.erase(handle);
  _show_blur_wnds.erase(handle);
  _destroied_windows.emplace(handle);
}

void Renderer::resize_window_resource(HWND handle, uint width, uint height) noexcept
{
  err_if(!_res.contains(handle), "failed to destroy window render resource, it's unexist");
  _res[handle].resize(width, height);
}

void Renderer::add_frame_render_complete_func(std::move_only_function<void()>&& func) noexcept
{
  _tmp_frame_render_complete_funcs.emplace_back(std::move(func));
}

void Renderer::message_process() noexcept
{
  for (auto it = _frame_render_complete_funcs.begin(); it != _frame_render_complete_funcs.end();)
    (*it)() ? it = _frame_render_complete_funcs.erase(it) : ++it;
}

void Renderer::preprocess_render() noexcept
{
  g_sub_tracker.reset();
  g_copy_engine.update();
  g_comp_engine.update();

  if (_blur_host_window)
  {
    DwmFlush();
    g_wnd_mgr.resize_blur_window(_blur_host_window, _blur_window_rect);
    clear_blur_resize_data();
  }
}

void Renderer::process_render() noexcept
{  
  preprocess_render();
  _can_idle = !_render_infos.empty() && _destroied_windows.empty();
  if (_measure_frame_waits) _frame_wait_times = {};

  // Only windows that need a new frame should participate in pacing.
  auto can_retain = [&](RenderInfo const& info)
  {
    return info.redraw_mode != ui::RedrawMode::always && info.frame_data && !_need_vsync && !_show_blur_wnds.contains(info.handle);
  };
  std::erase_if(_render_infos, [&](RenderInfo const& info)
  {
    if (_destroied_windows.contains(info.handle)) return true;
    if (!can_retain(info)) return false;
    g_sub_tracker.enable_content_revisions();
    return _res[info.handle].can_skip_frame(*info.frame_data);
  });
  if (!_render_infos.empty()) _can_idle = false;

  // Wait for any swap chain, then probe the others without blocking. Bound
  // the wait so a stalled group cannot prevent message processing.
  auto const count = _render_infos.size();
  auto       ready = count;
  if (count > 1 && count <= MAXIMUM_WAIT_OBJECTS && !_need_vsync)
  {
    auto const start = _measure_frame_waits ? Clock::now() : TimePoint{};
    std::array<HANDLE, MAXIMUM_WAIT_OBJECTS> handles;
    for (size_t i = 0; i < count; ++i)
      handles[i] = _res[_render_infos[i].handle].frame_latency_handle();
    auto const result = WaitForMultipleObjects(static_cast<DWORD>(count), handles.data(), FALSE, 1);
    err_if(result == WAIT_FAILED, "failed to wait for swapchains");
    if (result != WAIT_TIMEOUT) ready = result - WAIT_OBJECT_0;
    if (_measure_frame_waits)
      _frame_wait_times.acquire += Microseconds{ Clock::elapsed<Microseconds, Microseconds::rep>(start) };
  }

  for (size_t i = 0; i < count; ++i)
  {
    auto const& [handle, data, blur_host_window, blur_window_rect, redraw_mode] = _render_infos[i];
    auto&      res           = _res[handle];
    auto const wait          = count == 1 || _need_vsync || !data || blur_host_window;
    auto const acquire_start = _measure_frame_waits ? Clock::now() : TimePoint{};
    // The group wait already consumed the winning swap-chain slot.
    auto const acquired = i == ready || res.acquire_frame(wait);
    if (i == ready) res.wait_for_frame_completion();
    if (_measure_frame_waits)
      _frame_wait_times.acquire += Microseconds{ Clock::elapsed<Microseconds, Microseconds::rep>(acquire_start) };
    if (!acquired) continue;
    _render_windows.emplace_back(handle);
    res.render_begin();
    render(res, data);
    res.render_end();
    if (can_retain(_render_infos[i]))
      res.remember_frame(*data, redraw_mode == ui::RedrawMode::adaptive);
    else
      res.forget_frame();

    if (blur_host_window)
    {
      _blur_host_window = blur_host_window;
      _blur_window_rect = blur_window_rect;
    }
  }
  _render_infos.clear();

  // present windows
  auto const present_start = _measure_frame_waits ? Clock::now() : TimePoint{};
  if (_render_windows.size() == 1)
    _res[_render_windows.back()].present(_need_vsync);
  else if (_render_windows.size() > 1)
  {
    for (auto handle : _render_windows | std::views::take(_render_windows.size() - 1))
      _res[handle].present(false);
    _res[_render_windows.back()].present(_need_vsync);
  }
  if (_measure_frame_waits && !_render_windows.empty())
    _frame_wait_times.present = Microseconds{ Clock::elapsed<Microseconds, Microseconds::rep>(present_start) };
  // HACK: on some monitor, non-vsync maybe lead window flicker on resize beg and end.
  // use duration to promise vsync avoid this case.
  if (_need_vsync)
  {
    _vsync_dur += ui::g_ctx.delta_time();
    if (_vsync_dur > Cancel_Vsync_Duration)
      _need_vsync = false;
  }

  // Wait for composition after the first present without blocking the next frame.
  if (!_show_blur_wnds.empty())
  {
    auto presented = std::vector<std::pair<HWND, HWND>>{};
    for (auto handle : _render_windows)
      if (auto pending = _show_blur_wnds.extract(handle))
        presented.emplace_back(handle, pending.mapped());

    if (!presented.empty())
    {
      auto flush = g_thread_pool.run([] { DwmFlush(); });
      _frame_render_complete_funcs.emplace_back([this, presented = std::move(presented), flush = std::move(flush)]
      {
        if (!flush.is_completed()) return false;
        for (auto [host, backdrop] : presented)
          if (_res.contains(host))
            g_wnd_mgr.get_window(host)->show_blur_window(backdrop);
        return true;
      });
    }
  }

  postprocess_render();
}

void Renderer::render(RenderResource& res, ui::FrameData const* frame_data) noexcept
{
  if (!frame_data) return;

  assert(frame_data->check());

  auto cmd = g_graphics_engine.cmd();

  for (auto image : frame_data->sampled_images())
    cmd->use(image, GPUResourceAccess::read);

  g_ctx.set_cmd(cmd);

  res.current_frame().buffer.clear().upload(cmd, frame_data);

  auto& rt_img = g_img_mgr[res.render_target()];

  auto constants = Constants{};

  auto clear_resize_render_target = [this, cmd](ImageHandle& handle, Rect rect)
  {
    if (rect.empty()) return;

    auto& img = g_img_mgr[handle];
    auto required_width  = static_cast<uint>(std::ceil(rect.width()));
    auto required_height = static_cast<uint>(std::ceil(rect.height()));
    if (required_width > img.width() || required_height > img.height())
    {
      auto width  = std::max(required_width,  img.width());
      auto height = std::max(required_height, img.height());
      add_frame_render_complete_func([handle] { g_img_mgr.destroy(handle); });
      handle = g_img_mgr.create(width, height, img);
    }
    cmd->clear_render_target(handle);;
  };

  auto graphics_draw = [&](ui::RenderCmd const& cmd, PipelineType type, ImageHandle rt, ImageHandle ds, Rect scissor, std::vector<PipelineDescriptorInfo> const& descs = {})
  {
    if (scissor.empty()) return;

    auto& rt_img = g_img_mgr[rt];
    constants.render_target_extent = rt_img.extent();
    g_ctx.graphics_draw(GraphicsDrawInfo
    {
      .pipe_info = GraphicsPipeSetInfo
      {
        .type           = type,
        .viewport       = rt_img.rect(),
        .scissor        = scissor,
        .constants_name = "constants",
        .constants      = constants,
        .descs          = descs,
      },
      .render_target = rt,
      .depth_stencil = ds,
      .idx_beg       = cmd.idx_beg,
      .idx_cnt       = cmd.idx_size,
    });
  };

  Rect discard_mask_rc, discard_composite_rc;

  auto rt = res.render_target();
  auto ds = res.depth_stencil();

  for (auto const& render_cmd : frame_data->render_cmds())
  {
    using Type = ui::RenderCmdType;
    switch (render_cmd.type)
    {
    case Type::ui:
      constants.window_pos       = frame_data->window_pos();
      constants.composite_offset = {};
      graphics_draw(render_cmd, PipelineType::ui, rt, {}, render_cmd.rect,
      {
        { "images", g_desc_heap_mgr.first_gpu_handle(DescriptorHeapType::cbv_srv_uav) },
      });
      break;

    case Type::clear_discard_image:
      discard_mask_rc = render_cmd.rect;
      clear_resize_render_target(_discard_image, discard_mask_rc);
      break;

    case Type::clear_composite_image:
      discard_composite_rc = render_cmd.rect;
      clear_resize_render_target(_composite_image, discard_composite_rc);
      break;

    case Type::discard_write:
      constants.mask_offset = -discard_mask_rc.pos();
      graphics_draw(render_cmd, PipelineType::mask_write_max, _discard_image, {}, { 0, 0, discard_mask_rc.extent() });
      break;

    case Type::discard_draw_ui_composite:
      constants.window_pos       = {};
      constants.composite_offset = -discard_composite_rc.pos();
      graphics_draw(render_cmd, PipelineType::ui, _composite_image, {}, { 0, 0, discard_composite_rc.extent() },
      {
        { "images", g_desc_heap_mgr.first_gpu_handle(DescriptorHeapType::cbv_srv_uav) },
      });
      break;

    case Type::discard_composite:
    {
      auto& discard_img   = g_img_mgr[_discard_image];
      auto& composite_img = g_img_mgr[_composite_image];

      constants.window_pos       = frame_data->window_pos();
      constants.mask_offset      = -discard_mask_rc.pos();
      constants.mask_extent      = discard_img.extent();
      constants.composite_offset = -discard_composite_rc.pos();
      constants.composite_extent = composite_img.extent();

      cmd->transform({
        { _discard_image,   ImageState::pixel },
        { _composite_image, ImageState::pixel },
      });

      graphics_draw(render_cmd, PipelineType::discard_draw, rt, {}, render_cmd.rect,
      {
        { "mask_image",      discard_img.srv().gpu_handle()   },
        { "composite_image", composite_img.srv().gpu_handle() },
      });
    }
    break;
    }
  }

  auto const& window_shadow_info = frame_data->window_shadow_info();
  if (window_shadow_info)
  {
    g_ctx.set_render_target(rt, {});
    g_ctx.graphics_pipe_set(GraphicsPipeSetInfo
    {
      .type           = PipelineType::window_shadow,
      .viewport       = rt_img.rect(),
      .scissor        = window_shadow_info->scissor_rect,
      .constants_name = "constants",
      .constants      = Constants
      {
        .render_target_extent = rt_img.extent(),
        .window_extent        = window_shadow_info->window_extent,
        .window_pos           = frame_data->window_pos(),
        .shadow_thickness     = window_shadow_info->shadow_thickness,
        .shadow_radius        = window_shadow_info->radius,
        .shadow_color         = window_shadow_info->color,
        .shadow_softness      = window_shadow_info->softness,
        .wireframe_color      = window_shadow_info->wireframe_color ? window_shadow_info->wireframe_color.value() : float4{},
        .draw_wireframe       = window_shadow_info->wireframe_color.has_value(),
      }
    });
    g_ctx.draw(2);
  }
}

void Renderer::postprocess_render() noexcept
{
  _destroied_windows.clear();
  _render_windows.clear();
  push_tmp_frame_render_complete_funcs();
}

void Renderer::push_tmp_frame_render_complete_funcs() noexcept
{
  if (_tmp_frame_render_complete_funcs.empty()) return;

  auto last_fence_values = std::vector<std::pair<Engine&, uint64>>
  {
    { g_graphics_engine, g_graphics_engine.signal() },
    { g_copy_engine,     g_copy_engine.signal()     },
    { g_comp_engine,     g_comp_engine.signal()     },
  };

  _frame_render_complete_funcs.emplace_back([funcs = std::move(_tmp_frame_render_complete_funcs), last_fence_values = std::move(last_fence_values)]() mutable
  {
    for (auto [engine, last_fence_value] : last_fence_values)
    {
      auto fence_value = engine.fence_completed_value();
      if (fence_value == UINT64_MAX)
      {
        auto reason = g_core.device()->GetDeviceRemovedReason();
        err_if(true, "failed to get fence value because device is removed: 0x{:08x}", static_cast<uint>(reason));
      }
      if (fence_value < last_fence_value) return false;
    }
    for (auto& func : funcs) func();
    return true;
  });
}

// void copy(
//   Command const*   cmd,
//   ImageHandle      src,
//   LONG             left,
//   LONG             top,
//   LONG             right,
//   LONG             bottom,
//   ID3D12Resource*  readback_buffer,
//   uint sub) noexcept
// {
//   auto& img = g_img_mgr[src];

//   img.transform(cmd, ImageState::copy_src);
//   auto src_loc    = CD3DX12_TEXTURE_COPY_LOCATION{ img.handle(), sub };
//   auto region_box = CD3DX12_BOX{ left, top, right, bottom };

//   auto footprint = D3D12_PLACED_SUBRESOURCE_FOOTPRINT{};
//   footprint.Footprint.Width    = right - left;
//   footprint.Footprint.Height   = bottom - top;
//   footprint.Footprint.Depth    = 1;
//   footprint.Footprint.RowPitch = align(img.per_pixel_size() * footprint.Footprint.Width, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
//   footprint.Footprint.Format   = static_cast<DXGI_FORMAT>(img.format());
//   auto dst_loc = CD3DX12_TEXTURE_COPY_LOCATION{ readback_buffer, footprint };

//   cmd->get()->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, &region_box);
// }

// auto Renderer::readback(Command const* cmd, ImageHandle img_h, uint sub) noexcept -> ReadbackResult
// {
//   auto& img = g_img_mgr[img_h];
//   err_if(img.per_pixel_size() != 4, "readback only support rgba image now");

//   auto rect = img.rect();
//   rect.right  = static_cast<uint>(rect.right)  >> sub;
//   rect.bottom = static_cast<uint>(rect.bottom) >> sub;
//   auto left = std::max(rect.left, 0.f);
//   auto top  = std::max(rect.top, 0.f);

//   // create bitmap view
//   auto view = Bitmap{};
//   view.x      = left;
//   view.y      = top;
//   view.width  = rect.right  - view.x;
//   view.height = rect.bottom - view.y;

//   // create readback buffer
//   auto readback_buffer = ComPtr<ID3D12Resource>{};
//   auto heap_properties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
//   view.row_pitch       = align(view.width * img.per_pixel_size(), D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
//   auto heap_desc       = CD3DX12_RESOURCE_DESC::Buffer(align(view.row_pitch * view.height, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT));
//   err_if(g_core.device()->CreateCommittedResource(&heap_properties, D3D12_HEAP_FLAG_NONE, &heap_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback_buffer)),
//           "failed to create readback buffer");

//   // get pointer of readback buffer
//   auto range = D3D12_RANGE{ 0, heap_desc.Width };
//   err_if(readback_buffer->Map(0, &range, reinterpret_cast<void**>(&view.data)), "failed to map readback buffer to pointer");

//   // copy data from gpu to cpu
//   copy(cmd, img_h, view.x, view.y, rect.right, rect.bottom, readback_buffer.Get(), sub);

//   return ReadbackResult{ readback_buffer, view };
// }

}
