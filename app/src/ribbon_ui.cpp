// Drawing the named layout: the ribbon at the top and the tools that make things on the left, each with its name.
// The toolbars and what happens to a button are those of toolbars_ui.cpp.
#include "app.hpp"

#include "icons3d.hpp"
#include "motion.hpp"
#include "ribbon.hpp"
#include "tool_text.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

namespace {

ImU32 col(ImGuiCol c) { return ImGui::GetColorU32(c); }
constexpr int kHigh = 3;                                 // small tools in a column

struct Group {
  std::string title;
  int gap = -1;                                          // where its title stands in the toolbar
  std::vector<int> big, small;
  std::vector<float> bigW, colW;                         // of each large one, of each column of small ones
  int cols = 0;                                          // columns that show
  bool folded = false;
  float width(float u) const {
    if (folded) return std::max(66 * u, nameNeeds(title) + 12 * u);
    float w = 8 * u;
    for (float b : bigW) w += b;
    for (int i = 0; i < cols; ++i) w += colW[std::size_t(i)];
    if (cols < int(colW.size())) w += 54 * u;            // "12 more"
    return std::max(w, nameWidth(title) + 14 * u);
  }
  int hidden() const { return std::max(0, int(small.size()) - cols * kHigh); }
};

const char* sideTitle(const std::string& bar) {
  static const std::pair<const char*, const char*> t[] = {{"Main", "Create"}, {"Make Curves", "Make a curve"}, {"Make Surfaces", "Make a surface"}, {"Make Solids", "Make a solid"}, {"Make Meshes", "Make a mesh"},
                                                          {"Make SubD", "Make a SubD"}, {"Make Lights", "Add a light"}, {"Make Notes", "Add a note"}, {"Make BIM", "Build"}, {kWrapSide, "Wrap"}};
  for (auto& [a, b] : t)
    if (bar == a) return b;
  return nullptr;
}

}  // namespace

// Tools in a list with their names, in as many columns as it takes: what did not fit.
void App::toolList(const std::string& bar, const std::vector<int>& which) {
  const Toolbar* t = bars().find(bar);
  if (!t) return;
  const float u = uiPx(), row = 28 * u;
  const int high = std::clamp(int((float(which.size()) + 2) / 3), 8, 14);
  auto name = [&](int i) { auto& k = t->tools[std::size_t(i)]; return k.name.empty() ? toolName(k.left, bar) : k.name; };
  const ImVec2 o = ImGui::GetCursorScreenPos();
  float x = o.x;
  for (std::size_t a = 0; a < which.size(); a += std::size_t(high)) {
    const std::size_t end = std::min(which.size(), a + std::size_t(high));
    float wide = 90 * u;
    for (std::size_t i = a; i < end; ++i) wide = std::max(wide, nameWidth(name(which[i])));
    for (std::size_t i = a; i < end; ++i) {
      ImGui::SetCursorScreenPos({x, o.y + float(i - a) * row});
      barButton(bar, which[i], {wide + 48 * u, row}, Face::Row, 20 * u);
    }
    x += wide + 52 * u;
    t = bars().find(bar);
    if (!t) return;
  }
}

