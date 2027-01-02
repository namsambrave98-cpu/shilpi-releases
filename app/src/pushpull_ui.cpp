// The Push Pull mode: SketchUp-style tools on the 3D screen. A key starts a tool and the tool
// stays; clicks finish shapes, a typed size and Enter gives an exact one; closed outlines
// become surfaces and faces are pushed and pulled (the modelling is in akriti/pushpull.hpp).
#include "app.hpp"

#include "icons3d.hpp"
#include "pushpull_ui.hpp"
#include "snaps.hpp"
#include "tool_text.hpp"

#include <Standard_Failure.hxx>

#include <akriti/edge_looks.hpp>
#include <akriti/geometry.hpp>
#include <akriti/materials.hpp>
#include <akriti/pushpull.hpp>
#include <akriti/units.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepClass3d_SolidExplorer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <BRepTools.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <set>
#include <map>
#include <array>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace ak::app {

namespace {

constexpr double kPiP = 3.14159265358979323846;

const ImU32 kRed = IM_COL32(215, 45, 45, 255), kGreen = IM_COL32(35, 150, 60, 255), kBlue = IM_COL32(45, 85, 220, 255);
const ImU32 kEnd = IM_COL32(40, 170, 80, 255), kMid = IM_COL32(20, 160, 190, 255), kOn = IM_COL32(210, 60, 60, 255),
            kFace = IM_COL32(40, 90, 210, 255), kInk = IM_COL32(25, 25, 28, 255), kPick = IM_COL32(30, 110, 230, 230),
            kDraft = IM_COL32(20, 20, 22, 235);

struct ToolInfo {
  PpTool tool;
  const char* name;
  const char* key;
  const char* icon;
  const char* hint;
};
const ToolInfo kTools[] = {
    {PpTool::Select, "Select", "Space", "SelAll", "Click to select, drag a box for several"},
    {PpTool::Eraser, "Eraser", "E", "Delete", "Click or drag over edges to erase them; Shift hides them, Ctrl softens"},
    {PpTool::Paint, "Paint", "B", "AssignMaterial", "Click a face to paint it; pick the colour in the panel"},
    {PpTool::Line, "Line", "L", "Line", "Click point after point; a closed outline becomes a surface"},
    {PpTool::Rectangle, "Rectangle", "R", "Rectangle", "Click two corners, or type width,height"},
    {PpTool::Circle, "Circle", "C", "Circle", "Click the centre, then the radius"},
    {PpTool::Polygon, "Polygon", "G", "Polygon", "Click the centre, then a corner; type 8s for eight sides"},
    {PpTool::Arc, "Arc", "A", "Arc", "Click the two ends, then the bulge"},
    {PpTool::PushPull, "Push/Pull", "P", "PushPull", "Click a face, move, click; double-click repeats; Ctrl starts a new face"},
    {PpTool::Offset, "Offset", "F", "Offset", "Click a face, then how far inside or outside"},
    {PpTool::FollowMe, "Follow Me", "", "Sweep1", "Click the line to follow (or Alt+click a face to go round), then the shape"},
    {PpTool::Move, "Move", "M", "Move", "Click a point, then where it goes; a face, edge or corner stretches; Ctrl copies, then x5 or /5"},
    {PpTool::Rotate, "Rotate", "Q", "Rotate", "Click the centre, a direction, then the new one; Ctrl copies, then x5 or /5"},
    {PpTool::Scale, "Scale", "S", "Scale", "Drag a grip to stretch or size (Shift swaps the two), or click three points; type a factor or 2,1,1"},
    {PpTool::Tape, "Tape", "T", "Distance", "Click two points to measure; from an edge it leaves a parallel guide"},
    {PpTool::Protractor, "Protractor", "", "Angle", "Click the corner, the base direction, then the angle of the guide"},
    {PpTool::Orbit, "Orbit", "O", "RotateView", "Drag to orbit (the middle button does it any time)"},
    {PpTool::Pan, "Pan", "H", "Pan", "Drag to slide the view (Shift with the middle button)"},
    {PpTool::Zoom, "Zoom", "Z", "Zoom Window", "Drag up or down to zoom; Shift+Z shows everything"},
};
const ToolInfo& info(PpTool t) {
  for (auto& i : kTools)
    if (i.tool == t) return i;
  return kTools[0];
}
// Panel buttons that run a command.
struct Action {
  const char* name;
  const char* key;
  const char* icon;
  const char* command;
};
const Action kActions[] = {{"Extents", "Shift+Z", "Zoom Extents", "Zoom Extents"}, {"Dimension", "", "Dim", "Dim"}, {"Text", "", "Text", "Text"},
                           {"Section", "", "ClippingPlane", "ClippingPlane"}, {"Component", "", "Block", "Block"}, {"Group", "", "Group", "Group"},
                           {"Tags", "", "Layer", "Layer"}, {"Open .skp", "", "Import", "Import"}};

struct Swatch {
  const char* name;
  Color colour;
};
const Swatch kSwatches[] = {{"White", {236, 234, 228}}, {"Sand", {214, 190, 148}}, {"Brick red", {168, 74, 56}}, {"Terracotta", {196, 112, 70}},
                            {"Wood", {150, 106, 66}}, {"Grass", {110, 150, 80}}, {"Water blue", {96, 148, 190}}, {"Glass", {170, 205, 222}},
                            {"Concrete", {164, 164, 160}}, {"Dark grey", {80, 82, 86}}};

Vec3 axisDir(int a) { return a == 1 ? Vec3{1, 0, 0} : a == 2 ? Vec3{0, 1, 0} : Vec3{0, 0, 1}; }
ImU32 axisColour(int a) { return a == 1 ? kRed : a == 2 ? kGreen : kBlue; }
const char* axisName(int a) { return a == 1 ? "On red axis" : a == 2 ? "On green axis" : "On blue axis"; }

// The plane at a point with a normal, its x axis level where it can be: rectangles on walls stand upright.
Plane levelPlane(const Vec3& origin, Vec3 n) {
  n = n.normalized();
  Vec3 x = std::abs(n.z) > 0.999 ? Vec3{1, 0, 0} : Vec3{0, 0, 1}.cross(n).normalized();
  return {origin, x, n.cross(x).normalized()};
}
std::optional<Vec3> meet(const render::Ray& r, const Plane& p) {
  const Vec3 n = p.normal();
  const double d = r.dir.dot(n);
  if (std::abs(d) < 1e-9) return std::nullopt;
  return r.origin + r.dir * ((p.origin - r.origin).dot(n) / d);
}
// Where the line through `base` along `dir` comes nearest the ray.
std::optional<double> onAxis(const render::Ray& r, const Vec3& base, const Vec3& dir) {
  const Vec3 rd = r.dir.normalized(), w = base - r.origin;
  const double b = dir.dot(rd), den = 1 - b * b;
  if (den < 1e-9) return std::nullopt;
  return (b * rd.dot(w) - dir.dot(w)) / den;
}

std::vector<Vec3> polyline(const TopoDS_Edge& e) {
  std::vector<Vec3> out;
  if (BRep_Tool::Degenerated(e)) return out;
  BRepAdaptor_Curve c(e);
  GCPnts_TangentialDeflection d(c, 0.2, 0.5);
  for (int i = 1; i <= d.NbPoints(); ++i) {
    const gp_Pnt p = d.Value(i);
    out.push_back({p.X(), p.Y(), p.Z()});
  }
  return out;
}
void linesOf(const TopoDS_Shape& s, std::vector<std::vector<Vec3>>& out, std::size_t most = 4000) {
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(s, TopAbs_EDGE, edges);
  for (int i = 1; i <= edges.Extent() && out.size() < most; ++i) out.push_back(polyline(TopoDS::Edge(edges(i))));
}

bool pickable(const Object& o) { return !o.block && !o.annotation && !o.subd && !o.light && !o.detail && !o.clip; }

// The grips of a box: its corners, the middles of its edges and of its faces. Along an axis where
// the box has no size there is only the middle.
std::vector<std::array<int, 3>> gripsOf(const bool flat[3]) {
  std::vector<std::array<int, 3>> out;
  for (int x = -1; x <= 1; ++x)
    for (int y = -1; y <= 1; ++y)
      for (int z = -1; z <= 1; ++z)
        if ((x || y || z) && !(flat[0] && x) && !(flat[1] && y) && !(flat[2] && z)) out.push_back({x, y, z});
  return out;
}
// Where a grip is: `side` -1, 0 or 1 along each axis.
Vec3 gripAt(const Vec3& lo, const Vec3& hi, const int side[3]) {
  return {side[0] < 0 ? lo.x : side[0] > 0 ? hi.x : (lo.x + hi.x) / 2, side[1] < 0 ? lo.y : side[1] > 0 ? hi.y : (lo.y + hi.y) / 2,
          side[2] < 0 ? lo.z : side[2] > 0 ? hi.z : (lo.z + hi.z) / 2};
}
// The point that stays where it is: across the box from the grip, or its middle.
Vec3 anchorOf(const Vec3& lo, const Vec3& hi, const int side[3], bool middle) {
  const int across[3] = {middle ? 0 : -side[0], middle ? 0 : -side[1], middle ? 0 : -side[2]};
  return gripAt(lo, hi, across);
}
// "2" goes to every axis the grip pulls; "2,1.5" to them in turn; "2,1,3" to x, y and z.
std::optional<Vec3> typedFactors(const std::string& text, const int axes[3]) {
  std::string t = text;
  for (char& c : t)
    if (c == ',' || c == ';') c = ' ';
  std::istringstream in(t);
  std::vector<double> v;
  for (double d; in >> d;) v.push_back(d);
  if (v.empty() || !in.eof() || std::any_of(v.begin(), v.end(), [](double d) { return d <= 0; })) return std::nullopt;
  double f[3] = {1, 1, 1};
  std::size_t k = 0;
  const int pulled = (axes[0] != 0) + (axes[1] != 0) + (axes[2] != 0);
  if (v.size() == 3) f[0] = v[0], f[1] = v[1], f[2] = v[2];
  else if (v.size() != 1 && int(v.size()) != pulled) return std::nullopt;
  else
    for (int i = 0; i < 3; ++i)
      if (axes[i]) f[i] = v.size() == 1 ? v[0] : v[k++];
  return Vec3{f[0], f[1], f[2]};
}

std::string numberText(double v, LengthUnit u) {
  char b[64];
  std::snprintf(b, sizeof b, "%.6g %s", std::abs(v) < 1e-9 ? 0.0 : v, unitName(u));
  return b;
}

}  // namespace

// ---- on and off ------------------------------------------------------------------------------

PushPullState& App::ppState() {
  if (!pp_) pp_ = std::make_shared<PushPullState>();
  return *pp_;
}
bool App::pushPulling() const { return pp_ && pp_->on && persona_ == Persona::Model; }

bool App::ppTabOpen() const {
  if (persona_ != Persona::Model || !named_) return false;
  for (auto& g : bars().groups)
    if (g.edge == Edge::Top && g.current() == "Push Pull") return true;
  return false;
}

