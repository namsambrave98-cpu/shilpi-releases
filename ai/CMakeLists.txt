# akriti_pipe: the MCP protocol and the local connection between the app and helper
# programs. No geometry, so akriti-mcp stays small and starts at once.
add_library(akriti_pipe STATIC
  src/pipe_common.cpp
  src/pipe_posix.cpp
  src/pipe_win.cpp
  src/tool_list.cpp
  src/window.cpp
  src/windows.cpp
  src/connect.cpp
  src/mcp.cpp
  src/child.cpp
  src/slots.cpp
  src/batch.cpp)
add_library(akriti::pipe ALIAS akriti_pipe)
target_include_directories(akriti_pipe PUBLIC include)
target_link_libraries(akriti_pipe PUBLIC nlohmann_json::nlohmann_json akriti::flags)
find_package(Threads REQUIRED)
target_link_libraries(akriti_pipe PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(akriti_pipe PUBLIC advapi32)
endif()

# akriti_ai: runs the tools on a document.
add_library(akriti_ai STATIC
  src/toolbox.cpp
  src/toolbox_graph.cpp
  src/toolbox_draft.cpp
  src/toolbox_steel.cpp
  src/toolbox_check.cpp
  src/toolbox_script.cpp
  src/bim.cpp
  src/revit.cpp
  src/js.cpp
  src/flat.cpp
  src/headless.cpp
  src/serve.cpp
  src/gate.cpp
  src/desk.cpp
  src/http.cpp
  src/secrets.cpp
  src/chat.cpp
  src/update.cpp)
add_library(akriti::ai ALIAS akriti_ai)
target_link_libraries(akriti_ai PUBLIC akriti::pipe akriti::core akriti::link)
target_link_libraries(akriti_ai PRIVATE akriti_js)
if(NOT MSVC)
  target_compile_options(akriti_ai PRIVATE -Wno-deprecated-declarations)
endif()
if(WIN32)
  target_link_libraries(akriti_ai PRIVATE winhttp advapi32)
else()
  # The AI panel's requests. Without libcurl everything else still builds.
  find_package(CURL QUIET)
  if(CURL_FOUND)
    target_link_libraries(akriti_ai PRIVATE CURL::libcurl)
    target_compile_definitions(akriti_ai PRIVATE AKRITI_HAVE_CURL=1)
  else()
    message(STATUS "Akriti: libcurl not found, the AI panel cannot reach AI services")
  endif()
endif()
