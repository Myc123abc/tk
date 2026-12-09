import tk.ui;

extern "C" bool tk_test_text_input() noexcept;

int main()
{
  tk::init();
  auto const passed = tk_test_text_input();
  tk::destroy();
  return passed ? 0 : 1;
}
