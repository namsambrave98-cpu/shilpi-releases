# Third-party dependencies. Every one is open source with a licence that allows
# free use on any number of machines; see THIRD_PARTY_LICENSES.md.
#
# Large libraries (OpenCASCADE, Python) come from the system or vcpkg.
# Small ones (Dear ImGui, openNURBS, doctest, stb) are fetched at pinned commits.
# wgpu-native is downloaded as an official prebuilt release for the target platform.

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# --- OpenCASCADE (LGPL 2.1 with exception) - always linked dynamically ------
find_package(OpenCASCADE REQUIRED CONFIG)
message(STATUS "Akriti: OpenCASCADE ${OpenCASCADE_VERSION} from ${OpenCASCADE_DIR}")
if(MINGW)
  # Cross-built Windows folder: put OpenCASCADE's DLLs and the MinGW runtime next to
  # the programs so the bin folder runs as it is (and installs as one folder).
  file(GLOB AKRITI_MINGW_RUNTIME "${OpenCASCADE_BINARY_DIR}/*.dll")
  execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libstdc++-6.dll OUTPUT_VARIABLE _rt1 OUTPUT_STRIP_TRAILING_WHITESPACE)
  execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libgcc_s_seh-1.dll OUTPUT_VARIABLE _rt2 OUTPUT_STRIP_TRAILING_WHITESPACE)
  find_file(_rt3 libwinpthread-1.dll PATHS ${CMAKE_FIND_ROOT_PATH}/lib ${CMAKE_FIND_ROOT_PATH}/bin NO_DEFAULT_PATH)
  # llvm-mingw (clang, libc++) keeps its runtime DLLs in <triple>/bin.
  foreach(_name libc++.dll libunwind.dll)
    if(EXISTS "${CMAKE_FIND_ROOT_PATH}/bin/${_name}")
      list(APPEND AKRITI_MINGW_RUNTIME "${CMAKE_FIND_ROOT_PATH}/bin/${_name}")
    endif()
  endforeach()
  foreach(_rt IN ITEMS "${_rt1}" "${_rt2}" "${_rt3}")
    if(EXISTS "${_rt}")
      list(APPEND AKRITI_MINGW_RUNTIME "${_rt}")
    endif()
  endforeach()
  file(COPY ${AKRITI_MINGW_RUNTIME} DESTINATION "${CMAKE_BINARY_DIR}/bin")
endif()
set(AKRITI_OCCT_LIBS
  TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim
  TKBO TKBool TKFillet TKOffset TKShHealing TKMesh TKHLR TKFeat)
# Data exchange toolkits were renamed in OCCT 7.8 (TKSTEP -> TKDESTEP ...).
if(TARGET TKDESTEP)
  list(APPEND AKRITI_OCCT_LIBS TKDESTEP TKDEIGES TKDESTL TKDE TKXSBase TKXCAF TKLCAF TKCAF TKCDF)
else()
  list(APPEND AKRITI_OCCT_LIBS TKSTEP TKSTEPBase TKSTEPAttr TKSTEP209 TKIGES TKSTL TKXSBase TKXCAF TKLCAF TKCAF TKCDF)
endif()

# --- nlohmann/json (MIT) for the native .akr document format -------------
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(nlohmann_json)

