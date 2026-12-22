// Where tests write files: <system temp>/akriti-tests (or $AKRITI_TEST_TMP), worked out
// at run time so the test programs work on any machine, not only the one that built them.
#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

inline std::string akriti_test_tmp() {
  static const std::string dir = [] {
    std::filesystem::path p;
    if (const char* e = std::getenv("AKRITI_TEST_TMP")) p = e;
    else p = std::filesystem::temp_directory_path() / "akriti-tests";
    std::filesystem::create_directories(p);
    return p.generic_string();
  }();
  return dir;
}
#define AKRITI_TEST_TMP (akriti_test_tmp())
