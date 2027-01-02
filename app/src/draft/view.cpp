// The drawing area: pan and zoom, snaps and tracking, picking, grips, previews, sheets.
#include "ui.hpp"
#include "../glass.hpp"

#include "icons.hpp"
#include "../pick_box.hpp"

#include <akriti/draft/pdf.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/render/viewport.hpp>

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
  auto& v = d().view();
  const P2 q = v.toEye(p - v.center);
  return {areaPos_.x + areaSize_.x / 2 + float(q.x / v.pixel), areaPos_.y + areaSize_.y / 2 - float(q.y / v.pixel)};
}
draft::P2 DraftUi::toWorld(ImVec2 s) const {
  auto& v = d().view();
  return v.center + v.toPlan({double(s.x - areaPos_.x - areaSize_.x / 2) * v.pixel, -double(s.y - areaPos_.y - areaSize_.y / 2) * v.pixel});
}
std::vector<draft::P2> DraftUi::screenBox(P2 a, P2 b) const {
  auto& v = d().view();
  if (v.angle == 0) return {a, {b.x, a.y}, b, {a.x, b.y}};
  const P2 w = v.toEye(b - a);
  return {a, a + v.toPlan({w.x, 0}), b, a + v.toPlan({0, w.y})};
}
Placement DraftUi::placement() const {
  auto& v = d().view();
  Placement p;
  const float k = ImGui::GetIO().DisplayFramebufferScale.x;
  p.center = v.center;
  p.pixel = v.pixel / k;
  p.angle = v.angle;
  p.x = areaSize_.x / 2 * k;
  p.y = areaSize_.y / 2 * k;
  if (d().port) {
    const ImVec4 b = portBox();
    p.cx = int(std::floor((b.x - areaPos_.x) * k));
    p.cy = int(std::floor((b.y - areaPos_.y) * k));
    p.cw = std::max(1, int(std::ceil((b.z - b.x) * k)));
    p.ch = std::max(1, int(std::ceil((b.w - b.y) * k)));
  }
  return p;
}

// ---- the model through a viewport -----------------------------------------------------------------------------------
// On the sheet: paper = middle of the viewport + scale * R(turn) * (model - model point in its middle).

ImVec4 DraftUi::portBox() const {
  const Entity* e = d().db.get(d().port.id);
  auto i = d().views.find(d().port.sheet);
  if (!e || i == d().views.end()) return {areaPos_.x, areaPos_.y, areaPos_.x + areaSize_.x, areaPos_.y + areaSize_.y};
  const DraftView& s = i->second;
  const float x = areaPos_.x + areaSize_.x / 2 + float((e->p().x - s.center.x) / s.pixel), y = areaPos_.y + areaSize_.y / 2 - float((e->p().y - s.center.y) / s.pixel);
  const float w = float(e->sx / s.pixel / 2), h = float(e->sy / s.pixel / 2);
  return {x - w, y - h, x + w, y + h};
}

void DraftUi::syncPort() {
  auto& k = d();
  if (!k.port) return;
  const Entity* e = k.db.get(k.port.id);
  const bool there = std::any_of(k.db.tables().layouts.begin(), k.db.tables().layouts.end(), [&](auto& l) { return l.name == k.port.sheet; });
  if (!e || e->type != EType::Viewport || e->v.size() < 2 || !there || !k.db.space.empty()) {
    k.port.id = 0;
    k.db.space.clear();
    return;
  }
  DraftView& s = k.views[k.port.sheet];
  DraftView& v = k.port.eye;
  if (!(v == k.port.was)) {                                 // moved, zoomed or turned since: the viewport follows, or the sheet when it is locked
    if (e->closed) {
      s.pixel = v.pixel * e->patternScale;
      s.center = e->p() + Xform::rotate({}, e->rotation)(v.center - e->p(1)) * e->patternScale;
    } else {
      Entity q = *e;
      q.patternScale = s.pixel / v.pixel;
      q.rotation = v.angle == 0 ? 0 : std::remainder(-v.angle, 2 * kPi);
      q.v[1].p = v.center + v.toPlan((e->p() - s.center) / s.pixel * v.pixel);
      k.db.set(k.port.id, q);
      e = k.db.get(k.port.id);
    }
  }
  v.pixel = s.pixel / e->patternScale;
  v.angle = e->rotation == 0 ? 0 : -e->rotation;
  v.center = e->p(1) + v.toPlan((s.center - e->p()) / e->patternScale);
  v.fit = false;
  k.port.was = v;
}
void DraftUi::enterPort(Id id) {
  auto& k = d();
  const std::string sheet = k.shown();
  if (sheet.empty()) return;
  k.port.id = 0;
  k.db.space = sheet;
  if (!id) for (Id i : k.db.order()) if (auto* e = k.db.get(i); e->type == EType::Viewport && k.db.visible(i)) { id = i; break; }
  const Entity* e = id ? k.db.get(id) : nullptr;
  if (!e || e->type != EType::Viewport) { print("There is no viewport on this sheet."); return; }
  ses().selection.clear();
  hot_.clear();
  k.port = {id, sheet, {}, {}};
  k.db.space.clear();
  k.port.was = k.port.eye;
  syncPort();
}
void DraftUi::leavePort() {
  auto& k = d();
  if (!k.port) return;
  k.db.space = k.port.sheet;
  k.port.id = 0;
  ses().selection.clear();
  hot_.clear();
}

