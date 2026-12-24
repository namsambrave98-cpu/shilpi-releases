cmake_minimum_required(VERSION 3.24)

project(Akriti
  VERSION 0.1.0
  DESCRIPTION "Open-source multi-persona CAD and BIM application"
  LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(AKRITI_BUILD_APP     "Build the desktop application (GLFW + Dear ImGui + WebGPU)" ON)
option(AKRITI_BUILD_RENDER  "Build the WebGPU render engine" ON)
option(AKRITI_BUILD_PYTHON  "Embed Python scripting and build the akriti Python module" ON)
option(AKRITI_BUILD_TESTS   "Build unit tests" ON)
option(AKRITI_WITH_3DM      "Read and write Rhino .3dm files through openNURBS" ON)

# Put every binary and DLL in one folder so the app runs straight from the build tree.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

include(AkritiCompilerFlags)
include(AkritiDependencies)

# The version the app reports and compares when looking for updates.
set(AKRITI_APP_VERSION "${PROJECT_VERSION}" CACHE STRING "version of this build")
add_subdirectory(core)
add_subdirectory(ai)
add_subdirectory(mcp)
if(AKRITI_BUILD_RENDER)
  add_subdirectory(render)
endif()
if(AKRITI_BUILD_PYTHON)
  add_subdirectory(python)
endif()
add_subdirectory(link)
add_subdirectory(cli)
if(AKRITI_BUILD_APP AND AKRITI_BUILD_RENDER)
  add_subdirectory(app)
endif()
if(AKRITI_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# The word list for the spelling check, where the app looks for it from the build folder too.
file(COPY share/words DESTINATION "${CMAKE_BINARY_DIR}/share/akriti")

include(AkritiInstall)
