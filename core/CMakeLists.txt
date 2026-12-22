# akriti_core: the headless geometry, document, command and file layer.
# It must never include a windowing, GPU or operating-system header, and never
# use CPU-specific intrinsics, so it builds unchanged for x64 and ARM64
# (checked by tools/check_core_portability.py in CI).
add_library(akriti_core
  src/types.cpp
  src/document.cpp
  src/naming.cpp
  src/geometry.cpp
  src/tessellate.cpp
  src/commands.cpp
  src/builtin_commands.cpp
  src/io.cpp
  src/io_3dm.cpp
  src/version.cpp
)
add_library(akriti::core ALIAS akriti_core)
target_include_directories(akriti_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
  PRIVATE src)
target_include_directories(akriti_core SYSTEM PUBLIC ${OpenCASCADE_INCLUDE_DIR})
target_link_libraries(akriti_core
  PUBLIC ${AKRITI_OCCT_LIBS} akriti::flags
  PRIVATE nlohmann_json::nlohmann_json)
if(AKRITI_WITH_3DM)
  # openNURBS's bundled zlib calls back into openNURBS for memory, so on GNU-style
  # linkers the two static libraries must be scanned as a group.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE AND NOT MSVC)
    target_link_libraries(akriti_core PRIVATE "$<LINK_GROUP:RESCAN,OpenNURBS,zlib>")
  else()
    target_link_libraries(akriti_core PRIVATE OpenNURBS)
  endif()
  target_compile_definitions(akriti_core PRIVATE AKRITI_HAVE_3DM=1)
endif()
target_compile_definitions(akriti_core PRIVATE
  AKRITI_VERSION="${PROJECT_VERSION}"
  AKRITI_PLATFORM="${CMAKE_SYSTEM_NAME}"
  AKRITI_ARCH_NAME="${AKRITI_ARCH}"
  AKRITI_OCCT_VERSION="${OpenCASCADE_VERSION}")
set_target_properties(akriti_core PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
