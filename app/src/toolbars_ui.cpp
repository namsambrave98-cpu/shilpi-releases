// Drawing the toolbars of the 3D and BIM screens, and changing them with the mouse:
//   drag a tab along the strip, off it to float, to an edge of the views to dock it there;
//   Shift+drag a button to another place (Ctrl+Shift: a copy of it); right-click a tab for the rest.
// With the Toolbars page of the options open, buttons are changed instead of run.
#include "app.hpp"

#include "sculpt_state.hpp"
#include "icon_draw.hpp"
#include "icons3d.hpp"
#include "motion.hpp"
#include "reverse_panel.hpp"
#include "ribbon.hpp"
#include "tool_text.hpp"

#include <akriti/steel/component.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

std::string ownFile(const std::string& name);                       // draft/files.cpp
std::optional<std::string> readText(const std::string& path);
bool writeText(const std::string& path, const std::string& text);

namespace {

ImU32 col(ImGuiCol c) { return ImGui::GetColorU32(c); }
constexpr ImU32 kOrange = IM_COL32(217, 115, 26, 255);
bool within(const ImVec4& r, ImVec2 p) { return p.x >= r.x && p.x < r.z && p.y >= r.y && p.y < r.w; }
constexpr ImGuiWindowFlags kDocked = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse;

// The dots that say "take hold here".
void grip(ImDrawList* dl, ImVec2 p, ImVec2 size, float u, bool hot) {
  const ImU32 c = hot ? kOrange : col(ImGuiCol_TextDisabled);
  if (size.x > size.y) for (float x = p.x + size.x / 2 - 9 * u; x <= p.x + size.x / 2 + 9 * u; x += 4.5f * u) dl->AddCircleFilled({x, p.y + size.y / 2}, 1.1f * u, c);
  else for (float y = p.y + size.y / 2 - 6 * u; y <= p.y + size.y / 2 + 6 * u; y += 4 * u) dl->AddCircleFilled({p.x + size.x / 2, y}, 1.1f * u, c);
}

}  // namespace

// With the menu's own spacing, not that of the buttons.
static bool barMenuOpen() {
  const float u = uiPx();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * u, 8 * u});
  const bool open = ImGui::BeginPopup("barmenu");
  ImGui::PopStyleVar();
  return open;
}

// ---- kept between runs -------------------------------------------------------------------------------

BarLayout& App::bars() { return bars_[barSet()]; }
const BarLayout& App::bars() const { return bars_[barSet()]; }
int App::barSet() const { return (persona_ == Persona::Bim ? 1 : persona_ == Persona::Structural ? 2 : 0) + (named_ ? 3 : 0); }
BarLayout App::standardOf(int set) { return set % 3 == 2 ? structuralBars(set > 2) : standardBars(set % 3 == 1, set > 2); }

static const char* const kBarFiles[] = {"toolbars.json", "toolbars-bim.json", "toolbars-structural.json",
                                        "ribbon.json",   "ribbon-bim.json",   "ribbon-structural.json"};

void App::loadBars() {
  for (int i = 0; i < 6; ++i) {
    bars_[i] = standardOf(i);
    if (auto t = readText(ownFile(kBarFiles[i]))) bars_[i].read(*t, standardOf(i));
    barsSaved_[i] = bars_[i].text();
  }
}

void App::saveBars() {
  for (int i = 0; i < 6; ++i)
    if (std::string t = bars_[i].text(); t != barsSaved_[i]) barsSaved_[i] = t, writeText(ownFile(kBarFiles[i]), t);
}

// The ribbon with names, or the classic toolbars; each keeps its own changes.
void App::namedLayout(bool on) {
  named_ = on, barsMoved_ = true, editBar_.clear(), editTool_ = -1;
  savePrefs();
}

std::vector<std::string> App::toolbarCommands(const std::string& name) const {
  std::vector<std::string> out;
  if (auto* b = bars().find(name))
    for (auto& t : b->tools)
      for (auto* c : {&t.left, &t.right})
        if (!c->empty() && *c != "|") out.push_back(*c);
  return out;
}

// The Wrap tab with its settings beside it. False when the left side is hidden or shows something else.
bool App::wrapTab() {
  if (persona_ == Persona::Bim || !leftBar_ || !bars().follow || !showToolbarTab("Wrap")) return false;
  return std::any_of(bars().groups.begin(), bars().groups.end(), [&](auto& g) { return g.edge == Edge::Left && bars().shownIn(g) == kWrapSide; });
}

// Its settings, and an edge that can be dragged as that of the names.
void App::wrapSide(ImVec2 pos, ImVec2 size) {
  auto& l = bars();
  const float u = uiPx(), edge = 6 * u, end = pos.y + size.y;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, {pos.x + size.x, end}, col(ImGuiCol_ChildBg));
  dl->AddLine({pos.x + size.x - 1, pos.y}, {pos.x + size.x - 1, end}, col(ImGuiCol_Border));
  areas_.push_back({{pos.x, pos.y, pos.x + size.x, end}, kWrapSide});
  int set = 0;
  for (std::size_t i = 0; i < l.bars.size(); ++i) if (l.bars[i].name == kWrapSide) set = int(i);
  reverse_->side(pos, {size.x - edge, size.y}, u, set);
  ImGui::SetCursorScreenPos({pos.x + size.x - edge, pos.y});
  ImGui::InvisibleButton("##wrap width", {edge, size.y});
  const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (hot || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (held) l.wrap = std::clamp((ImGui::GetIO().MousePos.x - pos.x) / u, 220.f, 460.f);
  if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) l.wrap = 268;
  if (ImGui::IsItemDeactivated()) saveBars();
  const float mid = pos.y + size.y / 2;
  for (int k = -1; k <= 1; ++k) dl->AddCircleFilled({pos.x + size.x - 3.5f * u, mid + float(k) * 8 * u}, 1.3f * u, hot || held ? IM_COL32(217, 115, 26, 255) : col(ImGuiCol_TextDisabled));
}

bool App::showToolbarTab(const std::string& name) {
  auto* b = bars().find(name);
  if (!b && named_) b = bars().find(ribbonTab(name));     // by its classic name
  if (!b) return false;
  bars().open(std::string(b->name));
  return true;
}

