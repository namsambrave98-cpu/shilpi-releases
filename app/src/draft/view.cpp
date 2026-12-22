// The drawing area: pan and zoom, snaps and tracking, picking, grips, previews, sheets.
#include "ui.hpp"

#include "icons.hpp"

#include <akriti/draft/hatch.hpp>

#include <algorithm>
#include <cmath>

namespace ak::app {

using namespace ak::draft;

namespace {
constexpr ImU32 kSnapInk = IM_COL32(120, 230, 90, 255), kGuide = IM_COL32(120, 230, 90, 150), kGrip = IM_COL32(60, 130, 255, 255), kGripHot = IM_COL32(255, 70, 60, 255),
                kGripOver = IM_COL32(255, 170, 60, 255);
bool light(int bg) { return 0.299 * (bg >> 16 & 255) + 0.587 * (bg >> 8 & 255) + 0.114 * (bg & 255) > 128; }
}  // namespace

ImVec2 DraftUi::toScreen(P2 p) const {
  auto& v = docs_[std::size_t(cur_)]->views[d().db.space];
  return {areaPos_.x + areaSize_.x / 2 + float((p.x - v.center.x) / v.pixel), areaPos_.y + areaSize_.y / 2 - float((p.y - v.center.y) / v.pixel)};
}
draft::P2 DraftUi::toWorld(ImVec2 s) const {
  auto& v = docs_[std::size_t(cur_)]->views[d().db.space];
  return {v.center.x + double(s.x - areaPos_.x - areaSize_.x / 2) * v.pixel, v.center.y - double(s.y - areaPos_.y - areaSize_.y / 2) * v.pixel};
}
Placement DraftUi::placement() const {
  auto& v = docs_[std::size_t(cur_)]->views[d().db.space];
  Placement p;
  const float k = ImGui::GetIO().DisplayFramebufferScale.x;
  p.center = v.center;
  p.pixel = v.pixel / k;
  p.x = areaSize_.x / 2 * k;
  p.y = areaSize_.y / 2 * k;
  return p;
}

void DraftUi::remember() {
  auto& b = d().back;
  b.push_back({d().db.space, d().view()});
  if (b.size() > 50) b.erase(b.begin());
}
void DraftUi::zoomTo(const Box2& b, double margin) {
  if (!b.valid()) return;
  auto& v = d().view();
  double w = std::max(b.hi.x - b.lo.x, 1e-9), h = std::max(b.hi.y - b.lo.y, 1e-9);
  v.center = b.center();
  v.pixel = std::max(w / std::max(areaSize_.x, 10.f), h / std::max(areaSize_.y, 10.f)) * margin;
}
void DraftUi::zoomExtents() {
  if (areaSize_.x < 1) { d().view().fit = true; return; }
  Box2 b;
  for (Id i : d().db.order()) {
    auto t = d().db.get(i)->type;
    if (t != EType::XLine && t != EType::Ray && d().db.visible(i)) b.add(d().db.box(i));
  }
  if (!d().db.space.empty()) for (auto& l : d().db.tables().layouts) if (l.name == d().db.space) b.add(l.sheet());
  if (!b.valid()) { b.add(P2{0, 0}); b.add(P2{420, 297}); }
  if (b.hi.x - b.lo.x < 1e-9 && b.hi.y - b.lo.y < 1e-9) b = b.grown(10);
  remember();
  zoomTo(b);
}
void DraftUi::zoomAt(P2 at, double f) {
  auto& v = d().view();
  double np = std::clamp(v.pixel * f, 1e-9, 1e12);
  v.center = at + (v.center - at) * (np / v.pixel);
  v.pixel = np;
}

// A sheet seen for the first time gets a viewport that shows the whole model at a round scale.
void DraftUi::ensureLayout() {
  auto& k = d();
  const std::string sp = k.db.space;
  const LayoutDef* l = nullptr;
  for (auto& q : k.db.tables().layouts) if (q.name == sp) l = &q;
  if (!l) return;
  if (k.view().fit) {
    k.view().fit = false;
    zoomTo(l->sheet(), 1.1);
  }
  if (!k.db.order().empty()) return;
  Box2 m;
  for (Id i : k.db.orderOf("")) {
    auto t = k.db.get(i)->type;
    if (t != EType::XLine && t != EType::Ray) m.add(k.db.box(i));
  }
  Entity e;
  e.type = EType::Viewport;
  const Box2 in = l->sheet(l->margin + 5);
  double w = in.hi.x - in.lo.x, h = in.hi.y - in.lo.y;
  e.sx = w;
  e.sy = h;
  P2 c = m.valid() ? m.center() : P2{w / 2, h / 2};
  e.v = {{in.center()}, {c}};
  double s = m.valid() ? std::min(w / std::max(1e-6, m.hi.x - m.lo.x), h / std::max(1e-6, m.hi.y - m.lo.y)) : 1;
  static const double nice[] = {100, 50, 20, 10, 5, 2, 1, 0.5, 0.2, 0.1, 0.05, 0.04, 0.02, 0.01, 0.005, 0.004, 0.002, 0.001, 0.0005, 0.0002, 0.0001};
  for (double n : nice) if (n <= s) { s = n; break; }
  e.patternScale = s;
  k.db.add(e);
}

// ---- snaps and tracking -------------------------------------------------------------------------------------------

void DraftUi::findSnap(P2 raw) {
  auto& s = ses();
  auto& db = d().db;
  const double px = d().view().pixel, r = double(prefs_.aperture) * ui_ * px;
  snap_ = {};
  guides_.clear();
  cursor_ = raw;
  const Ask* a = s.ask();
  const bool wantsPoint = a && ((a->want & WantPoint) || (a->base && (a->want & (WantNumber | WantAngle))));
  if (!wantsPoint) { track_.clear(); trackDirs_.clear(); return; }
  const std::optional<P2> base = a->base;
  const bool forced = s.oneSnap != 0;
  const bool plain = s.command() && s.command()->name == "ZOOM";
  const unsigned mask = plain ? 0 : forced ? (s.oneSnap & ~(1u << 31)) : prefs_.osnap ? prefs_.snapMask : 0;

  if (mask) {
    // Curves near the cursor, blocks and dimensions opened up.
    Box2 box;
    box.add(raw);
    box = box.grown(r);
    std::vector<Entity> near;
    std::vector<SnapPoint> pts;
    std::function<void(const Entity&, int)> take = [&](const Entity& e, int depth) {
      if (near.size() > 300) return;
      if (e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader) {
        if (e.type == EType::Insert && (mask & SnapInsertion)) pts.push_back({e.p(), SnapInsertion});
        for (auto& q : expand(e, db.tables(), depth)) if (bounds(q).grown(r).overlaps(box)) near.push_back(q);
        return;
      }
      near.push_back(e);
    };
    for (Id i : db.inBox(box)) take(*db.get(i), 0);
    double best = 1e300;
    auto offer = [&](P2 p, unsigned kind, double score) { if (score < best) best = score, snap_ = {p, kind}; };
    std::vector<const Entity*> touching;
    for (auto& e : near) {
      double dc = distanceTo(e, raw);
      if (dc < r) touching.push_back(&e);
      std::vector<SnapPoint> q;
      staticSnaps(e, mask & ~unsigned(SnapNearest | SnapIntersection | SnapPerpendicular | SnapTangent), q);
      for (auto& k : q) {
        double t = dist(k.p, raw);
        // A centre is far from its circle: being on the circle is enough.
        const bool wide = (k.kind & (SnapCenter | SnapGeoCenter)) != 0;
        if (t < r) offer(k.p, k.kind, t);
        else if (wide && dc < r) offer(k.p, k.kind, r + dc);
        else if (forced && dc < r) offer(k.p, k.kind, r + t);
      }
      if (dc < r) {
        std::vector<SnapPoint> k;
        // They need a point to come from. Without one there is nothing to be square to: an earlier command's point must not pull this one.
        if (base) relativeSnaps(e, mask & (SnapPerpendicular | SnapTangent), raw, base, k);
        else if (forced && (mask & (SnapPerpendicular | SnapTangent))) relativeSnaps(e, SnapNearest, raw, {}, k);
        for (auto& w : k) {
          double t = dist(w.p, raw);
          if (t < r || forced) offer(w.p, w.kind, t * 0.99);
        }
        if (mask & SnapNearest) { k.clear(); relativeSnaps(e, SnapNearest, raw, {}, k); for (auto& w : k) offer(w.p, w.kind, 3 * r + dist(w.p, raw)); }
      }
    }
    if (mask & (SnapIntersection | SnapAppInt))
      for (std::size_t i = 0; i < touching.size() && i < 40; ++i)
        for (std::size_t j = i + 1; j < touching.size() && j < 40; ++j)
          if (touching[i]->isCurve() && touching[j]->isCurve())
            for (auto& h : intersect(*touching[i], *touching[j])) if (double t = dist(h.p, raw); t < r) offer(h.p, SnapIntersection, t * 0.98);
    for (auto& p : pts) if (double t = dist(p.p, raw); t < r) offer(p.p, p.kind, t);
  }

  // Resting on a snap point keeps it for tracking.
  const double now = ImGui::GetTime();
  if (snap_.kind) {
    if (dist(snap_.p, dwellAt_) > 1e-9 * (1 + dwellAt_.len())) dwellAt_ = snap_.p, dwellSince_ = now;
    else if (prefs_.otrack && now - dwellSince_ > 0.5) {
      dwellSince_ = 1e18;
      auto k = std::find_if(track_.begin(), track_.end(), [&](P2 p) { return dist(p, snap_.p) < px; });
      if (k != track_.end()) track_.erase(k);
      else if (!base || dist(*base, snap_.p) > px) track_.push_back(snap_.p);
      trackDirs_.clear();
      if (prefs_.snapMask & SnapExtension)
        for (P2 q : track_) {
          Box2 b;
          b.add(q);
          for (Id i : db.inBox(b.grown(px))) if (auto* e = db.get(i); e->type == EType::Line || e->type == EType::Polyline)
            for (double t : {range(*e).lo, range(*e).hi}) if (!isClosed(*e) && dist(pointAt(*e, t), q) < 1e-6 * (1 + q.len())) trackDirs_.push_back({q, tangentAt(*e, t).angle()});
        }
      if (track_.size() > 7) track_.erase(track_.begin());
    }
    cursor_ = snap_.p;
    return;
  }
  dwellSince_ = now;
  dwellAt_ = {1e299, 0};

  if (prefs_.snap && prefs_.snapStep > 0) cursor_ = {std::round(raw.x / prefs_.snapStep) * prefs_.snapStep, std::round(raw.y / prefs_.snapStep) * prefs_.snapStep};
  if (prefs_.ortho && base && !s.oneSnap) {
    P2 v = cursor_ - *base;
    cursor_ = std::fabs(v.x) >= std::fabs(v.y) ? P2{cursor_.x, base->y} : P2{base->x, cursor_.y};
    guides_.push_back({*base, std::fabs(v.x) >= std::fabs(v.y) ? (v.x < 0 ? kPi : 0) : (v.y < 0 ? -kPi / 2 : kPi / 2), true});
  }
  // Lines the cursor may follow: polar angles from the last point, and through tracked points.
  std::vector<Guide> lines;
  const double step = std::max(1.0, prefs_.polarStep) * kPi / 180, reach = 4 * ui_ * px;
  auto around = [&](P2 o, bool fromBase, bool rightAngles) {
    P2 v = raw - o;
    if (v.len() < r) return;
    double st = rightAngles ? kPi / 2 : step, g = std::round(v.angle() / st) * st;
    P2 u = polar({}, g, 1);
    if (std::fabs(v.cross(u)) < reach) lines.push_back({o, g, fromBase});
  };
  if (prefs_.polar && base && !prefs_.ortho) around(*base, true, false);
  if (prefs_.otrack) {
    for (P2 t : track_) around(t, false, !prefs_.polar);
    for (auto& [o, g] : trackDirs_) {
      P2 v = raw - o, u = polar({}, g, 1);
      if (v.len() > r && std::fabs(v.cross(u)) < reach && std::find(track_.begin(), track_.end(), o) != track_.end()) lines.insert(lines.begin(), Guide{o, v.dot(u) < 0 ? g + kPi : g, false});
    }
  }
  if (prefs_.ortho && base && lines.empty()) return;
  if (lines.empty()) return;
  // Two of them crossing near the cursor beat one alone.
  if (prefs_.ortho && base) lines.insert(lines.begin(), guides_[0]);
  for (std::size_t i = 0; i < lines.size(); ++i)
    for (std::size_t j = i + 1; j < lines.size(); ++j) {
      P2 a1 = polar({}, lines[i].angle, 1), b1 = polar({}, lines[j].angle, 1);
      double c = a1.cross(b1);
      if (std::fabs(c) < 1e-9) continue;
      P2 x = lines[i].o + a1 * ((lines[j].o - lines[i].o).cross(b1) / c);
      if (dist(x, raw) < r * 1.5) { cursor_ = x; guides_ = {lines[i], lines[j]}; return; }
    }
  if (prefs_.ortho && base) return;
  auto& g = lines[0];
  P2 u = polar({}, g.angle, 1);
  double along = (raw - g.o).dot(u);
  // Along a tracking line, round to what the eye can place at this zoom.
  if (g.fromBase && prefs_.snap && prefs_.snapStep > 0) along = std::round(along / prefs_.snapStep) * prefs_.snapStep;
  cursor_ = g.o + u * along;
  guides_ = {g};
}

// ---- mouse ------------------------------------------------------------------------------------------------------------

void DraftUi::finishWindow(P2 to, bool shift) {
  windowing_ = false;
  P2 a = windowFrom_;
  if (std::fabs(a.x - to.x) < 1e-12 || std::fabs(a.y - to.y) < 1e-12) return;
  const bool crossing = to.x < a.x;
  std::vector<P2> poly{a, {to.x, a.y}, to, {a.x, to.y}};
  auto& s = ses();
  if (s.busy()) { s.window(poly, crossing, shift); requests(); return; }
  auto ids = d().db.withGroups(s.pickWindow(poly, crossing));
  for (Id i : ids) { if (shift) s.selection.erase(i); else s.selection.insert(i); }
}

void DraftUi::leftClick(bool shift) {
  auto& s = ses();
  s.cursor = cursor_;
  if (pickPlotWindow_) {
    if (!windowing_) windowing_ = true, windowFrom_ = raw_, windowPress_ = ImGui::GetMousePos(), windowDrag_ = true;
    return;
  }
  if (s.busy()) {
    const Ask* a = s.ask();
    if (!a) return;
    if (a->want & (WantPick | WantWindow)) {
      Id i = s.pickAt(raw_, s.pickRadius);
      if (i || !(a->want & WantWindow)) { s.pick(i, raw_, shift); requests(); return; }
      windowing_ = true;
      windowDrag_ = true;
      windowFrom_ = raw_;
      windowPress_ = ImGui::GetMousePos();
      return;
    }
    if ((a->want & WantPoint) || (a->base && (a->want & (WantNumber | WantAngle)))) {
      typed_.clear();
      print(s.prompt() + " " + s.pt(cursor_));
      s.point(cursor_);
      track_.clear();
      requests();
    }
    return;
  }
  // Idle: a grip, an object, or the start of a window.
  if (!s.selection.empty() && s.selection.size() <= 300) {
    const double g = double(prefs_.gripSize + 2) * ui_ * d().view().pixel;
    std::vector<Session::Hot> found;
    P2 at;
    double best = g;
    for (Id i : s.selection) if (auto* e = d().db.get(i)) for (auto& k : grips(*e)) if (double t = std::max(std::fabs(k.p.x - raw_.x), std::fabs(k.p.y - raw_.y)); t < best) best = t, at = k.p;
    if (best < g) {
      for (Id i : s.selection) if (auto* e = d().db.get(i)) if (d().db.editable(i)) for (auto& k : grips(*e)) if (dist(k.p, at) < 1e-6 * (1 + at.len())) found.push_back({i, k.index});
      if (!found.empty()) {
        if (shift) { hot_.insert(hot_.end(), found.begin(), found.end()); return; }
        // A grip in the middle of an object moves only that object; end grips that meet go together.
        for (auto& h : found) if (std::none_of(hot_.begin(), hot_.end(), [&](auto& q) { return q.id == h.id && q.index == h.index; })) hot_.push_back(h);
        s.hot = std::exchange(hot_, {});
        s.hotAt = at;
        s.cursor = at;
        s.start("GRIPS");
        return;
      }
    }
  }
  hot_.clear();
  Id i = s.pickAt(raw_, s.pickRadius);
  if (i) {
    for (Id k : d().db.withGroups({i})) { if (shift) s.selection.erase(k); else s.selection.insert(k); }
    return;
  }
  windowing_ = true;
  windowDrag_ = true;
  windowFrom_ = raw_;
  windowPress_ = ImGui::GetMousePos();
}

void DraftUi::mouse(bool hovered) {
  ImGuiIO& io = ImGui::GetIO();
  auto& s = ses();
  auto& v = d().view();
  over_ = hovered;
  if (panning_) {
    if (!ImGui::IsMouseDown(2)) panning_ = false;
    else v.center = v.center - P2{double(io.MouseDelta.x), -double(io.MouseDelta.y)} * v.pixel;
  }
  raw_ = toWorld(io.MousePos);
  s.pickRadius = double(prefs_.pickbox) * ui_ * v.pixel;
  if (hovered) {
    if (io.MouseWheel != 0) {
      double f = std::pow(1.2, prefs_.wheelReverse ? io.MouseWheel : -io.MouseWheel);
      zoomAt(raw_, f);
      raw_ = toWorld(io.MousePos);
    }
    if (ImGui::IsMouseDoubleClicked(2)) zoomExtents();
    else if (ImGui::IsMouseClicked(2)) panning_ = true;
  }
  findSnap(raw_);
  s.cursor = cursor_;

  // Which object would a click pick?
  hover_ = 0;
  const Ask* a = s.ask();
  if (hovered && !windowing_ && !panning_ && (!s.busy() || (a && (a->want & WantPick)))) hover_ = s.pickAt(raw_, s.pickRadius);

  if (windowing_) {
    ImVec2 m = io.MousePos;
    const bool far = std::fabs(m.x - windowPress_.x) + std::fabs(m.y - windowPress_.y) > 6 * ui_;
    if (windowDrag_ && ImGui::IsMouseReleased(0)) {
      if (far) {
        if (pickPlotWindow_) { windowing_ = pickPlotWindow_ = false; plotSet_.window = {}; plotSet_.window.add(windowFrom_); plotSet_.window.add(raw_); plotSet_.what = 2; plot_ = true; return; }
        finishWindow(raw_, io.KeyShift);
        return;
      }
      windowDrag_ = false;                                  // click, then click again
    } else if (!windowDrag_ && hovered && ImGui::IsMouseClicked(0)) {
      if (pickPlotWindow_) { windowing_ = pickPlotWindow_ = false; plotSet_.window = {}; plotSet_.window.add(windowFrom_); plotSet_.window.add(raw_); plotSet_.what = 2; plot_ = true; return; }
      finishWindow(raw_, io.KeyShift);
      return;
    }
    if (ImGui::IsMouseClicked(1)) windowing_ = false;
    return;
  }
  if (!hovered) return;
  if (ImGui::IsMouseDoubleClicked(0) && !s.busy()) {
    Id i = s.pickAt(raw_, s.pickRadius);
    if (i) {
      const Entity& e = *d().db.get(i);
      s.selection = {i};
      hot_.clear();
      if (e.type == EType::Text || e.type == EType::MText || e.type == EType::Dimension || e.type == EType::Leader || e.type == EType::AttDef) run("TEXTEDIT");
      else if (e.type == EType::Insert) { if (e.attribs.empty()) run("REFEDIT"); else run("TEXTEDIT"); }
      else if (e.type == EType::Polyline) run("PEDIT");
      else if (e.type == EType::Viewport) run("VPVIEW");
      else prefs_.properties = true;
      return;
    }
  } else if (ImGui::IsMouseClicked(0)) leftClick(io.KeyShift);
  if (ImGui::IsMouseClicked(1)) {
    if (s.busy() && a && ((a->want & (WantPick | WantWindow)) || prefs_.rightClickEnter) && !io.KeyShift) submit(false);
    else openMenu_ = true, menuAt_ = io.MousePos;
  }
}

void DraftUi::contextMenu() {
  if (openMenu_) { ImGui::OpenPopup("menu"); openMenu_ = false; }
  if (!ImGui::BeginPopup("menu")) return;
  auto& s = ses();
  auto item = [&](const char* label, const char* cmd, const char* icon = nullptr) {
    if (icon) {
      ImVec2 p = ImGui::GetCursorScreenPos();
      drawIcon(ImGui::GetWindowDrawList(), icon, p, 16 * ui_, IM_COL32(222, 227, 233, 255), IM_COL32(86, 170, 255, 255));
      ImGui::Dummy({16 * ui_, 16 * ui_});
      ImGui::SameLine();
    }
    if (ImGui::MenuItem(label)) run(cmd);
  };
  auto snaps = [&] {
    if (ImGui::BeginMenu("Snap once to")) {
      for (unsigned k : {SnapEnd, SnapMid, SnapIntersection, SnapExtension, SnapCenter, SnapGeoCenter, SnapQuadrant, SnapTangent, SnapPerpendicular, SnapNode, SnapInsertion, SnapNearest})
        if (ImGui::MenuItem(snapName(Snap(k)))) s.oneSnap = k;
      ImGui::Separator();
      if (ImGui::MenuItem("From")) s.text("from");
      if (ImGui::MenuItem("Mid between 2 points")) s.text("m2p");
      if (ImGui::MenuItem("None")) s.oneSnap = 1u << 31;
      ImGui::EndMenu();
    }
  };
  if (s.busy()) {
    if (ImGui::MenuItem("Enter")) submit(false);
    if (ImGui::MenuItem("Cancel")) s.escape();
    if (s.ask() && !s.ask()->keys.empty()) {
      ImGui::Separator();
      auto keys = s.ask()->keys;
      for (auto& k : keys) if (ImGui::MenuItem(k.c_str())) { print(s.prompt() + " " + k); s.text(k); requests(); break; }
    }
    ImGui::Separator();
    snaps();
    if (ImGui::MenuItem("Zoom extents")) zoomExtents();
  } else {
    if (!s.last().empty() && ImGui::MenuItem(("Repeat " + s.last()).c_str())) run(s.last());
    if (!recent_.empty() && ImGui::BeginMenu("Recent commands")) {
      auto r = recent_;
      for (auto& k : r) if (ImGui::MenuItem(k.c_str())) run(k);
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (!s.selection.empty()) {
      item("Erase", "ERASE", "ERASE");
      item("Move", "MOVE", "MOVE");
      item("Copy selection", "COPY", "COPY");
      item("Scale", "SCALE", "SCALE");
      item("Rotate", "ROTATE", "ROTATE");
      item("Mirror", "MIRROR", "MIRROR");
      if (ImGui::BeginMenu("Draw order")) {
        if (ImGui::MenuItem("Bring to front")) { auto k = s.selection; run("DRAWORDER F"); s.selection = k; }
        if (ImGui::MenuItem("Send to back")) { auto k = s.selection; run("DRAWORDER B"); s.selection = k; }
        ImGui::EndMenu();
      }
      item("Group", "GROUP;", "GROUP");
      item("Select similar", "SELECTSIMILAR", "SELECTALL");
      if (ImGui::BeginMenu("Isolate")) {
        if (ImGui::MenuItem("Isolate objects")) run("ISOLATEOBJECTS");
        if (ImGui::MenuItem("Hide objects")) run("HIDEOBJECTS");
        if (ImGui::MenuItem("Show all")) run("UNISOLATEOBJECTS");
        ImGui::EndMenu();
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Deselect all")) s.selection.clear();
    }
    item("Cut", "CUTCLIP", "CUTCLIP");
    item("Copy", "COPYCLIP", "COPYCLIP");
    item("Copy with base point", "COPYBASE", "COPY");
    item("Paste", "PASTECLIP", "PASTECLIP");
    item("Paste as block", "PASTEBLOCK", "PASTECLIP");
    ImGui::Separator();
    if (ImGui::MenuItem("Undo", "Ctrl+Z")) doUndo(false);
    if (ImGui::MenuItem("Redo", "Ctrl+Y")) doUndo(true);
    item("Zoom extents", "ZOOM E", "ZOOMEXT");
    item("Quick select...", "QSELECT", "QSELECT");
    item("Find text...", "FIND", "FIND");
    if (ImGui::MenuItem("Properties", "Ctrl+1", prefs_.properties)) prefs_.properties = !prefs_.properties;
    if (ImGui::MenuItem("Settings...")) options_ = true;
  }
  ImGui::EndPopup();
}

// ---- drawing it ----------------------------------------------------------------------------------------------------------

void DraftUi::highlight() {
  auto& s = ses();
  // Redone only when the selection, the drawing or the detail changes.
  std::uint64_t key = d().db.change() * 1000003 + std::uint64_t(cur_) * 7919 + s.selection.size();
  for (Id i : s.selection) key = key * 31 + i;
  Scene& sc = d().db.space.empty() ? d().model : d().sheet.paper;
  DisplayOptions o = sc.options();
  key = key * 31 + std::uint64_t(o.pixel * 1e6) + std::uint64_t(std::llabs((long long)(o.origin.x * 1e3)));
  if (key != markedKey_) {
    markedKey_ = key;
    std::vector<Piece> p;
    for (Id i : s.selection) if (auto* e = d().db.get(i); e && d().db.visible(i)) {
      if (e->type == EType::Hatch && e->pattern == "SOLID") { for (auto& l : e->loops) { Entity k; k.type = EType::Polyline; k.v = l; k.closed = true; k.props = e->props; display(k, d().db.tables(), o, p); } }
      else display(*e, d().db.tables(), o, p);
      if (p.size() > 3000000) break;
    }
    canvas_.upload(marked_, p, o.origin);
  }
  std::vector<Piece> h;
  if (hover_ && !s.selection.count(hover_)) if (auto* e = d().db.get(hover_)) display(*e, d().db.tables(), o, h);
  canvas_.upload(hovered_, h, o.origin);

  std::vector<Piece> q;
  if (s.busy() && s.ask() && over_) {
    DisplayOptions k = o;
    k.pixel = placement().pixel;
    k.origin = d().view().center;
    Props pen = d().db.tables().current;
    for (auto& e : s.preview()) {
      Entity c = e;
      if (c.props == Props{}) c.props = pen;
      if (c.type != EType::Viewport) display(c, d().db.tables(), k, q);
      if (q.size() > 400000) break;
    }
    canvas_.upload(preview_, q, k.origin);
  } else preview_.count = 0;
}

// One sheet: the paper, the model through its viewports, and what lies on the paper itself.
void DraftUi::drawSheet(Canvas& c, SheetScene& sc, const std::string& name, const Placement& v, int W, int H, const Scene::Settings& st, bool frame, const Ink& ink) {
  auto& db = d().db;
  const LayoutDef* l = nullptr;
  for (auto& q : db.tables().layouts) if (q.name == name) l = &q;
  Scene::Settings paper = st;
  paper.background = 0xFFFFFF;
  paper.pixelsPerMm = 1 / (v.pixel * (l ? l->unit : 1));
  sc.paper.update(c, db, name, v, W, H, paper, false);
  struct Port { Id id; Placement at; };
  std::vector<Port> ports;
  for (Id i : db.orderOf(name)) {
    const Entity& e = *db.get(i);
    if (e.type != EType::Viewport || !db.visible(i) || e.v.size() < 2 || e.patternScale <= 0) continue;
    Placement p;
    p.center = e.p(1);
    p.pixel = v.pixel / e.patternScale;
    P2 o = e.p();
    p.x = float(v.x + (o.x - v.center.x) / v.pixel);
    p.y = float(v.y - (o.y - v.center.y) / v.pixel);
    float w = float(e.sx / v.pixel), h = float(e.sy / v.pixel);
    p.cx = int(std::floor(p.x - w / 2));
    p.cy = int(std::floor(p.y - h / 2));
    p.cw = int(std::ceil(w));
    p.ch = int(std::ceil(h));
    if (p.cx > W || p.cy > H || p.cx + p.cw < 0 || p.cy + p.ch < 0) continue;
    Scene::Settings ms = paper;
    ms.ltscale = 1 / e.patternScale;
    ms.frozen = frozenIn(e);
    sc.ports[i].update(c, db, "", p, W, H, ms, false);
    ports.push_back({i, p});
  }
  c.begin(W, H, frame ? 0x5B6169 : 0xFFFFFF);
  if (l && frame) {
    const Box2 b = l->sheet();
    const std::string key = name + std::to_string(v.pixel) + std::to_string(b.hi.x) + "," + std::to_string(b.hi.y) + "," + std::to_string(b.lo.x) + "," + std::to_string(b.lo.y);
    if (key != sc.key) {
      sc.key = key;
      std::vector<Piece> sheet;
      auto box = [&](double x0, double y0, double x1, double y1, std::uint32_t q) { sheet.push_back({float(x0), float(y0), float(x1), float(y0), float(x1), float(y1), float(x0), float(y1), q, 0}); };
      double t = v.pixel * 5;
      box(b.lo.x + t, b.lo.y - t, b.hi.x + t, b.hi.y - t, 0x80000000);
      box(b.lo.x, b.lo.y, b.hi.x, b.hi.y, 0xFFFFFFFF);
      c.upload(sc.sheet, sheet, {});
    }
    c.draw(sc.sheet, v);
  }
  for (auto& p : ports) c.draw(sc.ports[p.id].batch(), p.at, ink);
  c.draw(sc.paper.batch(), v, ink);
}

void DraftUi::layoutArea(ImVec2, ImVec2, const Scene::Settings& st) {
  const float fs = ImGui::GetIO().DisplayFramebufferScale.x;
  highlight();
  drawSheet(canvas_, d().sheet, d().db.space, placement(), int(areaSize_.x * fs), int(areaSize_.y * fs), st, true, {});
}

// What the plot will look like, in a box of the plot window.
void DraftUi::plotPreview(ImVec2 at, ImVec2 size, const draft::PlotJob& j) {
  if (!plotCanvas_) plotCanvas_ = std::make_unique<Canvas>(gpu_);
  auto& c = *plotCanvas_;
  const float fs = ImGui::GetIO().DisplayFramebufferScale.x;
  const int W = std::max(8, int(size.x * fs)), H = std::max(8, int(size.y * fs));
  const Ink ink = j.colours == "Monochrome" ? Ink{true, 0xFF000000, 0, false} : Ink{};
  Scene::Settings st;
  st.background = 0xFFFFFF;
  st.lineweights = j.lineweights;
  st.plotting = true;
  const double mmPerPixel = j.width / W;
  Placement v;
  v.x = float(W) / 2;
  v.y = float(H) / 2;
  if (plotDoc_ != &d() || plotSpace_ != j.space) { plotSheet_ = std::make_unique<SheetScene>(); plotDoc_ = &d(); plotSpace_ = j.space; }
  if (!j.space.empty()) {
    v.center = P2{j.ox, j.oy} + P2{j.width, j.height} / (2 * j.unit);
    v.pixel = mmPerPixel / j.unit;
    drawSheet(c, *plotSheet_, j.space, v, W, H, st, false, ink);
  } else {
    auto [win, mm, to] = modelPlot(d().db, j);
    c.begin(W, H, 0xFFFFFF);
    if (win.valid()) {
      v.center = win.center();
      v.pixel = mmPerPixel / mm;
      v.x = float(to.x / mmPerPixel);
      v.y = float((j.height - to.y) / mmPerPixel);
      const P2 h = (win.hi - win.lo) * (mm / mmPerPixel / 2);
      v.cx = int(v.x - h.x) - 1;   // a pixel more, so lines on the edge keep
      v.cy = int(v.y - h.y) - 1;
      v.cw = std::max(1, int(2 * h.x + 4));
      v.ch = std::max(1, int(2 * h.y + 4));
      st.pixelsPerMm = 1 / mmPerPixel;
      plotSheet_->paper.update(c, d().db, "", v, W, H, st, false);
      c.draw(plotSheet_->paper.batch(), v, ink);
    }
  }
  c.end();
  ImGui::GetWindowDrawList()->AddImage(ImTextureRef(ImTextureID(c.view())), at, {at.x + size.x, at.y + size.y});
}

void DraftUi::drawingArea(ImVec2 p, ImVec2 size) {
  areaPos_ = p;
  areaSize_ = {std::max(size.x, 8.f), std::max(size.y, 8.f)};
  ImGui::SetNextWindowPos(p);
  ImGui::SetNextWindowSize(areaSize_);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##area", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
  if (d().view().fit) { d().view().fit = false; zoomExtents(); d().back.clear(); }
  ImGui::InvisibleButton("area", areaSize_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
  const bool hov = ImGui::IsItemHovered() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  mouse(hov);

  const bool model = d().db.space.empty();
  Placement v = placement();
  const float fs = ImGui::GetIO().DisplayFramebufferScale.x;
  const int W = int(areaSize_.x * fs), H = int(areaSize_.y * fs);
  Scene::Settings st;
  st.background = std::uint32_t(prefs_.background);
  st.lineweights = prefs_.lwt;
  st.pixelsPerMm = 3.8 * ui_;
  if (model) {
    d().model.update(canvas_, d().db, "", v, W, H, st, false);
    highlight();
    canvas_.begin(W, H, st.background);
    canvas_.draw(d().model.batch(), v);
  } else layoutArea(p, size, st);
  const bool lit = !model || light(prefs_.background);
  canvas_.draw(hovered_, v, {true, lit ? 0xFFE08020u : 0xFFFFC080u, 1.5f, false});
  canvas_.draw(marked_, v, {true, lit ? 0xFFC04000u : 0xFFFFA050u, 1.f, true});
  canvas_.draw(preview_, v, {});
  canvas_.end();
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddImage(ImTextureRef(ImTextureID(canvas_.view())), areaPos_, {areaPos_.x + areaSize_.x, areaPos_.y + areaSize_.y});
  overlay(dl);
  contextMenu();
  ImGui::End();
  ImGui::PopStyleVar();
}

void DraftUi::overlay(ImDrawList* dl) {
  auto& s = ses();
  auto& v = d().view();
  const ImVec2 a0 = areaPos_, a1{areaPos_.x + areaSize_.x, areaPos_.y + areaSize_.y};
  const bool lit = !d().db.space.empty() || light(prefs_.background);
  const ImU32 cross = lit ? IM_COL32(20, 20, 20, 255) : IM_COL32(240, 240, 240, 255), faint = lit ? IM_COL32(0, 0, 0, 28) : IM_COL32(255, 255, 255, 24), strong = lit ? IM_COL32(0, 0, 0, 55) : IM_COL32(255, 255, 255, 46);
  dl->PushClipRect(a0, a1, true);
  if (prefs_.grid && prefs_.gridStep > 0) {
    double st = prefs_.gridStep;
    while (st / v.pixel < 9 * ui_) st *= 5;
    P2 lo = toWorld({a0.x, a1.y}), hi = toWorld({a1.x, a0.y});
    for (long long i = (long long)std::ceil(lo.x / st); double(i) * st <= hi.x; ++i) { float x = toScreen({double(i) * st, 0}).x; dl->AddLine({x, a0.y}, {x, a1.y}, i % 5 ? faint : strong); }
    for (long long i = (long long)std::ceil(lo.y / st); double(i) * st <= hi.y; ++i) { float y = toScreen({0, double(i) * st}).y; dl->AddLine({a0.x, y}, {a1.x, y}, i % 5 ? faint : strong); }
  }
  // Axes sign, bottom left.
  if (d().db.space.empty()) {
    ImVec2 o{a0.x + 26 * ui_, a1.y - 26 * ui_};
    float L = 42 * ui_;
    dl->AddLine(o, {o.x + L, o.y}, IM_COL32(230, 90, 80, 255), 2 * ui_);
    dl->AddLine(o, {o.x, o.y - L}, IM_COL32(110, 200, 90, 255), 2 * ui_);
    dl->AddRect({o.x - 4 * ui_, o.y - 4 * ui_}, {o.x + 4 * ui_, o.y + 4 * ui_}, cross);
    dl->AddText({o.x + L + 4 * ui_, o.y - 8 * ui_}, cross, "X");
    dl->AddText({o.x - 4 * ui_, o.y - L - 18 * ui_}, cross, "Y");
  }
  // Grips
  if (!s.busy() && !s.selection.empty() && s.selection.size() <= 300) {
    const float g = prefs_.gripSize * ui_;
    ImVec2 m = ImGui::GetMousePos();
    for (Id i : s.selection) if (auto* e = d().db.get(i)) for (auto& k : grips(*e)) {
      ImVec2 q = toScreen(k.p);
      if (q.x < a0.x - g || q.y < a0.y - g || q.x > a1.x + g || q.y > a1.y + g) continue;
      bool hot = std::any_of(hot_.begin(), hot_.end(), [&](auto& h) { return h.id == i && h.index == k.index; });
      bool over = std::fabs(m.x - q.x) <= g + 2 && std::fabs(m.y - q.y) <= g + 2;
      ImU32 c = hot ? kGripHot : over ? kGripOver : kGrip;
      if (k.mid && e->type == EType::Polyline) dl->AddRectFilled({q.x - g, q.y - g * 0.5f}, {q.x + g, q.y + g * 0.5f}, c);
      else dl->AddRectFilled({q.x - g * 0.85f, q.y - g * 0.85f}, {q.x + g * 0.85f, q.y + g * 0.85f}, c);
      dl->AddRect({q.x - g * 0.85f, q.y - (k.mid && e->type == EType::Polyline ? g * 0.5f : g * 0.85f)}, {q.x + g * 0.85f, q.y + (k.mid && e->type == EType::Polyline ? g * 0.5f : g * 0.85f)}, IM_COL32(20, 30, 50, 255));
    }
  }
  if (windowing_) {
    ImVec2 p = toScreen(windowFrom_), q = ImGui::GetMousePos();
    const bool crossing = q.x < p.x;
    ImVec2 lo{std::min(p.x, q.x), std::min(p.y, q.y)}, hi{std::max(p.x, q.x), std::max(p.y, q.y)};
    dl->AddRectFilled(lo, hi, crossing ? IM_COL32(80, 200, 90, 50) : IM_COL32(70, 130, 255, 50));
    if (crossing) {
      auto dash = [&](ImVec2 a, ImVec2 b) {
        float L = std::hypot(b.x - a.x, b.y - a.y);
        for (float t = 0; t < L; t += 9) { float e = std::min(t + 5, L); dl->AddLine({a.x + (b.x - a.x) * t / L, a.y + (b.y - a.y) * t / L}, {a.x + (b.x - a.x) * e / L, a.y + (b.y - a.y) * e / L}, IM_COL32(110, 230, 120, 255)); }
      };
      dash(lo, {hi.x, lo.y}); dash({hi.x, lo.y}, hi); dash({lo.x, hi.y}, hi); dash(lo, {lo.x, hi.y});
    } else dl->AddRect(lo, hi, IM_COL32(120, 170, 255, 255));
  }
  const Ask* a = s.ask();
  if (over_) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    ImVec2 c = toScreen(a && !a->selecting ? cursor_ : raw_);
    ImVec2 m = ImGui::GetMousePos();
    // Tracking lines
    for (P2 t : track_) { ImVec2 q = toScreen(t); dl->AddLine({q.x - 5, q.y}, {q.x + 5, q.y}, kSnapInk); dl->AddLine({q.x, q.y - 5}, {q.x, q.y + 5}, kSnapInk); }
    if (!prefs_.ortho || guides_.size() > 1)
      for (auto& g : guides_) {
        ImVec2 o = toScreen(g.o);
        float dx = float(std::cos(g.angle)), dy = -float(std::sin(g.angle));
        for (float t = 0; t < 4000; t += 8) {
          ImVec2 q{o.x + dx * t, o.y + dy * t};
          if (q.x > a0.x && q.x < a1.x && q.y > a0.y && q.y < a1.y) dl->AddLine(q, {q.x + dx * 4, q.y + dy * 4}, kGuide);
        }
      }
    // Crosshair, or the pick box while objects are being chosen
    const float pb = prefs_.pickbox * ui_;
    const bool box = !a || (a->want & (WantPick | WantWindow));
    const bool lines = !a || !(a->want & (WantPick | WantWindow));
    if (lines) {
      float L = std::max(areaSize_.x, areaSize_.y) * prefs_.crosshair / 100;
      float gap = box ? pb : 0;
      dl->AddLine({c.x - L, c.y}, {c.x - gap, c.y}, cross);
      dl->AddLine({c.x + gap, c.y}, {c.x + L, c.y}, cross);
      dl->AddLine({c.x, c.y - L}, {c.x, c.y - gap}, cross);
      dl->AddLine({c.x, c.y + gap}, {c.x, c.y + L}, cross);
    }
    if (box) dl->AddRect({c.x - pb, c.y - pb}, {c.x + pb, c.y + pb}, cross);
    // Snap mark
    if (snap_.kind) {
      ImVec2 q = toScreen(snap_.p);
      const float r = 7 * ui_, w = 2 * ui_;
      switch (snap_.kind) {
        case SnapEnd: dl->AddRect({q.x - r, q.y - r}, {q.x + r, q.y + r}, kSnapInk, 0.f, w); break;
        case SnapMid: dl->AddTriangle({q.x - r, q.y + r * 0.7f}, {q.x + r, q.y + r * 0.7f}, {q.x, q.y - r}, kSnapInk, w); break;
        case SnapCenter: case SnapGeoCenter: dl->AddCircle(q, r, kSnapInk, 0, w); if (snap_.kind == SnapGeoCenter) dl->AddCircleFilled(q, 2 * ui_, kSnapInk); break;
        case SnapQuadrant: dl->AddQuad({q.x - r, q.y}, {q.x, q.y - r}, {q.x + r, q.y}, {q.x, q.y + r}, kSnapInk, w); break;
        case SnapIntersection: case SnapAppInt: dl->AddLine({q.x - r, q.y - r}, {q.x + r, q.y + r}, kSnapInk, w); dl->AddLine({q.x - r, q.y + r}, {q.x + r, q.y - r}, kSnapInk, w); break;
        case SnapPerpendicular: dl->AddLine({q.x - r, q.y - r}, {q.x - r, q.y + r}, kSnapInk, w); dl->AddLine({q.x - r, q.y + r}, {q.x + r, q.y + r}, kSnapInk, w); dl->AddLine({q.x - r, q.y}, {q.x, q.y}, kSnapInk, w); dl->AddLine(q, {q.x, q.y + r}, kSnapInk, w); break;
        case SnapTangent: dl->AddCircle({q.x, q.y + 1}, r * 0.75f, kSnapInk, 0, w); dl->AddLine({q.x - r, q.y - r}, {q.x + r, q.y - r}, kSnapInk, w); break;
        case SnapNode: dl->AddCircle(q, r * 0.8f, kSnapInk, 0, w); dl->AddLine({q.x - r, q.y - r}, {q.x + r, q.y + r}, kSnapInk, w); dl->AddLine({q.x - r, q.y + r}, {q.x + r, q.y - r}, kSnapInk, w); break;
        case SnapInsertion: dl->AddRect({q.x - r, q.y - r}, {q.x + r * 0.2f, q.y + r * 0.2f}, kSnapInk, 0.f, w); dl->AddRect({q.x - r * 0.2f, q.y - r * 0.2f}, {q.x + r, q.y + r}, kSnapInk, 0.f, w); break;
        default: dl->AddLine({q.x - r, q.y - r}, {q.x + r, q.y - r}, kSnapInk, w); dl->AddLine({q.x - r, q.y + r}, {q.x + r, q.y + r}, kSnapInk, w); dl->AddLine({q.x - r, q.y - r}, {q.x + r, q.y + r}, kSnapInk, w); dl->AddLine({q.x + r, q.y - r}, {q.x - r, q.y + r}, kSnapInk, w);
      }
    }
    // Next to the cursor: what is asked, the length and angle, what is typed.
    if (prefs_.dyn || snap_.kind || !guides_.empty()) {
      ImVec2 at{m.x + 18 * ui_, m.y + 18 * ui_};
      auto tag = [&](const std::string& t, ImU32 bg, ImU32 fg) {
        ImVec2 ts = ImGui::CalcTextSize(t.c_str());
        if (at.x + ts.x + 12 * ui_ > a1.x) at.x = a1.x - ts.x - 12 * ui_;
        dl->AddRectFilled(at, {at.x + ts.x + 10 * ui_, at.y + ts.y + 5 * ui_}, bg, 2 * ui_);
        dl->AddText({at.x + 5 * ui_, at.y + 2 * ui_}, fg, t.c_str());
        at.y += ts.y + 8 * ui_;
      };
      const ImU32 dark = IM_COL32(52, 60, 72, 240), ink = IM_COL32(230, 235, 240, 255);
      if (prefs_.dyn && a && !windowing_) {
        tag(a->prompt, dark, ink);
        if (!typed_.empty()) tag(typed_ + "_", IM_COL32(245, 245, 240, 255), IM_COL32(20, 20, 20, 255));
        else if (a->base && !a->selecting && a->band) {
          P2 q = cursor_ - *a->base;
          double g = std::fabs(std::remainder(q.angle(), 2 * kPi));
          tag(s.len(q.len()) + "  <  " + s.ang(g), dark, IM_COL32(150, 210, 255, 255));
        } else if (a->want & WantPoint) tag(s.len(cursor_.x) + ", " + s.len(cursor_.y), dark, IM_COL32(150, 210, 255, 255));
      } else if (prefs_.dyn && !typed_.empty()) tag(typed_ + "_", IM_COL32(245, 245, 240, 255), IM_COL32(20, 20, 20, 255));
      if (snap_.kind) tag(snapName(Snap(snap_.kind)), IM_COL32(40, 70, 40, 230), kSnapInk);
      else if (!guides_.empty() && !prefs_.ortho) {
        std::string t = guides_[0].fromBase ? "Polar: " : "Tracking: ";
        t += s.len(dist(cursor_, guides_[0].o)) + " < " + s.ang(norm2pi(guides_[0].angle));
        if (guides_.size() > 1) t += ", " + std::string("< ") + s.ang(norm2pi(guides_[1].angle));
        tag(t, IM_COL32(40, 70, 40, 230), kSnapInk);
      }
    }
  }
  dl->PopClipRect();
}

}  // namespace ak::app
