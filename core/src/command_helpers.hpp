// Small helpers shared by the files that register commands (internal to akriti_core).
#pragma once
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/layouts.hpp>
#include <akriti/naming.hpp>
#include <akriti/subd.hpp>

#include "curve_chain.hpp"
#include "occt_util.hpp"

#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <cmath>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace ak {
// The curve with pieces that are really straight or circular made true lines and arcs, and neighbours joined.
// The piece of a curve from one place on it to another.
TopoDS_Shape curvePiece(const TopoDS_Shape& curve, const Vec3& from, const Vec3& to);
TopoDS_Shape simplifiedCurve(const TopoDS_Shape& shape, double tolerance, int* lines = nullptr, int* arcs = nullptr, int* joined = nullptr);
}

namespace ak::cmdutil {

constexpr double kPi = 3.14159265358979323846;

// A flat face of an open polysurface pushed by a vector, walls following round its border
// (solid_edit_commands.cpp; PushPull and the Push Pull mode).
TopoDS_Shape pushedOpenFace(const TopoDS_Shape& shape, const TopoDS_Face& face, const Vec3& by, double tol);

inline bool isCurve(const Object& o) { return o.kind() == GeomKind::Curve; }
inline bool hasFaces(const Object& o) {
  auto k = o.kind();
  return k == GeomKind::Surface || k == GeomKind::PolySurface || k == GeomKind::Solid;
}
inline bool notMesh(const Object& o) { auto k = o.kind(); return k != GeomKind::Empty && k != GeomKind::Mesh && k != GeomKind::Block; }
inline bool cuttable(const Object& o) { return hasFaces(o) || o.kind() == GeomKind::Mesh; }
inline bool isSolid(const Object& o) { return o.kind() == GeomKind::Solid; }
inline bool notEmpty(const Object& o) { return o.kind() != GeomKind::Empty; }

inline InputSpec pt(const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = InputKind::Point;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
inline InputSpec pts(const std::string& prompt, int minCount) {
  InputSpec s = pt(prompt);
  s.repeat = true;
  s.minCount = minCount;
  return s;
}
// Straight segments point after point, with Close and Undo at the prompt and a picture of what is drawn.
inline void polylineFlow(CommandDef& d, const char* prompt) {
  d.inputs = {pts(prompt, 2)};
  d.next = [prompt](const Answers& a) -> std::optional<InputSpec> {
    if (a.has("pts")) return std::nullopt;
    const std::vector<Vec3> p = a.has("pending") ? a.points("pending") : std::vector<Vec3>{};
    if (p.size() >= 3 && a.on("Close")) return std::nullopt;   // Close ends the command
    InputSpec s = pts(prompt, 2);
    s.key = "pts";
    if (p.size() >= 3) s.options.push_back(OptionSpec::action("Close"));
    if (!p.empty()) s.options.push_back(OptionSpec::action("Undo"));
    return s;
  };
  d.trailingToggle = "Closed";   // as scripts type it: Polyline 0,0 9,0 9,9 enter Yes
  d.preview = [](CommandContext& c, CommandPreview& out) {
    const std::vector<Vec3> p = c.a().points("pts");
    for (std::size_t i = 1; i < p.size(); ++i) out.lines.push_back({p[i - 1], p[i]});
  };
}
// A number that is no length of the model (a size on paper, a ratio): taken as typed.
inline InputSpec paper(InputSpec s) {
  s.asTyped = true;
  return s;
}

// The default is a real size written in mm: a file in another unit is offered the same size.
inline InputSpec sized(InputSpec s) {
  s.lengthDefault = true;
  return s;
}

inline InputSpec num(const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = InputKind::Number;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
// From what is looked at towards the eye: the view's own direction, or the construction plane normal where no view is known.
inline Vec3 towardViewer(const CommandContext& c) {
  return c.view().pane >= 0 ? c.view().screen.normal() : c.cplane().normal();
}

// A number that can also be shown by clicking: an angle or a ratio about the last point.
inline InputSpec measuring(InputSpec s, InputSpec::Measure m) {
  s.measure = m;
  return s;
}
inline InputSpec choice(const std::string& prompt, std::vector<std::string> c, const std::string& def) {
  InputSpec s;
  s.kind = InputKind::Choice;
  s.prompt = prompt;
  s.choices = std::move(c);
  s.defaultValue = def;
  return s;
}
inline InputSpec text(const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = InputKind::Text;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
inline InputSpec objs(const std::string& prompt, std::function<bool(const Object&)> filter = notEmpty, int minCount = 1,
               bool repeat = true) {
  InputSpec s;
  s.kind = InputKind::Objects;
  s.prompt = prompt;
  s.filter = std::move(filter);
  s.minCount = minCount;
  s.repeat = repeat;
  return s;
}
inline InputSpec obj1(const std::string& prompt, std::function<bool(const Object&)> filter = notEmpty) {
  return objs(prompt, std::move(filter), 1, false);
}

// A point prompt that means an object: a click takes what is under the cursor (InputSpec::onPick).
inline InputSpec ptOf(const std::string& prompt, std::function<bool(const Object&)> filter, int minCount = 0) {
  InputSpec s = minCount ? pts(prompt, minCount) : pt(prompt);
  s.onPick = std::move(filter);
  s.rubberBand = false;
  return s;
}
// What such prompts take.
inline bool curveToPick(const Object& o) { return !o.annotation && o.kind() == GeomKind::Curve; }
inline bool trimmable(const Object& o) { return !o.annotation && (o.kind() == GeomKind::Curve || hasFaces(o)); }
inline bool surfaceToPick(const Object& o) { return o.kind() == GeomKind::Surface; }
// A point on the object picked at an earlier prompt: a click lands on it.
inline InputSpec onPicked(InputSpec s, int input = 0) {
  s.onObject = input;
  return s;
}
// Curves, where an edge of a surface or solid will do as well.
inline InputSpec orEdges(InputSpec s) {
  s.acceptEdges = true;
  return s;
}

// The object's shape. A picked edge comes as a curve of its own, free of the surface it belongs to.
inline NamedShape named(Document& d, ObjectId id) {
  if (isEdgeRef(id)) return {Chain(shapeOfRef(d, id)).shape(), {}};
  if (isSubRef(id)) return {shapeOfRef(d, id), {}};
  auto o = d.get(id);
  if (!o) throw GeometryError("object " + std::to_string(id) + " is gone");
  // A SubD shown flat is still its smooth surface to whatever builds from it.
  if (o->subd && o->subd->cage.flat) {
    const TopoDS_Shape smooth = subd::smoothShape(*o);
    return {smooth, nameFresh(smooth, nextTag("subd"))};
  }
  return {o->shape, o->names};
}

// Replace an object's geometry in place, keeping its layer, name and components.
inline void replaceGeometry(CommandContext& c, ObjectId id, const NamedShape& s) { c.doc().replaceShape(id, s.shape, s.names); }

inline drafting::PointMap trsfMap(const gp_Trsf& t) {
  return [t](const Vec3& p) { return occ::toVec(occ::P(p).Transformed(t)); };
}

// Transform one object. Geometry goes through `res`; annotations are rebuilt from
// their mapped points so dimensions stay true. `fresh` gives the copy new face names.
inline Object transformedObject(const Object& src, const NamedShape& res, const drafting::PointMap& map, const char* freshTag) {
  Object o = src;
  o.shape = res.shape;
  o.names = freshTag ? nameFresh(res.shape, nextTag(freshTag)) : res.names;
  if (o.annotation) {
    Annotation a = *o.annotation;
    o.shape = drafting::mapAnnotation(a, map);
    o.annotation = a;
    o.names = {};
  }
  return o;
}

// Apply a transform in place (copy == nullptr) or as a copy with fresh names.
inline ObjectId applyTransform(CommandContext& c, ObjectId id, const NamedShape& res, const drafting::PointMap& map,
                        const char* copyTag = nullptr, const std::function<TopoDS_Shape(const TopoDS_Shape&)>& shapes = {}) {
  auto src = c.doc().get(id);
  if (!src) throw GeometryError("object " + std::to_string(id) + " is gone");
  if (src->block) {
    // A block can be moved, turned, scaled and sheared, not bent.
    const Vec3 t = map({}), x = map({1, 0, 0}) - t, y = map({0, 1, 0}) - t, z = map({0, 0, 1}) - t, probe = map({700, 300, 500});
    if ((probe - (t + x * 700 + y * 300 + z * 500)).length() > 1e-6 * (1 + probe.length())) throw GeometryError("a block cannot be bent; explode it first, or edit the block");
    Object b = blocks::placed(c.doc(), *src, {x.x, y.x, z.x, t.x, x.y, y.y, z.y, t.y, x.z, y.z, z.z, t.z});
    if (copyTag) {
      b.id = kNoObject;
      return c.doc().add(b);
    }
    c.doc().replace(id, b);
    return id;
  }
  Object o = transformedObject(*src, res, map, copyTag);
  if (hatching::isHatch(o)) hatching::map(c.doc(), o, shapes ? shapes : [&](const TopoDS_Shape& s) { return srf::deform(s, map, 1); }, map);
  if (copyTag) {
    o.id = kNoObject;
    return c.doc().add(o);
  }
  c.doc().replace(id, o);
  return id;
}

inline gp_Trsf translation(const Vec3& d) {
  gp_Trsf t;
  t.SetTranslation(occ::V(d));
  return t;
}
inline gp_Trsf rotation(const Vec3& center, const Vec3& axis, double deg) {
  gp_Trsf t;
  t.SetRotation(gp_Ax1(occ::P(center), occ::D(axis)), deg * kPi / 180.0);
  return t;
}

inline std::string fmt(double v, int prec = 3) {
  std::ostringstream os;
  os << std::fixed << std::setprecision(prec) << v;
  std::string s = os.str();
  if (s.find('.') != std::string::npos) {
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
  }
  return s;
}

inline Plane planeAt(const Plane& cp, const Vec3& origin) {
  Plane p = cp;
  p.origin = origin;
  return p;
}

inline void add(CommandRegistry& r, CommandDef d) { r.add(std::move(d)); }

// The visible curve object nearest a picked point (within `maxDist` if positive).
inline ObjectId nearestCurve(Document& d, const Vec3& p, double maxDist = -1) {
  auto pv = geom::point(p).shape;
  ObjectId best = kNoObject;
  double bestD = 1e300;
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    if (!o || o->annotation || o->kind() != GeomKind::Curve || !d.isVisible(*o)) continue;
    double dd = geom::distance(o->shape, pv);
    if (dd < bestD) {
      bestD = dd;
      best = id;
    }
  }
  if (best == kNoObject || (maxDist > 0 && bestD > maxDist)) throw GeometryError("no curve near that point");
  return best;
}

// The visible single surface nearest a picked point.
inline ObjectId nearestSurface(Document& d, const Vec3& p) {
  auto pv = geom::point(p).shape;
  ObjectId best = kNoObject;
  double bestD = 1e300;
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    if (!o || o->kind() != GeomKind::Surface || !d.isVisible(*o)) continue;
    const double dd = geom::distance(o->shape, pv);
    if (dd < bestD) bestD = dd, best = id;
  }
  if (best == kNoObject) throw GeometryError("no surface near that point");
  return best;
}

// The visible curve or surface object nearest a picked point.
inline ObjectId nearestCurveOrSurface(Document& d, const Vec3& p) {
  auto pv = geom::point(p).shape;
  ObjectId best = kNoObject;
  double bestD = 1e300;
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    if (!o || o->annotation || !d.isVisible(*o)) continue;
    auto k = o->kind();
    if (k != GeomKind::Curve && k != GeomKind::Surface && k != GeomKind::PolySurface && k != GeomKind::Solid) continue;
    double dd = geom::distance(o->shape, pv);
    if (dd < bestD) bestD = dd, best = id;
  }
  if (best == kNoObject) throw GeometryError("nothing to trim near that point");
  return best;
}

// Replace a curve by pieces: the first keeps the object, the rest are copies of it.
inline void replaceByPieces(CommandContext& c, ObjectId id, const std::vector<TopoDS_Shape>& pieces) {
  auto src = c.doc().get(id);
  if (pieces.empty()) {
    c.doc().remove(id);
    return;
  }
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    Object o = *src;
    o.shape = pieces[i];
    o.names = {};
    if (i == 0) {
      c.doc().replace(id, o);
      c.created.push_back(id);
    } else {
      o.id = kNoObject;
      c.created.push_back(c.doc().add(o));
    }
  }
}

