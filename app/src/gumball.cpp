// The gumball on the Model screen: arrows move along an axis, arcs rotate about it,
// the small squares on the shafts scale (Shift for all three axes), the quarter
// squares between two axes move in that plane, the dots past the arrow tips extrude
// (or Ctrl-drag an arrow), and the centre square moves freely. Clicking a handle
// without dragging asks for a typed value. Every change runs as a normal command, so
// it is one undo step.
#include "app.hpp"
#include "materials_panel.hpp"

#include <akriti/geometry.hpp>

#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ak::app {

namespace {
constexpr double kPiG = 3.14159265358979323846;

// Closest parameter on the line (p, u) to the ray (o, d).
bool closestOnAxis(const Vec3& p, const Vec3& u, const Vec3& o, const Vec3& d, double& t) {
  Vec3 w0 = p - o;
  double a = u.dot(u), b = u.dot(d), c = d.dot(d), dd = u.dot(w0), e = d.dot(w0);
  double den = a * c - b * b;
  if (std::abs(den) < 1e-12) return false;
  t = (b * e - c * dd) / den;
  return true;
}
Vec3 rotateVec(const Vec3& v, const Vec3& axis, double deg) {
  double r = deg * kPiG / 180.0, c = std::cos(r), s = std::sin(r);
  Vec3 k = axis.normalized();
  return v * c + k.cross(v) * s + k * (k.dot(v) * (1 - c));
}
float segDist(ImVec2 p, ImVec2 a, ImVec2 b) {
  float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
  float t = l2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
  return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}
// Where each kind of handle sits, as a share of the gumball size.
constexpr double kScaleAt = 0.82, kExtrudeAt = 1.17, kArcR = 0.6;

// Where the menu ball is: away from the three arrows.
Vec3 ballAt(const Gumball& g, const Prefs& p) {
  return g.centre - (g.axes[0] + g.axes[1]).normalized() * (g.size * p.gbMenuAt / p.gbRadius);
}

bool isMove(int h) { return h >= Gumball::MoveX && h <= Gumball::MoveZ; }
bool isRot(int h) { return h >= Gumball::RotX && h <= Gumball::RotZ; }
bool isScale(int h) { return h >= Gumball::ScaleX && h <= Gumball::ScaleZ; }
bool isPlane(int h) { return h >= Gumball::PlaneX && h <= Gumball::PlaneZ; }
bool isExt(int h) { return h >= Gumball::ExtX && h <= Gumball::ExtZ; }
int axisOf(int h) {
  if (isMove(h)) return h - Gumball::MoveX;
  if (isRot(h)) return h - Gumball::RotX;
  if (isScale(h)) return h - Gumball::ScaleX;
  if (isPlane(h)) return h - Gumball::PlaneX;
  if (isExt(h)) return h - Gumball::ExtX;
  return -1;
}
}  // namespace

void App::gumballPlace(const ViewPanel& v) {
  Gumball& g = gumball_;
  BBox box;
  g.parts = gumballOnParts();
  if (g.parts) box = partsCache_.box;
  g.extrudes = g.parts;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id)) {
      box.add(measure::box(*o));
      const GeomKind k = o->kind();
      g.extrudes = g.extrudes || (!o->annotation && (k == GeomKind::Curve || k == GeomKind::Surface || k == GeomKind::PolySurface));
    }
  if (!box.valid()) return;
  Plane cp = gumballAlign_ == GumballAlign::World ? Plane::worldXY() : v.cam.cplane();
  g.centre = box.center();
  if (!g.placedFor.empty()) {
    // Ctrl-drag put it somewhere else; it stays there while the same objects are selected.
    if (g.placedFor == gumballKey()) g.centre = g.placed;
    else g.placedFor.clear();
  }
  g.box = box;
  g.axes[0] = cp.xAxis;
  g.axes[1] = cp.yAxis;
  g.axes[2] = cp.normal();
  if (!g.turnedFor.empty()) {
    if (g.turnedFor == gumballKey()) std::copy(g.turned, g.turned + 3, g.axes);
    else g.turnedFor.clear();
  }
}