// ---- a button ------------------------------------------------------------------------------------------

// Buttons are moved and changed instead of run?
bool App::editingBars() const {
  if (barsPage_) return true;
  const auto& io = ImGui::GetIO();
  return io.KeyShift && !io.KeyAlt && !bars().locked && session_.status() != CommandSession::Status::Collecting;
}

// Left click runs one command, right click another, and the tooltip says both. True when it was pressed.
bool App::toolButton(const Tool& t, ImVec2 size, Face face, const std::string& label, float icon) {
  ImGui::PushID(t.left.c_str());
  ImVec2 p = ImGui::GetCursorScreenPos();
  const bool hit = ImGui::InvisibleButton("b", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  const std::string& name = t.left;
  auto& o = views_[activeView_].opt;
  bool on = session_.status() == CommandSession::Status::Collecting && session_.command() && session_.command()->name == name;
  // The button of one component (SteelConnect 144) is lit, not the one that asks for a number.
  if (persona_ == Persona::Structural && (name.rfind("SteelConnect", 0) == 0 || name.rfind("SteelDetail", 0) == 0)) on = steelConnecting(name);
  on = on || (name == "Gumball" && gumballOn_) || (name == "Grid" && o.grid) || (name == "Crosshair" && crosshair_) ||
       (name == "Camera" && showCamera_) || (name == "SetDisplayMode Wireframe" && !o.shaded && !o.rendered) ||
       (name == "SetDisplayMode Shaded" && o.shaded && !o.rendered && !o.xray) ||
       (name == "SetDisplayMode Rendered" && o.rendered) || (name == "SetDisplayMode Ghosted" && o.shaded && !o.rendered && o.xray);
  if (sculpting())
    on = on || name == "Sculpt" || name == std::string("SculptBrush ") + sculpt::brushName(sculpt_->set.brush) || (name == "Sculptris" && sculpt_->set.dyntopo);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float warm = motion::ease(ImGui::GetID("warm"), hot ? 1.f : 0.f, 0.1f);
  if (on) dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, col(held ? ImGuiCol_ButtonActive : ImGuiCol_Header), 4 * uiPx());
  else if (warm > 0.01f) dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, ImGui::GetColorU32(held ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered, warm), 4 * uiPx());
  const std::string& pictured = t.icon.empty() ? name : t.icon;
  const float u = uiPx();
  // As in a dock: it grows under the mouse, and its neighbours a little.
  const bool tile = face == Face::Tile;
  const ImVec2 middle = face == Face::Row ? ImVec2{p.x + 4 * u + icon / 2, p.y + size.y / 2} : ImVec2{p.x + size.x / 2, p.y + (tile ? 4 * u + icon / 2 : size.y / 2)};
  const art::Zoom zoom(motion::dock(middle, face == Face::Row ? ImVec2{size.x * 0.9f, size.y * 0.8f} : size, face == Face::Row ? 0.2f : 0.32f, held), {0.5f, tile ? 0.8f : 0.5f});
  if (face == Face::Icon) {
    const float is = icon > 0 ? icon : std::min(size.x, size.y) * 0.76f;
    drawIcon3d(dl, pictured, {p.x + (size.x - is) / 2, p.y + (size.y - is) / 2}, is, col(ImGuiCol_Text), iconAccent());
  } else if (face == Face::Tile) {
    drawIcon3d(dl, pictured, {p.x + (size.x - icon) / 2, p.y + 4 * u}, icon, col(ImGuiCol_Text), iconAccent());
    nameBelow(dl, label, {p.x + size.x / 2, p.y + icon + 6 * u}, size.x, col(ImGuiCol_Text));
  } else {
    drawIcon3d(dl, pictured, {p.x + 4 * u, p.y + (size.y - icon) / 2}, icon, col(ImGuiCol_Text), iconAccent());
    nameBeside(dl, label, {p.x + icon + 9 * u, p.y + size.y / 2}, p.x + size.x, col(ImGuiCol_Text));
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_NoSharedDelay) && !toolDrag_.on) {
    auto about = [](const std::string& line) {
      std::string h = line.substr(0, line.find(' '));
      if (h == "SteelConnect" || h == "SteelDetail")   // one component: its name and picks, not how the command is typed
        if (const auto* d = line.size() > h.size() ? steel::componentByNumber(std::atoi(line.c_str() + h.size())) : nullptr)
          return std::to_string(d->number) + " " + d->name + ": pick " + d->picks + "\nShift+click: its settings for the next ones";
      if (auto* c = CommandRegistry::instance().find(h)) return line + ": " + c->help;
      if (auto* c = findAppCommand(h)) return line + ": " + c->help;
      return line;
    };
    std::string tip = t.tip.empty() ? about(name) : t.tip;
    if (std::string k = shortcutFor(name); !k.empty()) tip += "  (" + k + ")";
    if (!t.right.empty()) tip += "\nRight click, " + about(t.right);
    if (editingBars()) tip += barsPage_ ? "\nDrag to move it, off the toolbars to take it away. Click to change it." : "\nShift+drag moves this button, with Ctrl a copy of it.";
    if (face != Face::Icon) tipBeside();                 // the names beside it stay in sight
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * u, 6 * u});
    ImGui::SetTooltip("%s", tip.c_str());
    ImGui::PopStyleVar();
  }
  const bool l = hit && ImGui::IsMouseReleased(ImGuiMouseButton_Left), r = hit && !l;
  ImGui::PopID();
  // Shift and a click (not a drag) on a component's button opens its dialog.
  const bool opensDialog = persona_ == Persona::Structural && !barsPage_ && l && (name.rfind("SteelConnect ", 0) == 0 || name.rfind("SteelDetail ", 0) == 0);
  if ((editingBars() && !opensDialog) || toolDrag_.on) return false;
  if (l && name == "Cancel") {
    if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
    else doc_.clearSelection(), subSel_.clear();
    asking_.reset();
    zoomWindow_ = false;
    return true;
  }
  if (!l && !(r && !t.right.empty())) return false;
  runTool(l ? name : t.right);
  return true;
}