# --- openNURBS (MIT) for .3dm files ----------------------------------------
if(AKRITI_WITH_3DM)
  set(OPENNURBS_BUILD_STATIC ON CACHE BOOL "" FORCE)
  set(_akriti_saved_testing ${BUILD_TESTING})
  set(BUILD_TESTING OFF)
  if(NOT MINGW)
    FetchContent_Declare(opennurbs
      GIT_REPOSITORY https://github.com/mcneel/opennurbs.git
      GIT_TAG        3f83e25d9f65bae2bf2a476ad73d7161796f2e6c
      GIT_SHALLOW    FALSE)
    FetchContent_MakeAvailable(opennurbs)
  else()
    # openNURBS targets MSVC on Windows. For MinGW-w64 we download it without
    # building, patch a copy (never the original), and build that copy.
    FetchContent_Declare(opennurbs
      GIT_REPOSITORY https://github.com/mcneel/opennurbs.git
      GIT_TAG        3f83e25d9f65bae2bf2a476ad73d7161796f2e6c
      GIT_SHALLOW    FALSE
      SOURCE_SUBDIR  akriti-do-not-build)
    FetchContent_MakeAvailable(opennurbs)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(_akriti_on_copy "${CMAKE_BINARY_DIR}/_deps/opennurbs-mingw")
    if(NOT EXISTS "${_akriti_on_copy}/CMakeLists.txt")
      file(COPY "${opennurbs_SOURCE_DIR}/" DESTINATION "${_akriti_on_copy}" PATTERN ".git" EXCLUDE)
      execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/cmake/patches/patch_opennurbs_mingw.py" "${_akriti_on_copy}"
        RESULT_VARIABLE _akriti_on_rc)
      if(NOT _akriti_on_rc EQUAL 0)
        file(REMOVE_RECURSE "${_akriti_on_copy}")
        message(FATAL_ERROR "Could not patch openNURBS for MinGW")
      endif()
    endif()
    set(AKRITI_OPENNURBS_COMPAT_HEADER "${PROJECT_SOURCE_DIR}/cmake/patches/opennurbs_mingw_compat.h")
    add_subdirectory("${_akriti_on_copy}" "${CMAKE_BINARY_DIR}/_deps/opennurbs-mingw-build")
  endif()
  set(BUILD_TESTING ${_akriti_saved_testing})
endif()

# --- OpenSKP (MIT) for SketchUp .skp files, with miniz (MIT) for the zip inside them. --------
# Its reader is built here as a library of our own: its own build file also makes exporters we don't
# need and fetches more libraries for them. The writer (create.cpp) is only used by the tests.
FetchContent_Declare(openskp
  GIT_REPOSITORY https://github.com/iamahsanmehmood/openskp.git
  GIT_TAG        dbaf1b1aea0a63c32a79bb1e37902e4e3b2515ed
  SOURCE_SUBDIR  akriti-do-not-build)
FetchContent_Declare(skp_miniz
  GIT_REPOSITORY https://github.com/richgel999/miniz.git
  GIT_TAG        77d0dce8627735138c51770d1799a1ef48f2117d
  SOURCE_SUBDIR  akriti-do-not-build)
FetchContent_MakeAvailable(openskp skp_miniz)
set(_skp "${openskp_SOURCE_DIR}/packages/cpp")
set(_skp_gen "${CMAKE_BINARY_DIR}/_deps/openskp-gen")
file(WRITE "${_skp_gen}/openskp/export.hpp.in" "#pragma once\n#define OPENSKP_EXPORT\n")
configure_file("${_skp_gen}/openskp/export.hpp.in" "${_skp_gen}/openskp/export.hpp" COPYONLY)
file(WRITE "${_skp_gen}/miniz_export.h.in" "#pragma once\n#define MINIZ_EXPORT\n")
configure_file("${_skp_gen}/miniz_export.h.in" "${_skp_gen}/miniz_export.h" COPYONLY)
set(_skp_sources)
foreach(_name core create curves earcut errors face_groups geometry glb_textures instanced_scene legacy model
    observability pages_dimensions parser scene tlv transforms triangulator vff)
  list(APPEND _skp_sources "${_skp}/src/${_name}.cpp")
endforeach()
add_library(akriti_skp STATIC ${_skp_sources}
  ${skp_miniz_SOURCE_DIR}/miniz.c ${skp_miniz_SOURCE_DIR}/miniz_tdef.c
  ${skp_miniz_SOURCE_DIR}/miniz_tinfl.c ${skp_miniz_SOURCE_DIR}/miniz_zip.c)
