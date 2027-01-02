# The desktop shell: GLFW window, WebGPU surface, Dear ImGui interface.
add_library(akriti_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_wgpu.cpp)
target_include_directories(akriti_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(akriti_imgui PUBLIC IMGUI_IMPL_WEBGPU_BACKEND_WGPU)
target_link_libraries(akriti_imgui PUBLIC wgpu::native glfw)
if(APPLE)
  # The WebGPU backend's surface helper uses Cocoa and needs Objective-C++.
  set_source_files_properties(${imgui_SOURCE_DIR}/backends/imgui_impl_wgpu.cpp PROPERTIES COMPILE_FLAGS "-x objective-c++")
  target_link_libraries(akriti_imgui PUBLIC "-framework Cocoa" "-framework QuartzCore" "-framework Metal")
endif()

add_executable(akriti WIN32 MACOSX_BUNDLE
  src/main.cpp
  src/busy.cpp src/beside.cpp src/crash.cpp
  src/sketch_screen.cpp
  src/sketch_workspace.cpp
  src/lapin_screen.cpp src/lapin_workspace.cpp src/bim_addon.cpp
  src/bim_make_ui.cpp src/bim_family_ui.cpp src/draft/bim_layers.cpp
  src/onefile_app.cpp
  src/app.cpp
  src/points_edit.cpp
  src/soft_edit.cpp
  src/last_commands.cpp
  src/cursor_aids.cpp src/tracking_ui.cpp
  src/keymap.cpp
  src/motion.cpp
  src/ribbon.cpp
  src/steel_ui.cpp
  src/steel/dialog.cpp
  src/steel/handles.cpp
  src/steel/keys.cpp
  src/steel/switches.cpp src/steel/toolbar.cpp
  src/toolbars.cpp
  src/rhino_keys.cpp
  src/rhino_import.cpp
  src/options.cpp
  src/options_pages.cpp
  src/prefs.cpp
  src/prefs_app.cpp
  src/ribbon_ui.cpp
  src/toolbars_ui.cpp
  src/pen_touch.cpp
  src/sculpt_app.cpp
  src/sculpt_visit.cpp
  src/pushpull_ui.cpp
  src/sculpt_ui.cpp
  src/shell.cpp
  src/glass.cpp
  src/icon_art.cpp
  src/icon_draw.cpp
  src/icon_letters.cpp
  src/icon_models.cpp
  src/icon_paths.cpp
  src/icons3d.cpp
  src/graph_demos.cpp
  src/snaps.cpp
  src/layers_panel.cpp
  src/properties_panel.cpp
  src/layout_ui.cpp src/layout_view.cpp src/clip_ui.cpp src/print_window.cpp src/printer.cpp src/print_dest.cpp
  src/materials_panel.cpp src/mapping_tools.cpp
  src/command_options.cpp
  src/annotation_draw.cpp
  src/annotation_panel.cpp
  src/block_panel.cpp
  src/window_commands.cpp
  src/extra_commands.cpp src/render_tools.cpp
  src/settings.cpp
  src/gumball.cpp
  src/scene_path.cpp
  src/scenes_panel.cpp
  src/select_tools.cpp
  src/view_commands.cpp
  src/node_editor.cpp
  src/gh_panel.cpp
  src/reverse_panel.cpp
  src/wrap_side.cpp
  src/free_memory.cpp
  src/gh_setup.cpp
  src/file_dialog.cpp
  src/update_ui.cpp
  src/ai_screen.cpp
  src/ai_connect.cpp
  src/draft/canvas.cpp
  src/draft/icons.cpp
  src/draft/ui.cpp
  src/draft/view.cpp
  src/draft/panels.cpp
  src/draft/dim_panel.cpp
  src/draft/hatch_panel.cpp
  src/draft/extras.cpp
  src/draft/rules.cpp
  src/draft/sheets.cpp
  src/draft/files.cpp
  src/draft/nesting_screen.cpp)
# Words a test copy carries in its window title, so that it is not taken for a released one.
set(AKRITI_TEST_LABEL "" CACHE STRING "for test copies only")
set_source_files_properties(src/main.cpp PROPERTIES COMPILE_DEFINITIONS "AKRITI_TEST_LABEL=\"${AKRITI_TEST_LABEL}\"")
# The version the app reports, and where it looks for a newer one (empty: it does not look).
set(AKRITI_UPDATE_URL "" CACHE STRING "https address of the update list, latest.json")
set_source_files_properties(src/update_ui.cpp src/bim_addon.cpp PROPERTIES COMPILE_DEFINITIONS
  "AKRITI_APP_VERSION=\"${AKRITI_APP_VERSION}\";AKRITI_UPDATE_URL=\"${AKRITI_UPDATE_URL}\"")
target_link_libraries(akriti PRIVATE akriti::core akriti::ai akriti::link akriti::render akriti_imgui akriti::flags)
target_include_directories(akriti PRIVATE ${stb_SOURCE_DIR})
if(TARGET akriti_python_embed)
  target_link_libraries(akriti PRIVATE akriti_python_embed)
  target_compile_definitions(akriti PRIVATE AKRITI_HAVE_PYTHON=1)
endif()
# The Sketch workspace's page, where the app looks for it from the build folder too.
file(COPY sketch/ DESTINATION "${CMAKE_BINARY_DIR}/share/${AK_APP_SLUG}/sketch")
if(WIN32)
  target_sources(akriti PRIVATE win/akriti.rc)  # file names in any script
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/win/design-studio.ico")  # not kept in the public source
    set_source_files_properties(win/akriti.rc PROPERTIES COMPILE_DEFINITIONS DESIGN_STUDIO_HAS_ICON
      OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/win/design-studio.ico")
  endif()
  include(WebView2)
  target_sources(akriti PRIVATE src/sketch_screen_win.cpp)
  target_include_directories(akriti SYSTEM PRIVATE ${AKRITI_WEBVIEW2_INCLUDE})
  target_link_libraries(akriti PRIVATE ole32 shell32)
  configure_file("${AKRITI_WEBVIEW2_LOADER}" "${CMAKE_BINARY_DIR}/bin/WebView2Loader.dll" COPYONLY)
  # Installed from here: these variables are not seen by the install script one folder up.
  install(FILES "${AKRITI_WEBVIEW2_LOADER}" DESTINATION bin)
  install(FILES "${AKRITI_WEBVIEW2_LICENSE}" DESTINATION share/${AK_APP_SLUG}/licenses RENAME webview2-LICENSE.txt)
  # The command-line tool is in here as well, instead of a second program of the same size.
  target_sources(akriti PRIVATE ${CMAKE_SOURCE_DIR}/cli/main.cpp ${CMAKE_SOURCE_DIR}/cli/script.cpp ${CMAKE_SOURCE_DIR}/cli/steel.cpp)
  target_compile_definitions(akriti PRIVATE AKRITI_CLI_IN_APP=1 AKRITI_HAVE_RENDER=1)
  target_link_libraries(akriti PRIVATE comdlg32 winspool)
  # Keep a console-free GUI app but still use main().
  if(MSVC)
    target_link_options(akriti PRIVATE /ENTRY:mainCRTStartup)
  else()
    target_link_options(akriti PRIVATE -mwindows)
  endif()
endif()
if(UNIX AND NOT APPLE)
  set_target_properties(akriti PROPERTIES BUILD_RPATH "\$ORIGIN" INSTALL_RPATH "\$ORIGIN/../lib;\$ORIGIN")
endif()
