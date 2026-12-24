#include "settings.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace ak::app {

namespace fs = std::filesystem;

fs::path settingsFolder() {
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
  return p;
}

fs::path programFolder() {
#if defined(_WIN32)
  wchar_t b[4096];
  DWORD n = GetModuleFileNameW(nullptr, b, 4096);
  return fs::path(std::wstring(b, n)).parent_path();
#elif defined(__APPLE__)
  char b[4096];
  uint32_t n = sizeof b;
  return _NSGetExecutablePath(b, &n) == 0 ? fs::weakly_canonical(b).parent_path() : fs::path();
#else
  std::error_code ec;
  return fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

void systemBeep() {
#if defined(_WIN32)
  MessageBeep(MB_ICONASTERISK);
#endif
}

namespace {
fs::path settingsFile() { return settingsFolder() / "model-settings.txt"; }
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
  f << "# " AK_APP_NAME " Model screen settings\n";
  for (auto& [k, v] : values) f << k << '=' << v << '\n';
}

}  // namespace ak::app
