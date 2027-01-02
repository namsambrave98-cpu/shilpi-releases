// The cursor on the Model screen: crosshair, object snaps with the drawing aids (Shift for
// ortho, Tab for a direction lock, Ctrl for elevator mode, Alt for object snaps), dragging
// objects, live previews of what a command will move, sub-object picking, the clipboard and
// nudging. The rules for where a point lands are in core (akriti/cursor.hpp).
#include "app.hpp"
#include "layout_view.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>
#include <akriti/blocks.hpp>
#include <akriti/geometry.hpp>
#include <akriti/units.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_set>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace ak::app {

namespace {

constexpr double kPiC = 3.14159265358979323846;

bool altDown() { return ImGui::GetIO().KeyAlt; }

}  // namespace

// Is something waiting for a point, so that snaps and aids matter?
bool App::pointWanted() const {
  return commandWantsPoint() || objDrag_.armed || cpDrag_.active || gumball_.active >= 0;
}

// What the next point is measured from.
std::optional<Vec3> App::trackBase() const {
  if (objDrag_.armed) return objDrag_.base;
  if (cpDrag_.active) return cpDrag_.anchor;
  if (session_.pointMod().kind == PointMod::Kind::From && session_.pointMod().ready) return session_.lastPoint();
  if (auto* in = session_.currentInput(); in && in->kind == InputKind::Point && in->from) return in->from;
  return session_.lastPoint();
}

void App::trackCursor(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  const bool wanted = pointWanted();
  const bool dragging = objDrag_.armed || cpDrag_.active;
  render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  SnapSettings s = snaps_;
  s.references = persona_ == Persona::Structural;
  // Alt turns object snaps round while it is held: off if they are on, on if they are off.
  s.radiusPx = snaps_.radiusPx * uiPx();
  s.osnap = wanted && (snaps_.osnap != altDown()) && session_.pointMod().kind != PointMod::Kind::NoSnap;
  // A prompt that means an object (Trim, Extend) takes the place under the mouse, not a snap near it.
  const bool picking = wanted && session_.currentInput() && session_.currentInput()->onPick;
  if (picking) s.osnap = false;
  // PerspectiveMatch: places in the picture are not on the model.
  if (wanted && session_.command() && session_.command()->name == "PerspectiveMatch" && session_.currentInput() && session_.currentInput()->key.rfind("q", 0) == 0) s.osnap = false;
  s.hideBehind = (v.opt.shaded || v.opt.rendered) && !v.opt.xray && !snapOccluded_;
  if (prefs_.projectParallelOnly && v.cam.perspective()) s.project = false;
  s.apparent = prefs_.snapApparent;
  if (prefs_.snapSelectedOnly && !dragging) s.only = &doc_.selection();
  if (!prefs_.snapFiltered && selFilter_.on) s.wanted = [this](const Object& o) { return selectable(o); };
  s.from = trackBase();
  if (snaps_.planar) s.level = s.from;
  // A one-shot snap, typed or Shift-clicked, stands in for the others for one point.
  if (oneShot_ && wanted) {
    for (auto& n : snapNames()) s.*(n.flag) = false;
    s.*(oneShot_) = true;
    s.osnap = true;
  }
  if (gumball_.active >= 0) s.skip = &gumball_.skip;
  std::vector<std::pair<ObjectId, Vec3>> extra;
  if (s.osnap && s.point) {
    for (auto id : pointsOn_)
      if (auto o = doc_.get(id); o && doc_.isVisible(*o))
        if (const CpCache* net = controlNet(id))
          for (auto& p : net->points) extra.emplace_back(id, p);
    for (auto id : doc_.objectIds())
      if (auto o = doc_.get(id); o && o->block && doc_.isVisible(*o) && (s.locked || !doc_.isLocked(*o)))
        extra.emplace_back(id, Vec3{o->block->at[3], o->block->at[7], o->block->at[11]});
    s.extra = &extra;
  }
  SnapResult os;
  if (s.osnap) os = snap(doc_, cache_, v.cam, mx, my, pw, ph, s);
  if (s.osnap && !os.snapped && layoutsUi_->snapThrough(v, mx, my, pw, ph, os.kind, os.point)) os.snapped = true;
  std::optional<Vec3> held;
  heldBy_ = {};
  if (os.snapped) held = os.point;
  // A point that belongs on an object (a hole's centre): the cursor rides on its surface
  // unless an object snap already found a point.
  if (auto* in = session_.currentInput(); !held && in && in->kind == InputKind::Point && in->onObject >= 0) {
    auto given = session_.objectsGiven(in->onObject);
    if (!given.empty()) {
      // On the surface; on a curve or edge, or past the side of a surface, the nearest place on screen.
      if (isEdgeRef(given.front())) {
        try {
          held = nearestOnShape(v, shapeOfRef(doc_, given.front()), mx, my, pw, ph);
        } catch (const GeometryError&) {
        }
      } else {
        held = hitObject(cache_, ray, refObject(given.front()));
        render::PickHit whole;
        whole.id = refObject(given.front());
        if (!held) held = pickPoint(v, whole, mx, my, pw, ph);
      }
      if (held) os.kind = "On";
    }
  }
  if (!held && wanted && s.osnap && !(session_.currentInput() && !session_.currentInput()->onShape.IsNull()) && holdOnLines(v, mx, my, pw, ph)) held = heldBy_.point, os.kind = heldBy_.kind;
  // A one-time help in force: on its curve or surface, or at its nearest mark along a curve.
  const PointMod& mod = session_.pointMod();
  if (wanted && mod.ready) {
    using K = PointMod::Kind;
    if (mod.kind == K::OnCurve || mod.kind == K::OnSurface || mod.kind == K::OnMesh) {
      if (auto on = nearestOnShape(v, mod.shape, mx, my, pw, ph)) held = *on, os.kind = "On", os.snapped = false;
    } else if (mod.kind == K::Percent) {
      double best = 1e300;
      for (const Vec3& p : mod.marks) {
        double sx, sy;
        if (v.cam.project(p, pw, ph, sx, sy) && std::hypot(sx - mx, sy - my) < best)
          best = std::hypot(sx - mx, sy - my), held = p, os.kind = "Percent", os.snapped = true;
      }
    }
  }
  cursor::Aids a = aids_;
  a.ortho = wanted && !picking && (snaps_.ortho != ImGui::GetIO().KeyShift);  // Shift: the other way while held
  a.orthoAngle = snaps_.orthoAngle;
  a.planar = snaps_.planar || dragging;
  a.grid = wanted && !picking && snaps_.grid;
  a.gridStep = snaps_.gridStep / unitToMm(doc_.state().units);  // the setting is in mm
  if (!wanted) a.clearOnce();
  // A prompt may hold its point itself: on a line, on a curve or surface, or by a rule.
  auto* in = session_.currentInput();
  const bool ruled = in && in->kind == InputKind::Point && !objDrag_.armed && !cpDrag_.active;
  if (ruled && in->alongLine) a.elevator = in->alongLine->first, a.elevatorAxis = in->alongLine->second;
  // A distance from a face is picked along the line square to it.
  if (const auto line = session_.faceLine()) a.elevator = line->first, a.elevatorAxis = line->second;
  if (ruled && !in->onShape.IsNull() && !held)
    if (auto on = nearestOnShape(v, in->onShape, mx, my, pw, ph)) held = *on, os.kind = "On";
  if (mod.ready && (mod.kind == PointMod::Kind::Along || mod.kind == PointMod::Kind::AlongParallel ||
                    mod.kind == PointMod::Kind::PerpFrom || mod.kind == PointMod::Kind::TanFrom))
    a.elevator = mod.lineAt, a.elevatorAxis = mod.lineDir;
  Plane cp = v.cam.cplane();
  if (objDrag_.armed && dragMode_) {
    const Vec3 at = cp.origin;
    if (dragMode_ == 1) cp = Plane::worldXY();
    else cp.xAxis = v.cam.right(), cp.yAxis = v.cam.up(), cp.origin = at;
  }
  hoverTrack_ = cursor::track(ray.origin, ray.dir, cp, trackBase(), held, a);
  // Ortho may hold square to the construction plane too, where that is nearer to the mouse.
  if (orthoUp_ && a.ortho && !held && !a.elevator && a.lock == cursor::Aids::Lock::None)
    if (const auto base = trackBase()) {
      const Vec3 n = cp.normal(), w = *base - ray.origin;
      const double b = n.dot(ray.dir), den = 1 - b * b;
      double ax, ay, bx, by;
      if (den > 1e-6) {
        const Vec3 up = *base + n * ((b * ray.dir.dot(w) - n.dot(w)) / den);
        if (v.cam.project(up, pw, ph, ax, ay) && (!v.cam.project(hoverTrack_.point, pw, ph, bx, by) || std::hypot(ax - mx, ay - my) < std::hypot(bx - mx, by - my)))
          hoverTrack_.point = up, hoverTrack_.kind = "Ortho", hoverTrack_.guides = {{*base, up + n}};
      }
    }
  if (ruled) hoverTrack_.point = session_.heldPoint(hoverTrack_.point);
  steelHoldAxes(hoverTrack_.point);
  hoverSnap_.point = hoverTrack_.point;
  hoverSnap_.snapped = os.snapped;
  hoverSnap_.from3d = os.from3d;
  hoverSnap_.object = os.snapped ? os.object : kNoObject;
  hoverSnap_.kind = held ? os.kind : hoverTrack_.kind;
  hoverSnap_.at = held ? *held : hoverTrack_.point;
  // AutoClose (InterpCrv, Curve): near the start point on screen, the cursor takes it. Alt holds it off.
  if (auto* in = session_.currentInput(); wanted && in && in->repeat && !altDown() && session_.pendingPoints().size() >= 3) {
    bool on = false;
    for (auto& o : session_.options()) on = on || (o.name == "AutoClose" && o.value == "Yes");
    const Vec3 start = session_.pendingPoints().front();
    double sx, sy;
    if (on && v.cam.project(start, pw, ph, sx, sy) && std::hypot(sx - mx, sy - my) <= 12 * uiPx()) {
      hoverSnap_.point = hoverSnap_.at = start;
      hoverSnap_.snapped = true;
      hoverSnap_.kind = "AutoClose";
    }
  }
}

