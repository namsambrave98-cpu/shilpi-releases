#pragma once
// The names on the buttons of the named layout, on all screens: a little smaller than the menus' letters.
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <utility>

namespace ak::app {

inline float nameSize() { return std::floor(ImGui::GetFontSize() * 16 / 17 + 0.5f); }
inline float nameWidth(const std::string& s, float size = 0) { return ImGui::GetFont()->CalcTextSizeA(size > 0 ? size : nameSize(), FLT_MAX, 0, s.c_str()).x; }

// In one line, or two that are as even as the words allow.
inline std::pair<std::string, std::string> nameLines(const std::string& s, float width) {
  if (nameWidth(s) <= width) return {s, ""};
  std::pair<std::string, std::string> best{s, ""};
  float least = nameWidth(s);
  for (std::size_t i = s.find(' '); i != std::string::npos; i = s.find(' ', i + 1)) {
    const std::string a = s.substr(0, i), b = s.substr(i + 1);
    if (const float w = std::max(nameWidth(a), nameWidth(b)); w < least) least = w, best = {a, b};
  }
  return best;
}
inline float nameNeeds(const std::string& s) {                  // the least width that two lines need
  const auto [a, b] = nameLines(s, 1);
  return std::max(nameWidth(a), nameWidth(b));
}

// A word that is still too wide is set a little smaller, and after that cut.
inline void nameLine(ImDrawList* dl, std::string s, float mid, float y, float width, ImU32 ink) {
  float size = nameSize();
  if (const float w = nameWidth(s); w > width) {
    size = std::max(size * 0.84f, size * width / w);
    if (nameWidth(s, size) > width + 1) {
      while (s.size() > 2 && nameWidth(s + "..", size) > width) s.pop_back();
      s += "..";
    }
  }
  dl->AddText(ImGui::GetFont(), size, {std::floor(mid - nameWidth(s, size) / 2 + 0.5f), std::floor(y + (nameSize() - size) / 2)}, ink, s.c_str());
}

inline void nameBelow(ImDrawList* dl, const std::string& s, ImVec2 topMid, float width, ImU32 ink) {
  const float step = nameSize() * 0.88f;
  const auto [a, b] = nameLines(s, width - 4);
  nameLine(dl, a, topMid.x, topMid.y, width - 2, ink);
  if (!b.empty()) nameLine(dl, b, topMid.x, topMid.y + step, width - 2, ink);
}

inline void nameBeside(ImDrawList* dl, const std::string& s, ImVec2 leftMid, float end, ImU32 ink) {
  dl->PushClipRect({leftMid.x, leftMid.y - nameSize()}, {end, leftMid.y + nameSize()}, true);
  dl->AddText(ImGui::GetFont(), nameSize(), {std::floor(leftMid.x), std::floor(leftMid.y - nameSize() / 2)}, ink, s.c_str());
  dl->PopClipRect();
}

// Puts the next tooltip outside the window that the last item is in: under a wide one, beside a high one.
inline void tipBeside() {
  const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize(), a = ImGui::GetItemRectMin(), screen = ImGui::GetMainViewport()->Size;
  const float gap = ImGui::GetFontSize() / 3;
  if (s.x > s.y * 2) {
    const bool right = a.x > screen.x * 0.6f;
    ImGui::SetNextWindowPos({right ? ImGui::GetItemRectMax().x : a.x, p.y + s.y + gap}, 0, {right ? 1.f : 0.f, 0});
  } else {
    const bool right = p.x + s.x / 2 > screen.x * 0.6f;
    ImGui::SetNextWindowPos({right ? p.x - gap : p.x + s.x + gap, a.y}, 0, {right ? 1.f : 0.f, 0});
  }
}

}  // namespace ak::app