void App::setPushPull(bool on) {
  PushPullState& s = ppState();
  if (s.on == on) return;
  s.on = on;
  ppCancel();
  s.tool = PpTool::Select;
  s.retype = {};
  s.axisLock = 0;
  if (on) {
    gumball_.active = Gumball::None;
    print("Push Pull mode: one key starts a tool (L line, R rectangle, C circle, P push/pull, M move, O orbit). Esc cancels, Space selects.");
  }
}

// Once a frame: the tab turns the mode on and off.
void App::ppFrame() {
  const bool tab = ppTabOpen();
  if (tab != ppState().tabWas) {
    ppState().tabWas = tab;
    setPushPull(tab);
  }
}

bool App::ppCommand(const std::string& line) {
  std::stringstream ss(line);
  std::string head, rest;
  ss >> head;
  std::getline(ss >> std::ws, rest);
  auto low = [](std::string t) {
    for (auto& c : t) c = char(std::tolower((unsigned char)c));
    return t;
  };
  head = low(head), rest = low(rest);
  if (head == "pushpullmode") {
    const bool on = rest == "on" ? true : rest == "off" ? false : !pushPulling();
    if (on && persona_ != Persona::Model) setPersona(Persona::Model);
    if (named_) bars().open(on ? "Push Pull" : "Home");
    ppState().tabWas = ppTabOpen();
    setPushPull(on);
    return true;
  }
  if (head == "pushpulltool") {
    for (auto& t : kTools) {
      std::string n = low(t.name);
      std::erase_if(n, [](char c) { return c == '/' || c == ' '; });
      std::string want = rest;
      std::erase_if(want, [](char c) { return c == '/' || c == ' '; });
      if (n == want) {
        if (!pushPulling()) ppCommand("PushPullMode on");
        ppTool(t.tool);
        return true;
      }
    }
    print("No Push Pull tool of that name");
    return true;
  }
  return false;
}

void App::ppTool(PpTool t) {
  PushPullState& s = ppState();
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  ppCancel();
  s.tool = t;
  s.retype = {};
  s.copy = s.keep = s.centre = s.measureOnly = false;
}

void App::ppCancel() {
  PushPullState& s = ppState();
  s.points.clear(), s.plane.reset(), s.typed.clear(), s.measure.clear(), s.ghost.clear(), s.ids.clear();
  s.face = kNoObject, s.faceAt.reset(), s.value = 0, s.path = kNoObject, s.pressed = false, s.shiftLock.reset();
  s.stretching = false;
  if (s.onParts) s.onParts = false, subSel_.clear();
}

void App::ppSwitch() {
  PushPullState& s = ppState();
  switch (s.tool) {
    case PpTool::Move:
    case PpTool::Rotate: s.copy = !s.copy, print(s.copy ? "Copying" : "No copy"); break;
    case PpTool::PushPull: s.keep = !s.keep, print(s.keep ? "Push/Pull starts a new face: the old outline stays" : "Push/Pull moves the face"); break;
    case PpTool::Rectangle:
    case PpTool::Scale: s.centre = !s.centre, print(s.centre ? "From the centre" : "From the corner"); break;
    case PpTool::Tape: s.measureOnly = !s.measureOnly, print(s.measureOnly ? "Measuring only" : "Measuring and placing guides"); break;
    default: break;
  }
}

std::string App::ppPrompt() const {
  return std::string(info(pp_->tool).name) + ": " + info(pp_->tool).hint;
}

// ---- where the cursor is held --------------------------------------------------------------

PpInference App::ppInfer(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  PushPullState& s = ppState();
  PpInference out;
  const render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  const std::optional<Vec3> base = s.points.empty() ? std::nullopt : std::optional<Vec3>(s.points.back());

  // The flat face under the mouse.
  const auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(3 * uiPx()), render::PickFirst::Faces);
  if (hit && hit.face > 0 && !hit.edge)
    if (const auto o = doc_.get(realId(hit.id)); o && pickable(*o) && selectable(*o)) {
      const ObjectId ref = faceRef(o->id, hit.face);
      if (const auto pl = pp::facePlane(doc_, ref)) out.face = ref, out.facePlane = pl;
    }

  SnapSettings snapping;
  snapping.end = snapping.mid = snapping.center = snapping.intersection = snapping.near = snapping.point = snapping.quadrant = true;
  snapping.osnap = !ImGui::GetIO().KeyAlt;
  snapping.radiusPx = 9 * uiPx();
  snapping.from = base;
  snapping.hideBehind = (v.opt.shaded || v.opt.rendered) && !v.opt.xray;
  snapping.wanted = [this](const Object& o) { return selectable(o); };
  SnapResult found = snap(doc_, cache_, v.cam, mx, my, pw, ph, snapping);
  if (found.snapped && (found.kind == "Near" || found.kind == "Mid" || found.kind == "End")) {
    // A straight edge gives its direction to what starts on it.
    if (const auto o = doc_.get(found.object); o && pickable(*o)) {
      TopTools_IndexedMapOfShape edges;
      TopExp::MapShapes(o->shape, TopAbs_EDGE, edges);
      BRepBuilderAPI_MakeVertex probe(gp_Pnt(found.point.x, found.point.y, found.point.z));
      for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(edges(i));
        BRepAdaptor_Curve c(e);
        if (c.GetType() != GeomAbs_Line) continue;
        BRepExtrema_DistShapeShape d(probe.Vertex(), e);
        if (d.IsDone() && d.Value() < 1e-4) {
          out.edge = edgeRef(found.object, i);
          const auto dir = c.Line().Direction();
          out.edgeDir = {dir.X(), dir.Y(), dir.Z()};
          break;
        }
      }
    }
  }

  auto screenGap = [&](const Vec3& p) {
    double sx, sy;
    return v.cam.project(p, pw, ph, sx, sy) ? std::hypot(sx - mx, sy - my) : 1e300;
  };
  auto set = [&](const Vec3& p, const std::string& kind, unsigned colour) { out.valid = true, out.point = p, out.kind = kind, out.colour = colour; };
  const auto snapName = [](const std::string& k) -> std::pair<std::string, ImU32> {
    if (k == "End") return {"Endpoint", kEnd};
    if (k == "Mid") return {"Midpoint", kMid};
    if (k == "Cen") return {"Centre", kMid};
    if (k == "Int") return {"Intersection", kInk};
    if (k == "Near") return {"On edge", kOn};
    return {k, kEnd};
  };

  // A direction held by an arrow key or Shift: points go onto it, taking their length from what is snapped.
  std::optional<Vec3> held;
  unsigned heldColour = kInk;
  std::string heldName = "Held";
  if (s.axisLock && base) held = axisDir(s.axisLock), heldColour = axisColour(s.axisLock), heldName = axisName(s.axisLock);
  else if (s.shiftLock && base) held = *s.shiftLock;
  if (held) {
    if (found.snapped && found.kind != "Near") set(*base + *held * (found.point - *base).dot(*held), heldName, heldColour);
    else if (const auto t = onAxis(ray, *base, *held)) set(*base + *held * *t, heldName, heldColour);
    out.axis = s.axisLock;
    return out;
  }
  if (found.snapped) {
    const auto [name, colour] = snapName(found.kind);
    set(found.point, name, colour);
    return out;
  }
  // Along an axis from the last point.
  if (base) {
    double best = 9 * uiPx();
    for (int a = 1; a <= 3; ++a)
      if (const auto t = onAxis(ray, *base, axisDir(a))) {
        const Vec3 q = *base + axisDir(a) * *t;
        if (std::abs(*t) > 1e-6 && screenGap(q) < best && (!s.plane || std::abs(axisDir(a).dot(s.plane->normal())) < 0.999 || s.tool == PpTool::Line))
          best = screenGap(q), set(q, axisName(a), axisColour(a)), out.axis = a;
      }
    if (out.valid && s.tool != PpTool::Rectangle) return out;
    out.valid = false, out.axis = 0;
  }
  // On the plane being drawn on, else the face under the mouse, else the construction plane.
  if (s.plane) {
    if (const auto p = meet(ray, *s.plane)) set(*p, "", kInk);
    return out;
  }
  if (out.facePlane)
    if (const auto p = meet(ray, *out.facePlane)) {
      set(*p, "On face", kFace);
      return out;
    }
  Plane ground = v.cam.cplane();
  if (base) ground.origin = *base;
  if (const auto p = meet(ray, ground)) set(*p, "", kInk);
  return out;
}

// ---- the steps of the tools ----------------------------------------------------------------

// Runs one step of the model, saying why when it cannot be done.
bool App::ppTry(const std::function<void()>& step) {
  try {
    step();
    return true;
  } catch (const std::exception& e) {
    print(e.what());
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("The shape does not allow that");
  }
  return false;
}

// A move, turn or scale by the command that does it, so that blocks, groups and notes follow.
std::vector<ObjectId> App::ppTransform(const std::string& command, const std::vector<ObjectId>& ids, const Plane& plane, const Vec3& from,
                                       const std::string& amount, const std::optional<Vec3>& to, bool copy) {
  CommandSession c(doc_, [this](const std::string& m) { print(m); });
  c.cplane = plane;
  c.setScripted(true);
  doc_.selectOnly(ids);
  c.start(command);
  if (c.currentInput() && c.currentInput()->kind == InputKind::Objects) {
    c.feedObjects(ids);
    c.enter();
  }
  if (command != "Copy" && command != "Move") c.setOption("Copy", copy ? "Yes" : "No");
  c.feedPoint(from);
  if (to) c.feedPoint(*to);
  else c.feedText(amount);
  if (c.status() == CommandSession::Status::Collecting) c.enter();
  if (c.status() != CommandSession::Status::Done) {
    if (c.status() == CommandSession::Status::Collecting) c.cancel();
    print("That could not be done to what is selected");
    return {};
  }
  const bool copied = copy || command == "Copy";
  std::vector<ObjectId> made = copied ? c.lastCreated() : ids;
  doc_.selectOnly(made);
  return made;
}

// Remembers how to do the last step again with a typed value.
void App::ppRemember(std::function<bool(const std::string&)> again) {
  PushPullState& s = ppState();
  s.retype = std::move(again);
  s.retypeAt = doc_.contentCounter();
}

bool App::ppLength(const std::string& text, double& out) const { return parseLengthText(text, doc_.state().units, out); }

void App::ppDraw(const std::vector<TopoDS_Edge>& edges, const std::optional<Plane>& plane, int* faces) {
  if (edges.empty()) return;
  ppTry([&] {
    const auto made = pp::draw(doc_, edges, plane);
    if (faces) *faces = made.faces;
    doc_.clearSelection();
  });
}