void App::runTool(const std::string& line) {
  // Bare window commands ask for their options; view tools don't stop a running command.
  if (line.find(' ') == std::string::npos && findAppCommand(line) && !findAppCommand(line)->ask.empty()) startCommand(line);
  else runMacro(line);
  focusInput_ = true;
}

// Its relatives with their names, and what a right click does; true when one was run.
bool App::relatives(const Tool& t, const std::string& bar) {
  std::vector<Tool> all = t.more;
  if (all.empty()) all.push_back({t.left, "", t.icon, t.tip}), all.back().name = t.name;
  if (!t.right.empty() && std::none_of(all.begin(), all.end(), [&](auto& k) { return k.left == t.right; })) all.push_back({t.right, "", "", ""});
  float wide = 0;
  for (auto& k : all) wide = std::max(wide, nameWidth(k.name.empty() ? toolName(k.left, bar) : k.name));
  const float u = uiPx();
  const std::size_t high = std::max<std::size_t>(8, (all.size() + 2) / 3);
  bool ran = false;
  const ImVec2 o = ImGui::GetCursorScreenPos();
  for (std::size_t i = 0; i < all.size(); ++i) {
    ImGui::SetCursorScreenPos({o.x + float(i / high) * (wide + 48 * u), o.y + float(i % high) * 28 * u});
    ImGui::PushID(int(i));
    ran = toolButton(all[i], {wide + 42 * u, 28 * u}, Face::Row, all[i].name.empty() ? toolName(all[i].left, bar) : all[i].name, 20 * u) || ran;
    ImGui::PopID();
  }
  return ran;
}

// A button in its toolbar: it can be taken hold of there, and opens its relatives.
void App::barButton(const std::string& bar, int index, ImVec2 size, Face face, float icon) {
  const Toolbar* owner = bars().find(bar);
  if (!owner || index >= int(owner->tools.size())) return;
  const Tool t = owner->tools[std::size_t(index)];        // a copy: a click may change the toolbar
  const ImVec2 p = ImGui::GetCursorScreenPos(), m = ImGui::GetIO().MousePos;
  const float u = uiPx();
  slots_.push_back({{p.x, p.y, p.x + size.x, p.y + size.y}, bar, index});
  const bool over = within(slots_.back().box, m) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  ImGui::PushID(index);
  if (editingBars() && over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) toolDrag_ = {t, bar, index, m, false};
  // The small triangle: at the corner of a bare picture, beside the picture of a tile, at the end of a row. With
  // names it is also there for what a right click does, which few would look for.
  const bool kin = !t.more.empty() || (face != Face::Icon && !t.right.empty());
  ImVec4 spot{p.x + size.x * 0.66f, p.y + size.y * 0.66f, p.x + size.x, p.y + size.y};
  if (face == Face::Tile) spot = {p.x + (size.x + icon) / 2, p.y, p.x + size.x, p.y + icon + 4 * u};
  if (face == Face::Row) spot = {p.x + size.x - 15 * u, p.y, p.x + size.x, p.y + size.y};
  const bool corner = kin && over && within(spot, m) && !editingBars();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (corner && face != Face::Icon) dl->AddRectFilled({spot.x, spot.y}, {spot.z, spot.w}, col(ImGuiCol_ButtonHovered), 3 * u);
  const std::string label = face == Face::Icon ? "" : t.name.empty() ? toolName(t.left, bar) : t.name;
  if (corner) {
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ImGui::OpenPopup("fly");      // opens the relatives at once
  } else {
    const float down = ImGui::GetIO().MouseDownDuration[0];
    if (over && kin && !editingBars() && ImGui::IsMouseDown(ImGuiMouseButton_Left) && down > 0.35f && down < 0.6f && !ImGui::IsPopupOpen("fly")) ImGui::OpenPopup("fly");
  }
  ImGui::BeginDisabled(corner);
  ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.f);
  toolButton(t, size, face, label, icon);
  ImGui::PopStyleVar();
  ImGui::EndDisabled();
  if (barsPage_) dl->AddRect(p, {p.x + size.x, p.y + size.y}, editBar_ == bar && editTool_ == index ? kOrange : col(ImGuiCol_Border), 4 * u);
  if (kin) {
    if (face == Face::Icon) {
      const ImVec2 e{p.x + size.x, p.y + size.y};
      dl->AddTriangleFilled({e.x - 2 * u, e.y - 7 * u}, {e.x - 2 * u, e.y - 2 * u}, {e.x - 7 * u, e.y - 2 * u}, col(ImGuiCol_TextDisabled));
    } else {
      const ImVec2 c = face == Face::Tile ? ImVec2{std::min(p.x + (size.x + icon) / 2 + 6 * u, p.x + size.x - 4 * u), p.y + 4 * u + icon / 2} : ImVec2{p.x + size.x - 8 * u, p.y + size.y / 2};
      dl->AddTriangleFilled({c.x - 3 * u, c.y - 1.5f * u}, {c.x + 3 * u, c.y - 1.5f * u}, {c.x, c.y + 2 * u}, col(ImGuiCol_TextDisabled));
    }
  }
  if (ImGui::IsPopupOpen("fly")) {
    // Beside the button, on the side where there is room; under one with a name.
    const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
    const bool left = p.x > screen.x * 0.6f, under = face != Face::Icon && size.x < screen.x && p.y < screen.y * 0.4f && ImGui::GetWindowWidth() > ImGui::GetWindowHeight();
    if (under) ImGui::SetNextWindowPos({left ? p.x + size.x : p.x, p.y + size.y + u}, 0, {left ? 1.f : 0.f, 0});
    else ImGui::SetNextWindowPos({left ? p.x - 2 * u : p.x + size.x + 2 * u, p.y}, 0, {left ? 1.f : 0.f, 0});
  }
  if (face != Face::Icon) ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 6 * u});
  if (ImGui::BeginPopup("fly", ImGuiWindowFlags_NoMove)) {
    if (face != Face::Icon || bars().named) {
      if (relatives(t, bar)) ImGui::CloseCurrentPopup();
    } else
      for (std::size_t k = 0; k < t.more.size(); ++k) {
        if (k % 6) ImGui::SameLine();
        ImGui::PushID(int(k));
        if (toolButton(t.more[k], size)) ImGui::CloseCurrentPopup();
        ImGui::PopID();
      }
    ImGui::EndPopup();
  }
  if (face != Face::Icon) ImGui::PopStyleVar();
  ImGui::PopID();
}

