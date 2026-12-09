add_executable(test-tk-text-input main.cpp)
target_link_libraries(test-tk-text-input PRIVATE tk::ui)
tk_ui_copy_shader(test-tk-text-input)
tk_copy_assets(test-tk-text-input)

add_test(NAME test-tk-text-input COMMAND test-tk-text-input)