// The second point of a shape (or a typed value) has been given.
void App::ppShape(const Vec3& end) {
  PushPullState& s = ppState();
  if (s.points.empty() || !s.plane) return;
  const Vec3 a = s.points[0];
  const Plane pl = *s.plane;
  const PpTool tool = s.tool;
  const int sides = s.sides;
  const bool centre = s.centre;
  auto make = [this, tool, a, pl, sides, centre](const Vec3& b) {
    const double r = ((b - a) - pl.normal() * (b - a).dot(pl.normal())).length();
    if (tool == PpTool::Rectangle) ppDraw(pp::rectangleEdges(pl, centre ? a - (b - a) : a, b), pl);
    else if (tool == PpTool::Circle) ppDraw(pp::circleEdges(a, pl.normal(), r), pl);
    else if (tool == PpTool::Polygon) ppDraw(pp::polygonEdges(a, pl.normal(), a + (b - a - pl.normal() * (b - a).dot(pl.normal())), sides), pl);
  };
  const std::uint64_t before = doc_.contentCounter();
  make(end);
  s.points.clear(), s.plane.reset();
  if (doc_.contentCounter() == before) return;
  ppRemember([this, make, tool, a, pl, end, centre](const std::string& text) {
    Vec3 b;
    if (tool == PpTool::Rectangle) {
      const auto comma = text.find_first_of(",;");
      double w, h;
      if (comma == std::string::npos || !ppLength(text.substr(0, comma), w) || !ppLength(text.substr(comma + 1), h)) return false;
      const double sx = (end - a).dot(pl.xAxis) < 0 ? -1 : 1, sy = (end - a).dot(pl.yAxis) < 0 ? -1 : 1;
      const double k = centre ? 0.5 : 1;
      b = a + pl.xAxis * (w * sx * k) + pl.yAxis * (h * sy * k);
    } else {
      double r;
      if (!ppLength(text, r) || (end - a).length() < 1e-9) return false;
      b = a + (end - a).normalized() * r;
    }
    doc_.undo();
    make(b);
    return true;
  });
}

void App::ppLineTo(const Vec3& b) {
  PushPullState& s = ppState();
  if (s.points.empty()) return;
  const Vec3 a = s.points.back();
  if ((b - a).length() < 1e-6) return;
  int faces = 0;
  std::optional<Plane> hint = s.plane;
  if (hint && std::abs((b - hint->origin).dot(hint->normal())) > 1e-4) hint.reset();
  const std::uint64_t before = doc_.contentCounter();
  ppDraw(pp::lineEdges({a, b}), hint, &faces);
  if (doc_.contentCounter() == before) return;
  if (faces > 0) {  // a surface closed: the line is done
    s.points.clear(), s.plane.reset();
  } else {
    s.points = {b};
    s.plane = hint;
  }
  s.axisLock = 0;
  ppRemember([this, a, b](const std::string& text) {
    double len;
    if (!ppLength(text, len) || (b - a).length() < 1e-9) return false;
    PushPullState& st = ppState();
    doc_.undo();
    st.points = {a};
    ppLineTo(a + (b - a).normalized() * len);
    return true;
  });
}

void App::ppPushPull(ObjectId face, double distance, bool keep) {
  PushPullState& s = ppState();
  if (std::abs(distance) < 1e-9) return;
  const std::uint64_t before = doc_.contentCounter();
  ppTry([&] { pp::pushPull(doc_, face, distance, keep); });
  doc_.clearSelection();
  if (doc_.contentCounter() == before) return;
  s.lastPush = distance;
  ppRemember([this, face, distance, keep](const std::string& text) {
    double d;
    if (!ppLength(text, d)) return false;
    doc_.undo();
    ppPushPull(face, distance < 0 ? -d : d, keep);
    return true;
  });
}

void App::ppOffset(ObjectId face, double distance) {
  if (std::abs(distance) < 1e-9) return;
  const std::uint64_t before = doc_.contentCounter();
  ppTry([&] { pp::offsetFace(doc_, face, distance); });
  doc_.clearSelection();
  if (doc_.contentCounter() == before) return;
  ppState().lastOffset = distance;
  ppRemember([this, face, distance](const std::string& text) {
    double d;
    if (!ppLength(text, d)) return false;
    doc_.undo();
    ppOffset(face, distance < 0 ? -d : d);
    return true;
  });
}

namespace {
// "x5", "5x", "*5": that many copies in a row. "/5", "5/": that many shared out over the step.
std::optional<std::pair<int, bool>> arrayAsked(std::string t) {
  std::erase(t, ' ');
  if (t.size() < 2) return std::nullopt;
  auto mark = [](char c) { return c == 'x' || c == 'X' || c == '*' || c == '/'; };
  if (!mark(t.front()) && !mark(t.back())) return std::nullopt;
  const bool split = t.front() == '/' || t.back() == '/';
  std::erase_if(t, [](char c) { return !std::isdigit((unsigned char)c); });
  const int n = t.empty() || t.size() > 4 ? 0 : std::stoi(t);
  if (n < 2 || n > 500) return std::nullopt;
  return std::make_pair(n, split);
}
}  // namespace

void App::ppMove(const std::vector<ObjectId>& ids, const Vec3& delta, bool copy) {
  if (ids.empty() || delta.length() < 1e-9) return;
  const std::uint64_t before = doc_.contentCounter();
  const auto made = ppTransform(copy ? "Copy" : "Move", ids, Plane::worldXY(), {0, 0, 0}, "", delta, false);
  if (made.empty() || doc_.contentCounter() == before) return;
  ppRemember([this, ids, delta, copy](const std::string& text) {
    // "x5" or "5x": that many copies in a row. "/5" or "5/": that many shared out over the distance.
    const std::string& t = text;
    if (const auto asked = arrayAsked(text); copy && asked) {
      const auto [n, split] = *asked;
      doc_.undo();
      doc_.begin("Copy");
      std::vector<ObjectId> all;
      for (int i = 1; i <= n; ++i) {
        const Vec3 d = split ? delta * (double(i) / n) : delta * double(i);
        for (ObjectId id : ppTransform("Copy", ids, Plane::worldXY(), {0, 0, 0}, "", d, false)) all.push_back(id);
      }
      doc_.commit();
      doc_.selectOnly(all);
      ppState().retype = {};
      return true;
    }
    double len;
    if (!ppLength(t, len)) return false;
    doc_.undo();
    ppMove(ids, delta.normalized() * len, copy);
    return true;
  });
}

void App::ppCopyParts(const std::vector<ObjectId>& parts, const Vec3& delta) {
  if (parts.empty() || delta.length() < 1e-9) return;
  std::vector<ObjectId> made;
  ppTry([&] { made = pp::copyParts(doc_, parts, delta); });
  if (made.empty()) return;
  doc_.selectOnly(made);
  ppRemember([this, parts, delta](const std::string& text) {
    if (const auto asked = arrayAsked(text)) {
      const auto [n, split] = *asked;
      doc_.undo();
      doc_.begin("Copy");
      std::vector<ObjectId> all;
      for (int i = 1; i <= n; ++i)
        for (ObjectId id : pp::copyParts(doc_, parts, split ? delta * (double(i) / n) : delta * double(i))) all.push_back(id);
      doc_.commit();
      doc_.selectOnly(all);
      ppState().retype = {};
      return true;
    }
    double len;
    if (!ppLength(text, len)) return false;
    doc_.undo();
    ppCopyParts(parts, delta.normalized() * len);
    return true;
  });
}

void App::ppRotate(const std::vector<ObjectId>& ids, const Plane& at, double degrees, bool copy) {
  if (ids.empty() || std::abs(degrees) < 1e-9) return;
  char amount[48];
  std::snprintf(amount, sizeof amount, "%.12g", degrees);
  const std::uint64_t before = doc_.contentCounter();
  ppTransform("Rotate", ids, at, at.origin, amount, std::nullopt, copy);
  if (doc_.contentCounter() == before) return;
  ppRemember([this, ids, at, degrees, copy](const std::string& text) {
    if (const auto asked = arrayAsked(text); copy && asked) {  // copies round the centre
      const auto [n, split] = *asked;
      doc_.undo();
      doc_.begin("Copy");
      std::vector<ObjectId> all;
      for (int i = 1; i <= n; ++i) {
        char amount[48];
        std::snprintf(amount, sizeof amount, "%.12g", split ? degrees * i / n : degrees * i);
        for (ObjectId id : ppTransform("Rotate", ids, at, at.origin, amount, std::nullopt, true)) all.push_back(id);
      }
      doc_.commit();
      doc_.selectOnly(all);
      ppState().retype = {};
      return true;
    }
    double d;
    std::istringstream in(text);
    if (!(in >> d)) return false;
    doc_.undo();
    ppRotate(ids, at, degrees < 0 ? -d : d, copy);
    return true;
  });
}

void App::ppScale(const std::vector<ObjectId>& ids, const Vec3& base, double factor) {
  if (ids.empty() || factor <= 1e-9 || std::abs(factor - 1) < 1e-9) return;
  char amount[48];
  std::snprintf(amount, sizeof amount, "%.12g", factor);
  const std::uint64_t before = doc_.contentCounter();
  ppTransform("Scale", ids, Plane::worldXY(), base, amount, std::nullopt, false);
  if (doc_.contentCounter() == before) return;
  ppRemember([this, ids, base](const std::string& text) {
    double f;
    std::istringstream in(text);
    if (!(in >> f) || f <= 0) return false;
    doc_.undo();
    ppScale(ids, base, f);
    return true;
  });
}

void App::ppStretchScale(const std::vector<ObjectId>& ids, const Vec3& base, const Vec3& factors, const int axes[3]) {
  const Vec3 f = factors;
  if (ids.empty() || f.x <= 1e-9 || f.y <= 1e-9 || f.z <= 1e-9 || (f - Vec3{1, 1, 1}).length() < 1e-9) return;
  const std::uint64_t before = doc_.contentCounter();
  if (std::abs(f.x - f.y) < 1e-9 && std::abs(f.x - f.z) < 1e-9) {
    ppScale(ids, base, f.x);
  } else {
    CommandSession c(doc_, [this](const std::string& m) { print(m); });
    c.cplane = Plane::worldXY();
    c.setScripted(true);
    doc_.selectOnly(ids);
    c.start("ScaleNU");
    if (c.currentInput() && c.currentInput()->kind == InputKind::Objects) {
      c.feedObjects(ids);
      c.enter();
    }
    c.setOption("WorldCoordinates", "Yes");
    c.feedPoint(base);
    for (double v : {f.x, f.y, f.z}) {
      char amount[48];
      std::snprintf(amount, sizeof amount, "%.12g", v);
      c.feedText(amount);
    }
    if (c.status() == CommandSession::Status::Collecting) c.enter();
    if (c.status() != CommandSession::Status::Done) {
      if (c.status() == CommandSession::Status::Collecting) c.cancel();
      print("That could not be done to what is selected");
    }
    doc_.selectOnly(ids);
  }
  if (doc_.contentCounter() == before) return;
  const std::array<int, 3> pulled{axes[0], axes[1], axes[2]};
  ppRemember([this, ids, base, pulled](const std::string& text) {
    const auto next = typedFactors(text, pulled.data());
    if (!next) return false;
    doc_.undo();
    ppStretchScale(ids, base, *next, pulled.data());
    return true;
  });
}

