// Akriti's own drafting icons, drawn as lines so they stay sharp at any size.
#pragma once

#include <imgui.h>

namespace ak::app {

// ink: the main lines; accent: what the tool makes or changes.
void drawIcon(ImDrawList* dl, const char* name, ImVec2 at, float size, ImU32 ink, ImU32 accent, ImU32 wash = 0);
// The same, from a drawing given directly (the letters are explained in icons.cpp).
void drawIconText(ImDrawList* dl, const char* drawing, ImVec2 at, float size, ImU32 ink, ImU32 accent, ImU32 wash = 0);
bool hasIcon(const char* name);

}  // namespace ak::app
