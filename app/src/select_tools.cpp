// Selection on the Model screen: the selection filter (which kinds of object can be
// picked), window and crossing selection, and the remembered snap, filter and gumball
// settings.
#include "app.hpp"
#include "steel/ui.hpp"
#include "scenes_panel.hpp"
#include "settings.hpp"

#include <akriti/hatching.hpp>
#include <akriti/tessellate.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

namespace ak::app {

bool App::showHiddenNow() const {
  auto* in = session_.currentInput();
  if (!in || in->kind != InputKind::Objects || !in->anyState) return false;
  for (auto& [id, o] : doc_.state().objects)
    if (o->hidden && (!in->filter || in->filter(*o))) return true;
  return false;
}

namespace {
// The order the switches are saved in.
constexpr bool steel::Switches::*kSteelKinds[] = {&steel::Switches::parts, &steel::Switches::joints, &steel::Switches::bolts,
                                                  &steel::Switches::welds, &steel::Switches::grids,  &steel::Switches::lines,
                                                  &steel::Switches::other};
}  // namespace

bool App::selectable(const Object& o) const {
  // Hidden and locked objects are never picked, except by ShowSelected and UnlockSelected.
  auto* in = session_.currentInput();
  bool any = in && in->kind == InputKind::Objects && in->anyState;
  if (any) {
    if (!in->filter || !in->filter(o)) return false;
  } else if (!doc_.isSelectable(o)) {
    return false;
  }
  // Structural has its own switches; a command that asks for objects still gets what it asks for.
  if (persona_ == Persona::Structural) {
    if (steel_ && !(in && in->kind == InputKind::Objects)) return steel::allowed(doc_, o.id, steel_->pick);
    return true;
  }
  const SelectionFilter& f = selFilter_;
  if (!f.on) return true;
  if (hatching::isHatch(o)) return f.hatches;
  if (o.annotation) return f.annotations;
  if (o.subd) return f.subds;
  if (o.kind() == GeomKind::Point && o.shape.ShapeType() == TopAbs_COMPOUND) return f.clouds;
  switch (o.kind()) {
    case GeomKind::Block: return f.blocks;
    case GeomKind::Light: return f.lights;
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
    for (auto id : v.vr->pickRect(shownDoc(), v.cam, int(x0), int(y0), int(x1), int(y1))) out.insert(realId(id));
  }
  // ... and, from the geometry, what lies inside or crosses it, hidden or not.
  for (auto& [id, e] : cache_.entries()) {
    auto o = doc_.get(id);
    if (!o || !e.ready || !(doc_.isVisible(*o) || (o->hidden && showHiddenNow()))) continue;
    // Its box on the screen first: outside the window or inside it says all, and most objects end there.
    if (e.box.valid()) {
      double bx0 = 1e300, by0 = 1e300, bx1 = -1e300, by1 = -1e300;
      bool seen = true;
      for (int i = 0; i < 8 && seen; ++i) {
        double sx, sy;
        seen = v.cam.project({i & 1 ? e.box.max.x : e.box.min.x, i & 2 ? e.box.max.y : e.box.min.y, i & 4 ? e.box.max.z : e.box.min.z}, pw, ph, sx, sy);
        bx0 = std::min(bx0, sx), by0 = std::min(by0, sy), bx1 = std::max(bx1, sx), by1 = std::max(by1, sy);
      }
      if (seen && (bx1 < x0 || bx0 > x1 || by1 < y0 || by0 > y1)) continue;
      if (seen && bx0 >= x0 && bx1 <= x1 && by0 >= y0 && by1 <= y1) {
        out.insert(id);
        continue;
      }
    }
    const auto whole = cache_.mesh(e);
    const DisplayMesh& m = *whole;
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
  auto out = doc_.withGroups(ids);
  if (persona_ == Persona::Structural && steel_) {
    // A click takes the component or assembly the switches say; Alt takes the whole assembly.
    return steel::pickedInWindow(doc_, out, steel_->pick, ImGui::GetIO().KeyAlt, &steel_->index);
  }
  std::erase_if(out, [&](ObjectId id) {  // the selection filter holds for the rest of the group too
    auto o = doc_.get(id);
    return o && !selectable(*o) && std::find(ids.begin(), ids.end(), id) == ids.end();
  });
  return out;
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
    changed |= ImGui::Checkbox("Hatches", &selFilter_.hatches);
    changed |= ImGui::Checkbox("Blocks", &selFilter_.blocks);
    changed |= ImGui::Checkbox("SubD", &selFilter_.subds);
    changed |= ImGui::Checkbox("Point clouds", &selFilter_.clouds);
    changed |= ImGui::Checkbox("Lights", &selFilter_.lights);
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
      selFilter_.hatches = selFilter_.blocks = selFilter_.subds = selFilter_.clouds = selFilter_.lights = false;
      changed = true;
    }
    ImGui::EndPopup();
  }
  if (changed) applyFilterChange();
}

