// The Sculpt screen parts of the app: entering and leaving, the brush under the pen or mouse, the
// shelf over the view and the Sculpt panel. The work on the mesh is in akriti_core (sculpt/).
#include "app.hpp"

#include "file_dialog.hpp"
#include "pen_touch.hpp"
#include "sculpt_state.hpp"

#include <akriti/sculpt/bridge.hpp>

#include <stb_image.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

using sculpt::Brush;
using sculpt::V3;

namespace {
constexpr float kPiF = 3.14159265f;

bool same(const std::string& a, const char* b) {
  const std::string s = b;
  return a.size() == s.size() && std::equal(a.begin(), a.end(), s.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::string thousands(std::size_t n) {
  if (n >= 1000000) return std::to_string(n / 1000000) + "." + std::to_string(n / 100000 % 10) + " M";
  if (n >= 10000) return std::to_string(n / 1000) + " k";
  return std::to_string(n);
}
}  // namespace

SculptSettings::SculptSettings() {
  for (int i = 0; i < kBrushes; ++i) intensity[i] = 0.25f, focal[i] = 0, alpha[i] = -1;
  auto at = [](Brush b) { return std::size_t(b); };
  intensity[at(Brush::Clay)] = 0.4f, intensity[at(Brush::ClayBuildup)] = 0.35f, intensity[at(Brush::Move)] = 1.0f;
  intensity[at(Brush::SnakeHook)] = 1.0f, intensity[at(Brush::Smooth)] = 0.5f, intensity[at(Brush::Mask)] = 1.0f;
  intensity[at(Brush::HPolish)] = 0.5f, intensity[at(Brush::TrimDynamic)] = 0.5f, intensity[at(Brush::Flatten)] = 0.5f;
  intensity[at(Brush::DamStandard)] = 0.3f, intensity[at(Brush::Nudge)] = 0.5f;
  focal[at(Brush::Move)] = -20, focal[at(Brush::DamStandard)] = 30;
}

SculptState& App::sculptState() {
  if (!sculpt_) sculpt_ = std::make_shared<SculptState>();
  return *sculpt_;
}

bool App::sculpting() const { return sculpt_ && sculpt_->active(); }

bool App::sculptStart() {
  SculptState& s = sculptState();
  if (s.active()) return true;
  if (persona_ != Persona::Model) {
    print("Sculpting is on the Model 3D screen");
    return false;
  }
  std::vector<ObjectId> ids;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id); o && o->kind() == GeomKind::Mesh) ids.push_back(id);
  if (ids.empty()) {  // the only mesh there is
    for (auto id : doc_.objectIds())
      if (auto o = doc_.get(id); o && o->kind() == GeomKind::Mesh && !o->hidden && !o->locked) ids.push_back(id);
    if (ids.size() != 1) {
      print(ids.empty() ? "Sculpt works on a mesh. Make one with Mesh, or import an OBJ, STL or PLY." : "Select the mesh to sculpt first");
      return false;
    }
  }
  try {
    std::vector<MeshPtr> meshes;
    BBox box;
    for (auto id : ids) {
      meshes.push_back(mesh::of(doc_.get(id)->shape));
      for (auto& p : meshes.back()->v) box.add(p);
    }
    s.origin = box.center();
    s.ids = ids;
    s.original = meshes.front();
    if (meshes.size() == 1) {
      s.before = sculpt::fromMesh(*meshes.front(), s.origin, &s.pointOf);
    } else {
      std::vector<sculpt::TriMesh> parts;
      for (auto& m : meshes) parts.push_back(sculpt::fromMesh(*m, s.origin));
      std::vector<const sculpt::TriMesh*> ptr;
      for (auto& p : parts) ptr.push_back(&p);
      s.before = sculpt::join(ptr);
      s.pointOf.clear();
    }
    s.session = std::make_unique<sculpt::Session>(s.before);
  } catch (const std::exception& e) {
    s.session.reset();
    print(std::string("The mesh could not be opened for sculpting: ") + e.what());
    return false;
  }
  s.revisions.clear();
  for (auto id : ids) s.revisions.push_back(doc_.get(id)->revision);
  s.layer = std::make_unique<render::SculptLayer>(*s.session, s.origin, s.ids);
  s.stroke = {};
  s.note = ids.size() > 1 ? std::to_string(ids.size()) + " meshes are sculpted as one. DynaMesh fuses them." : "";
  doc_.clearSelection();
  subSel_.clear();
  pointsOn_.clear();
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  showPanel("Sculpt");
  print("Sculpting " + thousands(s.session->triangles()) + " triangles. Drag on the mesh to sculpt, off it to turn the view. Done keeps the work.");
  return true;
}