// A click that picks the curve, surface or mesh a one-time snap goes by.
bool App::modifierClick(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  if (!session_.pointModWantsObject()) return false;
  using K = PointMod::Kind;
  const K kind = session_.pointMod().kind;
  const bool curve = kind == K::PerpFrom || kind == K::TanFrom || kind == K::OnCurve || kind == K::Percent;
  auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(5 * uiPx()), curve ? render::PickFirst::Edges : render::PickFirst::Faces);
  if (analysisDoc_ && hit.id && realId(hit.id) != hit.id) hit.id = realId(hit.id), hit.face = hit.edge = 0;
  if (!hit) return true;
  const auto o = doc_.get(hit.id);
  if (!o) return true;
  ObjectId ref = hit.id;
  if (curve && o->kind() != GeomKind::Curve && hit.edge > 0) ref = edgeRef(hit.id, hit.edge);
  if (kind == K::OnSurface && o->kind() != GeomKind::Surface && hit.face > 0) ref = faceRef(hit.id, hit.face);
  session_.pointModObject(ref, pickPoint(v, hit, mx, my, pw, ph));
  return true;
}

// Typed text while a point is wanted: "40" and "<30" hold the cursor instead of ending the
// prompt. True when the text was used.
bool App::typedConstraint(const std::string& text) {
  auto* in = session_.currentInput();
  if (!in || in->kind != InputKind::Point || session_.wantsOptionValue()) return false;
  // A one-time help that is still collecting takes what is typed itself.
  if (session_.pointMod().kind != PointMod::Kind::None && !session_.pointMod().ready) return false;
  if (typedTracking(text)) return true;
  for (auto& o : session_.options()) {  // an option at the prompt comes before a snap of the same name
    std::string a = text, b = o.name;
    for (auto& c : a) c = char(std::tolower((unsigned char)c));
    for (auto& c : b) c = char(std::tolower((unsigned char)c));
    if (a == b) return false;
  }
  // The name of an object snap uses it for this one point. Rhino's long names will do as well.
  static const std::map<std::string, std::string> longer{{"endpoint", "end"}, {"midpoint", "mid"}, {"center", "cen"}, {"centre", "cen"},
                                                         {"intersection", "int"}, {"perpendicular", "perp"}, {"tangent", "tan"}, {"quadrant", "quad"}};
  for (auto& n : snapNames()) {
    std::string a = text, b = n.name;
    for (auto& c : a) c = char(std::tolower((unsigned char)c));
    for (auto& c : b) c = char(std::tolower((unsigned char)c));
    if (auto it = longer.find(a); it != longer.end()) a = it->second;
    if (a == b) {
      oneShot_ = n.flag;
      return true;
    }
  }
  if (in->orNumber && !text.empty() && text[0] != '<') return false;  // the number is the answer
  Vec3 p;
  switch (cursor::typed(text, trackBase(), aids_, p, doc_.state().units)) {
    case cursor::Typed::Constraint:
      print(session_.prompt() + ": " + text);
      return true;
    case cursor::Typed::Point:
      print(session_.prompt() + ": " + text);
      session_.feedPoint(p);
      return true;
    default: return false;
  }
}

