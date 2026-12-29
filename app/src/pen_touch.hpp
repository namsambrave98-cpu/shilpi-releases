#pragma once

namespace ak::app {

void penAndTouch(void* window);              // the window's HWND; does nothing elsewhere

// What is behind the left button that is down, and how hard the pen presses (1 for a mouse).
struct PenState {
  bool pen = false, touch = false, eraser = false;
  float pressure = 1;
};
const PenState& penState();

// Where pressure comes from. Automatic takes whichever of the two a pen is heard on.
enum class PenDriver { Automatic, WindowsInk, Wintab, Count };
void penDriver(PenDriver d);                 // which to listen to
void penListen(bool on);                     // Wintab is listened to only while this is on
struct PenHeard {
  const char* driver = nullptr;              // null: no pen yet
  float pressure = 0;                        // now, 0 while it hovers
};
PenHeard penHeard();

void tellInWindow(void* window, const wchar_t* text);   // a message of the system's own, for when nothing can be drawn

}  // namespace ak::app