void App::sculptFinish(bool keep) {
  if (!sculpting()) return;
  SculptState& s = *sculpt_;
  s.session->endStroke();
  s.stroke = {};
  if (keep && s.session->changed()) {
    try {
      Mesh out = s.session->sameTopology() && s.ids.size() == 1
                     ? sculpt::moved(*s.original, s.before, s.session->positions(), s.pointOf, s.origin)
                     : sculpt::toMesh(s.session->mesh(), s.origin);
      TopoDS_Shape shape = mesh::toShape(std::move(out));
      Transaction t(doc_, "Sculpt");
      if (auto o = doc_.get(s.ids.front()); o && o->revision == s.revisions.front()) {
        doc_.replaceShape(s.ids.front(), shape, o->names);
        for (std::size_t i = 1; i < s.ids.size(); ++i) doc_.remove(s.ids[i]);
      } else {
        // The object was changed or deleted meanwhile: the sculpted mesh is kept beside it.
        Object made;
        made.shape = shape;
        doc_.add(std::move(made));
        print("The mesh had changed while you sculpted, so the sculpted one was added as a new object");
      }
    } catch (const std::exception& e) {
      print(std::string("The sculpted mesh could not be written back: ") + e.what());
      return;  // stay in the tool, so that nothing is lost
    }
    print("Sculpt kept. Undo takes it back.");
  }
  s.layer.reset();
  s.session.reset();
  s.before = {}, s.pointOf = {}, s.original.reset();
  for (auto& v : views_) v.opt.live = nullptr, v.opt.liveVersion = 0;
}

void App::sculptFrame() {
  if (!sculpting()) return;
  SculptState& s = *sculpt_;
  // The object went away (a new file, an import over it): there is nothing to sculpt any more.
  if (!doc_.get(s.ids.front())) {
    print("The sculpted mesh is gone from the model, so sculpting ended");
    sculptFinish(false);
    return;
  }
  if (persona_ != Persona::Model) sculptFinish(true);
}

// ---- commands ------------------------------------------------------------------------------------

bool App::sculptIntercept(const std::string& line) {
  const std::size_t gap = line.find(' ');
  const std::string head = line.substr(0, gap);
  std::string rest = gap == std::string::npos ? "" : line.substr(gap + 1);
  while (!rest.empty() && rest.back() == ' ') rest.pop_back();
  auto number = [&](float def) { return rest.empty() ? def : float(std::atof(rest.c_str())); };
  if (same(head, "Sculpt")) {
    if (sculpting()) sculptFinish(true);
    else sculptStart();
    return true;
  }
  if (same(head, "SculptDone")) return sculptFinish(true), true;
  if (same(head, "SculptCancel")) return sculptFinish(false), true;
  if (same(head, "SculptBrush")) {
    for (int b = 0; b < SculptSettings::kBrushes; ++b)
      if (same(rest, sculpt::brushName(Brush(b)))) {
        sculptState().set.brush = Brush(b);
        sculptStart();
        return true;
      }
    print("SculptBrush: Standard, Clay, ClayBuildup, Move, SnakeHook, Inflate, Pinch, Crease, DamStandard, Flatten, hPolish, TrimDynamic, Layer, Nudge, Smooth or Mask");
    return true;
  }
  if (same(head, "SculptSize")) return sculptState().set.size = std::clamp(number(60), 1.0f, 1000.0f), true;
  if (same(head, "Sculptris")) return sculptState().set.dyntopo = !sculptState().set.dyntopo, print(sculptState().set.dyntopo ? "Sculptris Pro on" : "Sculptris Pro off"), true;
  if (!sculpting()) return false;
  SculptState& s = *sculpt_;
  if (same(head, "Undo") || same(head, "U")) {
    if (!s.session->undo()) print("Nothing to undo in this sculpt");
    return true;
  }
  if (same(head, "Redo")) {
    if (!s.session->redo()) print("Nothing to redo in this sculpt");
    return true;
  }
  // The whole-mesh tools work on what is being sculpted.
  auto tool = [&](const char* what, const std::function<sculpt::TriMesh(const sculpt::TriMesh&)>& f) {
    try {
      const sculpt::TriMesh out = f(s.session->mesh());
      if (out.t.empty()) throw std::runtime_error("nothing would be left");
      s.session->replace(out);
      s.note = std::string(what) + ": " + thousands(out.t.size()) + " triangles";
    } catch (const std::exception& e) {
      s.note = std::string(what) + " did not work: " + e.what();
    }
    print(s.note);
    return true;
  };
  if (same(head, "DynaMesh"))
    return tool("DynaMesh", [&](const sculpt::TriMesh& m) {
      sculpt::DynaMeshOptions o;
      o.resolution = rest.empty() ? s.set.dynaResolution : std::clamp(int(number(256)), 16, 1024);
      o.project = s.set.dynaProject;
      return sculpt::dynamesh(m, o);
    });
  if (same(head, "ZRemesher"))
    return tool("ZRemesher", [&](const sculpt::TriMesh& m) {
      sculpt::RemeshOptions o;
      const int faces = rest.empty() ? s.set.remeshFaces : std::clamp(int(number(10000)), 4, 4000000);
      o.target = std::size_t(faces) * (s.set.remeshQuads ? 2 : 1);
      o.quads = s.set.remeshQuads;
      return sculpt::remesh(m, o);
    });
  if (same(head, "DecimationMaster") || same(head, "Decimate"))
    return tool("Decimation", [&](const sculpt::TriMesh& m) {
      sculpt::DecimateOptions o;
      const float pct = std::clamp(rest.empty() ? s.set.decimatePercent : number(25), 0.1f, 100.0f);
      o.target = std::size_t(double(m.t.size()) * pct / 100);
      return sculpt::decimate(m, o);
    });
  if (same(head, "DivideMesh"))
    return tool("Divide", [&](const sculpt::TriMesh& m) {
      if (m.t.size() > 4000000) throw std::runtime_error("too many triangles to divide again");
      sculpt::TriMesh out = m;
      sculpt::divide(out, true);
      return out;
    });
  if (same(head, "FillMeshHoles"))
    return tool("Close holes", [](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::closeHoles(out);
      return out;
    });
  if (same(head, "Weld"))
    return tool("Weld points", [&](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::weld(out, s.set.weldDistance);
      return out;
    });
  if (same(head, "MeshRepair"))
    return tool("Repair", [&](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::cleanUp(out);
      sculpt::removeSmallParts(out, 20);
      sculpt::closeHoles(out);
      return out;
    });
  if (same(head, "UnifyMeshNormals"))
    return tool("Fix normals", [](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::orient(out);
      return out;
    });
  if (same(head, "Check")) {
    s.note = sculpt::report(s.session->mesh()).text();
    print(s.note);
    return true;
  }
  // Looking around keeps the sculpt open; anything that works on the model ends it first.
  static const char* views[] = {"Zoom", "Pan", "RotateView", "SetView", "SetDisplayMode", "4View", "3View", "MaxViewport", "NamedView",
                                "Grid", "UndoView", "RedoView", "Isometric", "Plan", "Parallel", "Perspective", "ZoomLens", "Camera",
                                "Help", "CommandHistory", "Crosshair", "NextViewport", "PrevViewport", "Options", "Display", "Fullscreen",
                                "ViewCaptureToFile", "ClippingPlane", "EnableClippingPlane", "DisableClippingPlane", "PolygonCount"};
  for (const char* v : views)
    if (same(head, v)) return false;
  sculptFinish(true);
  return false;
}