void App::ppGuide(const Vec3& at, const Vec3& dir) {
  if (dir.length() < 1e-9) return;
  const Vec3 d = dir.normalized();
  auto it = doc_.state().notes.find("guides");
  std::string all = it == doc_.state().notes.end() ? "" : it->second;
  char line[200];
  std::snprintf(line, sizeof line, "%.12g %.12g %.12g %.12g %.12g %.12g\n", at.x, at.y, at.z, d.x, d.y, d.z);
  doc_.setNote("guides", all + line);
  print("Guide added (View > Guides > Remove guide takes it away)");
}

void App::ppPaint(ObjectId face) {
  const Swatch& w = kSwatches[std::size_t(std::clamp(ppState().paint, 0, int(std::size(kSwatches)) - 1))];
  const ObjectId id = refObject(face);
  if (!doc_.get(id)) return;
  ppTry([&] {
    doc_.begin("Paint");
    std::string material;
    for (auto& m : doc_.state().materials)
      if (m->name == w.name) material = m->id;
    if (material.empty()) {
      RenderMaterial m;
      m.name = w.name, m.base = w.colour, m.roughness = 0.8f;
      if (std::string(w.name) == "Glass") m.type = "Glass", m.opacity = 0.35f;
      material = addMaterial(doc_, m);
    }
    Object o = *doc_.get(id);
    const int f = isFaceRef(face) ? int(refFace(face)) : 0;
    if (f > 0 && o.kind() != GeomKind::Surface && std::size_t(f) <= o.names.faces.size()) o.faceMaterials[o.names.faces[std::size_t(f - 1)]] = material;
    else o.material = material, o.faceMaterials.clear();
    o.color = w.colour;
    if (f > 0 && o.kind() != GeomKind::Surface) o.color = doc_.get(id)->color;
    doc_.replace(id, o);
    doc_.commit();
  });
}

// The face, edge or corner of a shape under the mouse, for Move to stretch.
ObjectId App::ppPartAt(const PpInference& h, const render::PickHit& near) const {
  auto shape = [&](ObjectId ref) -> ObjectPtr {
    const auto o = ref == kNoObject ? nullptr : doc_.get(refObject(ref));
    if (!o || !pickable(*o) || !selectable(*o) || (o->kind() != GeomKind::Solid && o->kind() != GeomKind::Surface && o->kind() != GeomKind::PolySurface)) return nullptr;
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(o->shape, TopAbs_FACE, faces);
    return faces.Extent() > 1 ? o : nullptr;
  };
  // The edge right under the mouse comes before the face behind it.
  const ObjectId edge = h.edge != kNoObject ? h.edge : near && near.edge > 0 ? edgeRef(near.id, near.edge) : kNoObject;
  const auto o = shape(edge != kNoObject ? edge : h.face);
  if (!o) return kNoObject;
  if (h.kind == "Endpoint") {
    TopTools_IndexedMapOfShape corners;
    TopExp::MapShapes(o->shape, TopAbs_VERTEX, corners);
    for (int i = 1; i <= corners.Extent(); ++i) {
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(corners(i)));
      if ((Vec3{p.X(), p.Y(), p.Z()} - h.point).length() < 1e-4) return vertexRef(o->id, i);
    }
  }
  return edge != kNoObject ? edge : h.face;
}

void App::ppStretch(const Vec3& delta) {
  const std::vector<ObjectId> parts = subSel_;
  gp_Trsf t;
  t.SetTranslation(gp_Vec(delta.x, delta.y, delta.z));
  const bool done = changeParts("Move", [delta](const Vec3& p) { return p + delta; }, t);
  ppCancel();
  doc_.clearSelection();
  if (!done) return;
  ppRemember([this, parts, delta](const std::string& text) {
    double len;
    if (!ppLength(text, len) || delta.length() < 1e-9) return false;
    doc_.undo();
    subSel_ = parts;
    ppState().onParts = true;
    ppStretch(delta.normalized() * len);
    return true;
  });
}

bool App::ppPickMore(const render::PickHit& hit, int clicks, bool add) {
  const auto o = doc_.get(hit.id);
  if (!o || !selectable(*o)) return false;
  if (clicks >= 3) {
    // Everything that shares a corner with the shape, and what shares one with that.
    using Key = std::array<long long, 3>;
    std::map<Key, std::vector<ObjectId>> at;
    std::map<ObjectId, std::vector<Key>> corners;
    for (ObjectId id : doc_.objectIds()) {
      const auto x = doc_.get(id);
      if (!x || !pickable(*x) || !selectable(*x) || x->shape.IsNull()) continue;
      for (TopExp_Explorer v(x->shape, TopAbs_VERTEX); v.More(); v.Next()) {
        const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
        const Key k{std::llround(p.X() * 1000), std::llround(p.Y() * 1000), std::llround(p.Z() * 1000)};
        at[k].push_back(id), corners[id].push_back(k);
      }
    }
    std::set<ObjectId> joined{hit.id};
    for (std::vector<ObjectId> next{hit.id}; !next.empty();) {
      const ObjectId id = next.back();
      next.pop_back();
      for (const Key& k : corners[id])
        for (ObjectId other : at[k])
          if (joined.insert(other).second) next.push_back(other);
    }
    subSel_.clear();
    std::vector<ObjectId> ids;
    for (ObjectId id : joined)
      for (ObjectId g : withGroups({id})) ids.push_back(g);
    if (add) for (ObjectId id : ids) doc_.select(id);
    else doc_.selectOnly(ids);
    return true;
  }
  if (!pickable(*o) || (o->kind() != GeomKind::Solid && o->kind() != GeomKind::Surface && o->kind() != GeomKind::PolySurface)) return false;
  TopTools_IndexedMapOfShape faces, edges;
  TopExp::MapShapes(o->shape, TopAbs_FACE, faces);
  TopExp::MapShapes(o->shape, TopAbs_EDGE, edges);
  std::vector<ObjectId> parts;
  if (hit.edge > 0 && hit.edge <= edges.Extent()) {
    parts.push_back(edgeRef(hit.id, hit.edge));
    for (int f = 1; f <= faces.Extent(); ++f)
      for (TopExp_Explorer x(faces(f), TopAbs_EDGE); x.More(); x.Next())
        if (x.Current().IsSame(edges(hit.edge))) {
          parts.push_back(faceRef(hit.id, f));
          break;
        }
  } else if (hit.face > 0 && hit.face <= faces.Extent()) {
    parts.push_back(faceRef(hit.id, hit.face));
    for (TopExp_Explorer x(faces(hit.face), TopAbs_EDGE); x.More(); x.Next()) {
      const int e = edges.FindIndex(x.Current());
      if (e > 0 && !BRep_Tool::Degenerated(TopoDS::Edge(x.Current()))) parts.push_back(edgeRef(hit.id, e));
    }
  } else {
    return false;
  }
  if (!add) subSel_.clear();
  for (ObjectId r : parts)
    if (std::find(subSel_.begin(), subSel_.end(), r) == subSel_.end()) subSel_.push_back(r);
  doc_.clearSelection();
  return true;
}

bool App::ppDeleteParts() {
  if (!pushPulling() || !doc_.selection().empty() || subSel_.empty()) return false;
  std::vector<ObjectId> faces, edges;
  for (ObjectId r : subSel_) {
    const auto o = doc_.get(refObject(r));
    if (!o || !pickable(*o) || (o->kind() != GeomKind::Solid && o->kind() != GeomKind::Surface && o->kind() != GeomKind::PolySurface)) return false;
    if (isFaceRef(r)) faces.push_back(r);
    else if (isEdgeRef(r)) edges.push_back(r);
  }
  if (!faces.empty()) ppTry([&] { pp::removeFaces(doc_, subSel_); });
  else if (edges.size() == 1) ppTry([&] { pp::erase(doc_, edges[0]); });
  else print("Pick one edge at a time to delete, or drag the Eraser over them");
  subSel_.clear();
  return true;
}

// ---- the mouse -----------------------------------------------------------------------------

