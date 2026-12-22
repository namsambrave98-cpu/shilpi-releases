# Shared compiler settings for every Akriti target.
add_library(akriti_flags INTERFACE)
add_library(akriti::flags ALIAS akriti_flags)

if(MSVC)
  target_compile_options(akriti_flags INTERFACE /W3 /utf-8 /bigobj /permissive- /Zc:__cplusplus /EHsc)
  target_compile_definitions(akriti_flags INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(akriti_flags INTERFACE -Wall -Wextra -Wno-unused-parameter)
  if(MINGW)
    target_compile_options(akriti_flags INTERFACE -Wa,-mbig-obj)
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
