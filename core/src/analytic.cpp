// After a stretch or a shear the kernel hands every face and edge back as a spline. Flat faces and
// straight edges are still flat and straight, and a stretched circle is an ellipse: they are put
// back as what they are, so that a box stays a box of planes and a rectangle stays a polyline.
#include "analytic.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools_Modification.hxx>
#include <BRepTools_Modifier.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <Geom2dConvert.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Ellipse.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomLProp_SLProps.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_Surface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace ak::analytic {
namespace {

constexpr double kFlat = 1e-6;

struct Edge {
  Handle(Geom_Curve) curve;          // the new one
  double k = 1, c = 0;               // for a line: new parameter = k * old + c
  bool conic = false;
  double first = 0, last = 0;        // for a conic: parameters of the old first and last ends
  double oldFirst = 0, oldLast = 0;
};

// A curve that runs straight from end to end at an even pace.
std::optional<Edge> straight(const Handle(Geom_Curve)& g, double f, double l, double tol) {
  const gp_Pnt a = g->Value(f), b = g->Value(l);
  const double len = a.Distance(b);
  if (len <= tol || l - f <= 0) return std::nullopt;
  for (int i = 1; i < 8; ++i) {
    const double s = i / 8.0;
    const gp_Pnt want(a.XYZ() * (1 - s) + b.XYZ() * s);
    if (g->Value(f + (l - f) * s).Distance(want) > tol) return std::nullopt;
  }
  Edge e;
  const gp_Dir d(b.XYZ() - a.XYZ());
  e.k = len / (l - f);
  e.c = 0;
  e.curve = new Geom_Line(gp_Pnt(a.XYZ() - d.XYZ() * (f * e.k)), d);
  return e;
}

// The image of a circle or an ellipse under an affine map is an ellipse: its axes are found from
// the images of the two it had. `made` is the kernel's own image, to tell the way it runs.
std::optional<Edge> conic(const Handle(Geom_Curve)& old, const gp_Trsf& at, const PointMap& map, const Handle(Geom_Curve)& made,
                          const gp_Trsf& madeAt, double f, double l) {
  Handle(Geom_Curve) base = old;
  while (auto t = Handle(Geom_TrimmedCurve)::DownCast(base)) base = t->BasisCurve();
  gp_Ax2 pos;
  double a = 0, b = 0;
  if (auto c = Handle(Geom_Circle)::DownCast(base)) pos = c->Position(), a = b = c->Radius();
  else if (auto el = Handle(Geom_Ellipse)::DownCast(base)) pos = el->Position(), a = el->MajorRadius(), b = el->MinorRadius();
  else return std::nullopt;
  auto image = [&](const gp_Vec& v) { return map(gp_Pnt(pos.Location().XYZ() + v.XYZ()).Transformed(at)); };
  const gp_Pnt o = map(pos.Location().Transformed(at));
  const gp_Vec u(o, image(gp_Vec(pos.XDirection()) * a)), v(o, image(gp_Vec(pos.YDirection()) * b));
  const double phi = 0.5 * std::atan2(2 * u.Dot(v), u.SquareMagnitude() - v.SquareMagnitude());
  gp_Vec major = u * std::cos(phi) + v * std::sin(phi), minor = u * -std::sin(phi) + v * std::cos(phi);
  if (major.Magnitude() < minor.Magnitude()) {
    const gp_Vec was = major;
    major = minor, minor = was * -1;
  }
  if (minor.Magnitude() < 1e-9) return std::nullopt;
  gp_Vec normal = major.Crossed(minor);
  auto frame = [&](const gp_Vec& n) { return gp_Ax2(o, gp_Dir(n), gp_Dir(major)); };
  // Which way round the new curve has to go for its parameter to rise along the old edge.
  const gp_Pnt p0 = made->Value(f).Transformed(madeAt), p1 = made->Value(l).Transformed(madeAt),
               mid = made->Value(f + (l - f) / 2).Transformed(madeAt);
  auto build = [&](const gp_Vec& n) -> Handle(Geom_Curve) {
    const double R = major.Magnitude(), r = minor.Magnitude();
    if (std::abs(R - r) <= 1e-9 * R) return new Geom_Circle(frame(n), R);
    return new Geom_Ellipse(frame(n), R, r);
  };
  auto param = [](const Handle(Geom_Curve)& c, const gp_Pnt& p) {
    if (auto circle = Handle(Geom_Circle)::DownCast(c)) return ElCLib::Parameter(circle->Circ(), p);
    return ElCLib::Parameter(Handle(Geom_Ellipse)::DownCast(c)->Elips(), p);
  };
  const bool closed = p0.Distance(p1) <= 1e-7;
  for (const double way : {1.0, -1.0}) {
    Edge e;
    e.curve = build(normal * way);
    e.conic = true;
    e.oldFirst = f, e.oldLast = l;
    const double u0 = param(e.curve, p0);
    double um = param(e.curve, mid), u1 = closed ? u0 + 2 * M_PI : param(e.curve, p1);
    while (um <= u0 + 1e-12) um += 2 * M_PI;
    while (u1 <= u0 + 1e-12) u1 += 2 * M_PI;
    if (um >= u1) continue;
    e.first = u0, e.last = u1;
    return e;
  }
  return std::nullopt;
}

class Simplify : public BRepTools_Modification {
 public:
  std::map<const void*, gp_Pln> planes;   // by the face's underlying shape
  std::map<const void*, Edge> edges;      // by the edge's underlying shape

