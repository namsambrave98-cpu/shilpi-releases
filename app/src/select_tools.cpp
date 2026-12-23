// Selection on the Model screen: the selection filter (which kinds of object can be
// picked), window and crossing selection, and the remembered snap, filter and gumball
// settings.
#include "app.hpp"
#include "settings.hpp"

#include <akriti/tessellate.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace ak::app {

bool App::showHiddenNow() const {
  auto* in = session_.currentInput();
  if (!in || in->kind != InputKind::Objects || !in->anyState) return false;
  for (auto& [id, o] : doc_.state().objects)
    if (o->hidden && (!in->filter || in->filter(*o))) return true;
  return false;
}

bool App::selectable(const Object& o) const {
  // Hidden and locked objects are never picked, except by ShowSelected and UnlockSelected.
  auto* in = session_.currentInput();
  bool any = in && in->kind == InputKind::Objects && in->anyState;
  if (any) {
    if (!in->filter || !in->filter(o)) return false;
  } else if (!doc_.isSelectable(o)) {
    return false;
  }
  const SelectionFilter& f = selFilter_;
  if (!f.on) return true;
  if (o.annotation) return f.annotations;
  switch (o.kind()) {
    case GeomKind::Point: return f.points;
    case GeomKind::Curve: return f.curves;
    case GeomKind::Surface: return f.surfaces;
    case GeomKind::PolySurface:
    case GeomKind::Solid: return f.polysurfaces;
    case GeomKind::Mesh: return f.meshes;
    default: return true;
  }
}

namespace {
bool segHitsRect(double ax, double ay, double bx, double by, double x0, double y0, double x1, double y1) {
  // Liang–Barsky clip: does the segment pass through the rectangle?
  double t0 = 0, t1 = 1, dx = bx - ax, dy = by - ay;
  const double p[4] = {-dx, dx, -dy, dy}, q[4] = {ax - x0, x1 - ax, ay - y0, y1 - ay};
  for (int i = 0; i < 4; ++i) {
    if (std::abs(p[i]) < 1e-12) {
      if (q[i] < 0) return false;
      continue;
    }
    double t = q[i] / p[i];
    if (p[i] < 0) t0 = std::max(t0, t);
    else t1 = std::min(t1, t);
    if (t0 > t1) return false;
  }
  return true;
}
}  // namespace

std::vector<ObjectId> App::rectSelect(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw,
                                      std::uint32_t ph, bool crossing) const {
  if (x1 < x0) std::swap(x0, x1);
  if (y1 < y0) std::swap(y0, y1);
  std::set<ObjectId> out;
  if (crossing) {
    // Anything drawn inside the rectangle (visible pixels) ...
    for (auto id : v.vr->pickRect(doc_, v.cam, int(x0), int(y0), int(x1), int(y1))) out.insert(id);
  }
  // ... and, from the geometry, what lies inside or crosses it, hidden or not.
  for (auto& [id, e] : cache_.entries()) {
    auto o = doc_.get(id);
    if (!o || !e.mesh || !(doc_.isVisible(*o) || (o->hidden && showHiddenNow()))) continue;
    const DisplayMesh& m = *e.mesh;
    bool anyIn = false, allIn = true, any = false;
    auto test = [&](const Vec3& p) {
      double sx, sy;
      if (!v.cam.project(p, pw, ph, sx, sy)) {
        allIn = false;
        return;
      }
      any = true;
      bool in = sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1;
      anyIn |= in;
      allIn &= in;
    };
    for (auto& pl : m.edgePolylines) {
      double px = 0, py = 0;
      bool havePrev = false;
      for (auto& p : pl) {
        test(p);
        double sx, sy;
        bool okp = v.cam.project(p, pw, ph, sx, sy);
        if (crossing && okp && havePrev && !anyIn && segHitsRect(px, py, sx, sy, x0, y0, x1, y1)) anyIn = true;
        havePrev = okp, px = sx, py = sy;
      }
    }
    for (auto& p : m.vertices) test(p);
    if (crossing ? !anyIn : allIn)
      for (auto& p : m.meshVertices) {
        test(p);
        if (crossing ? anyIn : !allIn) break;
      }
    std::size_t n = m.positions.size() / 3, stride = std::max<std::size_t>(1, n / 4000);
    for (std::size_t i = 0; i < n; i += stride)
      test(Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]} + m.origin);
    if (!any) continue;
    if (crossing ? anyIn : allIn) out.insert(id);
  }
  std::vector<ObjectId> res;
  for (auto id : out)
    if (auto o = doc_.get(id); o && selectable(*o)) res.push_back(id);
  return res;
}

