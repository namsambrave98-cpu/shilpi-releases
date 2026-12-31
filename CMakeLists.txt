cmake_minimum_required(VERSION 3.24)

project(Akriti
  VERSION 0.7.0
  DESCRIPTION "Open-source multi-persona CAD and BIM application"
  LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# The name people see, in this one place: windows, menus, messages, program and download names take it
# from here. (The project, its targets, the file formats and the settings folder keep their first name,
# Akriti, so that files and settings carry over.)
set(AK_APP_NAME "Design Studio")
string(TOLOWER "${AK_APP_NAME}" AK_APP_SLUG)
string(REPLACE " " "-" AK_APP_SLUG "${AK_APP_SLUG}")  # program and folder names: no spaces
add_compile_definitions(AK_APP_NAME="${AK_APP_NAME}" AK_APP_SLUG="${AK_APP_SLUG}")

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

# Windows gives a program 1 or 2 MB of stack where Linux gives 8, and the geometry kernel goes deep:
# some commands ran out of it and took the program down.
if(MINGW OR (WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT MSVC))
  add_link_options("LINKER:--stack,16777216")
elseif(MSVC)
  add_link_options(/STACK:16777216)
endif()
# MinGW's GCC assumes that a template function it compiled is the copy the linker keeps, and leaves
# values in registers that another file's copy overwrites. The nester, built at -O3, crashed this way
# in the shared random number generator.
if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options(-fno-ipa-ra)
endif()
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
file(COPY share/words DESTINATION "${CMAKE_BINARY_DIR}/share/${AK_APP_SLUG}")

foreach(_part "" "-cli" "-mcp")
  if(TARGET akriti${_part})
    set_target_properties(akriti${_part} PROPERTIES OUTPUT_NAME "${AK_APP_SLUG}${_part}")
  endif()
endforeach()

include(AkritiInstall)