// ---- the brush -----------------------------------------------------------------------------------

namespace {
struct Ray3 {
  V3 o, d;
};
Ray3 rayAt(const ViewPanel& v, const Vec3& origin, ImVec2 p, std::uint32_t pw, std::uint32_t ph) {
  const auto r = v.cam.rayAt(p.x, p.y, pw, ph);
  const Vec3 o = r.origin - origin, d = r.dir.normalized();
  return {{float(o.x), float(o.y), float(o.z)}, {float(d.x), float(d.y), float(d.z)}};
}
V3 asV3(const Vec3& p) { return {float(p.x), float(p.y), float(p.z)}; }
// Model units for one pixel at a point.
float unitsPerPixel(const ViewPanel& v, const Vec3& origin, const V3& at, std::uint32_t ph) {
  double s = v.cam.mmPerPixel(ph);
  if (v.cam.perspective()) {
    const Vec3 p = origin + Vec3{at.x, at.y, at.z};
    s *= std::max((p - v.cam.eye()).dot(v.cam.forward()), v.cam.distance * 0.02) / v.cam.distance;
  }
  return float(s);
}
bool onPlane(const Ray3& r, const V3& point, const V3& normal, V3& hit) {
  const float d = r.d.dot(normal);
  if (std::abs(d) < 1e-6f) return false;
  hit = r.o + r.d * ((point - r.o).dot(normal) / d);
  return true;
}
}  // namespace

