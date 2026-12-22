# Downloads the official wgpu-native prebuilt release for the target platform
# and exposes it as the imported target  wgpu::native  (shared library).
#
# wgpu-native is MIT or Apache 2.0. It gives one WebGPU API (webgpu.h) over
# Direct3D 12 on Windows (x64 and ARM64), Metal on macOS and iOS, and Vulkan on
# Linux and Android. Set AKRITI_WGPU_DIR to use a local copy instead.

set(AKRITI_WGPU_VERSION "v29.0.1.1" CACHE STRING "wgpu-native release tag")
set(AKRITI_WGPU_DIR "" CACHE PATH "Use an unpacked wgpu-native release from this folder")

# Platform name and SHA-256 of each archive at v29.0.1.1.
set(_wgpu_hash_linux-x86_64        95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a)
set(_wgpu_hash_linux-aarch64       015fcdf1dbae82e614a783cc38017e5399ae0927a889fe9b69c9b664bc61b47a)
set(_wgpu_hash_macos-aarch64       a5797a37b1adf720bcd5dcffb291edbbd5b7b14be0a3874c28e6393a655a7a3e)
set(_wgpu_hash_windows-x86_64-msvc 7e67d7445c42aeb85e30f88930fd8d7d83ee769e3390aeb1ada75ebf3cf78132)
set(_wgpu_hash_windows-aarch64-msvc 4a876421a8c1e5fe72f849b3722214280fe485cb1c56f77f8b0c82414be5b29f)
set(_wgpu_hash_windows-x86_64-gnu  d471e3614733c1d4ddd61bfd19868356477d0d37bf531bf8c6cb64a7f579bd2a)

if(AKRITI_ARCH STREQUAL "arm64")
  set(_wgpu_cpu "aarch64")
else()
  set(_wgpu_cpu "x86_64")
endif()

if(WIN32)
  if(MSVC)
    set(_wgpu_platform "windows-${_wgpu_cpu}-msvc")
  elseif(_wgpu_cpu STREQUAL "aarch64")
    # No MinGW release for Windows on ARM: build wgpu-native for
    # aarch64-pc-windows-gnullvm and point AKRITI_WGPU_DIR at it (docs/BUILDING.md).
    # The MSVC release works too but needs the Visual C++ runtime installed.
    set(_wgpu_platform "windows-aarch64-msvc")
    if(NOT AKRITI_WGPU_DIR)
      message(WARNING "Using the MSVC wgpu-native for a MinGW ARM64 build; it needs VCRUNTIME140.dll on the target")
    endif()
  else()
    set(_wgpu_platform "windows-${_wgpu_cpu}-gnu")
  endif()
elseif(APPLE)
  set(_wgpu_platform "macos-${_wgpu_cpu}")
else()
  set(_wgpu_platform "linux-${_wgpu_cpu}")
endif()

if(AKRITI_WGPU_DIR)
  set(_wgpu_root "${AKRITI_WGPU_DIR}")
else()
  set(_wgpu_url "https://github.com/gfx-rs/wgpu-native/releases/download/${AKRITI_WGPU_VERSION}/wgpu-${_wgpu_platform}-release.zip")
  set(_wgpu_hash_arg "")
  if(AKRITI_WGPU_VERSION STREQUAL "v29.0.1.1" AND DEFINED _wgpu_hash_${_wgpu_platform})
    set(_wgpu_hash_arg URL_HASH SHA256=${_wgpu_hash_${_wgpu_platform}})
  endif()
  FetchContent_Declare(wgpu_native_bin URL "${_wgpu_url}" ${_wgpu_hash_arg} DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(wgpu_native_bin)
  set(_wgpu_root "${wgpu_native_bin_SOURCE_DIR}")
endif()
message(STATUS "Akriti: wgpu-native ${AKRITI_WGPU_VERSION} (${_wgpu_platform}) at ${_wgpu_root}")

add_library(wgpu_native SHARED IMPORTED GLOBAL)
add_library(wgpu::native ALIAS wgpu_native)
target_include_directories(wgpu_native INTERFACE "${_wgpu_root}/include" "${_wgpu_root}/include/webgpu")
if(WIN32)
  if(NOT MSVC AND EXISTS "${_wgpu_root}/lib/libwgpu_native.dll.a")
    set(_wgpu_implib "${_wgpu_root}/lib/libwgpu_native.dll.a")
  else()
    set(_wgpu_implib "${_wgpu_root}/lib/wgpu_native.dll.lib")
  endif()
  set_target_properties(wgpu_native PROPERTIES
    IMPORTED_LOCATION "${_wgpu_root}/lib/wgpu_native.dll"
    IMPORTED_IMPLIB   "${_wgpu_implib}")
  set(AKRITI_WGPU_RUNTIME "${_wgpu_root}/lib/wgpu_native.dll")
elseif(APPLE)
  set_target_properties(wgpu_native PROPERTIES IMPORTED_LOCATION "${_wgpu_root}/lib/libwgpu_native.dylib"
                                               IMPORTED_SONAME "@rpath/libwgpu_native.dylib")
  set(AKRITI_WGPU_RUNTIME "${_wgpu_root}/lib/libwgpu_native.dylib")
  target_link_libraries(wgpu_native INTERFACE "-framework Metal" "-framework QuartzCore" "-framework CoreFoundation")
else()
  set_target_properties(wgpu_native PROPERTIES IMPORTED_LOCATION "${_wgpu_root}/lib/libwgpu_native.so"
                                               IMPORTED_NO_SONAME TRUE)
  set(AKRITI_WGPU_RUNTIME "${_wgpu_root}/lib/libwgpu_native.so")
endif()

# Copy the runtime library next to the executables so the app starts from the build folder.
file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
file(COPY "${AKRITI_WGPU_RUNTIME}" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
