// View and display commands typed on the command line: Zoom, Pan, RotateView, SetView,
// Plan, Isometric, NamedView, UndoView, viewport layout, snap and gumball switches,
// ShowDir and ShowEnds, ViewCaptureToFile and the command-line helpers.
#include "app.hpp"

#include <akriti/layouts.hpp>
#include <akriti/geometry.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>

#include <GLFW/glfw3.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <sstream>

namespace ak::app {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

bool sameCamera(const render::Camera& a, const render::Camera& b) {
  return a.kind == b.kind && a.parallel == b.parallel && (a.target - b.target).length() < 1e-9 &&
         std::abs(a.distance - b.distance) < 1e-9 && std::abs(a.orthoHeight - b.orthoHeight) < 1e-9 &&
         std::abs(a.yawDeg - b.yawDeg) < 1e-9 && std::abs(a.pitchDeg - b.pitchDeg) < 1e-9 && a.rollDeg == b.rollDeg;
}

std::string saveCamera(const render::Camera& c) {
  char buf[300];
  std::snprintf(buf, sizeof buf, "%s %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %d %.17g", render::viewName(c.kind),
                c.yawDeg, c.pitchDeg, c.distance, c.orthoHeight, c.fovYDeg, c.target.x, c.target.y, c.target.z,
                c.parallel ? 1 : 0, c.rollDeg);
  return buf;
}

bool loadCamera(const std::string& s, render::Camera& c) {
  std::stringstream ss(s);
  std::string kind;
  int par = 0;
  render::Camera r = c;
  if (!(ss >> kind >> r.yawDeg >> r.pitchDeg >> r.distance >> r.orthoHeight >> r.fovYDeg >> r.target.x >> r.target.y >>
        r.target.z))
    return false;
  ss >> par;
  if (!(ss >> r.rollDeg)) r.rollDeg = 0;
  r.kind = render::viewFromName(kind);
  r.parallel = par != 0 && r.kind == render::ViewKind::Perspective;
  c = r;
  return true;
}

BBox boxOf(const Document& d, const std::set<ObjectId>& ids) {
  BBox b;
  for (auto id : ids)
    if (auto o = d.get(id)) b.add(geom::boundingBox(o->shape));
  return b;
}

// A few short lines making an arrowhead at `tip` pointing along `dir`.
void arrow(std::vector<render::OverlayLine>& out, const Vec3& from, const Vec3& tip, const Vec3& side, Color c) {
  Vec3 d = tip - from;
  double len = d.length();
  if (len < 1e-12) return;
  Vec3 u = d * (1 / len);
  Vec3 s = side - u * side.dot(u);
  if (s.length() < 1e-9) s = std::abs(u.z) < 0.9 ? u.cross({0, 0, 1}) : u.cross({1, 0, 0});
  s = s.normalized() * (len * 0.2);
  Vec3 back = tip - u * (len * 0.3);
  out.push_back({from, tip, c});
  out.push_back({tip, back + s, c});
  out.push_back({tip, back - s, c});
}

}  // namespace

std::string App::saveCameraText(const render::Camera& c) { return saveCamera(c); }
bool App::cameraFromText(const std::string& s, render::Camera& c) { return loadCamera(s, c); }

// "<name> 1.png", or the next number that is free, among the user's pictures.
std::string App::freePicturePath(const std::string& name) {
  std::filesystem::path dir = std::filesystem::current_path();
  if (const char* home = std::getenv("USERPROFILE")) dir = std::filesystem::path(home) / "Pictures";
  else if (const char* home2 = std::getenv("HOME")) dir = std::filesystem::path(home2);
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) dir = std::filesystem::current_path();
  for (int n = 1; n < 10000; ++n)
    if (auto p = dir / (name + " " + std::to_string(n) + ".png"); !std::filesystem::exists(p, ec) && !std::filesystem::exists(dir / (name + " " + std::to_string(n)), ec)) return p.string();
  return (dir / (name + ".png")).string();
}

void App::saveView(ViewPanel& v) {
  if (!v.camUndo.empty() && sameCamera(v.camUndo.back(), v.cam)) return;
  v.camUndo.push_back(v.cam);
  if (v.camUndo.size() > 50) v.camUndo.erase(v.camUndo.begin());
  v.camRedo.clear();
}

