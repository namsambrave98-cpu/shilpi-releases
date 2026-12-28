#include "lapin_screen.hpp"

#include "settings.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <tlhelp32.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#endif

namespace ak::app {

#if defined(_WIN32)

namespace fs = std::filesystem;

struct LapinScreen::Side {
  HWND parent = nullptr;
  HWND child = nullptr;
  LONG_PTR style = 0;  // what Lapin's window had before it came in
  HANDLE process = nullptr;
  DWORD pid = 0;
  fs::path exe;

  // LAPIN_EXE; the BIM add-on beside Design Studio (the offline setup) or downloaded (bim_addon.cpp); else Lapin's own install.
  static fs::path find() {
    std::error_code ec;
    if (const wchar_t* named = _wgetenv(L"LAPIN_EXE"); named && fs::exists(named, ec)) return named;
    for (const fs::path& root : {programFolder().parent_path() / "bim", programFolder() / "bim", settingsFolder() / "bim"})
      if (auto p = root / "Lapin" / "Lapin.exe"; fs::exists(p, ec)) return p;
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA"))
      if (auto p = fs::path(local) / "Lapin" / "Lapin.exe"; fs::exists(p, ec)) return p;
    return {};
  }

  // Each of Lapin's engines leaves %APPDATA%\ro.ciuntucbimstudio.lapin\hosts\host-<pid>.json with its port.
  // Ours is the one whose engine was started by the Lapin we started.
  int port() const {
    const wchar_t* roaming = _wgetenv(L"APPDATA");
    if (!roaming || !process) return 0;
    std::vector<DWORD> children;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL more = Process32FirstW(snap, &e); more; more = Process32NextW(snap, &e))
      if (e.th32ParentProcessID == pid) children.push_back(e.th32ProcessID);
    CloseHandle(snap);
    std::error_code ec;
    for (DWORD child : children) {
      const fs::path file = fs::path(roaming) / "ro.ciuntucbimstudio.lapin" / "hosts" / ("host-" + std::to_string(child) + ".json");
      std::ifstream in(file);
      const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
      const auto at = text.find("\"port\"");
      if (at == std::string::npos) continue;
      const auto colon = text.find(':', at);
      if (colon != std::string::npos) return std::atoi(text.c_str() + colon + 1);
    }
    return 0;
  }

  bool alive() const { return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT; }

  void forget() {
    if (process) CloseHandle(process);
    process = nullptr, child = nullptr, pid = 0;
  }

  bool start() {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring line = L"\"" + exe.wstring() + L"\"";
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    process = pi.hProcess, pid = pi.dwProcessId;
    return true;
  }

  // Lapin's main window: the largest visible one of its own that stands alone.
  HWND window() const {
    struct Best {
      DWORD pid;
      HWND found = nullptr;
      long long area = 0;
    } best{pid};
    EnumWindows(
        [](HWND h, LPARAM p) -> BOOL {
          auto& b = *reinterpret_cast<Best*>(p);
          DWORD owner = 0;
          GetWindowThreadProcessId(h, &owner);
          RECT r;
          if (owner != b.pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER) || !GetWindowTextLengthW(h) || !GetWindowRect(h, &r)) return TRUE;
          const long long area = static_cast<long long>(r.right - r.left) * (r.bottom - r.top);
          if (area > b.area) b.area = area, b.found = h;
          return TRUE;
        },
        reinterpret_cast<LPARAM>(&best));
    return best.found;
  }

  // No title bar or border of its own. Lapin's window library puts them back whenever it thinks the
  // window's state changed (Lapin starts maximised, then is sized to fit here), so this is checked
  // every frame and not only done on the way in.
  void keepPlain() {
    constexpr LONG_PTR frame = WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_MAXIMIZE | WS_MINIMIZE;
    constexpr LONG_PTR edges = WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_DLGMODALFRAME;
    if (GetAncestor(child, GA_PARENT) != parent) SetParent(child, parent);
    const LONG_PTR now = GetWindowLongPtrW(child, GWL_STYLE), extra = GetWindowLongPtrW(child, GWL_EXSTYLE);
    const LONG_PTR plain = (now & ~frame) | WS_CHILD;
    if (now == plain && !(extra & edges)) return;
    SetWindowLongPtrW(child, GWL_STYLE, plain);
    SetWindowLongPtrW(child, GWL_EXSTYLE, extra & ~edges);
    SetWindowPos(child, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  }

  void take(HWND h) {
    child = h;
    style = GetWindowLongPtrW(h, GWL_STYLE);
    ShowWindow(h, SW_RESTORE);
    SetWindowLongPtrW(parent, GWL_STYLE, GetWindowLongPtrW(parent, GWL_STYLE) | WS_CLIPCHILDREN);
    SetWindowLongPtrW(h, GWL_STYLE, (style & ~static_cast<LONG_PTR>(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | WS_CHILD);
    SetParent(h, parent);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
  }
};

LapinScreen::LapinScreen(void* window) : side_(std::make_unique<Side>()) {
  side_->parent = static_cast<HWND>(window);
  side_->exe = Side::find();
}

LapinScreen::~LapinScreen() { finish(); }

bool LapinScreen::installed() const { return !side_->exe.empty(); }

void LapinScreen::look() {
  if (side_->exe.empty()) side_->exe = Side::find();
}

int LapinScreen::enginePort() const { return side_->port(); }

bool LapinScreen::running() const { return side_->alive() && side_->child && IsWindow(side_->child); }

void LapinScreen::show(int x, int y, int w, int h) {
  Side& s = *side_;
  if (s.process && !s.alive()) s.forget();  // closed from its own File menu: opened again
  if (!s.process) {
    if (!s.start()) {
      trouble_ = "Windows would not start Lapin.";
      return;
    }
    trouble_ = "Opening Lapin...";
  }
  if (!s.child || !IsWindow(s.child)) {
    s.child = nullptr;
    if (HWND found = s.window()) s.take(found), trouble_.clear();
    else return;
  }
  SetWindowPos(s.child, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  s.keepPlain();
}

void LapinScreen::hide() {
  if (running() && IsWindowVisible(side_->child)) {
    ShowWindow(side_->child, SW_HIDE);
    SetFocus(side_->parent);
  }
}

void LapinScreen::takeKeys() {
  if (running()) SetFocus(side_->parent);
}

void LapinScreen::giveKeys() {
  if (running()) SetFocus(side_->child);
}

void LapinScreen::finish() {
  Side& s = *side_;
  if (running()) {  // back on its own, so that it can ask about unsaved work
    SetParent(s.child, nullptr);
    SetWindowLongPtrW(s.child, GWL_STYLE, s.style);
    SetWindowPos(s.child, nullptr, 80, 80, 1200, 800, SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    PostMessageW(s.child, WM_CLOSE, 0, 0);
  }
  s.forget();
}

#else

struct LapinScreen::Side {};
LapinScreen::LapinScreen(void*) {}
LapinScreen::~LapinScreen() = default;
bool LapinScreen::installed() const { return false; }
void LapinScreen::look() {}
int LapinScreen::enginePort() const { return 0; }
bool LapinScreen::running() const { return false; }
void LapinScreen::show(int, int, int, int) {}
void LapinScreen::hide() {}
void LapinScreen::takeKeys() {}
void LapinScreen::giveKeys() {}
void LapinScreen::finish() {}

#endif

}  // namespace ak::app
