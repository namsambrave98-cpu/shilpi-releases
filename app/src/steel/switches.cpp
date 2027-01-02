// The selection switches, in the snap row of the Structural screen: the kinds a click can hit,
// then what it takes of the thing hit.
#include "ui.hpp"

#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <cmath>

namespace ak::app {

namespace {

using Level = steel::Switches::Level;

struct Kind {
  bool steel::Switches::*flag;
  const char* name;
};
constexpr Kind kKinds[] = {{&steel::Switches::parts, "parts"},   {&steel::Switches::joints, "components"},
                           {&steel::Switches::bolts, "bolts"},   {&steel::Switches::welds, "welds"},
                           {&steel::Switches::grids, "grids"},   {&steel::Switches::lines, "construction lines"},
                           {&steel::Switches::other, "other objects"}};
constexpr const char* kLevels[] = {"Select components", "Select objects in components", "Select assemblies",
                                   "Select objects in assemblies"};

// Our own small pictures, drawn in a square of side s at p.
void picture(ImDrawList* dl, ImVec2 p, float s, int what, ImU32 ink, ImU32 fill) {
  auto at = [&](float x, float y) { return ImVec2{p.x + x * s, p.y + y * s}; };
  const float w = std::max(1.0f, s / 13);
  auto line = [&](float x0, float y0, float x1, float y1) { dl->AddLine(at(x0, y0), at(x1, y1), ink, w); };
  auto beam = [&](float y) {
    line(0.1f, y, 0.9f, y);
    line(0.1f, y + 0.28f, 0.9f, y + 0.28f);
    line(0.5f, y, 0.5f, y + 0.28f);
  };
  auto cone = [&] {
    dl->AddTriangleFilled(at(0.5f, 0.08f), at(0.15f, 0.82f), at(0.85f, 0.82f), fill);
    dl->AddTriangle(at(0.5f, 0.08f), at(0.15f, 0.82f), at(0.85f, 0.82f), ink, w);
  };
  switch (what) {
    case 0:  // a part: an I section seen from the side
      line(0.12f, 0.18f, 0.88f, 0.18f), line(0.12f, 0.82f, 0.88f, 0.82f), line(0.5f, 0.18f, 0.5f, 0.82f);
      break;
    case 1: cone(); break;
    case 2:  // a bolt: head, shank, thread
      dl->AddRectFilled(at(0.22f, 0.1f), at(0.78f, 0.34f), ink);
      dl->AddRect(at(0.37f, 0.34f), at(0.63f, 0.92f), ink, 0, 0, w);
      line(0.37f, 0.62f, 0.63f, 0.56f), line(0.37f, 0.77f, 0.63f, 0.71f);
      break;
    case 3:  // a fillet weld
      dl->AddTriangleFilled(at(0.22f, 0.3f), at(0.22f, 0.82f), at(0.74f, 0.82f), fill);
      line(0.22f, 0.08f, 0.22f, 0.82f), line(0.22f, 0.82f, 0.94f, 0.82f), line(0.22f, 0.3f, 0.74f, 0.82f);
      break;
    case 4:  // a grid
      line(0.34f, 0.06f, 0.34f, 0.94f), line(0.66f, 0.06f, 0.66f, 0.94f), line(0.06f, 0.34f, 0.94f, 0.34f), line(0.06f, 0.66f, 0.94f, 0.66f);
      break;
    case 5:  // a construction line: dashes with end marks
      for (float t = 0.12f; t < 0.85f; t += 0.26f) line(t, 1 - t, t + 0.14f, 0.86f - t);
      dl->AddCircle(at(0.1f, 0.9f), s * 0.08f, ink, 0, w), dl->AddCircle(at(0.9f, 0.1f), s * 0.08f, ink, 0, w);
      break;
    case 6:  // any other object: a box
      dl->AddRect(at(0.12f, 0.32f), at(0.68f, 0.9f), ink, 0, 0, w);
      line(0.12f, 0.32f, 0.34f, 0.1f), line(0.68f, 0.32f, 0.9f, 0.1f), line(0.68f, 0.9f, 0.9f, 0.68f), line(0.34f, 0.1f, 0.9f, 0.1f),
          line(0.9f, 0.1f, 0.9f, 0.68f);
      break;
    case 7:  // components: the cone in a frame
      cone();
      dl->AddRect(at(0.02f, 0.02f), at(0.98f, 0.96f), ink, s * 0.12f, 0, w);
      break;
    case 8:  // objects in components: the cone, one object lit
      cone();
      dl->AddCircleFilled(at(0.5f, 0.58f), s * 0.16f, ink);
      break;
    case 9:  // assemblies: two members framed together
      beam(0.14f), beam(0.58f);
      dl->AddRect(at(0.0f, 0.04f), at(1.0f, 0.96f), ink, s * 0.12f, 0, w);
      break;
    default:  // objects in assemblies: one member of the two lit
      beam(0.14f);
      dl->AddRectFilled(at(0.1f, 0.58f), at(0.9f, 0.86f), ink);
      break;
  }
}

}  // namespace

// H: all that a click would take lights up under the pointer.
void App::steelHoverLines(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph, std::vector<render::OverlayLine>& out) {
  SteelUi& ui = steelUi();
  if (!ui.highlight || !v.vr || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2)) return;
  const ImVec2 at{float(mx), float(my)};
  // Picking again only when the pointer or the model has moved keeps large models quick.
  if (at.x != ui.hoverMouse.x || at.y != ui.hoverMouse.y || ui.hoverChange != doc_.contentCounter()) {
    ui.hoverMouse = at, ui.hoverChange = doc_.contentCounter();
    ui.hoverIds.clear();
    const auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(5 * uiPx()), render::PickFirst::Nearest);
    if (const auto o = doc_.get(hit.id); o && o->steel && selectable(*o)) ui.hoverIds = withGroups({hit.id});
  }
  if (!ui.hoverIds.empty())
    addMoved(out, ui.hoverIds, [](const Vec3& p) { return p; }, asColor(prefs_.colMenuHighlight));
}

