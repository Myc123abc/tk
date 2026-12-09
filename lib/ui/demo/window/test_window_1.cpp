module;

#include <format>
#include <optional>

module tk.ui.demo.window.test_window_1;

import tk.base;
import tk.string_id;
import tk.ui;
import tk.ui.demo.window.font_select_window;
import tk.ui.demo.window.test_window_2;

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

    is_confirm_window_closed = false;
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

  if (!is_confirm_window_closed) close_confirm_window();

  static auto text         = std::string{ "She said run home." };
  static auto input_styles = []
  {
    auto styles = ui::TextStyleRanges{};
    styles.set({ 9, 12 }, ui::FontStyle::bold);
    return styles;
  }();
  struct FormatSelection
  {
    ui::TextStyleRanges* styles;
    uint2                bytes;
  };
  static auto selection = std::optional<FormatSelection>{};
  auto style_button = [&](StringID id, StringLiteral label, float x, ui::FontStyle style)
  {
    if (!ui::button_text(id, label, pen + float2{ x, 0 }, { 84, 28 }, 15, 0x172033ff, 0xe2e8f0ff, 0xcbd5e1ff, 0x94a3b8ff) || !selection)
      return;

    if (style == ui::FontStyle::regular)
      selection->styles->clear(selection->bytes);
    else
      selection->styles->set(selection->bytes, style);
  };
  style_button("format regular",     "Regular",     0,   ui::FontStyle::regular);
  style_button("format bold",        "Bold",        89,  ui::FontStyle::bold);
  style_button("format italic",      "Italic",      178, ui::FontStyle::italic);
  style_button("format bold italic", "Bold Italic", 267, ui::FontStyle::italic_bold);
  pen.y += 28 + padding.y;

  auto const txt_input_opt = ui::TextInputOptions{ .padding = {} };
  auto const extent        = float2{ 360, 34 };

  auto const res = ui::text_input(pen, extent, 17, 0x172033ff, text, {}, input_styles, txt_input_opt);
  if (res.selection)
    ui::rectangle(res.selection->left_top(), res.selection->right_bottom(), res.is_actived ? 0x60a5fa50 : 0xa3b8ce38);
  if (res.caret)
    ui::rectangle(res.caret->left_top(), res.caret->right_bottom(), 0x172033ff);
  ui::rectangle(pen, pen + extent, res.is_actived ? 0x0000ffff : 0x000000ff, 1, 0.25f);

  pen.y += extent.y + padding.y;
  static auto wrap_area = true;
  pen.y += ui::check_box("wrap text area", "Wrap multiline text", pen, wrap_area, check_box_cfg).y + padding.y;
  static auto notes = std::string{
    "Edit this paragraph to try wrapping and moving the caret between visual lines.\n"
    "Press Enter for a new line.\n"
    "\n"
    "Use the mouse wheel to scroll."
  };
  static auto note_styles = []
  {
    auto styles = ui::TextStyleRanges{};
    styles.set({ 5, 19 }, ui::FontStyle::bold);
    return styles;
  }();
  auto const area_extent = float2{ 360, 120 };
  auto const area = ui::text_area(pen, area_extent, 17, 0x172033ff, notes, {}, note_styles, wrap_area, txt_input_opt);
  selection.reset();
  if (area.selection_bytes)
    selection = FormatSelection{ &note_styles, *area.selection_bytes };
  else if (!area.is_actived && res.selection_bytes)
    selection = FormatSelection{ &input_styles, *res.selection_bytes };
  for (auto const& line : area.selection_lines)
    ui::rectangle(line.left_top(), line.right_bottom(), area.is_actived ? 0x60a5fa50 : 0xa3b8ce38);
  if (area.caret)
    ui::rectangle(area.caret->left_top(), area.caret->right_bottom(), 0x172033ff);
  ui::rectangle(pen, pen + area_extent, area.is_actived ? 0x0000ffff : 0x000000ff, 1, 0.25f);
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

  auto pos = float2{ 16, 20 };
  pos.y += ui::text("Pregenerating glyphs.... still close window?", pos, 20, 0x334155ff).extent.y + 5;
  auto const no  = ui::button_text("confirm - No", "No", pos, { 128, 32 }, 15, 0xffffffff, 0x2563ebff, 0x1d4ed8ff, 0x1e40afff);
  auto const yes = ui::button_text("confirm - Yes", "Yes", { pos.x + 128 + 5, pos.y }, { 128, 32 }, 15, 0x172033ff, 0xe2e8f0ff, 0xcbd5e1ff, 0x94a3b8ff);
  ui::end_sub();

  if (yes || no) is_confirm_window_closed = true;
  if (yes)       _is_closed               = true;
}