  static const void* key(const TopoDS_Shape& s) { return s.TShape().get(); }

  Standard_Boolean NewSurface(const TopoDS_Face& F, Handle(Geom_Surface)& S, TopLoc_Location& L, Standard_Real& Tol,
                              Standard_Boolean& revWires, Standard_Boolean& revFace) override {
    auto it = planes.find(key(F));
    if (it == planes.end()) return Standard_False;
    S = new Geom_Plane(it->second);
    L = TopLoc_Location();
    Tol = BRep_Tool::Tolerance(F);
    revWires = revFace = Standard_False;
    return Standard_True;
  }

  Standard_Boolean NewCurve(const TopoDS_Edge& E, Handle(Geom_Curve)& C, TopLoc_Location& L, Standard_Real& Tol) override {
    auto it = edges.find(key(E));
    if (it == edges.end()) return Standard_False;
    C = it->second.curve;
    L = TopLoc_Location();
    Tol = BRep_Tool::Tolerance(E);
    return Standard_True;
  }

  Standard_Boolean NewPoint(const TopoDS_Vertex&, gp_Pnt&, Standard_Real&) override { return Standard_False; }

  Standard_Boolean NewParameter(const TopoDS_Vertex& V, const TopoDS_Edge& E, Standard_Real& P, Standard_Real& Tol) override {
    auto it = edges.find(key(E));
    if (it == edges.end()) return Standard_False;
    const Edge& e = it->second;
    const double t = BRep_Tool::Parameter(V, E);
    if (e.conic) P = std::abs(t - e.oldFirst) <= std::abs(t - e.oldLast) ? e.first : e.last;
    else P = e.k * t + e.c;
    Tol = BRep_Tool::Tolerance(V);
    return Standard_True;
  }

  Standard_Boolean NewCurve2d(const TopoDS_Edge& E, const TopoDS_Face& F, const TopoDS_Edge&, const TopoDS_Face&,
                              Handle(Geom2d_Curve)& C, Standard_Real& Tol) override {
    const auto pl = planes.find(key(F));
    const auto ed = edges.find(key(E));
    if (pl == planes.end() && ed == edges.end()) return Standard_False;
    Tol = BRep_Tool::Tolerance(E);
    double f = 0, l = 0;
    if (pl != planes.end()) {
      TopLoc_Location loc;
      Handle(Geom_Curve) c = ed != edges.end() ? ed->second.curve : BRep_Tool::Curve(E, loc, f, l);
      if (c.IsNull()) return Standard_False;
      if (ed == edges.end()) {
        c = Handle(Geom_Curve)::DownCast(c->Transformed(loc.Transformation()));
        C = onPlane(c, pl->second, f, l);
      } else {
        C = onPlane(c, pl->second, 0, 0);
      }
      return !C.IsNull();
    }
    // A face that keeps its spline surface: the same way over it, at the new pace.
    const Edge& e = ed->second;
    Handle(Geom2d_Curve) old = BRep_Tool::CurveOnSurface(E, F, f, l);
    if (old.IsNull() || e.conic) return Standard_False;
    Handle(Geom2d_BSplineCurve) s = Geom2dConvert::CurveToBSplineCurve(new Geom2d_TrimmedCurve(old, f, l));
    if (s.IsNull()) return Standard_False;
    TColStd_Array1OfReal knots(1, s->NbKnots());
    s->Knots(knots);
    const double a = knots(knots.Lower()), b = knots(knots.Upper());
    for (int i = knots.Lower(); i <= knots.Upper(); ++i) knots(i) = e.k * (f + (knots(i) - a) / (b - a) * (l - f)) + e.c;
    s->SetKnots(knots);
    C = s;
    return Standard_True;
  }

