module;

#include <algorithm>
#include <cmath>
#include <expected>
#include <string>

module tk.ui.demo.window.test_window_2;

import tk.base;
import tk.flag;
import tk.rect;
import tk.string_id;
import tk.ui;
import tk.ui.demo.font;

using namespace tk;

auto point_in_circle(float2 center, float radius, float theta) noexcept -> float2
{
  auto a = radians(theta);
  return { center.x + radius * std::cos(a), center.y + radius * std::sin(a) };
}

void draw_select_list() noexcept
{
  static int selected = -1;
  static StringLiteral const items[]{
    "一覧",
    "により",
    "三回",
    "asd",
    "bveqw",
    "qwv",
    "cx",
    "boj",
    "0j12",
    "vqg",
    "12wd0j",
    "das0k",
    "120jd0l",
    "12",
    "1", "2", "3", "4", "5", "6", "8"
  };
  ui::select_list("select_list", { 150, 150 }, items, selected, {
    .text_size      = 12,
    .width          = 140,
    .padding        = { 8, 3, 0, 3 },
    .text_color     = 0x000000ff,
    .item_color     = 0xf6f8faff,
    .hover_color    = 0xebf0f4ff,
    .click_color    = 0xe2e5e9ff,
    .selected_color = 0xd5e6f5ff,
    .border_color   = 0xe1e4e8ff,
    .max_height     = 200,
  });
}

