// SmartTrack on the Model screen: remembering points (by resting on a snap, or a tap of
// Ctrl), holding the cursor on the lines through them and on guides, distances typed along
// those lines, and drawing them. The lines themselves are worked out in akriti/tracking.hpp.
#include "app.hpp"

#include <akriti/geometry.hpp>
#include <akriti/snapgeom.hpp>
#include <akriti/units.hpp>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <gp_Pnt.hxx>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace ak::app {

namespace {
bool sameAs(const Vec3& a, const Vec3& b) { return (a - b).length() < 1e-9; }
}  // namespace

// The directions of the curves and edges that pass through a point.
std::vector<Vec3> App::tangentsNear(const Vec3& p) const {
  std::vector<Vec3> out;
  for (auto& [id, e] : cache_.entries()) {
    if (!e.ready || !e.box.valid()) continue;
    const BBox& b = e.box;
    const double pad = 1e-6 + 1e-3 * b.diagonal();
    if (p.x < b.min.x - pad || p.x > b.max.x + pad || p.y < b.min.y - pad || p.y > b.max.y + pad || p.z < b.min.z - pad || p.z > b.max.z + pad) continue;
    auto o = doc_.get(id);
    if (!o || o->annotation || o->kind() == GeomKind::Mesh || !doc_.isVisible(*o)) continue;
    for (const Vec3& t : snapgeom::tangentsAt(o->shape, p, 1e-3))
      if (std::none_of(out.begin(), out.end(), [&](const Vec3& u) { return std::abs(u.dot(t)) > 1 - 1e-9; })) out.push_back(t);
    if (out.size() >= 4) break;
  }
  return out;
}

// Once a frame: what gets remembered.
void App::trackFrame() {
  if (!pointWanted()) {
    tracked_.clear(), smartSeen_.reset(), lastTangents_.clear(), heldBy_ = {};
    return;
  }
  if (!smartTrack_) return;
  const double now = ImGui::GetTime();
  // A tap of Ctrl remembers the place under the cursor, wherever it is; two taps forget all.
  if (ctrlTapped_ && hoverValid_) {
    if (now - ctrlTapAt_ < 0.5) tracked_.clear(), ctrlTapAt_ = -1;
    else tracked_.add({hoverSnap_.point, tangentsNear(hoverSnap_.point)}, track_.maxPoints), ctrlTapAt_ = now;
    lastActive_ = now;
  }
  // Resting on an end, a point, a middle, a centre or a vertex remembers it.
  std::string kind = hoverSnap_.kind;
  if (kind.rfind("Projected ", 0) == 0) kind = kind.substr(10);
  const bool on = hoverValid_ && hoverSnap_.snapped && heldBy_.lines.empty() && tracking::restingCaptures(kind);
  if (!on || !smartSeen_ || !sameAs(*smartSeen_, hoverSnap_.at))
    smartSeen_ = on ? std::optional<Vec3>(hoverSnap_.at) : std::nullopt, smartSince_ = now;
  else if (smartSince_ > 0 && (now - smartSince_) * 1000 >= track_.delayMs) {
    smartSince_ = 0;
    tracked_.add({*smartSeen_, tangentsNear(*smartSeen_)}, track_.maxPoints);
  }
  if (smartSeen_ && smartSince_ > 0) lastActive_ = now;
}