void App::gumballUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph,
                        bool hovered) {
  Gumball& g = gumball_;
  ImGuiIO& io = ImGui::GetIO();
  bool busy = session_.status() == CommandSession::Status::Collecting;
  if (g.active >= 0 && g.view != index) return;
  if (g.typedOpen) return;  // the typed-value box has the mouse
  if (g.active < 0) g.menuHot = false;
  // Plane squares: their place and size in pixels of a gumball of this radius.
  const double planeLo = std::max(0.02, (prefs_.gbPlaneAt - prefs_.gbPlaneSize / 2) / prefs_.gbRadius);
  const double planeHi = (prefs_.gbPlaneAt + prefs_.gbPlaneSize / 2) / prefs_.gbRadius;
  if (g.active < 0) {
    g.hover = Gumball::None;
    g.parts = gumballOnParts();
    if (!gumballOn_ || busy || (doc_.selection().empty() && !gumballOnParts()) || dragButton_ >= 0 || materialsUi_->handles().on()) return;
    gumballPlace(v);
    if (!g.box.valid()) return;
  }
  // Handle size: about 90 screen points.
  double depth = v.cam.perspective() ? std::max(1e-6, (g.centre - v.cam.eye()).dot(v.cam.forward())) : 0.0;
  double mmpp = v.cam.perspective() ? 2 * depth * std::tan(v.cam.fovYDeg * kPiG / 360.0) / double(ph)
                                    : v.cam.mmPerPixel(ph);
  if (g.active < 0) g.size = prefs_.gbRadius * (ImGui::GetFontSize() / 13.0) * scale * mmpp;
  if (g.view != index && g.active < 0) g.view = hovered ? index : g.view;

  const float px = uiPx();
  ImVec2 m = io.MousePos;
  double mx = (m.x - p0.x) * scale, my = (m.y - p0.y) * scale;
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  ImVec2 cs;
  if (!proj(g.centre, cs)) return;

  if (g.active < 0 && hovered && !(cpHover_ && std::hypot(m.x - cs.x, m.y - cs.y) >= 8 * px)) {
    auto near = [&](const Vec3& p, float r) {
      ImVec2 q;
      return proj(p, q) && std::hypot(m.x - q.x, m.y - q.y) < r;
    };
    if (prefs_.gbMenuSize > 0 && near(ballAt(g, prefs_), float(prefs_.gbMenuSize / 2 + 3) * px)) {
      g.menuHot = true;
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g.view = index, activeView_ = index, ImGui::OpenPopup("##gumballmenu");
      return;
    }
    if (std::hypot(m.x - cs.x, m.y - cs.y) < 8 * px) g.hover = Gumball::Free;
    // Small handles first: they sit on or near the arrows.
    for (int i = 0; i < 3 && g.hover < 0; ++i) {
      ImVec2 a, b;
      if (!proj(g.centre + g.axes[i] * (g.size * 0.25), a) || !proj(g.centre + g.axes[i] * g.size, b)) continue;
      if (std::hypot(b.x - a.x, b.y - a.y) < 8) continue;  // pointing at the viewer
      if (prefs_.gbScaleSize > 0 && near(g.centre + g.axes[i] * (g.size * kScaleAt), float(prefs_.gbScaleSize / 2 + 3) * px)) g.hover = Gumball::ScaleX + i;
      else if (g.extrudes && prefs_.gbExtrudeSize > 0 && near(g.centre + g.axes[i] * (g.size * kExtrudeAt), float(prefs_.gbExtrudeSize / 2 + 2.5) * px)) g.hover = Gumball::ExtX + i;
    }
    for (int i = 0; i < 3 && g.hover < 0 && prefs_.gbPlaneSize > 0; ++i) {
      const Vec3& ej = g.axes[(i + 1) % 3];
      const Vec3& ek = g.axes[(i + 2) % 3];
      if (std::abs(g.axes[i].dot(v.cam.forward())) < std::cos(prefs_.gbPlaneAngle * kPiG / 180) - 1e-9) continue;
      ImVec2 q[4];
      bool ok = proj(g.centre + (ej * planeLo + ek * planeLo) * g.size, q[0]) &&
                proj(g.centre + (ej * planeHi + ek * planeLo) * g.size, q[1]) &&
                proj(g.centre + (ej * planeHi + ek * planeHi) * g.size, q[2]) &&
                proj(g.centre + (ej * planeLo + ek * planeHi) * g.size, q[3]);
      // Seen edge-on the square is only a line, and would swallow the arrow it lies on.
      ok = ok && std::abs(ImTriangleArea(q[0], q[1], q[2])) > 12;
      if (ok && ImTriangleContainsPoint(q[0], q[1], q[2], m)) g.hover = Gumball::PlaneX + i;
      if (ok && ImTriangleContainsPoint(q[0], q[2], q[3], m)) g.hover = Gumball::PlaneX + i;
    }
    for (int i = 0; i < 3 && g.hover < 0 && prefs_.gbAxisWidth > 0; ++i) {
      ImVec2 a, b;
      if (!proj(g.centre + g.axes[i] * (g.size * 0.25), a) || !proj(g.centre + g.axes[i] * g.size, b)) continue;
      if (std::hypot(b.x - a.x, b.y - a.y) < 8) continue;
      if (segDist(m, a, b) < 6 * px) g.hover = Gumball::MoveX + i;
    }
    for (int i = 0; i < 3 && g.hover < 0 && prefs_.gbArcWidth > 0; ++i) {
      const Vec3& ej = g.axes[(i + 1) % 3];
      const Vec3& ek = g.axes[(i + 2) % 3];
      ImVec2 prev;
      for (int k = 0; k <= 12; ++k) {
        double t = kPiG / 2 * k / 12;
        ImVec2 q;
        if (!proj(g.centre + (ej * std::cos(t) + ek * std::sin(t)) * (g.size * kArcR), q)) break;
        if (k && segDist(m, prev, q) < 6 * px) g.hover = Gumball::RotX + i;
        prev = q;
      }
    }
    if (g.hover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      g.active = g.hover;
      // Ctrl-drag on an arrow extrudes, as in Rhino's gumball.
      if (isMove(g.active) && ImGui::IsKeyDown(ImGuiMod_Ctrl)) g.active = Gumball::ExtX + axisOf(g.active);
      g.view = index;
      g.ids.assign(doc_.selection().begin(), doc_.selection().end());
      g.skip = doc_.selection();
      if (g.parts) for (auto& p : pickedParts()) g.skip.insert(p.id);
      g.delta = {};
      g.angle = 0;
      g.factor = 1;
      g.uniform = false;
      g.copy = false;
      // Ctrl-drag on the centre square moves the gumball itself.
      g.relocating = g.active == Gumball::Free && io.KeyCtrl != gumballDynamic_;
      g.dragged = false;
      g.pressAt = m;
      activeView_ = index;
    }
  }
  if (g.active < 0) return;

  // Current drag value.
  render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  bool snapOn = (prefs_.gbSnapping == 0) != ImGui::IsKeyDown(ImGuiMod_Alt);  // Alt turns it round
  if (altTapped_) g.copy = !g.copy;
  // An object snap under the cursor beats the rounded steps.
  const std::optional<Vec3> on = hoverSnap_.snapped && g.dragged ? std::optional<Vec3>(hoverSnap_.point) : std::nullopt;
  double step = std::pow(10.0, std::floor(std::log10(std::max(1e-9, g.size * 0.05))));
  bool fresh = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  if (std::hypot(m.x - g.pressAt.x, m.y - g.pressAt.y) > 3 * px) g.dragged = true;
  int ax = axisOf(g.active);
  if (isMove(g.active) || isExt(g.active)) {
    const Vec3& u = g.axes[ax];
    double t;
    if (closestOnAxis(g.centre, u, ray.origin, ray.dir, t)) {
      if (fresh) g.anchorParam = t;
      double d = t - g.anchorParam;
      if (on) d = (*on - g.centre).dot(u) - g.anchorParam;
      else if (snapOn) d = std::round(d / step) * step;
      g.delta = u * d;
    }
  } else if (isScale(g.active)) {
    const Vec3& u = g.axes[ax];
    double t;
    if (closestOnAxis(g.centre, u, ray.origin, ray.dir, t)) {
      if (fresh) g.anchorParam = t;
      double f = std::abs(g.anchorParam) > 1e-12 ? t / g.anchorParam : 1.0;
      if (snapOn) f = std::round(f / 0.05) * 0.05;
      if (std::abs(f) < 1e-6) f = 0.05;
      g.factor = f;
      g.uniform = ImGui::IsKeyDown(ImGuiMod_Shift);
    }
  } else if (isRot(g.active)) {
    Plane pl{g.centre, g.axes[(ax + 1) % 3], g.axes[(ax + 2) % 3]};
    Vec3 hit;
    if (render::intersect(ray, pl, hit)) {
      Vec3 r = hit - g.centre;
      double a = std::atan2(r.dot(pl.yAxis), r.dot(pl.xAxis)) * 180.0 / kPiG;
      if (fresh) g.anchorParam = a;
      double d = a - g.anchorParam;
      while (d > 180) d -= 360;
      while (d < -180) d += 360;
      if (snapOn) d = std::round(d / 5.0) * 5.0;
      g.angle = d;
    }
  } else {
    // Free (construction plane of the gumball) or one of the three planes.
    Vec3 e1 = g.axes[0], e2 = g.axes[1];
    if (isPlane(g.active)) e1 = g.axes[(ax + 1) % 3], e2 = g.axes[(ax + 2) % 3];
    Plane pl{g.centre, e1, e2};
    Vec3 hit;
    if (render::intersect(ray, pl, hit)) {
      if (fresh) g.anchor = hit;
      Vec3 d = hit - g.anchor;
      if (on) {
        // The gumball's centre goes to the snap, level with its own plane.
        d = *on - g.centre;
        d = e1 * d.dot(e1) + e2 * d.dot(e2);
        if (g.relocating) d = *on - g.centre;
      } else if (snapOn) {
        double u = std::round(d.dot(e1) / step) * step, w = std::round(d.dot(e2) / step) * step;
        d = e1 * u + e2 * w;
      }
      g.delta = d;
    }
  }

  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    int handle = g.active;
    g.active = Gumball::None;
    if (!g.dragged) {
      // A click with no drag: ask for the value.
      g.typedOpen = true;
      g.typedHandle = handle;
      g.typedAt = m;
      g.typed.clear();
      g.view = index;
      return;
    }
    if (g.relocating) {
      g.relocating = false;
      g.placed = g.centre + g.delta;
      g.placedFor = gumballKey();
      return;
    }
    double value = isRot(handle) ? g.angle : isScale(handle) ? g.factor : 0;
    gumballApply(handle, value, g.delta, g.uniform);
  }
}