bool App::ppInput(ViewPanel& v, int index, bool hovered, double mx, double my, std::uint32_t pw, std::uint32_t ph, float scale) {
  if (!pushPulling() || !modelView(index)) return false;
  PushPullState& s = ppState();
  ImGuiIO& io = ImGui::GetIO();
  if (session_.status() == CommandSession::Status::Collecting) return false;  // a command from the menus runs as usual
  const bool mine = s.view == index && s.pressed;
  if (!hovered && !mine) return false;
  if (hovered) {
    s.view = index;
    s.hover = ppInfer(v, mx, my, pw, ph);
  }
  const bool down = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
  const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  const float moved = std::hypot(io.MousePos.x - s.pressX, io.MousePos.y - s.pressY);
  const bool dragEnd = s.pressed && released && moved > 8 * uiPx();  // press, drag, let go also finishes
  if (down) s.pressed = true, s.pressX = io.MousePos.x, s.pressY = io.MousePos.y, activeView_ = index;
  if (released) s.pressed = false;

  const PpInference& h = s.hover;
  const render::Ray ray = v.cam.rayAt(mx, my, pw, ph);
  auto under = [&](render::PickFirst first) {
    auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(5 * uiPx()), first);
    if (hit) {
      hit.id = realId(hit.id);
      const auto o = doc_.get(hit.id);
      if (!o || !selectable(*o)) hit = render::PickHit{};
    }
    return hit;
  };
  auto takeSelection = [&] {
    s.ids.assign(doc_.selection().begin(), doc_.selection().end());
    if (s.ids.empty())
      if (const auto hit = under(render::PickFirst::Nearest)) {
        s.ids = withGroups({hit.id});
        doc_.selectOnly(s.ids);
      }
    s.ghost.clear();
    for (ObjectId id : s.ids)
      if (const auto o = doc_.get(id)) linesOf(o->shape, s.ghost);
    if (s.ids.empty()) print("Click on what you want to change");
    return !s.ids.empty();
  };

  switch (s.tool) {
    case PpTool::Select: {
      const int clicks = down ? ImGui::GetMouseClickedCount(ImGuiMouseButton_Left) : 0;
      if (clicks < 2) return false;  // a single click selects as usual
      const auto hit = under(render::PickFirst::Edges);
      return hit && ppPickMore(hit, clicks, io.KeyShift);
    }
    case PpTool::Orbit:
    case PpTool::Pan:
    case PpTool::Zoom: {
      if (held && s.pressed && !v.locked && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        if (s.tool == PpTool::Orbit) ppOrbit(v, io.MouseDelta.x, io.MouseDelta.y, scale, ph);
        else if (s.tool == PpTool::Pan) v.cam.pan(io.MouseDelta.x * scale, io.MouseDelta.y * scale, ph);
        else v.cam.zoom(std::exp(double(io.MouseDelta.y) * 0.008));
      }
      return true;
    }
    case PpTool::Eraser: {
      if (held && s.pressed) {
        const auto hit = under(render::PickFirst::Edges);
        if (hit) {
          const auto o = doc_.get(hit.id);
          // With Shift the edge is only hidden, with Ctrl softened as well; the shape stays.
          if ((io.KeyShift || io.KeyCtrl) && o && o->kind() != GeomKind::Curve) {
            Object looks = *o;
            if (pickable(*o) && edgelooks::hide(looks, hit.edge, io.KeyCtrl)) ppTry([&] {
              doc_.begin(io.KeyCtrl ? "Soften edge" : "Hide edge");
              doc_.replace(hit.id, std::move(looks));
              doc_.commit();
            });
          } else if (o && o->kind() == GeomKind::Curve && hit.edge <= 0) ppTry([&] { pp::erase(doc_, hit.id); });
          else if (o && pickable(*o) && hit.edge > 0) ppTry([&] { pp::erase(doc_, edgeRef(hit.id, hit.edge)); });
          else if (o && o->kind() == GeomKind::Curve) ppTry([&] { pp::erase(doc_, hit.id); });
          doc_.clearSelection();
          s.pressed = !down ? s.pressed : true;
        }
      }
      return true;
    }
    case PpTool::Paint:
      if (down) {
        if (const auto hit = under(render::PickFirst::Faces); hit && hit.face > 0) {
          const auto o = doc_.get(hit.id);
          if (io.KeyShift && o) {
            doc_.begin("Paint");
            const std::string was = o->material;
            const auto colour = o->color;
            for (ObjectId id : doc_.objectIds())
              if (const auto x = doc_.get(id); x && pickable(*x) && selectable(*x) && x->kind() != GeomKind::Curve && x->material == was && x->color == colour) ppPaint(id);
            doc_.commit();
          } else {
            ppPaint(io.KeyCtrl ? hit.id : faceRef(hit.id, hit.face));
          }
        }
      }
      return true;
    case PpTool::Line: {
      if (!h.valid) return true;
      if (down) {
        if (s.points.empty()) {
          s.points = {h.point};
          s.plane = h.facePlane;
          s.retype = {};
        } else {
          ppLineTo(h.point);
        }
      } else if (dragEnd && !s.points.empty()) {
        ppLineTo(h.point);
      }
      if (!s.points.empty()) s.measure = numberText((h.point - s.points.back()).length(), doc_.state().units);
      return true;
    }
    case PpTool::Rectangle:
    case PpTool::Circle:
    case PpTool::Polygon: {
      if (!h.valid) return true;
      if (down && s.points.empty()) {
        Plane pl;
        if (s.axisLock) pl = levelPlane(h.point, axisDir(s.axisLock));
        else if (h.facePlane) pl = levelPlane(h.point, h.facePlane->normal());
        else pl = levelPlane(h.point, v.cam.cplane().normal());
        s.points = {h.point};
        s.plane = pl;
        s.retype = {};
        s.typed.clear();
      } else if ((down || dragEnd) && !s.points.empty()) {
        const Vec3 b = h.point - s.plane->normal() * (h.point - s.points[0]).dot(s.plane->normal());
        ppShape(b);
      }
      if (!s.points.empty() && s.plane) {
        const Vec3 d = h.point - s.points[0];
        if (s.tool == PpTool::Rectangle)
          s.measure = numberText(std::abs(d.dot(s.plane->xAxis)) * (s.centre ? 2 : 1), doc_.state().units) + " , " +
                      numberText(std::abs(d.dot(s.plane->yAxis)) * (s.centre ? 2 : 1), doc_.state().units);
        else
          s.measure = "radius " + numberText((d - s.plane->normal() * d.dot(s.plane->normal())).length(), doc_.state().units) +
                      (s.tool == PpTool::Polygon ? "  (" + std::to_string(s.sides) + " sides)" : "");
      }
      return true;
    }
    case PpTool::Arc: {
      if (!h.valid) return true;
      if (down) {
        if (s.points.empty()) {
          s.plane = h.facePlane ? std::optional<Plane>(levelPlane(h.point, h.facePlane->normal())) : std::nullopt;
          s.points = {h.point};
          s.retype = {};
        } else if (s.points.size() == 1) {
          if (!s.plane) {
            Plane ground = v.cam.cplane();
            if (std::abs((h.point - s.points[0]).dot(ground.normal())) < 1e-6) s.plane = levelPlane(s.points[0], ground.normal());
          }
          s.points.push_back(h.point);
        } else {
          const auto edges = pp::arcEdges(s.points[0], s.points[1], h.point);
          ppDraw(edges, s.plane);
          s.points.clear(), s.plane.reset();
        }
      }
      if (s.points.size() == 1) s.measure = "chord " + numberText((h.point - s.points[0]).length(), doc_.state().units);
      if (s.points.size() == 2) {
        const Vec3 mid = (s.points[0] + s.points[1]) * 0.5;
        s.measure = "bulge " + numberText((h.point - mid).length(), doc_.state().units);
      }
      return true;
    }
    case PpTool::PushPull: {
      if (s.face == kNoObject) {
        if (down && h.face != kNoObject) {
          if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && std::abs(s.lastPush) > 0) {
            ppPushPull(h.face, s.lastPush, s.keep);
          } else {
            s.face = h.face, s.faceAt = h.facePlane, s.value = 0, s.retype = {};
            // Drawn where clicked, so that the move is measured from the hand.
            if (const auto p = meet(ray, *s.faceAt)) s.points = {*p};
          }
        }
      } else if (s.faceAt) {
        const Vec3 n = s.faceAt->normal(), from = s.points.empty() ? s.faceAt->origin : s.points[0];
        if (h.valid && !h.kind.empty() && h.kind != "On face" && h.kind != "On edge" && h.axis == 0)
          s.value = (h.point - s.faceAt->origin).dot(n);  // as high as what is snapped to
        else if (const auto t = onAxis(ray, from, n))
          s.value = *t;
        s.measure = numberText(std::abs(s.value), doc_.state().units) + (s.keep ? "  (keeping the outline)" : "");
        if (down && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && std::abs(s.value) < 1e-6 && std::abs(s.lastPush) > 0) {
          const ObjectId face = s.face;
          ppCancel();
          ppPushPull(face, s.lastPush, s.keep);
        } else if ((down || dragEnd) && std::abs(s.value) > 1e-6) {
          const ObjectId face = s.face;
          const double d = s.value;
          ppCancel();
          ppPushPull(face, d, s.keep);
        }
      }
      return true;
    }
    case PpTool::Offset: {
      if (down && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && std::abs(s.lastOffset) > 0 && h.face != kNoObject) {
        const ObjectId face = s.face != kNoObject ? s.face : h.face;
        ppCancel();
        ppOffset(face, s.lastOffset);
      } else if (s.face == kNoObject) {
        if (down && h.face != kNoObject) s.face = h.face, s.faceAt = h.facePlane, s.value = 0, s.retype = {};
      } else if (s.faceAt) {
        if (const auto p = meet(ray, *s.faceAt)) {
          ppTry([&] {
            const TopoDS_Shape face = shapeOfRef(doc_, s.face);
            BRepBuilderAPI_MakeVertex probe(gp_Pnt(p->x, p->y, p->z));
            BRepExtrema_DistShapeShape rim(probe.Vertex(), BRepTools::OuterWire(TopoDS::Face(face)));
            BRepExtrema_DistShapeShape inside(probe.Vertex(), face);
            const double d = rim.IsDone() ? rim.Value() : 0;
            s.value = inside.IsDone() && inside.Value() < 1e-6 ? d : -d;
          });
        }
        s.measure = numberText(std::abs(s.value), doc_.state().units) + (s.value < 0 ? " outside" : " inside");
        if ((down || dragEnd) && std::abs(s.value) > 1e-6) {
          const ObjectId face = s.face;
          const double d = s.value;
          ppCancel();
          ppOffset(face, d);
        }
      }
      return true;
    }
    case PpTool::FollowMe: {
      if (!down) return true;
      if (s.path == kNoObject) {
        for (ObjectId id : doc_.selection())
          if (const auto o = doc_.get(id); o && o->kind() == GeomKind::Curve) s.path = id;
        // A face picked beforehand (double-click), or clicked with Alt, is gone round.
        for (ObjectId r : subSel_)
          if (s.path == kNoObject && isFaceRef(r)) s.path = r;
        if (s.path != kNoObject && h.face != kNoObject && h.face != s.path) {
          const ObjectId face = h.face, path = s.path;
          if (isFaceRef(path)) ppTry([&] { pp::followMeRound(doc_, face, path); });
          else ppTry([&] { pp::followMe(doc_, face, path); });
          ppCancel();
          subSel_.clear();
          doc_.clearSelection();
        } else if (io.KeyAlt && h.face != kNoObject) {
          s.path = h.face;
          print("Now click the shape to take round that face");
        } else if (const auto hit = under(render::PickFirst::Edges); hit && doc_.get(hit.id) && doc_.get(hit.id)->kind() == GeomKind::Curve) {
          s.path = hit.id;
          doc_.selectOnly({hit.id});
          print("Now click the face to sweep along it");
        } else {
          print("Click the line to follow first");
        }
      } else if (h.face != kNoObject) {
        const ObjectId face = h.face, path = s.path;
        if (isFaceRef(path)) ppTry([&] { pp::followMeRound(doc_, face, path); });
        else ppTry([&] { pp::followMe(doc_, face, path); });
        ppCancel();
        subSel_.clear();
        doc_.clearSelection();
      }
      return true;
    }
    case PpTool::Move: {
      if (s.points.empty()) {
        // With nothing selected, a face, edge or corner of a shape is moved and what joins it follows,
        // as in SketchUp. Blocks, lines, meshes and lone faces move whole.
        ObjectId part = kNoObject;
        if (h.valid && doc_.selection().empty() && subSel_.empty() && !s.copy) part = ppPartAt(h, under(render::PickFirst::Edges));
        const bool picked = doc_.selection().empty() && !subSel_.empty();  // parts chosen beforehand
        s.hoverPart = part;
        if (!down || !h.valid) return true;
        s.hoverPart = kNoObject;
        if (part != kNoObject || picked) {
          if (part != kNoObject) subSel_ = {part};
          s.onParts = true;
          s.ids.clear(), s.ghost.clear();
          s.points = {h.point}, s.retype = {};
        } else if (takeSelection()) {
          s.points = {h.point}, s.retype = {};
        }
      } else if (h.valid) {
        const Vec3 d = h.point - s.points[0];
        s.value = d.length();
        s.measure = numberText(s.value, doc_.state().units) + (s.copy ? "  (copy)" : "");
        if ((down || dragEnd) && s.value > 1e-6) {
          if (s.onParts && s.copy) {
            const std::vector<ObjectId> parts = subSel_;
            ppCancel();
            s.copy = false;
            ppCopyParts(parts, d);
          } else if (s.onParts) {
            ppStretch(d);
          } else {
            const auto ids = s.ids;
            const bool copy = s.copy;
            ppCancel();
            s.copy = false;
            ppMove(ids, d, copy);
          }
        }
      }
      return true;
    }
    case PpTool::Rotate: {
      if (!h.valid) return true;
      if (s.points.empty()) {
        if (down && takeSelection()) {
          Vec3 n = h.facePlane ? h.facePlane->normal() : v.cam.cplane().normal();
          if (s.axisLock) n = axisDir(s.axisLock);
          s.plane = levelPlane(h.point, n);
          s.points = {h.point};
          s.retype = {};
        }
      } else if (const auto p = meet(ray, *s.plane)) {
        const Vec3 at = h.kind.empty() || h.kind == "On face" ? *p : h.point - s.plane->normal() * (h.point - s.points[0]).dot(s.plane->normal());
        if (s.points.size() == 1) {
          if (down && (at - s.points[0]).length() > 1e-6) s.points.push_back(at);
        } else {
          const Vec3 a = s.points[1] - s.points[0], b = at - s.points[0];
          s.value = std::atan2(a.cross(b).dot(s.plane->normal()), a.dot(b)) * 180 / kPiP;
          const double step = 15;  // near a round angle it takes it
          if (std::abs(s.value - std::round(s.value / step) * step) < 2) s.value = std::round(s.value / step) * step;
          char t[64];
          std::snprintf(t, sizeof t, "%.1f deg%s", s.value, s.copy ? "  (copy)" : "");
          s.measure = t;
          if (down && std::abs(s.value) > 1e-6) {
            const auto ids = s.ids;
            const Plane pl = *s.plane;
            const double deg = s.value;
            const bool copy = s.copy;
            ppCancel();
            s.copy = false;
            ppRotate(ids, pl, deg, copy);
          }
        }
      }
      return true;
    }
    case PpTool::Scale: {
      if (s.stretching) {
        const Vec3 anchor = anchorOf(s.boxMin, s.boxMax, s.grip, s.centre), pull = gripAt(s.boxMin, s.boxMax, s.grip) - anchor;
        const auto t = onAxis(ray, anchor, pull.normalized());
        const double f = t ? std::max(0.001, *t / pull.length()) : 1;
        // A corner keeps the shape's proportions, an edge or a face stretches; Shift swaps the two.
        bool corner = true;
        for (int i = 0; i < 3; ++i) corner = corner && (s.grip[i] || s.flat[i]);
        const bool even = corner != io.KeyShift;
        s.factors = {even || s.grip[0] ? f : 1, even || s.grip[1] ? f : 1, even || s.grip[2] ? f : 1};
        char b[96];
        if (even) std::snprintf(b, sizeof b, "x %.4g", f);
        else std::snprintf(b, sizeof b, "x %.4g, %.4g, %.4g", s.factors.x, s.factors.y, s.factors.z);
        s.measure = b;
        if (down || dragEnd) {
          const auto ids = s.ids;
          const Vec3 by = s.factors;
          const int axes[3] = {even ? 1 : s.grip[0], even ? 1 : s.grip[1], even ? 1 : s.grip[2]};
          ppCancel();
          ppStretchScale(ids, anchor, by, axes);
        }
        return true;
      }
      // A grip of the box round what is selected.
      if (s.points.empty() && down && !doc_.selection().empty()) {
        BBox box;
        for (ObjectId id : doc_.selection())
          if (const auto o = doc_.get(id)) box.add(measure::box(*o));
        if (box.valid()) {
          const bool flat[3] = {box.max.x - box.min.x < 1e-6, box.max.y - box.min.y < 1e-6, box.max.z - box.min.z < 1e-6};
          double nearest = 11 * uiPx() * 11 * uiPx();
          std::optional<std::array<int, 3>> taken;
          for (const auto& g : gripsOf(flat)) {
            double x, y;
            if (!v.cam.project(gripAt(box.min, box.max, g.data()), pw, ph, x, y)) continue;
            const double d = (x - mx) * (x - mx) + (y - my) * (y - my);
            if (d < nearest) nearest = d, taken = g;
          }
          if (taken && takeSelection()) {
            s.stretching = true, s.boxMin = box.min, s.boxMax = box.max, s.factors = {1, 1, 1}, s.retype = {};
            for (int i = 0; i < 3; ++i) s.grip[i] = (*taken)[i], s.flat[i] = flat[i];
            return true;
          }
        }
      }
      // With nothing selected the first click takes a shape, and its grips show.
      if (s.points.empty() && doc_.selection().empty()) {
        if (down) takeSelection();
        return true;
      }
      if (!h.valid) return true;
      if (s.points.empty()) {
        if (down && takeSelection()) {
          s.points = {h.point}, s.retype = {};
          if (s.centre) {  // about the middle: the point clicked is the one dragged
            BBox box;
            for (auto& line : s.ghost)
              for (auto& p : line) box.add(p);
            if (const Vec3 c = (box.min + box.max) * 0.5; box.valid() && (h.point - c).length() > 1e-6) s.points = {c, h.point};
          }
        }
      } else if (s.points.size() == 1) {
        if (down && (h.point - s.points[0]).length() > 1e-6) s.points.push_back(h.point);
        s.measure = "Click a point to drag";
      } else {
        const Vec3 ref = s.points[1] - s.points[0];
        const auto t = onAxis(ray, s.points[0], ref.normalized());
        s.value = t ? std::max(0.001, *t / ref.length()) : 1;
        char b[48];
        std::snprintf(b, sizeof b, "x %.4g", s.value);
        s.measure = b;
        if (down) {
          const auto ids = s.ids;
          const Vec3 base = s.points[0];
          const double f = s.value;
          ppCancel();
          ppScale(ids, base, f);
        }
      }
      return true;
    }
    case PpTool::Tape: {
      if (!h.valid) return true;
      if (down) {
        if (s.points.empty()) {
          s.points = {h.point};
          s.path = h.edge;  // the edge it started on
          s.value = 0;
          if (h.edge != kNoObject) s.shiftLock.reset(), s.plane = levelPlane(h.point, h.edgeDir);
        } else {
          if (s.path != kNoObject && !s.measureOnly) {
            ppTry([&] {
              const TopoDS_Edge e = TopoDS::Edge(shapeOfRef(doc_, s.path));
              BRepAdaptor_Curve c(e);
              const auto d = c.Line().Direction();
              ppGuide(h.point, {d.X(), d.Y(), d.Z()});
            });
          }
          print("Distance " + numberText((h.point - s.points[0]).length(), doc_.state().units));
          s.measure = numberText((h.point - s.points[0]).length(), doc_.state().units);
          s.points.clear(), s.plane.reset(), s.path = kNoObject;
        }
      }
      if (!s.points.empty()) s.measure = numberText((h.point - s.points[0]).length(), doc_.state().units);
      return true;
    }
    case PpTool::Protractor: {
      if (!h.valid) return true;
      if (down) {
        if (s.points.empty()) {
          s.plane = levelPlane(h.point, h.facePlane ? h.facePlane->normal() : v.cam.cplane().normal());
          s.points = {h.point};
        } else if (s.points.size() == 1) {
          s.points.push_back(h.point);
        } else {
          const double r = s.value * kPiP / 180;
          const Vec3 a = (s.points[1] - s.points[0]).normalized(), n = s.plane->normal();
          ppGuide(s.points[0], a * std::cos(r) + n.cross(a) * std::sin(r));
          s.points.clear(), s.plane.reset();
        }
      }
      if (s.points.size() == 2 && s.plane) {
        const Vec3 a = s.points[1] - s.points[0], b = h.point - s.points[0];
        s.value = std::atan2(a.cross(b).dot(s.plane->normal()), a.dot(b)) * 180 / kPiP;
        char t[48];
        std::snprintf(t, sizeof t, "%.1f deg", s.value);
        s.measure = t;
      }
      return true;
    }
  }
  return true;
}

