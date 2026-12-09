#include <string_view>

import tk.ui;

extern "C" bool tk_test_text_input() noexcept;
extern "C" bool tk_benchmark_text_input() noexcept;

int main(int argc, char** argv)
{
  if (argc == 2 && std::string_view{ argv[1] } == "--benchmark-edit-history")
    return tk_benchmark_text_input() ? 0 : 1;

  tk::init();
  auto const passed = tk_test_text_input();
  tk::destroy();
  return passed ? 0 : 1;
}
