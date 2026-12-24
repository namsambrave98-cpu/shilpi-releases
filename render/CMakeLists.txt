# akriti_render: WebGPU viewport rendering through wgpu-native.
add_library(akriti_render
  src/gpu.cpp
  src/camera.cpp
  src/viewport.cpp
  src/sculpt_layer.cpp
  src/pipelines.cpp
  src/material_cache.cpp
  src/material_preview.cpp
  src/detail.cpp
  src/offscreen.cpp
  src/raytrace.cpp)
add_library(akriti::render ALIAS akriti_render)
target_include_directories(akriti_render PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_include_directories(akriti_render PRIVATE src ${stb_SOURCE_DIR})
target_link_libraries(akriti_render PUBLIC akriti::core wgpu::native)
set_target_properties(akriti_render PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