// ---- which of these? -------------------------------------------------------------------------------------

// The objects whose lines pass within reach of a click, the nearest first. In a shaded view those hidden
// well behind the front one are left out.
bool App::offerChoice(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph, ImVec2 at) {
  if (!choiceList_) return false;
  const double reach = 5 * uiPx();
  const Vec3 eye = v.cam.eye(), look = v.cam.forward();
  struct Near { ObjectId id; double depth, last; };   // of the lines within reach, the front one and the one at the back
  std::vector<Near> found;
  // While a command asks for objects, only those it can take are offered.
  const InputSpec* wanted = commandWantsObjects() ? session_.currentInput() : nullptr;
  for (auto& [id, e] : cache_.entries()) {
    if (!e.ready || !e.box.valid()) continue;
    const BBox& b = e.box;
    // Its box on the screen first: most objects end there.
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    bool behind = false;
    for (int i = 0; i < 8 && !behind; ++i) {
      double sx, sy;
      if (!v.cam.project({i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z}, pw, ph, sx, sy)) behind = true;
      else x0 = std::min(x0, sx), y0 = std::min(y0, sy), x1 = std::max(x1, sx), y1 = std::max(y1, sy);
    }
    if (!behind && (mx < x0 - reach || mx > x1 + reach || my < y0 - reach || my > y1 + reach)) continue;
    auto o = doc_.get(id);
    if (!o || !selectable(*o) || !(doc_.isVisible(*o) || (o->hidden && showHiddenNow()))) continue;
    if (wanted && wanted->filter && !wanted->filter(*o)) continue;
    const auto lines = cache_.lines(e);
    const DisplayMesh& m = *lines;
    double depth = 1e300, last = -1e300;
    bool hit = false;
    auto near = [&](const Vec3& a, double ax, double ay, const Vec3& b, double bx, double by) {
      const double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
      const double t = l2 > 0 ? std::clamp(((mx - ax) * dx + (my - ay) * dy) / l2, 0.0, 1.0) : 0;
      if (const double d = std::hypot(ax + dx * t - mx, ay + dy * t - my); d <= reach) {
        const double z = (a + (b - a) * t - eye).dot(look);
        depth = std::min(depth, z), last = std::max(last, z), hit = true;
      }
    };
    for (auto& pl : m.edgePolylines) {
      double px = 0, py = 0;
      bool have = false;
      for (std::size_t i = 0; i < pl.size(); ++i) {
        double sx, sy;
        const bool ok = v.cam.project(pl[i], pw, ph, sx, sy);
        if (ok && have) near(pl[i - 1], px, py, pl[i], sx, sy);
        have = ok, px = sx, py = sy;
      }
    }
    if (m.edgePolylines.empty())
      for (auto& p : m.vertices)
        if (double sx, sy; v.cam.project(p, pw, ph, sx, sy)) near(p, sx, sy, p, sx, sy);
    if (hit) found.push_back({id, depth, last});
  }
  if (found.size() < 2) return false;
  std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.depth < b.depth; });
  const double behind = found[0].last + 4 * reach * v.cam.mmPerPixel(ph);
  const bool solid = (v.opt.shaded || v.opt.rendered) && !v.opt.xray;
  Choice c;
  std::set<ObjectId> have;
  for (auto& f : found) {
    if (solid && f.depth > behind) break;
    if (have.count(f.id)) continue;                          // the rest of a group already in the list
    for (auto g : withGroups({f.id})) have.insert(g);
    c.ids.push_back(f.id);
    render::PickHit h;
    h.id = f.id;
    c.where.push_back(pickPoint(v, h, mx, my, pw, ph));
    if (int(c.ids.size()) == (prefs_.menuAutoHeight ? prefs_.menuMax : prefs_.menuCount)) break;
  }
  if (c.ids.size() < 2) return false;
  c.at = at, c.fresh = true;
  c.add = ImGui::GetIO().KeyShift, c.away = ImGui::GetIO().KeyCtrl;
  choice_ = std::move(c);
  return true;
}

