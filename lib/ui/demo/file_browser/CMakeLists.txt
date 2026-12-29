file(GLOB_RECURSE FILE_BROWSER_SRC_FILE CONFIGURE_DEPENDS src/*.cpp)

add_executable(file-browser ${FILE_BROWSER_SRC_FILE})
target_link_libraries(file-browser tk::ui)
tk_ui_copy_shader(file-browser)
tk_copy_assets(file-browser)

set(FILE_BROWSER_ICON "${CMAKE_CURRENT_SOURCE_DIR}/file-browser.png")
add_custom_target(file-browser-icon
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${FILE_BROWSER_ICON}" "$<TARGET_FILE_DIR:file-browser>/file-browser.png"
  DEPENDS "${FILE_BROWSER_ICON}"
  VERBATIM
)
add_dependencies(file-browser file-browser-icon)
