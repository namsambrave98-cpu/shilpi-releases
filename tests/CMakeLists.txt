add_executable(akriti_tests
  test_main.cpp
  test_document.cpp
  test_geometry.cpp
  test_naming.cpp
  test_commands.cpp
  test_io.cpp
  test_graph.cpp
  test_drafting.cpp
  test_bim.cpp)
target_include_directories(akriti_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(akriti_tests PRIVATE akriti::core)
target_compile_definitions(akriti_tests PRIVATE AKRITI_TEST_TMP="${CMAKE_BINARY_DIR}/test-tmp")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME core COMMAND akriti_tests)
if(TARGET akriti_render)
  add_executable(akriti_render_tests test_render.cpp test_main.cpp)
  target_include_directories(akriti_render_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
  target_link_libraries(akriti_render_tests PRIVATE akriti::core akriti::render)
  target_compile_definitions(akriti_render_tests PRIVATE AKRITI_TEST_TMP="${CMAKE_BINARY_DIR}/test-tmp")
  # Needs a GPU or a software Vulkan driver (lavapipe); CI runs it on Linux only.
  add_test(NAME render COMMAND akriti_render_tests)
  set_tests_properties(render PROPERTIES LABELS gpu)
endif()
if(TARGET akriti_python_embed)
  add_executable(akriti_python_tests test_python.cpp test_main.cpp)
  target_include_directories(akriti_python_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
  target_link_libraries(akriti_python_tests PRIVATE akriti_python_embed)
  add_test(NAME python COMMAND akriti_python_tests)
endif()
