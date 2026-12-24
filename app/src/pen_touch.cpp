// Pen and fingers on Windows, handed on as mouse messages, so that a drag with them draws a selection
// box or moves an object like a drag with the mouse. Left alone, Windows takes such a drag for scrolling.
#include "pen_touch.hpp"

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
  if (m == WM_LBUTTONDOWN) state = {};   // the mouse's own (the pen's and fingers' presses go past here)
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
  }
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

const PenState& penState() { return state; }

void penAndTouch(void* window) {
  const HWND w = static_cast<HWND>(window);
  // No rings and waits for press and hold, and no flicks.
  SetPropW(w, L"MicrosoftTabletPenServiceProperty", reinterpret_cast<HANDLE>(std::uintptr_t(0x00000001 | 0x00000008 | 0x00000010 | 0x00000100 | 0x00000200 | 0x00010000)));
  before = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(w, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc)));
}

void tellInWindow(void* window, const wchar_t* text) { MessageBoxW(static_cast<HWND>(window), text, L"" AK_APP_NAME, MB_OK | MB_ICONWARNING); }

}  // namespace ak::app
#else
namespace ak::app {
void penAndTouch(void*) {}
const PenState& penState() {
  static const PenState none;
  return none;
}
void tellInWindow(void*, const wchar_t*) {}
}  // namespace ak::app
#endif
