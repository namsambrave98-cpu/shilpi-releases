# akriti-mcp: the small program AI apps start to reach the open Akriti window.
add_executable(akriti-mcp main.cpp)
target_link_libraries(akriti-mcp PRIVATE akriti::link)
target_compile_definitions(akriti-mcp PRIVATE AKRITI_VERSION="${PROJECT_VERSION}")
if(MINGW)
  # One file that runs from anywhere: AI apps may copy it into their own folder.
  target_link_options(akriti-mcp PRIVATE -static)
endif()