void App::pickObject(ObjectId id, bool add, bool away) {
  if (commandWantsObjects()) {
    giveObjects({id}, away);
    return;
  }
  subSel_.clear();
  const auto ids = withGroups({id});
  if (!add && !away) return doc_.selectOnly(ids);
  for (auto i : ids) doc_.select(i, !away);
}

void App::choiceMenu() {
  if (choice_.ids.empty()) return;
  if (std::exchange(choice_.fresh, false)) ImGui::OpenPopup("##which");
  choice_.hover = kNoObject;
  const float u = uiPx();
  const bool stays = !prefs_.menuAtCursor && pickMenuAt_.x >= 0;
  const ImVec2 at = stays ? pickMenuAt_ : ImVec2{choice_.at.x + float(prefs_.menuX) * u, choice_.at.y + float(prefs_.menuY) * u};
  ImGui::SetNextWindowPos(at, ImGuiCond_Appearing);
  if (!prefs_.menuTitle) ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0);
  const bool open = ImGui::BeginPopup("##which");
  if (!prefs_.menuTitle) ImGui::PopStyleVar();
  if (!open) return void(choice_ = Choice{});
  pickMenuAt_ = ImGui::GetWindowPos();
  if (prefs_.menuTitle) ImGui::TextDisabled("Pick one"), ImGui::Separator();
  ObjectId pick = kNoObject;
  std::optional<Vec3> where;
  for (std::size_t i = 0; i < choice_.ids.size(); ++i) {
    auto o = doc_.get(choice_.ids[i]);
    if (!o) continue;
    const Color c = doc_.displayColor(*o);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    std::string name = geomKindName(o->kind());
    if (prefs_.menuText == 0 && !o->name.empty()) name += "  " + o->name;
    if (prefs_.menuText == 1)
      if (const Layer* l = doc_.layer(o->layer)) name += "  on " + l->name;
    if (!o->groups.empty() && prefs_.menuText != 2) name += "  (group)";
    if (ImGui::Selectable(("     " + name + "##" + std::to_string(o->id)).c_str())) pick = o->id, where = i < choice_.where.size() ? choice_.where[i] : std::nullopt;
    if (ImGui::IsItemHovered() && prefs_.menuHighlight) choice_.hover = o->id;
    const float h = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled({p.x + 2 * u, p.y + 2 * u}, {p.x + h - 2 * u, p.y + h - 2 * u}, IM_COL32(c.r, c.g, c.b, 255), 2 * u);
  }
  ImGui::Separator();
  bool all = prefs_.menuSelectAll && ImGui::Selectable("     Select all");
  if (ImGui::Selectable("     None")) ImGui::CloseCurrentPopup();
  const bool add = choice_.add, away = choice_.away;
  if (pick != kNoObject || all) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
  if (all) {
    const std::vector<ObjectId> ids = choice_.ids;
    choice_ = Choice{};
    for (std::size_t i = 0; i < ids.size(); ++i) pickObject(ids[i], add || i > 0, away);
  } else if (pick != kNoObject) {
    choice_ = Choice{};
    if (where && commandWantsObjects() && !away) session_.pickedAt(pick, *where);
    pickObject(pick, add, away);
  }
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
  startValues_ = prefValues();
  const auto kept = loadModelSettings();
  useValues(kept);
  restoreRemembered(kept);   // what commands were last run with
}

