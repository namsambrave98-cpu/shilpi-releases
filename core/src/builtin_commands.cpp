// The built-in command set. Names follow the habits of NURBS modellers people
// already know (Box, ExtrudeCrv, BooleanDifference, FilletEdge ...) because
// typed commands are muscle memory; the implementation is Akriti's own.
#include <akriti/commands.hpp>
#include <akriti/bim.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/sheets.hpp>
#include <akriti/surfaces.hpp>
#include <akriti/materials.hpp>

#include "occt_util.hpp"

#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>

#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <iomanip>
#include <cstdio>
#include <functional>
#include <map>
#include <sstream>

namespace ak {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool isCurve(const Object& o) { return o.kind() == GeomKind::Curve; }
bool hasFaces(const Object& o) {
  auto k = o.kind();
  return k == GeomKind::Surface || k == GeomKind::PolySurface || k == GeomKind::Solid;
}
bool isSolid(const Object& o) { return o.kind() == GeomKind::Solid; }
bool notEmpty(const Object& o) { return o.kind() != GeomKind::Empty; }

InputSpec pt(const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = InputKind::Point;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
InputSpec pts(const std::string& prompt, int minCount) {
  InputSpec s = pt(prompt);
  s.repeat = true;
  s.minCount = minCount;
  return s;
}
InputSpec num(const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = InputKind::Number;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
InputSpec choice(const std::string& prompt, std::vector<std::string> c, const std::string& def) {
  InputSpec s;
  s.kind = InputKind::Choice;
  s.prompt = prompt;
  s.choices = std::move(c);
  s.defaultValue = def;
  return s;
}
InputSpec text(const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = InputKind::Text;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
InputSpec objs(const std::string& prompt, std::function<bool(const Object&)> filter = notEmpty, int minCount = 1,
               bool repeat = true) {
  InputSpec s;
  s.kind = InputKind::Objects;
  s.prompt = prompt;
  s.filter = std::move(filter);
  s.minCount = minCount;
  s.repeat = repeat;
  return s;
}
InputSpec obj1(const std::string& prompt, std::function<bool(const Object&)> filter = notEmpty) {
  return objs(prompt, std::move(filter), 1, false);
}

NamedShape named(Document& d, ObjectId id) {
  auto o = d.get(id);
  if (!o) throw GeometryError("object " + std::to_string(id) + " is gone");
  return {o->shape, o->names};
}

// Replace an object's geometry in place, keeping its layer, name and components.
void replaceGeometry(CommandContext& c, ObjectId id, const NamedShape& s) { c.doc().replaceShape(id, s.shape, s.names); }

drafting::PointMap trsfMap(const gp_Trsf& t) {
  return [t](const Vec3& p) { return occ::toVec(occ::P(p).Transformed(t)); };
}

// Transform one object. Geometry goes through `res`; annotations are rebuilt from
// their mapped points so dimensions stay true. `fresh` gives the copy new face names.
Object transformedObject(const Object& src, const NamedShape& res, const drafting::PointMap& map, const char* freshTag) {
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
ObjectId applyTransform(CommandContext& c, ObjectId id, const NamedShape& res, const drafting::PointMap& map,
                        const char* copyTag = nullptr) {
  auto src = c.doc().get(id);
  if (!src) throw GeometryError("object " + std::to_string(id) + " is gone");
  Object o = transformedObject(*src, res, map, copyTag);
  if (copyTag) {
    o.id = kNoObject;
    return c.doc().add(o);
  }
  c.doc().replace(id, o);
  return id;
}

gp_Trsf translation(const Vec3& d) {
  gp_Trsf t;
  t.SetTranslation(occ::V(d));
  return t;
}
gp_Trsf rotation(const Vec3& center, const Vec3& axis, double deg) {
  gp_Trsf t;
  t.SetRotation(gp_Ax1(occ::P(center), occ::D(axis)), deg * kPi / 180.0);
  return t;
}

std::string fmt(double v, int prec = 3) {
  std::ostringstream os;
  os << std::fixed << std::setprecision(prec) << v;
  std::string s = os.str();
  if (s.find('.') != std::string::npos) {
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
  }
  return s;
}

Plane planeAt(const Plane& cp, const Vec3& origin) {
  Plane p = cp;
  p.origin = origin;
  return p;
}

void add(CommandRegistry& r, CommandDef d) { r.add(std::move(d)); }

// The visible curve object nearest a picked point (within `maxDist` if positive).
ObjectId nearestCurve(Document& d, const Vec3& p, double maxDist = -1) {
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

// The visible curve or surface object nearest a picked point.
ObjectId nearestCurveOrSurface(Document& d, const Vec3& p) {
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
void replaceByPieces(CommandContext& c, ObjectId id, const std::vector<TopoDS_Shape>& pieces) {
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

ObjectId addAnnotation(CommandContext& c, Annotation a) {
  Object o;
  o.shape = drafting::build(a);
  o.annotation = a;
  o.layer = c.doc().state().currentLayer;
  ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}

Annotation annotationOn(const Plane& cp, const std::string& kind, std::vector<Vec3> pts, double height,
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

bool isClosedCurveObj(const Object& o) { return o.kind() == GeomKind::Curve && drafting::isClosed(o.shape); }

// Centre and radius of a circle or arc object.
bool circleOf(const TopoDS_Shape& s, Vec3& centre, double& radius, Vec3& onCurve) {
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

}  // namespace

void registerBuiltinCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- curves
  add(r, {"Point", {"Pt"}, "Place a point object", "Curves", Persona::All, {pt("Location of point")},
          [](CommandContext& c) { c.addResult(geom::point(c.point(0))); }});
  add(r, {"Line", {"L"}, "Straight line between two points", "Curves", Persona::All,
          {pt("Start of line"), pt("End of line")},
          [](CommandContext& c) { c.addResult(geom::line(c.point(0), c.point(1))); }});
  add(r, {"Polyline", {"PL", "Pline"}, "Connected straight segments", "Curves", Persona::All,
          {pts("Next point of polyline", 2), choice("Close it", {"Yes", "No"}, "No")},
          [](CommandContext& c) {
            auto p = c.points(0);
            bool closed = c.text(1) == "Yes";
            if (p.size() >= 3 && (p.front() - p.back()).length() < 1e-9) {
              p.pop_back();
              closed = true;
            }
            c.addResult(geom::polyline(p, closed));
          }});
  add(r, {"Circle", {"C"}, "Circle by centre and radius on the construction plane", "Curves", Persona::All,
          {pt("Centre of circle"), num("Radius")},
          [](CommandContext& c) { c.addResult(geom::circle(planeAt(c.cplane(), c.point(0)), c.number(1))); }});
  add(r, {"Arc", {"A"}, "Arc through three points", "Curves", Persona::All,
          {pt("Start of arc"), pt("Point on arc"), pt("End of arc")},
          [](CommandContext& c) { c.addResult(geom::arc3pt(c.point(0), c.point(1), c.point(2))); }});
  add(r, {"Rectangle", {"Rec", "Rect"}, "Rectangle by two corners on the construction plane", "Curves", Persona::All,
          {pt("First corner"), pt("Other corner")},
          [](CommandContext& c) { c.addResult(geom::rectangle(c.cplane(), c.point(0), c.point(1))); }});
  add(r, {"Polygon", {"Pol"}, "Regular polygon", "Curves", Persona::All,
          {pt("Centre of polygon"), num("Radius"), num("Number of sides", "6")},
          [](CommandContext& c) {
            c.addResult(geom::polygon(planeAt(c.cplane(), c.point(0)), c.number(1), c.integer(2)));
          }});
  add(r, {"Ellipse", {"El"}, "Ellipse by centre and two radii", "Curves", Persona::All,
          {pt("Centre of ellipse"), num("First radius"), num("Second radius")},
          [](CommandContext& c) {
            c.addResult(geom::ellipse(planeAt(c.cplane(), c.point(0)), c.number(1), c.number(2)));
          }});
  add(r, {"InterpCrv", {"Interp"}, "Smooth curve through points", "Curves", Persona::All,
          {pts("Next point", 2), choice("Closed", {"Yes", "No"}, "No")},
          [](CommandContext& c) { c.addResult(geom::interpCurve(c.points(0), c.text(1) == "Yes")); }});
  add(r, {"Curve", {"Crv"}, "Control-point NURBS curve", "Curves", Persona::All,
          {pts("Next control point", 2), num("Degree", "3")},
          [](CommandContext& c) { c.addResult(geom::controlPointCurve(c.points(0), c.integer(1))); }});
  add(r, {"Offset", {"O"}, "Offset a flat curve; a negative distance goes the other way", "Curves", Persona::All,
          {obj1("Curve to offset", isCurve), num("Offset distance", "1")},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            c.addResult(geom::offsetCurve(o->shape, c.number(1), c.cplane()));
          }});
  add(r, {"FilletCrv", {"FilletCurve"}, "Round every corner of a closed flat curve", "Curves", Persona::All,
          {obj1("Closed curve", isCurve), num("Radius", "1")},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            replaceGeometry(c, o->id, geom::filletCurves(o->shape, c.number(1)));
          }});

  // ---------------------------------------------------------------- solids and surfaces
  add(r, {"Box", {"B"}, "Box from two opposite corners, or corner plus height", "Solids", Persona::Model,
          {pt("First corner of base"), pt("Other corner of base"), num("Height", "")},
          [](CommandContext& c) {
            Vec3 a = c.point(0), b = c.point(1);
            const Plane& cp = c.cplane();
            Vec3 d = b - a;
            double dx = d.dot(cp.xAxis), dy = d.dot(cp.yAxis);
            double h = c.number(2);
            c.addResult(geom::boxOnPlane(cp, a, dx, dy, h));
          }});
  add(r, {"Sphere", {"Sph"}, "Sphere by centre and radius", "Solids", Persona::Model,
          {pt("Centre of sphere"), num("Radius")},
          [](CommandContext& c) { c.addResult(geom::sphere(c.point(0), c.number(1))); }});
  add(r, {"Cylinder", {"Cyl"}, "Cylinder standing on the construction plane", "Solids", Persona::Model,
          {pt("Centre of base"), num("Radius"), num("Height")},
          [](CommandContext& c) {
            c.addResult(geom::cylinder(planeAt(c.cplane(), c.point(0)), c.number(1), c.number(2)));
          }});
  add(r, {"Cone", {}, "Cone or truncated cone", "Solids", Persona::Model,
          {pt("Centre of base"), num("Base radius"), num("Top radius", "0"), num("Height")},
          [](CommandContext& c) {
            c.addResult(geom::cone(planeAt(c.cplane(), c.point(0)), c.number(1), c.number(2), c.number(3)));
          }});
  add(r, {"Torus", {}, "Ring torus", "Solids", Persona::Model,
          {pt("Centre of torus"), num("Ring radius"), num("Tube radius")},
          [](CommandContext& c) {
            c.addResult(geom::torus(planeAt(c.cplane(), c.point(0)), c.number(1), c.number(2)));
          }});
  add(r, {"Plane", {}, "Rectangular flat surface", "Surfaces", Persona::Model,
          {pt("First corner"), pt("Other corner")},
          [](CommandContext& c) {
            const Plane& cp = c.cplane();
            Vec3 a = c.point(0), b = c.point(1);
            Vec3 d = b - a;
            double w = d.dot(cp.xAxis), h = d.dot(cp.yAxis);
            Plane p = planeAt(cp, a);
            if (w < 0) { p.origin += cp.xAxis * w; w = -w; }
            if (h < 0) { p.origin += cp.yAxis * h; h = -h; }
            c.addResult(geom::planeSurface(p, w, h));
          }});
  add(r, {"PlanarSrf", {"PSrf"}, "Flat surface from closed flat curves; inner curves become holes", "Surfaces",
          Persona::Model, {objs("Closed flat curves", isCurve)},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> s;
            for (auto id : c.objects(0)) s.push_back(c.doc().get(id)->shape);
            c.addResult(geom::planarSurface(s));
          }});
  add(r, {"ExtrudeCrv", {"Extrude", "Ext"}, "Extrude curves straight along the construction plane normal",
          "Solids", Persona::Model,
          {objs("Curves or surfaces to extrude", notEmpty), num("Extrusion distance", "10"),
           choice("Solid", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            Vec3 dir = c.cplane().normal() * c.number(1);
            bool solid = c.text(2) == "Yes";
            for (auto id : c.objects(0)) c.addResult(geom::extrude(named(c.doc(), id), dir, solid));
          }});
  add(r, {"ExtrudeAlong", {}, "Extrude objects along a direction given by two points", "Solids", Persona::Model,
          {objs("Curves or surfaces to extrude", notEmpty), pt("Start of direction"), pt("End of direction"),
           choice("Solid", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            Vec3 dir = c.point(2) - c.point(1);
            for (auto id : c.objects(0)) c.addResult(geom::extrude(named(c.doc(), id), dir, c.text(3) == "Yes"));
          }});
  add(r, {"Revolve", {"Rev"}, "Revolve curves around an axis", "Solids", Persona::Model,
          {objs("Curves to revolve", notEmpty), pt("Start of axis"), pt("End of axis"), num("Angle", "360")},
          [](CommandContext& c) {
            for (auto id : c.objects(0))
              c.addResult(geom::revolve(named(c.doc(), id), c.point(1), c.point(2) - c.point(1), c.number(3)));
          }});
  add(r, {"Loft", {}, "Surface through curves in the order picked", "Surfaces", Persona::Model,
          {objs("Curves to loft, in order", isCurve, 2), choice("Closed solid", {"Yes", "No"}, "No"),
           choice("Style", {"Smooth", "Straight"}, "Smooth")},
          [](CommandContext& c) {
            std::vector<NamedShape> s;
            for (auto id : c.objects(0)) s.push_back(named(c.doc(), id));
            c.addResult(geom::loft(s, c.text(1) == "Yes", c.text(2) == "Straight"));
          }});
  add(r, {"Sweep1", {}, "Sweep a profile along one rail", "Surfaces", Persona::Model,
          {obj1("Rail", isCurve), obj1("Profile curve", notEmpty), choice("Solid", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            c.addResult(geom::sweep1(named(c.doc(), c.object(0)), named(c.doc(), c.object(1)), c.text(2) == "Yes"));
          }});
  add(r, {"Pipe", {}, "Round solid pipe along a curve", "Solids", Persona::Model,
          {objs("Curves for pipe", isCurve), num("Radius", "1")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) c.addResult(geom::pipe(named(c.doc(), id), c.number(1)));
          }});

  // ---------------------------------------------------------------- solid editing
  add(r, {"BooleanUnion", {"Union", "BU"}, "Join solids into one", "Solid tools", Persona::Model,
          {objs("Solids to union", hasFaces, 2)},
          [](CommandContext& c) {
            std::vector<NamedShape> s;
            auto ids = c.objects(0);
            for (auto id : ids) s.push_back(named(c.doc(), id));
            auto res = geom::booleanUnion(s);
            auto first = c.doc().get(ids[0]);
            Object o = *first;
            o.shape = res.shape;
            o.names = res.names;
            for (std::size_t i = 1; i < ids.size(); ++i) c.doc().remove(ids[i]);
            c.doc().replace(ids[0], o);
            c.created.push_back(ids[0]);
          }});
  add(r, {"BooleanDifference", {"Difference", "BD", "Subtract"}, "Cut solids away from others", "Solid tools",
          Persona::Model,
          {objs("Objects to subtract from", hasFaces), objs("Objects to subtract with", hasFaces),
           choice("Delete the cutters", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            auto targets = c.objects(0);
            auto cutters = c.objects(1);
            std::vector<NamedShape> tools;
            for (auto id : cutters) tools.push_back(named(c.doc(), id));
            for (auto id : targets) {
              auto res = geom::booleanDifference(named(c.doc(), id), tools);
              replaceGeometry(c, id, res);
              c.created.push_back(id);
            }
            if (c.text(2) == "Yes")
              for (auto id : cutters) c.doc().remove(id);
          }});
  add(r, {"BooleanIntersection", {"Intersection", "BI"}, "Keep only the shared volume of two solids", "Solid tools",
          Persona::Model, {obj1("First object", hasFaces), obj1("Second object", hasFaces)},
          [](CommandContext& c) {
            auto res = geom::booleanIntersection(named(c.doc(), c.object(0)), named(c.doc(), c.object(1)));
            c.doc().remove(c.object(1));
            replaceGeometry(c, c.object(0), res);
            c.created.push_back(c.object(0));
          }});
  add(r, {"FilletEdge", {"Fillet", "FE"}, "Round edges of solids (all edges, or named edges)", "Solid tools",
          Persona::Model, {objs("Solids to fillet", hasFaces), num("Radius", "1"), text("Edge names, or all", "all")},
          [](CommandContext& c) {
            std::vector<std::string> names;
            if (c.text(2) != "all") {
              std::stringstream ss(c.text(2));
              std::string n;
              while (std::getline(ss, n, ';'))
                if (!n.empty()) names.push_back(n);
            }
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::fillet(named(c.doc(), id), c.number(1), names));
              c.created.push_back(id);
            }
          }});
  add(r, {"ChamferEdge", {"Chamfer"}, "Bevel every edge of solids", "Solid tools", Persona::Model,
          {objs("Solids to chamfer", hasFaces), num("Distance", "1")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::chamfer(named(c.doc(), id), c.number(1)));
              c.created.push_back(id);
            }
          }});
  add(r, {"Shell", {}, "Hollow a solid with the given wall thickness; name faces to leave open", "Solid tools",
          Persona::Model, {obj1("Solid to shell", isSolid), num("Wall thickness", "1"), text("Open faces (names, ;)", "none")},
          [](CommandContext& c) {
            std::vector<std::string> names;
            if (c.text(2) != "none") {
              std::stringstream ss(c.text(2));
              std::string n;
              while (std::getline(ss, n, ';'))
                if (!n.empty()) names.push_back(n);
            }
            replaceGeometry(c, c.object(0), geom::shell(named(c.doc(), c.object(0)), c.number(1), names));
            c.created.push_back(c.object(0));
          }});
  add(r, {"OffsetSrf", {}, "Offset surfaces or solids by a distance", "Solid tools", Persona::Model,
          {objs("Surfaces to offset", hasFaces), num("Distance", "1")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) c.addResult(geom::offsetSurface(named(c.doc(), id), c.number(1)));
          }});
  add(r, {"Cap", {}, "Fill flat openings to make a closed solid", "Solid tools", Persona::Model,
          {objs("Open surfaces to cap", hasFaces)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::cap(named(c.doc(), id)));
              c.created.push_back(id);
            }
          }});
  add(r, {"Join", {"J"}, "Join curves or surfaces that touch", "General", Persona::All,
          {objs("Objects to join", notEmpty, 2)},
          [](CommandContext& c) {
            auto ids = c.objects(0);
            std::vector<NamedShape> s;
            for (auto id : ids) s.push_back(named(c.doc(), id));
            auto res = geom::join(s, c.doc().state().absoluteTolerance);
            for (std::size_t i = 1; i < ids.size(); ++i) c.doc().remove(ids[i]);
            replaceGeometry(c, ids[0], res);
            c.created.push_back(ids[0]);
          }});
  add(r, {"Explode", {"X"}, "Break polysurfaces into faces and polycurves into segments", "General", Persona::All,
          {objs("Objects to explode", notEmpty)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto parts = geom::explode(named(c.doc(), id));
              if (parts.size() <= 1) continue;
              auto src = c.doc().get(id);
              for (auto& p : parts) {
                Object o = *src;
                o.id = kNoObject;
                o.shape = p.shape;
                o.names = p.names;
                c.created.push_back(c.doc().add(o));
              }
              c.doc().remove(id);
            }
          }});
  add(r, {"Section", {"Contour1"}, "Section curves where a vertical plane through a line cuts objects", "Drawing",
          Persona::All,
          {objs("Objects to section", hasFaces), pt("Start of section line"), pt("End of section line")},
          [](CommandContext& c) {
            Vec3 a = c.point(1), b = c.point(2);
            Vec3 along = (b - a).normalized();
            if (along.length() < 0.5) throw GeometryError("the section line needs two different points");
            Plane p;
            p.origin = a;
            p.xAxis = along;
            p.yAxis = c.cplane().normal();
            for (auto id : c.objects(0)) c.addResult(geom::section(c.doc().get(id)->shape, p));
          }});
  add(r, {"SectionZ", {"Level cut"}, "Plan cut: section curves at a height above the construction plane", "Drawing",
          Persona::All, {objs("Objects to cut", hasFaces), num("Cut height", "1000")},
          [](CommandContext& c) {
            Plane p = c.cplane();
            p.origin = p.origin + p.normal() * c.number(1);
            for (auto id : c.objects(0)) c.addResult(geom::section(c.doc().get(id)->shape, p));
          }});
  add(r, {"SplitByPlane", {}, "Cut objects into pieces with a vertical plane through a line", "Solid tools",
          Persona::Model, {objs("Objects to split", hasFaces), pt("Start of cut line"), pt("End of cut line")},
          [](CommandContext& c) {
            Vec3 a = c.point(1), b = c.point(2);
            Plane p;
            p.origin = a;
            p.xAxis = (b - a).normalized();
            p.yAxis = c.cplane().normal();
            for (auto id : c.objects(0)) {
              auto res = geom::splitByPlane(named(c.doc(), id), p);
              auto parts = geom::explode(res);
              (void)parts;
              replaceGeometry(c, id, res);
              c.created.push_back(id);
            }
          }});