void DraftUi::remember() {
  auto& b = d().back;
  if (d().port) return;
  b.push_back({d().db.space, d().view()});
  if (b.size() > 50) b.erase(b.begin());
}
void DraftUi::zoomPoints(const std::vector<P2>& pts, double margin) {
  if (pts.empty()) return;
  auto& v = d().view();
  Box2 b;
  for (P2 p : pts) b.add(v.toEye(p));
  double w = std::max(b.hi.x - b.lo.x, 1e-9), h = std::max(b.hi.y - b.lo.y, 1e-9);
  ImVec4 r{areaPos_.x, areaPos_.y, areaPos_.x + areaSize_.x, areaPos_.y + areaSize_.y};
  if (d().port) r = portBox();
  v.pixel = std::max(w / std::max(r.z - r.x, 10.f), h / std::max(r.w - r.y, 10.f)) * margin;
  const P2 off{double((r.x + r.z) / 2 - areaPos_.x - areaSize_.x / 2) * v.pixel, -double((r.y + r.w) / 2 - areaPos_.y - areaSize_.y / 2) * v.pixel};
  v.center = v.toPlan(b.center() - off);
  if (v.angle == 0 && !d().port) v.center = b.center();
}
void DraftUi::zoomTo(const Box2& b, double margin) {
  if (b.valid()) zoomPoints({b.lo, {b.hi.x, b.lo.y}, b.hi, {b.lo.x, b.hi.y}}, margin);
}
void DraftUi::zoomExtents() {
  if (areaSize_.x < 1) { d().view().fit = true; return; }
  Box2 b;
  for (Id i : d().db.order()) {
    auto t = d().db.get(i)->type;
    if (t != EType::XLine && t != EType::Ray && d().db.visible(i)) b.add(d().db.box(i));
  }
  if (!d().db.space.empty()) for (auto& l : d().db.tables().layouts) if (l.name == d().db.space) b.add(l.sheet());
  if (d().db.space.empty()) for (auto& [p, q] : d().above) b.add(p), b.add(q);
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

// Where the cursor lands, with Tab's locked direction over everything else.
void DraftUi::findSnap(P2 raw) {
  findSnapFree(raw);
  if (!lock_) return;
  const Ask* a = ses().ask();
  if (a && a->corner) return;
  if (!a || !a->base || dist(*a->base, lock_->o) > 1e-9 * (1 + lock_->o.len())) { lock_.reset(); return; }   // that point is given
  const P2 u = polar({}, lock_->angle, 1), n{-u.y, u.x};
  P2 want = snap_.kind ? snap_.p : raw;
  const double r = double(prefs_.aperture) * ui_ * d().view().pixel;
  std::optional<Guide> cross;
  if (!snap_.kind)
    for (auto& g : guides_)                                 // a tracking line that crosses the locked one
      if (const P2 w = polar({}, g.angle, 1); !g.fromBase && std::fabs(w.cross(u)) > 1e-6) {
        const P2 x = lock_->o + u * ((g.o - lock_->o).cross(w) / u.cross(w));
        if (dist(x, raw) < 3 * r) want = x, cross = g;
      }
  double along = (want - lock_->o).dot(u);
  if (!snap_.kind && !cross && prefs_.snap && prefs_.snapStep > 0) along = std::round(along / prefs_.snapStep) * prefs_.snapStep;
  cursor_ = lock_->o + u * along;
  guides_ = {{lock_->o, along < 0 ? lock_->angle + kPi : lock_->angle, true}};
  if (cross) guides_.push_back(*cross);
  else if (snap_.kind && dist(snap_.p, cursor_) > d().view().pixel) guides_.push_back({snap_.p, (cursor_ - snap_.p).angle(), false});
}

// Tab: hold the direction the cursor has now, or let it go.
void DraftUi::pressTab() {
  const Ask* a = ses().ask();
  if (lock_) { lock_.reset(); print("<Direction free>"); return; }
  if (!a || !a->base) { if (ses().busy()) print("Tab locks the direction once a first point is given"); return; }
  const P2 v = cursor_ - *a->base;
  if (v.len() < d().view().pixel) return;
  lock_ = Lock{*a->base, v.angle()};
  print("<Direction locked at " + ses().ang(norm2pi(v.angle() - ses().tables().ucs.angle)) + ", Tab again lets go>");
}

void DraftUi::findSnapFree(P2 raw) {
  auto& s = ses();
  auto& db = d().db;
  const double px = d().view().pixel, r = double(prefs_.aperture) * ui_ * px;
  snap_ = {};
  guides_.clear();
  touch_.reset();
  cursor_ = raw;
  const Ask* a = s.ask();
  const bool wantsPoint = a && (a->snaps || s.oneSnap) && ((a->want & WantPoint) || (a->base && (a->want & (WantNumber | WantAngle))));
  if (!wantsPoint) { track_.clear(); trackDirs_.clear(); along_.reset(); return; }
  const std::optional<P2> base = a->corner ? std::nullopt : a->base;   // the other corner of a box is free of Ortho and angles
  ImGuiIO& io = ImGui::GetIO();
  const bool ortho = base && prefs_.ortho != io.KeyShift;   // Shift: the other way while held
  const bool forced = s.oneSnap != 0;
  const bool plain = s.command() && s.command()->name == "ZOOM";
  const unsigned mask = plain ? 0 : forced ? (s.oneSnap & ~(1u << 31)) : (prefs_.osnap != (io.KeyAlt && !dragMove_)) ? prefs_.snapMask : 0;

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
        partsIn(e, db.tables(), box, [&](const Entity& q) { if (near.size() <= 300 && bounds(q).grown(r).overlaps(box)) near.push_back(q); }, depth);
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
        // Asked for by name it waits for the other end: the line settles then.
        const unsigned square = mask & (SnapPerpendicular | SnapTangent);
        const bool later = forced && square && (!base || a->loose);
        if (base && !a->loose) relativeSnaps(e, square, raw, base, k);
        else if (later && (square != SnapTangent || e.type == EType::Circle || e.type == EType::Arc || e.type == EType::Polyline)) relativeSnaps(e, SnapNearest, raw, {}, k);
        for (auto& w : k) {
          double t = dist(w.p, raw);
          if (!(t < r || forced)) continue;
          const double had = best;
          offer(w.p, later ? square : w.kind, t * 0.99);
          if (later && best < had) touch_ = e;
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
    // Extension asked for by name: the end that is pointed at can be followed past.
    if (forced && (mask & SnapExtension))
      for (auto* e : touching) if ((e->type == EType::Line || e->type == EType::Polyline) && !isClosed(*e)) {
        const Range g = range(*e);
        const double t = dist(pointAt(*e, g.lo), raw) < dist(pointAt(*e, g.hi), raw) ? g.lo : g.hi;
        const P2 q = pointAt(*e, t);
        if (std::find(track_.begin(), track_.end(), q) == track_.end()) track_.push_back(q), trackDirs_.push_back({q, tangentAt(*e, t).angle()});
      }
    // Parallel: rest on a line, then go the same way from the last point.
    if ((mask & SnapParallel) && base) {
      const Entity* on = nullptr;
      double d0 = r;
      for (auto* e : touching) if (const double q = distanceTo(*e, raw); (e->type == EType::Line || e->type == EType::Polyline || e->type == EType::XLine || e->type == EType::Ray) && q < d0) on = e, d0 = q;
      const double clock = ImGui::GetTime();
      if (!on || dist(raw, alongAt_) > 2 * px) alongAt_ = raw, alongSince_ = clock;
      if (on && (forced || clock - alongSince_ > 0.5)) { const double t = closest(*on, raw); along_ = Along{pointAt(*on, t), *base, tangentAt(*on, t).angle()}; }
    }
  }
  if (along_ && (!base || dist(along_->base, *base) > 0)) along_.reset();
  const bool once = forced && (mask & (SnapExtension | SnapParallel));   // only those lines then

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

  const UcsDef& ucs = s.tables().ucs;
  if (prefs_.snap && prefs_.snapStep > 0) { const P2 l = ucs.local(raw); cursor_ = ucs.world({std::round(l.x / prefs_.snapStep) * prefs_.snapStep, std::round(l.y / prefs_.snapStep) * prefs_.snapStep}); }
  if (ortho && base && !s.oneSnap) {
    const P2 b = ucs.local(*base), c = ucs.local(cursor_), v = c - b;
    const bool flat = std::fabs(v.x) >= std::fabs(v.y);
    cursor_ = ucs.world(flat ? P2{c.x, b.y} : P2{b.x, c.y});
    guides_.push_back({*base, ucs.angle + (flat ? (v.x < 0 ? kPi : 0) : (v.y < 0 ? -kPi / 2 : kPi / 2)), true});
  }
  // Lines the cursor may follow: polar angles from the last point, and through tracked points.
  std::vector<Guide> lines;
  const double step = std::max(1.0, prefs_.polarStep) * kPi / 180, reach = 4 * ui_ * px;
  auto around = [&](P2 o, bool fromBase, bool rightAngles) {
    P2 v = raw - o;
    if (v.len() < r) return;
    double st = rightAngles ? kPi / 2 : step, g = std::round((v.angle() - ucs.angle) / st) * st + ucs.angle;
    P2 u = polar({}, g, 1);
    if (std::fabs(v.cross(u)) < reach) lines.push_back({o, g, fromBase});
  };
  if (along_ && dist(raw, along_->at) > r)
    for (double g : {along_->angle, along_->angle + kPi})
      if (const P2 v = raw - *base, u = polar({}, g, 1); v.len() > r && v.dot(u) > 0 && std::fabs(v.cross(u)) < (forced ? 3 : 1) * reach) lines.push_back({*base, g, true, "Parallel: "});
  if (prefs_.polar && base && !ortho && !once) around(*base, true, false);
  if (prefs_.otrack || once) {
    if (!once) for (P2 t : track_) around(t, false, !prefs_.polar);
    for (auto& [o, g] : trackDirs_) {
      P2 v = raw - o, u = polar({}, g, 1);
      if (v.len() > r && std::fabs(v.cross(u)) < reach && std::find(track_.begin(), track_.end(), o) != track_.end()) lines.insert(lines.begin(), Guide{o, v.dot(u) < 0 ? g + kPi : g, false, "Extension: "});
    }
  }
  if (ortho && base && lines.empty()) return;
  if (lines.empty()) return;
  // Two of them crossing near the cursor beat one alone.
  if (ortho && base) lines.insert(lines.begin(), guides_[0]);
  for (std::size_t i = 0; i < lines.size(); ++i)
    for (std::size_t j = i + 1; j < lines.size(); ++j) {
      P2 a1 = polar({}, lines[i].angle, 1), b1 = polar({}, lines[j].angle, 1);
      double c = a1.cross(b1);
      if (std::fabs(c) < 1e-9) continue;
      P2 x = lines[i].o + a1 * ((lines[j].o - lines[i].o).cross(b1) / c);
      if (dist(x, raw) < r * 1.5) { cursor_ = x; guides_ = {lines[i], lines[j]}; return; }
    }
  if (ortho && base) return;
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
  const bool crossing = d().view().toEye(to - a).x < 0;
  const std::vector<P2> poly = screenBox(a, to);
  auto& s = ses();
  if (s.busy()) { s.window(poly, crossing, shift); requests(); return; }
  auto ids = d().db.withGroups(s.pickWindow(poly, crossing));
  if (!prefs_.pickAdd && !shift) s.selection.clear();
  if (s.selection.empty()) s.crossings.clear();
  if (crossing && !shift) s.crossings.push_back(poly);      // for STRETCH
  for (Id i : ids) { if (shift && prefs_.pickAdd) s.selection.erase(i); else s.selection.insert(i); }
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
      if (!(a->want & WantWindow)) { s.pick(i, raw_, shift); requests(); return; }
      if (i) { press_ = {i, raw_, ImGui::GetMousePos(), shift, true}; return; }
      windowing_ = true;
      windowDrag_ = true;
      windowFrom_ = raw_;
      windowPress_ = ImGui::GetMousePos();
      return;
    }
    if ((a->want & WantPoint) || (a->base && (a->want & (WantNumber | WantAngle)))) {
      // A snap asked for by name is a promise: without it the click gives no point.
      if (s.oneSnap && !(s.oneSnap & (1u << 31)) && !snap_.kind && !((s.oneSnap & (SnapExtension | SnapParallel)) && !guides_.empty())) {
        print(std::string("No ") + snapName(Snap(s.oneSnap)) + " there. Specify the point again.");
        s.oneSnap = 0;
        track_.clear(), trackDirs_.clear(), along_.reset();
        return;
      }
      typed_.clear();
      print(s.prompt() + " " + s.pt(cursor_));
      if (touch_) s.touch(cursor_, Entity(*touch_), snap_.kind);
      else s.point(cursor_);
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
        press_ = {0, raw_, ImGui::GetMousePos(), false, true};
        return;
      }
    }
  }
  hot_.clear();
  Id i = s.pickAt(raw_, s.pickRadius);
  // On an object: a click picks it, a drag moves what is picked already or starts a window.
  if (i) { press_ = {i, raw_, ImGui::GetMousePos(), shift, true}; return; }
  if (!prefs_.pickAdd && !shift) s.selection.clear();
  windowing_ = true;
  windowDrag_ = true;
  windowFrom_ = raw_;
  windowPress_ = ImGui::GetMousePos();
}

