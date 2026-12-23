#pragma once
#include <imgui.h>

#include <string>

namespace ak::app {

struct Chord {                               // "Ctrl+Shift+E" in its parts; no key when it cannot be read
  ImGuiKey key = ImGuiKey_None;
  bool ctrl = false, shift = false, alt = false;
  bool pressed() const;                      // in this frame
};
struct Shortcut {
  std::string chord, command, about;
};
Chord parseChord(const std::string& s);
std::string chordNow();                      // the keys being pressed in this frame, or ""

}  // namespace ak::app