void App::useValues(const std::map<std::string, std::string>& s) {
  readPrefs(prefs_, s);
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
  if (auto it = s.find("sketch.size"); it != s.end()) grabSize_ = std::clamp(std::atoi(it->second.c_str()), 0, 4096);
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
    if (k == "ui.panels") {
      std::vector<PanelStack> all;
      std::istringstream parts(v);
      for (std::string one; std::getline(parts, one, '|') && all.size() < 2;) {
        PanelStack p;
        std::istringstream in(one);
        std::string name;
        if (std::getline(in, name, ',')) p.open = std::max(0, std::atoi(name.c_str()));
        while (std::getline(in, name, ',')) if (!name.empty()) p.panels.push_back(name == "Views" ? "Scenes" : name);   // its name before
        all.push_back(std::move(p));
      }
      if (all.size() == 2 && !(all[0].panels.empty() && all[1].panels.empty())) {
        // Settings from before there were scenes: the panel is offered once, beside the layers.
        const bool there = std::any_of(all.begin(), all.end(), [](auto& p) { return std::count(p.panels.begin(), p.panels.end(), "Scenes") > 0; });
        if (!there && !s.count("ui.scenePictures")) all[0].panels.push_back("Scenes");
        stacks_ = all;
      }
    }
    if (k == "steel.off") {
      const int off = std::atoi(v.c_str());
      for (int i = 0; i < 7; ++i) steelUi().pick.*kSteelKinds[i] = !(off >> i & 1);
    }
    if (k == "steel.level") steelUi().pick.level = steel::Switches::Level(std::clamp(std::atoi(v.c_str()), 0, 3));
    if (k == "export.dxf") dxfScheme_ = std::clamp(std::atoi(v.c_str()), 0, 2);
    if (k == "import.skp") skpBits_ = std::atoi(v.c_str()) & 127;
    if (k == "ui.look") look_ = std::clamp(std::atoi(v.c_str()), 0, kLooks - 1);
    if (k == "ui.iconStyle") iconStyle_ = std::clamp(std::atoi(v.c_str()), 0, 5);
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
  b("filter.hatches", selFilter_.hatches);
  b("filter.blocks", selFilter_.blocks);
  b("filter.subds", selFilter_.subds);
  b("filter.clouds", selFilter_.clouds);
  b("filter.lights", selFilter_.lights);
  b("filter.edges", selFilter_.edges);
  b("filter.faces", selFilter_.faces);
  b("filter.vertices", selFilter_.vertices);
  b("snap.meshes", snaps_.meshes);
  b("snap.smarttracking", smartTrack_);
  b("mouse.dragselected", dragSelectedOnly_);
  b("mouse.choice", choiceList_);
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
  b("ui.named", named_);
  b("ui.motion", motion_);
  b("ui.right", rightBar_);
  b("ui.scenePictures", scenes_->bigPictures);
  b("ui.world", worldCoords_);
  n("ui.historyRows", cmdRows_);
  n("ui.size", uiSize_);
  n("ui.panelWidth", rightWidth_);
  n("ui.panelSplit", panelSplit_);
  n("view.border", render::Camera::extentsBorder);
  b("view.printdisplay", printDisplay_);
  b("view.printcolors", printColors_);
  b("view.linetypes", linetypeDisplay_);
  if (auto it = s.find("view.printthickness"); it != s.end() && std::atof(it->second.c_str()) > 0) printThickness_ = float(std::atof(it->second.c_str()));
  if (auto it = s.find("print.options"); it != s.end()) printPrefs_ = it->second;
  if (auto it = s.find("cplane.automode"); it != s.end()) autoMode_ = std::clamp(std::atoi(it->second.c_str()), 0, 2);
  if (auto it = s.find("gumball.align"); it != s.end())
    gumballAlign_ = it->second == "World" ? GumballAlign::World : it->second == "View" ? GumballAlign::View
                    : it->second == "CPlane" ? GumballAlign::CPlane : GumballAlign::Object;
  modelAidSettings([&](const char* k, bool& v) { b(k, v); }, [&](const char* k, double& v) { n(k, v); });
  track_.maxPoints = std::clamp(track_.maxPoints, 1, 40);
  prefsChanged();
}