// Holds the cursor on a tracked point, on a tracking line or guide near it on screen, or where
// two of them (or one and a curve) cross. Alt held: no tracking and no guides.
bool App::holdOnLines(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  heldBy_ = {};
  if (!smartTrack_ || ImGui::GetIO().KeyAlt) return false;
  const Plane cp = v.cam.cplane();
  std::vector<tracking::Point> pts = tracked_.all();
  if (track_.cplaneOrigin) pts.push_back({cp.origin, {}});
  const std::vector<tracking::Point> snapTo = pts;  // the last point is not one to land on
  const auto base = trackBase();
  int baseAt = -1;
  if (base && (track_.smartOrtho || (track_.smartTangents && !lastTangents_.empty()))) {
    baseAt = int(pts.size());
    pts.push_back({*base, track_.smartTangents ? lastTangents_ : std::vector<Vec3>{}});
  }
  auto lines = tracking::lines(pts, cp, snaps_.orthoAngle, track_);
  if (!track_.smartOrtho && baseAt >= 0)
    std::erase_if(lines, [&](const tracking::Line& l) { return l.point == baseAt && l.kind == tracking::Line::Kind::Ortho; });
  for (auto& [a, d] : guides()) lines.push_back({a, d.normalized(), -1, tracking::Line::Kind::Guide});
  if (lines.empty() && snapTo.empty()) return false;

  const double reach = snaps_.radiusPx * uiPx();
  const tracking::Project project = [&](const Vec3& p, double& sx, double& sy) { return v.cam.project(p, pw, ph, sx, sy); };
  const render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  const auto h = tracking::hold(lines, snapTo, ray.origin, ray.dir, mx, my, reach, project);
  if (!h) return false;
  heldBy_.point = h->point;
  for (int i : h->lines) {
    const tracking::Line& l = lines[std::size_t(i)];
    heldBy_.lines.push_back({l.at, l.at + l.dir});
    heldBy_.kinds.push_back(l.kind);
  }
  if (h->tracked >= 0) {
    heldBy_.kind = "SmartPoint";
    heldBy_.active = {snapTo[std::size_t(h->tracked)].at};
    heldBy_.lines.push_back({h->point, h->point});  // nothing to draw, but it is held
    heldBy_.kinds.push_back(tracking::Line::Kind::Ortho);
    return true;
  }
  for (int i : h->lines)
    if (lines[std::size_t(i)].point >= 0) heldBy_.active.push_back(lines[std::size_t(i)].at);
  if (h->lines.size() > 1) {
    heldBy_.kind = "Int";
    return true;
  }
  const tracking::Line line = lines[std::size_t(h->lines[0])];
  heldBy_.kind = line.kind == tracking::Line::Kind::Guide ? "Guide" : "Track";
  if (line.point >= 0) heldBy_.single = line;
  auto near = [&](const Vec3& p) {
    double sx, sy;
    return v.cam.project(p, pw, ph, sx, sy) && std::hypot(sx - mx, sy - my) <= reach;
  };
  // Square from the last point onto the line.
  if (snaps_.perpendicular && base) {
    const Vec3 foot = line.at + line.dir * (*base - line.at).dot(line.dir);
    if (!sameAs(foot, line.at) && near(foot)) heldBy_.point = foot, heldBy_.kind = "Perp";
  }
  // Where the line crosses the curve or edge under the cursor.
  if (snaps_.intersection) {
    const auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(reach), render::PickFirst::Edges);
    if (hit.id && hit.edge > 0)
      if (auto o = doc_.get(hit.id); o && !o->annotation) try {
          const TopoDS_Shape edge = snapgeom::edgeOf(o->shape, hit.edge);
          const double far = 4 * std::max({1.0, (line.at - h->point).length(), doc_.boundingBox().valid() ? doc_.boundingBox().diagonal() : 1.0});
          const Vec3 a = h->point - line.dir * far, b = h->point + line.dir * far;
          if (!edge.IsNull()) {
            const TopoDS_Shape straight = BRepBuilderAPI_MakeEdge(gp_Pnt(a.x, a.y, a.z), gp_Pnt(b.x, b.y, b.z)).Shape();
            if (auto x = snapgeom::intersection(straight, edge, h->point); x && near(*x)) heldBy_.point = *x, heldBy_.kind = "Int";
          }
        } catch (const std::exception&) {
        } catch (...) {
        }
  }
  return true;
}

// A distance, or r x,y,z, typed while the cursor is on a line from one tracked point is
// measured from that point. (With Alt held it is measured from the last point instead.)
bool App::typedTracking(const std::string& text) {
  if (!heldBy_.single || ImGui::GetIO().KeyAlt || !hoverValid_ || text.empty()) return false;
  const tracking::Line line = *heldBy_.single;
  const LengthUnit units = doc_.state().units;
  Vec3 p;
  if (text[0] == 'r' || text[0] == 'R' || text[0] == '@') {
    std::vector<double> v;
    std::stringstream in(text.substr(1));
    std::string part;
    while (std::getline(in, part, ',')) {
      double d;
      if (!parseLengthText(part, units, d)) return false;
      v.push_back(d);
    }
    if (v.size() < 2 || v.size() > 3) return false;
    const Plane cp = views_[std::size_t(activeView_)].cam.cplane();
    p = line.at + cp.xAxis * v[0] + cp.yAxis * v[1] + cp.normal() * (v.size() > 2 ? v[2] : 0.0);
  } else {
    double d;
    // Where a number is an answer of its own (a height, a radius) it is that.
    if (auto* in = session_.currentInput(); in && in->orNumber) return false;
    if (!parseLengthText(text, units, d) || d == 0) return false;
    p = tracking::along(line, heldBy_.point, d);
  }
  print(session_.prompt() + ": " + text + " from the tracked point");
  session_.feedPoint(p);
  return true;
}

