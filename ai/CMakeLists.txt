# akriti_link: the MCP protocol and the local connection between the app and helper
# programs. No geometry, so akriti-mcp stays small and starts at once.
add_library(akriti_link STATIC
  src/link_common.cpp
  src/link_posix.cpp
  src/link_win.cpp
  src/tool_list.cpp
  src/mcp.cpp)
add_library(akriti::link ALIAS akriti_link)
target_include_directories(akriti_link PUBLIC include)
target_link_libraries(akriti_link PUBLIC nlohmann_json::nlohmann_json akriti::flags)
find_package(Threads REQUIRED)
target_link_libraries(akriti_link PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(akriti_link PUBLIC advapi32)
endif()

# akriti_ai: runs the tools on a document.
add_library(akriti_ai STATIC
  src/toolbox.cpp
  src/toolbox_graph.cpp
  src/gate.cpp
  src/desk.cpp)
add_library(akriti::ai ALIAS akriti_ai)
target_link_libraries(akriti_ai PUBLIC akriti::link akriti::core)
if(NOT MSVC)
  target_compile_options(akriti_ai PRIVATE -Wno-deprecated-declarations)
endif()
