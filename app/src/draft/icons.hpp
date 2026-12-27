// Akriti's own drafting icons, drawn as lines so they stay sharp at any size.
#pragma once

#include <imgui.h>

namespace ak::app {

// A tool's picture, in the style that is chosen in the options.
void drawIcon(ImDrawList* dl, const char* name, ImVec2 at, float size, ImU32 ink, ImU32 accent);
// A small sign in colours of its own, such as the bulb of a layer that is on. ink: the main lines; accent: the others.
void drawMark(ImDrawList* dl, const char* name, ImVec2 at, float size, ImU32 ink, ImU32 accent);
const char* iconLetters(const char* name);   // its older drawing; null when there is none
// The same, from a drawing given directly (the letters are explained in icons.cpp).
void drawIconText(ImDrawList* dl, const char* drawing, ImVec2 at, float size, ImU32 ink, ImU32 accent, ImU32 wash = 0);
bool hasIcon(const char* name);

}  // namespace ak::app
