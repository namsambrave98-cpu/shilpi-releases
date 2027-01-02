// The gumball on the Model screen, working as Rhino's does.
//
// Arrows move along an axis, arcs rotate about it, the small squares on the shafts scale,
// the quarter squares between two axes move in that plane, the dots past the arrow tips
// extrude, the square past them cuts solids with a flat curve, the centre moves freely and
// the ball to one side opens the menu.
//   Alt, tapped while dragging or held at the release: work on a copy.
//   Ctrl: arrow or plane extrudes, arc lofts from start to end, dot leaves the extrusion
//         open, cut adds a boss, centre moves the gumball alone, a plain click opens the menu.
//   Shift: scale handle all three axes, plane handle scales in two, dot and cut go both ways.
//   Click a handle and type a value; type a number and Enter while dragging to hold it.
//   Double-click and drag a handle to move (or, on an arc, turn) the gumball alone.
// Every change runs as a normal command or one transaction, so it is one undo step.
#include "app.hpp"
#include "materials_panel.hpp"

#include <Standard_Failure.hxx>

#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/units.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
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
constexpr double kScaleAt = 0.82, kExtrudeAt = 1.17, kCutAt = 1.4, kArcR = 0.6;
// Which way the menu ball lies from the centre on screen.
constexpr float kMenuX = -0.5665f, kMenuY = -0.824f;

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

const char* tipFor(int h) {
  if (isMove(h)) return "Drag: move. Ctrl: extrude. Alt: copy.\nClick: type a distance. Double-click and drag: move the gumball.";
  if (isRot(h)) return "Drag: rotate. Ctrl: loft from start to end. Alt: copy.\nClick: type an angle. Double-click and drag: turn the gumball.";
  if (isScale(h)) return "Drag: scale one way. Shift: all three. Alt: copy.\nClick: type a factor or a size such as 10mm or +2mm.";
  if (isPlane(h)) return "Drag: move in this plane. Shift: scale in two ways. Ctrl: extrude. Alt: copy.";
  if (isExt(h)) return "Drag: extrude. Shift: both sides. Ctrl: open ends.\nClick: type a distance.";
  if (h == Gumball::Cut) return "Drag: cut the solid with this curve. Ctrl: add a boss. Shift: both ways.";
  if (h == Gumball::Menu) return "Click: the gumball menu. Drag: move the gumball.";
  return "Drag: move. Ctrl-drag: move the gumball alone. Alt: copy.";
}

// Where the extrusion of a curve may be measured along: its plane's normal.
std::optional<Vec3> flatNormal(const TopoDS_Shape& s, const Plane& hint) {
  if (auto p = drafting::planeOf(s, hint)) return p->normal();
  return std::nullopt;
}
bool closedCurve(const TopoDS_Shape& s) {
  TopoDS_Vertex a, b;
  if (s.ShapeType() == TopAbs_EDGE) TopExp::Vertices(TopoDS::Edge(s), a, b);
  else if (s.ShapeType() == TopAbs_WIRE) TopExp::Vertices(TopoDS::Wire(s), a, b);
  else return false;
  return !a.IsNull() && !b.IsNull() && (a.IsSame(b) || BRep_Tool::Pnt(a).Distance(BRep_Tool::Pnt(b)) < 1e-7);
}
bool cuttableBy(const Object& o) {
  const GeomKind k = o.kind();
  return k == GeomKind::Solid || k == GeomKind::PolySurface;
}
}  // namespace

// The centre and axes the alignment gives for what is selected, and its half sizes along them.
void App::gumballFrame(const ViewPanel& v, Vec3& centre, Vec3 (&axes)[3]) {
  Gumball& g = gumball_;
  const Plane cp = v.cam.cplane();
  const auto key = gumballKey();
  // A frame that is the view's (not the world's or the object's own) follows the view asked.
  const bool turned = gumballAlign_ != GumballAlign::World && !g.frameOwn && !(g.frameAxes[0] == cp.xAxis && g.frameAxes[1] == cp.yAxis);
  const bool stale = g.framedFor != key || g.framedAt != doc_.contentCounter() || g.framedAlign != int(gumballAlign_) ||
                     gumballAlign_ == GumballAlign::View || turned || g.parts;
  if (stale) {
    g.frameOwn = false;
    const Plane world = Plane::worldXY();
    Plane f = gumballAlign_ == GumballAlign::CPlane ? cp : Plane::worldXY();
    if (gumballAlign_ == GumballAlign::View) f = Plane{cp.origin, v.cam.right(), v.cam.up()};
    if (gumballAlign_ == GumballAlign::Object) {
      // One thing with directions of its own: a face, a flat curve or surface, a line, a block.
      // Anything else (a solid, several things) has the world's, the same in every view.
      g.frameOwn = true;
      try {
        if (g.parts) {
          for (auto r : subSel_) {
            auto o = doc_.get(refObject(r));
            if (!o || !isFaceRef(r) || o->kind() == GeomKind::Mesh || o->subd) continue;
            const TopoDS_Shape face = shapeOfRef(doc_, r);
            if (auto p = drafting::planeOf(face, world)) f = *p;
            else {
              const auto s = srf::frameAt(face, geom::boundingBox(face).center());
              f = Plane{s.origin, s.xAxis, s.normal.cross(s.xAxis).normalized()};
            }
            break;
          }
        } else if (doc_.selection().size() == 1) {
          if (auto o = doc_.get(*doc_.selection().begin()); o && !o->annotation) {
            const GeomKind k = o->kind();
            if (o->block) {
              const auto& at = o->block->at;
              const Vec3 x = Vec3{at[0], at[4], at[8]}.normalized(), y = Vec3{at[1], at[5], at[9]};
              if (x.length() > 0.5) f = Plane{f.origin, x, (y - x * y.dot(x)).normalized()};
            } else if (k == GeomKind::Curve || k == GeomKind::Surface) {
              TopExp_Explorer e(o->shape, TopAbs_EDGE);
              bool line = false;
              if (k == GeomKind::Curve && e.More()) {
                BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
                if (c.GetType() == GeomAbs_Line) {
                  e.Next();
                  if (!e.More()) {
                    const gp_Dir d = c.Line().Direction();
                    const Vec3 x{d.X(), d.Y(), d.Z()};
                    Vec3 z = world.normal() - x * world.normal().dot(x);
                    if (z.length() < 1e-6) z = world.xAxis - x * world.xAxis.dot(x);
                    f = Plane{f.origin, x, z.normalized().cross(x).normalized()};
                    line = true;
                  }
                }
              }
              if (!line)
                if (auto p = drafting::planeOf(o->shape, world)) f = *p;
            }
          }
        }
      } catch (const std::exception&) {
      } catch (...) {
      }
    }
    Vec3 ax[3] = {f.xAxis, f.yAxis, f.normal()};
    // The middle of what is selected, measured along those axes, from what is drawn.
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    auto take = [&](const Vec3& p) {
      for (int k = 0; k < 3; ++k) {
        const double d = p.dot(ax[k]);
        lo[k] = std::min(lo[k], d), hi[k] = std::max(hi[k], d);
      }
    };
    auto corners = [&](const BBox& b) {
      if (b.valid())
        for (int k = 0; k < 8; ++k) take({k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z});
    };
    if (g.parts) corners(partsCache_.box);
    else
      for (auto id : doc_.selection()) {
        auto e = cache_.entries().find(id);
        const bool world = std::abs(std::abs(ax[0].x) - 1) < 1e-9 && std::abs(std::abs(ax[2].z) - 1) < 1e-9;
        if (!world && e != cache_.entries().end() && e->second.ready && !(doc_.get(id) && doc_.get(id)->annotation)) {
          const auto whole = cache_.mesh(e->second);
          const auto& m = *whole;
          for (auto* all : {&m.positions, &m.edgePoints})
            for (std::size_t i = 0; i + 2 < all->size(); i += 3) take(m.origin + Vec3{(*all)[i], (*all)[i + 1], (*all)[i + 2]});
          for (auto& p : m.vertices) take(p);
        } else if (auto o = doc_.get(id)) {
          corners(measure::box(*o));
        }
      }
    Vec3 c{}, half{};
    if (lo[0] <= hi[0]) {
      for (int k = 0; k < 3; ++k) c += ax[k] * ((lo[k] + hi[k]) / 2);
      half = {(hi[0] - lo[0]) / 2, (hi[1] - lo[1]) / 2, (hi[2] - lo[2]) / 2};
    }
    std::copy(ax, ax + 3, g.frameAxes);
    g.frameCentre = c, g.frameHalf = half;
    g.framedFor = key, g.framedAt = doc_.contentCounter(), g.framedAlign = int(gumballAlign_);
  }
  centre = g.frameCentre;
  std::copy(g.frameAxes, g.frameAxes + 3, axes);
}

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
  g.box = box;
  if (!box.valid()) return;
  gumballFrame(v, g.centre, g.axes);
  g.half[0] = g.frameHalf.x, g.half[1] = g.frameHalf.y, g.half[2] = g.frameHalf.z;
  if (!g.placedFor.empty()) {
    // Moved by hand (or by GumballRelocate): it stays there while the same objects are selected.
    if (g.placedFor == gumballKey()) g.centre = g.placed;
    else g.placedFor.clear();
  }
  if (!g.turnedFor.empty()) {
    if (g.turnedFor == gumballKey()) std::copy(g.turned, g.turned + 3, g.axes);
    else g.turnedFor.clear();
  }
  // The cut handle: one flat curve, with a solid beside it along its normal.
  g.canCut = false;
  if (!g.parts && doc_.selection().size() == 1) {
    static ObjectId seen = kNoObject;
    static std::uint64_t seenAt = ~std::uint64_t(0);
    static bool can = false;
    static Vec3 dir;
    const ObjectId id = *doc_.selection().begin();
    if (seen != id || seenAt != doc_.contentCounter()) {
      seen = id, seenAt = doc_.contentCounter(), can = false;
      if (auto o = doc_.get(id); o && !o->annotation && o->kind() == GeomKind::Curve) try {
          if (auto n = flatNormal(o->shape, v.cam.cplane())) {
            const BBox mine = geom::boundingBox(o->shape);
            const Vec3 c = mine.center(), u = n->normalized();
            const double reach = mine.diagonal() / 2;
            for (auto other : doc_.objectIds()) {
              auto s = doc_.get(other);
              if (other == id || !s || !cuttableBy(*s) || !doc_.isSelectable(*s)) continue;
              const BBox b = measure::box(*s);
              // Is the solid within reach of the line through the curve along its normal?
              const Vec3 m = b.center();
              const Vec3 off = (m - c) - u * (m - c).dot(u);
              if (off.length() > b.diagonal() / 2 + reach) continue;
              can = true, dir = (m - c).dot(u) < 0 ? u * -1.0 : u;
              break;
            }
          }
        } catch (const std::exception&) {
        }
    }
    g.canCut = can, g.cutDir = dir;
  }
}