// Enter or a right click while the cursor is held (typed distance, Tab lock, elevator)
// takes the point it is held at.
bool App::acceptHeldPoint() {
  auto* in = session_.currentInput();
  if (!in || in->kind != InputKind::Point || !aids_.anyOnce() || !hoverValid_) return false;
  session_.cplane = views_[activeView_].cam.cplane();
  session_.feedPoint(hoverSnap_.point);
  return true;
}

void App::pressTab() {
  if (!trackBase()) return print("Tab locks the direction once a first point is given");
  if (hoverValid_ || aids_.lock != cursor::Aids::Lock::None) aids_.pressTab(hoverSnap_.point);
}

// What was clicked for a command that was broken off is let go of; what was selected before stays.
void App::dropPicked() {
  if (session_.status() == CommandSession::Status::Cancelled)
    for (auto id : pickedFor_) doc_.select(id, false);
  pickedFor_.clear();
}

// The aids set for one point end when that point is given or the command changes.
void App::watchAids() {
  if (!pickedFor_.empty() && session_.status() != CommandSession::Status::Collecting) dropPicked();
  AidsKey k{session_.command(), session_.currentInput(), session_.lastPoint(), session_.pendingPoints().size() + 1000 * session_.answered(),
            objDrag_.armed};
  if (k == aidsKey_) return;
  aidsKey_ = k;
  // SmartTrack's points last until the next pick (Semi-permanent: until the command ends),
  // and the last point keeps the directions of the curve it was picked on.
  if (!track_.semiPermanent) tracked_.clear();
  lastTangents_.clear();
  if (smartTrack_ && track_.smartTangents && session_.status() == CommandSession::Status::Collecting && session_.lastPoint())
    lastTangents_ = tangentsNear(*session_.lastPoint());
  aids_.clearOnce();
  oneShot_ = nullptr;
}

std::string App::aidsText() const {
  std::string s;
  char b[64];
  auto part = [&](const char* t) { s += (s.empty() ? "" : ", ") + std::string(t); };
  if (oneShot_)
    for (auto& n : snapNames())
      if (n.flag == oneShot_) part((std::string(n.name) + " snap").c_str());
  if (aids_.elevator) part("elevator");
  if (aids_.lock == cursor::Aids::Lock::Line) part("direction locked");
  if (aids_.lock == cursor::Aids::Lock::Circle) part("circle locked");
  if (aids_.distance) {
    std::snprintf(b, sizeof b, *aids_.distance < 0 ? "steps of %g" : "distance %g", std::abs(*aids_.distance));
    part(b);
  }
  if (aids_.angle) {
    std::snprintf(b, sizeof b, "angle %g", *aids_.angle);
    part(b);
  }
  return s;
}

// ---- crosshair, guides and marker -------------------------------------------------------------

void App::drawCursor(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale,
                     std::uint32_t pw, std::uint32_t ph, bool hovered) {
  const bool dark = v.opt.background[0] < 0.5f;
  const bool wanted = pointWanted();
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  // The endless screen line through `at` along `dir`.
  const double near = 40 * v.cam.mmPerPixel(ph);
  auto endless = [&](const Vec3& at, const Vec3& dir, ImU32 col, float w) {
    ImVec2 a, b;
    if (!proj(at, a)) return;
    if (!proj(at + dir.normalized() * near, b) && !proj(at - dir.normalized() * near, b)) return;
    float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
    if (len < 0.5f) return;  // pointing at the viewer
    float far = (size.x + size.y) * 2 + std::hypot(a.x - p0.x, a.y - p0.y);
    dx *= far / len, dy *= far / len;
    dl->AddLine({a.x - dx, a.y - dy}, {a.x + dx, a.y + dy}, col, w);
  };
  const float u = uiPx();
  dl->PushClipRect(p0, {p0.x + size.x, p0.y + size.y}, true);
  drawGuides(v, [&](const Vec3& a, const Vec3& d, unsigned c, float w) { endless(a, d, c, w * u); });
  if (!hoverValid_) return dl->PopClipRect();
  drawTracking(v, dl, p0, size, scale, pw, ph);
  if (wanted && session_.pointMod().kind == PointMod::Kind::Percent)
    for (const Vec3& p : session_.pointMod().marks)
      if (ImVec2 t; proj(p, t)) dl->AddCircleFilled(t, 3.0f * u, IM_COL32(230, 120, 30, 255));
  const Vec3 at = hoverSnap_.point;
  if (wanted) {
    // What holds the point: the ortho or locked line, the elevator, or a circle.
    const ImU32 g = dark ? IM_COL32(255, 255, 255, 120) : IM_COL32(255, 255, 255, 200);
    for (auto& [a, b] : hoverTrack_.guides) endless(a, b - a, g, u);
    if (hoverTrack_.circle)
      if (auto base = trackBase()) {
        Plane cp = views_[hoverView_ >= 0 ? hoverView_ : index].cam.cplane();
        ImVec2 prev, q;
        bool have = false;
        for (int i = 0; i <= 72; ++i) {
          double t = 2 * kPiC * i / 72;
          bool ok = proj(*base + (cp.xAxis * std::cos(t) + cp.yAxis * std::sin(t)) * hoverTrack_.radius, q);
          if (ok && have) dl->AddLine(prev, q, g, u);
          prev = q, have = ok;
        }
      }
  }
  if (hovered && crosshair_ && !objDrag_.active && gumball_.active < 0) {
    const ImU32 c = prefs_.colCrosshair != Prefs{}.colCrosshair ? ink(prefs_.colCrosshair, 150)
                    : dark                                       ? IM_COL32(230, 230, 230, 110)
                                                                 : IM_COL32(40, 40, 40, 130);
    Plane cp = v.cam.cplane();
    endless(at, cp.xAxis, c, u);
    endless(at, cp.yAxis, c, u);
  }
  ImVec2 q;
  if (wanted && proj(at, q)) {
    if (hovered) {
      // The picking cursor: a small cross at the mouse in place of the arrow.
      ImVec2 m = ImGui::GetIO().MousePos;
      if (commandWantsPoint()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        for (int pass = 0; pass < 2; ++pass) {
          ImU32 c = pass ? IM_COL32(20, 20, 20, 255) : IM_COL32(255, 255, 255, 200);
          float w = (pass ? 1.0f : 3.0f) * u;
          dl->AddLine({m.x - 9 * u, m.y}, {m.x + 10 * u, m.y}, c, w);
          dl->AddLine({m.x, m.y - 9 * u}, {m.x, m.y + 10 * u}, c, w);
        }
      }
      if (std::hypot(q.x - m.x, q.y - m.y) > 3 * u) {  // held away from the mouse
        dl->AddCircleFilled(q, 3.5f * u, IM_COL32(255, 255, 255, 255));
        dl->AddCircle(q, 4.5f * u, IM_COL32(20, 20, 20, 255));
      }
    } else {
      // The other views show where the point is.
      dl->AddCircleFilled(q, 2.5f * u, IM_COL32(255, 255, 255, 230));
      dl->AddCircle(q, 3.5f * u, IM_COL32(20, 20, 20, 200));
    }
  }
  if (hovered && hoverSnap_.snapped && hoverSnap_.from3d) {
    ImVec2 t;
    if (proj(*hoverSnap_.from3d, t) && proj(hoverSnap_.at, q)) dl->AddLine(t, q, IM_COL32(255, 255, 255, 230), u);
  }
  if (hovered) drawTips(v, dl, ImGui::GetIO().MousePos);
  if (hovered && hoverSnap_.snapped && proj(hoverSnap_.at, q)) {
    dl->AddRect({q.x - 5 * u, q.y - 5 * u}, {q.x + 5 * u, q.y + 5 * u}, IM_COL32(255, 255, 255, 255), 0.0f, 0, 2.0f * u);
    dl->AddRect({q.x - 6 * u, q.y - 6 * u}, {q.x + 6 * u, q.y + 6 * u}, IM_COL32(0, 0, 0, 255), 0.0f, 0, u);
    ImVec2 ts = ImGui::CalcTextSize(hoverSnap_.kind.c_str());
    const ImVec2 to{q.x + float(prefs_.tipX) * u, q.y + float(prefs_.tipY) * u};
    if (prefs_.tipOsnap) {
      dl->AddRectFilled({to.x - 3 * u, to.y - 2 * u}, {to.x + 3 * u + ts.x, to.y + 2 * u + ts.y}, IM_COL32(255, 255, 255, 215), 2.0f);
      dl->AddText(to, IM_COL32(20, 20, 20, 255), hoverSnap_.kind.c_str());
    }
  }
  dl->PopClipRect();
}