void App::ribbon(const std::string& bar, ImVec2 pos, ImVec2 size) {
  const Toolbar* t = bars().find(bar);
  if (!t) return;
  const float u = uiPx(), row = 26 * u, big = 32 * u, small = 20 * u, tileH = 80 * u;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, {pos.x + size.x, pos.y + size.y}, col(ImGuiCol_ChildBg));
  dl->AddLine({pos.x, pos.y + size.y - 1}, {pos.x + size.x, pos.y + size.y - 1}, col(ImGuiCol_Border));
  areas_.push_back({{pos.x, pos.y, pos.x + size.x, pos.y + size.y}, bar});

  // The tools of a newly picked tab come in from its side.
  int way = 1;
  const float in = motion::since(ImGui::GetID("ribbon tab"), bars().where(bar).second, 0.2f, &way);
  struct Come {
    motion::Shift shift;
    ImVec2 by;
    float alpha;
    ~Come() { shift.end(by, alpha); }
  } come{motion::Shift(dl), {float(way) * (1 - in) * 46 * u, 0}, in};
  std::vector<Group> all;
  auto name = [&](const Tool& k) { return k.name.empty() ? toolName(k.left, bar) : k.name; };
  for (int i = 0; i < int(t->tools.size()); ++i) {
    const Tool& k = t->tools[std::size_t(i)];
    if (k.gap() || all.empty()) all.emplace_back();
    if (k.gap()) { all.back().title = k.tip, all.back().gap = i; continue; }
    (k.big ? all.back().big : all.back().small).push_back(i);
  }
  std::erase_if(all, [](auto& g) { return g.big.empty() && g.small.empty(); });
  for (auto& g : all) {
    for (int i : g.big) g.bigW.push_back(std::max(62 * u, nameNeeds(name(t->tools[std::size_t(i)])) + 8 * u));
    for (std::size_t a = 0; a < g.small.size(); a += kHigh) {
      float w = 0;
      for (std::size_t i = a; i < std::min(a + kHigh, g.small.size()); ++i) {
        const Tool& k = t->tools[std::size_t(g.small[i])];
        w = std::max(w, nameWidth(name(k)) + small + (k.more.empty() && k.right.empty() ? 16 : 28) * u);
      }
      g.colW.push_back(w);
    }
    g.folded = true;
  }
  // From the left: first the large tools of each group, then its columns, as long as there is room.
  auto total = [&] { float w = 0; for (auto& g : all) w += g.width(u); return w; };
  const float room = size.x - 4 * u;
  for (auto& g : all) {
    g.folded = false;
    g.cols = g.big.empty() ? 1 : 0;
    if (total() > room) g.folded = true, g.cols = 0;
  }
  for (bool grown = true; grown;) {
    grown = false;
    for (auto& g : all) {
      if (g.folded || g.cols >= int(g.colW.size())) continue;
      if (++g.cols; total() > room) --g.cols;
      else grown = true;
    }
  }
  // A last column behind "3 more" takes no more room than that button does.
  float x = pos.x + 2 * u;
  const float titleY = pos.y + size.y - nameSize() - 3 * u;
  for (std::size_t n = 0; n < all.size(); ++n) {
    Group& g = all[n];
    const float w = g.width(u);
    ImGui::PushID(int(n));
    if (g.gap >= 0) slots_.push_back({{x, titleY, x + w, pos.y + size.y}, bar, g.gap});
    bool open = false;
    ImVec2 at{x + 4 * u, pos.y + 3 * u};
    std::vector<int> rest;
    if (g.folded) {
      ImGui::SetCursorScreenPos(at);
      const ImVec2 box{w - 8 * u, size.y - 8 * u};
      open = ImGui::InvisibleButton("group", box);
      if (ImGui::IsItemHovered() || ImGui::IsPopupOpen("rest")) dl->AddRectFilled(at, {at.x + box.x, at.y + box.y}, col(ImGuiCol_ButtonHovered), 4 * u);
      const Tool& first = t->tools[std::size_t(g.big.empty() ? g.small[0] : g.big[0])];
      drawIcon3d(dl, first.icon.empty() ? first.left : first.icon, {at.x + (box.x - big) / 2, at.y + 4 * u}, big, col(ImGuiCol_Text), iconAccent());
      nameBelow(dl, g.title, {at.x + box.x / 2, at.y + big + 6 * u}, box.x, col(ImGuiCol_Text));
      const ImVec2 c{at.x + box.x / 2, at.y + big + 6 * u + 2.1f * nameSize()};
      dl->AddTriangleFilled({c.x - 4 * u, c.y - 2 * u}, {c.x + 4 * u, c.y - 2 * u}, {c.x, c.y + 3 * u}, col(ImGuiCol_TextDisabled));
      rest = g.big;
      rest.insert(rest.end(), g.small.begin(), g.small.end());
    } else {
      for (std::size_t i = 0; i < g.big.size(); ++i) {
        ImGui::SetCursorScreenPos(at);
        barButton(bar, g.big[i], {g.bigW[i], tileH}, Face::Tile, big);
        at.x += g.bigW[i];
      }
      for (int c = 0; c < g.cols; ++c) {
        for (int r = 0; r < kHigh && std::size_t(c * kHigh + r) < g.small.size(); ++r) {
          ImGui::SetCursorScreenPos({at.x, at.y + float(r) * row});
          barButton(bar, g.small[std::size_t(c * kHigh + r)], {g.colW[std::size_t(c)] - 2 * u, row}, Face::Row, small);
        }
        at.x += g.colW[std::size_t(c)];
      }
      if (g.hidden() > 0) {
        ImGui::SetCursorScreenPos(at);
        const ImVec2 box{50 * u, tileH};
        open = ImGui::InvisibleButton("more", box);
        if (ImGui::IsItemHovered() || ImGui::IsPopupOpen("rest")) dl->AddRectFilled(at, {at.x + box.x, at.y + box.y}, col(ImGuiCol_ButtonHovered), 4 * u);
        const ImVec2 m{at.x + box.x / 2, at.y + 4 * u + big / 2};
        for (int k = -1; k <= 1; ++k) dl->AddCircleFilled({m.x + float(k) * 7 * u, m.y}, 2 * u, col(ImGuiCol_Text));
        nameBelow(dl, std::to_string(g.hidden()) + " more", {m.x, at.y + big + 6 * u}, box.x, col(ImGuiCol_Text));
        rest.assign(g.small.begin() + g.cols * kHigh, g.small.end());
      }
      nameLine(dl, g.title, x + w / 2, titleY, w - 4 * u, col(ImGuiCol_TextDisabled));
    }
    if (open) ImGui::OpenPopup("rest");
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 6 * u});
    const bool right = x + w / 2 > pos.x + size.x * 0.6f;
    ImGui::SetNextWindowPos({right ? x + w : g.folded ? x : at.x, pos.y + size.y + u}, 0, {right ? 1.f : 0.f, 0});
    if (ImGui::BeginPopup("rest", ImGuiWindowFlags_NoMove)) {
      ImGui::TextDisabled("%s", g.title.c_str());
      toolList(bar, rest);
      // Running one of them is the end of the list, but not opening its relatives.
      if (session_.status() == CommandSession::Status::Collecting && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsWindowHovered()) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    x += w;
    if (n + 1 < all.size()) dl->AddLine({x, pos.y + 6 * u}, {x, pos.y + size.y - 7 * u}, col(ImGuiCol_Border));
    t = bars().find(bar);                                 // a click may have changed it
    if (!t) return;
  }
}

