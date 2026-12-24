// Putting the Akriti plug-in in Grasshopper's folder and starting Rhino, when the user presses
// the button for it. Windows only: Grasshopper on other systems is not covered.
#include "gh_setup.hpp"

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef RRF_SUBKEY_WOW6464KEY  // the headers hide it when building for Windows 7
#define RRF_SUBKEY_WOW6464KEY 0x00010000
#endif

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace ak::app::ghsetup {

namespace fs = std::filesystem;

namespace {

fs::path besideApp() {
  std::wstring p(32768, L'\0');
  p.resize(::GetModuleFileNameW(nullptr, p.data(), DWORD(p.size())));
  fs::path bin = fs::path(p).parent_path();
  std::error_code ec;
  for (auto& f : {bin / ".." / "share" / AK_APP_SLUG / "grasshopper" / "AkritiLink.gha", bin / "AkritiLink.gha"})
    if (fs::exists(f, ec)) return f;
  return {};
}

// Grasshopper's own folder for plug-ins, the one File > Special Folders > Components Folder opens.
fs::path libraries() {
  const wchar_t* a = ::_wgetenv(L"APPDATA");
  return a ? fs::path(a) / "Grasshopper" / "Libraries" : fs::path();
}

std::vector<char> bytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

std::wstring registryText(const std::wstring& key, const wchar_t* name) {
  wchar_t buf[1024];
  DWORD n = sizeof buf;
  if (::RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf, &n) != ERROR_SUCCESS)
    return {};
  return buf;
}

// The newest Rhino installed here, 8 or later.
fs::path rhino() {
  std::error_code ec;
  for (int v = 20; v >= 8; --v) {
    std::wstring key = L"SOFTWARE\\McNeel\\Rhinoceros\\" + std::to_wstring(v) + L".0\\Install";
    if (auto e = registryText(key, L"ExePath"); !e.empty() && fs::exists(e, ec)) return e;
    if (auto d = registryText(key, L"Path"); !d.empty() && fs::exists(fs::path(d) / "Rhino.exe", ec)) return fs::path(d) / "Rhino.exe";
    if (const wchar_t* pf = ::_wgetenv(L"ProgramFiles")) {
      fs::path e = fs::path(pf) / (L"Rhino " + std::to_wstring(v)) / "System" / "Rhino.exe";
      if (fs::exists(e, ec)) return e;
    }
  }
  return {};
}

}  // namespace

PlugIn plugIn() {
  fs::path from = besideApp(), to = libraries();
  if (from.empty() || to.empty()) return PlugIn::NotHere;
  std::error_code ec;
  fs::path have = to / "AkritiLink.gha";
  if (!fs::exists(have, ec)) return PlugIn::Missing;
  return bytes(have) == bytes(from) ? PlugIn::Current : PlugIn::Older;
}

std::string install() {
  fs::path from = besideApp(), to = libraries();
  if (from.empty()) return "The plug-in is missing from this copy of " AK_APP_NAME ".";
  std::error_code ec;
  fs::create_directories(to, ec);
  // Written as a new file, so it carries no mark of having been downloaded.
  auto b = bytes(from);
  std::ofstream f(to / "AkritiLink.gha", std::ios::binary | std::ios::trunc);
  f.write(b.data(), std::streamsize(b.size()));
  f.flush();
  if (!f) return "The plug-in could not be written. Close Rhino and try again.";
  return "The plug-in is in Grasshopper's folder. If Rhino is open, close it and open it again.";
}

std::string startRhino() {
  fs::path exe = rhino();
  if (exe.empty()) return "Rhino 8 or later was not found on this computer.";
  std::wstring line = L"\"" + exe.wstring() + L"\" /nosplash /runscript=\"_Grasshopper\"";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!::CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi))
    return "Rhino could not be started. Open it yourself and type Grasshopper.";
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return "Rhino is starting. " AK_APP_NAME " connects once Grasshopper has opened.";
}

}  // namespace ak::app::ghsetup

#else

namespace ak::app::ghsetup {
PlugIn plugIn() { return PlugIn::NotHere; }
std::string install() { return "Grasshopper runs in Rhino on Windows."; }
std::string startRhino() { return "Grasshopper runs in Rhino on Windows."; }
}  // namespace ak::app::ghsetup

#endif