// The buttons of a toolbar in the room there is; what does not fit goes under a button at the end.
void App::barButtons(const std::string& bar, ImVec2 room, float b, bool upright) {
  const Toolbar* t = bars().find(bar);
  if (!t) return;
  const float u = uiPx();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  areas_.push_back({{o.x, o.y, o.x + room.x, o.y + room.y}, bar});
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const std::vector<Tool> tools = t->tools;
  float x = o.x, y = o.y;
  std::size_t i = 0;
  bool full = false;
  for (; i < tools.size(); ++i) {
    const bool gap = tools[i].gap();
    if (upright && gap) {
      if (x > o.x) x = o.x, y += b;
      if (y + 7 * u + b > o.y + room.y) { full = true; break; }
      dl->AddLine({o.x + 5 * u, y + 3 * u}, {o.x + room.x - 5 * u, y + 3 * u}, col(ImGuiCol_Border), u);
      slots_.push_back({{o.x, y, o.x + room.x, y + 7 * u}, bar, int(i)});
      y += 7 * u;
      continue;
    }
    const float w = gap ? 9 * u : b;
    const bool lastRow = y + 2 * b > o.y + room.y + 1;
    const bool more = lastRow && i + 1 < tools.size();
    if (x + w + (more ? b * 0.7f : 0) > o.x + room.x + 1) {
      if (lastRow) { full = true; break; }
      x = o.x, y += b;
      if (gap) continue;
    }
    if (gap) {
      dl->AddLine({x + 4 * u, y + 5 * u}, {x + 4 * u, y + b - 5 * u}, col(ImGuiCol_Border), u);
      slots_.push_back({{x, y, x + w, y + b}, bar, int(i)});
    } else {
      ImGui::SetCursorScreenPos({x, y});
      barButton(bar, int(i), {b, b});
    }
    x += w;
  }
  if (!full) return;
  ImGui::SetCursorScreenPos(upright ? ImVec2{o.x, o.y + room.y - b * 0.6f} : ImVec2{x + 2 * u, y});
  if (ImGui::Button(upright ? "more##rest" : ">>##rest", upright ? ImVec2{room.x, b * 0.6f} : ImVec2{b * 0.65f, b})) ImGui::OpenPopup("rest");
  if (ImGui::BeginPopup("rest")) {
    int n = 0;
    for (; i < tools.size(); ++i)
      if (!tools[i].gap()) {
        if (n++ % 6) ImGui::SameLine();
        barButton(bar, int(i), {b, b});
      }
    ImGui::EndPopup();
  }
}

// ---- the strip of tabs ------------------------------------------------------------------------------------

