// Puts the icons of icon_art on the screen: each is made once for its size and kept in the letters' texture.
#pragma once

#include <imgui.h>

#include <cstdint>
#include <string>

#include "icon_art.hpp"

namespace ak::app::art {

// How the icons look everywhere, on the 3D, BIM and drafting screens alike. `accent` is 0xRRGGBB in place of the blue, 0 keeps it.
void setLook(Style style, std::uint32_t accent);
Style look();

// False when there is nothing to draw for that name. Whether the ground is light or dark is told by `ink`.
bool draw(ImDrawList* dl, const std::string& name, const char* old, ImVec2 at, float size, ImU32 ink);
bool drawIn(ImDrawList* dl, Style style, const std::string& name, const char* old, ImVec2 at, float size, ImU32 ink);

}  // namespace ak::app::art
