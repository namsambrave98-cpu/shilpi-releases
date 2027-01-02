// The small toolbar beside a pick (Ctrl+K), and views of one part, one grid line or a work
// area. A view here is the model with the rest hidden; "Whole model" brings it back.
#include "ui.hpp"

#include <akriti/units.hpp>
#include <akriti/steel/commands.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ak::app {

namespace {
// A picked component stands for what it made and the members it joins.
std::set<ObjectId> withWhatBelongs(const Document& doc, const std::vector<ObjectId>& picked) {
  std::set<ObjectId> out(picked.begin(), picked.end());
  std::set<ObjectId> joints;
  for (ObjectId id : picked)
    if (const steel::Entity* e = steel::entityOf(doc, id); e && e->as<steel::JointData>()) joints.insert(id);
  if (joints.empty()) return out;
  for (ObjectId id : steel::steelObjects(doc))
    if (joints.count(steel::entityOf(doc, id)->owner)) out.insert(id);
  for (ObjectId j : joints)
    for (ObjectId in : steel::entityOf(doc, j)->as<steel::JointData>()->inputs) out.insert(in);
  return out;
}
}  // namespace

// part; area; grid <x|y|z> <number>; all
void App::steelView(const std::string& what, const std::string& axis, int index) {
  steelUi().lineAxis = -1;
  if (what == "all") {
    views_[activeView_].cam.customCPlane.reset();
    runShortcut("Unisolate");
    runShortcut("SetView Perspective");
    runShortcut("Zoom Extents");
    return print("The whole model");
  }
  std::vector<ObjectId> picked;
  for (ObjectId id : doc_.selection())
    if (steel::entityOf(doc_, id)) picked.push_back(id);

  std::set<ObjectId> keep;
  std::string named, look;
  std::optional<Plane> standing;   // the grid line's own plane: points picked in the air of its view lie on it
  if (what == "part") {
    if (picked.empty()) return print("Pick a part or a component first");
    keep = withWhatBelongs(doc_, picked);
    named = "the picked pieces";
  } else if (what == "area") {
    if (picked.empty()) return print("Pick the pieces the work area should surround");
    BBox area;
    for (ObjectId id : withWhatBelongs(doc_, picked))
      if (auto o = doc_.get(id)) area.add(measure::box(*o));
    const Vec3 room = Vec3{500, 500, 500} / units::mm(doc_);
    area.min = area.min - room, area.max = area.max + room;
    for (ObjectId id : steel::steelObjects(doc_))
      if (auto o = doc_.get(id)) {
        const BBox b = measure::box(*o);
        if (b.min.x <= area.max.x && b.max.x >= area.min.x && b.min.y <= area.max.y && b.max.y >= area.min.y && b.min.z <= area.max.z &&
            b.max.z >= area.min.z)
          keep.insert(id);
      }
    named = "the work area";
  } else {
    const steel::GridData* grid = nullptr;
    for (ObjectId id : steel::steelObjects(doc_))
      if (const auto* g = steel::entityOf(doc_, id)->as<steel::GridData>()) {
        grid = g;
        break;
      }
    if (!grid) return print("There is no grid yet");
    const int a = axis == "y" ? 1 : axis == "z" ? 2 : 0;
    const std::vector<double>& places = a == 0 ? grid->x : a == 1 ? grid->y : grid->z;
    const std::vector<std::string>& names = a == 0 ? grid->xNames : a == 1 ? grid->yNames : grid->zNames;
    if (index < 0 || index >= int(places.size())) return print("The grid has no such line");
    const double c = std::cos(grid->angle * 3.14159265358979323846 / 180), s = std::sin(grid->angle * 3.14159265358979323846 / 180);
    const double at = places[std::size_t(index)];
    // What reaches into a slab round the line, in the grid's own directions.
    for (ObjectId id : steel::steelObjects(doc_)) {
      if (steel::entityOf(doc_, id)->as<steel::GridData>()) continue;
      auto o = doc_.get(id);
      if (!o) continue;
      BBox b = measure::box(*o);
      b.min = b.min * units::mm(doc_), b.max = b.max * units::mm(doc_);  // the grid's numbers are millimetres
      double lo = 1e300, hi = -1e300;
      for (int k = 0; k < 8; ++k) {
        const Vec3 p = Vec3{k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z} - grid->origin;
        const double v = a == 0 ? p.x * c + p.y * s : a == 1 ? -p.x * s + p.y * c : p.z;
        lo = std::min(lo, v), hi = std::max(hi, v);
      }
      if (lo <= at + 400 && hi >= at - 400) keep.insert(id);
    }
    named = "grid " + std::string(a == 0 ? "" : a == 1 ? "" : "level ") +
            (index < int(names.size()) ? names[std::size_t(index)] : std::to_string(index + 1));
    look = a == 0 ? "Right" : a == 1 ? "Front" : "Top";
    const Vec3 gx{c, s, 0}, gy{-s, c, 0}, up{0, 0, 1};
    Plane p;
    p.origin = (grid->origin + (a == 0 ? gx : a == 1 ? gy : up) * at) / units::mm(doc_);
    p.xAxis = a == 0 ? gy : gx, p.yAxis = a == 2 ? gy : up;
    standing = p;
    steelUi().lineAxis = a, steelUi().lineIndex = index;
  }
  if (keep.empty()) return print("Nothing stands there");

  runShortcut("Unisolate");
  {
    Transaction tx(doc_, "View of " + named);
    for (ObjectId id : doc_.objectIds()) {
      auto o = doc_.get(id);
      if (!o || keep.count(id) || o->hidden || doc_.isLocked(*o) || !doc_.isVisible(*o)) continue;
      if (const steel::Entity* e = steel::entityOf(doc_, id); e && e->as<steel::GridData>()) continue;
      Object n = *o;
      n.hidden = 2;   // as Isolate does, so Unisolate brings it back
      doc_.replace(id, n);
    }
  }
  if (!look.empty()) runShortcut("SetView " + look);
  if (standing) {
    SteelUi& ui = steelUi();
    views_[activeView_].cam.customCPlane = standing;
    ui.lineView = activeView_, ui.lineKind = views_[activeView_].cam.kind, ui.linePlane = standing;
  }
  runShortcut("Zoom Extents");
  print("Showing " + named + ". Right click, Views, Whole model brings the rest back");
}