std::vector<ObjectId> App::withGroups(const std::vector<ObjectId>& ids) const {
  std::set<std::string> groups;
  std::set<ObjectId> out(ids.begin(), ids.end());
  for (auto id : ids)
    if (auto o = doc_.get(id); o && !o->groups.empty()) groups.insert(o->groups.back());
  if (!groups.empty())
    for (auto id : doc_.objectIds())
      if (auto o = doc_.get(id); o && doc_.isVisible(*o))
        for (auto& g : o->groups)
          if (groups.count(g)) out.insert(id);
  return {out.begin(), out.end()};
}

ObjectId App::filteredPick(const ViewPanel& v, double x, double y, std::uint32_t pw, std::uint32_t ph) const {
  auto ids = rectSelect(v, x - 5, y - 5, x + 5, y + 5, pw, ph, true);
  return ids.empty() ? kNoObject : ids.front();
}

void App::selectionFilterPopup() {
  bool changed = false;
  if (ImGui::BeginPopup("selfilter")) {
    ImGui::TextUnformatted("Selection filter");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Filter on", &selFilter_.on);
    ImGui::BeginDisabled(!selFilter_.on);
    changed |= ImGui::Checkbox("Points", &selFilter_.points);
    changed |= ImGui::Checkbox("Curves", &selFilter_.curves);
    changed |= ImGui::Checkbox("Surfaces", &selFilter_.surfaces);
    changed |= ImGui::Checkbox("Polysurfaces and solids", &selFilter_.polysurfaces);
    changed |= ImGui::Checkbox("Meshes", &selFilter_.meshes);
    changed |= ImGui::Checkbox("Annotations and text", &selFilter_.annotations);
    ImGui::SeparatorText("Sub-objects (for commands that take them)");
    changed |= ImGui::Checkbox("Edges", &selFilter_.edges);
    changed |= ImGui::Checkbox("Faces", &selFilter_.faces);
    ImGui::EndDisabled();
    ImGui::Separator();
    if (ImGui::Button("All")) {
      selFilter_ = SelectionFilter{};
      changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("None")) {
      selFilter_ = SelectionFilter{};
      selFilter_.points = selFilter_.curves = selFilter_.surfaces = selFilter_.polysurfaces = selFilter_.meshes =
          selFilter_.annotations = false;
      changed = true;
    }
    ImGui::EndPopup();
  }
  if (changed) applyFilterChange();
}

void App::applyFilterChange() {
  // Drop selected objects the filter now excludes, as Rhino does.
  std::vector<ObjectId> keep;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id); o && selectable(*o)) keep.push_back(id);
  if (keep.size() != doc_.selection().size()) doc_.selectOnly(keep);
  savePrefs();
}