void App::sculptStamp(ViewPanel& v, ImVec2 at, std::uint32_t pw, std::uint32_t ph) {
  SculptState& s = *sculpt_;
  SculptStroke& k = s.stroke;
  const Ray3 ray = rayAt(v, s.origin, at, pw, ph);
  sculpt::Dab d;
  d.view = -ray.d;
  d.up = asV3(v.cam.up());
  const PenState& pen = penState();
  if (pen.pen && s.set.pressureIntensity) d.strength = std::clamp(pen.pressure * 1.6f, 0.02f, 1.0f);
  if (pen.pen && s.set.pressureSize) d.radiusScale = 0.3f + 0.7f * pen.pressure;
  const ImVec2 step{at.x - k.last.x, at.y - k.last.y};
  if (s.set.turnAlpha && (step.x != 0 || step.y != 0)) d.angle = std::atan2(-step.x, -step.y);
  if (k.brush == Brush::SnakeHook || k.brush == Brush::Nudge) {
    // Followed on a plane through where the stroke began, so that it can leave the surface.
    V3 now;
    if (!onPlane(ray, k.anchor, k.planeNormal, now)) return;
    d.drag = now - k.previous;
    if (k.brush == Brush::SnakeHook) {
      d.centre = k.previous;
      k.previous = now;
    } else {
      sculpt::Hit h;
      k.previous = now;
      if (!s.session->raycast(ray.o, ray.d, h)) return;
      d.centre = h.point;
    }
    s.session->dab(d);
    ++k.dabs;
    return;
  }
  sculpt::Hit h;
  if (!s.session->raycast(ray.o, ray.d, h)) return;
  d.centre = h.point;
  // Draw Size is in pixels: farther away, the same circle covers more of the model.
  d.radiusScale *= std::clamp(unitsPerPixel(v, s.origin, h.point, ph) * k.screenRadius / k.radius, 0.2f, 5.0f);
  if (s.set.stroke == StrokeKind::Spray) {
    std::uniform_real_distribution<float> u(-1, 1);
    const V3 right = asV3(v.cam.right()), up = asV3(v.cam.up());
    sculpt::Hit j;
    const V3 to = h.point + (right * u(s.random) + up * u(s.random)) * (k.radius * 0.8f);
    if (s.session->raycast(ray.o, (to - ray.o).normalized(), j)) d.centre = j.point;
    d.radiusScale *= 0.35f + 0.35f * (u(s.random) + 1);
    d.angle = u(s.random) * kPiF;
  } else if (s.set.spin) {
    d.angle = std::uniform_real_distribution<float>(-kPiF, kPiF)(s.random);
  }
  s.session->dab(d);
  ++k.dabs;
}