// The right-click menu's Views list.
void App::steelViewsMenu() {
  if (!ImGui::BeginMenu("Views")) return;
  const steel::GridData* grid = nullptr;
  for (ObjectId id : steel::steelObjects(doc_))
    if (const auto* g = steel::entityOf(doc_, id)->as<steel::GridData>()) {
      grid = g;
      break;
    }
  if (grid && ImGui::BeginMenu("Along grid line")) {
    const char* axes[] = {"x", "y", "z"};
    for (int a = 0; a < 3; ++a) {
      const std::vector<double>& places = a == 0 ? grid->x : a == 1 ? grid->y : grid->z;
      const std::vector<std::string>& names = a == 0 ? grid->xNames : a == 1 ? grid->yNames : grid->zNames;
      for (std::size_t i = 0; i < places.size(); ++i) {
        const std::string name = i < names.size() ? names[i] : std::to_string(i + 1);
        const std::string label = (a == 2 ? "Level " : "Line ") + name + "##" + axes[a] + std::to_string(i);
        if (ImGui::MenuItem(label.c_str())) steelView("grid", axes[a], int(i));
      }
      if (a < 2) ImGui::Separator();
    }
    ImGui::EndMenu();
  }
  const bool any = !doc_.selection().empty();
  if (ImGui::MenuItem("Of the picked pieces", nullptr, false, any)) steelView("part", "", 0);
  if (ImGui::MenuItem("Work area round the pick", nullptr, false, any)) steelView("area", "", 0);
  if (ImGui::MenuItem("Whole model")) steelView("all", "", 0);
  ImGui::EndMenu();
}

