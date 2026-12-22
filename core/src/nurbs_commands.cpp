// Exact NURBS editing and checking: Weight, InsertControlPoint, InsertEditPoint,
// InsertKink, RemoveControlPoint, RemoveMultiKnot, Smooth, SetPt, Check, SelBadObjects,
// ExtractBadSrf and List.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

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

int poleNear(const Handle(Geom_BSplineCurve)& c, const Vec3& p) {
  int best = 1;
  for (int i = 2; i <= c->NbPoles(); ++i)
    if (c->Pole(i).Distance(ak::occ::P(p)) < c->Pole(best).Distance(ak::occ::P(p))) best = i;
  return best;
}

void setCurve(CommandContext& c, ObjectId id, const Handle(Geom_BSplineCurve)& bs) {
  Object o = *c.doc().get(id);
  o.shape = BRepBuilderAPI_MakeEdge(bs).Edge();
  o.names = {};
  c.doc().replace(id, o);
  c.created.push_back(id);
}

// The single untrimmed B-spline surface of a one-face object, if it has one.
Handle(Geom_BSplineSurface) untrimmedSurface(const TopoDS_Shape& s, TopoDS_Face& face) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) face = TopoDS::Face(e.Current()), ++n;
  if (n != 1) return nullptr;
  Handle(Geom_BSplineSurface) g = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(face));
  if (g.IsNull()) return nullptr;
  double u0, u1, v0, v1, a0, a1, b0, b1;
  BRepTools::UVBounds(face, u0, u1, v0, v1);
  g->Bounds(a0, a1, b0, b1);
  if (std::abs(u0 - a0) > 1e-9 || std::abs(u1 - a1) > 1e-9 || std::abs(v0 - b0) > 1e-9 || std::abs(v1 - b1) > 1e-9)
    return nullptr;
  return Handle(Geom_BSplineSurface)::DownCast(g->Copy());
}

bool isCurveObj(const Object& o) { return o.kind() == GeomKind::Curve; }