target_compile_features(akriti_skp PUBLIC cxx_std_17)
target_include_directories(akriti_skp SYSTEM PUBLIC "${_skp}/include" "${_skp_gen}")
target_include_directories(akriti_skp PRIVATE "${_skp}/src")
target_include_directories(akriti_skp SYSTEM PRIVATE "${_skp}/third_party/stb" ${skp_miniz_SOURCE_DIR})
target_compile_definitions(akriti_skp PUBLIC OPENSKP_STATIC_DEFINE OPENSKP_ENABLE_GLTF=0 OPENSKP_ENABLE_FRAGMENTS=0)
if(MSVC)
  target_compile_options(akriti_skp PRIVATE /w /bigobj)
  target_compile_definitions(akriti_skp PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(akriti_skp PRIVATE -w)
endif()

# --- Python (PSF licence) and pybind11 (BSD) --------------------------------
if(AKRITI_BUILD_PYTHON)
  find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter Development.Embed Development.Module)
  find_package(pybind11 CONFIG QUIET)
  if(NOT pybind11_FOUND)
    FetchContent_Declare(pybind11
      GIT_REPOSITORY https://github.com/pybind/pybind11.git
      GIT_TAG        v2.13.6)
    FetchContent_MakeAvailable(pybind11)
  endif()
endif()

# --- stb (public domain / MIT): image reading (Heightfield), PNG snapshots, TrueType fonts, PDF compression ---
FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG        21866938dc8288aec83f31bb02e655a0d3847cd7)
FetchContent_MakeAvailable(stb)

# --- WebGPU through wgpu-native (MIT or Apache 2.0) ------------------------
if(AKRITI_BUILD_RENDER)
  include(WgpuNative)
endif()

# --- Desktop shell: GLFW (zlib) and Dear ImGui (MIT) ------------------------
if(AKRITI_BUILD_APP AND AKRITI_BUILD_RENDER)
  find_package(glfw3 3.4 CONFIG QUIET)
  if(NOT glfw3_FOUND)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
      GIT_REPOSITORY https://github.com/glfw/glfw.git
      GIT_TAG        3.4)
    FetchContent_MakeAvailable(glfw)
  endif()
  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        59cd7cafc206d694cc0564d440778af9940ab4be)
  FetchContent_MakeAvailable(imgui)
endif()

# --- doctest (MIT) for unit tests -------------------------------------------
if(AKRITI_BUILD_TESTS)
  FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.4.12)
  FetchContent_GetProperties(doctest)
  if(NOT doctest_POPULATED)
    FetchContent_Populate(doctest)
  endif()
endif()

# --- QuickJS-ng (MIT): the script language of the AI tools and the command line. Only the language itself: without
# its library of file and system functions, so a script reaches nothing but what Akriti gives it. ---
FetchContent_Declare(quickjs
  URL https://github.com/quickjs-ng/quickjs/archive/refs/tags/v0.18.0.tar.gz
  URL_HASH SHA256=28bcd89aa3683fd2a946537e5ce3f11cc46b5cbf3383c7561aaef3df5ff9f1dd
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR akriti-do-not-build)
FetchContent_MakeAvailable(quickjs)
add_library(akriti_js STATIC ${quickjs_SOURCE_DIR}/quickjs.c ${quickjs_SOURCE_DIR}/dtoa.c
  ${quickjs_SOURCE_DIR}/libregexp.c ${quickjs_SOURCE_DIR}/libunicode.c)
target_include_directories(akriti_js SYSTEM PUBLIC ${quickjs_SOURCE_DIR})
target_compile_definitions(akriti_js PRIVATE _GNU_SOURCE QUICKJS_NG_BUILD)
set_target_properties(akriti_js PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
if(MSVC)
  target_compile_options(akriti_js PRIVATE /w /std:c11 /experimental:c11atomics)
else()
  target_compile_options(akriti_js PRIVATE -w -fwrapv -funsigned-char)
endif()
if(UNIX)
  target_link_libraries(akriti_js PUBLIC m)
endif()