// The button went down on something; what it means shows when it moves or comes up.
void DraftUi::pressed() {
  auto& s = ses();
  const ImVec2 m = ImGui::GetMousePos();
  const bool far = std::fabs(m.x - press_.on.x) + std::fabs(m.y - press_.on.y) > 6 * ui_;
  const bool up = ImGui::IsMouseReleased(0) || !ImGui::IsMouseDown(0);
  if (!press_.id) {                                         // a grip: dragged there, or picked up to be put down with a second click
    if (!up) return;
    press_.down = false;
    if (far && s.busy()) s.cursor = cursor_, s.point(cursor_), track_.clear(), requests();
    return;
  }
  if (up) {
    press_.down = false;
    if (s.busy()) { s.pick(press_.id, press_.at, press_.shift); requests(); }
    else {
      const bool was = s.selection.count(press_.id) > 0;
      if (!prefs_.pickAdd && !press_.shift) s.selection.clear();      // as in Rhino: Shift adds
      for (Id k : d().db.withGroups({press_.id})) { if (press_.shift && (prefs_.pickAdd || was)) s.selection.erase(k); else s.selection.insert(k); }
    }
    return;
  }
  if (!far) return;
  press_.down = false;
  const bool picked = s.selection.count(press_.id) > 0;
  if (!s.busy() && !press_.shift && (picked || (!prefs_.dragSelectedOnly && !ImGui::GetIO().KeyAlt))) {
    if (!picked) for (Id k : d().db.withGroups({press_.id})) s.selection.insert(k);
    if (startDrag()) return;
  }
  windowing_ = windowDrag_ = true;
  windowFrom_ = press_.at;
  windowPress_ = press_.on;
}