// ---- live previews ----------------------------------------------------------------------------

void App::addMoved(std::vector<render::OverlayLine>& out, const std::vector<ObjectId>& ids,
                   const std::function<Vec3(const Vec3&)>& map, Color c) const {
  std::size_t budget = 24000;
  for (auto id : ids) {
    auto it = cache_.entries().find(refObject(id));
    if (it == cache_.entries().end() || !it->second.ready) continue;
    const auto lines = cache_.lines(it->second);
    const DisplayMesh& m = *lines;
    std::size_t n = 0;
    for (auto& pl : m.edgePolylines) n += pl.size();
    if (n > budget || n == 0) {
      // Too heavy to redraw every frame (or a point): its box stands in.
      const BBox& b = m.box;
      if (!b.valid()) continue;
      Vec3 k[8];
      for (int i = 0; i < 8; ++i)
        k[i] = map({i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z});
      for (int i = 0; i < 8; ++i)
        for (int e = 1; e < 8; e <<= 1)
          if (!(i & e)) out.push_back({k[i], k[i | e], c});
      continue;
    }
    budget -= n;
    for (auto& pl : m.edgePolylines) {
      Vec3 prev;
      for (std::size_t i = 0; i < pl.size(); ++i) {
        Vec3 q = map(pl[i]);
        if (i) out.push_back({prev, q, c});
        prev = q;
      }
    }
  }
}

// ---- dragging objects -------------------------------------------------------------------------

// A press on an object with no command running may become a drag.
void App::armObjectDrag(ViewPanel& v, int index, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(5 * uiPx()));
  if (analysisDoc_ && hit.id && realId(hit.id) != hit.id) hit.id = realId(hit.id), hit.face = hit.edge = 0;
  if (!hit) return;
  auto o = doc_.get(hit.id);
  if (!o || !selectable(*o)) return;
  // Alt before the press, or the option in the settings, and always among steel as in Tekla: a drag from something not picked is a selection box.
  if ((dragSelectedOnly_ || altDown() || persona_ == Persona::Structural) && !doc_.selection().count(hit.id)) return;
  objDrag_ = ObjDrag{};
  objDrag_.view = index;
  objDrag_.hit = hit.id;
  // Take hold of an object snap if one is under the cursor, else of the object itself.
  SnapSettings s = snaps_;
  s.references = persona_ == Persona::Structural;
  s.osnap = snaps_.osnap != altDown();
  s.radiusPx = snaps_.radiusPx * uiPx();
  s.apparent = prefs_.snapApparent;
  if (prefs_.projectParallelOnly && v.cam.perspective()) s.project = false;
  SnapResult r;
  if (s.osnap) r = snap(doc_, cache_, v.cam, mx, my, pw, ph, s);
  if (!r.snapped) {
    s.osnap = s.near = true;
    for (auto& n : snapNames()) s.*(n.flag) = false;
    s.near = true;
    s.hideBehind = false;
    if (auto on = hitObject(cache_, v.cam.rayAt(mx, my, pw, ph), hit.id)) r.point = *on, r.snapped = true;
    else r = snap(doc_, cache_, v.cam, mx, my, pw, ph, s);
  }
  if (!r.snapped) return;
  objDrag_.base = r.point;
  objDrag_.armed = true;
}

void App::startObjectDrag() {
  objDrag_.active = true;
  objDrag_.copy = dragCopies_;
  if (!doc_.selection().count(objDrag_.hit)) doc_.selectOnly(withGroups({objDrag_.hit}));
  objDrag_.ids.assign(doc_.selection().begin(), doc_.selection().end());
}