std::set<ObjectId> App::gumballKey() const {
  if (!doc_.selection().empty()) return {doc_.selection().begin(), doc_.selection().end()};
  std::set<ObjectId> k(subSel_.begin(), subSel_.end());
  for (auto& [id, i] : cpSel_) k.insert(id);
  return k;
}

void App::gumballApply(int handle, double value, const Vec3& delta, bool uniform) {
  Gumball& g = gumball_;
  int ax = axisOf(handle);
  if ((isMove(handle) || isExt(handle) || isPlane(handle) || handle == Gumball::Free) && delta.length() < 1e-9) return;
  if (isRot(handle) && std::abs(value) < 1e-9) return;
  if (isScale(handle) && std::abs(value - 1) < 1e-12) return;
  struct Keep {   // after the change: with GumballAutoReset off, the gumball keeps its place and turn
    App& a;
    Vec3 axes[3], centre;
    ~Keep() {
      if (a.gumballReset_) return;
      auto& g = a.gumball_;
      std::copy(axes, axes + 3, g.turned);
      g.turnedFor = g.placedFor = a.gumballKey(), g.placed = centre;
    }
  } keep{*this, {g.axes[0], g.axes[1], g.axes[2]}, g.centre + (isExt(handle) ? Vec3{} : delta)};
  if (isRot(handle))
    for (auto& u : keep.axes) u = rotateVec(u, g.axes[ax], value);
  if (g.parts) {
    if (isExt(handle)) return extrudeParts(delta);
    gp_Trsf t;
    std::optional<gp_Trsf> rigid;
    std::function<Vec3(const Vec3&)> f;
    const Vec3 c = g.centre, u = ax >= 0 ? g.axes[ax] : Vec3{};
    if (isRot(handle)) {
      t.SetRotation(gp_Ax1(gp_Pnt(c.x, c.y, c.z), gp_Dir(u.x, u.y, u.z)), value * kPiG / 180);
      rigid = t, f = [=](const Vec3& p) { return c + rotateVec(p - c, u, value); };
    } else if (isScale(handle)) {
      if (uniform) t.SetScale(gp_Pnt(c.x, c.y, c.z), value), rigid = t;
      f = [=](const Vec3& p) { return uniform ? c + (p - c) * value : p + u * ((p - c).dot(u) * (value - 1)); };
    } else {
      t.SetTranslation(gp_Vec(delta.x, delta.y, delta.z));
      rigid = t, f = [=](const Vec3& p) { return p + delta; };
    }
    if (changeParts(isRot(handle) ? "Rotate parts" : isScale(handle) ? "Scale parts" : "Move parts", f, rigid) && !g.placedFor.empty() && !isRot(handle) && !isScale(handle)) g.placed = g.placed + delta;
    return;
  }
  // Alt tapped: the change goes to a copy, and the originals stay.
  std::optional<Transaction> tx;
  if ((g.copy || ImGui::GetIO().KeyAlt) && !isExt(handle)) {
    tx.emplace(doc_, "Gumball copy");
    std::vector<ObjectId> made;
    for (auto id : g.ids)
      if (auto o = doc_.get(id)) {
        Object c = *o;
        c.id = kNoObject;
        c.history.reset();
        made.push_back(doc_.add(std::move(c)));
      }
    g.ids = made;
  }
  CommandSession s(doc_, [this](const std::string& line) { print(line); });
  doc_.selectOnly(g.ids);
  auto feedIds = [&] {
    if (s.currentInput() && s.currentInput()->kind == InputKind::Objects) {
      s.feedObjects(g.ids);
      s.enter();
    }
    // What a typed command was last told does not carry over to a handle: Rigid would move
    // objects apart instead of scaling them, and Copy and WorldCoordinates are the gumball's own.
    for (const char* o : {"Rigid", "Copy", "WorldCoordinates"}) s.setOption(o, "No");
  };
  char num[64];
  if (isMove(handle) || isPlane(handle) || handle == Gumball::Free) {
    s.cplane = Plane::worldXY();
    s.start("Move");
    feedIds();
    s.feedPoint(g.centre);
    s.feedPoint(g.centre + delta);
  } else if (isRot(handle)) {
    s.cplane = Plane{g.centre, g.axes[(ax + 1) % 3], g.axes[(ax + 2) % 3]};
    s.start("Rotate");
    feedIds();
    s.feedPoint(g.centre);
    std::snprintf(num, sizeof num, "%.10g", value);
    s.feedText(num);
  } else if (isScale(handle)) {
    s.cplane = Plane{g.centre, g.axes[0], g.axes[1]};
    if (uniform) {
      s.start("Scale");
      feedIds();
      s.feedPoint(g.centre);
      std::snprintf(num, sizeof num, "%.10g", value);
      s.feedText(num);
    } else {
      s.start("ScaleNU");
      feedIds();
      s.feedPoint(g.centre);
      for (int k = 0; k < 3; ++k) {
        std::snprintf(num, sizeof num, "%.10g", k == ax ? value : 1.0);
        s.feedText(num);
      }
    }
  } else if (isExt(handle)) {
    s.cplane = Plane::worldXY();
    s.start("ExtrudeAlong");
    feedIds();
    s.feedPoint(g.centre);
    s.feedPoint(g.centre + delta);
    if (s.status() == CommandSession::Status::Collecting) s.enter();  // Solid: default Yes
  }
  if (s.status() != CommandSession::Status::Done) {
    print("The gumball could not apply that change");
    if (s.status() == CommandSession::Status::Collecting) s.cancel();
  }
  if (isExt(handle)) {
    // Like Rhino, the new extrusion is selected and the profile stays.
    std::vector<ObjectId> made = s.lastCreated();
    if (!made.empty()) doc_.selectOnly(made);
    else doc_.selectOnly(g.ids);
  } else {
    // A gumball that was moved goes along with what it moved.
    if (!g.placedFor.empty()) {
      if (isMove(handle) || isPlane(handle) || handle == Gumball::Free) g.placed = g.placed + delta;
      g.placedFor = {g.ids.begin(), g.ids.end()};
    }
    doc_.selectOnly(g.ids);
  }
  g.copy = false;
}

