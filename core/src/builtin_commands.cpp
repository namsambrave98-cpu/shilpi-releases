// The built-in command set. Names follow the habits of NURBS modellers people
// already know (Box, ExtrudeCrv, BooleanDifference, FilletEdge ...) because
// typed commands are muscle memory; the implementation is Akriti's own.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <TopExp_Explorer.hxx>

#include <cmath>
#include <iomanip>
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
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::move(named(c.doc(), id), d));
              c.created.push_back(id);
            }
          }});
  add(r, {"Copy", {"Co", "CP"}, "Copy objects from one point to another", "Transform", Persona::All,
          {objs("Objects to copy"), pt("Point to copy from"), pt("Point to copy to")},
          [](CommandContext& c) {
            Vec3 d = c.point(2) - c.point(1);
            for (auto id : c.objects(0)) {
              auto src = c.doc().get(id);
              Object o = *src;
              o.id = kNoObject;
              auto moved = geom::move({src->shape, src->names}, d);
              o.shape = moved.shape;
              o.names = nameFresh(moved.shape, nextTag("copy"));
              c.created.push_back(c.doc().add(o));
            }
          }});
  add(r, {"Rotate", {"Ro"}, "Rotate objects about a centre on the construction plane", "Transform", Persona::All,
          {objs("Objects to rotate"), pt("Centre of rotation"), num("Angle in degrees", "90")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::rotate(named(c.doc(), id), c.point(1), c.cplane().normal(), c.number(2)));
              c.created.push_back(id);
            }
          }});
  add(r, {"Scale", {"Sc"}, "Scale objects equally in all directions", "Transform", Persona::All,
          {objs("Objects to scale"), pt("Origin point"), num("Scale factor", "2")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::scale(named(c.doc(), id), c.point(1), c.number(2)));
              c.created.push_back(id);
            }
          }});
  add(r, {"Scale1D", {}, "Scale objects along the construction plane x axis", "Transform", Persona::All,
          {objs("Objects to scale"), pt("Origin point"), num("Scale factor", "2")},
          [](CommandContext& c) {
            const Plane& cp = c.cplane();
            double f = c.number(2);
            Vec3 fx{1 + (f - 1) * std::abs(cp.xAxis.x), 1 + (f - 1) * std::abs(cp.xAxis.y), 1 + (f - 1) * std::abs(cp.xAxis.z)};
            for (auto id : c.objects(0)) {
              replaceGeometry(c, id, geom::scaleNonUniform(named(c.doc(), id), c.point(1), fx));
              c.created.push_back(id);
            }
          }});
  add(r, {"Mirror", {"Mi"}, "Mirror objects across a line on the construction plane", "Transform", Persona::All,
          {objs("Objects to mirror"), pt("Start of mirror line"), pt("End of mirror line"),
           choice("Keep the originals", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            Vec3 a = c.point(1), b = c.point(2);
            Vec3 n = (b - a).cross(c.cplane().normal()).normalized();
            if (n.length() < 0.5) throw GeometryError("the mirror line needs two different points");
            bool keep = c.text(3) == "Yes";
            for (auto id : c.objects(0)) {
              auto src = c.doc().get(id);
              auto res = geom::mirror({src->shape, src->names}, a, n);
              if (keep) {
                Object o = *src;
                o.id = kNoObject;
                o.shape = res.shape;
                o.names = nameFresh(res.shape, nextTag("mirror"));
                c.created.push_back(c.doc().add(o));
              } else {
                replaceGeometry(c, id, res);
                c.created.push_back(id);
              }
            }
          }});
  add(r, {"ArrayLinear", {"Array"}, "Copies spaced along a direction", "Transform", Persona::All,
          {objs("Objects to array"), num("Number of items", "3"), pt("First reference point"), pt("Second reference point")},
          [](CommandContext& c) {
            int n = c.integer(1);
            Vec3 step = c.point(3) - c.point(2);
            for (auto id : c.objects(0)) {
              auto src = c.doc().get(id);
              for (int i = 1; i < n; ++i) {
                Object o = *src;
                o.id = kNoObject;
                auto moved = geom::move({src->shape, src->names}, step * double(i));
                o.shape = moved.shape;
                o.names = nameFresh(moved.shape, nextTag("array"));
                c.created.push_back(c.doc().add(o));
              }
            }
          }});
  add(r, {"ArrayPolar", {}, "Copies rotated around a centre", "Transform", Persona::All,
          {objs("Objects to array"), pt("Centre of polar array"), num("Number of items", "6"), num("Angle to fill", "360")},
          [](CommandContext& c) {
            int n = c.integer(2);
            double fill = c.number(3);
            double step = std::abs(std::abs(fill) - 360.0) < 1e-9 ? fill / n : fill / std::max(1, n - 1);
            for (auto id : c.objects(0)) {
              auto src = c.doc().get(id);
              for (int i = 1; i < n; ++i) {
                Object o = *src;
                o.id = kNoObject;
                auto rot = geom::rotate({src->shape, src->names}, c.point(1), c.cplane().normal(), step * i);
                o.shape = rot.shape;
                o.names = nameFresh(rot.shape, nextTag("array"));
                c.created.push_back(c.doc().add(o));
              }
            }
          }});
  add(r, {"Delete", {"Del", "Erase"}, "Delete objects", "General", Persona::All, {objs("Objects to delete")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) c.doc().remove(id);
          }});

  // ---------------------------------------------------------------- drawing and fabrication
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
            LayerId lid = c.doc().addLayer(c.text(1));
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
                  {"IfcWall", "IfcSlab", "IfcColumn", "IfcBeam", "IfcDoor", "IfcWindow", "IfcRoof", "IfcStair",
                   "IfcRailing", "IfcFurniture", "IfcPipeSegment", "IfcDuctSegment", "IfcPlate", "IfcMember",
                   "IfcBuildingElementProxy"},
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
