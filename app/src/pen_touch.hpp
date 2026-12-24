#pragma once

namespace ak::app {

void penAndTouch(void* window);              // the window's HWND; does nothing elsewhere

// What is behind the left button that is down, and how hard the pen presses (1 for a mouse).
struct PenState {
  bool pen = false, touch = false, eraser = false;
  float pressure = 1;
};
const PenState& penState();

void tellInWindow(void* window, const wchar_t* text);   // a message of the system's own, for when nothing can be drawn

}  // namespace ak::app