void App::updateObjectDrag() {
  // Ctrl lifts the objects square to the construction plane from where they are.
  bool ctrl = ImGui::GetIO().KeyCtrl;
  if (ctrl && !aids_.elevator) {
    aids_.elevator = hoverSnap_.point;
    aids_.elevatorAxis = views_[objDrag_.view].cam.cplane().normal();
    objDrag_.lift = true;
  } else if (!ctrl && objDrag_.lift) {
    aids_.elevator.reset();
    objDrag_.lift = false;
  }
  if (altTapped_) objDrag_.copy = !objDrag_.copy;
  Vec3 d = (hoverSnap_.point - objDrag_.base) * (hoverSnap_.snapped ? 1 : dragStrength_ / 100);
  // A typed angle holds the direction in the construction plane, a typed distance the length.
  if (objDrag_.angle) {
    const Plane cp = views_[objDrag_.view].cam.cplane();
    const double a = *objDrag_.angle * 3.14159265358979323846 / 180;
    const Vec3 way = cp.xAxis * std::cos(a) + cp.yAxis * std::sin(a);
    d = way * d.dot(way);
  }
  if (objDrag_.length && d.length() > 1e-12) d = d.normalized() * *objDrag_.length;
  objDrag_.delta = d;
}

// While objects are dragged, a number and Enter hold the distance, <45 and Enter the angle.
bool App::objectDragKeys() {
  if (!objDrag_.active) return false;
  ImGuiIO& io = ImGui::GetIO();
  for (ImWchar c : io.InputQueueCharacters)
    if (c < 128 && c != ' ' && std::isprint(int(c))) objDrag_.typing += char(c);
  io.InputQueueCharacters.resize(0);
  const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false);
  if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !objDrag_.typing.empty()) objDrag_.typing.pop_back();
  if (!enter) return true;
  const bool angle = !objDrag_.typing.empty() && objDrag_.typing[0] == '<';
  const std::string text = objDrag_.typing.substr(angle ? 1 : 0);
  objDrag_.typing.clear();
  double value = 0;
  char* end = nullptr;
  if (text.empty()) (angle ? objDrag_.angle : objDrag_.length).reset();
  else if (angle) {
    value = std::strtod(text.c_str(), &end);
    if (*end) return print("Type a number"), true;
    objDrag_.angle = value;
  } else if (parseLengthText(text, doc_.state().units, value)) {
    objDrag_.length = value;
  } else {
    return print("Type a number"), true;
  }
  updateObjectDrag();
  if (!text.empty()) print((angle ? "Angle held at " : "Distance held at ") + text + ". Release to move.");
  return true;
}

void App::finishObjectDrag() {
  ObjDrag d = objDrag_;
  objDrag_ = ObjDrag{};
  if (d.delta.length() < 1e-9) return;
  moveObjects(d.ids, d.delta, d.copy || altDown(), true);
}

// Move or copy objects by a vector as one undo step, and leave the result selected.
bool App::moveObjects(const std::vector<ObjectId>& ids, const Vec3& delta, bool copy, bool say) {
  CommandSession s(doc_, [&](const std::string& m) {
    if (say) print(m);
  });
  s.cplane = Plane::worldXY();
  s.setScripted(true);  // not the user's last options (Vertical, Copy), and nothing remembered from here
  doc_.selectOnly(ids);
  s.start(copy ? "Copy" : "Move");
  if (s.currentInput() && s.currentInput()->kind == InputKind::Objects) {
    s.feedObjects(ids);
    s.enter();
  }
  s.feedPoint({0, 0, 0});
  s.feedPoint(delta);
  if (s.status() == CommandSession::Status::Collecting) s.enter();  // Copy would go on to the next copy
  if (s.status() != CommandSession::Status::Done) {
    if (s.status() == CommandSession::Status::Collecting) s.cancel();
    print("Those objects could not be moved");
    return false;
  }
  doc_.selectOnly(copy ? s.lastCreated() : ids);
  if (say) {
    char b[96];
    std::snprintf(b, sizeof b, "%s %zu object%s by %.3f %s", copy ? "Copied" : "Moved", ids.size(),
                  ids.size() == 1 ? "" : "s", delta.length(), unitName(doc_.state().units));
    print(b);
  }
  return true;
}

// Alt+arrow keys: move the selection a step along the construction plane.
void App::nudge(double right, double up, double out) {
  const Plane cp = views_[activeView_].cam.cplane();
  ImGuiIO& io = ImGui::GetIO();
  // Steps are in the file's own units: 1 is a millimetre in a millimetre file and an inch in an inch one.
  const double step = nudgeStep_[io.KeyCtrl ? 1 : io.KeyShift ? 2 : 0];
  auto said = [&] {
    char text[64];
    std::snprintf(text, sizeof text, "Nudged %g %s", step, unitName(doc_.state().units));
    print(text);
  };
  if (!cpSel_.empty() && prefs_.nudgeAlong >= 3) return moveControlPointsAlong(right, up, out, step), said();
  Vec3 x = cp.xAxis, y = cp.yAxis, z = cp.normal();
  if (prefs_.nudgeAlong == 1) x = {1, 0, 0}, y = {0, 1, 0}, z = {0, 0, 1};
  if (prefs_.nudgeAlong == 2) {
    const render::Camera& cam = views_[activeView_].cam;
    x = cam.right(), y = cam.up(), z = cam.forward() * -1.0;
  }
  Vec3 d = (x * right + y * up + z * out) * step;
  if (!cpSel_.empty()) return moveControlPointsBy(d, false), said();
  if (gumballOnParts()) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(d.x, d.y, d.z));
    changeParts("Nudge", [&](const Vec3& p) { return p + d; }, t);
    return said();
  }
  if (doc_.selection().empty()) return;
  moveObjects({doc_.selection().begin(), doc_.selection().end()}, d, false, false);
  said();
}

// ---- parts of objects ---------------------------------------------------------------------------

// Ctrl+Shift+click picks a face, an edge or a mesh vertex; commands that take them start with it.
void App::pickSubObject(const render::PickHit& hit) {
  auto o = doc_.get(hit.id);
  if (!o || !selectable(*o) || (hit.edge <= 0 && hit.face <= 0)) return;
  const bool vertex = hit.vertex > 0, edge = !vertex && hit.edge > 0;
  if (o->kind() == GeomKind::Curve || (selFilter_.on && !vertex && !(edge ? selFilter_.edges : selFilter_.faces)) || (selFilter_.on && vertex && !selFilter_.vertices)) return;
  ObjectId ref = vertex ? vertexRef(hit.id, hit.vertex) : edge ? edgeRef(hit.id, hit.edge) : faceRef(hit.id, hit.face);
  doc_.clearSelection();
  auto it = std::find(subSel_.begin(), subSel_.end(), ref);
  if (it != subSel_.end()) {
    subSel_.erase(it);
  } else {
    subSel_.push_back(ref);
    const bool mesh = o->kind() == GeomKind::Mesh;
    if (o->subd) return print(std::string(vertex ? "Point " : edge ? "Edge " : "Face ") + std::to_string(refEdge(ref)) + " of SubD " + std::to_string(hit.id) + (vertex ? " picked. Drag the gumball to shape it." : edge ? " picked. Drag the gumball, or use Crease, Bevel, InsertEdge, SelEdgeLoop." : " picked. Drag the gumball, or use Inset, ExtrudeSubD, Delete."));
    print(std::string(vertex ? "Vertex " : edge ? "Edge " : "Face ") + std::to_string(refEdge(ref)) + " of object " + std::to_string(hit.id) + " picked. " +
          (mesh ? (vertex ? "WeldVertices, CollapseMeshVertex and others use it." : edge ? "WeldEdge, SwapMeshEdge, FillMeshHole and others use it."
                                                                                       : "Delete, ExtractMeshFaces, ExtrudeMesh and others use it.")
                : edge ? "FilletEdge, ChamferEdge, DupEdge and others use it." : "MoveFace, ExtractSrf and others use it."));
  }
}

