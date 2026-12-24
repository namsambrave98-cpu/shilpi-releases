// The look shared by every page of Properties: sections that fold, each a table with the
// name on the left and its value on the right.
#pragma once

#include <akriti/types.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace ak::app::props {

inline float px() { return ImGui::GetFontSize() / 15.f; }

// Turns about the world's x, then y, then z (degrees) that bring the world axes onto x and y, and back.
inline Vec3 anglesOf(const Vec3& x, const Vec3& y) {
  const Vec3 a = x.normalized(), b = y.normalized(), c = a.cross(b);
  const double deg = 180 / 3.14159265358979323846;
  auto tidy = [](double v) { return std::abs(v) < 1e-9 ? 0.0 : v; };
  if (std::abs(a.z) > 0.999999) return {0, a.z < 0 ? 90.0 : -90.0, tidy(std::atan2(-b.x, b.y) * deg)};
  return {tidy(std::atan2(b.z, c.z) * deg), tidy(std::asin(std::clamp(-a.z, -1.0, 1.0)) * deg), tidy(std::atan2(a.y, a.x) * deg)};
}
inline void axesOf(const Vec3& degrees, Vec3& x, Vec3& y) {
  const double r = 3.14159265358979323846 / 180, ca = std::cos(degrees.x * r), sa = std::sin(degrees.x * r), cb = std::cos(degrees.y * r),
               sb = std::sin(degrees.y * r), cc = std::cos(degrees.z * r), sc = std::sin(degrees.z * r);
  x = {cc * cb, sc * cb, -sb};
  y = {cc * sb * sa - sc * ca, sc * sb * sa + cc * ca, cb * sa};
}

// A heading that folds what is under it. Open the first time.
inline bool section(const char* name, bool open = true) {
  return ImGui::CollapsingHeader(name, open ? ImGuiTreeNodeFlags_DefaultOpen : 0);
}

inline bool begin(const char* id) {
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {4 * px(), 2 * px()});
  if (ImGui::BeginTable(id, 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.45f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.55f);
    return true;
  }
  ImGui::PopStyleVar();
  return false;
}
inline void end() {
  ImGui::EndTable();
  ImGui::PopStyleVar();
}

// Start a line; what is drawn next goes in the value column, as wide as it.
inline void row(const char* name, bool faint = false) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  if (faint) ImGui::TextDisabled("%s", name);
  else ImGui::TextUnformatted(name);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::CalcTextSize(name).x > ImGui::GetColumnWidth()) ImGui::SetTooltip("%s", name);
  ImGui::TableNextColumn();
  ImGui::SetNextItemWidth(-FLT_MIN);
}
// A line that only tells.
inline void say(const char* name, const char* value) {
  row(name);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(value);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::CalcTextSize(value).x > ImGui::GetColumnWidth()) ImGui::SetTooltip("%s", value);
}

}  // namespace ak::app::props