void App::barStrip(int g, ImVec2 pos, float width, bool gear) {
  auto& l = bars();
  auto& group = l.groups[std::size_t(g)];
  const float u = uiPx(), h = ImGui::GetFrameHeight() - 2 * u;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  strips_.push_back({{pos.x, pos.y, pos.x + width, pos.y + h}, g, int(group.bars.size())});
  float x = pos.x;
  ImVec2 mark{0, 0};
  const float end = pos.x + width - (gear ? 2 * h + 8 * u : 0);
  if (!l.locked && group.edge != Edge::Float) {
    ImGui::SetCursorScreenPos({x, pos.y});
    ImGui::InvisibleButton("##grip", {9 * u, h});
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll), ImGui::SetTooltip("Drag these toolbars together");
    if (ImGui::IsItemActivated()) movingBar_ = {g, "", ImGui::GetIO().MousePos, false, false};
    grip(dl, {x, pos.y}, {9 * u, h}, u, ImGui::IsItemHovered());
    x += 10 * u;
  }
  // The Sculpt tab of the new sculpt screen stands after Mesh. It is not a toolbar of the layout: nothing is saved.
  const bool offered = l.named && group.edge == Edge::Top && sculptTabOffered();
  bool placed = !offered;
  auto sculptTabHere = [&] {
    placed = true;
    const ImVec2 ts = ImGui::CalcTextSize("Sculpt"), p{x, pos.y}, box{ts.x + 14 * u, h};
    ImGui::SetCursorScreenPos(p);
    if (ImGui::InvisibleButton("##sculpttab", box)) sculptTab_ = true, sculptStart(true);   // straight in, when it is clear with which mesh
    const bool hot = ImGui::IsItemHovered();
    if (sculptTab_ || hot) dl->AddRectFilled(p, {p.x + box.x, p.y + box.y}, col(sculptTab_ ? ImGuiCol_TabSelected : ImGuiCol_TabHovered), 4 * u, ImDrawFlags_RoundCornersTop);
    if (sculptTab_) mark = {p.x, p.x + box.x};
    dl->AddText({p.x + 7 * u, p.y + (box.y - ts.y) / 2}, col(sculptTab_ ? ImGuiCol_Text : ImGuiCol_TextDisabled), "Sculpt");
    x += box.x + 2 * u;
  };
  for (int i = 0; i < int(group.bars.size()); ++i) {
    const std::string name = group.bars[std::size_t(i)];
    const bool on = i == group.open && !(offered && sculptTab_);
    // "Main" says which set it is showing.
    const std::string label = on && name == "Main" ? l.shownIn(group) : name;
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str()), p{x, pos.y}, box{ts.x + 14 * u, h};
    // On a narrow window the last tabs go into a list; the open one always shows.
    if (p.x + box.x + (i + 1 < int(group.bars.size()) ? 34 * u : 0) > end) {
      ImGui::SetCursorScreenPos({x, pos.y + u});
      if (ImGui::SmallButton((group.open >= i ? ">> " + group.current() : ">>").c_str())) ImGui::OpenPopup("more tabs");
      if (ImGui::BeginPopup("more tabs")) {
        for (int k = i; k < int(group.bars.size()); ++k)
          if (ImGui::MenuItem(group.bars[std::size_t(k)].c_str(), nullptr, k == group.open)) l.pick(g, k);
        ImGui::EndPopup();
      }
      break;
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::PushID(i);
    ImGui::InvisibleButton("tab", box, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImGui::PopID();
    tabs_.push_back({{p.x, p.y, p.x + box.x, p.y + box.y}, g, i});
    const bool hot = ImGui::IsItemHovered();
    if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      l.pick(g, i);
      if (group.edge == Edge::Top) sculptTab_ = false;
      if (!l.locked) movingBar_ = {g, name, ImGui::GetIO().MousePos, false, false};
    }
    if (hot && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) barMenu_ = name, ImGui::OpenPopup("barmenu");
    if (on || hot) dl->AddRectFilled(p, {p.x + box.x, p.y + box.y}, col(on ? ImGuiCol_TabSelected : ImGuiCol_TabHovered), 4 * u, ImDrawFlags_RoundCornersTop);
    if (on) mark = {p.x, p.x + box.x};
    dl->AddText({p.x + 7 * u, p.y + (box.y - ts.y) / 2}, col(on ? ImGuiCol_Text : ImGuiCol_TextDisabled), label.c_str());
    x += box.x + 2 * u;
    if (!placed && name == "Mesh") sculptTabHere();
  }
  if (!placed) sculptTabHere();
  if (mark.y > mark.x) {                                    // glides to the tab that was picked
    const float a = motion::ease(ImGui::GetID("mark from"), mark.x, 0.16f), z = motion::ease(ImGui::GetID("mark to"), mark.y, 0.16f);
    dl->AddLine({a, pos.y + h - 1}, {z, pos.y + h - 1}, kOrange, 2 * u);
  }
  if (gear) {
    const ImVec2 q{pos.x + width - 2 * h - 5 * u, pos.y};
    ImGui::SetCursorScreenPos(q);
    if (ImGui::InvisibleButton("##more", {h, h})) ImGui::OpenPopup("add bar");
    if (ImGui::IsItemHovered()) dl->AddRectFilled(q, {q.x + h, q.y + h}, col(ImGuiCol_ButtonHovered), 4 * u), ImGui::SetTooltip("Show another toolbar, or make one");
    dl->AddLine({q.x + h * 0.25f, q.y + h / 2}, {q.x + h * 0.75f, q.y + h / 2}, col(ImGuiCol_Text), 1.5f * u);
    dl->AddLine({q.x + h / 2, q.y + h * 0.25f}, {q.x + h / 2, q.y + h * 0.75f}, col(ImGuiCol_Text), 1.5f * u);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8 * u, 6 * u});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * u, 8 * u});
    if (ImGui::BeginPopup("add bar")) {
      const std::vector<Toolbar> all = l.bars;
      bool any = false;
      for (auto& b : all)
        if (!l.shown(b.name) && !isSideSet(b.name)) {
          any = true;
          if (ImGui::MenuItem(b.name.c_str())) l.open(b.name);
        }
      if (ImGui::BeginMenu("Sets of the left side")) {
        for (auto& b : all)
          if (!l.shown(b.name) && isSideSet(b.name) && ImGui::MenuItem(b.name.c_str())) l.open(b.name);
        ImGui::EndMenu();
      }
      if (any) ImGui::Separator();
      if (ImGui::MenuItem("New toolbar")) newBar();
      ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    const ImVec2 p{pos.x + width - h - 2 * u, pos.y};
    ImGui::SetCursorScreenPos(p);
    if (ImGui::InvisibleButton("##gear", {h, h})) barMenu_.clear(), ImGui::OpenPopup("barmenu");
    if (ImGui::IsItemHovered()) dl->AddRectFilled(p, {p.x + h, p.y + h}, col(ImGuiCol_ButtonHovered), 4 * u), ImGui::SetTooltip("Toolbars: show, hide, make your own");
    drawIcon3d(dl, "Options", {p.x + h * 0.14f, p.y + h * 0.14f}, h * 0.72f, col(ImGuiCol_Text), iconAccent());
  }
  if (barMenuOpen()) {
    barContextMenu();
    ImGui::EndPopup();
  }
}

void App::newBar() {
  const std::string made = bars().add("My tools").name;
  bars().open(made);
  optionsAt("Toolbars"), editBar_ = made, editTool_ = -1;
}

// Every toolbar, ticked when it shows; the sets of the left side are in a list of their own.
void App::toolbarTicks() {
  auto& l = bars();
  const std::vector<Toolbar> all = l.bars;
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
  auto ticks = [&](bool sets) {
    for (auto& b : all)
      if (isSideSet(b.name) == sets)
        if (bool on = l.shown(b.name); ImGui::MenuItem(b.name.c_str(), nullptr, on)) on ? l.hide(b.name) : l.open(b.name);
  };
  ticks(false);
  if (ImGui::BeginMenu("Sets of the left side")) {
    ticks(true);
    ImGui::EndMenu();
  }
  ImGui::PopItemFlag();
}

// What a right click on a tab, or the gear at the end of the strip, offers.
void App::barContextMenu() {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8 * uiPx(), 6 * uiPx()});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * uiPx(), 8 * uiPx()});
  auto& l = bars();
  const std::string name = barMenu_;
  if (!name.empty()) {
    auto [g, i] = l.where(name);
    const std::string seen = g >= 0 && l.groups[std::size_t(g)].current() == name ? l.shownIn(l.groups[std::size_t(g)]) : name;
    ImGui::TextDisabled("%s", seen.c_str());
    if (ImGui::MenuItem("Change its buttons...")) optionsAt("Toolbars"), editBar_ = seen, editTool_ = -1;
    const Edge edge = g >= 0 ? l.groups[std::size_t(g)].edge : Edge::Top;
    const ImVec2 m = ImGui::GetIO().MousePos;
    if (ImGui::MenuItem("Float")) l.place({name}, Edge::Float, {m.x / uiPx(), (m.y + 40) / uiPx()}, {});
    if (ImGui::BeginMenu("Put it")) {
      const std::pair<const char*, Edge> to[] = {{"At the top", Edge::Top}, {"On the left", Edge::Left}, {"On the right", Edge::Right}, {"At the bottom", Edge::Bottom}};
      for (auto& [label, e] : to)
        if (ImGui::MenuItem(label, nullptr, edge == e && l.groups[std::size_t(std::max(0, g))].bars.size() == 1)) l.place({name}, e);
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Hide")) l.hide(name);
    ImGui::Separator();
  }
  if (ImGui::BeginMenu("Toolbars")) {
    toolbarTicks();
    ImGui::EndMenu();
  }
  ImGui::MenuItem("Left side follows the tab", nullptr, &l.follow);
  if (ImGui::MenuItem("New toolbar")) newBar();
  if (ImGui::MenuItem("Ribbon with names", nullptr, named_)) namedLayout(!named_);
  if (!named_ && ImGui::BeginMenu("Size of the buttons")) {
    for (auto [label, s] : {std::pair{"Small", 26.f}, {"Medium", 32.f}, {"Large", 40.f}, {"Very large", 50.f}})
      if (ImGui::MenuItem(label, nullptr, l.button == s)) l.button = s;
    ImGui::EndMenu();
  }
  ImGui::MenuItem("Lock them in place", nullptr, &l.locked);
  if (ImGui::MenuItem("Put everything back as it was")) l = standardOf(barSet());
  ImGui::Separator();
  if (ImGui::MenuItem("Options...")) optionsAt("");
  ImGui::PopStyleVar(2);
}

