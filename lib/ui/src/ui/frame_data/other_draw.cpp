module;

#include <cassert>
#include <cmath>
#include <optional>
#include <span>

module tk.renderer;

import :frame_data;
import tk.flag;
import tk.renderer.shader_type;
import tk.ui;
import tk.ui.context;
import tk.ui.frame_data.util;
import tk.ui.text.engine;
import tk.ui.text.handle;

namespace tk::ui {

namespace {

// Crop a horizontal glyph while preserving its atlas sampling.
auto clip_glyph_quad(renderer::Vertex* quad, Rect clip_rect) noexcept -> bool
{
  auto const bounds  = Rect{ quad[0].pos, quad[2].pos };
  auto const clipped = intersect(bounds, clip_rect);
  if (clipped.empty())   return false;
  if (clipped == bounds) return true;

  crop_quad_uv(bounds, clipped, quad[0].uv, quad[1].uv, quad[2].uv, quad[3].uv);
  quad[0].pos = clipped.left_top();
  quad[1].pos = { clipped.right, clipped.top };
  quad[2].pos = clipped.right_bottom();
  quad[3].pos = { clipped.left, clipped.bottom };
  return true;
}

}

void FrameData::add_scissor_rect(Rect rect) noexcept
{
  auto& cmd = _draw_cmds.emplace_back(DrawCmd::Type::add_scissor_rect);
  cmd.data.add_scissor_rect = { rect };
}

auto FrameData::try_clip_single_image(uint idx) noexcept -> bool
{
  using Type = DrawCmd::Type;
  if (_draw_cmds.size() - idx < 5 ||
      _draw_cmds[idx + 1].type != Type::cull_rect_beg ||
      _draw_cmds[idx + 2].type != Type::add_image ||
      _draw_cmds[idx + 3].type != Type::cull_rect_end ||
      _draw_cmds[idx + 4].type != Type::add_scissor_rect)
    return false;

  // A closing scissor followed by a viewport can produce the same command types.
  if (idx && _draw_cmds[idx - 1].type == Type::cull_rect_end) return false;
  auto const rect = _draw_cmds[idx + 1].data.cull_rect_beg.rect;
  if (rect != _draw_cmds[idx + 4].data.add_scissor_rect.rect) return false;
  if (!_transform_stack.empty() || _build_mode.contains(BuildMode::discard)) return false;

  auto img = _draw_cmds[idx + 2].data.add_image;
  auto const bounds = Rect{ img.p0, img.p2 };
  if (bounds.empty() || img.p1 != float2{ img.p2.x, img.p0.y } || img.p3 != float2{ img.p0.x, img.p2.y } ||
      img.uv1 != float2{ img.uv2.x, img.uv0.y } || img.uv3 != float2{ img.uv0.x, img.uv2.y })
    return false;

  // Scissors include the window offset during resize. Image vertices are window-local.
  auto const clip = rect + -_window_pos;
  auto const clipped = intersect(bounds, clip);
  if (clipped.empty() || should_cull(clipped, 2.f)) return true;
  if (clipped != bounds)
    crop_quad_uv(bounds, clipped, img.uv0, img.uv1, img.uv2, img.uv3);
  _add_image(img.handle, clipped.left_top(), { clipped.right, clipped.top },
             clipped.right_bottom(), { clipped.left, clipped.bottom },
             img.alpha, img.uv0, img.uv1, img.uv2, img.uv3);
  return true;
}

void FrameData::_add_scissor_rect(Rect rect) noexcept
{
  push_render_cmd(RenderCmdType::ui);

  for (auto idx : _render_cmd_rect_idxs)
    _render_cmds[idx].rect = rect;
  _render_cmd_rect_idxs.clear();

  auto const local_rect = rect + -_window_pos;
  for (auto idx : _render_cmd_clip_rect_idxs)
    _render_cmds[idx].rect = intersect(_render_cmds[idx].rect, local_rect);
  _render_cmd_clip_rect_idxs.clear();
}

void FrameData::transform_beg(Matrix const& transform) noexcept
{
  auto& cmd = _draw_cmds.emplace_back(DrawCmd::Type::transform_beg);
  cmd.data.transform_beg = { transform };
}

void FrameData::_transform_beg(Matrix const& transform) noexcept
{
  if (_transform_stack.empty())
    _transform_stack.emplace_back(transform);
  else
    _transform_stack.emplace_back(transform * _transform_stack.back());
}

void FrameData::transform_end() noexcept
{
  _draw_cmds.emplace_back(DrawCmd::Type::transform_end);
}

void FrameData::_transform_end() noexcept
{
  assert(!_transform_stack.empty());
  _transform_stack.pop_back();
}

void FrameData::cull_rect_beg(Rect rect) noexcept
{
  auto& cmd = _draw_cmds.emplace_back(DrawCmd::Type::cull_rect_beg);
  cmd.data.cull_rect_beg = { rect };
}

void FrameData::_cull_rect_beg(Rect rect) noexcept
{
  if (!_cull_rect_stack.empty())
    rect = intersect(rect, _cull_rect_stack.back());
  _cull_rect_stack.emplace_back(rect);
}

void FrameData::cull_rect_end() noexcept
{
  _draw_cmds.emplace_back(DrawCmd::Type::cull_rect_end);
}

void FrameData::_cull_rect_end() noexcept
{
  assert(!_cull_rect_stack.empty());
  _cull_rect_stack.pop_back();
}

void FrameData::transform_vertices(uint vtx_beg) noexcept
{
  if (_transform_stack.empty())
    return;

  auto const& transform = _transform_stack.back();
  for (auto i = vtx_beg; i < _vertex_beg; ++i)
    _vertices[i].pos = transform * _vertices[i].pos;
}

auto FrameData::transform_point(float2 p) const noexcept -> float2
{
  if (_transform_stack.empty())
    return p;
  return _transform_stack.back() * p;
}

auto FrameData::should_cull(std::span<float2 const> points, float padding) const noexcept -> bool
{
  if (_cull_rect_stack.empty() || _build_mode.contains(BuildMode::discard))
    return false;

  auto bounds = Rect{};
  for (auto const point : points)
  {
    auto const transformed = transform_point(point);
    if (!std::isfinite(transformed.x) || !std::isfinite(transformed.y))
      return true;
    bounds.expand(transformed);
  }

  auto const scale = _transform_stack.empty() ? 1.f : _transform_stack.back().scale_bound();
  return should_cull(bounds, std::abs(padding) * scale + 2.f);
}

auto FrameData::should_cull(Rect bounds, float padding) const noexcept -> bool
{
  if (_cull_rect_stack.empty() || _build_mode.contains(BuildMode::discard))
    return false;
  bounds += _window_pos;
  if (!std::isfinite(bounds.left) || !std::isfinite(bounds.top) ||
      !std::isfinite(bounds.right) || !std::isfinite(bounds.bottom))
    return true;

  auto const& clip = _cull_rect_stack.back();
  if (clip.empty()) return true;
  return bounds.right  + padding < clip.left ||
         bounds.bottom + padding < clip.top ||
         bounds.left   - padding > clip.right ||
         bounds.top    - padding > clip.bottom;
}

auto FrameData::uniform_transform_scale() const noexcept -> std::optional<float>
{
  if (_transform_stack.empty())
    return {};
  return _transform_stack.back().uniform_scale();
}

auto FrameData::axis_aligned_uniform_transform_scale() const noexcept -> std::optional<float>
{
  if (_transform_stack.empty())
    return {};
  return _transform_stack.back().axis_aligned_uniform_scale();
}

void FrameData::add_image(ImageHandle handle, float2 p0, float2 p1, float2 p2, float2 p3, uint8 alpha, std::span<float2> uvs) noexcept
{
  assert(uvs.size() == 4);
  auto& cmd = _draw_cmds.emplace_back(DrawCmd::Type::add_image);
  cmd.data.add_image = { handle, p0, p1, p2, p3, alpha, uvs[0], uvs[1], uvs[2], uvs[3] };
}

void FrameData::add_image(ImageHandle handle, float2 left_top, float2 right_bottom, uint8 alpha, std::span<float2> uvs) noexcept
{
  add_image(handle, left_top, { right_bottom.x, left_top.y }, right_bottom, { left_top.x, right_bottom.y }, alpha, uvs);
}

void FrameData::add_image_rounded(ImageHandle handle, float2 left_top, float2 right_bottom, uint8 alpha, std::span<float2> uvs, float rounding, Flag<CornerFlag> flags) noexcept
{
  assert(uvs.size() == 4);
  auto& cmd = _draw_cmds.emplace_back(DrawCmd::Type::add_image_rounded);
  cmd.data.add_image_rounded = { handle, left_top, right_bottom, alpha, uvs[0], uvs[1], uvs[2], uvs[3], rounding, flags };
}

void FrameData::_add_image(ImageHandle handle, float2 p0, float2 p1, float2 p2, float2 p3, uint8 alpha, float2 uv0, float2 uv1, float2 uv2, float2 uv3) noexcept
{
  assert(!_using_discard_shapes && alpha);

  auto& img = renderer::g_img_mgr[handle];

  auto col    = Color{ 1, 1, 1, static_cast<float>(alpha) / 255 }.to_uint();
  auto packed = renderer::vtx_pack(renderer::VtxType::image, img.srv().index());
  auto [vertices, indices] = expand_beg(4, 6);
  vertices[0] = { p0, uv0, col, packed };
  vertices[1] = { p1, uv1, col, packed };
  vertices[2] = { p2, uv2, col, packed };
  vertices[3] = { p3, uv3, col, packed };
  indices[0]  = static_cast<uint16>(_vertex_beg + 0);
  indices[1]  = static_cast<uint16>(_vertex_beg + 1);
  indices[2]  = static_cast<uint16>(_vertex_beg + 2);
  indices[3]  = static_cast<uint16>(_vertex_beg + 0);
  indices[4]  = static_cast<uint16>(_vertex_beg + 2);
  indices[5]  = static_cast<uint16>(_vertex_beg + 3);
  expand_end();

  _sampled_images.emplace(handle);
}

void FrameData::_add_image_rounded(ImageHandle handle, float2 left_top, float2 right_bottom, uint8 alpha, float2 uv0, float2 uv1, float2 uv2, float2 uv3, float rounding, Flag<CornerFlag> flags) noexcept
{
  assert(!_using_discard_shapes && alpha);

  assert(_points.empty());
  path_rect(left_top, right_bottom, rounding, flags);
  auto const pt_cnt = static_cast<uint>(_points.size());
  if (pt_cnt     == 4                                    &&
      _points[0] == left_top                             &&
      _points[1] == float2{ right_bottom.x, left_top.y } &&
      _points[2] == right_bottom                         &&
      _points[3] == float2{ left_top.x, right_bottom.y })
  {
    _points.clear();
    _add_image(handle, left_top, { right_bottom.x, left_top.y }, right_bottom, { left_top.x, right_bottom.y }, alpha, uv0, uv1, uv2, uv3);
    return;
  }

  auto& img = renderer::g_img_mgr[handle];

  auto const aa_width = g_ctx.window()->scale();
  auto const col      = Color{ 1, 1, 1, static_cast<float>(alpha) / 255 }.to_uint();
  auto const aa_col   = Color{ 1, 1, 1, 0.f }.to_uint();
  auto const packed   = renderer::vtx_pack(renderer::VtxType::image, img.srv().index());
  auto [vertices, indices] = expand_beg(pt_cnt * 2, (pt_cnt - 2) * 3 + pt_cnt * 6);

  auto calc_uv = [=] (float2 p) noexcept
  {
    auto const ext = right_bottom - left_top;
    auto const t   = (p - left_top) / ext;
    return float2{
      uv0.x + (uv2.x - uv0.x) * t.x,
      uv0.y + (uv2.y - uv0.y) * t.y,
    };
  };

  auto inner_idx = _vertex_beg;
  auto outer_idx = _vertex_beg + 1;
  for (auto i = 2; i < pt_cnt; ++i)
  {
    indices[0] = static_cast<uint16>(inner_idx);
    indices[1] = static_cast<uint16>(inner_idx + ((i - 1) << 1));
    indices[2] = static_cast<uint16>(inner_idx + (i << 1));
    indices += 3;
  }

  _normals.resize(pt_cnt);
  for (uint i0 = pt_cnt - 1, i1 = 0; i1 < pt_cnt; i0 = i1++)
  {
    auto dp = fast_normalize(_points[i1] - _points[i0]);
    _normals[i0] = { dp.y, -dp.x };
  }

  for (uint i0 = pt_cnt - 1, i1 = 0; i1 < pt_cnt; i0 = i1++)
  {
    auto dmp = fix_normal((_normals[i0] + _normals[i1]) * .5f) * aa_width * .5f;
    auto inner_pos = _points[i1] - dmp;
    auto outer_pos = _points[i1] + dmp;
    vertices[0] = { inner_pos, calc_uv(inner_pos), col,    packed };
    vertices[1] = { outer_pos, calc_uv(outer_pos), aa_col, packed };
    vertices += 2;

    indices[0] = static_cast<uint16>(inner_idx + (i1 << 1));
    indices[1] = static_cast<uint16>(inner_idx + (i0 << 1));
    indices[2] = static_cast<uint16>(outer_idx + (i0 << 1));
    indices[3] = static_cast<uint16>(outer_idx + (i0 << 1));
    indices[4] = static_cast<uint16>(outer_idx + (i1 << 1));
    indices[5] = static_cast<uint16>(inner_idx + (i1 << 1));
    indices += 6;
  }

  expand_end();
  _points.clear();

  _sampled_images.emplace(handle);
}

void FrameData::add_text(TextParseResultHandle handle, float2 pos, float scale, Color inner_color, Color outer_color, float outline_width, bool pos_as_baseline, std::optional<TextFallback> fallback, std::optional<Rect> clip_rect) noexcept
{
  auto& cmd = _draw_cmds.emplace_back(DrawCmd::Type::add_text);
  cmd.data.add_text = { handle, pos, scale, inner_color, outer_color, outline_width, pos_as_baseline, fallback, clip_rect };
}

void FrameData::_add_text(TextParseResultHandle handle, float2 pos, float scale, Color inner_color, Color outer_color, float outline_width, std::optional<Rect> clip_rect) noexcept
{
  auto const& result = g_text_engine.get_parse_result(handle);
  assert(!clip_rect || result.direction == TextDirection::horizontal);
  // Color glyph ink can start outside the font-metric origin.
  pos += result.layout_offset * scale;

  auto const count = result.glyph_info_keys.size();
  if (count == 0) return;

  auto [vertices, indices] = expand_beg(4 * count, 6 * count);
  auto vtx_offset = 0u, idx_offset = 0u;
  auto ascender   = result.direction == TextDirection::vertical ? 0 : result.ascender;
  for (auto i = 0uz; i < count; ++i)
  {
    auto const& info = g_text_engine.get_glyph_info(result.glyph_info_keys[i]);

    auto const atlas = g_text_engine.glyph_atlas(info.glyph_atlas_index);
    auto const descriptor = renderer::g_img_mgr[atlas].srv();
    assert(descriptor.is_valid());

    auto const sideways = TextEngine::is_sideways(result.orientations[i]);
    auto* quad = vertices + vtx_offset;
    info.set_vertices(quad, pos + result.offsets[i] * scale,
      scale, ascender, sideways, descriptor.index(), inner_color, outer_color, outline_width);
    pos += result.advances[i] * scale;
    if (clip_rect && !clip_glyph_quad(quad, *clip_rect))
      continue;
    _sampled_images.emplace(atlas);

    auto vtx_beg = _vertex_beg + vtx_offset;
    indices[idx_offset + 0] = static_cast<uint16>(vtx_beg + 0);
    indices[idx_offset + 1] = static_cast<uint16>(vtx_beg + 1);
    indices[idx_offset + 2] = static_cast<uint16>(vtx_beg + 2);
    indices[idx_offset + 3] = static_cast<uint16>(vtx_beg + 0);
    indices[idx_offset + 4] = static_cast<uint16>(vtx_beg + 2);
    indices[idx_offset + 5] = static_cast<uint16>(vtx_beg + 3);

    vtx_offset += 4;
    idx_offset += 6;
  }
  if (vtx_offset != _tmp_vertices_size)
  {
    _vertices.resize(_vertex_beg + vtx_offset);
    _indices.resize(_index_beg + idx_offset);
    _tmp_vertices_size = vtx_offset;
    _tmp_indices_size  = idx_offset;
  }
  expand_end();
}

}
