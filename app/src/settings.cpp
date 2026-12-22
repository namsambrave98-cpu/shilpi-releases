#include "settings.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;

namespace {
fs::path settingsFile() {
  fs::path p;
#if defined(_WIN32)
  if (const wchar_t* e = _wgetenv(L"AKRITI_HOME")) p = e;
  else if (const wchar_t* a = _wgetenv(L"LOCALAPPDATA")) p = fs::path(a) / "Akriti";
#else
  if (const char* e = std::getenv("AKRITI_HOME")) p = e;
  else if (const char* h = std::getenv("HOME")) p = fs::path(h) / ".local" / "share" / "akriti";
#endif
  else p = fs::temp_directory_path() / "akriti";
  std::error_code ec;
  fs::create_directories(p, ec);
  return p / "model-settings.txt";
}
}  // namespace

std::map<std::string, std::string> loadModelSettings() {
  std::map<std::string, std::string> out;
  std::ifstream f(settingsFile());
  std::string line;
  while (std::getline(f, line)) {
    auto eq = line.find('=');
    if (eq == std::string::npos || line.empty() || line[0] == '#') continue;
    out[line.substr(0, eq)] = line.substr(eq + 1);
  }
  return out;
}

void saveModelSettings(const std::map<std::string, std::string>& values) {
  std::ofstream f(settingsFile(), std::ios::trunc);
  f << "# Akriti Model screen settings\n";
  for (auto& [k, v] : values) f << k << '=' << v << '\n';
}

}  // namespace ak::app