// ---- all of them ----------------------------------------------------------------------------------------------

// The docked toolbars take their edges of `at`; what is left is for the views and the panels. They stay out
// of the way of the panels on the right, which are `rightW` wide.
ImVec4 App::dockedBars(ImVec4 at, float rightW) {
  slots_.clear(), areas_.clear(), strips_.clear(), tabs_.clear();
  auto& l = bars();
  const float u = uiPx(), b = l.button * u, strip = ImGui::GetFrameHeight();
  bool gear = true;
  float right = at.z - rightW;
  const int count = int(l.groups.size());
  for (Edge edge : {Edge::Top, Edge::Bottom, Edge::Left, Edge::Right}) {
    // While sculpting on the new screen the brush families stand where the left toolbar does.
    const float tools = edge == Edge::Left ? sculptColumnWidth() : 0;
    if (tools > 0) {
      const ImVec2 pos{at.x, at.y}, size{tools, at.w - at.y};
      at.x += tools;
      ImGui::SetNextWindowPos(pos);
      ImGui::SetNextWindowSize(size);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
      beginPinned("##sculpttools", nullptr, kDocked);
      sculptColumn(pos, size);
      ImGui::End();
      ImGui::PopStyleVar();
      continue;
    }
    for (int g = 0; g < count && g < int(l.groups.size()); ++g) {
      const BarGroup group = l.groups[std::size_t(g)];
      if (group.edge != edge || (edge == Edge::Left && !leftBar_)) continue;
      const bool upright = edge == Edge::Left || edge == Edge::Right;
      // The named layout: the ribbon at the top and names on the left; what the user docks elsewhere is as in the classic one.
      const bool ribboned = l.named && edge == Edge::Top, column = l.named && edge == Edge::Left;
      float thick = ribboned ? strip + 104 * u : column ? (pushPulling() ? std::max(l.side, 134.f) : l.side) * u : upright ? 2 * std::min(b, 32 * u) + 10 * u : strip + b + 8 * u;
      // Wrap has settings, which take more room: the side opens for them and closes again.
      const bool wrap = edge == Edge::Left && !pushPulling() && !barsPage_ && l.shownIn(group) == kWrapSide;
      if (edge == Edge::Left) {
        const float t = motion::since(ImHashStr("left side width"), int(wrap), 0.24f);
        const float other = wrap ? thick : l.wrap * u, own = wrap ? l.wrap * u : thick;
        thick = std::floor(other + (own - other) * t);
      }
      ImVec2 pos, size;
      if (edge == Edge::Top) pos = {at.x, at.y}, size = {at.z - at.x, thick}, at.y += thick;
      else if (edge == Edge::Bottom) at.w -= thick, pos = {at.x, at.w}, size = {at.z - at.x, thick};
      else if (edge == Edge::Left) pos = {at.x, at.y}, size = {thick, at.w - at.y}, at.x += thick;
      else right -= thick, pos = {right, at.y}, size = {thick, at.w - at.y};
      ImGui::SetNextWindowPos(pos);
      ImGui::SetNextWindowSize(size);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {2 * u, 2 * u});
      beginPinned(("##bars " + group.bars[0] + std::to_string(int(edge))).c_str(), nullptr, kDocked);
      if (!upright) {
        barStrip(g, {pos.x + 4 * u, pos.y + 2 * u}, size.x - 8 * u, edge == Edge::Top && std::exchange(gear, false));
        ImGui::SetCursorScreenPos({pos.x + 6 * u, pos.y + strip + 3 * u});
        if (ribboned && sculptTab_ && sculptTabOffered()) sculptRibbon({pos.x, pos.y + strip}, {size.x, size.y - strip});
        else if (ribboned && g < int(l.groups.size())) ribbon(l.shownIn(l.groups[std::size_t(g)]), {pos.x, pos.y + strip}, {size.x, size.y - strip});
        else if (g < int(l.groups.size())) barButtons(l.shownIn(l.groups[std::size_t(g)]), {size.x - 12 * u, b}, b, false);
      } else {
        // A narrow one: the dots to take hold of it, a list when there are several, then two to a row.
        ImGui::SetCursorScreenPos(pos);
        float y = pos.y;
        if (!l.locked) {
          ImGui::InvisibleButton("##grip", {size.x, 9 * u});
          if (ImGui::IsItemHovered()) {
            const std::string seen = l.shownIn(group), tab = tabOf(seen, l.named);
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            ImGui::SetTooltip("%s%s%s\nDrag this toolbar. Right-click for more.", seen.c_str(), tab.empty() ? "" : ", for the tab ", tab.c_str());
          }
          if (ImGui::IsItemActivated()) movingBar_ = {g, "", ImGui::GetIO().MousePos, false, false};
          if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) barMenu_ = group.current(), ImGui::OpenPopup("barmenu");
          grip(ImGui::GetWindowDrawList(), pos, {size.x, 9 * u}, u, ImGui::IsItemHovered());
          y += 9 * u;
        } else y += 4 * u;
        if (barMenuOpen()) {
          barContextMenu();
          ImGui::EndPopup();
        }
        strips_.push_back({{pos.x, pos.y, pos.x + size.x, y + (group.bars.size() > 1 ? strip : 0)}, g, int(group.bars.size())});
        if (group.bars.size() > 1 && g < int(l.groups.size())) {
          ImGui::SetCursorScreenPos({pos.x + 3 * u, y});
          ImGui::SetNextItemWidth(size.x - 6 * u);
          if (ImGui::BeginCombo("##which", group.current().c_str(), ImGuiComboFlags_NoArrowButton)) {
            for (int i = 0; i < int(group.bars.size()); ++i)
              if (ImGui::Selectable(group.bars[std::size_t(i)].c_str(), i == group.open)) l.pick(g, i);
            ImGui::EndCombo();
          }
          y += strip;
        }
        // Rows shrink a little before the last ones go into a list.
        const std::string seen = l.shownIn(l.groups[std::size_t(g)]);
        const Toolbar* t = l.find(seen);
        int rows = 0, inRow = 0, gaps = 0;
        if (t) for (auto& k : t->tools) if (k.gap()) ++gaps, inRow = 0; else if (inRow++ % 2 == 0) ++rows;
        const float room = pos.y + size.y - y - 4 * u, most = std::min(b, 32 * u);
        const float fit = rows ? std::clamp((room - gaps * 7 * u) / rows, 25 * u, most) : most;
        ImGui::SetCursorScreenPos({pos.x + 5 * u, y});
        if (pushPulling() && edge == Edge::Left) ppPanel({pos.x, y}, {size.x, pos.y + size.y - y});
        else if (wrap) wrapSide({pos.x, y}, {size.x, pos.y + size.y - y});
        else if (column) namedSide(seen, {pos.x, y}, {size.x, pos.y + size.y - y});
        else barButtons(seen, {size.x - 10 * u, room}, fit, true);
      }
      ImGui::End();
      ImGui::PopStyleVar(2);
    }
  }
  barsView_ = {at.x, at.y, right, at.w};
  return {at.x, at.y, right + rightW, at.w};
}