void App::loadPrefs() {
  auto s = loadModelSettings();
  auto b = [&](const char* k, bool& v) {
    if (auto it = s.find(k); it != s.end()) v = it->second == "1";
  };
  b("snap.osnap", snaps_.osnap);
  b("snap.end", snaps_.end);
  b("snap.mid", snaps_.mid);
  b("snap.cen", snaps_.center);
  b("snap.near", snaps_.near);
  b("snap.point", snaps_.point);
  b("snap.int", snaps_.intersection);
  b("snap.perp", snaps_.perpendicular);
  b("snap.tan", snaps_.tangent);
  b("snap.quad", snaps_.quadrant);
  b("snap.knot", snaps_.knot);
  b("snap.vertex", snaps_.vertex);
  b("snap.project", snaps_.project);
  b("snap.grid", snaps_.grid);
  b("snap.ortho", snaps_.ortho);
  b("snap.planar", snaps_.planar);
  b("snap.locked", snapLocked_);
  b("ui.viewtabs", viewTabs_);
  b("view.crosshair", crosshair_);
  auto n = [&](const char* k, double& v) {
    if (auto it = s.find(k); it != s.end())
      if (double d = std::atof(it->second.c_str()); d > 0) v = d;
  };
  n("snap.step", snaps_.gridStep);
  n("snap.radius", snaps_.radiusPx);
  n("snap.orthoAngle", snaps_.orthoAngle);
  n("nudge.step", nudgeStep_[0]);
  n("nudge.ctrl", nudgeStep_[1]);
  n("nudge.shift", nudgeStep_[2]);
  n("drag.strength", dragStrength_);
  n("view.screenmm", screenMm_);
  if (auto it = s.find("file.autosave"); it != s.end()) autosaveMinutes_ = std::max(0.0, std::atof(it->second.c_str()));
  for (auto& [k, v] : s) {
    if (k.rfind("layout.", 0) == 0) windowLayouts_[k.substr(7)] = v;
    if (k == "drag.mode") dragMode_ = std::clamp(std::atoi(v.c_str()), 0, 2);
    if (k.rfind("key.", 0) == 0) keyOverrides_[k.substr(4)] = v;
    if (k.rfind("alias.", 0) == 0) aliases_[k.substr(6)] = v;
    if (k == "ui.icons") iconInk_ = std::clamp(std::atoi(v.c_str()), 0, 2);
    if (k.rfind("macro.", 0) == 0) {   // one line in the file: \\n between its lines
      std::string t;
      for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i] == '\\' && i + 1 < v.size()) t += v[++i] == 'n' ? '\n' : v[i];
        else t += v[i];
      macros_[k.substr(6)] = t;
    }
  }
  b("filter.on", selFilter_.on);
  b("filter.points", selFilter_.points);
  b("filter.curves", selFilter_.curves);
  b("filter.surfaces", selFilter_.surfaces);
  b("filter.polysurfaces", selFilter_.polysurfaces);
  b("filter.meshes", selFilter_.meshes);
  b("filter.annotations", selFilter_.annotations);
  b("filter.edges", selFilter_.edges);
  b("filter.faces", selFilter_.faces);
  b("filter.vertices", selFilter_.vertices);
  b("snap.meshes", snaps_.meshes);
  b("snap.smarttracking", smartTrack_);
  b("mouse.dragselected", dragSelectedOnly_);
  b("view.gradient", gradient_);
  b("snap.orthoup", orthoUp_);
  b("check.new", checkNew_);
  b("view.cullpoints", cullPoints_);
  b("gumball.on", gumballOn_);
  b("gumball.reset", gumballReset_);
  b("gumball.dynamic", gumballDynamic_);
  b("gumball.sizes", gumballSizes_);
  b("drag.copies", dragCopies_);
  b("ui.menus", menus_);
  b("ui.light", lightTheme_);
  b("ui.osnaps", snapBar_);
  b("ui.left", leftBar_);
  b("ui.right", rightBar_);
  b("ui.world", worldCoords_);
  n("ui.commandRows", cmdRows_);
  n("ui.size", uiSize_);
  n("ui.panelWidth", rightWidth_);
  n("view.border", render::Camera::extentsBorder);
  b("view.printdisplay", printDisplay_);
  b("view.linetypes", linetypeDisplay_);
  if (auto it = s.find("view.printthickness"); it != s.end() && std::atof(it->second.c_str()) > 0) printThickness_ = float(std::atof(it->second.c_str()));
  if (auto it = s.find("gumball.align"); it != s.end())
    gumballAlign_ = it->second == "World" ? GumballAlign::World : GumballAlign::CPlane;
}