// The small box that takes a typed value after a click on a handle.
void App::gumballTypedInput() {
  Gumball& g = gumball_;
  if (!g.typedOpen) return;
  int h = g.typedHandle;
  const char* what = isRot(h)                                ? "Angle in degrees"
                     : isScale(h)                            ? (gumballSizes_ ? "New size in mm" : ImGui::IsKeyDown(ImGuiMod_Shift) ? "Scale factor (all axes)" : "Scale factor")
                     : isExt(h)                              ? "Extrude distance"
                     : isPlane(h) || h == Gumball::Free ? "Move by x,y in that plane"
                                                             : "Move distance";
  ImGui::SetNextWindowPos({g.typedAt.x + 12, g.typedAt.y + 12});
  ImGui::Begin("##gumballtyped", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoFocusOnAppearing);
  ImGui::TextUnformatted(what);
  if (isScale(h)) ImGui::Checkbox("All three axes", &g.typedUniform);
  ImGui::SetNextItemWidth(160);
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  bool enter = ImGui::InputText("##v", &g.typed, ImGuiInputTextFlags_EnterReturnsTrue);
  if (!g.typed.empty() && g.typed.back() == ' ') g.typed.pop_back(), enter = true;  // Space is Enter here too
  ImGui::SameLine();
  bool ok = ImGui::Button("OK");
  ImGui::SameLine();
  bool cancel = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsWindowHovered() && !ImGui::IsWindowAppearing());
  ImGui::End();
  if (cancel) {
    g.typedOpen = false;
    return;
  }
  if (!(enter || ok)) return;
  g.typedOpen = false;
  int ax = axisOf(h);
  if (isPlane(h) || h == Gumball::Free) {
    double a = 0, b = 0;
    const std::size_t comma = g.typed.find(',');
    const LengthUnit unit = doc_.state().units;
    if (!parseLengthText(g.typed.substr(0, comma), unit, a) || (comma != std::string::npos && !parseLengthText(g.typed.substr(comma + 1), unit, b)))
      return print("Type x,y, for example 10,5");
    Vec3 e1 = g.axes[0], e2 = g.axes[1];
    if (isPlane(h)) e1 = g.axes[(ax + 1) % 3], e2 = g.axes[(ax + 2) % 3];
    return gumballApply(h, 0, e1 * a + e2 * b, false);
  }
  char* end = nullptr;
  double val = std::strtod(g.typed.c_str(), &end);
  if (end == g.typed.c_str()) return print("Type a number");
  if ((isMove(h) || isExt(h) || (isScale(h) && gumballSizes_)) && !parseLengthText(g.typed, doc_.state().units, val)) return print("Type a length, for example 25 or 2.5m");
  if (isMove(h) || isExt(h)) return gumballApply(h, 0, g.axes[ax] * val, false);
  if (isScale(h) && gumballSizes_) {
    // The size along the axis now, from what is drawn.
    double lo = 1e300, hi = -1e300;
    auto take = [&](const Vec3& p) { const double d = p.dot(g.axes[ax]); lo = std::min(lo, d), hi = std::max(hi, d); };
    if (g.parts) {
      for (int k = 0; k < 8; ++k) take({k & 1 ? g.box.max.x : g.box.min.x, k & 2 ? g.box.max.y : g.box.min.y, k & 4 ? g.box.max.z : g.box.min.z});
    } else {
      for (auto id : g.ids)
        if (auto e = cache_.entries().find(id); e != cache_.entries().end() && e->second.mesh) {
          const auto& m = *e->second.mesh;
          for (auto* all : {&m.positions, &m.edgePoints})
            for (std::size_t i = 0; i + 2 < all->size(); i += 3) take(m.origin + Vec3{(*all)[i], (*all)[i + 1], (*all)[i + 2]});
        }
    }
    if (hi - lo < 1e-9) return print("There is no size along that direction to change");
    if (val <= 0) return print("Type a size above zero");
    val /= hi - lo;
  }
  gumballApply(h, val, {}, isScale(h) && g.typedUniform);
}

