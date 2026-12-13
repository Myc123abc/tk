module;

#include <format>

module tk.ui.demo.window.test_window_1;

import tk.base;
import tk.string_id;
import tk.ui;
import tk.ui.demo.window.font_select_window;
import tk.ui.demo.window.test_window_2;
import tk.ui.demo.window.text_input_window;
import tk.ui.pen;

using namespace tk;

void TestWindow1::draw() noexcept
{
  ui::on_close_requested([this]
  {
    auto const state = ui::glyph_cache_progress().state;
    if (state != ui::GlyphCacheState::generating && state != ui::GlyphCacheState::saving)
      return true;

    is_confirm_window_closed = false;
    return false;
  });

  // draw fps on title bar
  ui::draw_on_title_bar([this](float2 extent)
  {
    auto pen = ui::Pen{{ .origin = { 8, (extent.y - 12) / 2 }, .heading = { .size = 12 } }};
    pen.draw_on_sameline().draw_heading(fps_text);

    auto const progress = ui::glyph_cache_progress();
    if (progress.state == ui::GlyphCacheState::generating)
      pen.draw_heading(std::format("| Pregenerating glyphs {}%", 100 * progress.completed / progress.total));
  });

  // start positiont for drawing
  auto pen = ui::Pen{};

  // fullscreen test feature
  pen.draw_heading("Press F11 to switch between fullscreen window and normal window.");
  if (ui::get_key(ui::Key::F11).is_down())
  {
    if (ui::is_fullscreen_window())
      ui::restore_fullscreen_window();
    else
      ui::fullscreen_window();
  }

  // display test window 2
  pen.draw_check_box("Display test window 2",      test_window_2.is_shown())
     .draw_check_box("Display font select window", font_select_window.is_shown())
     .draw_check_box("Display text input window",  text_input_window.is_shown());

  if (!is_confirm_window_closed) close_confirm_window();
}

void TestWindow1::close_confirm_window() noexcept
{
  auto cfg = ui::SubWindowConfig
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
  ui::begin_sub("close confirm window", {}, {}, &is_confirm_window_closed, cfg);

  ui::set_background(0xffffffff);

  auto pen = ui::Pen{};
  pen.draw_heading("Pregenerating glyphs.... still close window?");

  auto const [no, yes] = pen.draw_buttons({ "No", "Yes" }, ui::Pen::Alignment::space_between);
  ui::end_sub();

  if (yes || no) is_confirm_window_closed = true;
  if (yes)       _is_closed               = true;
}