void App::savePrefs() const {
  std::map<std::string, std::string> s;
  auto b = [&](const char* k, bool v) { s[k] = v ? "1" : "0"; };
  b("snap.osnap", snaps_.osnap);
  b("snap.end", snaps_.end);
  b("snap.mid", snaps_.mid);
  b("snap.cen", snaps_.center);
  b("snap.near", snaps_.near);
  b("snap.point", snaps_.point);
  b("snap.int", snaps_.intersection);
  b("snap.perp", snaps_.perpendicular);
  b("snap.tan", snaps_.tangent);
  b("snap.quad", snaps_.quadrant);
  b("snap.knot", snaps_.knot);
  b("snap.vertex", snaps_.vertex);
  b("snap.project", snaps_.project);
  b("snap.grid", snaps_.grid);
  b("snap.ortho", snaps_.ortho);
  b("snap.planar", snaps_.planar);
  b("snap.locked", snapLocked_);
  b("ui.viewtabs", viewTabs_);
  b("view.crosshair", crosshair_);
  auto n = [&](const char* k, double v) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    s[k] = buf;
  };
  n("snap.step", snaps_.gridStep);
  n("snap.radius", snaps_.radiusPx);
  n("snap.orthoAngle", snaps_.orthoAngle);
  n("nudge.step", nudgeStep_[0]);
  n("nudge.ctrl", nudgeStep_[1]);
  n("nudge.shift", nudgeStep_[2]);
  n("drag.strength", dragStrength_);
  n("view.screenmm", screenMm_);
  for (auto& [k, v] : keyOverrides_) s["key." + k] = v;
  for (auto& [k, v] : aliases_) s["alias." + k] = v;
  s["ui.icons"] = std::to_string(iconInk_);
  n("ui.size", uiSize_);
  n("file.autosave", autosaveMinutes_);
  for (auto& [k, v] : macros_) {
    std::string t;
    for (char c : v) t += c == '\n' ? std::string("\\n") : c == '\\' ? std::string("\\\\") : c == '\r' ? std::string() : std::string(1, c);
    s["macro." + k] = t;
  }
  b("filter.on", selFilter_.on);
  b("filter.points", selFilter_.points);
  b("filter.curves", selFilter_.curves);
  b("filter.surfaces", selFilter_.surfaces);
  b("filter.polysurfaces", selFilter_.polysurfaces);
  b("filter.meshes", selFilter_.meshes);
  b("filter.annotations", selFilter_.annotations);
  b("filter.edges", selFilter_.edges);
  b("filter.faces", selFilter_.faces);
  b("filter.vertices", selFilter_.vertices);
  b("snap.meshes", snaps_.meshes);
  b("snap.smarttracking", smartTrack_);
  b("mouse.dragselected", dragSelectedOnly_);
  b("view.gradient", gradient_);
  b("snap.orthoup", orthoUp_);
  b("check.new", checkNew_);
  b("view.cullpoints", cullPoints_);
  b("gumball.on", gumballOn_);
  b("gumball.reset", gumballReset_);
  b("gumball.dynamic", gumballDynamic_);
  b("gumball.sizes", gumballSizes_);
  b("drag.copies", dragCopies_);
  b("ui.menus", menus_);
  b("ui.light", lightTheme_);
  b("ui.osnaps", snapBar_);
  b("ui.left", leftBar_);
  b("ui.right", rightBar_);
  b("ui.world", worldCoords_);
  n("ui.commandRows", cmdRows_);
  n("ui.panelWidth", rightWidth_);
  n("view.border", render::Camera::extentsBorder);
  b("view.printdisplay", printDisplay_);
  b("view.linetypes", linetypeDisplay_);
  s["view.printthickness"] = std::to_string(printThickness_);
  s["gumball.align"] = gumballAlign_ == GumballAlign::World ? "World" : "CPlane";
  s["drag.mode"] = std::to_string(dragMode_);
  for (auto& [k, v] : windowLayouts_) s["layout." + k] = v;
  saveModelSettings(s);
}

}  // namespace ak::app
