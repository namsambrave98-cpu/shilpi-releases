# A small download that starts quickly: ordinary optimisation, and nothing in the programs that is
# never used. Set before the bundled libraries are added, so that it counts for them too.
if(NOT MSVC AND NOT APPLE)
  set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
  set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
  add_compile_options($<$<CONFIG:Release>:-ffunction-sections> $<$<CONFIG:Release>:-fdata-sections>)
  add_link_options($<$<CONFIG:Release>:-Wl,--gc-sections>)
endif()

# Shared compiler settings for every Akriti target.
add_library(akriti_flags INTERFACE)
add_library(akriti::flags ALIAS akriti_flags)

if(MSVC)
  target_compile_options(akriti_flags INTERFACE /W3 /utf-8 /bigobj /permissive- /Zc:__cplusplus /EHsc)
  target_compile_definitions(akriti_flags INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(akriti_flags INTERFACE -Wall -Wextra -Wno-unused-parameter)
  # Undefined behaviour that clang turns into a trap (an "illegal instruction" crash on Windows on ARM):
  # refuse to build it. A shift past a 32-bit long once crashed DXF export there.
  target_compile_options(akriti_flags INTERFACE -Werror=shift-count-overflow -Werror=shift-count-negative
                                                -Werror=return-type)
  if(MINGW)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      target_compile_options(akriti_flags INTERFACE -Wa,-mbig-obj)
    endif()
    target_compile_definitions(akriti_flags INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
  endif()
endif()

# Which CPU the build targets, for the About box and the build report.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$" OR CMAKE_GENERATOR_PLATFORM MATCHES "ARM64")
  set(AKRITI_ARCH "arm64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  set(AKRITI_ARCH "x64")
else()
  set(AKRITI_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
endif()
message(STATUS "Akriti: building for ${CMAKE_SYSTEM_NAME} ${AKRITI_ARCH}")