bool App::sculptInput(ViewPanel& v, int index, bool hovered, double mx, double my, std::uint32_t pw, std::uint32_t ph, float scale) {
  if (!sculpting()) return false;
  SculptState& s = *sculpt_;
  SculptStroke& k = s.stroke;
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m{float(mx), float(my)};
  if (hovered) s.cursorView = index, s.cursor = m;
  else if (s.cursorView == index && !(k.on && k.view == index)) s.cursorView = -1;
  if (hovered && !io.WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) s.set.size = std::max(1.0f, s.set.size / 1.2f);
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) s.set.size = std::min(1000.0f, s.set.size * 1.2f);
  }
  const float screenRadius = s.set.size * uiPx() * scale;

  if (k.on && k.view == index) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (!k.orbit) {
        if (s.set.stroke == StrokeKind::DragRect && k.brush != Brush::Move && k.brush != Brush::SnakeHook && !k.applied) sculptStamp(v, k.start, pw, ph);
        s.session->endStroke();
      }
      k = {};
      return true;
    }
    if (k.orbit) {
      const ImVec2 d = io.MouseDelta;
      if (!v.locked && (d.x != 0 || d.y != 0)) {
        if (v.cam.kind == render::ViewKind::Perspective) v.cam.orbit(d.x, d.y);
        else v.cam.pan(d.x * scale, d.y * scale, ph);
      }
      return true;
    }
    if (k.brush == Brush::Move) {
      if (m.x != k.last.x || m.y != k.last.y) {
        const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
        V3 now;
        if (onPlane(ray, k.anchor, k.planeNormal, now)) {
          sculpt::Dab d;
          d.centre = k.anchor, d.view = -ray.d, d.up = asV3(v.cam.up()), d.drag = now - k.anchor;
          s.session->dab(d);
        }
        k.last = m;
      }
      return true;
    }
    if (s.set.stroke == StrokeKind::DragRect && k.brush != Brush::SnakeHook) {
      // One stamp, sized by how far the mouse is from where it was put down.
      if (m.x == k.last.x && m.y == k.last.y) return true;
      k.last = m;
      const float d = std::hypot(m.x - k.start.x, m.y - k.start.y);
      if (d < 3) return true;
      if (k.applied) s.session->undo();
      const int b = int(k.brush);
      sculpt::BrushSettings bs;
      const Ray3 ray = rayAt(v, s.origin, k.start, pw, ph);
      sculpt::Hit h;
      if (!s.session->raycast(ray.o, ray.d, h)) return true;
      bs.brush = k.brush, bs.radius = d * unitsPerPixel(v, s.origin, h.point, ph);
      bs.intensity = std::min(1.0f, s.set.intensity[b] * 3), bs.focalShift = s.set.focal[b];
      bs.subtract = s.set.subtract != io.KeyAlt, bs.frontOnly = s.set.frontOnly, bs.alpha = s.alphaAt(s.set.alpha[b]);
      sculpt::Symmetry sym{s.set.symX, s.set.symY, s.set.symZ, s.set.radial, s.set.radialAxis, {}};
      if (s.set.worldCentre) sym.centre = asV3(Vec3{} - s.origin);
      s.session->beginStroke(bs, sym, {});
      sculpt::Dab dab;
      dab.centre = h.point, dab.view = -ray.d, dab.up = asV3(v.cam.up());
      // The stamp's top follows the drag, so that a detail can be turned as it is placed.
      dab.angle = std::atan2(-(m.x - k.start.x), -(m.y - k.start.y));
      s.session->dab(dab);
      s.session->endStroke();
      k.applied = true;
      return true;
    }
    // Dots and spray: stamps a set way apart along the path.
    ImVec2 to = m;
    if (s.set.lazy) {
      const float dx = m.x - k.lazy.x, dy = m.y - k.lazy.y, len = std::hypot(dx, dy), slack = s.set.lazyRadius * uiPx() * scale;
      if (len > slack) k.lazy.x += dx * (len - slack) / len, k.lazy.y += dy * (len - slack) / len;
      to = k.lazy;
    }
    const float gap = std::max(1.0f, s.set.spacing * k.screenRadius);
    for (int n = 0; n < 48; ++n) {
      const float dx = to.x - k.last.x, dy = to.y - k.last.y, len = std::hypot(dx, dy);
      if (len < gap) break;
      const ImVec2 at{k.last.x + dx * gap / len, k.last.y + dy * gap / len};
      sculptStamp(v, at, pw, ph);
      k.last = at;
    }
    return true;
  }

  if (!hovered || k.on || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) || zoomWindow_) return false;
  activeView_ = index;
  const PenState& pen = penState();
  const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
  sculpt::Hit h;
  const bool hit = s.session->raycast(ray.o, ray.d, h);
  k = {};
  k.on = true, k.view = index, k.start = k.last = k.lazy = m;
  if (pen.touch || !hit) {
    // A finger turns the view; so does a drag that starts beside the mesh. Ctrl clears the mask.
    if (io.KeyCtrl && !pen.touch) s.session->fillMask(0);
    k.orbit = true;
    return true;
  }
  Brush b = s.set.brush;
  if (io.KeyShift || pen.eraser) b = Brush::Smooth;
  if (io.KeyCtrl) b = Brush::Mask;
  const int i = int(b);
  k.brush = b;
  k.screenRadius = screenRadius;
  k.radius = screenRadius * unitsPerPixel(v, s.origin, h.point, ph);
  k.anchor = k.previous = h.point;
  k.planeNormal = -ray.d;
  if (s.set.stroke == StrokeKind::DragRect && b != Brush::Move && b != Brush::SnakeHook && b != Brush::Smooth && b != Brush::Mask) return true;
  sculpt::BrushSettings bs;
  bs.brush = b, bs.radius = k.radius, bs.intensity = s.set.intensity[i], bs.focalShift = s.set.focal[i];
  bs.subtract = s.set.subtract != io.KeyAlt;
  if (b == Brush::Smooth) bs.subtract = false;
  if (b == Brush::Mask) bs.subtract = io.KeyAlt;
  bs.frontOnly = s.set.frontOnly;
  bs.alpha = b == Brush::Smooth ? nullptr : s.alphaAt(s.set.alpha[i]);
  sculpt::Symmetry sym{s.set.symX, s.set.symY, s.set.symZ, s.set.radial, s.set.radialAxis, {}};
  if (s.set.worldCentre) sym.centre = asV3(Vec3{} - s.origin);
  sculpt::Detail det;
  det.on = s.set.dyntopo;
  det.edge = k.radius / (2.0f + 2.0f * float(std::clamp(s.set.detail, 1, 10)));
  s.session->beginStroke(bs, sym, det);
  if (b == Brush::Move) {
    sculpt::Dab d;
    d.centre = h.point, d.view = -ray.d, d.up = asV3(v.cam.up());
    s.session->dab(d);
  } else if (b != Brush::SnakeHook && b != Brush::Nudge) {
    sculptStamp(v, m, pw, ph);
  }
  return true;
}

void App::sculptShow(ViewPanel& v, int index) {
  if (!sculpting() || !modelView(index)) {
    v.opt.live = nullptr, v.opt.liveVersion = 0;
    return;
  }
  SculptState& s = *sculpt_;
  s.layer->clay = s.set.clay;
  s.layer->wire = s.set.polyframe;
  s.layer->flat = s.set.faceted;
  v.opt.live = s.layer.get();
  v.opt.liveVersion = s.layer->version();
}

// ---- over the view -------------------------------------------------------------------------------

