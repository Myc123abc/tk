module;

#include <d3d12.h>
#include <directx/d3dx12.h>

#include <stb_image.h>

#include <algorithm>
#include <cassert>
#include <utility>
#include <vector>

module tk.renderer;

import :engine.copy_engine;
import :image;
import tk.align;
import tk.ui.text.engine;

namespace tk::renderer {

using namespace ui;

////////////////////////////////////////////////////////////////////////////////
///                             Upload Buffer
////////////////////////////////////////////////////////////////////////////////

void UploadBuffer::init() noexcept
{
  assert(!_buf);
  // The startup atlas uses this slot first. Reserve one full image batch
  // here so the first large upload doesn't have to grow the buffer.
  _buf = g_buf_pool.create(Image_Upload_Bytes_Per_Update, false);
}

void UploadBuffer::destroy() noexcept
{
  if (_buf) g_buf_pool.destroy(_buf);
}

void UploadBuffer::trim() noexcept
{
  constexpr auto Max_Retained_Capacity = 8u * 1024 * 1024;
  if (_buf && g_buf_pool[_buf].capacity() > Max_Retained_Capacity)
    g_buf_pool.destroy(_buf);
}

void UploadBuffer::upload(Command* cmd) noexcept
{
  if (_infos.empty()) return;

  auto size = 0u;
  for (auto const& info : _infos)
  {
    info.data.visit(
      [&](Bitmap const&)
      {
        size += align(GetRequiredIntermediateSize(g_img_mgr[info.image].handle(), 0, 1), D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
      },
      [&](MultiBitmapCopy const& cpys)
      {
        for (auto const& cpy : cpys.infos)
        {
          auto row_pitch = align(cpy.bitmap_view.row_pitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
          size += align(row_pitch * cpy.bitmap_view.height, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        }
      }
    );
  }

  // initialize buffer
  if (!_buf) _buf = g_buf_pool.create(std::max(size, static_cast<uint>(Buffer_Init_Size)), false);
  auto& buf = g_buf_pool[_buf];
  if (buf.capacity() < size)
    buf.init(size, false);

  // copy bitmap data to image by upload buffer
  for (auto i = 0; i < _infos.size(); ++i)
  {
    auto& info = _infos[i];
    info.data.visit(
      [&](Bitmap& bitmap)
      {
        cmd->copy(_buf, info.image, bitmap);
        if (bitmap.can_free) stbi_image_free(bitmap.data);
      },
      [&](MultiBitmapCopy const& cpys)
      {
        cmd->copy(_buf, info.image, cpys.infos);
      }
    );
  }

  _infos.clear();
  buf.clear();
}

////////////////////////////////////////////////////////////////////////////////
///                             Copy Engine
////////////////////////////////////////////////////////////////////////////////

void CopyEngine::update() noexcept
{
  for (auto& slot : _slots)
    if (_slots.is_idle(slot)) slot.data.trim();

  auto slot = _slots.slot();
  if (!slot || slot->data.empty()) return;
  slot->data.upload(Engine::cmd());
  g_img_mgr.image_copy_submitted(_slots.submit_slot());

  // The CPU glyph data has been copied into the staging buffer.
  g_text_engine.clear_pending_copy_glyphs();
}

}