void App::steelSwitchRow() {
  SteelUi& ui = steelUi();
  const float u = uiPx();
  const float side = ImGui::GetFrameHeight(), art = side * 0.7f;
  bool changed = false;
  auto button = [&](int what, const char* id, bool on, const std::string& tip) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(0.85f, 0.45f, 0.10f, 0.30f) : ImVec4(0, 0, 0, 0));
    const bool hit = ImGui::Button(id, {side, side});
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip.c_str());
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImU32 ink = ImGui::GetColorU32(on ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    picture(ImGui::GetWindowDrawList(), {a.x + (side - art) / 2, a.y + (side - art) / 2}, art, what, ink,
            on ? IM_COL32(230, 140, 40, 150) : IM_COL32(150, 150, 150, 60));
    return hit;
  };
  const float need = 11 * side + 10 * 2 * u + 10 * u;
  if (ImGui::GetWindowWidth() < need + 110 * u) {
    // No room for the pictures: the same choices in a list, never cut off.
    if (ImGui::Button("Select...")) ImGui::OpenPopup("steelswitches");
    if (ImGui::BeginPopup("steelswitches")) {
      for (const Kind& k : kKinds) changed |= ImGui::Checkbox(k.name, &(ui.pick.*(k.flag)));
      ImGui::Separator();
      for (int i = 0; i < 4; ++i)
        if (ImGui::RadioButton(kLevels[i], int(ui.pick.level) == i)) ui.pick.level = Level(i), changed = true;
      ImGui::EndPopup();
    }
  } else {
    for (int i = 0; i < 7; ++i) {
      ImGui::PushID(i);
      const Kind& k = kKinds[i];
      bool& on = ui.pick.*(k.flag);
      const bool hit = button(i, "##kind", on, std::string("Select ") + k.name + (on ? "" : " (off)") + "\nDouble-click: only these");
      // Told at the second release: done at the press, that release would switch this kind off again.
      if (hit && ImGui::GetIO().MouseClickedLastCount[0] == 2) {
        for (const Kind& other : kKinds) ui.pick.*(other.flag) = other.flag == k.flag;
        changed = true;
      } else if (hit) {
        on = !on, changed = true;
      }
      ImGui::PopID();
      ImGui::SameLine(0, 2 * u);
    }
    ImGui::TextDisabled("|");
    ImGui::SameLine(0, 2 * u);
    for (int i = 0; i < 4; ++i) {
      ImGui::PushID(10 + i);
      if (button(7 + i, "##level", int(ui.pick.level) == i, kLevels[i])) ui.pick.level = Level(i), changed = true;
      ImGui::PopID();
      if (i < 3) ImGui::SameLine(0, 2 * u);
    }
  }
  if (changed) ui.hoverMouse = {-1, -1}, savePrefs();   // what lights up under the pointer may be another now
}

}  // namespace ak::app