int nakedEdges(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, m);
  int n = 0;
  for (int i = 1; i <= m.Extent(); ++i)
    if (m(i).Extent() == 1 && !BRep_Tool::Degenerated(TopoDS::Edge(m.FindKey(i)))) ++n;
  return n;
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
  add(r, {"Weight", {}, "Set the weight of the control point nearest a point (curves and untrimmed surfaces)",
          "Surfaces", Persona::All,
          {obj1("Curve or surface", [](const Object& o) { return o.kind() == GeomKind::Curve || o.kind() == GeomKind::Surface; }),
           pt("Point at or near the control point"), num("Weight", "1")},
          [](CommandContext& c) {
            ObjectId id = c.object(0);
            double w = c.number(2);
            if (w <= 0) throw GeometryError("a weight must be more than zero");
            auto o = c.doc().get(id);
            if (o->kind() == GeomKind::Curve) {
              auto bs = curveOf(o->shape);
              int i = poleNear(bs, c.point(1));
              bs->SetWeight(i, w);
              setCurve(c, id, bs);
              c.resultMessage = "Control point " + std::to_string(i) + " now weighs " + g6(w);
              return;
            }
            TopoDS_Face f;
            auto s = untrimmedSurface(o->shape, f);
            if (s.IsNull()) throw GeometryError("weights can be set on untrimmed NURBS surfaces; Untrim or Rebuild first");
            int bi = 1, bj = 1;
            for (int i = 1; i <= s->NbUPoles(); ++i)
              for (int j = 1; j <= s->NbVPoles(); ++j)
                if (s->Pole(i, j).Distance(ak::occ::P(c.point(1))) < s->Pole(bi, bj).Distance(ak::occ::P(c.point(1)))) bi = i, bj = j;
            s->SetWeight(bi, bj, w);
            Object n = *o;
            TopoDS_Face nf = BRepBuilderAPI_MakeFace(s, 1e-7).Face();
            if (f.Orientation() == TopAbs_REVERSED) nf.Reverse();
            n.shape = nf;
            n.names = nameFresh(n.shape, nextTag("weight"));
            c.doc().replace(id, n);
            c.created.push_back(id);
            c.resultMessage = "Control point (" + std::to_string(bi) + ", " + std::to_string(bj) + ") now weighs " + g6(w);
          }});
  for (auto [name, help] : {std::pair{"InsertControlPoint", "Add a control point to a curve where you pick (the shape stays)"},
                            std::pair{"InsertEditPoint", "Add an edit point to a curve where you pick (the shape stays)"}})
    add(r, {name, {}, help, "Surfaces", Persona::All, {obj1("Curve", isCurveObj), pt("Point on the curve")},
            [](CommandContext& c) {
              auto bs = curveOf(c.doc().get(c.object(0))->shape);
              int before = bs->NbPoles();
              bs->InsertKnot(paramNear(bs, c.point(1)));
              setCurve(c, c.object(0), bs);
              c.resultMessage = "The curve has " + std::to_string(bs->NbPoles()) + " control points (was " +
                                std::to_string(before) + ")";
            }});
  add(r, {"InsertKink", {}, "Put a kink-ready point in a curve: a full knot where you pick (the shape stays)",
          "Surfaces", Persona::All, {obj1("Curve", isCurveObj), pt("Point on the curve")},
          [](CommandContext& c) {
            auto bs = curveOf(c.doc().get(c.object(0))->shape);
            double t = paramNear(bs, c.point(1));
            if (t <= bs->FirstParameter() + 1e-9 || t >= bs->LastParameter() - 1e-9)
              throw GeometryError("pick a point inside the curve, not at an end");
            bs->InsertKnot(t, bs->Degree());
            setCurve(c, c.object(0), bs);
            c.resultMessage = "Kink point added; moving the control point there now makes a sharp corner";
          }});
  add(r, {"RemoveControlPoint", {}, "Take out the control point nearest a point (the shape changes a little)", "Surfaces",
          Persona::All, {obj1("Curve", isCurveObj), pt("Point at or near the control point")},
          [](CommandContext& c) {
            auto bs = curveOf(c.doc().get(c.object(0))->shape);
            if (bs->NbPoles() <= bs->Degree() + 1 || bs->NbKnots() <= 2)
              throw GeometryError("the curve has too few control points to lose one");
            int i = poleNear(bs, c.point(1));
            // The interior knot nearest that control point's place along the curve.
            double greville = 0;
            TColStd_Array1OfReal flat(1, bs->NbPoles() + bs->Degree() + 1);
            if (!bs->IsPeriodic()) {
              bs->KnotSequence(flat);
              for (int k = 1; k <= bs->Degree(); ++k) greville += flat(i + k);
              greville /= bs->Degree();
            } else {
              greville = paramNear(bs, ak::occ::toVec(bs->Pole(i)));
            }
            int best = 2;
            for (int k = 2; k < bs->NbKnots(); ++k)
              if (std::abs(bs->Knot(k) - greville) < std::abs(bs->Knot(best) - greville)) best = k;
            if (!bs->RemoveKnot(best, bs->Multiplicity(best) - 1, 1e30))
              throw GeometryError("that control point could not be taken out");
            setCurve(c, c.object(0), bs);
            c.resultMessage = "The curve has " + std::to_string(bs->NbPoles()) + " control points";
          }});
  add(r, {"RemoveMultiKnot", {}, "Bring every repeated interior knot down to one (the curve may smooth out)", "Surfaces",
          Persona::All, {objs("Curves", isCurveObj)},
          [](CommandContext& c) {
            int total = 0;
            for (auto id : c.objects(0)) {
              auto bs = curveOf(c.doc().get(refObject(id))->shape);
              for (int k = bs->NbKnots() - 1; k >= 2; --k)
                if (bs->Multiplicity(k) > 1 && bs->RemoveKnot(k, 1, 1e30)) ++total;
              setCurve(c, refObject(id), bs);
            }
            c.resultMessage = total ? "Reduced " + std::to_string(total) + " repeated knot" + (total == 1 ? "" : "s")
                                    : "No repeated interior knots";
          }});
  add(r, {"Smooth", {}, "Even out the control points of curves (each moves towards its neighbours)", "Surfaces",
          Persona::All, {objs("Curves", isCurveObj), num("Smoothing factor (0 to 1)", "0.5"), num("Steps", "1")},
          [](CommandContext& c) {
            double f = std::clamp(c.number(1), 0.0, 1.0);
            int steps = std::clamp(c.integer(2), 1, 100);
            for (auto id : c.objects(0)) {
              auto bs = curveOf(c.doc().get(refObject(id))->shape);
              const int n = bs->NbPoles();
              const bool wrap = bs->IsPeriodic();
              for (int s = 0; s < steps; ++s) {
                std::vector<gp_Pnt> p(n + 1);
                for (int i = 1; i <= n; ++i) p[i] = bs->Pole(i);
                for (int i = 1; i <= n; ++i) {
                  if (!wrap && (i == 1 || i == n)) continue;  // open curves keep their ends
                  const gp_Pnt& a = p[i == 1 ? n : i - 1];
                  const gp_Pnt& b = p[i == n ? 1 : i + 1];
                  gp_XYZ mid = (a.XYZ() + b.XYZ()) * 0.5;
                  bs->SetPole(i, gp_Pnt(p[i].XYZ() + (mid - p[i].XYZ()) * f));
                }
              }
              setCurve(c, refObject(id), bs);
            }
          }});
  add(r, {"SetPt", {}, "Line objects up on a point in X, Y and/or Z (by the centre of each)",
          "Transform", Persona::All,
          {objs("Objects"), pt("Point to line up on"), choice("Set X", {"Yes", "No"}, "Yes"),
           choice("Set Y", {"Yes", "No"}, "Yes"), choice("Set Z", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            Vec3 t = c.point(1);
            bool sx = c.text(2) == "Yes", sy = c.text(3) == "Yes", sz = c.text(4) == "Yes";
            if (!sx && !sy && !sz) throw GeometryError("pick at least one of X, Y and Z to set");
            for (auto ref : c.objects(0)) {
              ObjectId id = refObject(ref);
              auto o = c.doc().get(id);
              BBox b = geom::boundingBox(o->shape);
              Vec3 from = b.center();
              Vec3 d{sx ? t.x - from.x : 0, sy ? t.y - from.y : 0, sz ? t.z - from.z : 0};
              gp_Trsf tr;
              tr.SetTranslation(ak::occ::V(d));
              Object n = *o;
              n.shape = BRepBuilderAPI_Transform(o->shape, tr, true).Shape();
              c.doc().replace(id, n);
              c.created.push_back(id);
            }
          }});
  add(r, {"Check", {}, "Check objects for bad geometry: validity, tolerance and open edges", "Analyze", Persona::All,
          {objs("Objects to check")},
          [](CommandContext& c) {
            for (auto ref : c.objects(0)) {
              auto o = c.doc().get(refObject(ref));
              bool ok = BRepCheck_Analyzer(o->shape).IsValid();
              std::string line = "#" + std::to_string(o->id) + " " + std::string(geomKindName(o->kind())) + ": " + (ok ? "valid" : "NOT valid") +
                                 ", largest tolerance " + g6(maxTolerance(o->shape)) + " mm";
              if (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid)
                line += ", " + std::to_string(nakedEdges(o->shape)) + " naked edges";
              if (!ok) line += ". ExtractBadSrf pulls out the bad faces.";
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
              if (!BRepCheck_Analyzer(o->shape).IsValid()) c.doc().select(id), ++n;
            }
            c.resultMessage = n ? "Selected " + std::to_string(n) + " bad object" + (n == 1 ? "" : "s") : "No bad objects";
          },
          false});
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
              if (fi) c.print("  " + std::to_string(nakedEdges(o->shape)) + " naked edges, largest tolerance " +
                              g6(maxTolerance(o->shape)) + " mm");
            }
          },
          false});
}

}  // namespace ak