void App::ppOrbit(ViewPanel& v, float dx, float dy, float scale, std::uint32_t ph) {
  if (v.cam.kind != render::ViewKind::Perspective) {
    // A flat view that is turned becomes a free parallel view.
    const Vec3 f = v.cam.forward();
    const double oh = v.cam.orthoHeight;
    v.cam.setView(render::ViewKind::Perspective);
    v.cam.parallel = true;
    v.cam.orthoHeight = oh;
    v.cam.yawDeg = std::abs(f.z) > 0.99 ? -90 : std::atan2(-f.y, -f.x) * 180 / kPiP;
    v.cam.pitchDeg = std::clamp(std::asin(std::clamp(-f.z, -1.0, 1.0)) * 180 / kPiP, -89.5, 89.5);
  }
  (void)scale, (void)ph;
  orbitView(v, dx, dy);
}

// ---- typing --------------------------------------------------------------------------------

// Enter (or a right click): the typed value is used, or the line being drawn ends.
void App::ppEnter() {
  PushPullState& s = ppState();
  const std::string text = s.typed;
  s.typed.clear();
  if (text.empty()) {
    if (!s.points.empty() || s.face != kNoObject) ppCancel();
    return;
  }
  // Sides of a polygon or circle: "8s".
  if (text.size() > 1 && (text.back() == 's' || text.back() == 'S')) {
    const int n = std::atoi(text.c_str());
    if (n >= 3 && n <= 200) {
      s.sides = n;
      print("Sides: " + std::to_string(n));
      return;
    }
  }
  const PpTool tool = s.tool;
  double len = 0;
  auto number = [&](double& d) {
    std::istringstream in(text);
    return bool(in >> d);
  };
  if (tool == PpTool::Line && !s.points.empty() && ppLength(text, len)) {
    const Vec3 a = s.points.back();
    Vec3 dir = s.hover.valid ? s.hover.point - a : Vec3{1, 0, 0};
    if (dir.length() > 1e-9) ppLineTo(a + dir.normalized() * len);
    return;
  }
  if ((tool == PpTool::Rectangle || tool == PpTool::Circle || tool == PpTool::Polygon) && !s.points.empty() && s.plane) {
    const Vec3 a = s.points[0], to = s.hover.valid ? s.hover.point - a : Vec3{1, 1, 0};
    const Plane pl = *s.plane;
    if (tool == PpTool::Rectangle) {
      const auto comma = text.find_first_of(",;");
      double w, h;
      if (comma != std::string::npos && ppLength(text.substr(0, comma), w) && ppLength(text.substr(comma + 1), h))
        ppShape(a + (pl.xAxis * (to.dot(pl.xAxis) < 0 ? -w : w) + pl.yAxis * (to.dot(pl.yAxis) < 0 ? -h : h)) * (s.centre ? 0.5 : 1));
      else
        print("Type width,height");
    } else if (ppLength(text, len)) {
      Vec3 dir = to - pl.normal() * to.dot(pl.normal());
      if (dir.length() < 1e-9) dir = pl.xAxis;
      ppShape(a + dir.normalized() * len);
    }
    return;
  }
  if (tool == PpTool::Arc && s.points.size() == 2 && ppLength(text, len)) {
    const Vec3 a = s.points[0], b = s.points[1], mid = (a + b) * 0.5, chord = (b - a).normalized();
    Vec3 side = s.hover.valid ? s.hover.point - mid : (s.plane ? s.plane->normal().cross(chord) : Vec3{0, 0, 1}.cross(chord));
    side = side - chord * side.dot(chord);
    if (side.length() < 1e-9) side = Vec3{0, 0, 1}.cross(chord);
    ppDraw(pp::arcEdges(a, b, mid + side.normalized() * len), s.plane);
    s.points.clear(), s.plane.reset();
    return;
  }
  if (tool == PpTool::PushPull && s.face != kNoObject && ppLength(text, len)) {
    const ObjectId face = s.face;
    const double d = s.value < 0 ? -len : len;
    const bool keep = s.keep;
    ppCancel();
    ppPushPull(face, d, keep);
    return;
  }
  if (tool == PpTool::Offset && s.face != kNoObject && ppLength(text, len)) {
    const ObjectId face = s.face;
    const double d = s.value < 0 ? -len : len;
    ppCancel();
    ppOffset(face, d);
    return;
  }
  if (tool == PpTool::Move && !s.points.empty() && ppLength(text, len)) {
    const Vec3 d = s.hover.valid ? s.hover.point - s.points[0] : Vec3{1, 0, 0};
    if (s.onParts && s.copy) {
      const std::vector<ObjectId> parts = subSel_;
      ppCancel();
      s.copy = false;
      if (d.length() > 1e-9) ppCopyParts(parts, d.normalized() * len);
      return;
    }
    if (s.onParts) {
      if (d.length() > 1e-9) ppStretch(d.normalized() * len);
      return;
    }
    const auto ids = s.ids;
    const bool copy = s.copy;
    ppCancel();
    s.copy = false;
    if (d.length() > 1e-9) ppMove(ids, d.normalized() * len, copy);
    return;
  }
  double value = 0;
  if (tool == PpTool::Rotate && !s.points.empty() && s.plane && number(value)) {
    const auto ids = s.ids;
    const Plane pl = *s.plane;
    const bool copy = s.copy;
    const double d = s.value < 0 ? -value : value;
    ppCancel();
    s.copy = false;
    ppRotate(ids, pl, d, copy);
    return;
  }
  if (tool == PpTool::Scale && s.stretching) {
    bool corner = true;
    for (int i = 0; i < 3; ++i) corner = corner && (s.grip[i] || s.flat[i]);
    const int axes[3] = {corner ? 1 : s.grip[0], corner ? 1 : s.grip[1], corner ? 1 : s.grip[2]};
    const auto by = typedFactors(text, axes);
    if (!by) return;
    const auto ids = s.ids;
    const Vec3 anchor = anchorOf(s.boxMin, s.boxMax, s.grip, s.centre);
    ppCancel();
    ppStretchScale(ids, anchor, *by, axes);
    return;
  }
  if (tool == PpTool::Scale && !s.points.empty() && number(value) && value > 0) {
    const auto ids = s.ids;
    const Vec3 base = s.points[0];
    ppCancel();
    ppScale(ids, base, value);
    return;
  }
  // Nothing under way: the value changes the step just made.
  if (s.retype && s.retypeAt == doc_.contentCounter()) {
    const auto again = s.retype;
    if (again(text)) return;
  }
  print("That value does not fit here: " + text);
}