std::map<std::string, std::string> App::prefValues() const {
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
  if (grabSize_) s["sketch.size"] = std::to_string(grabSize_);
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
  s["ui.look"] = std::to_string(look_);
  s["ui.iconStyle"] = std::to_string(iconStyle_);
  s["ui.icons"] = std::to_string(iconInk_);
  s["export.dxf"] = std::to_string(dxfScheme_);
  s["import.skp"] = std::to_string(skpBits_);
  std::string stacks;
  for (auto& p : stacks_) {
    stacks += std::to_string(p.open);
    for (auto& name : p.panels) stacks += "," + name;
    stacks += "|";
  }
  s["ui.panels"] = stacks;
  n("ui.panelSplit", panelSplit_);
  n("ui.size", uiSize_);
  n("file.autosave", autosaveMinutes_);
  for (auto& [k, v] : macros_) {
    std::string t;
    for (char c : v) t += c == '\n' ? std::string("\\n") : c == '\\' ? std::string("\\\\") : c == '\r' ? std::string() : std::string(1, c);
    s["macro." + k] = t;
  }
  if (steel_) {
    int off = 0;
    for (int i = 0; i < 7; ++i) off |= int(!(steel_->pick.*kSteelKinds[i])) << i;
    s["steel.off"] = std::to_string(off);
    s["steel.level"] = std::to_string(int(steel_->pick.level));
  }
  b("filter.on", selFilter_.on);
  b("filter.points", selFilter_.points);
  b("filter.curves", selFilter_.curves);
  b("filter.surfaces", selFilter_.surfaces);
  b("filter.polysurfaces", selFilter_.polysurfaces);
  b("filter.meshes", selFilter_.meshes);
  b("filter.annotations", selFilter_.annotations);
  b("filter.hatches", selFilter_.hatches);
  b("filter.blocks", selFilter_.blocks);
  b("filter.subds", selFilter_.subds);
  b("filter.clouds", selFilter_.clouds);
  b("filter.lights", selFilter_.lights);
  b("filter.edges", selFilter_.edges);
  b("filter.faces", selFilter_.faces);
  b("filter.vertices", selFilter_.vertices);
  b("snap.meshes", snaps_.meshes);
  b("snap.smarttracking", smartTrack_);
  b("mouse.dragselected", dragSelectedOnly_);
  b("mouse.choice", choiceList_);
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
  b("ui.named", named_);
  b("ui.motion", motion_);
  b("ui.right", rightBar_);
  b("ui.scenePictures", scenes_->bigPictures);
  b("ui.world", worldCoords_);
  n("ui.historyRows", cmdRows_);
  n("ui.panelWidth", rightWidth_);
  n("view.border", render::Camera::extentsBorder);
  b("view.printdisplay", printDisplay_);
  b("view.printcolors", printColors_);
  b("view.linetypes", linetypeDisplay_);
  s["view.printthickness"] = std::to_string(printThickness_);
  s["print.options"] = printPrefs_;
  s["cplane.automode"] = std::to_string(autoMode_);
  s["gumball.align"] = gumballAlign_ == GumballAlign::World ? "World" : gumballAlign_ == GumballAlign::View ? "View"
                       : gumballAlign_ == GumballAlign::CPlane ? "CPlane" : "Object";
  s["drag.mode"] = std::to_string(dragMode_);
  for (auto& [k, v] : windowLayouts_) s["layout." + k] = v;
  const_cast<App*>(this)->modelAidSettings(
      [&](const char* k, bool& v) { s[k] = v ? "1" : "0"; },
      [&](const char* k, double& v) { s[k] = std::to_string(v); });
  writePrefs(prefs_, s);
  return s;
}

void App::savePrefs() const {
  auto values = prefValues();
  values.merge(rememberedSettings());
  saveModelSettings(values);
}

}  // namespace ak::app