  // ---------------------------------------------------------------- transforms
  add(r, {"Move", {"M"}, "Move objects from one point to another", "Transform", Persona::All,
          {objs("Objects to move"), pt("Point to move from"), pt("Point to move to")},
          [](CommandContext& c) {
            Vec3 d = c.point(2) - c.point(1);
            for (auto id : c.objects(0))
              c.created.push_back(applyTransform(c, id, geom::move(named(c.doc(), id), d), trsfMap(translation(d))));
          }});
  add(r, {"Copy", {"Co", "CP"}, "Copy objects from one point to another", "Transform", Persona::All,
          {objs("Objects to copy"), pt("Point to copy from"), pt("Point to copy to")},
          [](CommandContext& c) {
            Vec3 d = c.point(2) - c.point(1);
            for (auto id : c.objects(0))
              c.created.push_back(
                  applyTransform(c, id, geom::move(named(c.doc(), id), d), trsfMap(translation(d)), "copy"));
          }});
  add(r, {"Rotate", {"Ro"}, "Rotate objects about a centre on the construction plane", "Transform", Persona::All,
          {objs("Objects to rotate"), pt("Centre of rotation"), num("Angle in degrees", "90")},
          [](CommandContext& c) {
            Vec3 axis = c.cplane().normal();
            for (auto id : c.objects(0))
              c.created.push_back(applyTransform(c, id, geom::rotate(named(c.doc(), id), c.point(1), axis, c.number(2)),
                                                 trsfMap(rotation(c.point(1), axis, c.number(2)))));
          }});
  add(r, {"Scale", {"Sc"}, "Scale objects equally in all directions", "Transform", Persona::All,
          {objs("Objects to scale"), pt("Origin point"), num("Scale factor", "2")},
          [](CommandContext& c) {
            gp_Trsf t;
            t.SetScale(occ::P(c.point(1)), c.number(2));
            for (auto id : c.objects(0))
              c.created.push_back(
                  applyTransform(c, id, geom::scale(named(c.doc(), id), c.point(1), c.number(2)), trsfMap(t)));
          }});
  add(r, {"Scale1D", {}, "Scale objects along the construction plane x axis", "Transform", Persona::All,
          {objs("Objects to scale"), pt("Origin point"), num("Scale factor", "2")},
          [](CommandContext& c) {
            const Plane& cp = c.cplane();
            double f = c.number(2);
            Vec3 fx{1 + (f - 1) * std::abs(cp.xAxis.x), 1 + (f - 1) * std::abs(cp.xAxis.y), 1 + (f - 1) * std::abs(cp.xAxis.z)};
            Vec3 o = c.point(1);
            drafting::PointMap map = [o, fx](const Vec3& p) {
              Vec3 d = p - o;
              return o + Vec3{d.x * fx.x, d.y * fx.y, d.z * fx.z};
            };
            for (auto id : c.objects(0))
              c.created.push_back(applyTransform(c, id, geom::scaleNonUniform(named(c.doc(), id), o, fx), map));
          }});
  add(r, {"Mirror", {"Mi"}, "Mirror objects across a line on the construction plane", "Transform", Persona::All,
          {objs("Objects to mirror"), pt("Start of mirror line"), pt("End of mirror line"),
           choice("Keep the originals", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            Vec3 a = c.point(1), b = c.point(2);
            Vec3 n = (b - a).cross(c.cplane().normal()).normalized();
            if (n.length() < 0.5) throw GeometryError("the mirror line needs two different points");
            bool keep = c.text(3) == "Yes";
            gp_Trsf t;
            t.SetMirror(gp_Ax2(occ::P(a), occ::D(n)));
            for (auto id : c.objects(0))
              c.created.push_back(applyTransform(c, id, geom::mirror(named(c.doc(), id), a, n), trsfMap(t),
                                                 keep ? "mirror" : nullptr));
          }});
  add(r, {"ArrayLinear", {"Array"}, "Copies spaced along a direction", "Transform", Persona::All,
          {objs("Objects to array"), num("Number of items", "3"), pt("First reference point"), pt("Second reference point")},
          [](CommandContext& c) {
            int n = c.integer(1);
            Vec3 step = c.point(3) - c.point(2);
            for (auto id : c.objects(0)) {
              for (int i = 1; i < n; ++i)
                c.created.push_back(applyTransform(c, id, geom::move(named(c.doc(), id), step * double(i)),
                                                   trsfMap(translation(step * double(i))), "array"));
            }
          }});
  add(r, {"ArrayPolar", {}, "Copies rotated around a centre", "Transform", Persona::All,
          {objs("Objects to array"), pt("Centre of polar array"), num("Number of items", "6"), num("Angle to fill", "360")},
          [](CommandContext& c) {
            int n = c.integer(2);
            double fill = c.number(3);
            double step = std::abs(std::abs(fill) - 360.0) < 1e-9 ? fill / n : fill / std::max(1, n - 1);
            for (auto id : c.objects(0)) {
              Vec3 axis = c.cplane().normal();
              for (int i = 1; i < n; ++i)
                c.created.push_back(applyTransform(c, id, geom::rotate(named(c.doc(), id), c.point(1), axis, step * i),
                                                   trsfMap(rotation(c.point(1), axis, step * i)), "array"));
            }
          }});
  add(r, {"Delete", {"Del", "Erase"}, "Delete objects", "General", Persona::All, {objs("Objects to delete")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) c.doc().remove(id);
          }});

