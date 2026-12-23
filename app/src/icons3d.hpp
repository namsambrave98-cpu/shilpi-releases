// Icons for the Model screen's toolbars, drawn as lines so they stay sharp at any size.
#pragma once

#include <imgui.h>

#include <string>

namespace ak::app {

// `name` is a command line: "Loft", "SetView Top".
void drawIcon3d(ImDrawList* dl, const std::string& name, ImVec2 at, float size, ImU32 ink, ImU32 accent);
bool hasIcon3d(const std::string& name);

}  // namespace ak::app