  GeomAbs_Shape Continuity(const TopoDS_Edge& E, const TopoDS_Face& F1, const TopoDS_Face& F2, const TopoDS_Edge&,
                           const TopoDS_Face&, const TopoDS_Face&) override {
    return BRep_Tool::Continuity(E, F1, F2);
  }

 private:
  // A curve lying in the plane, written in the plane's own two numbers, at the same pace.
  static Handle(Geom2d_Curve) onPlane(const Handle(Geom_Curve)& g, const gp_Pln& pl, double f, double l) {
    const gp_Ax3& ax = pl.Position();
    auto at = [&](const gp_Pnt& p) {
      const gp_Vec d(ax.Location(), p);
      return gp_Pnt2d(d.Dot(gp_Vec(ax.XDirection())), d.Dot(gp_Vec(ax.YDirection())));
    };
    auto dir = [&](const gp_Dir& d) { return gp_Dir2d(d.Dot(ax.XDirection()), d.Dot(ax.YDirection())); };
    Handle(Geom_Curve) c = g;
    while (auto t = Handle(Geom_TrimmedCurve)::DownCast(c)) c = t->BasisCurve();
    if (auto line = Handle(Geom_Line)::DownCast(c))
      return new Geom2d_Line(at(line->Value(0)), dir(line->Position().Direction()));
    if (auto circle = Handle(Geom_Circle)::DownCast(c)) {
      const gp_Ax2& p = circle->Position();
      return new Geom2d_Ellipse(gp_Ax22d(at(p.Location()), dir(p.XDirection()), dir(p.YDirection())), circle->Radius(), circle->Radius());
    }
    if (auto el = Handle(Geom_Ellipse)::DownCast(c)) {
      const gp_Ax2& p = el->Position();
      return new Geom2d_Ellipse(gp_Ax22d(at(p.Location()), dir(p.XDirection()), dir(p.YDirection())), el->MajorRadius(), el->MinorRadius());
    }
    Handle(Geom_BSplineCurve) s = GeomConvert::CurveToBSplineCurve(f < l ? Handle(Geom_Curve)(new Geom_TrimmedCurve(g, f, l)) : g);
    if (s.IsNull()) return nullptr;
    TColgp_Array1OfPnt2d poles(1, s->NbPoles());
    TColStd_Array1OfReal weights(1, s->NbPoles()), knots(1, s->NbKnots());
    TColStd_Array1OfInteger mults(1, s->NbKnots());
    for (int i = 1; i <= s->NbPoles(); ++i) poles(i) = at(s->Pole(i)), weights(i) = s->Weight(i);
    s->Knots(knots);
    s->Multiplicities(mults);
    return new Geom2d_BSplineCurve(poles, weights, knots, mults, s->Degree(), s->IsPeriodic());
  }
};

std::optional<gp_Pln> flat(const TopoDS_Face& F) {
  TopLoc_Location loc;
  Handle(Geom_Surface) s = BRep_Tool::Surface(F, loc);
  if (s.IsNull()) return std::nullopt;
  Handle(Geom_Surface) base = s;
  if (auto t = Handle(Geom_RectangularTrimmedSurface)::DownCast(base)) base = t->BasisSurface();
  if (base->IsKind(STANDARD_TYPE(Geom_Plane))) return std::nullopt;  // one already
  GeomLib_IsPlanarSurface is(s, kFlat);
  if (!is.IsPlanar()) return std::nullopt;
  double u0, u1, v0, v1;
  s->Bounds(u0, u1, v0, v1);
  if (!std::isfinite(u0 + u1 + v0 + v1)) return std::nullopt;
  // The plane faces the way the spline did, so the face keeps its side.
  GeomLProp_SLProps props(s, (u0 + u1) / 2, (v0 + v1) / 2, 1, 1e-9);
  if (!props.IsNormalDefined()) return std::nullopt;
  gp_Pnt o = props.Value();
  gp_Dir n = props.Normal();
  gp_Vec x = props.D1U();
  o.Transform(loc.Transformation());
  n.Transform(loc.Transformation());
  x.Transform(loc.Transformation());
  return gp_Pln(gp_Ax3(o, n, gp_Dir(x)));
}

}  // namespace

