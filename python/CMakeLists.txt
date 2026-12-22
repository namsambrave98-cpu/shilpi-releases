# Embedded Python for scripting inside the app and akriti-cli.
add_library(akriti_python_embed STATIC src/host.cpp src/bindings.cpp)
target_include_directories(akriti_python_embed PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> PRIVATE src)
target_link_libraries(akriti_python_embed PUBLIC akriti::core PRIVATE pybind11::embed)

# The same API as an importable extension module:  python -c "import akriti"
pybind11_add_module(akriti_pymodule MODULE src/module.cpp src/bindings.cpp)
set_target_properties(akriti_pymodule PROPERTIES OUTPUT_NAME akriti LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python")
target_include_directories(akriti_pymodule PRIVATE src)
target_link_libraries(akriti_pymodule PRIVATE akriti::core)