// Drag what is picked: MOVE from the point under the mouse to where the button comes up. Alt makes it a COPY.
bool DraftUi::startDrag() {
  auto& s = ses();
  std::vector<Id> ids;
  for (Id i : s.selection) if (d().db.editable(i)) ids.push_back(i);
  if (ids.empty()) { print("That is on a locked layer."); return false; }
  dragIds_ = {ids.begin(), ids.end()};
  dragKept_ = s.selection;
  const std::string last = s.last();
  s.start("MOVE");
  if (!s.busy()) return false;
  dragMove_ = true;
  dragCopy_ = false;
  findSnap(press_.at);                                      // take hold of a snap point if one is there
  dragFrom_ = cursor_;
  s.cursor = dragFrom_;
  s.point(dragFrom_);
  track_.clear();
  findSnap(raw_);
  return true;
}

void DraftUi::dragging() {
  auto& s = ses();
  if (!s.busy()) {                                          // put down by a typed distance, or left with Esc
    dragMove_ = false;
    s.selection = dragKept_;
    std::erase_if(s.selection, [&](Id i) { return !d().db.get(i); });
    return;
  }
  const bool alt = ImGui::GetIO().KeyAlt;
  if (ImGui::IsKeyPressed(ImGuiKey_LeftAlt, false) || ImGui::IsKeyPressed(ImGuiKey_RightAlt, false)) altSince_ = ImGui::GetTime();
  if ((ImGui::IsKeyReleased(ImGuiKey_LeftAlt) || ImGui::IsKeyReleased(ImGuiKey_RightAlt)) && ImGui::GetTime() - altSince_ < 0.4) dragCopy_ = !dragCopy_;
  if (ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0)) return;
  dragMove_ = false;
  const P2 to = cursor_;
  const bool copy = dragCopy_ || alt;
  s.cursor = to;
  if (dist(to, dragFrom_) < 1e-9 * (1 + to.len())) { s.escape(); s.selection = dragKept_; return; }
  if (!copy) {
    s.point(to);
    s.selection = dragKept_;
    print("Moved " + std::to_string(dragIds_.size()) + " by " + s.len(dist(to, dragFrom_)));
  } else {
    s.escape();
    s.selection = dragIds_;
    const auto old = d().db.order();
    const std::set<Id> before(old.begin(), old.end());
    s.start("COPY");
    s.point(dragFrom_);
    s.point(to);
    if (s.busy()) s.text("");
    std::set<Id> made;                                      // the copies are picked now
    for (Id i : d().db.order()) if (!before.count(i)) made.insert(i);
    s.selection = made.empty() ? dragKept_ : made;
    print("Copied " + std::to_string(dragIds_.size()) + " by " + s.len(dist(to, dragFrom_)));
  }
  track_.clear();
  requests();
}