// The faces, or the edges, or the corners in a box.
std::vector<ObjectId> App::partsIn(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph, bool crossing, bool faces,
                                   bool edges, bool corners) {
  std::vector<ObjectId> found;
  if (x1 < x0) std::swap(x0, x1);
  if (y1 < y0) std::swap(y0, y1);
  auto inside = [&](const Vec3& p) {
    double x, y;
    return v.cam.project(p, pw, ph, x, y) && x >= x0 && x <= x1 && y >= y0 && y <= y1;
  };
  // Inside means all of it for a box dragged left to right, any of it for one dragged right to left.
  auto taken = [&](const std::vector<Vec3>& pts) {
    if (pts.empty()) return false;
    for (auto& p : pts)
      if (inside(p) == crossing) return crossing;
    return !crossing;
  };
  auto add = [&](ObjectId ref) { found.push_back(ref); };
  for (auto id : rectSelect(v, x0, y0, x1, y1, pw, ph, true)) {
    const auto o = doc_.get(id);
    if (!o || !selectable(*o) || o->kind() == GeomKind::Curve || o->block || o->annotation) continue;
    if (const auto m = o->subd ? nullptr : mesh::of(o->shape)) {
      const auto t = mesh::topologyOf(o->shape);
      if (faces) {
        for (std::size_t i = 0; i < m->f.size(); ++i) {
          std::vector<Vec3> p;
          for (int k = 0; k < m->f[i].size(); ++k) p.push_back(m->v[std::size_t(m->f[i][k])]);
          if (taken(p)) add(faceRef(id, int(i) + 1));
        }
      } else if (edges) {
        for (std::size_t i = 0; i < t->edges.size(); ++i)
          if (taken({m->v[std::size_t(t->first[std::size_t(t->edges[i].a)])], m->v[std::size_t(t->first[std::size_t(t->edges[i].b)])]})) add(edgeRef(id, int(i) + 1));
      } else if (corners) {
        for (int i = 0; i < t->count(); ++i)
          if (inside(m->v[std::size_t(t->first[std::size_t(i)])])) add(vertexRef(id, i + 1));
      }
      continue;
    }
    if (!faces && !edges) continue;
    auto along = [&](const TopoDS_Shape& s, std::vector<Vec3>& p) {
      for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
        if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) continue;
        BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
        for (int k = 0; k <= 12; ++k) {
          const gp_Pnt q = c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * k / 12);
          p.push_back({q.X(), q.Y(), q.Z()});
        }
      }
    };
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(o->shape, faces ? TopAbs_FACE : TopAbs_EDGE, all);
    for (int i = 1; i <= all.Extent(); ++i) {
      std::vector<Vec3> p;
      along(all(i), p);
      if (taken(p)) add(faces ? faceRef(id, i) : edgeRef(id, i));
    }
  }
  return found;
}

void App::pickSubObjectsIn(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph, bool crossing) {
  int added = 0;
  for (auto ref : partsIn(v, x0, y0, x1, y1, pw, ph, crossing, !selFilter_.on || selFilter_.faces, !selFilter_.on || selFilter_.edges, !selFilter_.on || selFilter_.vertices))
    if (std::find(subSel_.begin(), subSel_.end(), ref) == subSel_.end()) subSel_.push_back(ref), ++added;
  if (added) doc_.clearSelection();
  print(added ? std::to_string(added) + (added == 1 ? " part" : " parts") + " picked in the box" : "No faces, edges or vertices in the box");
}

ObjectId App::meshVertexAt(const ViewPanel& v, ObjectId id, double mx, double my, std::uint32_t pw, std::uint32_t ph, double reach) const {
  auto e = cache_.entries().find(id);
  if (e == cache_.entries().end() || !e->second.ready) return kNoObject;
  const auto* soft = softVertices(id);
  const auto lines = cache_.lines(e->second);
  const auto& pts = soft ? *soft : lines->meshVertices;
  const Vec3 eye = v.cam.eye();
  double best = reach, depth = 1e300;
  int at = 0;
  // In a shaded view a vertex the mesh itself hides is not there to be picked.
  const auto o = doc_.get(id);
  const auto whole = o && (v.opt.shaded || v.opt.rendered) ? mesh::of(o->shape) : nullptr;
  std::vector<std::array<int, 3>> tris;
  if (whole) tris = mesh::triangles(*whole);
  auto hidden = [&](const Vec3& p) {
    if (!whole) return false;
    const Vec3 way = v.cam.perspective() ? (p - eye).normalized() : v.cam.forward().normalized();
    const double reachTo = v.cam.perspective() ? (p - eye).length() : (p - eye).dot(way);
    const Vec3 from = p - way * reachTo;
    const double clear = reachTo * (1 - 1e-4);
    for (auto& t : tris) {
      const Vec3 a = whole->v[std::size_t(t[0])], u = whole->v[std::size_t(t[1])] - a, w = whole->v[std::size_t(t[2])] - a;
      const Vec3 h = way.cross(w);
      const double det = u.dot(h);
      if (std::abs(det) < 1e-12) continue;
      const Vec3 s = from - a, q = s.cross(u);
      const double bu = s.dot(h) / det, bv = way.dot(q) / det, along = w.dot(q) / det;
      if (bu >= 0 && bv >= 0 && bu + bv <= 1 && along > 0 && along < clear) return true;
    }
    return false;
  };
  for (std::size_t i = 0; i < pts.size(); ++i) {
    double sx, sy;
    if (!v.cam.project(pts[i], pw, ph, sx, sy)) continue;
    if (std::hypot(sx - mx, sy - my) >= reach + 1 || hidden(pts[i])) continue;
    const double d = std::hypot(sx - mx, sy - my), z = (pts[i] - eye).length();
    if (d < best - 1 || (d < best + 1 && z < depth && d < reach)) best = std::min(best, d), depth = z, at = int(i) + 1;
  }
  return at ? vertexRef(id, at) : kNoObject;
}