// On a page, a dimension whose points all lie in one scaled detail reads in the model's lengths.
// `split`: its points lie in different details, or in one with perspective, so it can only measure the paper.
inline ObjectPtr detailUnder(const Document& d, const Annotation& a, bool* split = nullptr) {
  const ViewContext v = d.view();
  if (!v.layout || v.detail || a.kind == "Text" || a.kind == "Leader") return nullptr;
  ObjectPtr in;
  const std::size_t n = std::min<std::size_t>(a.points.size(), 2);   // the third point only places the line
  for (std::size_t i = 0; i < n; ++i) {
    auto at = layouts::detailAt(d, v.layout, a.points[i].x, a.points[i].y);
    if (split && i && at != in) *split = true;
    if (!at || (in && in != at)) return nullptr;
    in = at;
  }
  if (in && in->detail->isParallel()) return in;
  if (split && in) *split = true;
  return nullptr;
}
inline double measureScaleAt(const Document& d, const Annotation& a) {
  auto in = a.kind == "Angle" ? nullptr : detailUnder(d, a);
  return in ? in->detail->scale : a.measureScale;
}

inline ObjectId addAnnotation(CommandContext& c, Annotation a) {
  a.measureScale = measureScaleAt(c.doc(), a);
  if (auto in = detailUnder(c.doc(), a)) a.through = in->id;
  Object o;
  o.shape = drafting::build(a);
  o.annotation = a;
  o.layer = c.doc().state().currentLayer;
  ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}

inline Annotation annotationOn(const Plane& cp, const std::string& kind, std::vector<Vec3> pts, double height,
                        const std::string& text = "<>") {
  Annotation a;
  a.kind = kind;
  a.plane = cp;
  if (!pts.empty()) a.plane.origin = pts.front();
  a.points = std::move(pts);
  a.height = height;
  a.text = text;
  return a;
}

inline bool isClosedCurveObj(const Object& o) { return o.kind() == GeomKind::Curve && drafting::isClosed(o.shape); }

// Centre and radius of a circle or arc object.
inline bool circleOf(const TopoDS_Shape& s, Vec3& centre, double& radius, Vec3& onCurve) {
  TopExp_Explorer ex(s, TopAbs_EDGE);
  if (!ex.More()) return false;
  BRepAdaptor_Curve cu(TopoDS::Edge(ex.Current()));
  if (cu.GetType() != GeomAbs_Circle) return false;
  gp_Circ ci = cu.Circle();
  centre = occ::toVec(ci.Location());
  radius = ci.Radius();
  onCurve = occ::toVec(cu.Value(cu.FirstParameter()));
  return true;
}

}  // namespace ak::cmdutil
