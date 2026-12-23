#pragma once
// The box drawn while objects are picked by dragging, the same on every screen. Dragged to the right:
// a window, solid blue, which takes what is wholly inside. Dragged to the left: crossing, dashed
// green, which also takes what it touches. The two corners may come in any order.
#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

inline void drawPickBox(ImDrawList* dl, ImVec2 a, ImVec2 b, bool crossing, float scale) {
  // ImGui draws nothing for a rectangle whose second corner lies left of or above its first.
  const ImVec2 lo{std::min(a.x, b.x), std::min(a.y, b.y)}, hi{std::max(a.x, b.x), std::max(a.y, b.y)};
  dl->AddRectFilled(lo, hi, crossing ? IM_COL32(60, 190, 80, 45) : IM_COL32(60, 120, 240, 45));
  const ImU32 ink = crossing ? IM_COL32(20, 150, 50, 255) : IM_COL32(40, 100, 235, 255);
  const float thick = std::max(1.f, std::round(1.5f * scale));
  if (!crossing) {
    dl->AddRect(lo, hi, ink, 0.f, 0, thick);
    return;
  }
  const float step = 10 * scale, mark = 6 * scale;
  auto side = [&](ImVec2 p, ImVec2 q) {
    const float length = std::hypot(q.x - p.x, q.y - p.y);
    for (float t = 0; t < length; t += step) {
      const float e = std::min(t + mark, length);
      dl->AddLine({p.x + (q.x - p.x) * t / length, p.y + (q.y - p.y) * t / length},
                  {p.x + (q.x - p.x) * e / length, p.y + (q.y - p.y) * e / length}, ink, thick);
    }
  };
  side(lo, {hi.x, lo.y}), side({hi.x, lo.y}, hi), side({lo.x, hi.y}, hi), side(lo, {lo.x, hi.y});
}

}  // namespace ak::app
