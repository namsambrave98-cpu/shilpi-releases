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
#if !defined(_WIN32)
#include <signal.h>
#include <unistd.h>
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
fs::path graphicsFile() { return settingsFolder() / "graphics.txt"; }
fs::path startingFile() { return settingsFolder() / "graphics-starting.txt"; }

long long thisProcess() {
#if defined(_WIN32)
  return static_cast<long long>(GetCurrentProcessId());
#else
  return static_cast<long long>(getpid());
#endif
}

bool processRuns(long long id) {
  if (id <= 0) return false;
#if defined(_WIN32)
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
  if (!h) return false;
  DWORD code = 0;
  const bool runs = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
  CloseHandle(h);
  return runs;
#else
  return kill(static_cast<pid_t>(id), 0) == 0;
#endif
}
}  // namespace

std::string loadGraphicsKey() {
  std::ifstream f(graphicsFile());
  std::string key;
  return f >> key ? key : std::string("auto");
}

void saveGraphicsKey(const std::string& key) {
  std::ofstream(graphicsFile(), std::ios::trunc) << key << '\n';
  std::error_code ec;
  fs::remove(startingFile(), ec);
}

bool graphicsStartFailed(const std::string& key) {
  std::ifstream f(startingFile());
  std::string noted;
  long long id = 0;
  // A copy that is still starting up has left its note too: that is no failure.
  return f >> noted >> id && noted == key && id != thisProcess() && !processRuns(id);
}

void noteGraphicsStarting(const std::string& key) {
  std::ofstream(startingFile(), std::ios::trunc) << key << ' ' << thisProcess() << '\n';
}

void noteGraphicsStarted() {
  long long id = 0;
  {
    std::ifstream f(startingFile());
    std::string noted;
    if (!(f >> noted >> id)) return;
  }
  std::error_code ec;
  if (id == thisProcess()) fs::remove(startingFile(), ec);
}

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
