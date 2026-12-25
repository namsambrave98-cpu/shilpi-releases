// Checking NURBS geometry, and two small edits: InsertKink, SetPt, Check, SelBadObjects,
// ExtractBadSrf and List. The rest of NURBS editing is in nurbs_edit_commands.cpp.
#include <akriti/commands.hpp>
#include <akriti/mesh.hpp>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "command_helpers.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <cstdio>
#include <sstream>

namespace ak {

using namespace cmdutil;

namespace {

// The curve of a one-edge curve object as an exact B-spline (a copy).
Handle(Geom_BSplineCurve) curveOf(const TopoDS_Shape& s) {
  int edges = 0;
  TopoDS_Edge edge;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) edge = TopoDS::Edge(e.Current()), ++edges;
  if (edges != 1) throw GeometryError("this works on a single curve; Explode a polycurve or Rebuild it first");
  double a, b;
  Handle(Geom_Curve) c = BRep_Tool::Curve(edge, a, b);
  if (c.IsNull()) throw GeometryError("the curve has no geometry");
  Handle(Geom_BSplineCurve) bs = Handle(Geom_BSplineCurve)::DownCast(c);
  if (!bs.IsNull() && std::abs(bs->FirstParameter() - a) < 1e-12 && std::abs(bs->LastParameter() - b) < 1e-12)
    bs = Handle(Geom_BSplineCurve)::DownCast(bs->Copy());
  else if (c->IsPeriodic() && std::abs(b - a - c->Period()) < 1e-9)
    bs = GeomConvert::CurveToBSplineCurve(c);
  else
    bs = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, a, b));
  if (edge.Orientation() == TopAbs_REVERSED) bs->Reverse();
  return bs;
}

double paramNear(const Handle(Geom_BSplineCurve)& c, const Vec3& p) {
  GeomAPI_ProjectPointOnCurve pr(ak::occ::P(p), c);
  if (pr.NbPoints() == 0) throw GeometryError("no point of the curve there");
  return pr.LowerDistanceParameter();
}

void setCurve(CommandContext& c, ObjectId id, const Handle(Geom_BSplineCurve)& bs) {
  Object o = *c.doc().get(id);
  o.shape = BRepBuilderAPI_MakeEdge(bs).Edge();
  o.names = {};
  c.doc().replace(id, o);
  c.created.push_back(id);
}

bool isCurveObj(const Object& o) { return o.kind() == GeomKind::Curve; }

// "3 naked edges, 24 joined, 1 non-manifold"
std::string edgeCounts(const TopoDS_Shape& s) {
  const auto n = nurbs::countEdges(s);
  std::string r = std::to_string(n.naked) + " naked edge" + (n.naked == 1 ? "" : "s") + ", " + std::to_string(n.joined) + " joined";
  if (n.seams) r += ", " + std::to_string(n.seams) + (n.seams == 1 ? " seam" : " seams");
  if (n.nonManifold) r += ", " + std::to_string(n.nonManifold) + " non-manifold";
  return r;
}

double maxTolerance(const TopoDS_Shape& s) {
  double t = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) t = std::max(t, BRep_Tool::Tolerance(TopoDS::Edge(e.Current())));
  for (TopExp_Explorer e(s, TopAbs_VERTEX); e.More(); e.Next())
    t = std::max(t, BRep_Tool::Tolerance(TopoDS::Vertex(e.Current())));
  return t;
}

std::string g6(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.6g", v);
  return b;
}

std::string describeCurve(const Handle(Geom_BSplineCurve)& c) {
  std::ostringstream os;
  os << "degree " << c->Degree() << ", " << c->NbPoles() << " control points, " << (c->IsRational() ? "rational" : "non-rational")
     << (c->IsPeriodic() ? ", periodic" : "") << (c->IsClosed() ? ", closed" : ", open") << "; knots";
  for (int i = 1; i <= c->NbKnots(); ++i) {
    os << " " << g6(c->Knot(i));
    if (c->Multiplicity(i) > 1) os << "(x" << c->Multiplicity(i) << ")";
  }
  if (c->IsRational()) {
    double lo = 1e300, hi = -1e300;
    for (int i = 1; i <= c->NbPoles(); ++i) lo = std::min(lo, c->Weight(i)), hi = std::max(hi, c->Weight(i));
    os << "; weights " << g6(lo) << " to " << g6(hi);
  }
  return os.str();
}

}  // namespace

