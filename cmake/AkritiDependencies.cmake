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
  FetchContent_Declare(opennurbs
    GIT_REPOSITORY https://github.com/mcneel/opennurbs.git
    GIT_TAG        3f83e25d9f65bae2bf2a476ad73d7161796f2e6c
    GIT_SHALLOW    FALSE)
  FetchContent_MakeAvailable(opennurbs)
  set(BUILD_TESTING ${_akriti_saved_testing})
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

# --- WebGPU through wgpu-native (MIT or Apache 2.0) ------------------------
if(AKRITI_BUILD_RENDER)
  include(WgpuNative)
  # stb_image_write (public domain / MIT) for PNG snapshots.
  FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        21866938dc8288aec83f31bb02e655a0d3847cd7)
  FetchContent_MakeAvailable(stb)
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