void App::gumballBegin(int handle, ImVec2 mouse, int view) {
  Gumball& g = gumball_;
  ImGuiIO& io = ImGui::GetIO();
  g.active = handle;
  g.view = view;
  g.ids.assign(doc_.selection().begin(), doc_.selection().end());
  g.skip = doc_.selection();
  if (g.parts)
    for (auto& p : pickedParts()) g.skip.insert(p.id);
  g.delta = {};
  g.angle = 0;
  g.turnTotal = g.turnSeen = 0;
  g.factor = 1;
  g.uniform = false;
  g.copy = false;
  g.typing.clear();
  g.fixed.reset();
  g.ctrlAtPress = io.KeyCtrl, g.shiftAtPress = io.KeyShift, g.altAtPress = io.KeyAlt;
  g.relocating = gumballRelocateNext_ || handle == Gumball::Menu || (handle == Gumball::Free && io.KeyCtrl) ? (isRot(handle) ? 2 : 1) : 0;
  g.dragged = false;
  g.pressAt = mouse;
  activeView_ = view;
}

// While a handle is dragged, what is typed holds the drag: a number and Enter.
bool App::gumballDragKeys() {
  Gumball& g = gumball_;
  if (g.active < 0) return false;
  ImGuiIO& io = ImGui::GetIO();
  for (ImWchar c : io.InputQueueCharacters)
    if (c < 128 && c != ' ' && std::isprint(int(c))) g.typing += char(c);
  io.InputQueueCharacters.resize(0);
  const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false);
  const bool back = ImGui::IsKeyPressed(ImGuiKey_Backspace);
  const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  // The command line must not see them: an empty Enter there repeats the last command.
  const ImGuiID me = ImHashStr("##gumballkeys");
  for (ImGuiKey k : {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space, ImGuiKey_Backspace, ImGuiKey_Escape})
    ImGui::SetKeyOwner(k, me, ImGuiInputFlags_LockThisFrame);
  if (escape) {
    g.active = Gumball::None, g.typing.clear(), g.fixed.reset();
    return true;
  }
  if (back && !g.typing.empty()) g.typing.pop_back();
  if (enter) {
    if (g.typing.empty()) g.fixed.reset();
    else {
      double v = 0;
      if (parseLengthText(g.typing, doc_.state().units, v)) g.fixed = v;
      else print("Type a number");
      g.typing.clear();
    }
  }
  return true;
}

