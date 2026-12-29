// Pen and fingers on Windows, handed on as mouse messages, so that a drag with them draws a selection
// box or moves an object like a drag with the mouse. Left alone, Windows takes such a drag for scrolling.
//
// Pressure comes with the pen's own messages when it goes through Windows Ink. Many tablets are set not to: they
// send mouse messages and tell the pressure through Wintab, the drivers' older way in. Its library belongs to the
// tablet's driver and is there only when one is installed, so it is looked for at run time. The few things needed
// of it are declared here, as its published interface has them.
#include "pen_touch.hpp"

#include "pen_pressure.hpp"

#if defined(_WIN32)
#undef _WIN32_WINNT
#undef WINVER
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#include "fingers.hpp"

#include <windows.h>
#include <windowsx.h>

namespace ak::app {
namespace {

WNDPROC before = nullptr;
PenState state;
Fingers fingers;
WPARAM held = 0;                             // MK_ flags of the buttons down now
bool touching = false, near_ = false;        // fingers down; the pen close to the screen
UINT penButton = 0;                          // the message that lets go of the pen's button
HWND window_ = nullptr;
PenDriver driver = PenDriver::Automatic;
bool listening = false;
bool inkSeen = false;                        // a pen came through Windows Ink
float inkNow = 0;

// ---- Wintab
struct TabletContext {                       // LOGCONTEXTW
  WCHAR name[40];
  UINT options, status, locks, msgBase, device, rate;
  DWORD data, mode, move, buttonsDown, buttonsUp;
  LONG inOrg[3], inExt[3], outOrg[3], outExt[3];
  DWORD sens[3];
  BOOL sysMode;
  int sysOrg[2], sysExt[2];
  DWORD sysSens[2];
};
struct TabletAxis {
  LONG least, most;
  UINT units;
  DWORD resolution;
};
struct TabletPacket {                        // as asked for in TabletContext::data, in the interface's order
  UINT status;
  DWORD time;
  UINT pressure;
};
constexpr DWORD kStatus = 0x0002, kTime = 0x0004, kPressure = 0x0400;
constexpr UINT kPacketMessage = 0x7FF0, kNearMessage = 0x7FF5;
constexpr UINT kInverted = 0x0010, kAway = 0x0001;

struct Tablet {
  HMODULE lib = nullptr;
  bool tried = false;
  void* context = nullptr;
  float least = 0, range = 1023;
  UINT(WINAPI* info)(UINT, UINT, void*) = nullptr;
  void*(WINAPI* open)(HWND, TabletContext*, BOOL) = nullptr;
  BOOL(WINAPI* close)(void*) = nullptr;
  int(WINAPI* packets)(void*, int, void*) = nullptr;
  BOOL(WINAPI* overlap)(void*, BOOL) = nullptr;
  TabletPen pen;

