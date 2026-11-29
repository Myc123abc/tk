module;

#include <format>

module tk.ui.test.window.test_window_1;

import tk.base;
import tk.ui;
import tk.ui.test.window.font_select_window;
import tk.ui.test.window.test_window_2;

using namespace tk;

auto draw_glyph_cache_progress(float2 pos) noexcept -> float2
{
  auto ext = float2{};
  auto const progress = ui::glyph_cache_progress();
  if (progress.state == ui::GlyphCacheState::idle) return {};
  if (progress.state == ui::GlyphCacheState::generating) 
    ext = ui::text(std::format("  |  Pregenerating glyphs {}%", 100 * progress.completed / progress.total), pos, 12, 0x172033ff).extent;
  return ext;
}

void TestWindow1::draw() noexcept
{
  ui::on_close_requested([this]
  {
    auto const state = ui::glyph_cache_progress().state;
    if (state != ui::GlyphCacheState::generating && state != ui::GlyphCacheState::saving)
      return true;

    show_confirm_window = true;
    return false;
  });

  // draw fps on title bar
  ui::draw_on_title_bar([&](float2 extent)
  {
    auto constexpr font_size = 12.f;
    auto pos = float2{ 8, (extent.y - font_size) / 2 };
    pos.x += ui::text(fps_text, pos, font_size, 0x000000ff).extent.x;
    draw_glyph_cache_progress(pos);
  });

  // start positiont for drawing
  auto pen     = float2{ 5, 5 };
  auto padding = float2{ 5, 5 };

  // fullscreen test feature
  pen.y += ui::text("Press F11 to switch between fullscreen window and normal window.", pen, 24, 0x000000ff).extent.y;
  if (ui::get_key(ui::Key::F11).is_down())
  {
    if (ui::is_fullscreen_window())
      ui::restore_fullscreen_window();
    else
      ui::fullscreen_window();
  }
  pen.y += padding.y;

  auto check_box_cfg = ui::CheckBoxConfig
  {
    .color             = 0x2563ebff,
    .hover_color       = 0x3b82f6ff,
    .hover_inner_color = 0x3b82f6ff,
    .click_color       = 0x1d4ed8ff,
    .click_inner_color = 0x1d4ed8ff,
    .text_size         = 16,
    .text_color        = 0x000000ff,
  };

  // display test window 2
  pen.y += ui::check_box("check box - test window 2", "Display test window 2", pen, test_window_2.is_shown(), check_box_cfg).y;
  pen.y += padding.y;

  // display font select window
  pen.y += ui::check_box("check box - font select window", "Display font select window", pen, font_select_window.is_shown(), check_box_cfg).y;
  pen.y += padding.y;

  if (show_confirm_window) close_confirm_window();
}

void TestWindow1::close_confirm_window() noexcept
{
  auto is_closed = false;
  auto const cfg = ui::SubWindowConfig
  {
    .window =
    {
      .display_title_bar       = true,
      .display_window_shadow   = true,
      .no_resize               = true,
      .display_minimize_button = false,
      .display_maximize_button = false,
      .display_close_button    = false,
    },
  };
  ui::begin_sub("close confirm window", {}, {}, &is_closed, cfg);

  ui::rectangle({}, ui::window_drawable_extent(), 0xffffffff);
  ui::text("Close test window?", { 16, 12 }, 20, 0x172033ff);
  ui::text("The glyph cache is still being prepared.", { 16, 44 }, 15, 0x334155ff);
  auto const keep_open = ui::button("confirm - No", 104, 75, 128, 32, 0x2563ebff, 0x1d4ed8ff, 0x1e40afff);
  ui::text("Keep running", { 123, 82 }, 15, 0xffffffff);
  auto const close = ui::button("confirm - Yes", 244, 75, 124, 32, 0xe2e8f0ff, 0xcbd5e1ff, 0x94a3b8ff);
  ui::text("Close anyway", { 261, 82 }, 15, 0x172033ff);
  ui::end_sub(close || keep_open);

  if (is_closed) show_confirm_window = false;
  if (close) _is_closed = true;
}