void App::floatingBars() {
  auto& l = bars();
  const float u = uiPx(), b = l.button * u, strip = ImGui::GetFrameHeight();
  std::string shut;
  for (int g = 0; g < int(l.groups.size()); ++g) {
    BarGroup group = l.groups[std::size_t(g)];
    if (group.edge != Edge::Float) continue;
    const Toolbar* t = l.find(l.shownIn(group));
    if (!t) continue;
    // Wide enough for eight at first; the height follows from the width.
    float all = 0;
    for (auto& k : t->tools) all += k.gap() ? 9 * u : b;
    const float head = ImGui::GetFrameHeight() + (group.bars.size() > 1 ? strip : 0) + 8 * u;
    const float wide = std::max((group.size.x > 0 ? group.size.x * u : std::clamp(all, 3 * b, 8 * b) + 10 * u), 3 * b);
    float x = 0;
    int rows = 1;
    for (auto& k : t->tools) {
      const float w = k.gap() ? 9 * u : b;
      if (x + w > wide - 9 * u) ++rows, x = 0;
      x += w;
    }
    const ImVec2 size{wide, head + float(rows) * b + 2 * u};
    const std::string id = (group.bars.size() == 1 ? l.shownIn(group) : "Toolbars") + "###float " + group.bars[0];
    const ImVec2 screen = ImGui::GetMainViewport()->Size;    // never out of reach, also on a smaller screen than last time
    const ImVec2 put{std::clamp(group.pos.x * u, 0.f, std::max(0.f, screen.x - size.x)), std::clamp(group.pos.y * u, 0.f, std::max(0.f, screen.y - size.y))};
    ImGui::SetNextWindowPos(put, barsMoved_ ? ImGuiCond_Always : ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({3 * b, size.y}, {4000, size.y});
    ImGui::SetNextWindowSize(size, barsMoved_ ? ImGuiCond_Always : ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * u, 3 * u});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {2 * u, 2 * u});
    bool open = true;
    const bool visible = ImGui::Begin(id.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | (l.locked ? ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize : 0));
    if (visible) {
      const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize(), c = ImGui::GetCursorScreenPos();
      if (!ImGui::IsWindowAppearing()) l.groups[std::size_t(g)].pos = {p.x / u, p.y / u}, l.groups[std::size_t(g)].size = {s.x / u, 0};
      // Its title bar moves it; let go near an edge or over other tabs and it stays there.
      if (ImGui::GetCurrentContext()->MovingWindow == ImGui::GetCurrentWindow() && !movingBar_.on) movingBar_ = {g, "", ImGui::GetIO().MouseClickedPos[0], true, true};
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::GetIO().MousePos.y < p.y + ImGui::GetFrameHeight() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) barMenu_ = group.current(), ImGui::OpenPopup("barmenu");
      float y = c.y;
      if (group.bars.size() > 1) barStrip(g, {c.x, y}, s.x - 8 * u, false), y += strip;
      else if (barMenuOpen()) {
        barContextMenu();
        ImGui::EndPopup();
      }
      strips_.push_back({{p.x, p.y, p.x + s.x, p.y + ImGui::GetFrameHeight()}, g, int(group.bars.size())});
      if (g < int(l.groups.size())) {
        ImGui::SetCursorScreenPos({c.x, y});
        barButtons(l.shownIn(l.groups[std::size_t(g)]), {s.x - 8 * u, p.y + s.y - y - 3 * u}, b, false);
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    if (!open) shut = group.bars[0];
  }
  barsMoved_ = false;
  if (!shut.empty())
    if (auto [g, i] = l.where(shut); g >= 0)
      for (auto& n : std::vector<std::string>(l.groups[std::size_t(g)].bars)) l.hide(n);
}

// ---- dragging -------------------------------------------------------------------------------------------------