void App::drawGuides(const ViewPanel& v, const std::function<void(const Vec3&, const Vec3&, unsigned, float)>& line) const {
  (void)v;
  // Guides show while a point is picked; the SmartTrack pane and Alt put them away.
  if (!smartTrack_ || !pointWanted() || ImGui::GetIO().KeyAlt) return;
  for (auto& [a, d] : guides()) line(a, d, ink(prefs_.colGuide, 190), 1);
}

// The remembered points (grey with a cross; blue while one sends out a line), the lines that
// hold the cursor, and the distance and angle from a tracked point.
void App::drawTracking(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale, std::uint32_t pw,
                       std::uint32_t ph) {
  if (!smartTrack_ || !pointWanted() || ImGui::GetIO().KeyAlt) return;
  const float u = uiPx();
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  const double near = 40 * v.cam.mmPerPixel(ph);
  for (std::size_t i = 0; i < heldBy_.lines.size(); ++i) {
    const auto& [a, b] = heldBy_.lines[i];
    const Vec3 d = b - a;
    ImVec2 s, t;
    if (d.length() < 1e-9 || !proj(a, s)) continue;
    if (!proj(a + d.normalized() * near, t) && !proj(a - d.normalized() * near, t)) continue;
    float dx = t.x - s.x, dy = t.y - s.y;
    const float len = std::hypot(dx, dy);
    if (len < 0.5f) continue;
    dx /= len, dy /= len;
    const auto kind = heldBy_.kinds[i];
    const ImU32 col = ink(kind == tracking::Line::Kind::Tangent || kind == tracking::Line::Kind::Perp ? prefs_.colTanPerp
                          : kind == tracking::Line::Kind::Guide                                      ? prefs_.colGuide
                                                                                                     : prefs_.colTracking,
                          235);
    const float far = (size.x + size.y) * 2 + std::hypot(s.x - p0.x, s.y - p0.y);
    if (!track_.dotted) {
      dl->AddLine({s.x - dx * far, s.y - dy * far}, {s.x + dx * far, s.y + dy * far}, col, u);
      continue;
    }
    // Only the dots inside the view: walk the part of the line that crosses it.
    const float mid = (p0.x + size.x / 2 - s.x) * dx + (p0.y + size.y / 2 - s.y) * dy;
    const float half = (size.x + size.y) / 2, step = 6 * u;
    for (float k = std::floor((mid - half) / step) * step; k < mid + half; k += step)
      dl->AddLine({s.x + dx * k, s.y + dy * k}, {s.x + dx * (k + 2 * u), s.y + dy * (k + 2 * u)}, col, 1.5f * u);
  }
  for (const auto& p : tracked_.all()) {
    ImVec2 t;
    if (!proj(p.at, t)) continue;
    const bool active = std::any_of(heldBy_.active.begin(), heldBy_.active.end(), [&](const Vec3& q) { return sameAs(q, p.at); });
    const ImU32 col = ink(active ? prefs_.colSmartActive : prefs_.colSmartPoint);
    dl->AddCircleFilled(t, 3.0f * u, col);
    dl->AddLine({t.x - 5 * u, t.y}, {t.x + 6 * u, t.y}, col, 1.5f * u);
    dl->AddLine({t.x, t.y - 5 * u}, {t.x, t.y + 6 * u}, col, 1.5f * u);
  }
  if (heldBy_.single && hoverValid_) {
    const auto [d, a] = tracking::polar(heldBy_.single->at, heldBy_.point, v.cam.cplane());
    char lab[64];
    std::snprintf(lab, sizeof lab, "%.6g < %.4g\xC2\xB0", d, a);
    ImVec2 m = ImGui::GetIO().MousePos;
    const ImVec2 ts = ImGui::CalcTextSize(lab);
    dl->AddRectFilled({m.x + 12 * u, m.y - 22 * u}, {m.x + 18 * u + ts.x, m.y - 18 * u + ts.y}, IM_COL32(255, 255, 255, 220), 2.0f);
    dl->AddText({m.x + 15 * u, m.y - 20 * u}, IM_COL32(20, 20, 20, 255), lab);
  }
}