void registerNurbsCommands(CommandRegistry& r) {
  add(r, {"InsertKink", {}, "Put a kink-ready point in a curve: a full knot where you pick (the shape stays)",
          "Surfaces", Persona::All, {obj1("Curve", isCurveObj), onPicked(pt("Point on the curve"))},
          [](CommandContext& c) {
            auto bs = curveOf(c.doc().get(c.object(0))->shape);
            double t = paramNear(bs, c.point(1));
            if (t <= bs->FirstParameter() + 1e-9 || t >= bs->LastParameter() - 1e-9)
              throw GeometryError("pick a point inside the curve, not at an end");
            bs->InsertKnot(t, bs->Degree());
            setCurve(c, c.object(0), bs);
            c.resultMessage = "Kink point added; moving the control point there now makes a sharp corner";
          }});
  add(r, {"Check", {}, "Check objects for bad geometry: validity, tolerance and open edges", "Analyze", Persona::All,
          {objs("Objects to check")},
          [](CommandContext& c) {
            for (auto ref : c.objects(0)) {
              auto o = c.doc().get(refObject(ref));
              if (auto m = mesh::of(o->shape)) {
                const mesh::Topology t(*m);
                int bent = 0;
                for (std::size_t f = 0; f < m->f.size(); ++f) bent += mesh::faceArea(*m, int(f)) < 1e-12;
                const auto twice = mesh::duplicateFaces(*m).size();
                std::string line = "#" + std::to_string(o->id) + " " + mesh::describe(*m);
                if (bent) line += ", " + std::to_string(bent) + " faces without an area";
                if (twice) line += ", " + std::to_string(twice) + " double faces";
                if (!mesh::oriented(*m)) line += ", faces turned different ways";
                if (bent || twice || !mesh::manifold(*m) || !mesh::oriented(*m)) line += ". MeshRepair mends this.";
                else line += ". Good.";
                c.print(line);
                continue;
              }
              bool ok = BRepCheck_Analyzer(o->shape).IsValid();
              std::string line = "#" + std::to_string(o->id) + " " + std::string(geomKindName(o->kind())) + ": " + (ok ? "valid" : "NOT valid") +
                                 ", largest tolerance " + g6(maxTolerance(o->shape)) + " " + unitName(c.doc().state().units);
              if (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid)
                line += ", " + edgeCounts(o->shape);
              if (!ok) line += ". RemoveMicroEdges mends slivers and tiny edges; ExtractBadSrf pulls out the bad faces.";
              c.print(line);
            }
          },
          false});
  add(r, {"SelBadObjects", {}, "Select every object whose geometry is not valid", "Select", Persona::All, {},
          [](CommandContext& c) {
            int n = 0;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (!o || !c.doc().isSelectable(*o) || o->kind() == GeomKind::Empty) continue;
              const auto m = mesh::of(o->shape);
              if (m ? !mesh::manifold(*m) || !mesh::oriented(*m) || !mesh::duplicateFaces(*m).empty() : !BRepCheck_Analyzer(o->shape).IsValid()) c.doc().select(id), ++n;
            }
            c.resultMessage = n ? "Selected " + std::to_string(n) + " bad object" + (n == 1 ? "" : "s") : "No bad objects";
          },
          false});
  add(r, {"SelNonManifold", {}, "Select objects with an edge shared by more than two surfaces", "Select", Persona::All, {},
          [](CommandContext& c) {
            int n = 0;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (o && c.doc().isSelectable(*o) && (mesh::isMesh(o->shape) ? !mesh::manifold(*mesh::of(o->shape)) : nurbs::countEdges(o->shape).nonManifold > 0)) c.doc().select(id), ++n;
            }
            c.resultMessage = n ? "Selected " + std::to_string(n) + " object" + (n == 1 ? "" : "s") : "No non-manifold edges";
          },
          false});
  add(r, {"RemoveMicroEdges", {}, "Take edges and slivers of faces out that are too small to matter, and close up behind them", "Surfaces", Persona::All,
          {objs("Surfaces or polysurfaces", hasFaces), sized(num("Smaller than", "0.005"))},
          [](CommandContext& c) {
            if (!(c.number(1) > 0)) throw GeometryError("the size must be more than zero");
            int faces = 0, edges = 0, changed = 0;
            for (auto ref : c.objects(0)) {
              Object o = *c.doc().get(refObject(ref));
              int f = 0, e = 0;
              const TopoDS_Shape s = nurbs::removeMicro(o.shape, c.number(1), f, e);
              if (f + e == 0) continue;
              o.shape = s;
              TopTools_IndexedMapOfShape m;
              TopExp::MapShapes(s, TopAbs_FACE, m);
              if (int(o.names.faces.size()) != m.Extent()) o.names = nameFresh(s, nextTag("micro"));
              c.doc().replace(o.id, o);
              c.created.push_back(o.id);
              faces += f, edges += e, ++changed;
            }
            c.resultMessage = changed ? "Took out " + std::to_string(faces) + " sliver" + (faces == 1 ? "" : "s") + " and " + std::to_string(edges) + " edge" + (edges == 1 ? "" : "s")
                                      : "Nothing that small was found";
          }});
  add(r, {"ExtractBadSrf", {}, "Pull the faces that fail the check out of polysurfaces, as separate surfaces",
          "Analyze", Persona::Model, {objs("Polysurfaces", hasFaces)},
          [](CommandContext& c) {
            int n = 0;
            for (auto ref : c.objects(0)) {
              ObjectId id = refObject(ref);
              auto o = c.doc().get(id);
              std::vector<TopoDS_Shape> good, bad;
              for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next())
                (BRepCheck_Analyzer(e.Current()).IsValid() ? good : bad).push_back(e.Current());
              if (bad.empty()) continue;
              for (auto& f : bad) {
                c.addResult({f, nameFresh(f, nextTag("bad"))});
                ++n;
              }
              if (good.empty()) {
                c.doc().remove(id);
                continue;
              }
              BRepBuilderAPI_Sewing sew(1e-4);
              for (auto& f : good) sew.Add(f);
              sew.Perform();
              Object rest = *o;
              rest.shape = sew.SewedShape();
              rest.names = nameFresh(rest.shape, nextTag("good"));
              c.doc().replace(id, rest);
            }
            c.resultMessage = n ? "Pulled out " + std::to_string(n) + " bad face" + (n == 1 ? "" : "s") : "No bad faces found";
          }});
  add(r, {"List", {}, "Everything about the geometry: degrees, control points, knots, weights, trims", "Analyze",
          Persona::All, {objs("Objects")},
          [](CommandContext& c) {
            for (auto ref : c.objects(0)) {
              auto o = c.doc().get(refObject(ref));
              c.print("#" + std::to_string(o->id) + " " + std::string(geomKindName(o->kind())) + (o->name.empty() ? "" : " \"" + o->name + "\""));
              int ei = 0;
              for (TopExp_Explorer e(o->shape, TopAbs_EDGE); e.More() && o->kind() == GeomKind::Curve; e.Next()) {
                try {
                  c.print("  curve " + std::to_string(++ei) + ": " + describeCurve(curveOf(TopoDS_Shape(e.Current()))));
                } catch (const std::exception&) {
                }
              }
              int fi = 0;
              for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next()) {
                TopoDS_Face f = TopoDS::Face(e.Current());
                BRepAdaptor_Surface a(f, false);
                std::ostringstream os;
                os << "  face " << ++fi << ": ";
                switch (a.GetType()) {
                  case GeomAbs_Plane: os << "plane"; break;
                  case GeomAbs_Cylinder: os << "cylinder"; break;
                  case GeomAbs_Cone: os << "cone"; break;
                  case GeomAbs_Sphere: os << "sphere"; break;
                  case GeomAbs_Torus: os << "torus"; break;
                  case GeomAbs_BSplineSurface: {
                    auto s = a.BSpline();
                    os << "NURBS degree " << s->UDegree() << " x " << s->VDegree() << ", " << s->NbUPoles() << " x "
                       << s->NbVPoles() << " control points, " << (s->IsURational() || s->IsVRational() ? "rational" : "non-rational")
                       << (s->IsUPeriodic() || s->IsVPeriodic() ? ", periodic" : "");
                    break;
                  }
                  default: os << "other surface"; break;
                }
                int wires = 0;
                for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
                os << ", " << (wires > 1 ? std::to_string(wires - 1) + " hole" + (wires > 2 ? "s" : "") : "no holes");
                c.print(os.str());
                if (fi >= 40) {
                  c.print("  ...");
                  break;
                }
              }
              if (fi) c.print("  " + edgeCounts(o->shape) + ", largest tolerance " +
                              g6(maxTolerance(o->shape)) + " " + unitName(c.doc().state().units));
            }
          },
          false});
}

}  // namespace ak