std::vector<render::OverlayLine> App::gumballPreview(int index) {
  std::vector<render::OverlayLine> out;
  const Gumball& g = gumball_;
  (void)index;  // drawn in every view
  if (g.active < 0 || !g.box.valid() || !g.dragged) return out;
  int ax = axisOf(g.active);
  const Color col{230, 120, 30};
  if (g.relocating) {
    out.push_back({g.centre, g.centre + g.delta, col});
    return out;
  }
  // The objects themselves, where they would go.
  auto to = [&](const Vec3& p) {
    Vec3 d = p - g.centre;
    if (isRot(g.active)) return g.centre + rotateVec(d, g.axes[ax], g.angle);
    if (isScale(g.active)) return g.uniform ? g.centre + d * g.factor : p + g.axes[ax] * (d.dot(g.axes[ax]) * (g.factor - 1));
    return p + g.delta;
  };
  if (g.parts) partsMoved(out, to, col);
  else addMoved(out, g.ids, to, col);
  if (isMove(g.active) || isExt(g.active) || isPlane(g.active) || g.active == Gumball::Free)
    out.push_back({g.centre, g.centre + g.delta, col});
  return out;
}

void App::gumballDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                      std::uint32_t ph) {
  const Gumball& g = gumball_;
  bool show = gumballOn_ && !materialsUi_->handles().on() && session_.status() != CommandSession::Status::Collecting && (!doc_.selection().empty() || (g.parts && !(subSel_.empty() && cpSel_.empty())));
  if (!show || (g.active >= 0 && g.view != index) || g.size <= 0) return;
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  const float px = uiPx();
  Vec3 centre = g.centre;
  ImVec2 cs;
  if (!proj(centre, cs)) return;
  const ImU32 hot = IM_COL32(255, 200, 40, 255);
  const ImU32 axisCol[3] = {ink(prefs_.colGbX), ink(prefs_.colGbY), ink(prefs_.colGbZ)};
  const double planeLo = std::max(0.02, (prefs_.gbPlaneAt - prefs_.gbPlaneSize / 2) / prefs_.gbRadius);
  const double planeHi = (prefs_.gbPlaneAt + prefs_.gbPlaneSize / 2) / prefs_.gbRadius;
  const float tipL = float(prefs_.gbTipLength) * px, tipW = float(prefs_.gbTipWidth / 2) * px;
  const float scaleHalf = float(prefs_.gbScaleSize / 2) * px, extrudeR = float(prefs_.gbExtrudeSize / 2) * px;
  auto lit = [&](int h) { return g.hover == h || g.active == h; };
  for (int i = 0; i < 3; ++i) {
    ImVec2 a, b, l, r;
    bool arrow = proj(centre + g.axes[i] * (g.size * 0.25), a) && proj(centre + g.axes[i] * g.size, b) &&
                 std::hypot(b.x - a.x, b.y - a.y) >= 8;  // an axis pointing at the viewer has no arrow
    if (arrow) {
    if (prefs_.gbAxisWidth > 0) {
      ImU32 col = lit(Gumball::MoveX + i) ? hot : axisCol[i];
      dl->AddLine(a, b, col, float(prefs_.gbAxisWidth) * px);
      // Arrowhead in screen space.
      float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
      dx /= len, dy /= len;
      l = {b.x - dx * tipL - dy * tipW, b.y - dy * tipL + dx * tipW};
      r = {b.x - dx * tipL + dy * tipW, b.y - dy * tipL - dx * tipW};
      dl->AddTriangleFilled(b, l, r, col);
    }
    // Scale square on the shaft.
    ImVec2 sq;
    if (prefs_.gbScaleSize > 0 && proj(centre + g.axes[i] * (g.size * kScaleAt), sq)) {
      ImU32 sc = lit(Gumball::ScaleX + i) ? hot : axisCol[i];
      dl->AddRectFilled({sq.x - scaleHalf, sq.y - scaleHalf}, {sq.x + scaleHalf, sq.y + scaleHalf}, sc);
      dl->AddRect({sq.x - scaleHalf - px, sq.y - scaleHalf - px}, {sq.x + scaleHalf + px, sq.y + scaleHalf + px}, IM_COL32(20, 20, 20, 200));
    }
    // Extrude dot past the tip.
    ImVec2 ed;
    if (g.extrudes && prefs_.gbExtrudeSize > 0 && proj(centre + g.axes[i] * (g.size * kExtrudeAt), ed)) {
      ImU32 ec = lit(Gumball::ExtX + i) ? hot : axisCol[i];
      dl->AddCircleFilled(ed, extrudeR, ec);
      dl->AddCircle(ed, extrudeR + px, IM_COL32(20, 20, 20, 200));
    }
    }
    // Rotation arc between the other two axes.
    ImU32 rc = lit(Gumball::RotX + i) ? hot : axisCol[i];
    const Vec3& ej = g.axes[(i + 1) % 3];
    const Vec3& ek = g.axes[(i + 2) % 3];
    ImVec2 prev;
    for (int k = 0; k <= 12 && prefs_.gbArcWidth > 0; ++k) {
      double t = kPiG / 2 * k / 12;
      ImVec2 q;
      if (!proj(centre + (ej * std::cos(t) + ek * std::sin(t)) * (g.size * kArcR), q)) break;
      if (k) dl->AddLine(prev, q, rc, float(prefs_.gbArcWidth) * px);
      prev = q;
    }
    // Plane square between the other two axes, coloured like the axis it is square to.
    ImVec2 q[4];
    if (prefs_.gbPlaneSize > 0 && std::abs(g.axes[i].dot(v.cam.forward())) >= std::cos(prefs_.gbPlaneAngle * kPiG / 180) - 1e-9 &&
        proj(centre + (ej * planeLo + ek * planeLo) * g.size, q[0]) &&
        proj(centre + (ej * planeHi + ek * planeLo) * g.size, q[1]) &&
        proj(centre + (ej * planeHi + ek * planeHi) * g.size, q[2]) &&
        proj(centre + (ej * planeLo + ek * planeHi) * g.size, q[3])) {
      ImU32 pc = lit(Gumball::PlaneX + i) ? IM_COL32(255, 200, 40, 200) : (axisCol[i] & 0x00FFFFFF) | 0x70000000;
      dl->AddQuadFilled(q[0], q[1], q[2], q[3], pc);
    }
  }
  if (ImVec2 ball; prefs_.gbMenuSize > 0 && g.active < 0 && proj(ballAt(g, prefs_), ball)) {
    const float r = float(prefs_.gbMenuSize / 2) * px;
    dl->AddCircleFilled(ball, r, g.menuHot ? hot : ink(prefs_.colGbMenu));
    dl->AddCircle(ball, r + px, IM_COL32(20, 20, 20, 220));
  }
  ImU32 fc = lit(Gumball::Free) ? hot : IM_COL32(240, 240, 240, 255);
  dl->AddRectFilled({cs.x - 5 * px, cs.y - 5 * px}, {cs.x + 5 * px, cs.y + 5 * px}, fc);
  dl->AddRect({cs.x - 6 * px, cs.y - 6 * px}, {cs.x + 6 * px, cs.y + 6 * px}, IM_COL32(20, 20, 20, 255));
  if (g.active >= 0 && g.view == index && g.dragged) {
    char lab[64];
    if (isRot(g.active)) std::snprintf(lab, sizeof lab, "%s%.4g\xC2\xB0", g.copy ? "copy, " : "", g.angle);
    else if (isScale(g.active)) std::snprintf(lab, sizeof lab, "x %.4g%s", g.factor, g.uniform ? " (all)" : "");
    else std::snprintf(lab, sizeof lab, "%s%s%.6g", g.copy ? "copy, " : "", isExt(g.active) ? "extrude " : "", g.delta.length());
    ImVec2 m = ImGui::GetIO().MousePos;
    dl->AddText({m.x + 14 * px, m.y + 10 * px}, IM_COL32(20, 20, 20, 255), lab);
  }
}

}  // namespace ak::app