void App::ppKeys(bool cmdFree) {
  if (!pushPulling() || session_.status() == CommandSession::Status::Collecting) return;
  PushPullState& s = *pp_;
  ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) || !cmdFree) return;
  // Ctrl switches as it goes down, so that it may be tapped or held through the click. When it turns
  // out to be part of a shortcut (Ctrl+Z), the switch goes back.
  if (ImGui::IsKeyPressed(ImGuiKey_LeftCtrl, false) || ImGui::IsKeyPressed(ImGuiKey_RightCtrl, false)) ppSwitch(), s.switched = true;
  else if (!io.KeyCtrl && !ImGui::IsKeyDown(ImGuiKey_LeftCtrl) && !ImGui::IsKeyDown(ImGuiKey_RightCtrl)) s.switched = false;
  // Shift holds the direction from the last point while it is down.
  if (ImGui::IsKeyPressed(ImGuiKey_LeftShift, false) || ImGui::IsKeyPressed(ImGuiKey_RightShift, false)) {
    if (!s.points.empty() && s.hover.valid && (s.hover.point - s.points.back()).length() > 1e-9) s.shiftLock = (s.hover.point - s.points.back()).normalized();
  }
  if (!io.KeyShift) s.shiftLock.reset();
  if (io.KeyCtrl || io.KeyAlt) return;
  for (const auto& [key, axis] : {std::pair{ImGuiKey_RightArrow, 1}, std::pair{ImGuiKey_LeftArrow, 2}, std::pair{ImGuiKey_UpArrow, 3}, std::pair{ImGuiKey_DownArrow, 0}})
    if (ImGui::IsKeyPressed(key, false)) s.axisLock = s.axisLock == axis ? 0 : axis;
  if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !s.typed.empty()) s.typed.pop_back();
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (!s.typed.empty()) s.typed.clear();
    else if (!s.points.empty() || s.face != kNoObject || s.path != kNoObject || s.stretching) ppCancel();
    else if (s.tool != PpTool::Select) ppTool(PpTool::Select);
    else doc_.clearSelection();
    s.axisLock = 0;
  }
  // Letters start tools; figures, and what follows them, go to the value box.
  for (ImWchar wc : io.InputQueueCharacters) {
    if (wc >= 128) continue;
    const char c = char(wc);
    const bool digit = std::isdigit((unsigned char)c) || c == '.' || c == '-' || c == '\'' || c == '"';
    const bool follows = !s.typed.empty() && std::string("0123456789.,;-/*'\" xsmcfintXSMCFINT").find(c) != std::string::npos;
    const bool starts = digit || ((c == '/' || c == '*' || c == 'x') && s.retype);
    if (follows || starts) {
      s.typed += c;
      continue;
    }
    if (c == 'Z') {
      startCommand("Zoom Extents");
      continue;
    }
    if (c == ' ') {
      ppTool(PpTool::Select);
      continue;
    }
    const char up = char(std::toupper((unsigned char)c));
    for (auto& t : kTools)
      if (t.key[0] == up && t.key[1] == 0) {
        ppTool(t.tool);
        break;
      }
  }
  io.InputQueueCharacters.resize(0);
}

// ---- drawing over the view -------------------------------------------------------------------