void App::sculptOverlay(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale) {
  if (!sculpting() || !modelView(index)) return;
  SculptState& s = *sculpt_;
  SculptSettings& set = s.set;
  ImGuiIO& io = ImGui::GetIO();
  const float u = uiPx();
  if (s.cursorView == index) {
    const ImVec2 c{p0.x + s.cursor.x / scale, p0.y + s.cursor.y / scale};
    const float r = set.size * u;
    const Brush b = io.KeyCtrl ? Brush::Mask : io.KeyShift ? Brush::Smooth : set.brush;
    const bool sub = set.subtract != io.KeyAlt;
    const ImU32 col = b == Brush::Mask ? IM_COL32(90, 140, 255, 230) : b == Brush::Smooth ? IM_COL32(90, 200, 120, 230) : sub ? IM_COL32(80, 200, 220, 230) : IM_COL32(235, 130, 30, 230);
    dl->AddCircle(c, r, col, 64, 1.5f * u);
    const float focal = set.focal[int(b)];
    dl->AddCircle(c, r * (focal < 0 ? 0.5f + 0.45f * -focal / 100 : 0.5f * (1 - focal / 110)), (col & 0x00ffffff) | 0x70000000, 48, u);
    dl->AddCircleFilled(c, 2 * u, col);
    if (set.lazy && s.stroke.on && !s.stroke.orbit) {
      const ImVec2 l{p0.x + s.stroke.lazy.x / scale, p0.y + s.stroke.lazy.y / scale};
      dl->AddLine(l, c, col, u);
    }
  }
  if (index != activeView_) return;
  // The top shelf, as in ZBrush: brush, size, intensity, focal shift, add or subtract, mirrors.
  const int b = int(set.brush);
  ImGui::SetCursorScreenPos({p0.x + 64 * u, p0.y + size.y - ImGui::GetFrameHeight() - 6 * u});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6 * u, 4 * u});
  ImGui::PushID("shelf");
  if (ImGui::Button((std::string(sculpt::brushName(set.brush)) + "  \xE2\x96\xB4").c_str())) ImGui::OpenPopup("brushes");
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Pick a brush. Shift: smooth, Ctrl: mask, Alt: subtract.");
  if (ImGui::BeginPopup("brushes")) {
    sculptBrushGrid(330 * u);
    ImGui::EndPopup();
  }
  // Drag along the number to change it; double click to type it.
  auto number = [&](const char* id, float* value, float speed, float lo, float hi, const char* format) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("Intensity 100").x + 12 * u);
    return ImGui::DragFloat(id, value, speed, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
  };
  number("##size", &set.size, 1.0f, 1, 1000, "Size %.0f");
  float z = set.intensity[b] * 100;
  if (number("##z", &z, 0.4f, 0, 100, "Intensity %.0f")) set.intensity[b] = z / 100;
  number("##focal", &set.focal[b], 0.6f, -100, 100, "Focal %.0f");
  auto toggle = [&](const char* label, bool& on, const char* tip) {
    ImGui::SameLine();
    const bool was = on;
    if (was) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(label)) on = !on;
    if (was) ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
  };
  toggle(set.subtract ? "ZSub" : "ZAdd", set.subtract, "Add or subtract (Alt while drawing does the other)");
  toggle("X", set.symX, "Mirror across X");
  toggle("Y", set.symY, "Mirror across Y");
  toggle("Z", set.symZ, "Mirror across Z");
  toggle("Sculptris", set.dyntopo, "Sculptris Pro: triangles are added and removed under the brush");
  ImGui::SameLine();
  if (ImGui::Button("Done")) sculptFinish(true);
  ImGui::PopID();
  ImGui::PopStyleVar();
}

namespace {
// The slider handles are drawn faint so that the value written over them stays readable.
struct FaintGrab {
  FaintGrab() {
    ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
    c.w *= 0.35f;
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, c);
  }
  ~FaintGrab() { ImGui::PopStyleColor(); }
};
}  // namespace

void App::sculptMenu() {
  if (!sculpting()) return;
  SculptState& s = *sculpt_;
  if (s.menu) ImGui::SetNextWindowPos(s.menuAt), ImGui::OpenPopup("sculptmenu"), s.menu = false;
  if (!ImGui::BeginPopup("sculptmenu")) return;
  const float u = uiPx();
  const int b = int(s.set.brush);
  {
    FaintGrab faint;  // has to be undone before the popup ends
    ImGui::SetNextItemWidth(320 * u);
    ImGui::SliderFloat("##size", &s.set.size, 1, 500, "Draw Size %.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(320 * u);
    float z = s.set.intensity[b] * 100;
    if (ImGui::SliderFloat("##z", &z, 0, 100, "Z Intensity %.0f")) s.set.intensity[b] = z / 100;
    sculptBrushGrid(320 * u);
  }
  ImGui::EndPopup();
}

void App::sculptBrushGrid(float width) {
  SculptState& s = sculptState();
  const float u = uiPx();
  const int across = width >= ImGui::CalcTextSize("TrimDynamic").x * 3 + 36 * u ? 3 : 2;
  const float cell = (width - float(across - 1) * 4 * u) / float(across);
  for (int b = 0; b < SculptSettings::kBrushes; ++b) {
    if (b % across) ImGui::SameLine(0, 4 * u);
    const bool on = s.set.brush == Brush(b);
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(sculpt::brushName(Brush(b)), {cell, 0})) s.set.brush = Brush(b);
    if (on) ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", sculpt::brushHelp(Brush(b)));
  }
}