std::vector<render::OverlayLine> App::directionOverlay(const ViewPanel& v) {
  std::vector<render::OverlayLine> out;
  if (showCamera_ && !v.cam.perspective())
    for (auto& x : views_) {
      // The camera of each perspective view: its eye, target and field of view.
      if (!x.cam.perspective() || x.size.y < 1) continue;
      const Color cc{200, 90, 200};
      Vec3 e = x.cam.eye(), t = x.cam.target;
      double hh = x.cam.distance * std::tan(x.cam.fovYDeg * kPi / 360), ww = hh * x.size.x / x.size.y;
      Vec3 r = x.cam.right() * ww, u = x.cam.up() * hh;
      const Vec3 q[4] = {t - r - u, t + r - u, t + r + u, t - r + u};
      for (int i = 0; i < 4; ++i) out.push_back({e, q[i], cc}), out.push_back({q[i], q[(i + 1) % 4], cc});
      out.push_back({e, t, cc});
    }
  // Dir shows its arrows while it asks whether to flip, as Rhino does.
  std::set<ObjectId> dirs = showDir_;
  if (session_.status() == CommandSession::Status::Collecting && session_.command() && session_.command()->name == "Dir")
    for (auto id : session_.objectsGiven(0)) dirs.insert(id);
  if (dirs.empty() && showEnds_.empty()) return out;
  double px = v.cam.mmPerPixel(std::max(1.f, v.size.y));
  const double arrowLen = 28 * px, mark = 5 * px;
  const Color dirColour{230, 120, 0}, normColour{0, 150, 220}, endColour{200, 0, 60};
  std::erase_if(showDir_, [&](ObjectId id) { return !doc_.get(id); });
  for (auto id : dirs) {
    auto o = doc_.get(id);
    if (!o || !doc_.isVisible(*o)) continue;
    try {
      if (o->kind() == GeomKind::Curve) {
        // Arrows along each curve, in its direction.
        for (TopExp_Explorer e(o->shape, TopAbs_EDGE); e.More(); e.Next()) {
          BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
          double a = c.FirstParameter(), b = c.LastParameter();
          bool rev = e.Current().Orientation() == TopAbs_REVERSED;
          for (int k = 0; k < 5; ++k) {
            double t = a + (b - a) * (k + 0.5) / 5;
            gp_Pnt p;
            gp_Vec d;
            c.D1(t, p, d);
            if (d.Magnitude() < 1e-12) continue;
            Vec3 pv{p.X(), p.Y(), p.Z()}, dv{d.X(), d.Y(), d.Z()};
            dv = dv.normalized() * (rev ? -arrowLen : arrowLen);
            arrow(out, pv, pv + dv, v.cam.up(), dirColour);
          }
        }
      } else {
        // Surface normals on a small grid of each face, pointing out.
        for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next()) {
          TopoDS_Face f = TopoDS::Face(e.Current());
          BRepAdaptor_Surface s(f);
          double u0 = s.FirstUParameter(), u1 = s.LastUParameter(), v0 = s.FirstVParameter(), v1 = s.LastVParameter();
          if (!std::isfinite(u0) || !std::isfinite(u1) || !std::isfinite(v0) || !std::isfinite(v1)) continue;
          for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
              double u = u0 + (u1 - u0) * (i + 0.5) / 3, w = v0 + (v1 - v0) * (j + 0.5) / 3;
              BRepLProp_SLProps pr(s, u, w, 1, 1e-7);
              if (!pr.IsNormalDefined()) continue;
              gp_Dir n = pr.Normal();
              if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
              gp_Pnt p = pr.Value();
              Vec3 pv{p.X(), p.Y(), p.Z()};
              arrow(out, pv, pv + Vec3{n.X(), n.Y(), n.Z()} * arrowLen, v.cam.up(), normColour);
            }
        }
      }
    } catch (const std::exception&) {
    } catch (...) {
    }
  }
  for (auto it = showEnds_.begin(); it != showEnds_.end();) {
    auto o = doc_.get(*it);
    if (!o) {
      it = showEnds_.erase(it);
      continue;
    }
    ++it;
    if (!doc_.isVisible(*o) || o->kind() != GeomKind::Curve) continue;
    // A small square round each free end (a closed curve has none).
    std::map<int, int> uses;
    TopTools_IndexedMapOfShape verts;
    TopExp::MapShapes(o->shape, TopAbs_VERTEX, verts);
    for (TopExp_Explorer e(o->shape, TopAbs_EDGE); e.More(); e.Next()) {
      TopoDS_Vertex a, b;
      TopExp::Vertices(TopoDS::Edge(e.Current()), a, b);
      if (!a.IsNull()) uses[verts.FindIndex(a)]++;
      if (!b.IsNull()) uses[verts.FindIndex(b)]++;
    }
    Vec3 r = v.cam.right() * mark, u = v.cam.up() * mark;
    for (auto [i, n] : uses) {
      if (n != 1) continue;
      gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(verts(i)));
      Vec3 c{p.X(), p.Y(), p.Z()};
      out.push_back({c - r - u, c + r - u, endColour});
      out.push_back({c + r - u, c + r + u, endColour});
      out.push_back({c + r + u, c - r + u, endColour});
      out.push_back({c - r + u, c - r - u, endColour});
    }
  }
  return out;
}

