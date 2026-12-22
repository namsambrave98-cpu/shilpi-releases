// Built-in node types for the parametric graph.
#include <akriti/geometry.hpp>
#include <akriti/graph.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <GCPnts_UniformAbscissa.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>

namespace ak::graph {

namespace {

PortSpec num(const char* n, double d) { return {n, PortType::Number, Value(d)}; }
PortSpec pt(const char* n, Vec3 d = {}) { return {n, PortType::Point, Value(d)}; }
PortSpec shp(const char* n) { return {n, PortType::Shape, {}}; }
PortSpec txt(const char* n, const char* d = "") { return {n, PortType::Text, Value(std::string(d))}; }

const NamedShape& needShape(const EvalContext& c, int i) {
  auto* s = c.inputs[i].shape();
  if (!s) throw GeometryError("input '" + std::string(i == 0 ? "first" : "second") + "' needs a shape");
  return *s;
}

// Every shape in an input that may be one shape or a list of them.
std::vector<NamedShape> shapesOf(const Value& v) {
  std::vector<NamedShape> out;
  if (auto* l = std::get_if<List>(&v.v)) {
    for (auto& x : *l)
      for (auto& s : shapesOf(x)) out.push_back(s);
  } else if (auto* s = v.shape()) {
    out.push_back(*s);
  }
  return out;
}
std::vector<TopoDS_Shape> rawShapes(const Value& v) {
  std::vector<TopoDS_Shape> out;
  for (auto& s : shapesOf(v)) out.push_back(s.shape);
  return out;
}
std::vector<Vec3> pointsOf(const Value& v) {
  std::vector<Vec3> out;
  if (auto* l = std::get_if<List>(&v.v)) {
    for (auto& x : *l)
      for (auto& p : pointsOf(x)) out.push_back(p);
  } else if (std::holds_alternative<Vec3>(v.v)) {
    out.push_back(v.point());
  }
  return out;
}
NamedShape fresh(const TopoDS_Shape& s) { return NamedShape{s, {}}; }

Plane at(const Vec3& o) {
  Plane p = Plane::worldXY();
  p.origin = o;
  return p;
}

}  // namespace

void registerBuiltinNodes(NodeLibrary& lib) {
  // ---- inputs
  lib.add({"Number", "Inputs", "A number slider", {num("value", 10)}, {num("value", 0)},
           [](EvalContext& c) { c.outputs[0] = c.inputs[0].number(); }});
  lib.add({"Point", "Inputs", "A point from x, y and z", {num("x", 0), num("y", 0), num("z", 0)}, {pt("point")},
           [](EvalContext& c) { c.outputs[0] = Vec3{c.inputs[0].number(), c.inputs[1].number(), c.inputs[2].number()}; }});
  lib.add({"Text", "Inputs", "A piece of text", {txt("text", "label")}, {txt("text")},
           [](EvalContext& c) { c.outputs[0] = c.inputs[0].text(); }});
  lib.add({"Series", "Inputs", "Numbers start, start+step, ... (count of them)",
           {num("start", 0), num("step", 100), num("count", 5)}, {num("numbers", 0)},
           [](EvalContext& c) {
             List l;
             int n = std::max(0, int(std::lround(c.inputs[2].number())));
             for (int i = 0; i < n; ++i) l.push_back(c.inputs[0].number() + i * c.inputs[1].number());
             c.outputs[0] = l;
           },
           false});

  // ---- maths
  auto binary = [&](const char* name, const char* help, double (*f)(double, double)) {
    lib.add({name, "Maths", help, {num("a", 0), num("b", 0)}, {num("result", 0)},
             [f](EvalContext& c) { c.outputs[0] = f(c.inputs[0].number(), c.inputs[1].number()); }});
  };
  binary("Add", "a + b", [](double a, double b) { return a + b; });
  binary("Subtract", "a - b", [](double a, double b) { return a - b; });
  binary("Multiply", "a × b", [](double a, double b) { return a * b; });
  binary("Divide", "a ÷ b", [](double a, double b) { return b != 0 ? a / b : 0.0; });
  lib.add({"Vector", "Maths", "Point plus (dx, dy, dz)", {pt("point"), num("dx", 0), num("dy", 0), num("dz", 0)}, {pt("point")},
           [](EvalContext& c) {
             c.outputs[0] = c.inputs[0].point() + Vec3{c.inputs[1].number(), c.inputs[2].number(), c.inputs[3].number()};
           }});

  // ---- curves
  lib.add({"Rectangle", "Curves", "Rectangle on the XY plane from a corner, width and height",
           {pt("corner"), num("width", 400), num("height", 200)}, {shp("curve")},
           [](EvalContext& c) {
             Vec3 a = c.inputs[0].point();
             c.outputs[0] = geom::rectangle(Plane::worldXY(), a, a + Vec3{c.inputs[1].number(), c.inputs[2].number(), 0});
           }});
  lib.add({"Circle", "Curves", "Circle on the XY plane", {pt("centre"), num("radius", 50)}, {shp("curve")},
           [](EvalContext& c) { c.outputs[0] = geom::circle(at(c.inputs[0].point()), c.inputs[1].number()); }});
  lib.add({"Line", "Curves", "Line between two points", {pt("start"), pt("end", {100, 0, 0})}, {shp("curve")},
           [](EvalContext& c) { c.outputs[0] = geom::line(c.inputs[0].point(), c.inputs[1].point()); }});
  lib.add({"Offset curve", "Curves", "Offset a flat curve", {shp("curve"), num("distance", 10)}, {shp("curve")},
           [](EvalContext& c) { c.outputs[0] = geom::offsetCurve(needShape(c, 0).shape, c.inputs[1].number(), Plane::worldXY()); }});

  // ---- solids
  lib.add({"Box", "Solids", "Box from a corner and its sizes",
           {pt("corner"), num("x size", 600), num("y size", 400), num("z size", 18)}, {shp("box")},
           [](EvalContext& c) {
             Vec3 a = c.inputs[0].point();
             c.outputs[0] = geom::box(a, a + Vec3{c.inputs[1].number(), c.inputs[2].number(), c.inputs[3].number()});
           }});
  lib.add({"Cylinder", "Solids", "Cylinder standing on its base point", {pt("base"), num("radius", 10), num("height", 50)},
           {shp("cylinder")},
           [](EvalContext& c) { c.outputs[0] = geom::cylinder(at(c.inputs[0].point()), c.inputs[1].number(), c.inputs[2].number()); }});
  lib.add({"Sphere", "Solids", "Sphere", {pt("centre"), num("radius", 25)}, {shp("sphere")},
           [](EvalContext& c) { c.outputs[0] = geom::sphere(c.inputs[0].point(), c.inputs[1].number()); }});
  lib.add({"Extrude", "Solids", "Extrude a curve or surface straight up", {shp("profile"), num("height", 18)}, {shp("solid")},
           [](EvalContext& c) { c.outputs[0] = geom::extrude(needShape(c, 0), {0, 0, c.inputs[1].number()}, true); }});
  lib.add({"Union", "Solid tools", "Join two solids", {shp("a"), shp("b")}, {shp("result")},
           [](EvalContext& c) { c.outputs[0] = geom::booleanUnion({needShape(c, 0), needShape(c, 1)}); }});
  lib.add({"Difference", "Solid tools", "Cut b (one shape or a list) out of a",
           {shp("a"), {"b", PortType::Shape, {}}}, {shp("result")},
           [](EvalContext& c) {
             std::vector<NamedShape> tools;
             if (auto* l = std::get_if<List>(&c.inputs[1].v)) {
               for (auto& v : *l)
                 if (auto* s = v.shape()) tools.push_back(*s);
             } else if (auto* s = c.inputs[1].shape()) {
               tools.push_back(*s);
             }
             if (tools.empty()) throw GeometryError("nothing to cut with");
             c.outputs[0] = geom::booleanDifference(needShape(c, 0), tools);
           },
           false});
  lib.add({"Fillet", "Solid tools", "Round every edge", {shp("solid"), num("radius", 1)}, {shp("solid")},
           [](EvalContext& c) { c.outputs[0] = geom::fillet(needShape(c, 0), c.inputs[1].number()); }});
  lib.add({"Move", "Transform", "Move a shape by (dx, dy, dz)", {shp("shape"), num("dx", 0), num("dy", 0), num("dz", 0)},
           {shp("shape")},
           [](EvalContext& c) {
             c.outputs[0] = geom::move(needShape(c, 0), {c.inputs[1].number(), c.inputs[2].number(), c.inputs[3].number()});
           }});
  lib.add({"Rotate", "Transform", "Rotate about a vertical axis through a point", {shp("shape"), pt("centre"), num("angle", 90)},
           {shp("shape")},
           [](EvalContext& c) { c.outputs[0] = geom::rotate(needShape(c, 0), c.inputs[1].point(), {0, 0, 1}, c.inputs[2].number()); }});
  lib.add({"Linear array", "Transform", "Copies of a shape spaced by (dx, dy, dz)",
           {shp("shape"), num("count", 4), num("dx", 200), num("dy", 0), num("dz", 0)}, {shp("shapes")},
           [](EvalContext& c) {
             List l;
             int n = std::max(1, int(std::lround(c.inputs[1].number())));
             Vec3 d{c.inputs[2].number(), c.inputs[3].number(), c.inputs[4].number()};
             for (int i = 0; i < n; ++i) l.push_back(geom::move(needShape(c, 0), d * double(i)));
             c.outputs[0] = l;
           },
           false});


  // ---- surfaces (names follow the Grasshopper components they stand in for)
  lib.add({"Loft", "Surface", "Surface through a list of section curves", {shp("curves")}, {shp("surface")},
           [](EvalContext& c) {
             auto sec = shapesOf(c.inputs[0]);
             if (sec.size() < 2) throw GeometryError("Loft needs two or more curves");
             c.outputs[0] = geom::loft(sec);
           },
           false});
  lib.add({"Sweep2", "Surface", "Sections swept along two rails", {shp("rail A"), shp("rail B"), shp("sections")},
           {shp("surface")},
           [](EvalContext& c) {
             c.outputs[0] = fresh(srf::sweep2(needShape(c, 0).shape, needShape(c, 1).shape, rawShapes(c.inputs[2]), false));
           },
           false});
  lib.add({"Edge Surface", "Surface", "Surface from 2, 3 or 4 edge curves", {shp("edges")}, {shp("surface")},
           [](EvalContext& c) { c.outputs[0] = fresh(srf::edgeSrf(rawShapes(c.inputs[0]))); }, false});
  lib.add({"Network Surface", "Surface", "Surface through curves in two directions", {shp("curves")}, {shp("surface")},
           [](EvalContext& c) { c.outputs[0] = fresh(srf::networkSrf(rawShapes(c.inputs[0]))); }, false});
  lib.add({"Patch", "Surface", "Surface fitted through curves and points", {shp("curves"), num("spans", 10)},
           {shp("surface")},
           [](EvalContext& c) {
             auto in = rawShapes(c.inputs[0]);
             c.outputs[0] = fresh(srf::patch(in, int(std::lround(c.inputs[1].number()))));
           },
           false});
  lib.add({"4Point Surface", "Surface", "Surface from 3 or 4 corner points", {pt("points")}, {shp("surface")},
           [](EvalContext& c) { c.outputs[0] = fresh(srf::srfPt(pointsOf(c.inputs[0]))); }, false});
  lib.add({"Extrude Point", "Surface", "Extrude a curve to a point", {shp("curve"), pt("point", {0, 0, 100})},
           {shp("surface")},
           [](EvalContext& c) { c.outputs[0] = fresh(srf::extrudeCrvToPoint(needShape(c, 0).shape, c.inputs[1].point(), false)); }});
  lib.add({"Contour", "Intersect", "Section curves at even spacing along Z", {shp("shape"), num("distance", 10)},
           {shp("curves")},
           [](EvalContext& c) {
             List l;
             auto bb = geom::boundingBox(needShape(c, 0).shape, true);
             for (auto& s : srf::contour(needShape(c, 0).shape, {0, 0, bb.min.z}, {0, 0, 1}, c.inputs[1].number()))
               l.push_back(fresh(s));
             c.outputs[0] = l;
           }});
  lib.add({"Interpolate", "Curves", "Smooth curve through a list of points", {pt("points")}, {shp("curve")},
           [](EvalContext& c) {
             auto p = pointsOf(c.inputs[0]);
             if (p.size() < 2) throw GeometryError("Interpolate needs two or more points");
             c.outputs[0] = geom::interpCurve(p);
           },
           false});
  lib.add({"Divide Curve", "Curves", "Points dividing a curve into equal lengths", {shp("curve"), num("count", 10)},
           {pt("points")},
           [](EvalContext& c) {
             const TopoDS_Shape& s = needShape(c, 0).shape;
             BRepBuilderAPI_MakeWire mw;
             for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) mw.Add(TopoDS::Edge(e.Current()));
             if (!mw.IsDone()) throw GeometryError("Divide Curve needs a curve");
             BRepAdaptor_CompCurve cc(mw.Wire());
             int n = std::max(1, int(std::lround(c.inputs[1].number())));
             GCPnts_UniformAbscissa ua(cc, n + 1);
             if (!ua.IsDone()) throw GeometryError("could not divide the curve");
             List l;
             for (int i = 1; i <= ua.NbPoints(); ++i) {
               gp_Pnt q = cc.Value(ua.Parameter(i));
               l.push_back(Vec3{q.X(), q.Y(), q.Z()});
             }
             c.outputs[0] = l;
           }});

  // ---- analysis and fabrication
  lib.add({"Volume", "Analysis", "Volume in mm³", {shp("solid")}, {num("volume", 0)},
           [](EvalContext& c) { c.outputs[0] = geom::volume(needShape(c, 0).shape); }});
  lib.add({"Area", "Analysis", "Area in mm²", {shp("shape")}, {num("area", 0)},
           [](EvalContext& c) { c.outputs[0] = geom::area(needShape(c, 0).shape); }});
  lib.add({"Flat profile", "Fabrication", "Largest flat face laid on XY", {shp("solid")}, {shp("profile")},
           [](EvalContext& c) { c.outputs[0] = geom::flatProfile(needShape(c, 0).shape); }});

  // ---- scripting (evaluated by the graph through its Python hook)
  NodeType py{"Python", "Scripting", "Python script: inputs x, y, z; set the output variables (a by default)", {}, {}, nullptr,
              false};
  lib.add(py);
}

}  // namespace ak::graph