  void start(HWND w) {
    if (context || !w) return;
    if (!tried) {
      tried = true;
      lib = LoadLibraryExW(L"Wintab32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      auto get = [&](const char* name) { return lib ? reinterpret_cast<void*>(GetProcAddress(lib, name)) : nullptr; };
      info = reinterpret_cast<decltype(info)>(get("WTInfoW")), open = reinterpret_cast<decltype(open)>(get("WTOpenW"));
      close = reinterpret_cast<decltype(close)>(get("WTClose")), packets = reinterpret_cast<decltype(packets)>(get("WTPacketsGet"));
      overlap = reinterpret_cast<decltype(overlap)>(get("WTOverlap"));
    }
    if (!info || !open || !close || !packets || !info(0, 0, nullptr)) return;  // no driver, or it is not running
    TabletContext c{};
    if (!info(4, 0, &c)) return;             // the context that moves the system's pointer
    c.options |= 0x0001 | 0x0004;            // go on moving it, and send messages
    c.msgBase = kPacketMessage;
    c.data = kStatus | kTime | kPressure, c.mode = 0, c.move = kStatus | kTime | kPressure;
    c.buttonsUp = c.buttonsDown;
    TabletAxis a{};
    if (info(100, 15, &a) && a.most > a.least) least = float(a.least), range = float(a.most - a.least);
    context = open(w, &c, TRUE);
    pen = {};
  }
  void stop() {
    if (context) close(context);
    context = nullptr, pen = {};
  }
  void read() {
    TabletPacket got[32];
    for (int n; context && (n = packets(context, 32, got)) > 0;) {
      const TabletPacket& p = got[n - 1];
      pen.packet((float(p.pressure) - least) / range, (p.status & kInverted) != 0, (p.status & kAway) == 0, (long long)GetTickCount64());
      if (n < 32) break;
    }
  }
};
Tablet tablet;

void choose() {
  if (listening && driver != PenDriver::WindowsInk && !(driver == PenDriver::Automatic && inkSeen)) tablet.start(window_);
  else tablet.stop();
}

LPARAM at(int x, int y) { return MAKELPARAM(x, y); }
double now() { return double(GetTickCount64()) / 1000; }

// The system's own cursor goes along, or Windows would say at once that the mouse has left the window.
void go(HWND w, int x, int y) {
  POINT p{x, y};
  ClientToScreen(w, &p);
  SetCursorPos(p.x, p.y);
  CallWindowProcW(before, w, WM_MOUSEMOVE, held, at(x, y));
}

void press(HWND w, Fingers::Button b, bool down, int x, int y) {
  const WPARAM flag = b == Fingers::Button::Left ? MK_LBUTTON : b == Fingers::Button::Right ? MK_RBUTTON : MK_MBUTTON;
  const UINT on = b == Fingers::Button::Left ? WM_LBUTTONDOWN : b == Fingers::Button::Right ? WM_RBUTTONDOWN : WM_MBUTTONDOWN;
  held = down ? held | flag : held & ~flag;
  CallWindowProcW(before, w, down ? on : on + 1, held, at(x, y));   // ...UP is the message after ...DOWN
}

LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == kPacketMessage && tablet.context) return tablet.read(), 0;
  if (m == kNearMessage && tablet.context) {
    if (!LOWORD(lp)) tablet.pen.left();
    return 0;
  }
  if (m == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE && tablet.context && tablet.overlap) tablet.overlap(tablet.context, TRUE);
  if (m == WM_LBUTTONDOWN) {             // the mouse's own (the pen's and fingers' presses go past here)
    state = {};
    if (tablet.context) tablet.read(), tablet.pen.press((long long)GetTickCount64());
  }
  if (m == WM_POINTERLEAVE) near_ = false;
  if (m == WM_MOUSELEAVE && (touching || near_)) return 0;
  if (m != WM_POINTERDOWN && m != WM_POINTERUPDATE && m != WM_POINTERUP && m != WM_POINTERCAPTURECHANGED) return CallWindowProcW(before, w, m, wp, lp);
  const UINT32 id = GET_POINTERID_WPARAM(wp);
  POINTER_INPUT_TYPE kind = PT_POINTER;
  if (!GetPointerType(id, &kind) || (kind != PT_PEN && kind != PT_TOUCH)) return CallWindowProcW(before, w, m, wp, lp);
  if (m == WM_POINTERCAPTURECHANGED) {
    if (kind == PT_TOUCH) fingers.cancel(id);
    else if (penButton) press(w, penButton == WM_RBUTTONUP ? Fingers::Button::Right : Fingers::Button::Left, false, 0, 0), penButton = 0;
    return 0;
  }
  POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  ScreenToClient(w, &p);
  if (m == WM_POINTERDOWN && GetForegroundWindow() != w) SetForegroundWindow(w);
  if (kind == PT_TOUCH) {
    fingers.move = [w](int x, int y) { go(w, x, y); };
    fingers.button = [w](Fingers::Button b, bool down, int x, int y) { press(w, b, down, x, y); };
    fingers.wheel = [w](int steps) { CallWindowProcW(before, w, WM_MOUSEWHEEL, MAKEWPARAM(0, steps), 0); };
    fingers.slack = int(8 * GetDpiForWindow(w) / 96);
    touching = m != WM_POINTERUP;
    if (m == WM_POINTERDOWN) state = {false, true, false, 1};
    if (m == WM_POINTERDOWN) fingers.down(id, p.x, p.y, now());
    else if (m == WM_POINTERUP) fingers.up(id, p.x, p.y, now());
    else if (IS_POINTER_INCONTACT_WPARAM(wp)) fingers.drag(id, p.x, p.y);
    return 0;
  }
  // The pen hovers and presses like a mouse; with its side button held it is the right button.
  near_ = true;
  if (m == WM_POINTERDOWN || (m == WM_POINTERUPDATE && IS_POINTER_INCONTACT_WPARAM(wp))) {
    POINTER_PEN_INFO info{};
    state = {true, false, false, 1};
    if (GetPointerPenInfo(id, &info)) {
      if (info.penMask & PEN_MASK_PRESSURE) state.pressure = float(info.pressure) / 1024.0f;
      state.eraser = (info.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) != 0;
    }
    if (!inkSeen) inkSeen = true, choose();
  }
  inkNow = IS_POINTER_INCONTACT_WPARAM(wp) ? state.pressure : 0;
  go(w, p.x, p.y);
  if (m == WM_POINTERDOWN && !penButton) {
    const bool side = IS_POINTER_SECONDBUTTON_WPARAM(wp);
    penButton = side ? WM_RBUTTONUP : WM_LBUTTONUP;
    press(w, side ? Fingers::Button::Right : Fingers::Button::Left, true, p.x, p.y);
  } else if (m == WM_POINTERUP && penButton) {
    press(w, penButton == WM_RBUTTONUP ? Fingers::Button::Right : Fingers::Button::Left, false, p.x, p.y);
    penButton = 0;
  }
  return 0;
}

}  // namespace

