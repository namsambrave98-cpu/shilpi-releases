// Puts the real Lapin inside a plain window with Shilpi's own BIM screen code, for a minute, and says
// every few seconds what its window looks like. For .github/workflows/bim-frame-check.yml.
#include "lapin_screen.hpp"
#include "settings.hpp"

#include <windows.h>

#include <cstdio>

namespace ak::app {
std::filesystem::path settingsFolder() { return std::filesystem::temp_directory_path(); }
std::filesystem::path programFolder() { return std::filesystem::temp_directory_path(); }
}  // namespace ak::app

int main() {
  SetProcessDPIAware();
  WNDCLASSW wc{};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"frame-check";
  wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH));
  RegisterClassW(&wc);
  const HWND window = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"Stand-in for Shilpi", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 1020, 730,
                                      nullptr, nullptr, wc.hInstance, nullptr);
  ak::app::LapinScreen screen(window);
  const ULONGLONG start = GetTickCount64();
  ULONGLONG said = 0;
  while (GetTickCount64() - start < 60000) {
    for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) TranslateMessage(&m), DispatchMessageW(&m);
    screen.show(0, 30, 1000, 650);
    if (GetTickCount64() - said >= 5000) {
      said = GetTickCount64();
      const HWND child = FindWindowExW(window, nullptr, nullptr, nullptr);
      const LONG_PTR style = child ? GetWindowLongPtrW(child, GWL_STYLE) : 0;
      std::printf("t=%llus inside=%d title_bar=%d resize_border=%d style=%08llx\n", (said - start) / 1000, child ? 1 : 0,
                  (style & WS_CAPTION) == WS_CAPTION ? 1 : 0, style & WS_THICKFRAME ? 1 : 0, static_cast<unsigned long long>(style));
      std::fflush(stdout);
    }
    Sleep(30);
  }
  screen.finish();
  return 0;
}
