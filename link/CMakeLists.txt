# akriti_link: connections to other programs on this computer. Kept out of akriti_core,
# which never touches the operating system.
find_package(Threads REQUIRED)
add_library(akriti_link STATIC src/loopback.cpp src/grasshopper.cpp
  src/lapin.cpp src/lapin_session.cpp src/lapin_commands.cpp
  src/bim_make.cpp src/bim_background.cpp src/bim_drawings.cpp src/bim_families.cpp src/bim_openings.cpp
  src/bim_sheets.cpp src/bim_library.cpp)
add_library(akriti::link ALIAS akriti_link)
target_include_directories(akriti_link PUBLIC include)
target_link_libraries(akriti_link PUBLIC akriti::core Threads::Threads PRIVATE nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(akriti_link PRIVATE ws2_32)
endif()