TopoDS_Shape restore(const TopoDS_Shape& made, const TopoDS_Shape& from, const PointMap& map) {
  if (made.IsNull()) return made;
  try {
    Handle(Simplify) mod = new Simplify;
    TopTools_IndexedMapOfShape faces, edges, before;
    TopExp::MapShapes(made, TopAbs_FACE, faces);
    TopExp::MapShapes(made, TopAbs_EDGE, edges);
    if (map) TopExp::MapShapes(from, TopAbs_EDGE, before);
    for (int i = 1; i <= faces.Extent(); ++i)
      if (auto pl = flat(TopoDS::Face(faces(i)))) mod->planes[Simplify::key(faces(i))] = *pl;
    TopTools_IndexedDataMapOfShapeListOfShape owners;
    TopExp::MapShapesAndAncestors(made, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int i = 1; i <= edges.Extent(); ++i) {
      const TopoDS_Edge E = TopoDS::Edge(edges(i));
      if (BRep_Tool::Degenerated(E)) continue;
      TopLoc_Location loc;
      double f = 0, l = 0;
      Handle(Geom_Curve) c = BRep_Tool::Curve(E, loc, f, l);
      if (c.IsNull()) continue;
      Handle(Geom_Curve) base = c;
      while (auto t = Handle(Geom_TrimmedCurve)::DownCast(base)) base = t->BasisCurve();
      if (base->IsKind(STANDARD_TYPE(Geom_Line)) || base->IsKind(STANDARD_TYPE(Geom_Circle)) || base->IsKind(STANDARD_TYPE(Geom_Ellipse)))
        continue;
      const Handle(Geom_Curve) world = Handle(Geom_Curve)::DownCast(c->Transformed(loc.Transformation()));
      if (auto e = straight(world, f, l, std::max(kFlat, BRep_Tool::Tolerance(E) * 0.1))) {
        mod->edges[Simplify::key(E)] = *e;
        continue;
      }
      // A round edge can only be renamed where every face on it is flat: a spline face
      // counts its way along the edge as the old curve did.
      if (!map || before.Extent() != edges.Extent()) continue;
      bool free = true;
      if (owners.Contains(E))
        for (auto& F : owners.FindFromKey(E)) {
          TopLoc_Location at;
          free = free && (mod->planes.count(Simplify::key(F)) || BRep_Tool::Surface(TopoDS::Face(F), at)->IsKind(STANDARD_TYPE(Geom_Plane)));
        }
      if (!free) continue;
      TopLoc_Location oldAt;
      double of = 0, ol = 0;
      Handle(Geom_Curve) old = BRep_Tool::Curve(TopoDS::Edge(before(i)), oldAt, of, ol);
      if (old.IsNull()) continue;
      if (auto e = conic(old, oldAt.Transformation(), map, c, loc.Transformation(), f, l)) mod->edges[Simplify::key(E)] = *e;
    }
    if (mod->planes.empty() && mod->edges.empty()) return made;
    BRepTools_Modifier modifier(made);
    modifier.Perform(mod);
    if (!modifier.IsDone()) return made;
    const TopoDS_Shape out = modifier.ModifiedShape(made);
    if (!BRepCheck_Analyzer(out).IsValid() && BRepCheck_Analyzer(made).IsValid()) return made;
    return out;
  } catch (const Standard_Failure&) {
    return made;
  }
}

}  // namespace ak::analytic