// Two to a row, names below. Its right edge can be dragged: narrow, the pictures stand alone; wide, they grow.
void App::namedSide(const std::string& bar, ImVec2 pos, ImVec2 size) {
  auto& l = bars();
  const Toolbar* t = l.find(bar);
  if (!t) return;
  const float u = uiPx(), end = pos.y + size.y;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, {pos.x + size.x, end}, col(ImGuiCol_ChildBg));
  dl->AddLine({pos.x + size.x - 1, pos.y}, {pos.x + size.x - 1, end}, col(ImGuiCol_Border));
  areas_.push_back({{pos.x, pos.y, pos.x + size.x, end}, bar});
  int way = 1, which = 0;
  for (std::size_t i = 0; i < l.bars.size(); ++i) if (l.bars[i].name == bar) which = int(i);
  const float in = motion::since(ImGui::GetID("side set"), which, 0.2f, &way);
  struct Come {
    motion::Shift shift;
    ImVec2 by;
    float alpha;
    ~Come() { shift.end(by, alpha); }
  } come{motion::Shift(dl), {0, float(way) * (1 - in) * 30 * u}, in};
  const bool names = l.side >= kSideNames;
  const int n = l.side >= 60 ? 2 : 1;
  const float edge = 6 * u, wide = std::floor((size.x - edge - 2 * u) / float(n));
  const float icon = names ? std::min(40 * u, 24 * u + std::max(0.f, wide - 56 * u) * 0.4f) : std::min(wide - 6 * u, 24 * u);
  float y = pos.y + 2 * u;
  if (names) {
    const char* title = sideTitle(bar);
    nameLine(dl, title ? title : bar, pos.x + size.x / 2, y, size.x - 6 * u, col(ImGuiCol_TextDisabled));
    y += nameSize() + 4 * u;
  }
  // The rows, each as high as its names need.
  struct Row { std::vector<int> tools; float h; };
  std::vector<Row> rows;
  auto high = [&](const std::vector<int>& r) {
    if (!names) return icon + 7 * u;
    bool two = false;
    for (int i : r) {
      const Tool& k = t->tools[std::size_t(i)];
      two = two || !nameLines(k.name.empty() ? toolName(k.left, bar) : k.name, wide - 4).second.empty();
    }
    return icon + 9 * u + nameSize() * (two ? 1.88f : 1.f);
  };
  std::vector<int> all;
  for (int i = 0; i < int(t->tools.size()); ++i)
    if (!t->tools[std::size_t(i)].gap()) all.push_back(i);
  float used = 0;
  for (std::size_t i = 0; i < all.size(); i += std::size_t(n)) {
    Row r;
    for (std::size_t k = i; k < std::min(i + std::size_t(n), all.size()); ++k) r.tools.push_back(all[k]);
    r.h = high(r.tools);
    if (y + used + r.h > end - 2 * u) break;
    used += r.h;
    rows.push_back(std::move(r));
  }
  std::size_t shown = 0;
  for (auto& r : rows) shown += r.tools.size();
  std::vector<int> rest(all.begin() + std::ptrdiff_t(shown), all.end());
  if (!rest.empty() && !rows.empty()) rest.insert(rest.begin(), rows.back().tools.back()), rows.back().tools.pop_back();
  ImGui::PushClipRect(pos, {pos.x + size.x, end}, true);
  for (std::size_t r = 0; r < rows.size(); ++r) {
    float x = pos.x + 2 * u;
    for (int i : rows[r].tools) {
      ImGui::SetCursorScreenPos({x, y});
      barButton(bar, i, {wide, rows[r].h}, names ? Face::Tile : Face::Icon, icon);
      x += wide;
    }
    if (r + 1 == rows.size() && !rest.empty()) {
      ImGui::SetCursorScreenPos({x, y});
      if (ImGui::InvisibleButton("more", {wide, rows[r].h})) ImGui::OpenPopup("rest");
      if (ImGui::IsItemHovered() || ImGui::IsPopupOpen("rest")) dl->AddRectFilled({x, y}, {x + wide, y + rows[r].h}, col(ImGuiCol_ButtonHovered), 4 * u);
      const ImVec2 m{x + wide / 2, names ? y + 4 * u + icon / 2 : y + rows[r].h / 2};
      for (int k = -1; k <= 1; ++k) dl->AddCircleFilled({m.x + float(k) * 6 * u, m.y}, 1.8f * u, col(ImGuiCol_Text));
      if (names) nameBelow(dl, std::to_string(rest.size()) + " more", {m.x, y + icon + 6 * u}, wide, col(ImGuiCol_Text));
      ImGui::SetNextWindowPos({pos.x + size.x + 2 * u, end - 4 * u}, 0, {0, 1});
    }
    y += rows[r].h;
  }
  ImGui::PopClipRect();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 6 * u});
  if (ImGui::BeginPopup("rest", ImGuiWindowFlags_NoMove)) {
    toolList(bar, rest);
    if (session_.status() == CommandSession::Status::Collecting && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsWindowHovered()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
  // Its edge.
  ImGui::SetCursorScreenPos({pos.x + size.x - edge, pos.y});
  ImGui::InvisibleButton("##side width", {edge, size.y});
  const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (hot || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (hot && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Drag to make this wider or narrower.\nDouble-click for the usual width.");
  if (held) {
    const float w = std::clamp((ImGui::GetIO().MousePos.x - pos.x) / u, 40.f, 260.f);
    // Between the pictures alone and the names there is no useful width.
    l.side = w < 58 ? 42 : w < (kSideNames + kSideIcons) / 2 ? kSideIcons : std::max(w, kSideNames);
  }
  if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) l.side = kSideUsual;
  if (ImGui::IsItemDeactivated()) saveBars();
  const float mid = pos.y + size.y / 2;
  for (int k = -1; k <= 1; ++k) dl->AddCircleFilled({pos.x + size.x - 3.5f * u, mid + float(k) * 8 * u}, 1.3f * u, hot || held ? IM_COL32(217, 115, 26, 255) : col(ImGuiCol_TextDisabled));
}

}  // namespace ak::app