void App::feedSubObjects() {
  if (subSel_.empty() || session_.status() != CommandSession::Status::Collecting) return;
  auto* in = session_.currentInput();
  if (!in || in->kind != InputKind::Objects) return;
  using Part = InputSpec::MeshPart;
  std::vector<ObjectId> use;
  for (auto r : subSel_) {
    auto o = doc_.get(refObject(r));
    if (!o) continue;
    const Part p = isFaceRef(r) ? Part::Face : isVertexRef(r) ? Part::Vertex : Part::Edge;
    if (in->takesParts || (o->kind() == GeomKind::Mesh ? in->meshPart == p : isFaceRef(r) ? in->acceptFaces : isEdgeRef(r) && in->acceptEdges)) use.push_back(r);
  }
  if (use.empty()) return;
  subSel_.clear();
  auto before = session_.answered();
  session_.feedObjects(use);
  if (session_.answered() == before) session_.enter();
}

void App::drawSubObjects(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                         std::uint32_t ph) {
  std::erase_if(subSel_, [&](ObjectId r) {
    auto e = cache_.entries().find(refObject(r));
    return !doc_.get(refObject(r)) || e == cache_.entries().end() || !e->second.ready;
  });
  // By object, with what is being given to the running command.
  struct Picked {
    std::unordered_set<int> faces, edges, vertices;
  };
  std::map<ObjectId, Picked> by;
  auto put = [&](ObjectId r) {
    auto& p = by[refObject(r)];
    (isFaceRef(r) ? p.faces : isVertexRef(r) ? p.vertices : p.edges).insert(refEdge(r));
  };
  for (auto r : subSel_) put(r);
  for (auto r : session_.pendingObjects())
    if (isSubRef(r)) put(r);
  for (auto& [id, k] : by) {
    auto e = cache_.entries().find(id);
    if (e == cache_.entries().end() || !e->second.ready) continue;
    const auto whole = k.faces.empty() ? cache_.lines(e->second) : cache_.mesh(e->second);
    const DisplayMesh& m = *whole;
    auto proj = [&](const Vec3& p, ImVec2& out) {
      double sx, sy;
      if (!v.cam.project(p, pw, ph, sx, sy)) return false;
      out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
      return true;
    };
    auto at = [&](const float* p) { return m.origin + Vec3{p[0], p[1], p[2]}; };
    // More than this many triangles would slow the drawing down; the rest are picked all the same.
    std::size_t left = 20000;
    if (!k.faces.empty())
      for (std::size_t t = 0; t < m.triangleFace.size() && left; ++t) {
        if (!k.faces.count(int(m.triangleFace[t]))) continue;
        ImVec2 q[3];
        bool ok = true;
        for (int c = 0; c < 3; ++c) ok = ok && proj(at(&m.positions[3 * m.indices[3 * t + std::size_t(c)]]), q[c]);
        if (ok) dl->AddTriangleFilled(q[0], q[1], q[2], IM_COL32(255, 210, 0, 110)), --left;
      }
    if (!k.edges.empty())
      for (std::size_t s = 0; s < m.segmentEdge.size() && left; ++s) {
        if (!k.edges.count(int(m.segmentEdge[s]))) continue;
        ImVec2 a, b;
        if (proj(at(&m.edgePoints[6 * s]), a) && proj(at(&m.edgePoints[6 * s + 3]), b)) dl->AddLine(a, b, IM_COL32(255, 200, 0, 255), 4.0f * uiPx()), --left;
      }
    const auto* soft = softVertices(id);
    const auto& pts = soft ? *soft : m.meshVertices;
    for (int i : k.vertices) {
      ImVec2 a;
      if (left && i >= 1 && i <= int(pts.size()) && proj(pts[std::size_t(i) - 1], a))
        dl->AddCircleFilled(a, 4.0f * uiPx(), IM_COL32(255, 200, 0, 255)), --left;
    }
  }
}

// ---- clipboard --------------------------------------------------------------------------------

namespace {
constexpr const char* kClipMark = "SHILPI-OBJECTS\n";
}  // namespace

void App::copyToClipboard() {
  if (doc_.selection().empty()) return print("Select objects first, then copy them");
  clipboard_.clear();
  clipFrom_ = doc_.state();
  for (auto id : doc_.selection()) {
    auto o = doc_.get(id);
    if (!o) continue;
    ClipItem c;
    c.object = *o;
    if (auto* l = doc_.layer(o->layer)) c.layer = *l;
    clipboard_.push_back(std::move(c));
  }
  // Onto the system's clipboard too, so that another Design Studio window can paste them.
  try {
    Document other;
    other.editState("Copy", [&](Document::State& s) {
      s = clipFrom_;
      std::vector<ObjectId> rest;
      for (const auto& [id, o] : s.objects)
        if (!doc_.selection().count(id)) rest.push_back(id);
      for (ObjectId id : rest) s.objects.erase(id);
      s.blockEdit.reset();
    });
    clipText_ = kClipMark + io::toAkrString(other);
    ImGui::SetClipboardText(clipText_.c_str());
  } catch (const std::exception& e) {
    print(std::string("Copied for this window only: ") + e.what());
  }
  print("Copied " + std::to_string(clipboard_.size()) + " object" + (clipboard_.size() == 1 ? "" : "s"));
}

// What another Design Studio window copied last, if the system's clipboard holds that.
void App::takeSystemClipboard() {
  const char* text = ImGui::GetClipboardText();
  if (!text || std::strncmp(text, kClipMark, std::strlen(kClipMark)) != 0 || clipText_ == text) return;
  try {
    Document other;
    io::fromAkrString(other, text + std::strlen(kClipMark));
    std::vector<ClipItem> items;
    for (auto id : other.objectIds()) {
      ClipItem c;
      c.object = *other.get(id);
      if (auto* l = other.layer(c.object.layer)) c.layer = *l;
      items.push_back(std::move(c));
    }
    if (items.empty()) return;
    clipboard_ = std::move(items);
    clipFrom_ = other.state();
    clipText_ = text;
  } catch (const std::exception& e) {
    print(std::string("Could not read what was copied: ") + e.what());
  }
}