// The SmartTrack settings, under Modeling Aids > Tracking.
bool App::trackingOptions() {
  bool changed = false;
  changed |= ImGui::Checkbox("SmartTrack and guides", &smartTrack_);
  ImGui::Indent();
  ImGui::SetNextItemWidth(120 * uiPx());
  float delay = float(track_.delayMs);
  if (ImGui::InputFloat("Rest on a snap this long to remember it (ms)", &delay, 0, 0, "%.0f"))
    track_.delayMs = std::clamp(double(delay), 0.0, 5000.0), changed = true;
  ImGui::SetNextItemWidth(120 * uiPx());
  if (ImGui::InputInt("Most points remembered", &track_.maxPoints)) track_.maxPoints = std::clamp(track_.maxPoints, 1, 40), changed = true;
  changed |= ImGui::Checkbox("Smart ortho: track from the last point", &track_.smartOrtho);
  changed |= ImGui::Checkbox("Smart tangents and perpendiculars", &track_.smartTangents);
  changed |= ImGui::Checkbox("Parallels (needs smart tangents)", &track_.parallels);
  changed |= ImGui::Checkbox("Keep points after a pick (semi-permanent)", &track_.semiPermanent);
  changed |= ImGui::Checkbox("Track from the construction plane's origin", &track_.cplaneOrigin);
  changed |= ImGui::Checkbox("Dotted lines", &track_.dotted);
  ImGui::Unindent();
  return changed;
}

// Kept with the other settings, under these names.
void App::modelAidSettings(const std::function<void(const char*, bool&)>& flag, const std::function<void(const char*, double&)>& number) {
  number("track.delay", track_.delayMs);
  double max = track_.maxPoints;
  number("track.max", max);
  track_.maxPoints = int(max);
  flag("track.smartortho", track_.smartOrtho);
  flag("track.tangents", track_.smartTangents);
  flag("track.parallels", track_.parallels);
  flag("track.semipermanent", track_.semiPermanent);
  flag("track.origin", track_.cplaneOrigin);
  flag("track.dotted", track_.dotted);
  flag("cplane.sticky", autoSticky_);
  flag("gumball.snappy", gumballSnappy_);
  flag("gumball.merge", gumballMerge_);
  flag("gumball.orbit", gumballOrbit_);
  flag("gumball.tips", gumballTips_);
  flag("gumball.move", gumballHandles_.move);
  flag("gumball.rotate", gumballHandles_.rotate);
  flag("gumball.scale", gumballHandles_.scale);
  flag("gumball.plane", gumballHandles_.plane);
  flag("gumball.extrude", gumballHandles_.extrude);
  flag("gumball.cut", gumballHandles_.cut);
  flag("gumball.menuball", gumballHandles_.menu);
  number("gumball.radius", gumballRadius_);
  number("gumball.strength", gumballStrength_);
  number("gumball.planeangle", gumballPlaneAngle_);
}

// The rest of the Gumball page of the options (GumballSettings).
bool App::gumballOptions() {
  bool changed = false;
  int way = int(gumballAlign_);
  static const char* ways[] = {"CPlane", "World", "Object", "View"};
  ImGui::SetNextItemWidth(160 * uiPx());
  if (ImGui::Combo("Aligned to", &way, ways, 4)) gumballAlign_ = GumballAlign(way), gumball_.turnedFor.clear(), gumball_.placedFor.clear(), changed = true;
  changed |= ImGui::Checkbox("Snappy dragging (object snaps)", &gumballSnappy_);
  changed |= ImGui::Checkbox("Merge faces after extrude", &gumballMerge_);
  changed |= ImGui::Checkbox("Rotate the view around the gumball", &gumballOrbit_);
  changed |= ImGui::Checkbox("Tips on the handles", &gumballTips_);
  auto slide = [&](const char* label, double& v, float lo, float hi) {
    float f = float(v);
    ImGui::SetNextItemWidth(160 * uiPx());
    if (ImGui::SliderFloat(label, &f, lo, hi, "%.0f")) v = f;
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
  };
  slide("Radius (pixels)", gumballRadius_, 40, 220);
  slide("Plane squares show within (degrees of face on)", gumballPlaneAngle_, 1, 90);
  slide("Drag strength (%)", gumballStrength_, 1, 100);
  ImGui::SeparatorText("Handles");
  changed |= ImGui::Checkbox("Move", &gumballHandles_.move);
  changed |= ImGui::Checkbox("Rotate", &gumballHandles_.rotate);
  changed |= ImGui::Checkbox("Scale", &gumballHandles_.scale);
  changed |= ImGui::Checkbox("Plane", &gumballHandles_.plane);
  changed |= ImGui::Checkbox("Extrude", &gumballHandles_.extrude);
  changed |= ImGui::Checkbox("Cut", &gumballHandles_.cut);
  changed |= ImGui::Checkbox("Menu ball", &gumballHandles_.menu);
  return changed;
}

}  // namespace ak::app