void App::sculptAlphaGrid(float width) {
  SculptState& s = sculptState();
  const float u = uiPx(), cell = 46 * u;
  const int b = int(s.set.brush);
  const int across = std::max(1, int((width + 4 * u) / (cell + 4 * u)));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (int i = -1; i < s.alphaCount(); ++i) {
    if ((i + 1) % across) ImGui::SameLine(0, 4 * u);
    ImGui::PushID(i);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("alpha", {cell, cell})) s.set.alpha[b] = i;
    const sculpt::Alpha* a = s.alphaAt(i);
    dl->AddRectFilled(p, {p.x + cell, p.y + cell}, IM_COL32(28, 28, 30, 255), 4 * u);
    if (a) {
      // A small picture of it, in squares.
      constexpr int n = 18;
      const float q = (cell - 4 * u) / n;
      for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
          const int g = int(a->sample((float(x) + 0.5f) / n * 2 - 1, 1 - (float(y) + 0.5f) / n * 2) * 235);
          if (g > 8) dl->AddRectFilled({p.x + 2 * u + float(x) * q, p.y + 2 * u + float(y) * q}, {p.x + 2 * u + float(x + 1) * q + 0.5f, p.y + 2 * u + float(y + 1) * q + 0.5f}, IM_COL32(g, g, g, 255));
        }
    } else {
      dl->AddText({p.x + 8 * u, p.y + cell / 2 - ImGui::GetFontSize() / 2}, IM_COL32(200, 200, 200, 255), "Off");
    }
    if (s.set.alpha[b] == i) dl->AddRect(p, {p.x + cell, p.y + cell}, IM_COL32(235, 130, 30, 255), 4 * u, 0, 2.5f * u);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", a ? a->name.c_str() : "No alpha");
    ImGui::PopID();
  }
  if (ImGui::Button("Import a picture as alpha...")) {
    const std::string path = openFileDialog("Alpha picture", {{"Pictures", {"png", "jpg", "jpeg", "bmp", "tga", "psd"}}});
    if (!path.empty()) {
      int w = 0, h = 0, n = 0;
      if (unsigned char* grey = stbi_load(path.c_str(), &w, &h, &n, 1)) {
        const auto slash = path.find_last_of("/\\");
        s.loaded.push_back(sculpt::alphaFromGrey(path.substr(slash == std::string::npos ? 0 : slash + 1), w, h, grey));
        stbi_image_free(grey);
        s.set.alpha[b] = s.alphaCount() - 1;
      } else {
        print("That picture could not be read");
      }
    }
  }
}

// ---- the panel -----------------------------------------------------------------------------------

