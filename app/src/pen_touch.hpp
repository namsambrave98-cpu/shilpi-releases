#pragma once

namespace ak::app {

void penAndTouch(void* window);              // the window's HWND; does nothing elsewhere

void tellInWindow(void* window, const wchar_t* text);   // a message of the system's own, for when nothing can be drawn

}  // namespace ak::app