void TestWindow2::draw() noexcept
{
  auto wnd_ext = ui::window_drawable_extent();
  ui::set_background(0x282c34ff);

  if (ui::get_key(ui::Key::Q).is_down()) hide();

  // playback button
  auto p0 = float2{ 5, 5 };
  auto p1 = p0 + float2{ 12.5 * 1.414, 12.5 };
  auto p2 = p0 + float2{ 0, 25 };
  if (playback_btn(p0, p1, p2, 0xffffffff, 0xdcdcdcff, 1))
    if (progress_tween.is_not_started()) progress_tween.start();

  if (!playback_btn.is_paused()) progress_tween.update();
  if (progress_tween.is_finished())
  {
    progress_tween.reset();
    playback_btn.pause();
  }
  if (ui::get_key(ui::Key::Space))
  {
    if (playback_btn.is_paused())
    {
      playback_btn.play();
      if (progress_tween.is_not_started())
        progress_tween.start();
    }
    else
     playback_btn.pause();
  }

  // progress bar
  auto p = p1 + float2{ 5, 0 };
  auto progress = static_cast<float>(progress_tween.get());
  ui::slider("playback_progress", p.x, p.y, 100, 3, 0, 1, progress, ui::SliderConfig
  {
    .bar_color        = 0x808080ff,
    .progress_color   = 0x0000ffff,
    .is_bar_clickable = false,
  });

  // image
  auto res = std::expected<void, ui::ImageLoadErrorType>{};
  if (loop_trigger)
  {
    if (auto img_ext = ui::image_extent(img2))
    {
      auto ext = wnd_ext - p2;
      auto scale = std::max(img_ext->x / ext.x, img_ext->y / ext.y);
      *img_ext /= scale;
      res = image(img2, p2, p2 + *img_ext);
    }
  }
  if (res) loop_trigger.update();

  static auto blur_img_2 = false;

  ui::discard_beg([]{ ui::circle({ 50, 50 }, 50); });
  if (blur_img_2)
    res = image(img1, {}, wnd_ext, 0x44, ui::ImageConfig{{ 5, 5 }, 100, ui::CornerFlag::all});
    // res = image(img1, {}, wnd_ext, 0x44, ui::ImageConfig{{ 5, 5 }});
  else
    res = image(img1, {}, wnd_ext, 0x44);
  ui::rectangle({ 50, 50 }, { 100, 100 }, 0x00ff00ff, 0, 12);
  ui::rectangle({ 110, 50 }, { 160, 100 }, 0xff8800ff, 2, 12, ui::CornerFlag::top | ui::CornerFlag::bottom_right);
  ui::discard_end();

  circle_lerplocator.update();
  ui::circle(point_in_circle(wnd_ext - float2{ 30, 30 }, 20, circle_lerplocator.get() * 360), 3, 0xffffffff);

  static auto text_cfg = ui::TextConfig{};

  auto unit = float2{ 10, 10 };
  auto bp_y = 50;
  ui::line({ 0, bp_y }, { wnd_ext.x, bp_y }, 0x00ff00ff);
  for (auto x = 0, i = 0; x < wnd_ext.x; x += unit.x, ++i)
  {
    auto p = float2{ x, bp_y - unit.y };
    ui::line({ x, bp_y }, p, 0x00ff00ff);

    if (i % 2 == 0)
    {
      text_cfg.pos_as_baseline = true;
      auto res = ui::text(std::to_string(i), 12, text_cfg);
      ui::text(std::to_string(i), { p.x - res.extent.x / 2, bp_y + res.extent.y }, 12, 0x00ff00ff, text_cfg);
    }
  }
  text_cfg.pos_as_baseline = {};

  auto text_pos = p2 + float2{ 0, 10 };
  auto text_res = ui::text("Hello, World!", 32, text_cfg);
  // auto text_res = ui::text("Hello, World!", text_pos, 32, 0xffff00ff, text_cfg);
  // ui::rectangle(text_pos, text_pos + text_res.extent, 0x00ff00ff, 1);
  // ui::line({ text_pos.x, text_pos.y + text_res.ascender }, { text_pos.x + text_res.extent.x, text_pos.y + text_res.ascender }, 0xffff00ff);
  text_pos.y += text_res.extent.y;

  text_res = ui::text("你好，世界！", 32, text_cfg);
  // ui::rectangle(text_pos, text_pos + text_res.extent, 0x00ff00ff, 1);
  // ui::line({ text_pos.x, text_pos.y + text_res.ascender }, { text_pos.x + text_res.extent.x, text_pos.y + text_res.ascender }, 0xffff00ff);
  text_pos.y += text_res.extent.y;

  text_res = ui::text("こんにちは、世界！", 32, text_cfg);
  // ui::rectangle(text_pos, text_pos + text_res.extent, 0x00ff00ff, 1);
  // ui::line({ text_pos.x, text_pos.y + text_res.ascender }, { text_pos.x + text_res.extent.x, text_pos.y + text_res.ascender }, 0xffff00ff);
  text_pos.y += text_res.extent.y;

  ui::line({ text_pos.x + 30, 0 }, { text_pos.x + 30, wnd_ext.y }, 0xff0000ff);
  ui::line({ text_pos.x + 80, 0 }, { text_pos.x + 80, wnd_ext.y }, 0xff0000ff);
  // ui::discard_beg([&] { ui::rectangle(text_pos + float2{ 30, -2 }, text_pos + float2{ 80, 50 }); });
  text_cfg.outer_color = 0xff0000ff;
  text_res = ui::text("Hello 你好 こんにちは、世界！", text_pos, 32, 0xffffffff, text_cfg);
  ui::rectangle(text_pos, text_pos + text_res.extent, 0x00ff00ff, 1);
  ui::line({ text_pos.x, text_pos.y + text_res.ascender }, { text_pos.x + text_res.extent.x, text_pos.y + text_res.ascender }, 0xffff00ff);
  text_pos.y += text_res.extent.y;
  // ui::discard_end();

  if (ui::button("blur onoff", 100, 100, 50, 50, { 0x0000ffff, 0x00ff00ff }))
  {
    if (wnd_cfg.backdrop.style == ui::BackdropStyle::blur)
      wnd_cfg.backdrop = ui::Backdrop::Default_Acrylic();
    else if (wnd_cfg.backdrop.style == ui::BackdropStyle::acrylic)
      wnd_cfg.backdrop = ui::Backdrop::Default_Blur();
    blur_img_2 = !blur_img_2;

    for (auto path : fallback_font_paths)
      font_selector.add(path);
    font_selector.load_fonts();

    if (text_cfg.style == ui::FontStyle::regular)
      text_cfg.style = ui::FontStyle::bold;
    else
      text_cfg.style = ui::FontStyle::regular;
    // text_cfg.family = font_selector.font_infos()[2].family;
  }

  draw_select_list();
}
