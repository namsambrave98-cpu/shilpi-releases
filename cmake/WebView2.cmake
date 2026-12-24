# Microsoft's WebView2 SDK (BSD 3-clause): the header and the small loader DLL that let the
# Sketch workspace show its page inside the window. The web view itself is part of Windows.
include(FetchContent)
FetchContent_Declare(webview2
  URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.4402.50/microsoft.web.webview2.1.0.4402.50.nupkg
  URL_HASH SHA256=ce932a5fc2e49a050839434eec3d31f8ff0b7cb8e2ffcc79cb541b256f4b1f2b
  DOWNLOAD_NAME webview2.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(webview2)
if(AKRITI_ARCH STREQUAL "arm64")
  set(AKRITI_WEBVIEW2_LOADER "${webview2_SOURCE_DIR}/build/native/arm64/WebView2Loader.dll")
else()
  set(AKRITI_WEBVIEW2_LOADER "${webview2_SOURCE_DIR}/build/native/x64/WebView2Loader.dll")
endif()
set(AKRITI_WEBVIEW2_INCLUDE "${webview2_SOURCE_DIR}/build/native/include")
set(AKRITI_WEBVIEW2_LICENSE "${webview2_SOURCE_DIR}/LICENSE.txt")
if(NOT MSVC)
  # MinGW spells this header in lower case.
  set(_shim "${CMAKE_BINARY_DIR}/webview2-shim")
  file(WRITE "${_shim}/EventToken.h" "#include <eventtoken.h>\n")
  list(APPEND AKRITI_WEBVIEW2_INCLUDE "${_shim}")
endif()