void App::steelContextToolbar() {
  SteelUi& ui = steelUi();
  std::vector<ObjectId> picked;
  for (ObjectId id : doc_.selection())
    if (steel::entityOf(doc_, id)) picked.push_back(id);
  // It appears where the pointer was when the pick changed.
  if (picked != ui.barFor) {
    ui.barFor = picked;
    const ImVec2 m = ImGui::GetMousePos();
    ui.barAt = {m.x + 18 * uiPx(), m.y + 46 * uiPx()};   // clear of the handles
    ui.barHidden = false;
  }
  if (!ui.toolbar || ui.barHidden || picked.empty() || ui.open >= 0 || ui.dialog.open || ui.drag.on ||
      session_.status() == CommandSession::Status::Collecting)
    return;

  // What the pick is: one component, or pieces.
  ObjectId joint = kNoObject;
  int joints = 0;
  for (ObjectId id : picked)
    if (steel::entityOf(doc_, id)->as<steel::JointData>()) joint = id, ++joints;
  if (joints == 1 && !std::all_of(picked.begin(), picked.end(), [&](ObjectId id) {
        return id == joint || steel::entityOf(doc_, id)->owner == joint;
      }))
    joint = kNoObject;
  if (joints != 1) joint = kNoObject;
  const steel::Entity& first = *steel::entityOf(doc_, picked.front());
  const auto* part = picked.size() == 1 ? first.as<steel::PartData>() : nullptr;

  const float u = uiPx();
  // Inside the view, by its own size: over the panels it would hide the properties of what was picked.
  const ViewPanel& v = views_[activeView_];
  const ImVec2 own = ui.barSize.x > 0 ? ui.barSize : ImVec2{430 * u, 64 * u};
  ImGui::SetNextWindowPos({std::max(v.pos.x, std::min(ui.barAt.x, v.pos.x + v.size.x - own.x - 4 * u)),
                           std::max(v.pos.y, std::min(ui.barAt.y, v.pos.y + v.size.y - own.y - 4 * u))});
  ImGui::Begin("##steelbar", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
  if (joint != kNoObject) {
    const auto* j = steel::entityOf(doc_, joint)->as<steel::JointData>();
    ImGui::TextUnformatted(doc_.get(joint)->name.c_str());
    if (ImGui::Button("Dialog")) steelOpenDialog(j->number);
    ImGui::SameLine();
  } else if (picked.size() == 1) {
    std::string title = doc_.get(picked.front())->name;
    if (part) title = part->name + "  " + part->profile + "  " + part->material;
    ImGui::TextUnformatted(title.c_str());
  } else {
    ImGui::Text("%zu picked", picked.size());
  }
  // class colour
  if (part && first.owner == kNoObject) {
    const Color now = steel::classColor(part->klass);
    if (ImGui::ColorButton("Class", {now.r / 255.f, now.g / 255.f, now.b / 255.f, 1}, ImGuiColorEditFlags_NoTooltip)) ImGui::OpenPopup("class");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Class %d", part->klass);
    if (ImGui::BeginPopup("class")) {
      for (int k = 1; k <= 14; ++k) {
        const Color c = steel::classColor(k);
        ImGui::PushID(k);
        if (ImGui::ColorButton("c", {c.r / 255.f, c.g / 255.f, c.b / 255.f, 1}, ImGuiColorEditFlags_NoTooltip)) {
          steel::Entity e = first;
          if (steel::setProperty(e, "class", std::to_string(k))) {
            Transaction tx(doc_, "Class");
            steel::update(doc_, picked.front(), e);
          }
          ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::Text("%d", k);
        if (k % 7 != 0) ImGui::SameLine();
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine();
    // where the profile sits against the picked points
    for (const auto& [label, line, tip] : {std::tuple{"Plane", "SteelShift onplane 1 wrap", "Left, middle, right of the line"},
                                           std::tuple{"Depth", "SteelShift depth 1 wrap", "Behind, middle, in front"},
                                           std::tuple{"Turn", "SteelShift rotation 1", "Front, top, back, below"}}) {
      if (part->form == steel::PartData::PlateForm && std::string(label) != "Depth") continue;   // a plate has only a depth
      if (ImGui::Button(label)) steelKeyCommand(line);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
      ImGui::SameLine();
    }
  }
  if (picked.size() == 1 || joint != kNoObject) {
    if (ImGui::Button("Copy props")) {
      doc_.selectOnly({joint != kNoObject ? joint : picked.front()});
      steelKeyCommand("SteelCopyProperties");
      ui.barFor = {joint != kNoObject ? joint : picked.front()};
    }
    ImGui::SameLine();
  }
  if (!ui.copiedKind.empty()) {
    if (ImGui::Button("Paste")) steelKeyCommand("SteelPasteProperties");
    ImGui::SameLine();
  }
  if (ImGui::Button("View")) steelView("part", "", 0);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show only this");
  if (part) {
    // its drawing, once there is one
    if (ui.marksAt != doc_.contentCounter()) ui.marks = steel::marks(doc_), ui.marksAt = doc_.contentCounter();
    const auto m = ui.marks.find(picked.front());
    if (m != ui.marks.end()) {
      const steel::Project pr = steel::project(doc_);
      for (const auto& d : pr.drawings)
        if ((d.type == 'A' && d.mark == m->second.shownAssembly()) || (d.type == 'W' && d.mark == m->second.shownPart())) {
          ImGui::SameLine();
          ImGui::PushID(d.id);
          if (ImGui::Button(d.type == 'A' ? "Assembly drawing" : "Part drawing")) ui.open = d.id, ui.zoom = 1, ui.pan = {0, 0};
          ImGui::PopID();
        }
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("x")) ui.barHidden = true;
  ui.barSize = ImGui::GetWindowSize();
  ImGui::End();
}

}  // namespace ak::app