void App::dragBars() {
  auto& l = bars();
  const float u = uiPx();
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool up = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
  ImDrawList* fg = ImGui::GetForegroundDrawList();
  auto show = [&](ImVec4 r) {
    fg->AddRectFilled({r.x, r.y}, {r.z, r.w}, IM_COL32(217, 115, 26, 70), 3 * u);
    fg->AddRect({r.x, r.y}, {r.z, r.w}, kOrange, 3 * u, 0, 1.5f * u);
  };
  auto label = [&](const std::string& s) {
    const ImVec2 ts = ImGui::CalcTextSize(s.c_str()), p{m.x + 12 * u, m.y + 14 * u};
    fg->AddRectFilled(p, {p.x + ts.x + 12 * u, p.y + ts.y + 6 * u}, IM_COL32(40, 42, 46, 230), 3 * u);
    fg->AddText({p.x + 6 * u, p.y + 3 * u}, IM_COL32(255, 255, 255, 255), s.c_str());
  };

  if (movingBar_.group >= 0) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || movingBar_.group >= int(l.groups.size())) movingBar_ = {};
    else if (!movingBar_.on && std::hypot(m.x - movingBar_.from.x, m.y - movingBar_.from.y) > 7 * u) movingBar_.on = true;
  }
  if (movingBar_.group >= 0 && movingBar_.on) {
    const BarGroup group = l.groups[std::size_t(movingBar_.group)];
    const bool whole = movingBar_.bar.empty() || group.bars.size() == 1;
    int into = -1, at = 0;
    ImVec4 mark{0, 0, 0, 0};
    for (auto& t : tabs_)
      if (within(t.box, m) && !(whole && t.group == movingBar_.group)) {
        into = t.group;
        const bool after = m.x > (t.box.x + t.box.z) / 2;
        at = t.index + after;
        const float x = after ? t.box.z : t.box.x;
        mark = {x - 2 * u, t.box.y, x + 2 * u, t.box.w};
      }
    if (into < 0)
      for (auto& s : strips_)
        if (within(s.box, m) && !(whole && s.group == movingBar_.group)) into = s.group, at = s.count, mark = s.box;
    std::optional<Edge> edge;
    if (into < 0) {
      const ImVec4 v = barsView_;
      const float r = 30 * u;
      if (m.y < v.y + r) edge = Edge::Top, mark = {v.x, v.y, v.z, v.y + r};
      else if (m.y > v.w - r) edge = Edge::Bottom, mark = {v.x, v.w - r, v.z, v.w};
      else if (m.x < v.x + r) edge = Edge::Left, mark = {v.x, v.y, v.x + 2 * r, v.w};
      else if (m.x > v.z - r && m.x < v.z + r) edge = Edge::Right, mark = {v.z - 2 * r, v.y, v.z, v.w};
      if (edge && whole && group.edge == *edge && l.groups.size() == 1) edge.reset();
    }
    if (!up) {
      if (into >= 0 || edge) show(mark);
      if (!movingBar_.floats) label((whole && group.bars.size() > 1 ? "These toolbars" : whole ? group.bars[0] : movingBar_.bar) + (into >= 0 ? "" : edge ? "" : ": let go to float it"));
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    } else {
      const std::string bar = movingBar_.bar;
      const int g = movingBar_.group;
      if (into >= 0) whole ? l.mergeGroup(g, into, at) : l.join(bar, into, at);
      else if (edge) whole ? l.dockGroup(g, *edge) : l.place({bar}, *edge);
      else if (!movingBar_.floats) {
        const Spot spot{(m.x - 30 * u) / u, (m.y - 10 * u) / u};
        l.place(whole ? group.bars : std::vector<std::string>{bar}, Edge::Float, spot);
        if (whole) l.groups.back().open = group.open;
        barsMoved_ = true;
      }
    }
  }
  if (up) movingBar_ = {};

  if (toolDrag_.index != -1 || toolDrag_.on) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) toolDrag_ = {};
    else if (!toolDrag_.on && std::hypot(m.x - toolDrag_.from.x, m.y - toolDrag_.from.y) > 6 * u) toolDrag_.on = true;
  }
  if (toolDrag_.on) {
    // Before or after the button under the mouse; in the free part of a toolbar, at its end.
    std::string bar;
    int at = 0;
    ImVec4 mark{0, 0, 0, 0};
    for (auto& s : slots_)
      if (within(s.box, m)) {
        const bool after = m.x > (s.box.x + s.box.z) / 2;
        bar = s.bar, at = s.index + after;
        const float x = after ? s.box.z : s.box.x;
        mark = {x - 1.5f * u, s.box.y, x + 1.5f * u, s.box.w};
      }
    if (bar.empty())
      for (auto& a : areas_)
        if (within(a.box, m)) bar = a.bar, at = int(l.find(bar) ? l.find(bar)->tools.size() : 0), mark = a.box;
    const bool copy = toolDrag_.bar.empty() || ImGui::GetIO().KeyCtrl, away = bar.empty() && !toolDrag_.bar.empty() && barsPage_;
    if (!up) {
      if (!bar.empty()) show(mark);
      const float size = l.button * u;
      fg->AddRectFilled({m.x + 8 * u, m.y + 8 * u}, {m.x + 8 * u + size, m.y + 8 * u + size}, col(ImGuiCol_PopupBg), 4 * u);
      if (!toolDrag_.tool.gap()) drawIcon3d(fg, toolDrag_.tool.icon.empty() ? toolDrag_.tool.left : toolDrag_.tool.icon, {m.x + 11 * u, m.y + 11 * u}, size - 6 * u, col(ImGuiCol_Text), iconAccent());
      if (away) label("Let go to take it away");
      else if (copy && !toolDrag_.bar.empty()) label("Copy");
    } else {
      const ToolDrag d = toolDrag_;
      if (!bar.empty()) {
        if (!copy) {
          l.take(d.bar, d.index);
          if (d.bar == bar && at > d.index) --at;
        }
        l.insert(bar, at, d.tool);
        editBar_ = bar, editTool_ = at;
      } else if (away) {
        l.take(d.bar, d.index);
        editTool_ = -1;
      }
    }
  } else if (up && toolDrag_.index >= 0 && barsPage_) {
    editBar_ = toolDrag_.bar, editTool_ = toolDrag_.index;      // a click: change this one
  }
  if (up) toolDrag_ = {}, saveBars();
}

}  // namespace ak::app