bool App::viewCommand(const std::string& line) {
  if (sceneCommand(line)) return true;
  std::vector<std::string> w;
  {
    std::stringstream ss(line);
    std::string t;
    while (ss >> t) w.push_back(t);
  }
  if (w.empty()) return false;
  const std::string h = lower(w[0]);
  auto arg = [&](std::size_t i) { return i < w.size() ? lower(w[i]) : std::string(); };
  auto num = [&](std::size_t i, double def) {
    if (i >= w.size()) return def;
    char* end = nullptr;
    double d = std::strtod(w[i].c_str(), &end);
    return end && *end == 0 ? d : def;
  };
  ViewPanel& v = views_[activeView_];
  const double aspect = v.size.y > 1 ? double(v.size.x) / v.size.y : 1.5;
  auto onOff = [&](bool& flag, const std::string& what) {
    std::string a = arg(1);
    if (a == "on" || a == "yes") flag = true;
    else if (a == "off" || a == "no") flag = false;
    else flag = !flag;
    print(what + (flag ? " on" : " off"));
    savePrefs();
    return true;
  };
  auto selectionOrAll = [&]() {
    std::set<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
    if (ids.empty() && arg(1) == "all")
      for (auto id : doc_.objectIds())
        if (auto o = doc_.get(id); o && doc_.isVisible(*o)) ids.insert(id);
    return ids;
  };
  auto viewByName = [&](const std::string& n) -> int {
    for (auto& p : panes_)
      if (const int i = p.view; lower(views_[i].title) == n || lower(render::viewName(views_[i].cam.kind)) == n) return i;
    return -1;
  };

  // ---- zooming and panning
  if (h == "zoom") {
    std::string a = arg(1);
    if (a.empty() || a == "extents" || a == "e") {
      saveView(v);
      v.fitPending = true;
    } else if (a == "all" || a == "a") {
      const std::string what = arg(2);
      if (what == "selected" || what == "s") {
        const BBox b = boxOf(doc_, {doc_.selection().begin(), doc_.selection().end()});
        if (!b.valid()) return print("Select objects first, then Zoom All Selected"), true;
        for (auto& x : views_) {
          saveView(x);
          const double fov = x.cam.fovYDeg;
          x.cam.zoomExtents(b, aspect);
          x.cam.fovYDeg = fov;
        }
      } else {
        for (auto& x : views_) saveView(x), x.fitPending = true;
      }
    } else if (a == "selected" || a == "s") {
      BBox b = boxOf(doc_, {doc_.selection().begin(), doc_.selection().end()});
      if (!b.valid()) {
        print("Select objects first, then Zoom Selected");
        return true;
      }
      saveView(v);
      double fov = v.cam.fovYDeg;
      v.cam.zoomExtents(b, aspect);
      v.cam.fovYDeg = fov;
    } else if (a == "in" || a == "out") {
      saveView(v);
      v.cam.zoom(a == "in" ? 0.5 : 2.0);
    } else if (a == "factor" || a == "f") {
      double f = num(2, 2);
      if (f <= 0) return print("Zoom Factor needs a number above zero"), true;
      saveView(v);
      v.cam.zoom(1 / f);
    } else if (a == "target") {
      if (doc_.selection().empty()) return print("Select objects first; Zoom Target centres the view on them"), true;
      saveView(v);
      v.cam.target = boxOf(doc_, {doc_.selection().begin(), doc_.selection().end()}).center();
    } else if (a == "window" || a == "w") {
      zoomWindow_ = true;
      print("Drag a rectangle round what you want to see");
    } else {
      print("Zoom Window, Extents, All, Selected, In, Out, Factor <n> or Target");
    }
    return true;
  }
  if (h == "zoomnaked") {
    BBox b;
    for (auto id : doc_.selection())
      if (auto o = doc_.get(id))
        try {
          for (auto& wire : srf::dupBorder(o->shape)) b.add(geom::boundingBox(wire));
        } catch (const std::exception&) {
        }
    if (!b.valid()) return print("No naked edges in the selection"), true;
    saveView(v);
    v.cam.zoomExtents(b, aspect);
    return true;
  }
  if (h == "zoomlens" || h == "perspectiveangle") {
    if (w.size() < 2) {
      print(h == "zoomlens" ? "ZoomLens <lens length in mm>, for example 50" : "PerspectiveAngle <degrees>");
      return true;
    }
    // A 35 mm camera's frame is 24 mm high.
    const double lens = 12.0 / std::tan(v.cam.fovYDeg * kPi / 360);
    double n = h == "zoomlens" && arg(1) == "in" ? lens * 1.2 : h == "zoomlens" && arg(1) == "out" ? lens / 1.2 : num(1, 0);
    if (n <= 0) return print("Give a number above zero"), true;
    double fov = h == "zoomlens" ? 2 * std::atan(12.0 / n) * 180 / kPi : n;
    fov = std::clamp(fov, 1.0, 150.0);
    saveView(v);
    v.cam.fovYDeg = fov;
    char buf[96];
    std::snprintf(buf, sizeof buf, "Lens %.0f mm (%.1f degrees)", 12.0 / std::tan(fov * kPi / 360), fov);
    print(buf);
    return true;
  }
  if (h == "pan") {
    std::string a = arg(1);
    double step = 0.1 * std::max(1.f, v.size.y);
    double dx = a == "left" ? step : a == "right" ? -step : 0, dy = a == "up" ? step : a == "down" ? -step : 0;
    if (dx == 0 && dy == 0 && a != "in" && a != "out") return print("Pan Left, Right, Up, Down, In or Out (or drag with the middle button)"), true;
    if (v.locked) return print("This view is locked (LockViewport)"), true;
    if (a == "in" || a == "out") {   // the camera goes ahead or back; nothing to see in a parallel view
      saveView(v);
      v.cam.target = v.cam.target + v.cam.forward() * ((a == "in" ? 0.1 : -0.1) * v.cam.distance);
      return true;
    }
    saveView(v);
    v.cam.pan(dx, dy, std::max(1.f, v.size.y));
    return true;
  }
  if (h == "rotateview" || h == "rotatecamera") {
    std::string a = arg(1);
    double deg = num(2, 15);
    double dx = a == "left" ? -deg : a == "right" ? deg : 0, dy = a == "up" ? deg : a == "down" ? -deg : 0;
    if (dx == 0 && dy == 0) return print(w[0] + " Left, Right, Up or Down [degrees]"), true;
    if (v.locked) return print("This view is locked (LockViewport)"), true;
    saveView(v);
    // orbit() turns 0.4 degrees per pixel.
    v.cam.orbit(dx / 0.4, dy / 0.4);
    return true;
  }
  if (h == "movetargettoobjects") {
    if (doc_.selection().empty()) return print("Select objects first"), true;
    saveView(v);
    v.cam.target = boxOf(doc_, {doc_.selection().begin(), doc_.selection().end()}).center();
    return true;
  }

  // ---- which way a view looks
  if (h == "setview" || h == "plan" || h == "isometric" || h == "parallel" || h == "perspective") {
    if (v.locked) return print("This view is locked (LockViewport)"), true;
    saveView(v);
    auto toParallelKind = [&](render::ViewKind k) {
      if (v.cam.perspective()) v.cam.orthoHeight = 2 * v.cam.distance * std::tan(v.cam.fovYDeg * kPi / 360);
      v.cam.setView(k);
    };
    if (h == "setview") {
      std::string a = arg(1) == "world" || arg(1) == "cplane" ? arg(2) : arg(1);
      if (a == "perspective") {
        v.cam.setView(render::ViewKind::Perspective);
        v.cam.parallel = false, v.cam.rollDeg = 0;
      } else if (a == "top" || a == "bottom" || a == "front" || a == "back" || a == "left" || a == "right") {
        std::string cap = a;
        cap[0] = char(std::toupper((unsigned char)cap[0]));
        toParallelKind(render::viewFromName(cap));
      } else {
        print("SetView [World] Top, Bottom, Left, Right, Front, Back or Perspective");
        return true;
      }
      v.title = render::viewName(v.cam.kind);
    } else if (h == "plan") {
      Plane cp = v.cam.cplane();
      Vec3 n = cp.normal();
      if (std::abs(n.z - 1) < 1e-9) {
        toParallelKind(render::ViewKind::Top);
      } else {
        // Look straight down onto a tilted construction plane.
        if (v.cam.kind != render::ViewKind::Perspective) v.cam.setView(render::ViewKind::Perspective);
        v.cam.setParallel(true);
        v.cam.yawDeg = std::atan2(n.y, n.x) * 180 / kPi;
        v.cam.pitchDeg = std::clamp(std::asin(std::clamp(n.z, -1.0, 1.0)) * 180 / kPi, -89.5, 89.5);
        v.cam.customCPlane = cp;
      }
    } else if (h == "isometric") {
      std::string a = arg(1).empty() ? "sw" : arg(1);
      double yaw = a == "ne" ? 45 : a == "nw" ? 135 : a == "se" ? -45 : -135;
      if (v.cam.kind != render::ViewKind::Perspective) {
        double oh = v.cam.orthoHeight;
        v.cam.setView(render::ViewKind::Perspective);
        v.cam.parallel = true;
        v.cam.orthoHeight = oh;
      } else {
        v.cam.setParallel(true);
      }
      v.cam.yawDeg = yaw;
      v.cam.pitchDeg = std::atan(1 / std::sqrt(2.0)) * 180 / kPi;  // 35.26 degrees
      v.fitPending = true;
    } else if (h == "parallel") {
      if (v.cam.kind != render::ViewKind::Perspective) return print("This view is already parallel"), true;
      v.cam.setParallel(true);
    } else {
      if (v.cam.kind != render::ViewKind::Perspective) {
        Vec3 f = v.cam.forward();
        double oh = v.cam.orthoHeight;
        v.cam.setView(render::ViewKind::Perspective);
        v.cam.yawDeg = std::atan2(-f.y, -f.x) * 180 / kPi;
        v.cam.pitchDeg = std::clamp(std::asin(std::clamp(-f.z, -1.0, 1.0)) * 180 / kPi, -89.5, 89.5);
        v.cam.distance = oh / (2 * std::tan(v.cam.fovYDeg * kPi / 360));
      }
      v.cam.setParallel(false);
    }
    return true;
  }
  if (h == "namedview") {
    std::string a = arg(1);
    std::string name;
    for (std::size_t i = 2; i < w.size(); ++i) name += (name.empty() ? "" : " ") + w[i];
    auto list = [&]() {
      std::string names;
      for (auto& [k, val] : doc_.state().notes)
        if (k.rfind("view:", 0) == 0) names += (names.empty() ? "" : ", ") + k.substr(5);
      print(names.empty() ? "No named views. NamedView Save <name> keeps the active view." : "Named views: " + names);
    };
    if (a.empty() || a == "list") return list(), true;
    if (name.empty()) return print("NamedView Save, Restore or Delete <name>, or List"), true;
    if (a == "save") {
      doc_.setNote("view:" + name, saveCamera(v.cam));
      const Plane at = v.cam.cplane();
      std::ostringstream plane;
      plane.precision(17);
      plane << at.origin.x << ' ' << at.origin.y << ' ' << at.origin.z << ' ' << at.xAxis.x << ' ' << at.xAxis.y << ' ' << at.xAxis.z << ' '
            << at.yAxis.x << ' ' << at.yAxis.y << ' ' << at.yAxis.z;
      doc_.setNote("viewplane:" + name, plane.str());
      print("Saved view " + name + " (it is kept in the file)");
    } else if (a == "restore") {
      auto it = doc_.state().notes.find("view:" + name);
      if (it == doc_.state().notes.end()) return print("No view called " + name), list(), true;
      saveView(v);
      render::Camera c = v.cam;
      if (!loadCamera(it->second, c)) return print("That view could not be read"), true;
      c.customCPlane = v.cam.customCPlane;
      if (!prefs_.namedProjection) c.kind = v.cam.kind, c.parallel = v.cam.parallel, c.fovYDeg = v.cam.fovYDeg;
      if (auto plane = doc_.state().notes.find("viewplane:" + name); prefs_.namedCPlane && plane != doc_.state().notes.end()) {
        std::istringstream in(plane->second);
        Plane at;
        if (in >> at.origin.x >> at.origin.y >> at.origin.z >> at.xAxis.x >> at.xAxis.y >> at.xAxis.z >> at.yAxis.x >> at.yAxis.y >> at.yAxis.z)
          c.customCPlane = at;
      }
      v.cam = c;
      v.title = render::viewName(c.kind);
    } else if (a == "delete") {
      if (!doc_.state().notes.count("view:" + name)) return print("No view called " + name), true;
      scenes::remove(doc_, name);
      print("Deleted view " + name);
    } else {
      print("NamedView Save, Restore or Delete <name>, or List");
    }
    return true;
  }
  if (h == "undoview" || h == "redoview") {
    auto& from = h == "undoview" ? v.camUndo : v.camRedo;
    auto& to = h == "undoview" ? v.camRedo : v.camUndo;
    if (from.empty()) return print(h == "undoview" ? "No earlier view" : "No later view"), true;
    to.push_back(v.cam);
    v.cam = from.back();
    from.pop_back();
    v.title = render::viewName(v.cam.kind);
    return true;
  }

  // ---- viewport layout
  if (h == "maxviewport" || h == "maximize" || h == "oneview") {
    maximized_ = maximized_ < 0 ? activeView_ : -1;
    return true;
  }
  if (h == "4view") {
    resetPanes();
    const render::ViewKind kinds[4] = {render::ViewKind::Top, render::ViewKind::Front, render::ViewKind::Right,
                                       render::ViewKind::Perspective};
    for (int i = 0; i < 4; ++i) {
      saveView(views_[i]);
      views_[i].cam.setView(kinds[i]);
      views_[i].cam.parallel = false;
      views_[i].title = render::viewName(kinds[i]);
      views_[i].fitPending = true;
    }
    maximized_ = -1;
    return true;
  }
  if (h == "nextviewport" || h == "prevviewport") {
    int at = 0;
    for (int k = 0; k < int(panes_.size()); ++k)
      if (panes_[std::size_t(k)].view == activeView_) at = k;
    at = (at + (h == "nextviewport" ? 1 : int(panes_.size()) - 1)) % int(panes_.size());
    activeView_ = panes_[std::size_t(at)].view;
    if (maximized_ >= 0) maximized_ = activeView_;
    print("Active view: " + views_[activeView_].title);
    return true;
  }
  if (h == "setactiveviewport" || h == "setmaximizedviewport") {
    int i = viewByName(arg(1));
    if (i < 0) return print("Name a view: Top, Front, Right or Perspective"), true;
    activeView_ = i;
    if (h == "setmaximizedviewport") maximized_ = i;
    return true;
  }
  if (h == "lockviewport") {
    onOff(v.locked, v.title + " view lock");
    return true;
  }
  if (h == "synchronizeviews") {
    // Parallel views take the active view's target and scale.
    double oh = v.cam.perspective() ? 2 * v.cam.distance * std::tan(v.cam.fovYDeg * kPi / 360) : v.cam.orthoHeight;
    for (auto& x : views_) {
      if (&x == &v || x.cam.perspective()) continue;
      saveView(x);
      x.cam.target = v.cam.target;
      x.cam.orthoHeight = oh;
    }
    return true;
  }
  if (h == "copycplanetoall" || h == "synchronizecplanes") {
    Plane cp = v.cam.cplane();
    for (auto& x : views_) x.cam.customCPlane = cp;
    print("Every view now uses this construction plane");
    return true;
  }
  if (h == "toggleleftsidebar") return leftBar_ = !leftBar_, true;
  if (h == "togglerightsidebar") return rightBar_ = !rightBar_, true;
  if (h == "fullscreen") {
    if (glfwGetWindowAttrib(window_, GLFW_MAXIMIZED)) glfwRestoreWindow(window_);
    else glfwMaximizeWindow(window_);
    return true;
  }

  // ---- display
  if (h == "grid") return onOff(v.opt.grid, "Grid"), true;
  if (h == "shade") return onOff(v.opt.shaded, "Shading in " + v.title), true;
  if (h == "showdir" || h == "showends") {
    auto ids = selectionOrAll();
    if (ids.empty()) return print("Select objects first (or type " + w[0] + " all)"), true;
    auto& set = h == "showdir" ? showDir_ : showEnds_;
    set.insert(ids.begin(), ids.end());
    print(h == "showdir" ? "Directions shown: orange arrows along curves, blue normals on surfaces. ShowDirOff hides them."
                         : "Curve ends shown. ShowEndsOff hides them.");
    doc_.clearSelection();
    return true;
  }
  if (h == "showdiroff") return showDir_.clear(), true;
  if (h == "showendsoff") return showEnds_.clear(), true;

  // ---- snaps and switches
  if (h == "ortho" || h == "setortho") return onOff(snaps_.ortho, "Ortho"), true;
  if (h == "planar") return onOff(snaps_.planar, "Planar"), true;
  if (h == "crosshair") return onOff(crosshair_, "Crosshair"), true;
  if (h == "camera") return onOff(showCamera_, "Camera"), true;
  if (h == "orthoangle" || h == "nudgestep") {
    double d = num(1, 0);
    if (d <= 0) return print(w[0] + " needs a number above zero"), true;
    if (h == "orthoangle") {
      snaps_.orthoAngle = d;
    } else {
      nudgeStep_[0] = d, nudgeStep_[1] = d / 10, nudgeStep_[2] = d * 10;
      print("Alt+arrows move " + w[1] + " mm; with Ctrl a tenth, with Shift ten times that");
    }
    savePrefs();
    return true;
  }

  // ---- files, clipboard and panels
  if (h == "new") return newDocument(), true;
  if (h == "open" || h == "import") {
    if (w.size() > 1) openFile(line.substr(line.find(' ') + 1), h == "import");
    else openDialog(h == "import");
    return true;
  }
  if (h == "save") return saveDocument(false), true;
  if (h == "saveas") return saveDocument(true), true;
  if (h == "export") return exportDialog(!doc_.selection().empty()), true;
  if (h == "exit") return requestQuit(), true;
  if (h == "copytoclipboard") return copyToClipboard(), true;
  if (h == "cut") {
    if (doc_.selection().empty()) return print("Select objects first, then cut them"), true;
    copyToClipboard();
    session_.start("Delete");
    return true;
  }
  if (h == "paste") return pasteFromClipboard(), true;
  if (h == "properties") {
    rightBar_ = true;
    showSideTab_ = 0;
    return true;
  }
  if (h == "keyboardshortcuts") return optionsAt("Keyboard"), true;
  if (h == "osnap") return onOff(snaps_.osnap, "Object snaps"), true;
  if (h == "disableosnap") return onOff(snaps_.osnap, "Object snaps"), true;
  if (h == "snap") return onOff(snaps_.grid, "Grid snap"), true;
  // As in Rhino: SnapSize is the spacing of the grid snap, SetSnap turns grid snap on and off.
  // SetSnap with a number, as it used to be typed, still sets the spacing.
  if (h == "setsnap" && num(1, 0) <= 0) return onOff(snaps_.grid, "Grid snap"), true;
  if (h == "setsnap" || h == "snapsize") {
    double d = num(1, 0);
    if (d <= 0) return print("SnapSize <grid snap spacing in mm>"), true;
    snaps_.gridStep = d;
    if (h == "setsnap") snaps_.grid = true;
    print("Grid snap every " + w[1] + " mm");
    savePrefs();
    return true;
  }
  if (h == "snaptooccluded") return onOff(snapOccluded_, "Snaps to points behind surfaces"), true;
  if (h == "gumball") return onOff(gumballOn_, "Gumball"), true;
  if (h == "gumballalignment") {
    std::string a = arg(1);
    static const char* ways[] = {"cplane", "world", "object", "view"};
    static const char* says[] = {"the construction plane", "the world axes", "the object", "the view"};
    int k = -1;
    for (int i = 0; i < 4; ++i)
      if (a == ways[i]) k = i;
    if (a == "construction") k = 0;
    if (k < 0) {  // Cycle: CPlane, Object, World, View
      const int order[] = {0, 2, 1, 3};
      int at = 0;
      for (int i = 0; i < 4; ++i)
        if (order[i] == int(gumballAlign_)) at = i;
      k = order[(at + 1) % 4];
    }
    gumballAlign_ = GumballAlign(k);
    gumball_.turnedFor.clear(), gumball_.placedFor.clear();
    print(std::string("Gumball follows ") + says[k]);
    savePrefs();
    return true;
  }
  if (h == "selectionfilter" || h == "selectionfilterenable" || h == "selectionfiltertoggle")
    return onOff(selFilter_.on, "Selection filter"), true;
  if (h == "selectionfilteredges") return onOff(selFilter_.edges, "Edge picking"), true;
  if (h == "selectionfilterfaces") return onOff(selFilter_.faces, "Face picking"), true;

  // ---- pictures of a view
  if (h == "sketchonview") return sketchOnView(), true;
  if (h == "sketchboard") return openSketch(), true;
  if (h == "viewcapturetofile") {
    // ViewCaptureToFile [file.png|.jpg] [2 = twice the size | 1920x1080] [Transparent] [NoGrid] [NoAxes] [300dpi]
    double scaleBy = 1, dots = 0;
    Capture as;
    std::string path;
    for (std::size_t i = 1; i < w.size(); ++i) {
      char* end = nullptr;
      const std::string t = lower(w[i]);
      const double d = std::strtod(t.c_str(), &end);
      int x = 0, y = 0, used = 0;
      if (std::sscanf(t.c_str(), "%dx%d%n", &x, &y, &used) == 2 && used == int(t.size()) && x > 0 && y > 0) as.width = x, as.height = y;
      else if (t == "transparent" || t == "transparent=yes") as.transparent = true;
      else if (t == "nogrid" || t == "grid=no") as.grid = false;
      else if (t == "noaxes" || t == "axes=no") as.axes = false;
      else if (end && std::string(end) == "dpi" && d > 0) dots = d;
      else if (end && *end == 0 && d > 0) scaleBy = d;
      else path += (path.empty() ? "" : " ") + w[i];
    }
    if (path.empty()) path = freePicturePath(AK_APP_NAME " capture");
    std::string kind = lower(std::filesystem::path(path).extension().string());
    if (kind != ".png" && kind != ".jpg" && kind != ".jpeg") path += ".png", kind = ".png";
    try {
      const ViewContext at = doc_.view();
      if (const Layout* l = at.layout && !at.detail ? doc_.layout(at.layout) : nullptr) {
        // A page: as it prints, with what its details show.
        layouts::PrintOptions o;
        o.dpi = as.width > 0 ? std::min(as.width / l->width, as.height / l->height) * 25.4 : dots > 0 ? dots : 150 * scaleBy;
        const auto page = layouts::draw(doc_, l->id, o);
        layouts::exportPages(doc_, {page}, path, o);
        print("Saved a picture of " + l->name + " to " + path);
        if (const std::string note = layouts::notes({page}); !note.empty()) print(note);
        return true;
      }
      if (as.transparent && kind != ".png") as.transparent = false, print("A JPG has no transparent parts; use .png for that");
      int pw = 0, ph = 0;
      const auto px = pictureOf(v, scaleBy, pw, ph, &as);
      if (px.empty()) throw std::runtime_error("the picture could not be made");
      if (kind == ".png") {
        if (!render::writePng(path, px, pw, ph)) throw std::runtime_error("could not write the file");
      } else {
        // The picture as a page of its own size.
        layouts::PrintOptions o;
        o.dpi = dots > 0 ? dots : 96;
        layouts::Page page;
        page.width = pw * 25.4 / o.dpi, page.height = ph * 25.4 / o.dpi;
        auto rgb = std::make_shared<std::vector<std::uint8_t>>();
        rgb->reserve(std::size_t(pw) * std::size_t(ph) * 3);
        for (std::size_t i = 0; i + 3 < px.size(); i += 4) rgb->insert(rgb->end(), {px[i], px[i + 1], px[i + 2]});
        layouts::Item it;
        it.kind = layouts::Item::Image, it.w = page.width, it.h = page.height, it.pxW = pw, it.pxH = ph, it.rgb = rgb;
        layouts::Group g;
        g.items.push_back(it);
        page.groups.push_back(g);
        layouts::exportPages(doc_, {page}, path, o);
      }
      print("Saved " + std::to_string(pw) + " x " + std::to_string(ph) + " picture of " + v.title + " to " + path);
    } catch (const std::exception& e) {
      print(std::string("ViewCaptureToFile: ") + e.what());
    }
    return true;
  }

  // ---- the command line itself
  if (h == "commandhistory") {
    showHistory_ = !showHistory_;
    return true;
  }
  if (h == "commandlist" || h == "commands") {
    std::map<std::string, int> groups;
    int n = 0;
    for (auto* c : CommandRegistry::instance().all()) groups[c->group]++, ++n;
    std::string s = std::to_string(n) + " commands. By group:";
    for (auto& [g, k] : groups) s += " " + g + " " + std::to_string(k) + ",";
    s.back() = '.';
    print(s);
    print("The Commands menu lists every one; Tab completes a name; Help <name> explains it.");
    return true;
  }
  if (h == "help" || h == "commandhelp") {
    std::string name = w.size() > 1 ? w[1] : (session_.status() == CommandSession::Status::Collecting && session_.command() ? session_.command()->name : "");
    showHelp_ = true;
    helpFind_ = name;
    if (name.empty()) return true;
    if (auto* c = CommandRegistry::instance().find(name)) {
      std::string in;
      for (auto& i : c->inputs) in += (in.empty() ? "" : "; ") + i.prompt;
      print(c->name + ": " + c->help + (in.empty() ? "" : ". Asks for: " + in));
    } else {
      print("No command called " + name);
    }
    return true;
  }
  if (h == "repeat") {
    if (lastRun_.empty() && session_.lastCommandName().empty()) return print("Nothing to repeat yet"), true;
    repeatLast();
    return true;
  }
  return false;
}

}  // namespace ak::app