void App::sculptPanel() {
  SculptState& s = sculptState();
  SculptSettings& set = s.set;
  const float u = uiPx(), width = ImGui::GetContentRegionAvail().x;
  const float half = (width - ImGui::GetStyle().ItemSpacing.x) / 2;
  if (!s.active()) {
    ImGui::TextWrapped("Select a mesh and press Sculpt. DynaMesh, ZRemesher and Decimation are also on the Sculpt tab and can be typed.");
    if (ImGui::Button("Sculpt the selected mesh", {width, 0})) sculptStart();
    return;
  }
  FaintGrab faint;
  ImGui::Text("%s triangles, %s points", thousands(s.session->triangles()).c_str(), thousands(s.session->points()).c_str());
  if (ImGui::Button("Done, keep it", {half, 0})) return sculptFinish(true);
  ImGui::SameLine();
  if (ImGui::Button("Discard", {half, 0})) ImGui::OpenPopup("discard");
  if (ImGui::BeginPopup("discard")) {
    ImGui::TextUnformatted("Throw away this sculpting?");
    if (ImGui::Button("Discard it")) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return sculptFinish(false);
    }
    ImGui::EndPopup();
  }
  if (ImGui::Button("Undo", {half, 0})) s.session->undo();
  ImGui::SameLine();
  if (ImGui::Button("Redo", {half, 0})) s.session->redo();
  if (!s.note.empty()) ImGui::TextWrapped("%s", s.note.c_str());

  auto run = [&](const char* line) { sculptIntercept(line); };
  const int b = int(set.brush);
  if (ImGui::CollapsingHeader("Brush", ImGuiTreeNodeFlags_DefaultOpen)) {
    sculptBrushGrid(width);
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##size", &set.size, 1, 500, "Draw Size %.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(width);
    float z = set.intensity[b] * 100;
    if (ImGui::SliderFloat("##z", &z, 0, 100, "Z Intensity %.0f")) set.intensity[b] = z / 100;
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##focal", &set.focal[b], -100, 100, "Focal Shift %.0f");
    if (ImGui::RadioButton("ZAdd", !set.subtract)) set.subtract = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("ZSub", set.subtract)) set.subtract = true;
    ImGui::Checkbox("Front faces only", &set.frontOnly);
    ImGui::Checkbox("Pen pressure sets strength", &set.pressureIntensity);
    ImGui::Checkbox("Pen pressure sets size", &set.pressureSize);
  }
  if (ImGui::CollapsingHeader("Alpha")) sculptAlphaGrid(width);
  if (ImGui::CollapsingHeader("Stroke")) {
    int k = int(set.stroke);
    if (ImGui::RadioButton("Dots", k == 0)) set.stroke = StrokeKind::Dots;
    ImGui::SameLine();
    if (ImGui::RadioButton("DragRect", k == 1)) set.stroke = StrokeKind::DragRect;
    ImGui::SameLine();
    if (ImGui::RadioButton("Spray", k == 2)) set.stroke = StrokeKind::Spray;
    ImGui::SetNextItemWidth(width);
    float spacing = set.spacing * 100;
    if (ImGui::SliderFloat("##spacing", &spacing, 2, 100, "Spacing %.0f %%")) set.spacing = spacing / 100;
    ImGui::Checkbox("LazyMouse (steady strokes)", &set.lazy);
    if (set.lazy) {
      ImGui::SetNextItemWidth(width);
      ImGui::SliderFloat("##lazy", &set.lazyRadius, 2, 100, "Lazy radius %.0f");
    }
    ImGui::Checkbox("Alpha follows the stroke", &set.turnAlpha);
    ImGui::Checkbox("Turn each stamp by chance", &set.spin);
  }
  if (ImGui::CollapsingHeader("Symmetry", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Checkbox("X", &set.symX);
    ImGui::SameLine();
    ImGui::Checkbox("Y", &set.symY);
    ImGui::SameLine();
    ImGui::Checkbox("Z", &set.symZ);
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##radial", &set.radial, 1, 32, set.radial > 1 ? "Radial %d" : "Radial off");
    if (set.radial > 1) {
      ImGui::RadioButton("round X", &set.radialAxis, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Y", &set.radialAxis, 1);
      ImGui::SameLine();
      ImGui::RadioButton("Z", &set.radialAxis, 2);
    }
    ImGui::Checkbox("About the world origin", &set.worldCentre);
  }
  if (ImGui::CollapsingHeader("Sculptris Pro", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Checkbox("Add detail under the brush", &set.dyntopo);
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##detail", &set.detail, 1, 10, "Detail %d");
  }
  if (ImGui::CollapsingHeader("Geometry", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##res", &set.dynaResolution, 16, 1024, "Resolution %d", ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("Project detail back", &set.dynaProject);
    if (ImGui::Button("DynaMesh", {width, 0})) run("DynaMesh");
    ImGui::Separator();
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##faces", &set.remeshFaces, 500, 200000, "Target faces %d", ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("Quads", &set.remeshQuads);
    if (ImGui::Button("ZRemesher", {width, 0})) run("ZRemesher");
    ImGui::Separator();
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##pct", &set.decimatePercent, 1, 90, "Keep %.0f %%");
    if (ImGui::Button("Decimate", {width, 0})) run("DecimationMaster");
    ImGui::Separator();
    if (ImGui::Button("Divide (each face into four)", {width, 0})) run("DivideMesh");
  }
  if (ImGui::CollapsingHeader("Mesh repair")) {
    if (ImGui::Button("Close holes", {half, 0})) run("FillMeshHoles");
    ImGui::SameLine();
    if (ImGui::Button("Fix normals", {half, 0})) run("UnifyMeshNormals");
    ImGui::SetNextItemWidth(width);
    ImGui::InputFloat("##weld", &set.weldDistance, 0, 0, "Weld distance %.4f");
    if (ImGui::Button("Weld points", {half, 0})) run("Weld");
    ImGui::SameLine();
    if (ImGui::Button("Check", {half, 0})) run("Check");
    if (ImGui::Button("Repair all", {width, 0})) run("MeshRepair");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Doubled faces, pinched points, normals, parts under 20 triangles, holes");
  }
  if (ImGui::CollapsingHeader("Masking")) {
    ImGui::TextDisabled("Ctrl paints it, Ctrl+Alt takes it off");
    if (ImGui::Button("Clear", {half, 0})) s.session->fillMask(0);
    ImGui::SameLine();
    if (ImGui::Button("Mask all", {half, 0})) s.session->fillMask(1);
    if (ImGui::Button("Invert", {half, 0})) s.session->invertMask();
    ImGui::SameLine();
    if (ImGui::Button("Blur", {half, 0})) s.session->blurTheMask(false);
    if (ImGui::Button("Sharpen", {half, 0})) s.session->blurTheMask(true);
  }
  if (ImGui::CollapsingHeader("Look")) {
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##clay", render::clayName(set.clay))) {
      for (int c = 0; c < int(render::Clay::Count); ++c)
        if (ImGui::Selectable(render::clayName(render::Clay(c)), int(set.clay) == c)) set.clay = render::Clay(c);
      ImGui::EndCombo();
    }
    ImGui::Checkbox("Polyframe (show faces)", &set.polyframe);
    ImGui::Checkbox("Faceted", &set.faceted);
  }
  ImGui::Dummy({1, 8 * u});
}

}  // namespace ak::app