  // ---------------------------------------------------------------- drawing and fabrication

  // ---------------------------------------------------------------- drafting
  const Persona draftAll = Persona::All;
  add(r, {"Trim", {"Tr"}, "Cut curves or surfaces at cutting objects and remove the picked parts", "Drafting", draftAll,
          {objs("Cutting objects"), pts("Point on a part to remove", 1)},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> cutters;
            for (auto id : c.objects(0)) cutters.push_back(c.doc().get(id)->shape);
            for (const auto& p : c.points(1)) {
              ObjectId id = nearestCurveOrSurface(c.doc(), p);
              auto cur = c.doc().get(id);
              std::vector<TopoDS_Shape> tools;
              for (std::size_t i = 0; i < cutters.size(); ++i)
                if (!cutters[i].IsSame(cur->shape)) tools.push_back(cutters[i]);
              auto pieces = cur->kind() == GeomKind::Curve
                                ? drafting::trimCurve(cur->shape, tools, p)
                                : srf::trimSurface(cur->shape, tools, c.cplane().normal(), p);
              // A trimmed cutter keeps cutting with its new shape.
              for (auto& t : cutters)
                if (t.IsSame(cur->shape) && !pieces.empty()) t = pieces.front();
              replaceByPieces(c, id, pieces);
            }
          }});
  add(r, {"Split", {}, "Cut curves, surfaces or solids into pieces where cutting objects cross them", "Drafting",
          draftAll, {objs("Cutting objects"), objs("Objects to split", notEmpty)},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> cutters;
            for (auto id : c.objects(0)) cutters.push_back(c.doc().get(id)->shape);
            for (auto id : c.objects(1)) {
              auto cur = c.doc().get(id);
              std::vector<TopoDS_Shape> tools;
              for (const auto& t : cutters)
                if (!t.IsSame(cur->shape)) tools.push_back(t);
              replaceByPieces(c, id, cur->kind() == GeomKind::Curve
                                         ? drafting::splitCurve(cur->shape, tools)
                                         : srf::splitSurface(cur->shape, tools, c.cplane().normal()));
            }
          }});
  add(r, {"Extend", {"Ex"}, "Lengthen a curve's end in a straight line", "Drafting", draftAll,
          {pt("Point near the end to extend"), num("Length to add")},
          [](CommandContext& c) {
            ObjectId id = nearestCurve(c.doc(), c.point(0));
            replaceByPieces(c, id, {drafting::extendCurve(c.doc().get(id)->shape, c.point(0), c.number(1))});
          }});
  add(r, {"Text", {"T"}, "Place text on the construction plane", "Drafting", draftAll,
          {pt("Text location"), text("Text"), num("Text height", "3.5")},
          [](CommandContext& c) { addAnnotation(c, annotationOn(c.cplane(), "Text", {c.point(0)}, c.number(2), c.text(1))); }});
  add(r, {"Dim", {"DimLinear", "Dimension"}, "Horizontal or vertical dimension on the construction plane", "Drafting",
          draftAll, {pt("First dimension point"), pt("Second dimension point"), pt("Dimension line location"),
                     num("Text height", "3.5")},
          [](CommandContext& c) {
            addAnnotation(c, annotationOn(c.cplane(), "Linear", {c.point(0), c.point(1), c.point(2)}, c.number(3)));
          }});
  add(r, {"DimAligned", {"DimA"}, "Dimension along the line between two points", "Drafting", draftAll,
          {pt("First dimension point"), pt("Second dimension point"), pt("Dimension line location"),
           num("Text height", "3.5")},
          [](CommandContext& c) {
            addAnnotation(c, annotationOn(c.cplane(), "Aligned", {c.point(0), c.point(1), c.point(2)}, c.number(3)));
          }});
  auto dimRound = [](const char* kind) {
    return [kind](CommandContext& c) {
      Vec3 ctr, on;
      double rad;
      if (!circleOf(c.doc().get(c.object(0))->shape, ctr, rad, on)) throw GeometryError("pick a circle or an arc");
      Vec3 loc = c.point(1);
      Vec3 d = (loc - ctr).normalized();
      Vec3 rim = d.length() > 0.5 ? ctr + d * rad : on;
      addAnnotation(c, annotationOn(c.cplane(), kind, {ctr, rim, loc}, c.number(2)));
    };
  };
  auto isRound = [](const Object& o) {
    Vec3 a, b;
    double r;
    return o.kind() == GeomKind::Curve && circleOf(o.shape, a, r, b);
  };
  add(r, {"DimRadius", {"DimR"}, "Radius dimension of a circle or arc", "Drafting", draftAll,
          {obj1("Circle or arc", isRound), pt("Text location"), num("Text height", "3.5")}, dimRound("Radius")});
  add(r, {"DimDiameter", {"DimD"}, "Diameter dimension of a circle or arc", "Drafting", draftAll,
          {obj1("Circle or arc", isRound), pt("Text location"), num("Text height", "3.5")}, dimRound("Diameter")});
  add(r, {"DimAngle", {}, "Angle between two lines from a vertex", "Drafting", draftAll,
          {pt("Vertex"), pt("Point on first leg"), pt("Point on second leg"), pt("Arc location"),
           num("Text height", "3.5")},
          [](CommandContext& c) {
            addAnnotation(c, annotationOn(c.cplane(), "Angle", {c.point(0), c.point(1), c.point(2), c.point(3)},
                                          c.number(4)));
          }});
  add(r, {"Leader", {"Ld"}, "Arrow with a note", "Drafting", draftAll,
          {pts("Leader point (arrow first)", 2), text("Text"), num("Text height", "3.5")},
          [](CommandContext& c) { addAnnotation(c, annotationOn(c.cplane(), "Leader", c.points(0), c.number(2), c.text(1))); }});
  add(r, {"SetText", {"EditText"}, "Change the text of text, a dimension or a leader (<> is the measurement)",
          "Drafting", draftAll,
          {obj1("Annotation", [](const Object& o) { return o.annotation.has_value(); }), text("New text")},
          [](CommandContext& c) {
            Object o = *c.doc().get(c.object(0));
            Annotation a = *o.annotation;
            a.text = c.text(1);
            o.shape = drafting::build(a);
            o.annotation = a;
            c.doc().replace(o.id, o);
            c.created.push_back(o.id);
          }});
  {
    InputSpec pat = choice("Pattern", drafting::hatchPatterns(), "Lines");
    add(r, {"Hatch", {"H"}, "Fill closed curves with a hatch pattern", "Drafting", draftAll,
            {objs("Closed curves to fill (outer and holes)", isClosedCurveObj), pat, num("Pattern scale", "1"),
             num("Pattern rotation in degrees", "0")},
            [](CommandContext& c) {
              std::vector<TopoDS_Shape> b;
              for (auto id : c.objects(0)) b.push_back(c.doc().get(id)->shape);
              auto shape = drafting::hatch(b, c.text(1), c.number(2), c.number(3));
              ObjectId id = c.addResult({shape, {}}, "");
              Object o = *c.doc().get(id);
              DraftingComponent dc = o.drafting.value_or(DraftingComponent{});
              dc.hatch = c.text(1);
              o.drafting = dc;
              c.doc().replace(id, o);
            }});
  }

  // ---------------------------------------------------------------- construction planes
  add(r, {"CPlane", {"CP0"}, "Set the active view's construction plane to a standard one", "View", Persona::All,
          {choice("Construction plane", {"View", "Top", "Front", "Right"}, "View")},
          [](CommandContext& c) {
            std::string k = c.text(0);
            if (k == "View") c.setCPlane(std::nullopt);
            else c.setCPlane(k == "Top" ? Plane::worldXY() : k == "Front" ? Plane::worldXZ() : Plane::worldYZ());
          },
          false});
  add(r, {"CPlane3Pt", {"CP3"}, "Construction plane through an origin, an x-axis point and a y-direction point",
          "View", Persona::All, {pt("Origin"), pt("Point on x axis"), pt("Point in the y direction")},
          [](CommandContext& c) { c.setCPlane(drafting::plane3Pt(c.point(0), c.point(1), c.point(2))); }, false});
  add(r, {"CPlaneOrigin", {"CPO"}, "Move the construction plane's origin", "View", Persona::All, {pt("New origin")},
          [](CommandContext& c) {
            Plane p = c.cplane();
            p.origin = c.point(0);
            c.setCPlane(p);
          },
          false});
  add(r, {"CPlaneElevation", {"CPE"}, "Raise or lower the construction plane along its normal", "View", Persona::All,
          {num("Distance along the normal")},
          [](CommandContext& c) {
            Plane p = c.cplane();
            p.origin = p.origin + p.normal() * c.number(0);
            c.setCPlane(p);
          },
          false});
  add(r, {"CPlaneObject", {"CPObj"}, "Construction plane on a flat curve, face or surface", "View", Persona::All,
          {obj1("Flat object")},
          [](CommandContext& c) {
            auto p = drafting::planeOf(c.doc().get(c.object(0))->shape, c.cplane());
            if (!p) throw GeometryError("that object is not flat");
            c.setCPlane(*p);
          },
          false});




  // ---------------------------------------------------------------- surfaces
  {
    auto crv = [](const std::string& prompt, int minCount = 1, bool repeat = true) {
      InputSpec s = objs(prompt, isCurve, minCount, repeat);
      s.acceptEdges = true;
      return s;
    };
    auto srfIn = [](const std::string& prompt, bool repeat = true) {
      return objs(prompt, hasFaces, 1, repeat);
    };
    auto fresh = [](const TopoDS_Shape& sh, const char* tag) { return NamedShape{sh, nameFresh(sh, nextTag(tag))}; };
    auto ownerOf = [](CommandContext& c, ObjectId id) {
      return isEdgeRef(id) ? c.doc().get(refObject(id))->shape : TopoDS_Shape();
    };
    add(r, {"Sweep2", {}, "Surface from cross sections swept along two rails", "Surfaces", Persona::All,
            {crv("First rail", 1, false), crv("Second rail", 1, false), crv("Cross-section curves"),
             choice("Maintain height", {"No", "Yes"}, "No")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::sweep2(c.shapes(0)[0], c.shapes(1)[0], c.shapes(2), c.text(3) == "Yes"), "sweep2"));
            }});
    add(r, {"EdgeSrf", {}, "Surface from 2, 3 or 4 edge curves", "Surfaces", Persona::All,
            {crv("Two, three or four edge curves", 2)},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::edgeSrf(c.shapes(0)), "edgesrf")); }});
    add(r, {"NetworkSrf", {}, "Surface through a network of curves in two directions", "Surfaces", Persona::All,
            {crv("Curves in both directions", 4)},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::networkSrf(c.shapes(0)), "network")); }});
    {
      InputSpec in = objs("Curves and points to fit", [](const Object& o) {
        return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Point;
      });
      in.acceptEdges = true;
      add(r, {"Patch", {}, "Surface fitted through curves and points", "Surfaces", Persona::All,
              {in, num("Spans", "10"), choice("Trim", {"Yes", "No"}, "Yes")},
              [fresh](CommandContext& c) {
                c.addResult(fresh(srf::patch(c.shapes(0), c.integer(1), c.text(2) == "Yes"), "patch"));
              }});
    }
    add(r, {"BlendSrf", {}, "Smooth surface joining two surface edges", "Surfaces", Persona::All,
            {crv("First edge", 1, false), crv("Second edge", 1, false), num("Bulge", "1")},
            [fresh, ownerOf](CommandContext& c) {
              ObjectId a = c.object(0), b = c.object(1);
              c.addResult(fresh(srf::blendSrf(c.shapes(0)[0], ownerOf(c, a), c.shapes(1)[0], ownerOf(c, b), c.number(2)),
                                "blend"));
            }});
    add(r, {"SrfPt", {}, "Surface from 3 or 4 corner points", "Surfaces", Persona::All, {pts("Corner of surface", 3)},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::srfPt(c.points(0)), "srfpt")); }});
    add(r, {"ExtrudeSrf", {}, "Extrude surfaces into solids along the construction plane normal", "Surface",
            Persona::All, {srfIn("Surfaces to extrude"), num("Extrusion distance", "100")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0))
                c.addResult(fresh(srf::extrudeSrf(s, c.cplane().normal() * c.number(1)), "extrudesrf"));
            }});
    add(r, {"ExtrudeCrvToPoint", {}, "Extrude curves to a single point (cones and pyramids)", "Surfaces", Persona::All,
            {crv("Curves to extrude"), pt("Point to extrude to"), choice("Cap", {"Yes", "No"}, "Yes")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0))
                c.addResult(fresh(srf::extrudeCrvToPoint(s, c.point(1), c.text(2) == "Yes"), "extrudept"));
            }});
    add(r, {"ExtrudeCrvTapered", {}, "Extrude closed flat curves with a draft angle", "Surfaces", Persona::All,
            {crv("Closed curves to extrude"), num("Extrusion distance", "100"), num("Draft angle", "5")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0))
                c.addResult(fresh(srf::extrudeCrvTapered(s, c.cplane().normal(), c.number(1), c.number(2)), "taper"));
            }});
    add(r, {"RailRevolve", {}, "Revolve a profile about an axis with a rail setting its size", "Surfaces", Persona::All,
            {crv("Profile curve", 1, false), crv("Rail curve", 1, false), pt("Start of revolve axis"),
             pt("End of revolve axis")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::railRevolve(c.shapes(0)[0], c.shapes(1)[0], c.point(2), c.point(3)), "railrev"));
            }});
    add(r, {"Rebuild", {}, "Rebuild curves or surfaces with a set point count and degree", "Surfaces", Persona::All,
            {objs("Curves or surfaces to rebuild", [](const Object& o) {
               return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Surface;
             }),
             num("Point count", "10"), num("Degree", "3")},
            [fresh](CommandContext& c) {
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(id);
                o.shape = srf::rebuild(o.shape, c.integer(1), c.integer(2));
                o.names = nameFresh(o.shape, nextTag("rebuild"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }
            }});
    add(r, {"ExtractIsocurve", {"Isocurve"}, "Copy the U or V isocurve of a surface through a point", "Surface",
            Persona::All, {srfIn("Surface", false), pt("Isocurve location"), choice("Direction", {"U", "V", "Both"}, "U")},
            [](CommandContext& c) {
              for (auto& s : srf::extractIsocurve(c.shapes(0)[0], c.point(1), c.text(2))) c.addResult({s, {}});
            }});
    {
      InputSpec in = objs("Edges or objects whose edges to copy", notEmpty);
      in.acceptEdges = true;
      add(r, {"DupEdge", {}, "Copy edges as curves", "Surfaces", Persona::All, {in},
              [](CommandContext& c) {
                for (auto& s : c.shapes(0))
                  for (auto& e : srf::dupEdges(s)) c.addResult({e, {}});
              }});
    }
    add(r, {"DupBorder", {}, "Copy the open border of surfaces and polysurfaces as curves", "Surfaces", Persona::All,
            {srfIn("Surfaces or polysurfaces")},
            [](CommandContext& c) {
              for (auto& s : c.shapes(0))
                for (auto& w : srf::dupBorder(s)) c.addResult({w, {}});
            }});
    auto inPlace = [](const char* name, const char* help, std::function<TopoDS_Shape(const TopoDS_Shape&)> op) {
      return CommandDef{name, {}, help, "Surfaces", Persona::All,
                        {objs("Surfaces", [](const Object& o) { return o.kind() == GeomKind::Surface; })},
                        [op](CommandContext& c) {
                          for (auto id : c.objects(0)) {
                            Object o = *c.doc().get(id);
                            o.shape = op(o.shape);
                            o.names = nameFresh(o.shape, nextTag("edit"));
                            c.doc().replace(id, o);
                            c.created.push_back(id);
                          }
                        }};
    };
    add(r, inPlace("Untrim", "Remove every trim of a surface (back to its full underlying surface)", srf::untrim));
    add(r, inPlace("ShrinkTrimmedSrf", "Shrink a trimmed surface's underlying surface to its trims", srf::shrinkTrimmedSrf));
    {
      auto f = inPlace("Flip", "Reverse the normal direction of surfaces", srf::flip);
      f.inputs[0].filter = hasFaces;
      add(r, f);
    }
    add(r, {"ExtendSrf", {}, "Lengthen a surface past the edge nearest a point (removes trims)", "Surface",
            Persona::All, {pt("Point near the edge to extend"), num("Extension length", "50")},
            [](CommandContext& c) {
              auto pv = geom::point(c.point(0)).shape;
              ObjectId best = kNoObject;
              double bd = 1e300;
              for (auto id : c.doc().objectIds()) {
                auto o = c.doc().get(id);
                if (!o || o->kind() != GeomKind::Surface || !c.doc().isVisible(*o)) continue;
                double dd = geom::distance(o->shape, pv);
                if (dd < bd) bd = dd, best = id;
              }
              if (best == kNoObject) throw GeometryError("no surface near that point");
              Object o = *c.doc().get(best);
              o.shape = srf::extendSrf(o.shape, c.point(0), c.number(1));
              o.names = nameFresh(o.shape, nextTag("extend"));
              c.doc().replace(best, o);
              c.created.push_back(best);
            }});
    // ---- second surface set
    {
      InputSpec faces = objs("Faces to extract", hasFaces);
      faces.acceptFaces = true;
      add(r, {"ExtractSrf", {}, "Separate faces from a polysurface or solid", "Surfaces", Persona::All, {faces},
              [](CommandContext& c) {
                std::map<ObjectId, std::vector<TopoDS_Shape>> byObject;
                for (auto id : c.objects(0)) {
                  if (!isFaceRef(id)) throw GeometryError("pick faces (click a face, or type #object.fN)");
                  byObject[refObject(id)].push_back(shapeOfRef(c.doc(), id));
                }
                for (auto& [id, fs] : byObject) {
                  Object src = *c.doc().get(id);
                  auto [rest, out] = srf::extractFaces(src.shape, fs);
                  if (rest.IsNull()) c.doc().remove(id);
                  else {
                    Object o = src;
                    o.shape = rest;
                    o.names = nameFresh(rest, nextTag("extract"));
                    c.doc().replace(id, o);
                  }
                  for (auto& f : out) {
                    Object o = src;
                    o.id = kNoObject;
                    o.shape = f;
                    o.names = nameFresh(f, nextTag("face"));
                    c.created.push_back(c.doc().add(o));
                  }
                }
              }});
    }
    {
      InputSpec faces = objs("Faces or surfaces", hasFaces);
      faces.acceptFaces = true;
      add(r, {"DupFaceBorder", {}, "Copy the borders of faces as curves", "Surfaces", Persona::All, {faces},
              [](CommandContext& c) {
                for (auto& s : c.shapes(0))
                  for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next())
                    for (auto& w : srf::dupFaceBorder(f.Current())) c.addResult({w, {}});
              }});
    }
    add(r, {"ExtrudeSrfToPoint", {}, "Extrude a surface to a point (a closed pyramid or cone)", "Surfaces",
            Persona::All, {srfIn("Surfaces to extrude"), pt("Point to extrude to")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0)) c.addResult(fresh(srf::extrudeSrfToPoint(s, c.point(1)), "srftopt"));
            }});
    add(r, {"ExtrudeSrfTapered", {}, "Extrude flat surfaces with a draft angle", "Surfaces", Persona::All,
            {srfIn("Flat surfaces to extrude"), num("Extrusion distance", "100"), num("Draft angle", "5")},
            [fresh](CommandContext& c) {
              for (auto& s : c.shapes(0))
                c.addResult(fresh(srf::extrudeSrfTapered(s, c.cplane().normal(), c.number(1), c.number(2)), "srftaper"));
            }});
    {
      auto along = [fresh](const char* name, const char* help, InputSpec what) {
        return CommandDef{name, {}, help, "Surfaces", Persona::All, {what, [] {
                                                                       InputSpec p = objs("Path curve", isCurve, 1, false);
                                                                       p.acceptEdges = true;
                                                                       return p;
                                                                     }()},
                          [fresh](CommandContext& c) {
                            auto path = c.shapes(1)[0];
                            for (auto& s : c.shapes(0)) c.addResult(fresh(srf::extrudeAlongCurve(s, path), "along"));
                          }};
      };
      add(r, along("ExtrudeSrfAlongCrv", "Extrude surfaces along a path curve into solids", srfIn("Surfaces to extrude")));
      add(r, along("ExtrudeCrvAlongCrv", "Extrude curves along a path curve", crv("Curves to extrude")));
    }
    add(r, {"Intersect", {}, "Curves and points where objects meet", "Surfaces", Persona::All,
            {objs("Objects to intersect", notEmpty, 2)},
            [](CommandContext& c) {
              for (auto& s : srf::intersect(c.shapes(0))) c.addResult({s, {}});
            }});
    add(r, {"IntersectTwoSets", {}, "Curves and points where objects of one set meet the other", "Surfaces",
            Persona::All, {objs("First set of objects", notEmpty), objs("Second set of objects", notEmpty)},
            [](CommandContext& c) {
              for (auto& s : srf::intersectTwoSets(c.shapes(0), c.shapes(1))) c.addResult({s, {}});
            }});
    add(r, {"Project", {}, "Project curves onto surfaces along the construction plane normal", "Surfaces", Persona::All,
            {crv("Curves to project"), srfIn("Surfaces to project onto")},
            [](CommandContext& c) {
              for (auto& s : srf::project(c.shapes(0), c.shapes(1), c.cplane().normal())) c.addResult({s, {}});
            }});
    add(r, {"Pull", {}, "Pull curves onto a surface along its normals", "Surfaces", Persona::All,
            {crv("Curves to pull"), srfIn("Surface to pull onto", false)},
            [](CommandContext& c) {
              for (auto& s : srf::pull(c.shapes(0), c.shapes(1)[0])) c.addResult({s, {}});
            }});
    for (bool chamfer : {false, true}) {
      add(r, {chamfer ? "ChamferSrf" : "FilletSrf", {},
              chamfer ? "Bevel between two crossing surfaces, trimming them back" : "Round between two crossing surfaces, trimming them back",
              "Surfaces", Persona::All,
              {pt(chamfer ? "Point on the first surface to keep" : "Point on the first surface to keep"),
               pt("Point on the second surface to keep"), num(chamfer ? "Chamfer distance" : "Radius", "5")},
              [chamfer](CommandContext& c) {
                // Find the surfaces under the two picks.
                auto under = [&](const Vec3& p) {
                  auto pv = geom::point(p).shape;
                  ObjectId best = kNoObject;
                  double bd = 1e300;
                  for (auto id : c.doc().objectIds()) {
                    auto o = c.doc().get(id);
                    if (!o || o->kind() != GeomKind::Surface || !c.doc().isVisible(*o)) continue;
                    double dd = geom::distance(o->shape, pv);
                    if (dd < bd) bd = dd, best = id;
                  }
                  if (best == kNoObject) throw GeometryError("no surface at that point");
                  return best;
                };
                ObjectId ia = under(c.point(0)), ib = under(c.point(1));
                if (ia == ib) throw GeometryError("pick two different surfaces");
                auto res = srf::filletSrf(c.doc().get(ia)->shape, c.point(0), c.doc().get(ib)->shape, c.point(1),
                                          c.number(2), chamfer);
                for (auto [id, sh] : {std::pair{ia, res.a}, std::pair{ib, res.b}}) {
                  Object o = *c.doc().get(id);
                  o.shape = sh;
                  o.names = nameFresh(sh, nextTag("filleted"));
                  c.doc().replace(id, o);
                }
                for (auto& f : res.blend) c.addResult({f, nameFresh(f, nextTag(chamfer ? "chamfer" : "fillet"))});
              }});
    }
    // Shown and run by the app (control points need a viewport); here they only explain themselves.
    add(r, {"PointsOn", {}, "Show control points of the selected curves and surfaces (F10)", "Surfaces", Persona::All, {},
            [](CommandContext&) { throw GeometryError("PointsOn works in the app's viewports"); }});
    add(r, {"PointsOff", {}, "Hide control points (F11)", "Surfaces", Persona::All, {},
            [](CommandContext&) { throw GeometryError("PointsOff works in the app's viewports"); }});
    add(r, {"AssignMaterial", {"RenderMaterial"}, "Give objects a render material (see Materials for the list)", "Render",
            Persona::All, {objs("Objects"), text("Material", "Teak wood")},
            [](CommandContext& c) {
              auto* m = findMaterial(c.text(1));
              if (!m) throw GeometryError("no material called \"" + c.text(1) + "\"; type Materials to see the list");
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(id);
                o.userText[kMaterialKey] = m->name;
                c.doc().replace(id, o);
              }
              c.print("Material " + m->name + " on " + std::to_string(c.objects(0).size()) + " object(s)");
            }});
    add(r, {"AssignTexture", {}, "Lay an image (PNG or JPG) on objects from three sides; size is one repeat in mm",
            "Render", Persona::All, {objs("Objects"), text("Image file", ""), num("Size of one repeat (mm)", "1000")},
            [](CommandContext& c) {
              std::string path = c.text(1);
              if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
              if (path.empty()) throw GeometryError("give the image file, or none to take the texture off");
              if (path != "none") {
                if (FILE* f = std::fopen(path.c_str(), "rb")) std::fclose(f);
                else throw GeometryError("cannot open " + path);
              }
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(id);
                if (path == "none") o.userText.erase(kTextureKey);
                else o.userText[kTextureKey] = encodeTexture({path, c.number(2)});
                c.doc().replace(id, o);
              }
            }});
    add(r, {"Materials", {}, "List the built-in render materials", "Render", Persona::All, {},
            [](CommandContext& c) {
              std::string group, line;
              for (auto& m : materialLibrary()) {
                if (m.group != group) {
                  if (!line.empty()) c.print(line);
                  group = m.group;
                  line = group + ": ";
                } else {
                  line += ", ";
                }
                line += m.name;
              }
              if (!line.empty()) c.print(line);
            }});
    for (auto [n, h] : {std::pair{"Zebra", "Zebra stripe analysis in shaded views"}, std::pair{"ZebraOff", "Turn zebra stripes off"},
                        std::pair{"EMap", "Environment map analysis in shaded views"}, std::pair{"EMapOff", "Turn the environment map off"},
                        std::pair{"SetDisplayMode", "Wireframe, Shaded or Rendered for the active view"},
                        std::pair{"CurvatureGraph", "Curvature comb on the selected curves"},
                        std::pair{"CurvatureGraphOff", "Hide curvature combs"},
                        std::pair{"DraftAngleAnalysis", "Colour faces by their draft angle to the construction plane"},
                        std::pair{"CurvatureAnalysis", "Colour surfaces by curvature (give the radius to show red)"},
                        std::pair{"CurvatureAnalysisOff", "Turn curvature colours off"},
                        std::pair{"DraftAngleAnalysisOff", "Turn draft angle colours off"},
                        std::pair{"ShowEdges", "Show naked (open) edges of surfaces and polysurfaces"},
                        std::pair{"ShowEdgesOff", "Hide naked edges"}})
      add(r, {n, {}, h, "Analysis", Persona::All, {}, [](CommandContext&) { throw GeometryError("this works in the app's viewports"); }});
    add(r, {"Fin", {}, "A strip standing out from a surface along a curve on it", "Surfaces", Persona::All,
            {crv("Curve on the surface", 1, false), srfIn("Surface", false), num("Height", "20")},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::fin(c.shapes(0)[0], c.shapes(1)[0], c.number(2)), "fin")); }});
    add(r, {"Ribbon", {}, "A flat strip from a curve and its offset", "Surfaces", Persona::All,
            {crv("Curve", 1, false), num("Offset distance", "20")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::ribbon(c.shapes(0)[0], c.cplane().normal(), c.number(1)), "ribbon"));
            }});
    add(r, {"ChangeDegree", {}, "Change the degree of curves or surfaces", "Surfaces", Persona::All,
            {objs("Curves or surfaces", [](const Object& o) { return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Surface; }),
             num("New degree", "3")},
            [](CommandContext& c) {
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(id);
                o.shape = srf::changeDegree(o.shape, c.integer(1));
                o.names = nameFresh(o.shape, nextTag("degree"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }
            }});
    add(r, {"InsertKnot", {}, "Add a knot to a curve at a point (the shape stays the same)", "Surfaces", Persona::All,
            {objs("Curve", isCurve, 1, false), pt("Point on the curve for the knot")},
            [](CommandContext& c) {
              ObjectId id = c.object(0);
              Object o = *c.doc().get(id);
              o.shape = srf::insertKnot(o.shape, c.point(1));
              o.names = {};
              c.doc().replace(id, o);
              c.created.push_back(id);
            }});
    add(r, {"InterpCrvOnSrf", {}, "A smooth curve through points, lying on a surface", "Surfaces", Persona::All,
            {srfIn("Surface", false), pts("Points on the surface", 2)},
            [](CommandContext& c) { c.addResult({srf::interpCrvOnSrf(c.shapes(0)[0], c.points(1)), {}}); }});
    add(r, {"MergeSrf", {}, "Make two untrimmed surfaces that share an edge into one smooth surface", "Surfaces",
            Persona::All, {srfIn("First surface", false), srfIn("Second surface", false)},
            [](CommandContext& c) {
              ObjectId a = c.object(0), b2 = c.object(1);
              if (a == b2) throw GeometryError("pick two different surfaces");
              Object o = *c.doc().get(a);
              o.shape = srf::mergeSrf(o.shape, c.doc().get(b2)->shape);
              o.names = nameFresh(o.shape, nextTag("merge"));
              c.doc().replace(a, o);
              c.doc().remove(b2);
              c.created.push_back(a);
            }});
    add(r, {"UnrollSrf", {"Unroll"}, "Lay flat, cylindrical or conical surfaces flat on the XY plane, beside them",
            "Surfaces", Persona::All, {srfIn("Surfaces to unroll")},
            [](CommandContext& c) {
              int skipped = 0;
              for (auto& s : c.shapes(0)) {
                // Every face that unrolls exactly, laid in a row to the right of the original, on the ground.
                auto bb = geom::boundingBox(s, true);
                double x = bb.max.x + 20;
                for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
                  TopoDS_Shape f;
                  try {
                    f = srf::unrollSrf(e.Current());
                  } catch (const GeometryError&) {
                    ++skipped;
                    continue;
                  }
                  auto fb = geom::boundingBox(f, true);
                  c.addResult({geom::move({f, {}}, Vec3{x - fb.min.x, bb.min.y - fb.min.y, -fb.min.z}).shape, {}});
                  x += fb.size().x + 20;
                }
              }
              if (skipped) c.print(std::to_string(skipped) + " face(s) could not be unrolled (only flat, cylindrical and conical faces unroll exactly)");
              if (c.created.empty()) throw GeometryError("nothing here unrolls exactly (only flat, cylindrical and conical faces do)");
            }});
    add(r, {"MatchSrf", {}, "Change a surface near its edge so it meets another surface's edge", "Surfaces",
            Persona::All,
            {crv("Untrimmed edge of the surface to change", 1, false), crv("Edge to match", 1, false),
             choice("Continuity", {"Position", "Tangency"}, "Tangency")},
            [ownerOf](CommandContext& c) {
              ObjectId ea = c.object(0), eb = c.object(1);
              if (!isEdgeRef(ea)) throw GeometryError("pick an edge of the surface to change");
              ObjectId id = refObject(ea);
              TopoDS_Shape other = isEdgeRef(eb) ? ownerOf(c, eb) : c.shapes(1)[0];
              Object o = *c.doc().get(id);
              o.shape = srf::matchSrf(c.shapes(0)[0], o.shape, c.shapes(1)[0], other, c.text(2) == "Tangency" ? 1 : 0);
              o.names = nameFresh(o.shape, nextTag("match"));
              c.doc().replace(id, o);
              c.created.push_back(id);
            }});
    auto replaceEach = [](CommandContext& c, std::size_t input, std::function<TopoDS_Shape(const TopoDS_Shape&)> op,
                          const char* tag) {
      for (auto id : c.objects(input)) {
        Object o = *c.doc().get(id);
        o.shape = op(o.shape);
        o.names = nameFresh(o.shape, nextTag(tag));
        c.doc().replace(id, o);
        c.created.push_back(id);
      }
    };
    add(r, {"UntrimAll", {}, "Remove every trim from every face of surfaces and polysurfaces", "Surfaces", Persona::All,
            {srfIn("Surfaces or polysurfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::untrimAll, "untrim"); }});
    add(r, {"RebuildUV", {}, "Rebuild a surface with its own point count in each direction", "Surfaces", Persona::All,
            {objs("Surfaces", [](const Object& o) { return o.kind() == GeomKind::Surface; }), num("U point count", "10"),
             num("V point count", "10"), num("Degree", "3")},
            [replaceEach](CommandContext& c) {
              int u = c.integer(1), v = c.integer(2), d = c.integer(3);
              replaceEach(c, 0, [=](const TopoDS_Shape& s) { return srf::rebuildUV(s, u, v, d); }, "rebuild");
            }});
    add(r, {"RemoveKnot", {}, "Remove the knot of a curve nearest a point", "Surfaces", Persona::All,
            {objs("Curve", isCurve, 1, false), pt("Point near the knot")},
            [](CommandContext& c) {
              ObjectId id = c.object(0);
              Object o = *c.doc().get(id);
              o.shape = srf::removeKnot(o.shape, c.point(1));
              o.names = {};
              c.doc().replace(id, o);
              c.created.push_back(id);
            }});
    for (bool periodic : {true, false})
      add(r, {periodic ? "MakePeriodic" : "MakeNonPeriodic", {},
              periodic ? "Make closed curves smooth all the way round" : "Give closed curves a kink-free fixed seam",
              "Surfaces", Persona::All, {objs("Closed curves", isCurve)},
              [replaceEach, periodic](CommandContext& c) {
                replaceEach(c, 0, [periodic](const TopoDS_Shape& s) { return srf::makePeriodic(s, periodic); }, "periodic");
              }});
    add(r, {"MergeAllEdges", {}, "Merge edges and faces that meet smoothly, so polysurfaces have fewer pieces", "Surfaces",
            Persona::All, {srfIn("Polysurfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::mergeAllEdges, "merged"); }});
    add(r, {"RebuildEdges", {}, "Rebuild edge curves from the trims, to repair badly made models", "Surfaces",
            Persona::All, {srfIn("Surfaces or polysurfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::rebuildEdges, "edges"); }});
    add(r, {"CreateUVCrv", {}, "Lay a surface's trim curves flat on the XY plane in its (u, v) space", "Surfaces",
            Persona::All, {srfIn("Surface", false)},
            [](CommandContext& c) {
              for (auto& w : srf::createUVCrv(c.shapes(0)[0])) c.addResult({w, {}});
            }});
    add(r, {"EvaluateUVPt", {}, "Report the (u, v) parameters of a point on a surface", "Surfaces", Persona::All,
            {srfIn("Surface", false), pt("Point on the surface")},
            [](CommandContext& c) {
              auto [u, v] = srf::evaluateUV(c.shapes(0)[0], c.point(1));
              char buf[96];
              std::snprintf(buf, sizeof buf, "u = %.6g, v = %.6g", u, v);
              c.print(buf);
            }});
    add(r, {"SrfPtGrid", {}, "A surface through a grid of points, given row by row", "Surfaces", Persona::All,
            {num("Number of rows", "3"), pts("Points, row by row", 4)},
            [fresh](CommandContext& c) { c.addResult(fresh(srf::srfPtGrid(c.points(1), c.integer(0)), "ptgrid")); }});
    add(r, {"Heightfield", {}, "A surface from an image's brightness (white is high)", "Surfaces", Persona::All,
            {text("Image file", ""), pt("Corner"), num("Width (mm)", "1000"), num("Depth (mm)", "1000"),
             num("Height for white (mm)", "100"), num("Samples each way", "50")},
            [fresh](CommandContext& c) {
              std::string path = c.text(0);
              if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
              int n = c.integer(5);
              c.addResult(fresh(srf::heightfield(path, c.point(1), c.number(2), c.number(3), c.number(4), n, n), "height"));
            }});
    add(r, {"SrfControlPtGrid", {}, "A surface whose control points are a grid of points, given row by row", "Surfaces",
            Persona::All, {num("Number of rows", "3"), num("Degree", "3"), pts("Control points, row by row", 4)},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::srfControlPtGrid(c.points(2), c.integer(0), c.integer(1)), "ctrlgrid"));
            }});
    add(r, {"Reparameterize", {}, "Set the parameter range (domain) of curves and surfaces", "Surfaces", Persona::All,
            {objs("Curves or surfaces"), choice("Domain", {"Automatic", "Unit", "Custom"}, "Automatic"),
             num("U start", "0"), num("U end", "1"), num("V start", "0"), num("V end", "1")},
            [](CommandContext& c) {
              std::string how = c.text(1);
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(id);
                double u0 = 0, u1 = 1, v0 = 0, v1 = 1;
                if (how == "Automatic") u1 = srf::naturalLength(o.shape, false), v1 = srf::naturalLength(o.shape, true);
                if (how == "Custom") u0 = c.number(2), u1 = c.number(3), v0 = c.number(4), v1 = c.number(5);
                o.shape = srf::reparameterize(o.shape, u0, u1, v0, v1);
                c.doc().replace(id, o);
                c.created.push_back(id);
                c.print("#" + std::to_string(id) + ": u " + fmt(u0) + " to " + fmt(u1) +
                        (TopExp_Explorer(o.shape, TopAbs_FACE).More() ? ", v " + fmt(v0) + " to " + fmt(v1) : ""));
              }
            }});
    add(r, {"ApplyCrv", {}, "Wrap curves drawn on the XY plane onto a surface, reading x and y as its (u, v)", "Surfaces",
            Persona::All, {crv("Curves to apply"), srfIn("Surface", false)},
            [fresh](CommandContext& c) {
              auto s = c.shapes(1)[0];
              for (auto& cv : c.shapes(0)) c.addResult(fresh(srf::applyCrv(cv, s), "applycrv"));
            }});
    add(r, {"CurveThroughSrfControlPt", {}, "Interpolated curve through one row of a surface's control points",
            "Surfaces", Persona::All, {srfIn("Surface", false), pt("Control point in the row"), choice("Direction", {"U", "V"}, "U")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::curveThroughSrfControlPt(c.shapes(0)[0], c.point(1), c.text(2) == "V"), "ctrlrow"));
            }});
    add(r, {"ShrinkTrimmedSrfToEdge", {}, "Cut a trimmed surface's underlying surface down to its trim edges", "Surfaces",
            Persona::All, {srfIn("Trimmed surfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::shrinkTrimmedSrfToEdge, "shrink"); }});
    {
      InputSpec face1 = objs("Face to split", hasFaces, 1, false);
      face1.acceptFaces = true;
      add(r, {"SplitFace", {}, "Split one face of a polysurface with curves seen along the construction plane normal",
              "Surfaces", Persona::All, {face1, crv("Cutting curves")},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isFaceRef(ref)) throw GeometryError("pick a face (click it, or type #object.fN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = srf::splitFace(o.shape, shapeOfRef(c.doc(), ref), c.shapes(1), c.cplane().normal());
                o.names = nameFresh(o.shape, nextTag("splitface"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
      InputSpec edge1 = objs("Edge to split", notEmpty, 1, false);
      edge1.acceptEdges = true;
      add(r, {"SplitEdge", {}, "Split an edge in two at a point", "Surfaces", Persona::All,
              {edge1, pt("Point on the edge")},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick an edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = srf::splitEdge(o.shape, shapeOfRef(c.doc(), ref), c.point(1));
                o.names = nameFresh(o.shape, nextTag("splitedge"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    add(r, {"MergeEdge", {}, "Merge edges that run smoothly along the same faces into single edges", "Surfaces",
            Persona::All, {srfIn("Polysurfaces")},
            [replaceEach](CommandContext& c) { replaceEach(c, 0, srf::mergeEdge, "mergeedge"); }});
    add(r, {"JoinEdge", {}, "Join surfaces whose edges are further apart than the usual tolerance", "Surfaces",
            Persona::All, {objs("Surfaces or polysurfaces to join", hasFaces, 2), num("Join tolerance (mm)", "0.1")},
            [fresh](CommandContext& c) {
              std::vector<TopoDS_Shape> parts = c.shapes(0);
              auto res = srf::joinEdge(parts, c.number(1));
              auto ids = c.objects(0);
              Object o = *c.doc().get(ids[0]);
              o.shape = res;
              o.names = nameFresh(res, nextTag("joinedge"));
              c.doc().replace(ids[0], o);
              for (std::size_t i = 1; i < ids.size(); ++i) c.doc().remove(ids[i]);
              c.created.push_back(ids[0]);
            }});
    add(r, {"Drape", {}, "Lay a surface over the objects below a rectangle, like a sheet dropped on them", "Surfaces",
            Persona::All, {pt("First corner"), pt("Other corner"), num("Samples each way", "40")},
            [fresh](CommandContext& c) {
              std::vector<TopoDS_Shape> targets;
              for (auto id : c.doc().objectIds())
                if (auto o = c.doc().get(id); o && c.doc().isVisible(*o) && TopExp_Explorer(o->shape, TopAbs_FACE).More())
                  targets.push_back(o->shape);
              int n = c.integer(2);
              c.addResult(fresh(srf::drape(targets, c.point(0), c.point(1), c.cplane().normal() * -1.0, n, n), "drape"));
            }});
    add(r, {"FitSrf", {}, "Refit surfaces with fewer control points within a tolerance", "Surfaces", Persona::All,
            {srfIn("Surfaces"), num("Degree", "3"), num("Fitting tolerance (mm)", "0.01")},
            [replaceEach](CommandContext& c) {
              int d = c.integer(1);
              double t = c.number(2);
              replaceEach(c, 0, [=](const TopoDS_Shape& s) { return srf::fitSrf(s, d, t); }, "fit");
            }});
    add(r, {"EdgeContinuity", {}, "Report the gap and the kink along every joined edge", "Surfaces", Persona::All,
            {srfIn("Polysurface", false)},
            [](CommandContext& c) {
              auto gaps = srf::edgeContinuity(c.shapes(0)[0]);
              if (gaps.empty()) {
                c.print("No joined edges between different faces");
                return;
              }
              double gap = 0, kink = 0;
              int smooth = 0;
              for (auto& g : gaps) {
                gap = std::max(gap, g.position), kink = std::max(kink, g.tangentDegrees);
                if (g.tangentDegrees < 1) ++smooth;
              }
              c.print(std::to_string(gaps.size()) + " joined edges: largest gap " + fmt(gap, 4) + " mm, largest kink " +
                      fmt(kink, 2) + " degrees; " + std::to_string(smooth) + (smooth == 1 ? " is" : " are") +
                      " tangent (under 1 degree)");
            }});
    add(r, {"OrientOnSrf", {}, "Copy objects onto a surface, standing on its normal at each picked point", "Surfaces",
            Persona::All, {objs("Objects to orient"), pt("Base point"), srfIn("Surface", false), pts("Points on the surface", 1)},
            [](CommandContext& c) {
              Plane cp = c.cplane();
              gp_Ax3 from(occ::P(c.point(1)), occ::D(cp.normal()), occ::D(cp.xAxis));
              for (auto& p : c.points(3)) {
                auto fr = srf::frameAt(c.shapes(2)[0], p);
                gp_Ax3 to(occ::P(fr.origin), occ::D(fr.normal), occ::D(fr.xAxis));
                gp_Trsf t;
                t.SetDisplacement(from, to);
                for (auto id : c.objects(0))
                  c.created.push_back(applyTransform(c, id, geom::transform(named(c.doc(), id), t), trsfMap(t), "orient"));
              }
            }});
    add(r, {"ArraySrf", {}, "Copies of objects in rows and columns over a surface, following its normal", "Surfaces",
            Persona::All, {objs("Objects to array"), pt("Base point"), srfIn("Surface", false), num("Number in U", "4"),
             num("Number in V", "3")},
            [](CommandContext& c) {
              Plane cp = c.cplane();
              gp_Ax3 from(occ::P(c.point(1)), occ::D(cp.normal()), occ::D(cp.xAxis));
              for (auto& fr : srf::frameGrid(c.shapes(2)[0], c.integer(3), c.integer(4))) {
                gp_Ax3 to(occ::P(fr.origin), occ::D(fr.normal), occ::D(fr.xAxis));
                gp_Trsf t;
                t.SetDisplacement(from, to);
                for (auto id : c.objects(0))
                  c.created.push_back(applyTransform(c, id, geom::transform(named(c.doc(), id), t), trsfMap(t), "arraysrf"));
              }
            }});
    // ---- sixth set
    add(r, {"Silhouette", {}, "Outline curves of objects as seen along the construction plane normal", "Surfaces",
            Persona::All, {srfIn("Objects")},
            [fresh](CommandContext& c) {
              int n = 0;
              for (auto& s : c.shapes(0))
                for (auto& cv : srf::silhouette(s, c.cplane().normal() * -1.0)) c.addResult(fresh(cv, "silhouette")), ++n;
              c.print(std::to_string(n) + " outline curve" + (n == 1 ? "" : "s"));
            }});
    add(r, {"ConnectSrf", {}, "Extend or trim two surfaces so they meet", "Surfaces", Persona::All,
            {srfIn("First surface", false), pt("Point near its edge to extend"), srfIn("Second surface", false),
             pt("Point near its edge to extend")},
            [](CommandContext& c) {
              TopoDS_Shape bOut;
              auto aOut = srf::connectSrf(c.shapes(0)[0], c.point(1), c.shapes(2)[0], c.point(3), bOut);
              for (auto [idx, sh] : {std::pair{0, aOut}, std::pair{2, bOut}}) {
                ObjectId id = c.object(std::size_t(idx));
                Object o = *c.doc().get(id);
                o.shape = sh;
                o.names = nameFresh(sh, nextTag("connect"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }
            }});
    add(r, {"DevLoft", {}, "A developable (unrollable) surface between two rails", "Surfaces", Persona::All,
            {crv("First rail", 1, false), crv("Second rail", 1, false), num("Number of rulings", "24")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::devLoft(c.shapes(0)[0], c.shapes(1)[0], c.integer(2)), "devloft"));
            }});
    add(r, {"FitCurveToSurface", {}, "Fit curves onto a surface so they lie on it", "Surfaces", Persona::All,
            {crv("Curves"), srfIn("Surface", false)},
            [fresh](CommandContext& c) {
              for (auto& cv : c.shapes(0)) c.addResult(fresh(srf::fitCurveToSurface(cv, c.shapes(1)[0]), "fitcrv"));
            }});
    {
      InputSpec edge1 = objs("Surface edge", notEmpty, 1, false);
      edge1.acceptEdges = true;
      add(r, {"SetSurfaceTangent", {}, "Set the direction a surface leaves one of its untrimmed edges", "Surfaces",
              Persona::All, {edge1, pt("Start of tangent direction"), pt("End of tangent direction")},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick a surface edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = srf::setSurfaceTangent(o.shape, shapeOfRef(c.doc(), ref), c.point(2) - c.point(1));
                o.names = nameFresh(o.shape, nextTag("tangent"));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    for (bool relax : {true, false})
      add(r, {relax ? "Squish" : "Smash", {},
              relax ? "Flatten a doubly curved surface, keeping its lengths as close as possible"
                    : "Flatten a surface quickly by laying out its (u, v) lengths",
              "Surfaces", Persona::All, {srfIn("Surface", false)},
              [fresh, relax](CommandContext& c) {
                auto res = srf::flatten(c.shapes(0)[0], relax);
                c.addResult(fresh(res.flat, relax ? "squish" : "smash"));
                c.print("Laid flat on the world XY plane at the origin; lengths change by up to " +
                        fmt(res.worstStretch * 100, 2) + "%");
              }});
    add(r, {"FlattenSrf", {}, "Flat outline curves of a developable surface, laid at the world origin", "Surfaces",
            Persona::All, {srfIn("Surface", false)},
            [fresh](CommandContext& c) {
              auto res = srf::flatten(c.shapes(0)[0], true);
              for (auto& e : res.outline) c.addResult(fresh(e, "flatten"));
              if (res.worstStretch > 0.01)
                c.print("This surface is not developable: lengths change by up to " + fmt(res.worstStretch * 100, 2) +
                        "%. Squish shows the same layout as a surface.");
            }});
    add(r, {"FilletSrfCrv", {}, "Fillet surface between a surface and a curve: tangent to the surface, through the curve",
            "Surfaces", Persona::All, {srfIn("Surface", false), crv("Curve", 1, false), num("Radius", "10")},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::filletSrfCrv(c.shapes(0)[0], c.shapes(1)[0], c.number(2)), "filletcrv"));
            }});
    add(r, {"FilletSrfToRail", {}, "Fillet that leaves the first surface along a rail curve and meets the second",
            "Surfaces", Persona::All, {crv("Rail curve on the first surface", 1, false), srfIn("First surface", false),
             srfIn("Second surface", false)},
            [fresh](CommandContext& c) {
              c.addResult(fresh(srf::filletSrfToRail(c.shapes(0)[0], c.shapes(1)[0], c.shapes(2)[0]), "filletrail"));
            }});
    {
      InputSpec edge1 = objs("Trimmed edge", notEmpty, 1, false);
      edge1.acceptEdges = true;
      add(r, {"RefitTrim", {}, "Rebuild a surface so a trim edge that crosses it becomes an untrimmed edge", "Surfaces",
              Persona::All, {edge1},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick a trimmed edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                double dev = 0;
                o.shape = srf::refitTrim(o.shape, shapeOfRef(c.doc(), ref), dev);
                o.names = nameFresh(o.shape, nextTag("refit"));
                c.doc().replace(id, o);
                c.created.push_back(id);
                c.print("Largest distance between the old and new edge: " + fmt(dev, 4) + " mm");
              }});
      InputSpec edge2 = objs("Edge", notEmpty, 1, false);
      edge2.acceptEdges = true;
      add(r, {"ReplaceEdge", {}, "Remove an edge's trim and trim again from its 3D curve (repairs bad trims)",
              "Surfaces", Persona::All, {edge2},
              [](CommandContext& c) {
                ObjectId ref = c.object(0);
                if (!isEdgeRef(ref)) throw GeometryError("pick an edge (click it, or type #object.eN)");
                ObjectId id = refObject(ref);
                Object o = *c.doc().get(id);
                o.shape = srf::replaceEdge(o.shape, shapeOfRef(c.doc(), ref));
                c.doc().replace(id, o);
                c.created.push_back(id);
              }});
    }
    // ---- space warps
    auto warpEach = [](CommandContext& c, std::size_t input, const srf::Warp& w, bool copy, const char* tag) {
      for (auto id : c.objects(input)) {
        Object o = *c.doc().get(id);
        o.shape = srf::deform(o.shape, w);
        o.names = nameFresh(o.shape, nextTag(tag));
        if (copy) {
          o.id = kNoObject;
          c.created.push_back(c.doc().add(o));
        } else {
          c.doc().replace(id, o);
          c.created.push_back(id);
        }
      }
    };
    add(r, {"FlowAlongSrf", {}, "Move objects from one surface onto another, keeping their place and height on it",
            "Surfaces", Persona::All,
            {objs("Objects to flow"), srfIn("Base surface", false), srfIn("Target surface", false),
             choice("Copy", {"No", "Yes"}, "No")},
            [warpEach](CommandContext& c) {
              warpEach(c, 0, srf::flowAlongSrfWarp(c.shapes(1)[0], c.shapes(2)[0]), c.text(3) == "Yes", "flowsrf");
            }});
    add(r, {"Twist", {}, "Twist objects about an axis, more towards the axis end", "Transform", Persona::All,
            {objs("Objects to twist"), pt("Start of twist axis"), pt("End of twist axis"), num("Twist angle", "90"),
             choice("Copy", {"No", "Yes"}, "No")},
            [warpEach](CommandContext& c) {
              warpEach(c, 0, srf::twistWarp(c.point(1), c.point(2), c.number(3)), c.text(4) == "Yes", "twist");
            }});
    add(r, {"Taper", {}, "Narrow or widen objects along an axis", "Transform", Persona::All,
            {objs("Objects to taper"), pt("Start of taper axis"), pt("End of taper axis"), num("Start distance", "1"),
             num("End distance", "0.5"), choice("Copy", {"No", "Yes"}, "No")},
            [warpEach](CommandContext& c) {
              if (c.number(3) <= 0) throw GeometryError("the start distance must be more than zero");
              warpEach(c, 0, srf::taperWarp(c.point(1), c.point(2), c.number(4) / c.number(3)), c.text(5) == "Yes",
                       "taper");
            }});
    add(r, {"Bend", {}, "Bend objects along a spine into an arc of the given angle", "Transform", Persona::All,
            {objs("Objects to bend"), pt("Start of spine"), pt("End of spine"), num("Bend angle", "90"),
             choice("Copy", {"No", "Yes"}, "No")},
            [warpEach](CommandContext& c) {
              warpEach(c, 0, srf::bendWarp(c.point(1), c.point(2), c.cplane().normal(), c.number(3)),
                       c.text(4) == "Yes", "bend");
            }});
    add(r, {"Flow", {}, "Move objects from a base curve to a target curve, following its bends", "Transform",
            Persona::All,
            {objs("Objects to flow"), crv("Base curve", 1, false), crv("Target curve", 1, false),
             choice("Copy", {"No", "Yes"}, "Yes")},
            [warpEach](CommandContext& c) {
              warpEach(c, 0, srf::flowWarp(c.shapes(1)[0], c.shapes(2)[0], c.cplane().normal()), c.text(3) == "Yes",
                       "flow");
            }});
    add(r, {"Contour", {}, "Section curves through objects at even spacing", "Surfaces", Persona::All,
            {objs("Objects to contour"), pt("Contour plane base point"), pt("Direction perpendicular to the planes"),
             num("Distance between contours", "10")},
            [](CommandContext& c) {
              for (auto& s : c.shapes(0))
                for (auto& sec : srf::contour(s, c.point(1), c.point(2) - c.point(1), c.number(3))) c.addResult({sec, {}});
            }});
  }

  // ---------------------------------------------------------------- BIM elements and levels
  add(r, {"AddLevel", {"NewLevel"}, "Add or move a building level (storey) at an elevation", "BIM", Persona::All,
          {text("Level name", "First floor"), num("Elevation in mm", "3000")},
          [](CommandContext& c) {
            bim::setLevel(c.doc(), c.text(0), c.number(1));
            bim::setCurrentLevel(c.doc(), c.text(0));
          }});
  add(r, {"CurrentLevel", {"SetLevel"}, "Choose the level new walls, slabs and columns go on", "BIM", Persona::All,
          {text("Level name", "Ground floor")},
          [](CommandContext& c) { bim::setCurrentLevel(c.doc(), c.text(0)); }});
  auto bimResult = [](CommandContext& c, const NamedShape& s, const std::string& cls, const std::string& name) {
    ObjectId id = c.addResult(s, name);
    Object o = *c.doc().get(id);
    BimComponent b;
    b.ifcClass = cls;
    b.level = bim::currentLevel(c.doc());
    o.bim = b;
    c.doc().replace(id, o);
    return id;
  };
  add(r, {"Wall", {}, "Wall along points: thickness centred on the line, from the current level up", "BIM", Persona::All,
          {pts("Next point along the wall", 2), num("Thickness", "230"), num("Height", "3000")},
          [bimResult](CommandContext& c) {
            auto p = c.points(0);
            double t = c.number(1), h = c.number(2);
            if (t <= 0 || h <= 0) throw GeometryError("thickness and height must be positive");
            double z0 = bim::elevationOf(c.doc(), bim::currentLevel(c.doc()));
            Vec3 up = c.cplane().normal();
            std::vector<NamedShape> parts;
            for (std::size_t i = 1; i < p.size(); ++i) {
              Vec3 a = p[i - 1] + up * z0, b = p[i] + up * z0;
              Vec3 d = (b - a);
              double len = d.length();
              if (len < 1e-9) continue;
              d = d / len;
              // Lengthen inner joints by half the thickness so corners close.
              double e0 = i > 1 ? t / 2 : 0, e1 = i + 1 < p.size() ? t / 2 : 0;
              Plane pl;
              pl.xAxis = d;
              pl.yAxis = up.cross(d).normalized();
              pl.origin = a - d * e0 - pl.yAxis * (t / 2);
              parts.push_back(geom::boxOnPlane(pl, pl.origin, len + e0 + e1, t, h));
            }
            if (parts.empty()) throw GeometryError("the wall needs two different points");
            NamedShape wall = parts.size() == 1 ? parts[0] : geom::booleanUnion(parts);
            bimResult(c, wall, "IfcWall", "Wall");
          }});
  add(r, {"Slab", {"Floor"}, "Slab from a closed curve, going down from the current level", "BIM", Persona::All,
          {obj1("Closed outline", isClosedCurveObj), num("Thickness", "150")},
          [bimResult](CommandContext& c) {
            double z0 = bim::elevationOf(c.doc(), bim::currentLevel(c.doc()));
            auto face = geom::planarSurface({c.doc().get(c.object(0))->shape});
            BBox b = geom::boundingBox(face.shape);
            Vec3 lift{0, 0, z0 - b.min.z};
            auto placed = geom::move(face, lift);
            bimResult(c, geom::extrude(placed, {0, 0, -c.number(1)}, true), "IfcSlab", "Slab");
          }});
  add(r, {"Column", {}, "Rectangular column centred on a point, from the current level up", "BIM", Persona::All,
          {pt("Centre of column"), num("Width", "300"), num("Depth", "300"), num("Height", "3000")},
          [bimResult](CommandContext& c) {
            double z0 = bim::elevationOf(c.doc(), bim::currentLevel(c.doc()));
            double w = c.number(1), d = c.number(2), h = c.number(3);
            Vec3 p = c.point(0);
            bimResult(c, geom::box({p.x - w / 2, p.y - d / 2, p.z + z0}, {p.x + w / 2, p.y + d / 2, p.z + z0 + h}), "IfcColumn",
                      "Column");
          }});
  add(r, {"ExportIFC", {"IFC"}, "Write the model as an IFC4 file for other BIM software", "BIM", Persona::All,
          {text("IFC file name", "model.ifc")},
          [](CommandContext& c) {
            std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
            auto rep = bim::exportIfc(c.doc(), c.text(0), ids);
            c.resultMessage = "Wrote " + c.text(0) + ": " + std::to_string(rep.elements) + " elements on " +
                              std::to_string(rep.storeys) + " storeys";
          },
          false});

  // ---------------------------------------------------------------- sheets
  {
    InputSpec paper = choice("Paper size", sheets::paperNames(), "A3");
    InputSpec views = choice("Views", {"Standard", "Top", "Front", "Right", "Left", "Back", "Iso"}, "Standard");
    InputSpec proj = choice("Projection", {"First", "Third"}, "First");
    add(r, {"Sheet", {"NewSheet"}, "New drawing sheet with views of the selection (or everything) and a title block",
            "Drawing", Persona::All, {paper, views, proj},
            [](CommandContext& c) {
              auto all = sheets::load(c.doc());
              sheets::Sheet s;
              s.name = "Sheet " + std::to_string(all.size() + 1);
              s.paper = c.text(0);
              s.projection = c.text(2);
              std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
              sheets::layout(s, c.doc(), ids, c.text(1));
              all.push_back(s);
              sheets::save(c.doc(), all);
              std::string scales;
              for (auto& v : s.views) scales += (scales.empty() ? "" : ", ") + v.direction + " 1:" + fmt(v.scale);
              c.resultMessage = s.name + " (" + s.paper + "): " + scales;
            }});
  }
  {
    InputSpec fieldIn = choice("Title block field", sheets::titleFields(), "Title");
    add(r, {"TitleBlock", {"Title"}, "Fill in a title block field for every sheet", "Drawing", Persona::All,
            {fieldIn, text("Value")},
            [](CommandContext& c) { sheets::setTitleValue(c.doc(), c.text(0), c.text(1)); }});
  }
  add(r, {"DeleteSheet", {}, "Remove a drawing sheet by its number", "Drawing", Persona::All, {num("Sheet number", "1")},
          [](CommandContext& c) {
            auto all = sheets::load(c.doc());
            int i = c.integer(0);
            if (i < 1 || i > int(all.size())) throw GeometryError("there is no sheet " + std::to_string(i));
            all.erase(all.begin() + (i - 1));
            sheets::save(c.doc(), all);
          }});
  add(r, {"ExportPDF", {"PDF"}, "Write every drawing sheet to a PDF file", "Drawing", Persona::All,
          {text("PDF file name", "drawing.pdf")},
          [](CommandContext& c) {
            io::exportFile(c.doc(), c.text(0));
            c.resultMessage = "Wrote " + c.text(0);
          },
          false});

  add(r, {"Make2D", {"M2D"}, "Hidden-line 2D drawing of objects, laid on the construction plane", "Drawing",
          Persona::Draft,
          {objs("Objects to draw", hasFaces), choice("View", {"Top", "Front", "Right", "Back", "Left", "Bottom", "Iso"}, "Top"),
           choice("Hidden lines", {"Show", "Hide"}, "Hide")},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> shapes;
            for (auto id : c.objects(0)) shapes.push_back(c.doc().get(id)->shape);
            std::string v = c.text(1);
            Vec3 dir{0, 0, -1}, up{0, 1, 0};
            if (v == "Front") dir = {0, 1, 0}, up = {0, 0, 1};
            else if (v == "Back") dir = {0, -1, 0}, up = {0, 0, 1};
            else if (v == "Right") dir = {-1, 0, 0}, up = {0, 0, 1};
            else if (v == "Left") dir = {1, 0, 0}, up = {0, 0, 1};
            else if (v == "Bottom") dir = {0, 0, 1}, up = {0, 1, 0};
            else if (v == "Iso") dir = Vec3{-1, 1, -1}.normalized(), up = {0, 0, 1};
            auto res = geom::make2D(shapes, dir, up, true);
            // Lay the drawing beside the model so it does not overlap.
            BBox b;
            for (auto& s : shapes) b.add(geom::boundingBox(s));
            const double gap = std::max(10.0, b.size().x * 0.25);
            BBox drawing = geom::boundingBox(res.visible);
            drawing.add(geom::boundingBox(res.hidden));
            Vec3 offset = drawing.valid() ? Vec3{b.max.x + gap - drawing.min.x, b.min.y - drawing.min.y, -drawing.min.z}
                                          : Vec3{};
            Document& d = c.doc();
            LayerId vis = d.addLayer("Make2D::Visible", Color{0, 0, 0});
            LayerId hid = d.addLayer("Make2D::Hidden", Color{140, 140, 140});
            LayerId cur = d.state().currentLayer;
            auto place = [&](const TopoDS_Shape& s, LayerId layer, bool hidden) {
              if (s.IsNull() || !TopExp_Explorer(s, TopAbs_EDGE).More()) return;
              auto moved = geom::move({s, {}}, offset);
              Object o;
              o.shape = moved.shape;
              o.layer = layer;
              if (hidden) {
                DraftingComponent dc;
                dc.linetype = "Hidden";
                o.drafting = dc;
              }
              c.created.push_back(d.add(o));
            };
            place(res.visible, vis, false);
            if (c.text(2) == "Show") place(res.hidden, hid, true);
            d.setCurrentLayer(cur);
          }});
  add(r, {"FlatProfile", {"Flatten", "LayFlat"}, "Copy the largest flat face of each object onto the world XY plane",
          "Fabrication", Persona::Draft, {objs("Objects to lay flat", hasFaces)},
          [](CommandContext& c) {
            double x = 0;
            BBox all = c.doc().boundingBox();
            if (all.valid()) x = all.max.x + 20;
            for (auto id : c.objects(0)) {
              auto prof = geom::flatProfile(c.doc().get(id)->shape);
              BBox b = geom::boundingBox(prof.shape);
              auto placed = geom::move(prof, Vec3{x - b.min.x, -b.min.y, 0});
              c.addResult(placed);
              x += b.size().x + 10;
            }
          }});
  add(r, {"ProjectToCPlane", {"Project"}, "Flatten copies of curves onto the construction plane", "Drawing",
          Persona::Draft, {objs("Curves to flatten", notEmpty)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) c.addResult(geom::flattenToPlane(c.doc().get(id)->shape, c.cplane()));
          }});

  // ---------------------------------------------------------------- analysis
  auto analysis = [&](const char* name, std::vector<std::string> aliases, const char* help,
                      std::function<std::string(const TopoDS_Shape&)> f) {
    add(r, {name, aliases, help, "Analysis", Persona::All, {objs("Objects to measure")},
            [f, name](CommandContext& c) {
              std::ostringstream os;
              for (auto id : c.objects(0)) os << "#" << id << ": " << f(c.doc().get(id)->shape) << "\n";
              c.resultMessage = os.str();
              if (!c.resultMessage.empty()) c.resultMessage.pop_back();
            },
            false});
  };
  analysis("Volume", {"Vol"}, "Volume of closed solids",
           [](const TopoDS_Shape& s) { return fmt(geom::volume(s)) + " mm³"; });
  analysis("Area", {}, "Surface area", [](const TopoDS_Shape& s) { return fmt(geom::area(s)) + " mm²"; });
  analysis("Length", {"Len"}, "Length of curves or edges",
           [](const TopoDS_Shape& s) { return fmt(geom::length(s)) + " mm"; });
  analysis("BoundingBox", {"BBox"}, "Size of the box around objects", [](const TopoDS_Shape& s) {
    auto b = geom::boundingBox(s, true);
    auto z = b.size();
    return fmt(z.x) + " × " + fmt(z.y) + " × " + fmt(z.z) + " mm";
  });
  analysis("What", {"Info"}, "Describe objects", [](const TopoDS_Shape& s) { return geom::describe(s); });
  add(r, {"Distance", {"Dist"}, "Distance between two points", "Analysis", Persona::All,
          {pt("First point"), pt("Second point")},
          [](CommandContext& c) {
            Vec3 d = c.point(1) - c.point(0);
            c.resultMessage = "Distance " + fmt(d.length()) + " mm (dx " + fmt(d.x) + ", dy " + fmt(d.y) + ", dz " + fmt(d.z) + ")";
          },
          false});
  add(r, {"FaceNames", {}, "List the persistent face names of an object", "Analysis", Persona::All,
          {obj1("Object")},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            std::ostringstream os;
            for (std::size_t i = 0; i < o->names.faces.size(); ++i) os << "F" << i + 1 << " = " << o->names.faces[i] << "\n";
            c.resultMessage = os.str();
          },
          false});

  // ---------------------------------------------------------------- document
  add(r, {"Undo", {"U"}, "Undo the last change", "General", Persona::All, {},
          [](CommandContext& c) {
            std::string l = c.doc().undoLabel();
            c.resultMessage = c.doc().undo() ? "Undid " + l : "Nothing to undo";
          },
          false});
  add(r, {"Redo", {}, "Redo the last undone change", "General", Persona::All, {},
          [](CommandContext& c) {
            std::string l = c.doc().redoLabel();
            c.resultMessage = c.doc().redo() ? "Redid " + l : "Nothing to redo";
          },
          false});
  add(r, {"SelAll", {}, "Select every visible object", "General", Persona::All, {},
          [](CommandContext& c) {
            std::vector<ObjectId> ids;
            for (auto id : c.doc().objectIds())
              if (c.doc().isVisible(*c.doc().get(id))) ids.push_back(id);
            c.doc().selectOnly(ids);
          },
          false});
  add(r, {"SelNone", {}, "Clear the selection", "General", Persona::All, {},
          [](CommandContext& c) { c.doc().clearSelection(); }, false});
  add(r, {"Layer", {"La"}, "Make a layer current, creating it if needed", "General", Persona::All,
          {text("Layer name"), text("Colour as #rrggbb", "#000000")},
          [](CommandContext& c) {
            LayerId id = c.doc().addLayer(c.text(0), Color::fromHex(c.text(1)));
            c.doc().setCurrentLayer(id);
          }});
  add(r, {"ChangeLayer", {}, "Move objects to a layer", "General", Persona::All,
          {objs("Objects to move to a layer"), text("Layer name")},
          [](CommandContext& c) {
            // A new layer gets a clear colour of its own; the default light grey vanishes on the grey viewport.
            static const Color palette[] = {{200, 40, 40}, {30, 110, 200}, {30, 150, 60}, {200, 120, 20},
                                            {130, 60, 170}, {20, 150, 150}, {160, 100, 60}, {200, 50, 140}};
            LayerId lid = c.doc().layerByName(c.text(1))
                              ? c.doc().layerByName(c.text(1))->id
                              : c.doc().addLayer(c.text(1), palette[c.doc().state().layers.size() % 8]);
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              o.layer = lid;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"SetName", {"Name"}, "Name an object", "General", Persona::All, {obj1("Object to name"), text("Name")},
          [](CommandContext& c) {
            Object o = *c.doc().get(c.object(0));
            o.name = c.text(1);
            c.doc().replace(o.id, o);
          }});
  add(r, {"SetUserText", {"UserText"}, "Attach a key and value to objects (for schedules and product links)", "General",
          Persona::All, {objs("Objects"), text("Key"), text("Value")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              o.userText[c.text(1)] = c.text(2);
              c.doc().replace(id, o);
            }
          }});

  // ---------------------------------------------------------------- BIM (semantic data; authoring comes later)
  add(r, {"IfcClass", {"BimType"}, "Give objects an IFC building element class", "BIM", Persona::Bim,
          {objs("Objects to classify"),
           choice("IFC class",
                  bim::ifcClasses(),
                  "IfcBuildingElementProxy")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              BimComponent b = o.bim.value_or(BimComponent{});
              b.ifcClass = c.text(1);
              o.bim = b;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"Level", {"Storey"}, "Put objects on a building level", "BIM", Persona::Bim,
          {objs("Objects"), text("Level name", "Ground floor")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              BimComponent b = o.bim.value_or(BimComponent{});
              b.level = c.text(1);
              o.bim = b;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"Material", {}, "Set the material of objects", "BIM", Persona::All, {objs("Objects"), text("Material", "Teak")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              BimComponent b = o.bim.value_or(BimComponent{});
              b.material = c.text(1);
              o.bim = b;
              c.doc().replace(id, o);
            }
          }});
  add(r, {"Schedule", {"BOQ"}, "Quantity schedule by class, level and material", "BIM", Persona::All, {},
          [](CommandContext& c) {
            struct Row { int count = 0; double volume = 0, area = 0; };
            std::map<std::string, Row> rows;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              std::string key = o->bim ? o->bim->ifcClass + " | " + (o->bim->level.empty() ? "-" : o->bim->level) +
                                             " | " + (o->bim->material.empty() ? "-" : o->bim->material)
                                       : std::string("(unclassified) | - | -");
              auto& r = rows[key];
              r.count++;
              if (o->kind() == GeomKind::Solid) r.volume += geom::volume(o->shape);
              if (o->kind() != GeomKind::Curve && o->kind() != GeomKind::Point) r.area += geom::area(o->shape);
            }
            std::ostringstream os;
            os << "Class | Level | Material | Count | Volume m³ | Area m²\n";
            for (auto& [k, v] : rows)
              os << k << " | " << v.count << " | " << fmt(v.volume / 1e9, 4) << " | " << fmt(v.area / 1e6, 3) << "\n";
            c.resultMessage = os.str();
          },
          false});
}

}  // namespace ak