void App::pasteFromClipboard() {
  takeSystemClipboard();
  if (clipboard_.empty()) return print("Nothing copied yet (Ctrl+C copies the selected objects)");
  // Copied in a file of another unit: everything copied is brought to this one's first, the size it was,
  // and stays in it for the next paste.
  const LengthUnit unit = doc_.state().units;
  if (clipFrom_.units != unit) {
    try {
      Document other;
      other.editState("Paste", [&](Document::State& s) {
        s = clipFrom_;
        s.objects.clear();
        s.blockEdit.reset();
      });
      std::vector<ObjectId> as;
      {
        Transaction all(other, "Paste");   // one step, so that what measures the others still does
        for (auto& c : clipboard_) as.push_back(other.add(c.object));
      }
      units::change(other, unit, true);
      std::vector<Object> now;
      for (auto id : as) now.push_back(*other.get(id));
      for (std::size_t i = 0; i < now.size(); ++i) clipboard_[i].object = std::move(now[i]);
      clipFrom_ = other.state();
    } catch (const std::exception& e) {
      return print(std::string("Could not bring what was copied to this file's unit: ") + e.what());
    }
  }
  Transaction tx(doc_, "Paste");
  std::vector<ObjectId> made;
  std::map<int, int> blockIds;
  std::map<std::string, std::string> groups;  // pasted objects get groups of their own
  for (auto& c : clipboard_) {
    Object o = c.object;   // keeps the number it had, for dimensions and areas copied with it to find it by
    o.history.reset();
    o.layer = blocks::bringLayer(doc_, clipFrom_, c.layer.id);   // by its full path, with its looks
    if (o.block) {
      const int was = o.block->block;
      o.block->block = blocks::bring(doc_, clipFrom_, was, blockIds);
      if (o.block->block != was) o.shape = blocks::use(doc_, o.block->block, o.block->at).shape;
    }
    for (auto& g : o.groups) {
      auto& n = groups[g];
      if (n.empty()) {
        bool taken = true;
        for (int k = 2; taken; ++k) {
          n = g + " " + std::to_string(k);
          taken = false;
          for (auto& [id, x] : doc_.state().objects)
            if (std::find(x->groups.begin(), x->groups.end(), n) != x->groups.end()) taken = true;
        }
      }
      g = n;
    }
    made.push_back(doc_.add(std::move(o)));
  }
  doc_.setLastCreated(made);
  doc_.selectOnly(made);
  print("Pasted " + std::to_string(made.size()) + " object" + (made.size() == 1 ? "" : "s") + " in place");
}

// Where on an object a click fell: on the face under the cursor, else the nearest place on its lines.
std::optional<Vec3> App::pickPoint(const ViewPanel& v, const render::PickHit& hit, double mx, double my, double pw, double ph) const {
  if (hit.face > 0 && !hit.edge)
    if (auto p = hitObject(cache_, v.cam.rayAt(mx, my, pw, ph), hit.id)) return p;
  auto it = cache_.entries().find(hit.id);
  if (it == cache_.entries().end() || !it->second.ready) return std::nullopt;
  std::optional<Vec3> best;
  double d = 1e300;
  const auto lines = cache_.lines(it->second);
  for (auto& l : lines->edgePolylines)
    for (std::size_t i = 1; i < l.size(); ++i) {
      double ax, ay, bx, by;
      if (!v.cam.project(l[i - 1], pw, ph, ax, ay) || !v.cam.project(l[i], pw, ph, bx, by)) continue;
      const double dx = bx - ax, dy = by - ay, n = dx * dx + dy * dy;
      const double t = n > 0 ? std::clamp(((mx - ax) * dx + (my - ay) * dy) / n, 0.0, 1.0) : 0;
      const double q = std::hypot(ax + dx * t - mx, ay + dy * t - my);
      if (q < d) d = q, best = l[i - 1] + (l[i] - l[i - 1]) * t;
    }
  return best;
}
void App::sayPick(const ViewPanel& v, ObjectId ref, const render::PickHit& hit, double mx, double my, double pw, double ph) {
  if (auto p = pickPoint(v, hit, mx, my, pw, ph)) session_.pickedAt(ref, *p);
}

std::optional<std::pair<ObjectId, Vec3>> App::pickFor(const ViewPanel& v, const std::function<bool(const Object&)>& wanted, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  auto fits = [&](ObjectId id) {
    auto o = doc_.get(id);
    return o && selectable(*o) && wanted(*o);
  };
  // On its face where the ray meets one, else on the nearest of its lines.
  auto place = [&](ObjectId id) {
    render::PickHit h;
    h.id = id, h.face = 1;
    return pickPoint(v, h, mx, my, pw, ph);
  };
  const auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(5 * uiPx()));
  if (const ObjectId id = realId(hit.id); hit && fits(id))
    if (auto p = place(id)) return std::pair{id, *p};
  // Something else is in front: the nearest of those behind it that will do.
  std::optional<std::pair<ObjectId, Vec3>> best;
  double depth = 1e300;
  const Vec3 eye = v.cam.eye(), look = v.cam.forward();
  for (auto id : rectSelect(v, mx - 5, my - 5, mx + 5, my + 5, pw, ph, true)) {
    if (!fits(id)) continue;
    const auto p = place(id);
    if (!p) continue;
    if (const double z = (*p - eye).dot(look); z < depth) depth = z, best = {id, *p};
  }
  return best;
}

bool App::giveObjects(const std::vector<ObjectId>& ids, bool off) {
  auto done = session_.pickObjects(ids, off);
  if (off && done.empty())  // Ctrl on any part of an object that is in the list whole
    for (auto id : ids)
      if (isSubRef(id)) done = session_.pickObjects({refObject(id)}, true);
  if (session_.status() != CommandSession::Status::Collecting) return !done.empty();  // it ran: what it made is selected
  const auto& left = session_.pendingObjects();
  for (auto id : done) {
    const ObjectId whole = refObject(id);
    if (isSubRef(id) && !off) continue;   // an edge or a face lights up alone (drawSubObjects)
    if (!off && !doc_.selection().count(whole)) pickedFor_.push_back(whole);
    if (off && std::any_of(left.begin(), left.end(), [&](ObjectId l) { return refObject(l) == whole; })) continue;
    doc_.select(whole, !off);
  }
  return !done.empty();
}

// ---- zoom window ------------------------------------------------------------------------------

void App::zoomToRect(ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph) {
  double w = std::abs(x1 - x0), h = std::abs(y1 - y0);
  if (w < 4 || h < 4 || v.locked) return;
  saveView(v);
  v.cam.pan(pw / 2.0 - (x0 + x1) / 2, ph / 2.0 - (y0 + y1) / 2, ph);
  v.cam.zoom(std::max(w / pw, h / ph));
}

}  // namespace ak::app
