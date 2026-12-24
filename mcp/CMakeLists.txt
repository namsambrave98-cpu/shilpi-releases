# The -mcp program: the small one AI apps start to reach the open window.
add_executable(akriti-mcp main.cpp)
target_link_libraries(akriti-mcp PRIVATE akriti::pipe)
target_compile_definitions(akriti-mcp PRIVATE AKRITI_VERSION="${PROJECT_VERSION}")
if(MINGW)
  # One file that runs from anywhere: AI apps may copy it into their own folder.
  target_link_options(akriti-mcp PRIVATE -static)
endif()

# The pack that Claude Desktop installs with a double-click (an MCP bundle: a zip with a manifest).
# Its tool names come from the tool list, so the two cannot drift apart.
if(WIN32)
  file(READ "${PROJECT_SOURCE_DIR}/ai/src/tool_list.cpp" _list)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/ai/src/tool_list.cpp")
  string(REPLACE "\" AK_APP_NAME \"" "${AK_APP_NAME}" _list "${_list}")
  string(REPLACE "AK_APP_NAME \"" "\"${AK_APP_NAME}" _list "${_list}")
  string(REPLACE "\" AK_APP_NAME" "${AK_APP_NAME}\"" _list "${_list}")
  string(REGEX MATCHALL "tool\\(\"[a-z_]+\", \"[^\"]+\"" _tools "${_list}")
  set(AKRITI_MCPB_TOOLS "")
  foreach(_t IN LISTS _tools)
    string(REGEX REPLACE "tool\\(\"([a-z_]+)\", \"([^\"]+)\"" "    { \"name\": \"\\1\", \"description\": \"\\2\" }" _t "${_t}")
    list(APPEND AKRITI_MCPB_TOOLS "${_t}")
  endforeach()
  list(JOIN AKRITI_MCPB_TOOLS ",\n" AKRITI_MCPB_TOOLS)
  set(_pack "${CMAKE_CURRENT_BINARY_DIR}/pack")
  configure_file(manifest.json.in "${_pack}/manifest.json" @ONLY)
  set(AKRITI_MCPB "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${AK_APP_NAME} for Claude.mcpb")
  if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(AKRITI_MCPB "${CMAKE_CURRENT_BINARY_DIR}/${AK_APP_NAME} for Claude.mcpb")
  endif()
  add_custom_command(OUTPUT "${AKRITI_MCPB}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_pack}/server"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:akriti-mcp>" "${_pack}/server/${AK_APP_SLUG}-mcp.exe"
    COMMAND ${CMAKE_COMMAND} -E chdir "${_pack}" ${CMAKE_COMMAND} -E tar cf "${AKRITI_MCPB}" --format=zip manifest.json server/${AK_APP_SLUG}-mcp.exe
    DEPENDS akriti-mcp "${_pack}/manifest.json" VERBATIM)
  add_custom_target(akriti-mcpb ALL DEPENDS "${AKRITI_MCPB}")
  install(FILES "${AKRITI_MCPB}" DESTINATION bin)
endif()
if(WIN32)
  target_sources(akriti-mcp PRIVATE ${CMAKE_SOURCE_DIR}/app/win/akriti.rc)  # file names in any script
endif()