void App::gumballUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph,
                        bool hovered) {
  Gumball& g = gumball_;
  ImGuiIO& io = ImGui::GetIO();
  bool busy = session_.status() == CommandSession::Status::Collecting;
  if (g.active >= 0 && g.view != index) return;
  if (g.typedOpen) return;  // the typed-value box has the mouse
  // A click becomes a typed value once it can no longer be the first of a double click.
  if (g.pending >= 0 && g.view == index) {
    lastActive_ = ImGui::GetTime();
    if (ImGui::GetTime() - g.pendingAt > io.MouseDoubleClickTime) {
      g.typedOpen = true;
      g.typedHandle = g.pending;
      g.typed.clear();
      g.typedHasKeys = g.typedEnter = false;
      g.pending = Gumball::None;
      return;
    }
  }
  if (g.active < 0) {
    const int was = g.hover;
    g.hover = Gumball::None;
    g.parts = gumballOnParts();
    if (!gumballOn_ || persona_ == Persona::Structural || busy || (doc_.selection().empty() && !gumballOnParts()) || dragButton_ >= 0 || materialsUi_->handles().on()) return;
    gumballPlace(v);
    if (!g.box.valid()) return;
    g.hover = was;
  }
  // Handle size in screen points.
  double depth = v.cam.perspective() ? std::max(1e-6, (g.centre - v.cam.eye()).dot(v.cam.forward())) : 0.0;
  double mmpp = v.cam.perspective() ? 2 * depth * std::tan(v.cam.fovYDeg * kPiG / 360.0) / double(ph)
                                    : v.cam.mmPerPixel(ph);
  if (g.active < 0) g.size = gumballRadius_ * (ImGui::GetFontSize() / 13.0) * scale * mmpp;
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

  if (g.active < 0) {
    const int was = g.hover;
    g.hover = Gumball::None;
    if (hovered && !(cpHover_ && std::hypot(m.x - cs.x, m.y - cs.y) >= 8 * px)) {
      const GumballHandles& show = gumballHandles_;
      auto near = [&](const Vec3& p, float r) {
        ImVec2 q;
        return proj(p, q) && std::hypot(m.x - q.x, m.y - q.y) < r;
      };
      // How far the view is from facing each axis head on, for the plane squares.
      auto planeShows = [&](int i) {
        const Vec3 look = v.cam.perspective() ? (g.centre - v.cam.eye()).normalized() : v.cam.forward();
        return std::abs(look.dot(g.axes[i])) >= std::cos(std::min(89.0, gumballPlaneAngle_) * kPiG / 180) - 1e-9;
      };
      const float ring = float(prefs_.gbMenuAt * ImGui::GetFontSize() / 13.0);
      const double planeLo = std::max(0.02, (prefs_.gbPlaneAt - prefs_.gbPlaneSize / 2) / gumballRadius_);
      const double planeHi = (prefs_.gbPlaneAt + prefs_.gbPlaneSize / 2) / gumballRadius_;
      if (show.menu && prefs_.gbMenuSize > 0 && std::hypot(m.x - (cs.x + kMenuX * ring), m.y - (cs.y + kMenuY * ring)) < float(prefs_.gbMenuSize / 2 + 3) * px) g.hover = Gumball::Menu;
      else if (std::hypot(m.x - cs.x, m.y - cs.y) < 8 * px) g.hover = Gumball::Free;
      if (g.hover < 0 && show.cut && g.canCut && near(g.centre + g.cutDir * (g.size * kCutAt), 8 * px)) g.hover = Gumball::Cut;
      // Small handles first: they sit on or near the arrows.
      for (int i = 0; i < 3 && g.hover < 0; ++i) {
        ImVec2 a, b;
        if (!proj(g.centre + g.axes[i] * (g.size * 0.25), a) || !proj(g.centre + g.axes[i] * g.size, b)) continue;
        if (std::hypot(b.x - a.x, b.y - a.y) < 8) continue;  // pointing at the viewer
        const double at = gumballSizes_ && g.half[i] > 0 ? g.half[i] : g.size * kScaleAt;
        if (show.scale && prefs_.gbScaleSize > 0 && near(g.centre + g.axes[i] * at, float(prefs_.gbScaleSize / 2 + 3) * px)) g.hover = Gumball::ScaleX + i;
        else if (show.extrude && g.extrudes && prefs_.gbExtrudeSize > 0 && near(g.centre + g.axes[i] * (g.size * kExtrudeAt), float(prefs_.gbExtrudeSize / 2 + 2.5) * px)) g.hover = Gumball::ExtX + i;
      }
      for (int i = 0; show.plane && prefs_.gbPlaneSize > 0 && i < 3 && g.hover < 0; ++i) {
        if (!planeShows(i)) continue;
        const Vec3& ej = g.axes[(i + 1) % 3];
        const Vec3& ek = g.axes[(i + 2) % 3];
        ImVec2 q[4];
        bool ok = proj(g.centre + (ej * planeLo + ek * planeLo) * g.size, q[0]) &&
                  proj(g.centre + (ej * planeHi + ek * planeLo) * g.size, q[1]) &&
                  proj(g.centre + (ej * planeHi + ek * planeHi) * g.size, q[2]) &&
                  proj(g.centre + (ej * planeLo + ek * planeHi) * g.size, q[3]);
        ok = ok && std::abs(ImTriangleArea(q[0], q[1], q[2])) > 12;
        if (ok && ImTriangleContainsPoint(q[0], q[1], q[2], m)) g.hover = Gumball::PlaneX + i;
        if (ok && ImTriangleContainsPoint(q[0], q[2], q[3], m)) g.hover = Gumball::PlaneX + i;
      }
      for (int i = 0; show.move && prefs_.gbAxisWidth > 0 && i < 3 && g.hover < 0; ++i) {
        ImVec2 a, b;
        if (!proj(g.centre + g.axes[i] * (g.size * 0.25), a) || !proj(g.centre + g.axes[i] * g.size, b)) continue;
        if (std::hypot(b.x - a.x, b.y - a.y) < 8) continue;
        if (segDist(m, a, b) < 6 * px) g.hover = Gumball::MoveX + i;
      }
      for (int i = 0; show.rotate && prefs_.gbArcWidth > 0 && i < 3 && g.hover < 0; ++i) {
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
    }
    if (g.hover != was) g.hoverSince = ImGui::GetTime();
    if (g.hover >= 0 && gumballTips_ && !ImGui::IsAnyMouseDown()) {
      lastActive_ = ImGui::GetTime();
      if (ImGui::GetTime() - g.hoverSince > 0.7) ImGui::SetTooltip("%s", tipFor(g.hover));
    }
    if (g.hover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      g.view = index, g.menu = true;
    } else if (g.hover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      const bool twice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && g.hover != Gumball::Menu;
      g.pending = Gumball::None;
      gumballBegin(g.hover, m, index);
      if (twice) g.relocating = isRot(g.hover) ? 2 : 1;
    }
  }
  if (g.active < 0) return;

  // Current drag value.
  render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  if (altTapped_) g.copy = !g.copy;
  // An object snap under the cursor beats the grid (Smooth dragging ignores snaps).
  const std::optional<Vec3> on = (gumballSnappy_ || g.relocating) && hoverSnap_.snapped && g.dragged ? std::optional<Vec3>(hoverSnap_.point) : std::nullopt;
  const double step = snaps_.grid ? snaps_.gridStep / unitToMm(doc_.state().units) : 0;
  auto gridded = [&](double d) { return step > 0 ? std::round(d / step) * step : d; };
  const double strength = gumballStrength_ / 100;
  bool fresh = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  if (std::hypot(m.x - g.pressAt.x, m.y - g.pressAt.y) > 3 * px) g.dragged = true;
  int ax = axisOf(g.active);
  if (g.relocating == 2) {
    Plane pl{g.centre, g.axes[(ax + 1) % 3], g.axes[(ax + 2) % 3]};
    Vec3 hit;
    if (render::intersect(ray, pl, hit)) {
      Vec3 r = hit - g.centre;
      double a = std::atan2(r.dot(pl.yAxis), r.dot(pl.xAxis)) * 180.0 / kPiG;
      if (fresh) g.anchorParam = a;
      g.angle = a - g.anchorParam;
      if (on) {
        const Vec3 s = *on - g.centre;
        g.angle = std::atan2(s.dot(pl.yAxis), s.dot(pl.xAxis)) * 180.0 / kPiG - g.anchorParam;
      }
    }
  } else if (isMove(g.active) || isExt(g.active) || g.active == Gumball::Cut) {
    const Vec3 u = g.active == Gumball::Cut ? g.cutDir : g.axes[ax];
    double t;
    if (closestOnAxis(g.centre, u, ray.origin, ray.dir, t)) {
      if (fresh) g.anchorParam = t;
      double d = t - g.anchorParam;
      if (on) d = (*on - g.centre).dot(u);
      else d = gridded(d * (g.relocating ? 1 : strength));
      if (g.fixed) d = d < 0 ? -std::abs(*g.fixed) : std::abs(*g.fixed);
      g.delta = u * d;
    }
  } else if (isScale(g.active)) {
    const Vec3& u = g.axes[ax];
    double t;
    if (closestOnAxis(g.centre, u, ray.origin, ray.dir, t)) {
      if (fresh) g.anchorParam = t;
      double f = std::abs(g.anchorParam) > 1e-12 ? t / g.anchorParam : 1.0;
      if (on && std::abs(g.anchorParam) > 1e-12) f = (*on - g.centre).dot(u) / g.anchorParam;
      else f = 1 + (f - 1) * strength;
      if (g.fixed) f = *g.fixed;
      if (std::abs(f) < 1e-3) f = 1e-3;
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
      if (on) {
        const Vec3 s = *on - g.centre;
        d = std::atan2(s.dot(pl.yAxis), s.dot(pl.xAxis)) * 180.0 / kPiG - g.anchorParam;
      }
      // The turn is followed from one frame to the next, so it goes on past a half turn and a whole one.
      const double more = std::remainder(d - g.turnSeen, 360.0);
      g.turnSeen = d;
      d = g.turnTotal += more;
      if (!on) d *= strength;
      // Ortho (Shift turns it the other way) turns in its steps; a typed angle in its own.
      const bool ortho = snaps_.ortho != ImGui::GetIO().KeyShift;
      const double by = g.fixed ? std::abs(*g.fixed) : ortho && !on ? snaps_.orthoAngle : 0;
      if (by > 1e-9) d = std::round(d / by) * by;
      g.angle = d;
    }
  } else {
    // Free (the gumball's own xy plane) or one of the three planes.
    Vec3 e1 = g.axes[0], e2 = g.axes[1];
    if (isPlane(g.active)) e1 = g.axes[(ax + 1) % 3], e2 = g.axes[(ax + 2) % 3];
    Plane pl{g.centre, e1, e2};
    Vec3 hit;
    if (render::intersect(ray, pl, hit)) {
      if (fresh) g.anchor = hit;
      Vec3 d = hit - g.anchor;
      if (isPlane(g.active) && g.shiftAtPress) {
        // Shift: scale in the two directions of the plane, about the gumball.
        const double was = (g.anchor - g.centre).length(), now = (hit - g.centre).length();
        double f = was > 1e-12 ? now / was : 1;
        f = 1 + (f - 1) * strength;
        if (g.fixed) f = *g.fixed;
        g.factor = std::max(1e-3, f);
        g.delta = {};
      } else {
        if (on) {
          // The gumball's centre goes to the snap; a plane square keeps to its own plane.
          d = *on - g.centre;
          if (!g.relocating && isPlane(g.active)) d = e1 * d.dot(e1) + e2 * d.dot(e2);
        } else {
          if (!g.relocating) d = d * strength;
          if (step > 0) d = e1 * gridded(d.dot(e1)) + e2 * gridded(d.dot(e2));
        }
        if (g.fixed && d.length() > 1e-9) d = d.normalized() * std::abs(*g.fixed);
        g.delta = d;
      }
    }
  }

  if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
  const int handle = g.active;
  const bool relocateOnce = gumballRelocateNext_;
  g.active = Gumball::None;
  g.typing.clear();
  if (!g.dragged) {
    g.relocating = 0;
    if (handle == Gumball::Menu || g.ctrlAtPress) {
      g.menu = true;
    } else if (!(ImGui::GetMouseClickedCount(ImGuiMouseButton_Left) > 1)) {
      // A click with no drag: ask for the value.
      g.pending = handle;
      g.pendingAt = ImGui::GetTime();
      g.typedAt = m;
      g.typedCopy = g.altAtPress || g.copy;
      g.view = index;
    }
    return;
  }
  if (relocateOnce) gumballRelocateNext_ = false;
  if (g.relocating == 2) {
    const Vec3 about = g.axes[ax];
    for (int i = 0; i < 3; ++i) g.turned[i] = rotateVec(g.axes[i], about, g.angle);
    g.turnedFor = g.placedFor = gumballKey();
    g.placed = g.centre;
    g.relocating = 0;
    return;
  }
  if (g.relocating) {
    g.relocating = 0;
    g.placed = g.centre + g.delta;
    g.placedFor = gumballKey();
    return;
  }
  const bool shift = ImGui::GetIO().KeyShift || g.shiftAtPress;
  if (handle == Gumball::Cut) return gumballCut(g.delta.dot(g.cutDir), shift, g.ctrlAtPress || ImGui::GetIO().KeyCtrl);
  if ((isMove(handle) || isPlane(handle)) && g.ctrlAtPress) return gumballExtrude(g.delta, false, false, false);
  if (isExt(handle)) {
    if (g.parts) return gumballExtrude(g.delta, false, false, false);
    return gumballExtrude(g.delta, shift, g.ctrlAtPress || ImGui::GetIO().KeyCtrl, false);
  }
  if (isRot(handle) && g.ctrlAtPress && !g.parts) return gumballLoftTurn(g.angle, g.axes[ax]);
  if (isPlane(handle) && g.shiftAtPress) return gumballApply(handle, g.factor, {}, false);
  double value = isRot(handle) ? g.angle : isScale(handle) ? g.factor : 0;
  gumballApply(handle, value, g.delta, g.uniform);
}

std::set<ObjectId> App::gumballKey() const {
  if (!doc_.selection().empty()) return {doc_.selection().begin(), doc_.selection().end()};
  std::set<ObjectId> k(subSel_.begin(), subSel_.end());
  for (auto& [id, i] : cpSel_) k.insert(id);
  return k;
}

// Extrude the selection by `delta`: both ways from where it is, or with open ends.
void App::gumballExtrude(const Vec3& delta, bool both, bool open, bool copy) {
  (void)copy;  // the extrusion is a new object; what it was made from stays
  Gumball& g = gumball_;
  if (delta.length() < 1e-9) return;
  if (g.parts) return extrudeSolidFaces(delta) ? void() : extrudeParts(delta);
  Transaction tx(doc_, "Extrude");
  CommandSession s(doc_, [this](const std::string& line) { print(line); });
  std::vector<ObjectId> from = g.ids, temps;
  if (both) {
    // The profile starts the same distance behind where it is.
    from.clear();
    for (auto id : g.ids)
      if (auto o = doc_.get(id)) {
        Object c = *o;
        c.id = kNoObject;
        c.history.reset();
        c.shape = geom::move({c.shape, c.names}, delta * -1.0).shape;
        from.push_back(doc_.add(std::move(c)));
      }
    temps = from;
  }
  doc_.selectOnly(from);
  s.cplane = Plane::worldXY();
  s.start("ExtrudeAlong");
  if (s.currentInput() && s.currentInput()->kind == InputKind::Objects) {
    s.feedObjects(from);
    s.enter();
  }
  s.feedPoint(g.centre);
  s.feedPoint(g.centre + delta * (both ? 2.0 : 1.0));
  if (s.status() == CommandSession::Status::Collecting) s.feedText(open ? "No" : "Yes");
  std::vector<ObjectId> made = s.status() == CommandSession::Status::Done ? s.lastCreated() : std::vector<ObjectId>{};
  for (auto id : temps)
    if (doc_.get(id)) doc_.remove(id);
  if (made.empty()) {
    if (s.status() == CommandSession::Status::Collecting) s.cancel();
    print("The gumball could not extrude that");
    doc_.selectOnly(g.ids);
    return;
  }
  doc_.selectOnly(made);
}

// The extrude dot on faces of a solid: the face's prism joins the solid, or is cut from it
// when pulled inward. False: the picked parts are not faces of solids.
bool App::extrudeSolidFaces(const Vec3& delta) {
  std::map<ObjectId, std::vector<ObjectId>> faces;
  for (auto r : subSel_) {
    auto o = doc_.get(refObject(r));
    if (!o || !isFaceRef(r) || o->kind() != GeomKind::Solid || o->subd) return false;
    faces[o->id].push_back(r);
  }
  if (faces.empty() || !cpSel_.empty()) return false;
  try {
    Transaction tx(doc_, "Extrude face");
    for (auto& [id, refs] : faces) {
      auto o = doc_.get(id);
      NamedShape body{o->shape, o->names};
      // The faces are read before the solid changes.
      std::vector<TopoDS_Shape> picked;
      for (auto r : refs) picked.push_back(shapeOfRef(doc_, r));
      for (const TopoDS_Shape& face : picked) {
        const auto f = srf::frameAt(face, geom::boundingBox(face).center());
        const Vec3 p = f.origin + delta.normalized() * std::min(1e-3, delta.length() / 2);
        BRepClass3d_SolidClassifier in(body.shape, gp_Pnt(p.x, p.y, p.z), 1e-7);
        const NamedShape prism = geom::extrude(NamedShape{face, {}}, delta, true);
        body = in.State() == TopAbs_IN ? geom::booleanDifference(body, {prism}) : geom::booleanUnion({body, prism});
      }
      Object c = *o;
      c.shape = body.shape, c.names = body.names;
      c.history.reset();
      doc_.replace(id, c);
    }
    if (gumballMerge_) {
      CommandSession s(doc_, [this](const std::string& line) { print(line); });
      std::string line = "MergeAllCoplanarFaces";
      for (auto& [id, refs] : faces) line += " #" + std::to_string(id);
      s.setScripted(true);
      s.start(line + " enter");
    }
    subSel_.clear();
    std::vector<ObjectId> done;
    for (auto& [id, refs] : faces) done.push_back(id);
    doc_.selectOnly(done);
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("The gumball could not extrude that face: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("The gumball could not extrude that face: ") + e.what());
  }
  return true;
}

// The cut handle: the curve's extrusion taken from the solids it meets (Ctrl: added to them).
void App::gumballCut(double distance, bool both, bool boss) {
  Gumball& g = gumball_;
  if (std::abs(distance) < 1e-9 || g.ids.size() != 1) return;
  const auto curve = doc_.get(g.ids[0]);
  if (!curve) return;
  try {
    Transaction tx(doc_, boss ? "Gumball boss" : "Gumball cut");
    const Vec3 dir = g.cutDir * distance;
    const bool closed = closedCurve(curve->shape);
    NamedShape profile{curve->shape, curve->names};
    if (both) profile = geom::move(profile, dir * -1.0);
    const NamedShape tool = geom::extrude(profile, both ? dir * 2.0 : dir, closed);
    const BBox reach = geom::boundingBox(tool.shape);
    std::vector<ObjectId> targets;
    for (auto id : doc_.objectIds()) {
      auto s = doc_.get(id);
      if (id == g.ids[0] || !s || !cuttableBy(*s) || !doc_.isSelectable(*s)) continue;
      const BBox b = measure::box(*s);
      if (b.min.x > reach.max.x + 1e-6 || b.max.x < reach.min.x - 1e-6 || b.min.y > reach.max.y + 1e-6 || b.max.y < reach.min.y - 1e-6 ||
          b.min.z > reach.max.z + 1e-6 || b.max.z < reach.min.z - 1e-6)
        continue;
      targets.push_back(id);
    }
    if (targets.empty()) return print("There is no solid there to cut");
    Object t;
    t.shape = tool.shape, t.names = tool.names, t.layer = doc_.state().currentLayer;
    const ObjectId cutter = doc_.add(std::move(t));
    CommandSession s(doc_, [this](const std::string& line) { print(line); });
    s.setScripted(true);
    std::string ids;
    for (auto id : targets) ids += " #" + std::to_string(id);
    const std::string c = " #" + std::to_string(cutter);
    s.start(!closed ? "BooleanSplit" + ids + " enter" + c + " enter Yes" : boss ? "BooleanUnion" + ids + c + " enter" : "BooleanDifference" + ids + " enter" + c + " enter Yes");
    if (s.status() == CommandSession::Status::Collecting) s.finishWithDefaults();
    if (s.status() != CommandSession::Status::Done) {
      if (s.status() == CommandSession::Status::Collecting) s.cancel();
      tx.cancel();
      print("The gumball could not cut there");
    }
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("The gumball could not cut there: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("The gumball could not cut there: ") + e.what());
  }
  doc_.selectOnly(g.ids);
}

// Ctrl on an arc: a straight surface from each curve to where it was turned to.
void App::gumballLoftTurn(double degrees, const Vec3& axis) {
  Gumball& g = gumball_;
  if (std::abs(degrees) < 1e-9) return;
  try {
    Transaction tx(doc_, "Gumball loft");
    gp_Trsf t;
    t.SetRotation(gp_Ax1(gp_Pnt(g.centre.x, g.centre.y, g.centre.z), gp_Dir(axis.x, axis.y, axis.z)), degrees * kPiG / 180);
    std::vector<ObjectId> made;
    for (auto id : g.ids) {
      auto o = doc_.get(id);
      if (!o || o->annotation || o->kind() != GeomKind::Curve) continue;
      Object c;
      c.shape = geom::transform({o->shape, o->names}, t).shape, c.layer = o->layer;
      const ObjectId turned = doc_.add(c);
      const NamedShape loft = geom::loft({{o->shape, o->names}, {c.shape, {}}}, false, true);
      doc_.remove(turned);
      Object s;
      s.shape = loft.shape, s.names = loft.names, s.layer = doc_.state().currentLayer;
      made.push_back(doc_.add(std::move(s)));
    }
    if (made.empty()) return print("Ctrl on a rotation arc lofts curves; select a curve first");
    doc_.selectOnly(made);
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("The gumball could not loft that: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("The gumball could not loft that: ") + e.what());
  }
}

// Alt with picked parts: copies of the faces and edges, as objects of their own, and points where
// control points would have gone. What they were picked from stays as it is.
void App::gumballCopyParts(const std::function<Vec3(const Vec3&)>& f, const std::optional<gp_Trsf>& rigid) {
  try {
    if (!subSel_.empty() && !rigid) throw GeometryError("copies of faces and edges can be moved, turned and scaled evenly");
    Transaction tx(doc_, "Gumball copy");
    std::vector<ObjectId> made;
    auto put = [&](const TopoDS_Shape& s, ObjectId from) {
      Object o;
      o.shape = s;
      o.layer = doc_.get(refObject(from))->layer;
      o.names = nameFresh(o.shape, nextTag("partcopy"));
      made.push_back(doc_.add(std::move(o)));
    };
    for (auto r : subSel_) put(geom::transform({shapeOfRef(doc_, r), {}}, *rigid).shape, r);
    for (auto& p : std::vector<PickedPart>(pickedParts()))
      if (p.what == PickedPart::What::Points) {
        const auto net = *controlNet(p.id);
        for (int i : p.at) put(geom::point(f(net.points[std::size_t(i)])).shape, p.id);
      }
    if (made.empty()) return print("There was nothing to copy");
    subSel_.clear();
    cpSel_.clear();
    doc_.selectOnly(made);
    print("Copied " + std::to_string(made.size()) + (made.size() == 1 ? " part" : " parts") + " as new objects");
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Could not copy the picked parts: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("Could not copy the picked parts: ") + e.what());
  }
}

void App::gumballApply(int handle, double value, const Vec3& delta, bool uniform) {
  Gumball& g = gumball_;
  int ax = axisOf(handle);
  const bool planeScale = isPlane(handle) && value > 0 && delta.length() < 1e-12;
  if ((isMove(handle) || isExt(handle) || isPlane(handle) || handle == Gumball::Free) && !planeScale && delta.length() < 1e-9) return;
  if (isRot(handle) && std::abs(value) < 1e-9) return;
  if ((isScale(handle) || planeScale) && std::abs(value - 1) < 1e-12) return;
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
    if (isExt(handle)) return gumballExtrude(delta, false, false, false);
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
    } else if (planeScale) {
      f = [=](const Vec3& p) { return p + ((p - c) - u * (p - c).dot(u)) * (value - 1); };
    } else {
      t.SetTranslation(gp_Vec(delta.x, delta.y, delta.z));
      rigid = t, f = [=](const Vec3& p) { return p + delta; };
    }
    if (g.copy || ImGui::GetIO().KeyAlt) return gumballCopyParts(f, rigid);
    if (changeParts(isRot(handle) ? "Rotate parts" : isScale(handle) || planeScale ? "Scale parts" : "Move parts", f, rigid) && !g.placedFor.empty() && !isRot(handle) && !isScale(handle)) g.placed = g.placed + delta;
    return;
  }
  // Alt tapped or held: the change goes to a copy, and the originals stay.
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
  s.setScripted(true);  // options start from their defaults, and what is used here is not remembered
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
  if (planeScale || (isScale(handle) && !uniform)) {
    s.cplane = Plane{g.centre, g.axes[0], g.axes[1]};
    s.start("ScaleNU");
    feedIds();
    s.feedPoint(g.centre);
    for (int k = 0; k < 3; ++k) {
      std::snprintf(num, sizeof num, "%.10g", (planeScale ? k != ax : k == ax) ? value : 1.0);
      s.feedText(num);
    }
  } else if (isMove(handle) || isPlane(handle) || handle == Gumball::Free) {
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
    s.start("Scale");
    feedIds();
    s.feedPoint(g.centre);
    std::snprintf(num, sizeof num, "%.10g", value);
    s.feedText(num);
  } else if (isExt(handle)) {
    return gumballExtrude(delta, false, false, false);
  }
  if (s.status() != CommandSession::Status::Done) {
    print("The gumball could not apply that change");
    if (s.status() == CommandSession::Status::Collecting) s.cancel();
  }
  // A gumball that was moved goes along with what it moved.
  if (!g.placedFor.empty()) {
    if (isMove(handle) || isPlane(handle) || handle == Gumball::Free) g.placed = g.placed + delta;
    g.placedFor = {g.ids.begin(), g.ids.end()};
  }
  doc_.selectOnly(g.ids);
  g.copy = false;
}

// The small box that takes a typed value after a click on a handle. Shift with Enter, Tab,
// Space or a right click goes the other way.
// A number typed straight after the click on a handle, before its box is up, goes into that box.
void App::gumballTypeAhead() {
  Gumball& g = gumball_;
  ImGuiIO& io = ImGui::GetIO();
  if (g.pending >= 0 && !io.InputQueueCharacters.empty()) {
    const ImWchar c = io.InputQueueCharacters[0];
    if ((c < '0' || c > '9') && c != '.' && c != '-' && c != '+') return;
    g.typedOpen = true, g.typedHandle = g.pending, g.pending = Gumball::None;
    g.typed.clear();
    g.typedHasKeys = g.typedEnter = false;
  }
  if (!g.typedOpen || g.typedHasKeys) return;
  for (ImWchar c : io.InputQueueCharacters)
    if (c < 128 && std::isprint(int(c))) g.typed += char(c);
  io.InputQueueCharacters.resize(0);
  if (!g.typed.empty() && g.typed.back() == ' ') g.typed.pop_back(), g.typedEnter = true;
  for (ImGuiKey k : {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space}) {
    if (k != ImGuiKey_Space && ImGui::IsKeyPressed(k, false)) g.typedEnter = true;
    ImGui::SetKeyOwner(k, ImHashStr("##gumballkeys"), ImGuiInputFlags_LockThisFrame);   // not for the command line
  }
}

void App::gumballTypedInput() {
  Gumball& g = gumball_;
  if (!g.typedOpen) return;
  int h = g.typedHandle;
  const char* what = isRot(h)                                ? "Angle in degrees"
                     : isScale(h)                            ? "Factor, or a size (10mm, +2mm, -2mm)"
                     : isExt(h) || h == Gumball::Cut         ? "Extrude distance"
                     : isPlane(h) || h == Gumball::Free      ? "Move by x,y in that plane"
                                                             : "Move distance";
  ImGui::SetNextWindowPos({g.typedAt.x + 12, g.typedAt.y + 12});
  ImGui::Begin("##gumballtyped", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoFocusOnAppearing);
  ImGui::TextUnformatted(what);
  if (isScale(h)) ImGui::Checkbox("All three axes", &g.typedUniform);
  ImGui::SetNextItemWidth(200);
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  auto atEnd = [](ImGuiInputTextCallbackData* d) {
    auto& box = *static_cast<Gumball*>(d->UserData);
    if (!box.typedHasKeys && d->BufTextLen > 0) d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen;   // what was typed ahead stays
    return 0;
  };
  bool enter = ImGui::InputText("##v", &g.typed, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackAlways, atEnd, &g);
  g.typedHasKeys = ImGui::IsItemActive();
  if (std::exchange(g.typedEnter, false) && !g.typed.empty()) enter = true;
  if (!g.typed.empty() && g.typed.back() == ' ') g.typed.pop_back(), enter = true;  // Space is Enter here too
  ImGui::SameLine();
  bool ok = ImGui::Button("OK");
  ImGui::SameLine();
  const bool shift = ImGui::GetIO().KeyShift;
  if (shift && (ImGui::IsKeyPressed(ImGuiKey_Tab, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) enter = true;
  bool cancel = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsWindowHovered() && !ImGui::IsWindowAppearing());
  ImGui::End();
  if (cancel) {
    g.typedOpen = false;
    return;
  }
  if (!(enter || ok)) return;
  g.typedOpen = false;
  g.ids.assign(doc_.selection().begin(), doc_.selection().end());
  g.copy = g.typedCopy;
  int ax = axisOf(h);
  const double way = shift ? -1 : 1;
  const LengthUnit unit = doc_.state().units;
  if (isPlane(h) || h == Gumball::Free) {
    double a = 0, b = 0;
    const std::size_t comma = g.typed.find(',');
    if (!parseLengthText(g.typed.substr(0, comma), unit, a) || (comma != std::string::npos && !parseLengthText(g.typed.substr(comma + 1), unit, b)))
      return print("Type x,y, for example 10,5");
    Vec3 e1 = g.axes[0], e2 = g.axes[1];
    if (isPlane(h)) e1 = g.axes[(ax + 1) % 3], e2 = g.axes[(ax + 2) % 3];
    return gumballApply(h, 0, (e1 * a + e2 * b) * way, false);
  }
  if (isScale(h)) {
    double val = 0;
    const auto size = lengthInMm(g.typed);
    if (size) {
      // A length is the new size along the axis; with + or - it grows or shrinks the size.
      const double now = 2 * g.half[ax];
      if (now < 1e-9) return print("There is no size along that direction to change");
      const double typed = *size / unitToMm(unit);
      const bool by = !g.typed.empty() && (g.typed[0] == '+' || g.typed[0] == '-');
      val = (by ? now + typed : typed) / now;
      if (val <= 0) return print("That would leave no size");
    } else if (!parseLengthText(g.typed, unit, val) || val == 0) {
      return print("Type a factor, or a size such as 25mm");
    }
    return gumballApply(h, val * way, {}, g.typedUniform);
  }
  double val = 0;
  if (!parseLengthText(g.typed, unit, val)) return print(isRot(h) ? "Type a number of degrees" : "Type a length, for example 25 or 2.5m");
  val *= way;
  if (isRot(h)) return gumballApply(h, val, {}, false);
  if (h == Gumball::Cut) return gumballCut(val, false, false);
  if (isExt(h)) return gumballExtrude(g.axes[ax] * val, false, false, false);
  gumballApply(h, val, g.axes[ax] * val, false);
}

// The menu of the ball (and of a right click, or a Ctrl+click, on the gumball).
void App::gumballMenu() {
  Gumball& g = gumball_;
  if (g.menu) ImGui::OpenPopup("##gumballmenu"), g.menu = false;
  if (!ImGui::BeginPopup("##gumballmenu")) return;
  bool changed = false;
  if (ImGui::MenuItem("Reset gumball")) g.placedFor.clear(), g.turnedFor.clear();
  if (ImGui::MenuItem("Auto reset", nullptr, gumballReset_)) gumballReset_ = !gumballReset_, g.turnedFor.clear(), changed = true;
  if (ImGui::MenuItem("Gumball on", nullptr, gumballOn_)) gumballOn_ = !gumballOn_, changed = true;
  ImGui::Separator();
  const std::pair<const char*, GumballAlign> ways[] = {{"Align to CPlane", GumballAlign::CPlane}, {"Align to object", GumballAlign::Object},
                                                        {"Align to world", GumballAlign::World}, {"Align to view", GumballAlign::View}};
  for (auto& [name, way] : ways)
    if (ImGui::MenuItem(name, nullptr, gumballAlign_ == way)) gumballAlign_ = way, g.placedFor.clear(), g.turnedFor.clear(), changed = true;
  ImGui::Separator();
  if (ImGui::MenuItem("Snappy dragging", nullptr, gumballSnappy_)) gumballSnappy_ = true, changed = true;
  if (ImGui::MenuItem("Smooth dragging", nullptr, !gumballSnappy_)) gumballSnappy_ = false, changed = true;
  if (ImGui::MenuItem("Merge faces after extrude", nullptr, gumballMerge_)) gumballMerge_ = !gumballMerge_, changed = true;
  if (ImGui::MenuItem("Rotate view around gumball", nullptr, gumballOrbit_)) gumballOrbit_ = !gumballOrbit_, changed = true;
  float strength = float(gumballStrength_);
  ImGui::SetNextItemWidth(120 * uiPx());
  if (ImGui::SliderFloat("Drag strength", &strength, 1, 100, "%.0f%%")) gumballStrength_ = strength;
  if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
  ImGui::Separator();
  if (ImGui::MenuItem("Settings...")) optionsAt("Gumball");
  ImGui::EndPopup();
  if (changed) savePrefs();
}

std::vector<render::OverlayLine> App::gumballPreview(int index) {
  std::vector<render::OverlayLine> out;
  const Gumball& g = gumball_;
  (void)index;  // drawn in every view
  if (g.active < 0 || !g.box.valid() || !g.dragged) return out;
  int ax = axisOf(g.active);
  const Color col{230, 120, 30};
  if (g.relocating == 2) {
    for (int i = 0; i < 3; ++i) out.push_back({g.centre, g.centre + rotateVec(g.axes[i], g.axes[ax], g.angle) * g.size, col});
    return out;
  }
  if (g.relocating) {
    out.push_back({g.centre, g.centre + g.delta, col});
    return out;
  }
  const bool planeScale = isPlane(g.active) && g.shiftAtPress;
  // The objects themselves, where they would go.
  auto to = [&](const Vec3& p) {
    Vec3 d = p - g.centre;
    if (isRot(g.active)) return g.centre + rotateVec(d, g.axes[ax], g.angle);
    if (isScale(g.active)) return g.uniform ? g.centre + d * g.factor : p + g.axes[ax] * (d.dot(g.axes[ax]) * (g.factor - 1));
    if (planeScale) return p + (d - g.axes[ax] * d.dot(g.axes[ax])) * (g.factor - 1);
    return p + g.delta;
  };
  if (g.parts) partsMoved(out, to, col);
  else addMoved(out, g.ids, to, col);
  if (isMove(g.active) || isExt(g.active) || isPlane(g.active) || g.active == Gumball::Free || g.active == Gumball::Cut)
    out.push_back({g.centre, g.centre + g.delta, col});
  return out;
}

void App::gumballDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                      std::uint32_t ph) {
  const Gumball& g = gumball_;
  bool show = gumballOn_ && persona_ != Persona::Structural && !pushPulling() &&   // Push Pull has tools of its own
              !materialsUi_->handles().on() && session_.status() != CommandSession::Status::Collecting && (!doc_.selection().empty() || (g.parts && !(subSel_.empty() && cpSel_.empty())));
  if (!show || (g.active >= 0 && g.view != index) || g.size <= 0) return;
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  const float px = uiPx();
  const GumballHandles& has = gumballHandles_;
  const ImU32 axisCol[3] = {ink(prefs_.colGbX), ink(prefs_.colGbY), ink(prefs_.colGbZ)};
  const double planeLo = std::max(0.02, (prefs_.gbPlaneAt - prefs_.gbPlaneSize / 2) / gumballRadius_);
  const double planeHi = (prefs_.gbPlaneAt + prefs_.gbPlaneSize / 2) / gumballRadius_;
  const float tipL = float(prefs_.gbTipLength) * px, tipW = float(prefs_.gbTipWidth / 2) * px;
  const float scaleHalf = float(prefs_.gbScaleSize / 2) * px, extrudeR = float(prefs_.gbExtrudeSize / 2) * px;
  Vec3 centre = g.centre;
  if (g.active >= 0 && g.dragged && (g.relocating == 1 || isMove(g.active) || isPlane(g.active) || g.active == Gumball::Free)) centre += g.delta;
  ImVec2 cs;
  if (!proj(centre, cs)) return;
  const ImU32 hot = IM_COL32(255, 200, 40, 255);
  auto lit = [&](int h) { return g.hover == h || g.active == h; };
  const Vec3 look = v.cam.perspective() ? (centre - v.cam.eye()).normalized() : v.cam.forward();
  for (int i = 0; i < 3; ++i) {
    ImVec2 a, b, l, r;
    bool arrow = proj(centre + g.axes[i] * (g.size * 0.25), a) && proj(centre + g.axes[i] * g.size, b) &&
                 std::hypot(b.x - a.x, b.y - a.y) >= 8;  // an axis pointing at the viewer has no arrow
    if (arrow) {
      if (has.move && prefs_.gbAxisWidth > 0) {
        ImU32 col = lit(Gumball::MoveX + i) ? hot : axisCol[i];
        dl->AddLine(a, b, col, float(prefs_.gbAxisWidth) * px);
        // Arrowhead in screen space.
        float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
        dx /= len, dy /= len;
        l = {b.x - dx * tipL - dy * tipW, b.y - dy * tipL + dx * tipW};
        r = {b.x - dx * tipL + dy * tipW, b.y - dy * tipL - dx * tipW};
        dl->AddTriangleFilled(b, l, r, col);
      }
      // Scale square: on the shaft, or (Absolute) out at the edge of what it scales.
      ImVec2 sq;
      const double at = gumballSizes_ && g.half[i] > 0 ? g.half[i] : g.size * kScaleAt;
      if (has.scale && prefs_.gbScaleSize > 0 && proj(centre + g.axes[i] * at, sq)) {
        ImU32 sc = lit(Gumball::ScaleX + i) ? hot : axisCol[i];
        if (gumballSizes_) dl->AddLine(a, sq, (sc & 0x00FFFFFF) | 0x90000000, px);
        dl->AddRectFilled({sq.x - scaleHalf, sq.y - scaleHalf}, {sq.x + scaleHalf, sq.y + scaleHalf}, sc);
        dl->AddRect({sq.x - scaleHalf - px, sq.y - scaleHalf - px}, {sq.x + scaleHalf + px, sq.y + scaleHalf + px}, IM_COL32(20, 20, 20, 200));
      }
      // Extrude dot past the tip.
      ImVec2 ed;
      if (has.extrude && g.extrudes && prefs_.gbExtrudeSize > 0 && proj(centre + g.axes[i] * (g.size * kExtrudeAt), ed)) {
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
    for (int k = 0; has.rotate && prefs_.gbArcWidth > 0 && k <= 12; ++k) {
      double t = kPiG / 2 * k / 12;
      ImVec2 q;
      if (!proj(centre + (ej * std::cos(t) + ek * std::sin(t)) * (g.size * kArcR), q)) break;
      if (k) dl->AddLine(prev, q, rc, float(prefs_.gbArcWidth) * px);
      prev = q;
    }
    // Plane square between the other two axes, coloured like the axis it is square to.
    ImVec2 q[4];
    if (has.plane && prefs_.gbPlaneSize > 0 && std::abs(look.dot(g.axes[i])) >= std::cos(std::min(89.0, gumballPlaneAngle_) * kPiG / 180) - 1e-9 &&
        proj(centre + (ej * planeLo + ek * planeLo) * g.size, q[0]) &&
        proj(centre + (ej * planeHi + ek * planeLo) * g.size, q[1]) &&
        proj(centre + (ej * planeHi + ek * planeHi) * g.size, q[2]) &&
        proj(centre + (ej * planeLo + ek * planeHi) * g.size, q[3])) {
      ImU32 pc = lit(Gumball::PlaneX + i) ? IM_COL32(255, 200, 40, 200) : (axisCol[i] & 0x00FFFFFF) | 0x70000000;
      dl->AddQuadFilled(q[0], q[1], q[2], q[3], pc);
    }
  }
  if (ImVec2 c; has.cut && g.canCut && proj(centre + g.cutDir * (g.size * kCutAt), c)) {
    const ImU32 col = lit(Gumball::Cut) ? hot : IM_COL32(60, 60, 60, 255);
    dl->AddRect({c.x - 5 * px, c.y - 5 * px}, {c.x + 5 * px, c.y + 5 * px}, col, 0.0f, 0, 2.0f * px);
    dl->AddLine({c.x - 5 * px, c.y + 5 * px}, {c.x + 5 * px, c.y - 5 * px}, col, 1.5f * px);
  }
  if (has.menu && prefs_.gbMenuSize > 0) {
    const float ring = float(prefs_.gbMenuAt * ImGui::GetFontSize() / 13.0), r = float(prefs_.gbMenuSize / 2) * px;
    const ImVec2 ball{cs.x + kMenuX * ring, cs.y + kMenuY * ring};
    dl->AddLine(cs, ball, IM_COL32(90, 90, 90, 120), px);
    dl->AddCircleFilled(ball, r, lit(Gumball::Menu) ? hot : ink(prefs_.colGbMenu));
    dl->AddCircle(ball, r + px, IM_COL32(20, 20, 20, 220));
  }
  ImU32 fc = lit(Gumball::Free) ? hot : IM_COL32(240, 240, 240, 255);
  dl->AddRectFilled({cs.x - 5 * px, cs.y - 5 * px}, {cs.x + 5 * px, cs.y + 5 * px}, fc);
  dl->AddRect({cs.x - 6 * px, cs.y - 6 * px}, {cs.x + 6 * px, cs.y + 6 * px}, IM_COL32(20, 20, 20, 255));
  if (g.active >= 0 && g.view == index && (g.dragged || !g.typing.empty())) {
    char lab[96];
    if (g.relocating == 2) std::snprintf(lab, sizeof lab, "turn gumball %.4g\xC2\xB0", g.angle);
    else if (g.relocating) std::snprintf(lab, sizeof lab, "move gumball %.6g", g.delta.length());
    else if (isRot(g.active)) std::snprintf(lab, sizeof lab, "%s%s%.4g\xC2\xB0", g.copy ? "copy, " : "", g.ctrlAtPress ? "loft " : "", g.angle);
    else if (isScale(g.active) || (isPlane(g.active) && g.shiftAtPress)) std::snprintf(lab, sizeof lab, "x %.4g%s", g.factor, g.uniform ? " (all)" : "");
    else std::snprintf(lab, sizeof lab, "%s%s%.6g", g.copy ? "copy, " : "", g.active == Gumball::Cut ? (g.ctrlAtPress ? "boss " : "cut ") : isExt(g.active) || g.ctrlAtPress ? "extrude " : "", g.delta.length());
    std::string text = lab;
    if (!g.typing.empty()) text += "   typing " + g.typing;
    ImVec2 m = ImGui::GetIO().MousePos;
    dl->AddText({m.x + 14 * px, m.y + 10 * px}, IM_COL32(20, 20, 20, 255), text.c_str());
  }
}

}  // namespace ak::app
