module;

#include <windows.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <thread>

module tk.ui;

import tk.async;
import tk.file_system;
import tk.log;
import tk.renderer;
import tk.unicode;
import tk.ui.context;
import tk.ui.text.engine;
import tk.ui.text.glyph_cacher;
import tk.window;

using namespace tk::renderer;
using namespace tk::window;
using namespace tk::ui;

namespace tk {

namespace {

void load_system_ui_fonts() noexcept
{
  auto windows_dir = std::array<wchar_t, MAX_PATH>{};
  auto const length = GetSystemWindowsDirectoryW(windows_dir.data(), static_cast<UINT>(windows_dir.size()));
  if (length == 0 || length >= windows_dir.size())
  {
    warn("Could not locate the Windows directory for the default UI font");
    return;
  }

  auto const font_dir = to_string(std::wstring_view{ windows_dir.data(), length }) + "\\Fonts\\";
  for (auto const* filename : { "segoeui.ttf", "segoeuib.ttf", "segoeuii.ttf", "segoeuiz.ttf" })
    if (!ui::load_font(font_dir + filename))
      warn("Could not load the Windows UI font {}", filename);
}

}

void init() noexcept
{
  g_iocp.init();
  // reserve one thread for main, and one thread for audio
  g_thread_pool.init(std::max(1u, std::thread::hardware_concurrency() - 2));
  g_glyph_cacher.init();
  g_renderer.init();
  g_wnd_mgr.init();
  ui::g_ctx.init();
  load_system_ui_fonts();
}

void destroy() noexcept
{
  update();
  g_text_engine.cancel_glyph_cache_generation();
  g_glyph_cacher.destroy();
  g_renderer.wait_idle();
  g_thread_pool.destroy();
  ui::g_ctx.destroy();
  g_renderer.destroy();
  g_wnd_mgr.destroy();
  g_file_sys.destroy();
  g_iocp.destroy();
}

void update() noexcept
{
  g_img_mgr.update();
  ui::g_ctx.render();
  g_wnd_mgr.message_process();
  g_renderer.render();
  ui::g_ctx.postprocess();
}

}
