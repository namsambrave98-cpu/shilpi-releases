# akriti-cli: headless tool for scripts, batch conversion and snapshots.
add_executable(akriti-cli main.cpp)
target_link_libraries(akriti-cli PRIVATE akriti::core)
if(TARGET akriti_render)
  target_link_libraries(akriti-cli PRIVATE akriti::render)
  target_compile_definitions(akriti-cli PRIVATE AKRITI_HAVE_RENDER=1)
endif()
if(TARGET akriti_python_embed)
  target_link_libraries(akriti-cli PRIVATE akriti_python_embed)
  target_compile_definitions(akriti-cli PRIVATE AKRITI_HAVE_PYTHON=1)
endif()
if(WIN32)
  target_sources(akriti-cli PRIVATE ${CMAKE_SOURCE_DIR}/app/win/akriti.rc)  # file names in any script
endif()
