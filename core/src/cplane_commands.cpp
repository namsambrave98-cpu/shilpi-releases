// CPlane: every way of setting the active view's construction plane, as Rhino offers them.
// The planes themselves are worked out in cplanes.cpp.
#include "command_helpers.hpp"

#include <akriti/cplanes.hpp>
#include <akriti/snapgeom.hpp>

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Surface.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>

#include <cstdio>
#include <TopoDS_Face.hxx>

namespace ak {

using namespace cmdutil;

namespace {

InputSpec keyedAs(InputSpec s, const char* key, std::vector<OptionSpec> options = {}) {
  s.key = key;
  s.options = std::move(options);
  return s;
}

bool anyObject(const Object& o) { return !o.annotation && o.kind() != GeomKind::Empty; }

OptionSpec quiet(const char* name) {
  OptionSpec o = OptionSpec::action(name);
  o.quiet = true;
  return o;
}

std::vector<OptionSpec> mainOptions() {
  std::vector<OptionSpec> o{OptionSpec::toggle("All", false, false)};
  for (const char* n : {"Curve", "Elevation", "Gumball", "Object", "Rotate", "Surface", "Through", "Undo", "Redo", "View", "World", "3Point"})
    o.push_back(OptionSpec::action(n));
  o.push_back(OptionSpec::toggle("Vertical", false, false));
  o.push_back(OptionSpec::toggle("ZAxis", false, false));
  // "CPlane Front" and the like, in scripts and menus.
  for (const char* n : {"Top", "Bottom", "Front", "Back", "Left", "Right"}) o.push_back(quiet(n));
  return o;
}

std::string chosenStandard(const Answers& a) {
  for (const char* n : {"Top", "Bottom", "Front", "Back", "Left", "Right"})
    if (a.on(n)) return n;
  return {};
}

std::optional<InputSpec> nextStep(const Answers& a) {
  if (a.has("at") || a.on("Undo") || a.on("Redo") || a.on("View") || !chosenStandard(a).empty()) return std::nullopt;
  if (a.on("Curve")) {
    if (!a.has("crv")) {
      InputSpec s = obj1("Curve the plane is square to", isCurve);
      s.acceptEdges = true;
      return keyedAs(s, "crv");
    }
    if (!a.has("cpt")) {
      InputSpec s = pt("Point on the curve");
      s.onShape = shapeOfRef(a.doc, a.object("crv"));
      s.rubberBand = false;
      return keyedAs(s, "cpt", {OptionSpec::toggle("Flip", false, false)});
    }
    return std::nullopt;
  }
  if (a.on("Elevation")) {
    if (a.has("elev")) return std::nullopt;
    InputSpec s = pt("How far up: type a distance, or pick a point");
    s.orNumber = true;
    s.alongLine = std::pair<Vec3, Vec3>{a.startCPlane.origin, a.startCPlane.normal()};
    s.from = a.startCPlane.origin;
    return keyedAs(s, "elev");
  }
  if (a.on("Gumball")) return std::nullopt;
  if (a.on("Object")) {
    if (a.has("obj")) return std::nullopt;
    InputSpec s = obj1("Curve, surface or mesh the plane lies on", anyObject);
    s.acceptFaces = true;
    s.acceptEdges = true;
    return keyedAs(s, "obj");
  }
  if (a.on("Rotate")) {
    if (!a.has("a0")) return keyedAs(pt("Start of the axis to turn about"), "a0");
    if (!a.has("a1")) return keyedAs(pt("End of the axis"), "a1");
    if (!a.has("turn")) {
      InputSpec s = pt("Angle in degrees, or the first reference point");
      s.orNumber = true;
      return keyedAs(s, "turn");
    }
    if (a.isPoint("turn") && !a.has("to")) return keyedAs(pt("Second reference point"), "to");
    return std::nullopt;
  }
  if (a.on("Surface")) {
    if (!a.has("srf")) {
      InputSpec s = obj1("Surface the plane touches", hasFaces);
      s.acceptFaces = true;
      return keyedAs(s, "srf");
    }
    if (!a.has("spt")) {
      InputSpec s = pt("Point on the surface");
      TopoDS_Shape on = shapeOfRef(a.doc, a.object("srf"));
      if (a.on("IgnoreTrims")) {
        TopExp_Explorer x(on, TopAbs_FACE);
        if (x.More()) {
          const Handle(Geom_Surface) g = BRep_Tool::Surface(TopoDS::Face(x.Current()));
          double u0, u1, v0, v1;
          g->Bounds(u0, u1, v0, v1);
          // An endless surface keeps its trimmed face: there is nothing to reach beyond it on screen.
          if (!Precision::IsInfinite(u0) && !Precision::IsInfinite(u1) && !Precision::IsInfinite(v0) && !Precision::IsInfinite(v1))
            on = BRepBuilderAPI_MakeFace(g, Precision::Confusion()).Face();
        }
      }
      s.onShape = on;
      s.rubberBand = false;
      return keyedAs(s, "spt", {OptionSpec::toggle("Flip", false, false), OptionSpec::toggle("IgnoreTrims", false, false)});
    }
    return std::nullopt;
  }
  if (a.on("Through")) {
    if (a.has("thru")) return std::nullopt;
    return keyedAs(pt("Point the plane goes through"), "thru");
  }
  if (a.on("World")) {
    if (a.has("world")) return std::nullopt;
    return keyedAs(choice("World plane", {"Top", "Bottom", "Front", "Back", "Left", "Right"}, "Top"), "world");
  }
  if (a.on("3Point") || a.on("Vertical") || a.on("ZAxis")) {
    if (!a.has("o")) return keyedAs(pt("Origin of the plane"), "o", {OptionSpec::toggle("Vertical", false, false), OptionSpec::toggle("ZAxis", false, false)});
    if (a.on("ZAxis")) {
      if (!a.has("z")) return keyedAs(pt("Point on the z axis"), "z");
      return std::nullopt;
    }
    if (!a.has("x")) return keyedAs(pt("Point on the x axis"), "x");
    if (!a.on("Vertical") && !a.has("y")) return keyedAs(pt("Point towards y"), "y");
    return std::nullopt;
  }
  return keyedAs(pt("New construction plane origin", "0,0,0"), "at", mainOptions());
}

// The triangle of a meshed shape nearest a point: its normal.
std::optional<Vec3> meshNormal(const TopoDS_Shape& s, const Vec3& near) {
  std::optional<Vec3> best;
  double d = 1e300;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    TopLoc_Location loc;
    const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(TopoDS::Face(x.Current()), loc);
    if (t.IsNull()) continue;
    for (int i = 1; i <= t->NbTriangles(); ++i) {
      int i1, i2, i3;
      t->Triangle(i).Get(i1, i2, i3);
      const Vec3 p = occ::toVec(t->Node(i1).Transformed(loc.Transformation()));
      const Vec3 q = occ::toVec(t->Node(i2).Transformed(loc.Transformation()));
      const Vec3 r = occ::toVec(t->Node(i3).Transformed(loc.Transformation()));
      const Vec3 n = (q - p).cross(r - p);
      if (n.length() < 1e-18) continue;
      const double away = ((p + q + r) * (1.0 / 3) - near).length();
      if (away < d) d = away, best = n.normalized();
    }
  }
  return best;
}

// The plane of CPlane Object.
Plane planeOnObject(const Answers& a, const Plane& now) {
  const ObjectId ref = a.object("obj");
  const auto o = a.doc.get(refObject(ref));
  if (!o) throw GeometryError("that object is gone");
  const TopoDS_Shape shape = shapeOfRef(a.doc, ref);
  const BBox box = geom::boundingBox(shape);
  const Vec3 near = a.picked(ref).value_or(box.center());
  if (o->kind() == GeomKind::Mesh) {
    if (const auto n = meshNormal(shape, near)) return cplanes::fromNormal(near, *n);
    throw GeometryError("that mesh has no face to lie on");
  }
  TopExp_Explorer face(shape, TopAbs_FACE);
  if (face.More()) {
    if (auto p = drafting::planeOf(shape, now)) return *p;  // one flat face
    const auto f = srf::frameAt(shape, near);
    Plane q = cplanes::fromNormal(f.origin, f.normal);
    return q;
  }
  // A curve. A circle or an arc puts the origin at its centre.
  std::optional<Vec3> centre;
  int edges = 0;
  for (TopExp_Explorer x(shape, TopAbs_EDGE); x.More(); x.Next(), ++edges) centre = snapgeom::centre(x.Current());
  if (edges != 1) centre.reset();
  if (auto p = drafting::planeOf(shape, now)) {
    if (centre) p->origin = *centre;
    return *p;
  }
  // A straight line, or a curve that is not flat: square to it at its start.
  TopExp_Explorer x(shape, TopAbs_EDGE);
  if (!x.More()) throw GeometryError("a construction plane cannot lie on that object");
  BRepAdaptor_Curve c(TopoDS::Edge(x.Current()));
  gp_Pnt at;
  gp_Vec along;
  c.D1(c.FirstParameter(), at, along);
  if (along.Magnitude() < 1e-12) throw GeometryError("a construction plane cannot lie on that object");
  const Vec3 origin = occ::toVec(at), t = Vec3{along.X(), along.Y(), along.Z()}.normalized();
  if (c.GetType() == GeomAbs_Line) {  // the plane holds the line: x along it
    Vec3 n = now.normal() - t * now.normal().dot(t);
    if (n.length() < 1e-9) return cplanes::fromNormal(origin, t);
    n = n.normalized();
    return Plane{origin, t, n.cross(t).normalized()};
  }
  return cplanes::fromNormal(origin, t);
}

void set(CommandContext& c) {
  const Answers a = c.a();
  const Plane now = a.startCPlane;
  c.cplaneEverywhere = a.on("All");
  if (a.on("Undo")) return void(c.cplaneStep = -1);
  if (a.on("Redo")) return void(c.cplaneStep = 1);
  if (const std::string s = chosenStandard(a); !s.empty()) return c.setCPlane(*cplanes::standard(s));
  if (a.has("world")) return c.setCPlane(*cplanes::standard(a.text("world")));
  if (a.on("View")) {
    Plane p = a.view.screen;
    p.origin = now.origin;
    return c.setCPlane(p);
  }
  if (a.on("Gumball")) {
    if (!a.view.gumball) throw GeometryError("select an object first, so that the gumball shows");
    return c.setCPlane(*a.view.gumball);
  }
  if (a.has("crv")) {
    const TopoDS_Shape curve = shapeOfRef(a.doc, a.object("crv"));
    const Vec3 at = geom::closestPoint(curve, a.point("cpt"));
    const auto t = snapgeom::tangentsAt(curve, at, 1e-2);
    if (t.empty()) throw GeometryError("the curve has no direction there");
    return c.setCPlane(cplanes::fromNormal(at, a.on("Flip") ? t.front() * -1.0 : t.front()));
  }
  if (a.has("elev")) return c.setCPlane(a.isNumber("elev") ? cplanes::elevated(now, a.number("elev")) : cplanes::through(now, a.point("elev")));
  if (a.has("obj")) return c.setCPlane(planeOnObject(a, now));
  if (a.has("turn")) {
    const Vec3 p0 = a.point("a0"), p1 = a.point("a1");
    if ((p1 - p0).length() < 1e-9) throw GeometryError("the two points of the axis are the same");
    double deg = 0;
    if (a.isNumber("turn")) deg = a.number("turn");
    else {
      const Vec3 axis = (p1 - p0).normalized();
      auto flat = [&](const Vec3& p) { return (p - p0) - axis * (p - p0).dot(axis); };
      const Vec3 u = flat(a.point("turn")), v = flat(a.point("to"));
      if (u.length() < 1e-9 || v.length() < 1e-9) throw GeometryError("pick reference points away from the axis");
      deg = std::atan2(u.cross(v).dot(axis), u.dot(v)) * 180 / kPi;
    }
    return c.setCPlane(cplanes::rotated(now, p0, p1, deg));
  }
  if (a.has("spt")) {
    const TopoDS_Shape surface = shapeOfRef(a.doc, a.object("srf"));
    const auto f = srf::frameAt(surface, a.point("spt"));
    Plane p{f.origin, f.xAxis, f.normal.cross(f.xAxis).normalized()};
    return c.setCPlane(a.on("Flip") ? cplanes::flipped(p) : p);
  }
  if (a.has("thru")) return c.setCPlane(cplanes::through(now, a.point("thru")));
  if (a.has("o")) {
    const Vec3 o = a.point("o");
    if (a.has("z")) {
      if (auto p = cplanes::zAxis(o, a.point("z"))) return c.setCPlane(*p);
      throw GeometryError("the z point is on the origin");
    }
    if (a.on("Vertical")) {
      if (auto p = cplanes::vertical(now, o, a.point("x"))) return c.setCPlane(*p);
      throw GeometryError("the x point is straight above the origin");
    }
    return c.setCPlane(drafting::plane3Pt(o, a.point("x"), a.point("y")));
  }
  Plane p = now;
  p.origin = a.point("at", now.origin);
  c.setCPlane(p);
}

}  // namespace