void App::ppOverlay(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) {
  if (!pushPulling() || !modelView(index) || session_.status() == CommandSession::Status::Collecting) return;
  PushPullState& s = *pp_;
  const float u = uiPx();
  auto at = [&](const Vec3& p, ImVec2& out) {
    double x, y;
    if (!v.cam.project(p, pw, ph, x, y)) return false;
    out = {p0.x + float(x) / scale, p0.y + float(y) / scale};
    return true;
  };
  auto line = [&](const Vec3& a, const Vec3& b, ImU32 c, float w = 1.6f) {
    ImVec2 x, y;
    if (at(a, x) && at(b, y)) dl->AddLine(x, y, c, w * u);
  };
  auto poly = [&](const std::vector<Vec3>& pts, ImU32 c, float w = 1.6f) {
    for (std::size_t i = 1; i < pts.size(); ++i) line(pts[i - 1], pts[i], c, w);
  };
  auto shapeLines = [&](const TopoDS_Shape& shape, ImU32 c, float w, const Vec3& by = {}) {
    std::vector<std::vector<Vec3>> all;
    linesOf(shape, all, 600);
    for (auto& l : all) {
      for (auto& p : l) p = p + by;
      poly(l, c, w);
    }
  };
  dl->PushClipRect(p0, {p0.x + float(pw) / scale, p0.y + float(ph) / scale}, true);
  const bool here = s.view == index;
  const PpInference& h = s.hover;
  auto faceShape = [&](ObjectId ref) {
    TopoDS_Shape shape;
    try {
      if (doc_.get(refObject(ref))) shape = shapeOfRef(doc_, ref);
    } catch (const std::exception&) {
    }
    return shape;
  };
  // The face the tool would work on.
  if ((s.tool == PpTool::PushPull || s.tool == PpTool::Offset || s.tool == PpTool::Paint || s.tool == PpTool::FollowMe) && s.face == kNoObject && h.face != kNoObject && here)
    if (const TopoDS_Shape f = faceShape(h.face); !f.IsNull()) shapeLines(f, kPick, 3);
  if (s.face != kNoObject && s.faceAt) {
    const TopoDS_Shape f = faceShape(s.face);
    if (!f.IsNull()) {
      shapeLines(f, kPick, 2);
      if (s.tool == PpTool::PushPull && std::abs(s.value) > 1e-9) {
        const Vec3 by = s.faceAt->normal() * s.value;
        shapeLines(f, kDraft, 2, by);
        std::vector<std::vector<Vec3>> all;
        linesOf(f, all, 200);
        for (auto& l : all)
          if (!l.empty()) line(l.front(), l.front() + by, kDraft, 1.2f);
      }
      if (s.tool == PpTool::Offset && std::abs(s.value) > 1e-6) {
        // The new border as it would be drawn.
        try {
          BRepOffsetAPI_MakeOffset make;
          make.Init(GeomAbs_Intersection);
          make.AddWire(BRepTools::OuterWire(TopoDS::Face(f)));
          make.Perform(-s.value);
          if (make.IsDone()) shapeLines(make.Shape(), kDraft, 2);
        } catch (const std::exception&) {
        }
      }
    }
  }
  // The face Follow Me goes round.
  if (s.tool == PpTool::FollowMe && s.path != kNoObject && isFaceRef(s.path) && here) {
    try {
      shapeLines(shapeOfRef(doc_, s.path), kPick, 3);
    } catch (const std::exception&) {
    }
  }
  // What Move would take: the face's border, the edge, or the corner.
  if (s.tool == PpTool::Move && s.points.empty() && s.hoverPart != kNoObject && here) {
    try {
      const TopoDS_Shape part = shapeOfRef(doc_, s.hoverPart);
      ImVec2 q;
      if (part.ShapeType() != TopAbs_VERTEX) shapeLines(part, kPick, 3);
      else if (const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(part)); at({p.X(), p.Y(), p.Z()}, q))
        dl->AddCircleFilled(q, 6 * u, kPick);
    } catch (const std::exception&) {
    }
  }
  // Scale: the box round the selection, its grips, and what a drag would make of it.
  if (s.tool == PpTool::Scale && s.points.empty()) {
    Vec3 lo = s.boxMin, hi = s.boxMax;
    bool flat[3] = {s.flat[0], s.flat[1], s.flat[2]};
    bool shown = s.stretching;
    if (!shown && !doc_.selection().empty()) {
      BBox box;
      for (ObjectId id : doc_.selection())
        if (const auto o = doc_.get(id)) box.add(measure::box(*o));
      if (box.valid()) {
        shown = true, lo = box.min, hi = box.max;
        flat[0] = hi.x - lo.x < 1e-6, flat[1] = hi.y - lo.y < 1e-6, flat[2] = hi.z - lo.z < 1e-6;
      }
    }
    if (shown) {
      for (int axis = 0; axis < 3; ++axis)
        for (int a = -1; a <= 1; a += 2)
          for (int b = -1; b <= 1; b += 2) {
            int from[3], to[3];
            from[axis] = -1, to[axis] = 1;
            from[(axis + 1) % 3] = to[(axis + 1) % 3] = a, from[(axis + 2) % 3] = to[(axis + 2) % 3] = b;
            line(gripAt(lo, hi, from), gripAt(lo, hi, to), IM_COL32(240, 170, 30, 190), 1);
          }
      if (s.stretching) {
        const Vec3 anchor = anchorOf(lo, hi, s.grip, s.centre);
        for (auto l : s.ghost) {
          for (auto& p : l)
            p = anchor + Vec3{(p.x - anchor.x) * s.factors.x, (p.y - anchor.y) * s.factors.y, (p.z - anchor.z) * s.factors.z};
          poly(l, kPick, 1.2f);
        }
        ImVec2 q;
        if (at(anchor, q)) dl->AddCircleFilled(q, 5 * u, IM_COL32(220, 50, 40, 255));
      }
      for (const auto& g : gripsOf(flat)) {
        if (s.stretching && !(g[0] == s.grip[0] && g[1] == s.grip[1] && g[2] == s.grip[2])) continue;
        ImVec2 q;
        if (!at(gripAt(lo, hi, g.data()), q)) continue;
        const bool under = s.stretching || (here && ImGui::IsMouseHoveringRect({q.x - 9 * u, q.y - 9 * u}, {q.x + 9 * u, q.y + 9 * u}));
        dl->AddRectFilled({q.x - 4 * u, q.y - 4 * u}, {q.x + 4 * u, q.y + 4 * u}, under ? IM_COL32(220, 50, 40, 255) : IM_COL32(60, 190, 90, 255));
        dl->AddRect({q.x - 4 * u, q.y - 4 * u}, {q.x + 4 * u, q.y + 4 * u}, IM_COL32(20, 90, 40, 255));
      }
    }
  }
  // What is being drawn.
  if (!s.points.empty() && h.valid && here) {
    const Vec3 a = s.points.back();
    if (s.tool == PpTool::Line || s.tool == PpTool::Tape || (s.tool == PpTool::Move)) line(a, h.point, h.axis ? axisColour(h.axis) : kDraft, h.axis || s.shiftLock ? 2.4f : 1.6f);
    if (s.plane && (s.tool == PpTool::Rectangle || s.tool == PpTool::Circle || s.tool == PpTool::Polygon)) {
      const Plane pl = *s.plane;
      const Vec3 d = h.point - s.points[0], flat = d - pl.normal() * d.dot(pl.normal());
      std::vector<TopoDS_Edge> edges;
      if (s.tool == PpTool::Rectangle) edges = pp::rectangleEdges(pl, s.centre ? s.points[0] - flat : s.points[0], s.points[0] + flat);
      else if (s.tool == PpTool::Circle) edges = pp::circleEdges(s.points[0], pl.normal(), flat.length());
      else edges = pp::polygonEdges(s.points[0], pl.normal(), s.points[0] + flat, s.sides);
      for (auto& e : edges) poly(polyline(e), kDraft);
    }
    if (s.tool == PpTool::Arc) {
      if (s.points.size() == 1) line(s.points[0], h.point, kDraft);
      else
        for (auto& e : pp::arcEdges(s.points[0], s.points[1], h.point)) poly(polyline(e), kDraft);
    }
    if (s.tool == PpTool::Move && s.onParts) {
      std::vector<render::OverlayLine> lines;
      const Vec3 by = h.point - s.points[0];
      partsMoved(lines, [by](const Vec3& p) { return p + by; }, Color{0, 110, 230});
      for (auto& l : lines) line(l.a, l.b, kPick, 1.4f);
    } else if (s.tool == PpTool::Move)
      for (auto l : s.ghost) {
        for (auto& p : l) p = p + (h.point - s.points[0]);
        poly(l, kPick, 1.2f);
      }
    if (s.tool == PpTool::Rotate && s.plane) {
      line(s.points[0], s.points.size() > 1 ? s.points[1] : h.point, kDraft);
      if (s.points.size() > 1) {
        line(s.points[0], h.point, kDraft);
        const double r = s.value * kPiP / 180;
        const Vec3 n = s.plane->normal();
        for (auto l : s.ghost) {
          for (auto& p : l) {
            const Vec3 d = p - s.points[0];
            p = s.points[0] + d * std::cos(r) + n.cross(d) * std::sin(r) + n * (n.dot(d) * (1 - std::cos(r)));
          }
          poly(l, kPick, 1.2f);
        }
      }
    }
    if (s.tool == PpTool::Scale && s.points.size() > 1) {
      line(s.points[0], s.points[1], kDraft, 1);
      for (auto l : s.ghost) {
        for (auto& p : l) p = s.points[0] + (p - s.points[0]) * s.value;
        poly(l, kPick, 1.2f);
      }
    }
    if (s.tool == PpTool::Protractor) {
      line(s.points[0], s.points.size() > 1 ? s.points[1] : h.point, kDraft);
      if (s.points.size() > 1) line(s.points[0], h.point, kDraft);
    }
  }
  // The held point and what holds it.
  const bool pointing = here && h.valid && s.tool != PpTool::Select && s.tool != PpTool::Orbit && s.tool != PpTool::Pan && s.tool != PpTool::Zoom &&
                        s.tool != PpTool::Eraser && s.tool != PpTool::Paint && s.tool != PpTool::PushPull && s.tool != PpTool::Offset;
  if (pointing) {
    ImVec2 q;
    if (at(h.point, q)) {
      if (!h.kind.empty()) {
        dl->AddCircleFilled(q, 4.5f * u, h.colour);
        dl->AddCircle(q, 4.5f * u, IM_COL32(255, 255, 255, 220), 0, 1.2f * u);
      }
    }
  }
  // The label and the value beside the mouse.
  if (here && ImGui::IsMouseHoveringRect(p0, {p0.x + float(pw) / scale, p0.y + float(ph) / scale})) {
    std::string text = pointing ? h.kind : "";
    const char* mode = (s.tool == PpTool::Move || s.tool == PpTool::Rotate) && s.copy ? "+ copy"
                       : s.tool == PpTool::PushPull && s.keep                        ? "+ new face"
                       : (s.tool == PpTool::Rectangle || s.tool == PpTool::Scale) && s.centre ? "from centre"
                       : s.tool == PpTool::Tape && s.measureOnly                      ? "measure only"
                       : s.tool == PpTool::Eraser && ImGui::GetIO().KeyCtrl           ? "soften"
                       : s.tool == PpTool::Eraser && ImGui::GetIO().KeyShift          ? "hide"
                                                                                      : "";
    if (*mode) text = mode + (text.empty() ? std::string() : "   " + text);
    const std::string value = s.typed.empty() ? (!s.points.empty() || s.face != kNoObject || s.stretching ? s.measure : "") : s.typed + "_";
    if (!value.empty()) text += (text.empty() ? "" : "   ") + value;
    if (!text.empty()) {
      const ImVec2 m = ImGui::GetIO().MousePos, size = ImGui::CalcTextSize(text.c_str()), o{m.x + 16 * u, m.y + 18 * u};
      dl->AddRectFilled({o.x - 5 * u, o.y - 3 * u}, {o.x + size.x + 5 * u, o.y + size.y + 3 * u}, IM_COL32(255, 255, 248, 235), 4 * u);
      dl->AddText(o, kInk, text.c_str());
    }
  }
  dl->PopClipRect();
}

// ---- the panel on the left -------------------------------------------------------------------

void App::ppPanel(const ImVec2& pos, const ImVec2& size) {
  PushPullState& s = ppState();
  const float u = uiPx(), row = 26 * u;
  ImGui::SetCursorScreenPos({pos.x + 2 * u, pos.y});
  ImGui::BeginChild("##pushpull", {size.x - 4 * u, size.y - 4 * u});
  const float width = ImGui::GetContentRegionAvail().x;
  const bool names = width > 92 * u;
  const int columns = names ? 1 : std::max(1, int(width / (row + 4 * u)));
  int column = 0;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto button = [&](const char* name, const char* key, const char* icon, const char* tip, bool on) {
    if (column) ImGui::SameLine(0, 2 * u);
    ImGui::PushID(name);
    const ImVec2 p = ImGui::GetCursorScreenPos(), sz{names ? width : row + 2 * u, row};
    const bool hit = ImGui::InvisibleButton("b", sz);
    const bool hot = ImGui::IsItemHovered();
    if (on || hot) dl->AddRectFilled(p, {p.x + sz.x, p.y + sz.y}, ImGui::GetColorU32(on ? ImGuiCol_Header : ImGuiCol_ButtonHovered), 4 * u);
    drawIcon3d(dl, icon, {p.x + 3 * u, p.y + 2 * u}, row - 4 * u, ImGui::GetColorU32(ImGuiCol_Text), iconAccent());
    if (names) dl->AddText({p.x + row + 4 * u, p.y + (row - ImGui::GetFontSize()) / 2}, ImGui::GetColorU32(ImGuiCol_Text), name);
    if (hot) ImGui::SetTooltip("%s%s%s%s%s", name, *key ? "  (" : "", key, *key ? ")" : "", tip && *tip ? (std::string("\n") + tip).c_str() : "");
    ImGui::PopID();
    column = (column + 1) % columns;
    return hit;
  };
  auto gap = [&] {
    column = 0;
    ImGui::Separator();
  };
  for (auto& t : kTools) {
    if (t.tool == PpTool::Line || t.tool == PpTool::PushPull || t.tool == PpTool::Move || t.tool == PpTool::Tape || t.tool == PpTool::Orbit) gap();
    if (button(t.name, t.key, t.icon, t.hint, s.tool == t.tool)) ppTool(t.tool);
  }
  gap();
  for (auto& a : kActions)
    if (button(a.name, a.key, a.icon, nullptr, false)) {
      ppCancel();
      runCommandLine(a.command);
    }
  if (s.tool == PpTool::Paint) {
    gap();
    const float sw = 20 * u;
    float x = 0;
    for (int i = 0; i < int(std::size(kSwatches)); ++i) {
      const Color c = kSwatches[i].colour;
      if (x > 0 && x + sw <= width) ImGui::SameLine(0, 3 * u);
      else x = 0;
      ImGui::PushID(i);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("sw", {sw, sw})) s.paint = i;
      dl->AddRectFilled(p, {p.x + sw, p.y + sw}, IM_COL32(c.r, c.g, c.b, 255), 3 * u);
      if (s.paint == i) dl->AddRect(p, {p.x + sw, p.y + sw}, kPick, 3 * u, 0, 2.5f * u);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kSwatches[i].name);
      ImGui::PopID();
      x += sw + 3 * u;
    }
  }
  gap();
  ImGui::TextDisabled(s.tool == PpTool::Rectangle ? "Width , height" : s.tool == PpTool::Rotate || s.tool == PpTool::Protractor ? "Angle" : "Length");
  ImGui::TextWrapped("%s", (s.typed.empty() ? s.measure : s.typed + "_").c_str());
  ImGui::EndChild();
}

}  // namespace ak::app
