file(GLOB_RECURSE UI_DEMO_SRC CONFIGURE_DEPENDS
  window/*.cpp
)
file(GLOB UI_DEMO_MODULES CONFIGURE_DEPENDS
  *.cppm
)
file(GLOB_RECURSE UI_DEMO_WINDOW_MODULES CONFIGURE_DEPENDS
  window/*.cppm
)

add_executable(demo-tk-ui main.cpp ${UI_DEMO_SRC})
target_sources(demo-tk-ui
  PRIVATE
    FILE_SET demo_modules
    TYPE     CXX_MODULES
    FILES    ${UI_DEMO_MODULES} ${UI_DEMO_WINDOW_MODULES}
)
target_link_libraries(demo-tk-ui PRIVATE tk::ui)
tk_ui_copy_shader(demo-tk-ui)
tk_copy_assets(demo-tk-ui)

add_executable(demo-tk-ui-viewport viewport.cpp)
target_link_libraries(demo-tk-ui-viewport PRIVATE tk::ui)
add_dependencies(demo-tk-ui-viewport demo-tk-ui-shaders)
tk_copy_assets(demo-tk-ui-viewport)

add_subdirectory(file_browser)