void registerCPlaneCommands(CommandRegistry& r) {
  CommandDef d;
  d.name = "CPlane";
  d.aliases = {"CP0"};
  d.help = "Set the active view's construction plane: an origin, an object, a surface, a curve, three points, the view and more";
  d.group = "View";
  d.inputs = {pt("New construction plane origin", "0,0,0")};
  d.next = nextStep;
  d.run = set;
  d.modifiesDocument = false;
  r.add(std::move(d));

  // GumballRelocate: a new place for the gumball, and optionally new directions.
  CommandDef g;
  g.name = "GumballRelocate";
  g.help = "Move the gumball without its objects: a new origin, then points for x and y (Enter keeps the directions)";
  g.group = "View";
  g.inputs = {pt("New gumball origin")};
  g.next = [](const Answers& a) -> std::optional<InputSpec> {
    if (!a.has("o")) return keyedAs(pt("New gumball origin"), "o");
    // Enter answers with the origin itself, which keeps the present directions.
    auto again = [&](const char* prompt) {
      const Vec3 d = a.point("o") - a.cplane.origin;
      char b[96];
      std::snprintf(b, sizeof b, "%.12g,%.12g,%.12g", d.dot(a.cplane.xAxis), d.dot(a.cplane.yAxis), d.dot(a.cplane.normal()));
      InputSpec s = pt(prompt, b);
      s.from = a.point("o");
      return s;
    };
    if (!a.has("x")) return keyedAs(again("Point for the x direction"), "x");
    if ((a.point("x") - a.point("o")).length() < 1e-9) return std::nullopt;
    if (!a.has("y")) return keyedAs(pt("Point for the y direction"), "y");
    return std::nullopt;
  };
  g.run = [](CommandContext& c) {
    const Answers a = c.a();
    const Vec3 o = a.point("o");
    Plane p{o, {0, 0, 0}, {0, 0, 0}};  // no axes: keep the present ones
    if (a.has("y")) p = drafting::plane3Pt(o, a.point("x"), a.point("y"));
    c.gumball = p;
  };
  g.modifiesDocument = false;
  r.add(std::move(g));
}

}  // namespace ak