const PenState& penState() {
  static PenState told;
  told = state;
  if (!told.pen && !told.touch && tablet.context && tablet.pen.stroke) {
    tablet.read();
    told = {true, false, tablet.pen.eraser, tablet.pen.pressure};
  }
  return told;
}

void penDriver(PenDriver d) {
  if (d != driver) driver = d, tablet.stop(), choose();
}
void penListen(bool on) {
  if (on != listening) listening = on, choose();
}
PenHeard penHeard() {
  if (tablet.context && tablet.pen.at > 0) return {"Wintab", tablet.pen.pressure};
  if (inkSeen) return {"Windows Ink", inkNow};
  return {};
}

void penAndTouch(void* window) {
  const HWND w = static_cast<HWND>(window);
  window_ = w;
  // No rings and waits for press and hold, and no flicks.
  SetPropW(w, L"MicrosoftTabletPenServiceProperty", reinterpret_cast<HANDLE>(std::uintptr_t(0x00000001 | 0x00000008 | 0x00000010 | 0x00000100 | 0x00000200 | 0x00010000)));
  before = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(w, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc)));
}

void tellInWindow(void* window, const wchar_t* text) { MessageBoxW(static_cast<HWND>(window), text, L"" AK_APP_NAME, MB_OK | MB_ICONWARNING); }

}  // namespace ak::app
#else
#include <cstdlib>

namespace ak::app {
void penAndTouch(void*) {}
const PenState& penState() {
  // AKRITI_PEN_TEST=0.3: the mouse counts as a pen pressed that hard, to try the brushes without one.
  static const PenState told = [] {
    const char* p = std::getenv("AKRITI_PEN_TEST");
    return p ? PenState{true, false, false, float(std::atof(p))} : PenState{};
  }();
  return told;
}
void penDriver(PenDriver) {}
void penListen(bool) {}
PenHeard penHeard() { return penState().pen ? PenHeard{"Test", penState().pressure} : PenHeard{}; }
void tellInWindow(void*, const wchar_t*) {}
}  // namespace ak::app
#endif