void DraftUi::mouse(bool hovered) {
  ImGuiIO& io = ImGui::GetIO();
  auto& s = ses();
  auto& v = d().view();
  over_ = hovered;
  // A selection window ends with the question it was begun at, so a stray click never takes the next command's first point.
  if (!windowing_) windowFor_ = s.prompt();
  else if (!pickPlotWindow_ && windowFor_ != s.prompt()) windowing_ = false;
  if (panning_) {
    if (!ImGui::IsMouseDown(2)) panning_ = false;
    else v.center = v.center - v.toPlan(P2{double(io.MouseDelta.x), -double(io.MouseDelta.y)} * v.pixel);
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

  if (dragMove_) return dragging();
  if (press_.down) pressed();
  if (press_.down || dragMove_) return;

  // Which object would a click pick?
  hover_ = 0;
  const Ask* a = s.ask();
  if (hovered && !windowing_ && !panning_ && (!s.busy() || (a && (a->want & WantPick)))) hover_ = s.pickAt(raw_, s.pickRadius);

  if (windowing_ && hovered && !s.busy() && !pickPlotWindow_ && ImGui::IsMouseDoubleClicked(0)) windowing_ = false;   // a double click is not the start of a window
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
  if (!s.busy() && ImGui::IsMouseClicked(0) && ruleClicked()) return;
  if (d().port && ImGui::IsMouseClicked(0) && !s.busy()) {
    // A click in another viewport moves there; a double click outside goes back to the sheet.
    const ImVec4 b = portBox();
    if (io.MousePos.x < b.x || io.MousePos.x > b.z || io.MousePos.y < b.y || io.MousePos.y > b.w) {
      const std::string sheet = d().port.sheet;
      const DraftView& sv = d().views[sheet];
      const P2 q = sv.center + P2{double(io.MousePos.x - areaPos_.x - areaSize_.x / 2), -double(io.MousePos.y - areaPos_.y - areaSize_.y / 2)} * sv.pixel;
      for (Id i : d().db.orderOf(sheet)) {
        auto* e = d().db.get(i);
        if (e->type == EType::Viewport && insidePolygon(viewportOutline(*e), q)) { enterPort(i); return; }
      }
      if (ImGui::IsMouseDoubleClicked(0)) { leavePort(); print("Command: PSPACE"); }
      return;
    }
  }
  if (ImGui::IsMouseDoubleClicked(0) && !s.busy()) {
    Id i = s.pickAt(raw_, s.pickRadius);
    if (i) {
      const Entity& e = *d().db.get(i);
      s.selection = {i};
      hot_.clear();
      if (e.type == EType::Text || e.type == EType::MText || e.type == EType::Dimension || e.type == EType::Leader || e.type == EType::AttDef) run("TEXTEDIT");
      else if (e.type == EType::Insert) { if (e.attribs.empty()) run("REFEDIT"); else run("TEXTEDIT"); }
      else if (e.type == EType::Polyline) run("PEDIT");
      else if (e.type == EType::Hatch) run("HATCHEDIT");
      else if (e.type == EType::Viewport) enterPort(i), print("Command: MSPACE");
      else prefs_.properties = true;
      return;
    }
    if (!d().db.space.empty())                              // inside a viewport: work on the model through it
      for (Id k : d().db.order()) {
        auto* e = d().db.get(k);
        if (e->type != EType::Viewport || !insidePolygon(viewportOutline(*e), raw_)) continue;
        windowing_ = false;
        enterPort(k);
        print("Command: MSPACE");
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
      for (unsigned k : {SnapEnd, SnapMid, SnapIntersection, SnapExtension, SnapCenter, SnapGeoCenter, SnapQuadrant, SnapTangent, SnapPerpendicular, SnapParallel, SnapNode, SnapInsertion, SnapNearest})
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
    if (!d().shown().empty()) { if (d().port) { if (ImGui::MenuItem("Back to the sheet")) run("PSPACE"); } else item("Work through a viewport", "MSPACE"); }
    if (ImGui::MenuItem("Settings...")) host_.options();
  }
  ImGui::EndPopup();
}

// ---- drawing it ----------------------------------------------------------------------------------------------------------

void DraftUi::highlight() {
  auto& s = ses();
  // Redone only when the selection, the drawing or the detail changes.
  std::uint64_t key = d().db.change() * 1000003 + std::uint64_t(cur_) * 7919 + s.selection.size();
  for (Id i : s.selection) key = key * 31 + i;
  Scene& sc = d().port ? d().sheet.ports[d().port.id] : d().db.space.empty() ? d().model : d().sheet.paper;
  DisplayOptions o = sc.options();
  key = key * 31 + std::uint64_t(o.pixel * 1e6) + std::uint64_t(std::llabs((long long)(o.origin.x * 1e3)));
  // Whole fills show by their edge, and large filled parts of blocks only lightly, so what is in front stays readable.
  auto glow = [&](const Entity& e, std::vector<Piece>& p) {
    if (e.type == EType::Hatch && (e.pattern == "SOLID" || gradient(e))) {
      for (auto& l : e.loops) { Entity k; k.type = EType::Polyline; k.v = l; k.closed = true; k.props = e.props; display(k, d().db.tables(), o, p); }
      return;
    }
    // A page of a PDF shows by its frame, or there would be nothing to see of it while drawing over it.
    if (auto* b = e.type == EType::Insert ? d().db.tables().block(e.block) : nullptr; b && pdfPage(b->path) && !b->entities.empty()) {
      auto edge = clipPolygon(e, d().db.tables());
      if (edge.empty()) {
        Entity k = e;
        k.v = {{b->base}};
        k.sx = k.sy = 1;
        k.rotation = 0;
        const Box2 q = boundsIn(k, d().db.tables());
        const Xform m = Xform::move(e.p()) * Xform::rotate({}, e.rotation) * Xform::scale({}, e.sx, e.sy) * Xform::move(-b->base);
        for (P2 c : {q.lo, P2{q.hi.x, q.lo.y}, q.hi, P2{q.lo.x, q.hi.y}}) edge.push_back(m(c));
      }
      display(makePolyline(edge, true), d().db.tables(), o, p);
      return;
    }
    const std::size_t from = p.size();
    display(e, d().db.tables(), o, p);
    for (std::size_t i = from; i < p.size(); ++i) if (auto& q = p[i]; q.width <= 0) {
      const double area = std::abs((double(q.x2) - q.x0) * (double(q.y3) - q.y1) - (double(q.x3) - q.x1) * (double(q.y2) - q.y0)) / 2;
      if (area > 400 * o.pixel * o.pixel) q.rgba = (q.rgba & 0xFFFFFF) | 0x38000000;
    }
  };
  if (key != markedKey_) {
    markedKey_ = key;
    std::vector<Piece> p;
    for (Id i : s.selection) if (auto* e = d().db.get(i); e && d().db.visible(i)) {
      glow(*e, p);
      if (p.size() > 3000000) break;
    }
    canvas_.upload(marked_, p, o.origin);
  }
  std::uint64_t hk = 0;
  if (hover_ && !s.selection.count(hover_) && d().db.get(hover_)) hk = (((hover_ * 1000003 + d().db.rev(hover_)) * 1000003 + d().db.tablesRev()) * 31 + std::uint64_t(o.pixel * 1e6)) * 31 + std::uint64_t(std::llabs((long long)(o.origin.x * 1e3))) + std::uint64_t(cur_) + 1;
  if (hk != hoveredKey_) {
    hoveredKey_ = hk;
    std::vector<Piece> h;
    if (hk) glow(*d().db.get(hover_), h);
    canvas_.upload(hovered_, h, o.origin);
  }

  std::vector<Piece> q;
  ghost_.on = false;
  if (s.busy() && s.ask() && (over_ || overHatch_)) {
    DisplayOptions k = o;
    k.pixel = placement().pixel;
    k.origin = d().view().center;
    Props pen = d().db.tables().current;
    for (auto& e : s.preview()) {
      Entity c = e;
      if (c.props == Props{}) c.props = pen;
      if (const draft::BlockDef* b = c.type == EType::Insert && !ghost_.on && c.loops.empty() ? d().db.tables().block(c.block) : nullptr; b && b->entities.size() > 50) {
        ghost_.on = true;
        ghost_.at = c.p();
        if (ghost_.block != b || ghost_.sx != c.sx || ghost_.sy != c.sy || ghost_.rotation != c.rotation || ghost_.pixel / k.pixel > 3 || k.pixel / ghost_.pixel > 3) {
          ghost_.block = b, ghost_.sx = c.sx, ghost_.sy = c.sy, ghost_.rotation = c.rotation, ghost_.pixel = k.pixel;
          c.v[0].p = {};
          DisplayOptions far = k;
          far.origin = {};
          std::vector<Piece> all;
          display(c, d().db.tables(), far, all);
          canvas_.upload(ghost_.batch, all, {});
        }
        continue;
      }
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
  struct Port { Id id; Placement at; bool shaped; };
  std::vector<Port> ports;
  for (Id i : db.orderOf(name)) {
    const Entity& e = *db.get(i);
    if (e.type != EType::Viewport || !db.visible(i) || e.v.size() < 2 || e.patternScale <= 0) continue;
    Placement p;
    p.center = e.p(1);
    p.pixel = v.pixel / e.patternScale;
    p.angle = e.rotation == 0 ? 0 : -e.rotation;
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
    if (!e.loops.empty()) {
      auto& edge = sc.edges[i];
      if (edge.second != db.rev(i)) {
        edge.second = db.rev(i);
        std::vector<P2> q = viewportOutline(e);
        for (P2& a : q) a = a - o;
        std::vector<Piece> ps;
        for (auto& f : fillPieces({q}, false)) ps.push_back({float(f[0].x), float(f[0].y), float(f[1].x), float(f[1].y), float(f[2].x), float(f[2].y), float(f[3].x), float(f[3].y), 0xFFFFFFFF, 0});
        c.upload(edge.first, ps, o);
      }
    }
    ports.push_back({i, p, !e.loops.empty()});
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
  for (auto& p : ports) {
    if (p.shaped) c.within(sc.edges[p.id].first, v);
    c.draw(sc.ports[p.id].batch(), p.at, ink);
    if (p.shaped) c.within();
  }
  c.draw(sc.paper.batch(), v, ink);
}

void DraftUi::layoutArea(ImVec2, ImVec2, const Scene::Settings& st) {
  const float fs = ImGui::GetIO().DisplayFramebufferScale.x;
  auto& sv = d().views[d().shown()];
  Placement at;
  at.center = sv.center;
  at.pixel = sv.pixel / fs;
  at.x = areaSize_.x / 2 * fs;
  at.y = areaSize_.y / 2 * fs;
  drawSheet(canvas_, d().sheet, d().shown(), at, int(areaSize_.x * fs), int(areaSize_.y * fs), st, true, {});
  highlight();
}

// What the plot will look like, in a box of the plot window.
void DraftUi::plotPreview(ImVec2 at, ImVec2 size, const draft::PlotJob& j) {
  if (!plotCanvas_) plotCanvas_ = std::make_unique<Canvas>(gpu_);
  auto& c = *plotCanvas_;
  const float fs = ImGui::GetIO().DisplayFramebufferScale.x;
  const int W = std::max(8, int(size.x * fs)), H = std::max(8, int(size.y * fs));
  const Ink ink = j.colours == "Monochrome" ? Ink{true, 0xFF000000, 0, false} : Ink{};
  Scene::Settings st;
  st.folder = j.folder;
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

std::vector<std::uint8_t> DraftUi::shot(float k, ImVec4 part, int& w, int& h) {
  ImGuiIO& io = ImGui::GetIO();
  if (docs_.empty() || areaSize_.x < 16 || areaSize_.y < 16 || part.z < 1 || part.w < 1) return {};
  // Only the part is drawn: for this one picture the drawing area is that part, looking at its middle.
  const ImVec2 pos = areaPos_, size = areaSize_;
  const auto centre = d().view().center;
  d().view().center = toWorld({part.x + part.z / 2, part.y + part.w / 2});
  areaPos_ = {part.x, part.y}, areaSize_ = {part.z, part.w};
  // Everything here reckons in pixels through the screen's scale, so for one picture it is larger.
  const ImVec2 was = io.DisplayFramebufferScale;
  io.DisplayFramebufferScale = {was.x * k, was.y * k};
  const float fs = io.DisplayFramebufferScale.x;
  const Placement v = placement();
  w = int(areaSize_.x * fs), h = int(areaSize_.y * fs);
  Scene::Settings st;
  st.background = std::uint32_t(prefs_.background);
  st.folder = d().folder;
  st.lineweights = prefs_.lwt;
  st.pixelsPerMm = 3.8 * ui_ * k;
  const Ink bolder{false, 0xFFFFFFFF, st.lineweights ? 0.f : std::max(0.f, k - 1)};  // hair lines keep their weight
  if (d().shown().empty()) {
    d().model.update(canvas_, d().db, "", v, w, h, st, false);
    canvas_.begin(w, h, st.background);
    canvas_.draw(aboveBatch_, v, bolder);
    canvas_.draw(d().model.batch(), v, bolder);
  } else layoutArea(areaPos_, areaSize_, st);
  canvas_.end();
  auto px = render::readPicture(gpu_, canvas_.picture(), w, h, false);
  io.DisplayFramebufferScale = was;
  areaPos_ = pos, areaSize_ = size;
  d().view().center = centre;
  return px;
}

void DraftUi::drawingArea(ImVec2 p, ImVec2 size) {
  areaPos_ = p;
  areaSize_ = {std::max(size.x, 8.f), std::max(size.y, 8.f)};
  ImGui::SetNextWindowPos(p);
  ImGui::SetNextWindowSize(areaSize_);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  beginPinned("##area", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
  if (d().view().fit) { d().view().fit = false; zoomExtents(); d().back.clear(); }
  ImGui::InvisibleButton("area", areaSize_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
  const bool hov = ImGui::IsItemHovered() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  syncPort();
  mouse(hov);
  syncPort();

  const bool model = d().shown().empty();
  Placement v = placement();
  const float fs = ImGui::GetIO().DisplayFramebufferScale.x;
  const int W = int(areaSize_.x * fs), H = int(areaSize_.y * fs);
  Scene::Settings st;
  st.background = std::uint32_t(prefs_.background);
  st.folder = d().folder;
  st.lineweights = prefs_.lwt;
  st.pixelsPerMm = 3.8 * ui_;
  drawRules(v);
  if (model) {
    d().model.update(canvas_, d().db, "", v, W, H, st, false);
    highlight();
    if (d().aboveRev != aboveShown_ || v.pixel < abovePixel_ / 4 || v.pixel > abovePixel_ * 4) {
      // Positions are kept as distances from one point, so far-off drawings stay exact.
      aboveShown_ = d().aboveRev, abovePixel_ = v.pixel;
      std::vector<Piece> pieces;
      Box2 box;
      for (auto& [p, q] : d().above) box.add(p), box.add(q);
      const P2 origin = box.valid() ? box.center() : P2{};
      const std::uint32_t ink = light(prefs_.background) ? 0xFF8C8A84 : 0xFF8A827C;
      for (auto& [p, q] : d().above)
        pieces.push_back({float(p.x - origin.x), float(p.y - origin.y), float(q.x - origin.x), float(q.y - origin.y), 0, 0, 0, 0, ink, 1});
      canvas_.upload(aboveBatch_, pieces, origin);
    }
    canvas_.begin(W, H, st.background);
    canvas_.draw(aboveBatch_, v, {});
    canvas_.draw(d().model.batch(), v);
  } else layoutArea(p, size, st);
  const bool lit = !model || light(prefs_.background);
  canvas_.live();
  canvas_.draw(hovered_, v, {true, lit ? 0xFFE08020u : 0xFFFFC080u, 1.5f, false});
  canvas_.draw(marked_, v, {true, lit ? 0xFFC04000u : 0xFFFFA050u, 1.f, true});
  canvas_.draw(rulesBatch_, v, {});
  canvas_.draw(preview_, v, {});
  if (ghost_.on) { Placement g = v; g.center = v.center - ghost_.at; canvas_.draw(ghost_.batch, g, {}); }
  canvas_.end();
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddImage(ImTextureRef(ImTextureID(canvas_.view())), areaPos_, {areaPos_.x + areaSize_.x, areaPos_.y + areaSize_.y});
  overlay(dl);
  ruleMenu();
  contextMenu();
  ImGui::End();
  ImGui::PopStyleVar();
}

void DraftUi::overlay(ImDrawList* dl) {
  auto& s = ses();
  auto& v = d().view();
  const ImVec2 a0 = areaPos_, a1{areaPos_.x + areaSize_.x, areaPos_.y + areaSize_.y};
  const bool lit = !d().shown().empty() || light(prefs_.background);
  const UcsDef ucs = d().db.space.empty() ? s.tables().ucs : UcsDef{};
  const ImU32 cross = lit ? IM_COL32(20, 20, 20, 255) : IM_COL32(240, 240, 240, 255), faint = lit ? IM_COL32(0, 0, 0, 28) : IM_COL32(255, 255, 255, 24), strong = lit ? IM_COL32(0, 0, 0, 55) : IM_COL32(255, 255, 255, 46);
  dl->PushClipRect(a0, a1, true);
  if (prefs_.grid && prefs_.gridStep > 0) {
    double st = prefs_.gridStep;
    while (st / v.pixel < 9 * ui_) st *= 5;
    // Along the axes of the current UCS.
    Box2 b;
    for (ImVec2 q : {a0, ImVec2{a1.x, a0.y}, a1, ImVec2{a0.x, a1.y}}) b.add(ucs.local(toWorld(q)));
    for (long long i = (long long)std::ceil(b.lo.x / st); double(i) * st <= b.hi.x; ++i) dl->AddLine(toScreen(ucs.world({double(i) * st, b.lo.y})), toScreen(ucs.world({double(i) * st, b.hi.y})), i % 5 ? faint : strong);
    for (long long i = (long long)std::ceil(b.lo.y / st); double(i) * st <= b.hi.y; ++i) dl->AddLine(toScreen(ucs.world({b.lo.x, double(i) * st})), toScreen(ucs.world({b.hi.x, double(i) * st})), i % 5 ? faint : strong);
  }
  // The viewport being worked in
  if (d().port) { const ImVec4 b = portBox(); dl->AddRect({b.x - 1, b.y - 1}, {b.z + 1, b.w + 1}, IM_COL32(20, 20, 20, 255), 0.f, 3 * ui_); }
  // Axes sign, bottom left: the way X and Y of the UCS run. A square at its corner means the drawing's own.
  if (d().db.space.empty()) {
    const P2 ex = v.toEye(polar({}, ucs.angle, 1));
    const ImVec2 u{float(ex.x), -float(ex.y)}, n{-float(ex.y), -float(ex.x)};
    ImVec4 b{a0.x, a0.y, a1.x, a1.y};
    if (d().port) { const ImVec4 q = portBox(); b = {std::max(b.x, q.x), std::max(b.y, q.y), std::min(b.z, q.z), std::min(b.w, q.w)}; }
    const float L = 42 * ui_, in = 26 * ui_;
    ImVec2 o{b.x + in + std::max(0.f, -std::min(u.x, n.x)) * L, b.w - in - std::max(0.f, std::max(u.y, n.y)) * L};
    dl->AddLine(o, {o.x + u.x * L, o.y + u.y * L}, IM_COL32(230, 90, 80, 255), 2 * ui_);
    dl->AddLine(o, {o.x + n.x * L, o.y + n.y * L}, IM_COL32(110, 200, 90, 255), 2 * ui_);
    if (ucs.plain()) dl->AddRect({o.x - 4 * ui_, o.y - 4 * ui_}, {o.x + 4 * ui_, o.y + 4 * ui_}, cross);
    else dl->AddCircle(o, 4 * ui_, cross);
    const float t = L + 11 * ui_;
    dl->AddText({o.x + u.x * t - 4 * ui_, o.y + u.y * t - 8 * ui_}, cross, "X");
    dl->AddText({o.x + n.x * t - 4 * ui_, o.y + n.y * t - 8 * ui_}, cross, "Y");
  }
  rulesOverlay(dl);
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
    const ImVec2 p = toScreen(windowFrom_), q = ImGui::GetMousePos();
    drawPickBox(dl, p, q, !pickPlotWindow_ && q.x < p.x, ui_);
  }
  const Ask* a = s.ask();
  if (over_) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    // A snap point far off, like the centre of a circle whose edge is under the mouse, only gets its mark: the crosshair stays free.
    const bool held = !snap_.kind || dist(snap_.p, raw_) <= double(prefs_.aperture) * ui_ * v.pixel;
    ImVec2 c = toScreen(a && !a->selecting && held ? cursor_ : raw_);
    ImVec2 m = ImGui::GetMousePos();
    // Tracking lines
    for (P2 t : track_) { ImVec2 q = toScreen(t); dl->AddLine({q.x - 5, q.y}, {q.x + 5, q.y}, kSnapInk); dl->AddLine({q.x, q.y - 5}, {q.x, q.y + 5}, kSnapInk); }
    if (!prefs_.ortho || lock_ || guides_.size() > 1)
      for (auto& g : guides_) {
        ImVec2 o = toScreen(g.o);
        const float dx = float(std::cos(g.angle - v.angle)), dy = -float(std::sin(g.angle - v.angle));
        for (float t = 0; t < 4000; t += 8) {
          ImVec2 q{o.x + dx * t, o.y + dy * t};
          if (q.x > a0.x && q.x < a1.x && q.y > a0.y && q.y < a1.y) dl->AddLine(q, {q.x + dx * 4, q.y + dy * 4}, kGuide);
        }
      }
    if (along_) { const ImVec2 q = toScreen(along_->at); for (float o : {-4.f, 2.f}) dl->AddLine({q.x + (o - 3) * ui_, q.y + 6 * ui_}, {q.x + (o + 5) * ui_, q.y - 6 * ui_}, kSnapInk, 2 * ui_); }
    // Crosshair, or the pick box while objects are being chosen
    const float pb = prefs_.pickbox * ui_;
    const bool box = !a || (a->want & (WantPick | WantWindow));
    const bool lines = !a || !(a->want & (WantPick | WantWindow));
    if (lines) {
      float L = std::max(areaSize_.x, areaSize_.y) * prefs_.crosshair / 100;
      float gap = box ? pb : 0;
      const P2 ex = v.toEye(polar({}, ucs.angle, 1));
      const ImVec2 u{float(ex.x), -float(ex.y)}, n{float(ex.y), float(ex.x)};
      for (ImVec2 w : {u, ImVec2{-u.x, -u.y}, n, ImVec2{-n.x, -n.y}}) dl->AddLine({c.x + w.x * gap, c.y + w.y * gap}, {c.x + w.x * L, c.y + w.y * L}, cross);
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
        dl->AddRectFilled(at, {at.x + ts.x + 10 * ui_, at.y + ts.y + 5 * ui_}, bg | IM_COL32_A_MASK, 2 * ui_);
        dl->AddText({at.x + 5 * ui_, at.y + 2 * ui_}, fg, t.c_str());
        at.y += ts.y + 8 * ui_;
      };
      const ImU32 dark = IM_COL32(52, 60, 72, 240), ink = IM_COL32(230, 235, 240, 255);
      if (prefs_.dyn && a && !windowing_) {
        tag(a->prompt, dark, ink);
        if (!typed_.empty()) tag(typed_ + "_", IM_COL32(245, 245, 240, 255), IM_COL32(20, 20, 20, 255));
        else if (a->base && a->corner) {
          const P2 q = ucs.local(cursor_) - ucs.local(*a->base);
          tag(s.len(std::fabs(q.x)) + "  x  " + s.len(std::fabs(q.y)), dark, IM_COL32(150, 210, 255, 255));
        } else if (a->base && !a->selecting && a->band && !a->loose) {
          P2 q = cursor_ - *a->base;
          double g = std::fabs(std::remainder(q.angle() - ucs.angle, 2 * kPi));
          tag(s.len(q.len()) + "  <  " + s.ang(g), dark, IM_COL32(150, 210, 255, 255));
        } else if (a->want & WantPoint) tag(s.len(ucs.local(cursor_).x) + ", " + s.len(ucs.local(cursor_).y), dark, IM_COL32(150, 210, 255, 255));
      } else if (prefs_.dyn && !typed_.empty()) tag(typed_ + "_", IM_COL32(245, 245, 240, 255), IM_COL32(20, 20, 20, 255));
      if (dragMove_ && (dragCopy_ || ImGui::GetIO().KeyAlt)) tag("Copy", IM_COL32(40, 60, 90, 230), ink);
      if (lock_) tag("Direction locked", IM_COL32(90, 60, 20, 230), IM_COL32(255, 200, 110, 255));
      if (snap_.kind) tag(snapName(Snap(snap_.kind)), IM_COL32(40, 70, 40, 230), kSnapInk);
      else if (!guides_.empty() && !prefs_.ortho && !lock_) {
        std::string t = guides_[0].name ? guides_[0].name : guides_[0].fromBase ? "Polar: " : "Tracking: ";
        t += s.len(dist(cursor_, guides_[0].o)) + " < " + s.ang(norm2pi(guides_[0].angle - ucs.angle));
        if (guides_.size() > 1) t += ", " + std::string("< ") + s.ang(norm2pi(guides_[1].angle - ucs.angle));
        tag(t, IM_COL32(40, 70, 40, 230), kSnapInk);
      }
    }
  }
  dl->PopClipRect();
}

}  // namespace ak::app
