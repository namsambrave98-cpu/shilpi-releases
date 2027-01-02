#include "analytic.hpp"
#include <gp_Pln.hxx>
#include <gp_Circ2d.hxx>
#include <GccEnt.hxx>
#include <Geom2dGcc_QualifiedCurve.hxx>
#include <Geom2dGcc_Circ2d3Tan.hxx>
#include <Geom2dGcc_Circ2d2TanRad.hxx>
#include <Geom2dAPI_ProjectPointOnCurve.hxx>
#include <Geom2dAdaptor_Curve.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Curve.hxx>
#include <GeomAPI.hxx>
#include <math_Jacobi.hxx>
#include <TColStd_HArray1OfBoolean.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TColgp_Array1OfVec.hxx>
#include <math_Vector.hxx>
#include <math_Matrix.hxx>
#include <math_Gauss.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <Law_Linear.hxx>
#include <BRepAdaptor_CompCurve.hxx>
#include <akriti/document.hpp>
#include <akriti/flat.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/tessellate.hpp>
#include <akriti/work.hpp>

#include "occt_util.hpp"

#include <BOPAlgo_Tools.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <TopAbs_State.hxx>
#include <GeomAbs_Shape.hxx>
#include <Precision.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRepTools.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepFilletAPI_MakeFillet2d.hxx>
#include <BRepGProp.hxx>
#include <TopoDS_Solid.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRepTools_History.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GC_MakeCircle.hxx>
#include <Geom_Circle.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <HLRBRep_PolyAlgo.hxx>
#include <HLRBRep_PolyHLRToShape.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_Line.hxx>
#include <Geom_OffsetCurve.hxx>
#include <Geom_Plane.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <functional>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>

namespace ak::geom {

using namespace ak::occ;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTol = 1e-6;

NamedShape fresh(const TopoDS_Shape& s, const std::string& op) { return {s, nameFresh(s, nextTag(op))}; }

void require(bool ok, const std::string& msg) {
  if (!ok) throw GeometryError(msg);
}

// Make a wire from an edge, a wire, or a compound of edges.
TopoDS_Wire toWire(const TopoDS_Shape& s) {
  require(!s.IsNull(), "expected a curve");
  if (s.ShapeType() == TopAbs_WIRE) return TopoDS::Wire(s);
  if (s.ShapeType() == TopAbs_EDGE) return BRepBuilderAPI_MakeWire(TopoDS::Edge(s)).Wire();
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) edges->Append(e.Current());
  require(edges->Length() > 0, "expected a curve");
  Handle(TopTools_HSequenceOfShape) wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-4, false, wires);
  require(wires->Length() >= 1, "could not join the curves into one wire");
  return TopoDS::Wire(wires->Value(1));
}

bool isClosedWire(const TopoDS_Wire& w) { return BRep_Tool::IsClosed(w); }

// A closed planar wire becomes a face so extrude/revolve/pipe make solids.
TopoDS_Shape asProfile(const TopoDS_Shape& s, bool cap) {
  if (s.ShapeType() == TopAbs_FACE || s.ShapeType() == TopAbs_SHELL || s.ShapeType() == TopAbs_SOLID) return s;
  if (s.ShapeType() == TopAbs_COMPOUND && TopExp_Explorer(s, TopAbs_FACE).More()) return s;
  TopoDS_Wire w = toWire(s);
  if (cap && isClosedWire(w)) {
    BRepBuilderAPI_MakeFace mf(w, true);
    if (mf.IsDone()) return mf.Face();
  }
  return w;
}

TopoDS_Shape makeCompound(const std::vector<TopoDS_Shape>& parts) {
  TopoDS_Compound c;
  BRep_Builder b;
  b.MakeCompound(c);
  for (auto& p : parts)
    if (!p.IsNull()) b.Add(c, p);
  return c;
}

// If the result is a compound holding exactly one shape, unwrap it.
TopoDS_Shape unwrap(const TopoDS_Shape& s) {
  if (s.IsNull() || s.ShapeType() != TopAbs_COMPOUND) return s;
  TopoDS_Iterator it(s);
  if (!it.More()) return s;
  TopoDS_Shape first = it.Value();
  it.Next();
  return it.More() ? s : first;
}

TopTools_ListOfShape toList(const std::vector<NamedShape>& v) {
  TopTools_ListOfShape l;
  for (auto& s : v) l.Append(s.shape);
  return l;
}

double faceArea(const TopoDS_Shape& f) {
  GProp_GProps p;
  BRepGProp::SurfaceProperties(f, p);
  return p.Mass();
}

}  // namespace

// ---- curves -------------------------------------------------------------------

NamedShape point(const Vec3& p) { return {BRepBuilderAPI_MakeVertex(P(p)).Vertex(), {}}; }

NamedShape line(const Vec3& a, const Vec3& b) {
  require((b - a).length() > kTol, "a line needs two different points");
  return {BRepBuilderAPI_MakeEdge(P(a), P(b)).Edge(), {}};
}

NamedShape polyline(const std::vector<Vec3>& pts, bool closed) {
  require(pts.size() >= 2, "a polyline needs at least two points");
  BRepBuilderAPI_MakePolygon mp;
  for (auto& p : pts) mp.Add(P(p));
  if (closed && pts.size() >= 3) mp.Close();
  require(mp.IsDone(), "could not make the polyline (repeated points?)");
  return {mp.Wire(), {}};
}

NamedShape circle(const Plane& plane, double radius) {
  require(radius > kTol, "the radius must be more than zero");
  gp_Circ c(Ax2(plane), radius);
  return {BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(c).Edge()).Wire(), {}};
}

NamedShape arc3pt(const Vec3& a, const Vec3& mid, const Vec3& b) {
  GC_MakeArcOfCircle mk(P(a), P(mid), P(b));
  require(mk.IsDone(), "the three points must not be in a line");
  return {BRepBuilderAPI_MakeEdge(mk.Value()).Edge(), {}};
}

NamedShape circle3pt(const Vec3& a, const Vec3& b, const Vec3& c) {
  GC_MakeCircle mk(P(a), P(b), P(c));
  require(mk.IsDone(), "the three points must not be in a line");
  return {BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(mk.Value()->Circ()).Edge()).Wire(), {}};
}

NamedShape arcFrom(const Vec3& centre, const Vec3& start, double degrees, const Vec3& normal) {
  Vec3 n = normal.normalized();
  const Vec3 r = start - centre - n * (start - centre).dot(n);
  require(r.length() > kTol, "the start of the arc is at its centre");
  require(std::abs(degrees) > 1e-9 && std::abs(degrees) <= 360, "the angle must be between 0 and 360 degrees");
  if (degrees < 0) n = -n, degrees = -degrees;
  const gp_Circ c(gp_Ax2(P(start - r), D(n), D(r)), r.length());
  return {BRepBuilderAPI_MakeEdge(c, 0, degrees * 3.14159265358979323846 / 180).Edge(), {}};
}

NamedShape arcToward(const Vec3& a, const Vec3& b, const Vec3& direction) {
  require(direction.length() > kTol && (b - a).length() > kTol, "the arc needs two ends and a direction");
  GC_MakeArcOfCircle mk(P(a), V(direction), P(b));
  require(mk.IsDone(), "the direction must not point straight at the end");
  return {BRepBuilderAPI_MakeEdge(mk.Value()).Edge(), {}};
}

NamedShape rectangle(const Plane& plane, const Vec3& c1, const Vec3& c2) {
  Vec3 n = plane.normal();
  auto local = [&](const Vec3& p) {
    Vec3 d = p - plane.origin;
    return std::pair<double, double>{d.dot(plane.xAxis), d.dot(plane.yAxis)};
  };
  auto [u1, v1] = local(c1);
  auto [u2, v2] = local(c2);
  require(std::abs(u2 - u1) > kTol && std::abs(v2 - v1) > kTol, "the rectangle has no width or height");
  double w = (c1 - plane.origin).dot(n);
  return polyline({plane.toWorld(u1, v1, w), plane.toWorld(u2, v1, w), plane.toWorld(u2, v2, w), plane.toWorld(u1, v2, w)},
                  true);
}

NamedShape ellipse(const Plane& plane, double r1, double r2) {
  require(r1 > kTol && r2 > kTol, "both radii must be more than zero");
  gp_Ax2 ax = Ax2(plane);
  if (r2 > r1) {
    ax = gp_Ax2(ax.Location(), ax.Direction(), ax.YDirection());
    std::swap(r1, r2);
  }
  gp_Elips e(ax, r1, r2);
  return {BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(e).Edge()).Wire(), {}};
}

NamedShape polygon(const Plane& plane, double radius, int sides) {
  require(sides >= 3, "a polygon needs at least 3 sides");
  require(radius > kTol, "the radius must be more than zero");
  std::vector<Vec3> pts;
  for (int i = 0; i < sides; ++i) {
    double a = 2 * kPi * i / sides;
    pts.push_back(plane.toWorld(radius * std::cos(a), radius * std::sin(a)));
  }
  return polyline(pts, true);
}

NamedShape interpCurve(const std::vector<Vec3>& pts, bool closed, Knots knots) {
  require(pts.size() >= 2, "an interpolated curve needs at least two points");
  Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, (int)pts.size());
  for (std::size_t i = 0; i < pts.size(); ++i) arr->SetValue((int)i + 1, P(pts[i]));
  Handle(TColStd_HArray1OfReal) at;
  if (knots != Knots::Chord) {
    const std::size_t n = pts.size() + (closed ? 1 : 0);  // a closed curve comes back to its start
    at = new TColStd_HArray1OfReal(1, (int)n);
    double t = 0;
    for (std::size_t i = 0; i < n; ++i) {
      if (i) t += knots == Knots::Uniform ? 1.0 : std::sqrt(std::max((pts[i % pts.size()] - pts[i - 1]).length(), 1e-9));
      at->SetValue((int)i + 1, t);
    }
  }
  GeomAPI_Interpolate interp = at.IsNull() ? GeomAPI_Interpolate(arr, closed, 1e-7) : GeomAPI_Interpolate(arr, at, closed, 1e-7);
  interp.Perform();
  require(interp.IsDone(), "could not fit a curve through these points");
  return {BRepBuilderAPI_MakeEdge(interp.Curve()).Edge(), {}};
}

// A curve of a degree other than three through points: one control point for each point, with knots
// averaged from where the points sit along it.
static Handle(Geom_BSplineCurve) fitted(const std::vector<Vec3>& pts, Knots how, int p) {
  const int n = int(pts.size());
  std::vector<double> t(std::size_t(n), 0.0);
  for (int i = 1; i < n; ++i) {
    const double step = (pts[std::size_t(i)] - pts[std::size_t(i) - 1]).length();
    t[std::size_t(i)] = t[std::size_t(i) - 1] + (how == Knots::Uniform ? 1.0 : how == Knots::SqrtChord ? std::sqrt(std::max(step, 1e-9)) : std::max(step, 1e-9));
  }
  std::vector<double> flat(std::size_t(n + p + 1), 0.0);
  for (int i = 0; i <= p; ++i) flat[std::size_t(n + i)] = t.back();
  for (int j = 1; j < n - p; ++j) {
    double sum = 0;
    for (int i = j; i < j + p; ++i) sum += t[std::size_t(i)];
    flat[std::size_t(j + p)] = sum / p;
  }
  math_Matrix m(1, n, 1, n, 0.0);
  for (int r = 0; r < n; ++r) {
    const double u = t[std::size_t(r)];
    int span = p;
    while (span < n - 1 && u >= flat[std::size_t(span) + 1]) ++span;
    std::vector<double> b(std::size_t(p) + 1, 0.0), left(b), right(b);
    b[0] = 1;
    for (int j = 1; j <= p; ++j) {
      left[std::size_t(j)] = u - flat[std::size_t(span + 1 - j)];
      right[std::size_t(j)] = flat[std::size_t(span + j)] - u;
      double saved = 0;
      for (int q = 0; q < j; ++q) {
        const double den = right[std::size_t(q) + 1] + left[std::size_t(j - q)];
        const double v = den > 0 ? b[std::size_t(q)] / den : 0;
        b[std::size_t(q)] = saved + right[std::size_t(q) + 1] * v;
        saved = left[std::size_t(j - q)] * v;
      }
      b[std::size_t(j)] = saved;
    }
    for (int j = 0; j <= p; ++j) m(r + 1, span - p + j + 1) = b[std::size_t(j)];
  }
  math_Gauss solve(m);
  require(solve.IsDone(), "could not fit a curve of that degree through these points");
  TColgp_Array1OfPnt poles(1, n);
  for (int axis = 0; axis < 3; ++axis) {
    math_Vector rhs(1, n), x(1, n);
    for (int i = 0; i < n; ++i) rhs(i + 1) = axis == 0 ? pts[std::size_t(i)].x : axis == 1 ? pts[std::size_t(i)].y : pts[std::size_t(i)].z;
    solve.Solve(rhs, x);
    for (int i = 1; i <= n; ++i) poles(i).SetCoord(axis + 1, x(i));
  }
  std::vector<double> knots;
  std::vector<int> mults;
  for (double k : flat)
    if (knots.empty() || k - knots.back() > 1e-12) knots.push_back(k), mults.push_back(1);
    else ++mults.back();
  TColStd_Array1OfReal k(1, int(knots.size()));
  TColStd_Array1OfInteger mu(1, int(knots.size()));
  for (std::size_t i = 0; i < knots.size(); ++i) k(int(i) + 1) = knots[i], mu(int(i) + 1) = mults[i];
  return new Geom_BSplineCurve(poles, k, mu, p);
}

NamedShape interpCurve(const std::vector<Vec3>& pts, bool closed, Knots knots, int degree, const std::optional<Vec3>& leaving,
                       const std::optional<Vec3>& arriving) {
  const int n = int(pts.size());
  if (degree == 3 && (closed || (!leaving && !arriving))) return interpCurve(pts, closed, knots);
  require(n >= 2, "an interpolated curve needs at least two points");
  if (degree != 3) {
    require(!closed, "only a degree 3 curve through points can be closed here");
    require(!leaving && !arriving, "a tangent at an end needs degree 3");
    require(degree >= 1 && degree <= 11, "the degree must be from 1 to 11");
    return {BRepBuilderAPI_MakeEdge(fitted(pts, knots, std::min(degree, n - 1))).Edge(), {}};
  }
  Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, n);
  Handle(TColStd_HArray1OfReal) at = new TColStd_HArray1OfReal(1, n);
  double t = 0;
  for (int i = 0; i < n; ++i) {
    arr->SetValue(i + 1, P(pts[std::size_t(i)]));
    if (i) {
      const double step = std::max((pts[std::size_t(i)] - pts[std::size_t(i) - 1]).length(), 1e-9);
      t += knots == Knots::Uniform ? 1.0 : knots == Knots::SqrtChord ? std::sqrt(step) : step;
    }
    at->SetValue(i + 1, t);
  }
  GeomAPI_Interpolate interp(arr, at, Standard_False, 1e-7);
  TColgp_Array1OfVec tangents(1, n);
  Handle(TColStd_HArray1OfBoolean) set = new TColStd_HArray1OfBoolean(1, n, Standard_False);
  auto hold = [&](int i, const Vec3& v) {
    require(v.length() > 1e-9, "pick a tangent point away from the end of the curve");
    tangents(i) = gp_Vec(v.x, v.y, v.z), set->SetValue(i, Standard_True);
  };
  if (leaving) hold(1, *leaving);
  if (arriving) hold(n, *arriving);
  interp.Load(tangents, set, Standard_True);
  interp.Perform();
  require(interp.IsDone(), "could not fit a curve through these points");
  return {BRepBuilderAPI_MakeEdge(interp.Curve()).Edge(), {}};
}

NamedShape fitCircle(const std::vector<Vec3>& points, const Vec3& up) {
  require(points.size() >= 3, "a circle needs three or more points");
  Vec3 mid;
  for (auto& p : points) mid = mid + p * (1.0 / double(points.size()));
  // The plane: square to the direction the points spread least in.
  math_Matrix s(1, 3, 1, 3, 0.0);
  for (auto& p : points) {
    const Vec3 d = p - mid;
    const double v[3] = {d.x, d.y, d.z};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) s(i + 1, j + 1) += v[i] * v[j];
  }
  math_Jacobi eigen(s);
  require(eigen.IsDone(), "could not fit a circle to those points");
  int least = 1;
  for (int i = 2; i <= 3; ++i)
    if (eigen.Value(i) < eigen.Value(least)) least = i;
  math_Vector v(1, 3);
  eigen.Vector(least, v);
  Vec3 n = Vec3{v(1), v(2), v(3)}.normalized();
  if (n.dot(up) < 0) n = -n;
  Vec3 x = std::abs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
  x = (x - n * x.dot(n)).normalized();
  const Vec3 y = n.cross(x);
  // x² + y² + Dx + Ey + F = 0, by least squares.
  math_Matrix m(1, 3, 1, 3, 0.0);
  math_Vector b(1, 3, 0.0), out(1, 3);
  for (auto& p : points) {
    const double u = (p - mid).dot(x), w = (p - mid).dot(y), row[3] = {u, w, 1}, rhs = -(u * u + w * w);
    for (int i = 0; i < 3; ++i) {
      b(i + 1) += row[i] * rhs;
      for (int j = 0; j < 3; ++j) m(i + 1, j + 1) += row[i] * row[j];
    }
  }
  math_Gauss solve(m);
  require(solve.IsDone(), "those points lie on a line, so no circle goes through them");
  solve.Solve(b, out);
  const double cu = -out(1) / 2, cw = -out(2) / 2, r2 = cu * cu + cw * cw - out(3);
  require(r2 > 1e-12, "those points lie on a line, so no circle goes through them");
  Plane pl;
  pl.origin = mid + x * cu + y * cw, pl.xAxis = x, pl.yAxis = y;
  return circle(pl, std::sqrt(r2));
}

Vec3 tangentAt(const TopoDS_Shape& curve, const Vec3& near) {
  double best = 1e300;
  Vec3 out;
  const gp_Pnt p = P(near);
  for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) {
    BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
    for (int i = 0; i <= 1000; ++i) {
      gp_Pnt q;
      gp_Vec d;
      c.D1(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / 1000.0, q, d);
      if (const double gap = q.Distance(p); gap < best && d.Magnitude() > 1e-12) best = gap, out = Vec3{d.X(), d.Y(), d.Z()};
    }
  }
  require(best < 1e300, "that curve has no direction there");
  return out.normalized();
}

NamedShape tangentCircle(const std::vector<TopoDS_Shape>& curves, const std::vector<Vec3>& near, double radius, const Plane& plane) {
  require(curves.size() == near.size() && (curves.size() == 2 || curves.size() == 3), "pick two or three curves");
  require(curves.size() == 3 || radius > 1e-9, "the radius must be more than zero");
  const gp_Pln pln(gp_Ax3(P(plane.origin), gp_Dir(plane.normal().x, plane.normal().y, plane.normal().z),
                          gp_Dir(plane.xAxis.x, plane.xAxis.y, plane.xAxis.z)));
  std::vector<Geom2dAdaptor_Curve> flat;
  std::vector<gp_Pnt2d> at;
  for (std::size_t i = 0; i < curves.size(); ++i) {
    // The piece of the curve nearest the place picked.
    double best = 1e300;
    TopoDS_Edge edge;
    for (TopExp_Explorer e(curves[i], TopAbs_EDGE); e.More(); e.Next()) {
      BRepExtrema_DistShapeShape d(BRepBuilderAPI_MakeVertex(P(near[i])).Vertex(), e.Current());
      if (d.IsDone() && d.Value() < best) best = d.Value(), edge = TopoDS::Edge(e.Current());
    }
    require(!edge.IsNull(), "pick a curve");
    double a, b;
    Handle(Geom_Curve) c = BRep_Tool::Curve(edge, a, b);
    require(!c.IsNull(), "pick a curve");
    Handle(Geom2d_Curve) c2 = GeomAPI::To2d(new Geom_TrimmedCurve(c, a, b), pln);
    require(!c2.IsNull(), "the curves to touch have to be flat in the construction plane");
    flat.emplace_back(c2);
    const Vec3 d = near[i] - plane.origin;
    at.emplace_back(d.dot(plane.xAxis), d.dot(plane.yAxis));
  }
  std::optional<gp_Circ2d> chosen;
  double chosenGap = 1e300;
  auto consider = [&](auto& solver, int i, bool three) {
    const gp_Circ2d c = solver.ThisSolution(i);
    double gap = 0, p1, p2;
    gp_Pnt2d q;
    solver.Tangency1(i, p1, p2, q), gap += q.Distance(at[0]);
    solver.Tangency2(i, p1, p2, q), gap += q.Distance(at[1]);
    (void)three;
    if (gap < chosenGap) chosenGap = gap, chosen = c;
  };
  const Geom2dGcc_QualifiedCurve a(flat[0], GccEnt_unqualified), b(flat[1], GccEnt_unqualified);
  if (curves.size() == 2) {
    Geom2dGcc_Circ2d2TanRad solver(a, b, radius, 1e-6);
    require(solver.IsDone() && solver.NbSolutions() > 0, "no circle of that radius touches both curves");
    for (int i = 1; i <= solver.NbSolutions(); ++i) consider(solver, i, false);
  } else {
    const Geom2dGcc_QualifiedCurve third(flat[2], GccEnt_unqualified);
    auto start = [&](int i) {   // the parameter on each curve nearest the place picked
      Geom2dAPI_ProjectPointOnCurve on(at[std::size_t(i)], flat[std::size_t(i)].Curve());
      return on.NbPoints() ? on.LowerDistanceParameter() : flat[std::size_t(i)].FirstParameter();
    };
    Geom2dGcc_Circ2d3Tan solver(a, b, third, 1e-6, start(0), start(1), start(2));
    require(solver.IsDone() && solver.NbSolutions() > 0, "no circle touches all three curves near there");
    for (int i = 1; i <= solver.NbSolutions(); ++i) consider(solver, i, true);
  }
  Plane pl = plane;
  const gp_Pnt2d o = chosen->Location();
  pl.origin = plane.origin + plane.xAxis * o.X() + plane.yAxis * o.Y();
  return circle(pl, chosen->Radius());
}

NamedShape controlPointCurve(const std::vector<Vec3>& pts, int degree, bool periodic) {
  require(pts.size() >= 2, "a curve needs at least two control points");
  int n = (int)pts.size();
  int d = std::max(1, std::min({degree, n - 1, 25}));
  if (periodic) {
    require(n >= 3, "a closed curve needs at least three control points");
    TColgp_Array1OfPnt round(1, n);
    for (int i = 0; i < n; ++i) round.SetValue(i + 1, P(pts[i]));
    TColStd_Array1OfReal k(1, n + 1);
    TColStd_Array1OfInteger m(1, n + 1);
    for (int i = 1; i <= n + 1; ++i) k.SetValue(i, double(i - 1) / n), m.SetValue(i, 1);
    Handle(Geom_BSplineCurve) c = new Geom_BSplineCurve(round, k, m, d, Standard_True);
    return {BRepBuilderAPI_MakeEdge(c).Edge(), {}};
  }
  TColgp_Array1OfPnt poles(1, n);
  for (int i = 0; i < n; ++i) poles.SetValue(i + 1, P(pts[i]));
  int nk = n - d + 1;
  TColStd_Array1OfReal knots(1, nk);
  TColStd_Array1OfInteger mults(1, nk);
  for (int i = 1; i <= nk; ++i) {
    knots.SetValue(i, double(i - 1) / (nk - 1));
    mults.SetValue(i, (i == 1 || i == nk) ? d + 1 : 1);
  }
  Handle(Geom_BSplineCurve) c = new Geom_BSplineCurve(poles, knots, mults, d);
  return {BRepBuilderAPI_MakeEdge(c).Edge(), {}};
}

NamedShape offsetCurve(const TopoDS_Shape& planarCurve, double distance, const Plane& plane, bool sharp) {
  TopoDS_Wire w = toWire(planarCurve);
  bool open = !isClosedWire(w);
  // Open curves need a planar face reference; build one from the cplane. The kernel reads
  // only the size of the distance for an open curve, so the other side is asked for by
  // turning that plane over.
  Plane side = plane;
  if (distance < 0) side.yAxis = -side.yAxis;
  auto tried = [&](GeomAbs_JoinType join) -> TopoDS_Shape {
    try {
      BRepOffsetAPI_MakeOffset mo;
      if (open) {
        BRepBuilderAPI_MakeFace mf(Pln(side));
        mo.Init(mf.Face(), join, true);
      } else {
        mo.Init(join, false);
      }
      mo.AddWire(w);
      mo.Perform(open ? std::abs(distance) : distance);
      if (!mo.IsDone() || mo.Shape().IsNull() || !BRepCheck_Analyzer(mo.Shape()).IsValid()) return {};
      return mo.Shape();
    } catch (const Standard_Failure&) {
      return {};
    }
  };
  // Corners stay sharp, as Rhino's do; where the kernel cannot, they are rounded.
  TopoDS_Shape out = sharp ? tried(GeomAbs_Intersection) : TopoDS_Shape();
  if (out.IsNull()) out = tried(GeomAbs_Arc);
  require(!out.IsNull(), "the offset failed; try a smaller distance");
  return {unwrap(out), {}};
}

namespace {

// The plane a flat curve lies in, facing the same way as `cplane`; a straight line has no plane of
// its own and takes the construction plane's directions.
Plane curvePlane(const TopoDS_Wire& w, const Plane& cplane) {
  Plane out = cplane;
  TopExp_Explorer first(w, TopAbs_VERTEX);
  if (first.More()) out.origin = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(first.Current())));
  BRepLib_FindSurface find(w, 1e-6, Standard_True);
  if (!find.Found()) return out;
  Handle(Geom_Plane) g = Handle(Geom_Plane)::DownCast(find.Surface());
  if (g.IsNull()) return out;
  Vec3 n = occ::toVec(g->Pln().Axis().Direction().Transformed(find.Location().Transformation()));
  if (n.dot(cplane.normal()) < 0) n = -n;
  Vec3 x = cplane.xAxis - n * n.dot(cplane.xAxis);
  if (x.length() < 1e-6) x = cplane.yAxis - n * n.dot(cplane.yAxis);
  out.xAxis = x.normalized();
  out.yAxis = n.cross(out.xAxis).normalized();
  return out;
}

struct Piece {
  Handle(Geom_Curve) curve;
  double from = 0, to = 0;
  bool reversed = false;  // the wire runs against the curve's parameter
  Vec3 point(double t) const { return occ::toVec(curve->Value(t)); }
  Vec3 direction(double t) const {  // along the wire
    gp_Pnt p;
    gp_Vec d;
    curve->D1(t, p, d);
    const Vec3 v = occ::toVec(d).normalized();
    return reversed ? -v : v;
  }
  Vec3 start() const { return point(reversed ? to : from); }
  Vec3 end() const { return point(reversed ? from : to); }
};

std::vector<Piece> piecesOf(const TopoDS_Wire& w) {
  std::vector<Piece> out;
  for (BRepTools_WireExplorer e(w); e.More(); e.Next()) {
    if (BRep_Tool::Degenerated(e.Current())) continue;
    Piece p;
    p.curve = BRep_Tool::Curve(e.Current(), p.from, p.to);
    if (p.curve.IsNull()) continue;
    p.reversed = e.Current().Orientation() == TopAbs_REVERSED;
    out.push_back(p);
  }
  return out;
}

// Free-form pieces refitted to NURBS within the tolerance.
Handle(Geom_Curve) refit(const Handle(Geom_Curve)& c, double from, double to, double tolerance) {
  Handle(Geom_TrimmedCurve) t = new Geom_TrimmedCurve(c, from, to);
  GeomConvert_ApproxCurve fit(t, tolerance, GeomAbs_C2, 1000, 3);
  if (fit.HasResult()) return fit.Curve();
  return t;
}

std::vector<TopoDS_Shape> joined(const std::vector<TopoDS_Edge>& edges) {
  require(!edges.empty(), "nothing is left of the offset at this distance");
  Handle(TopTools_HSequenceOfShape) in = new TopTools_HSequenceOfShape;
  for (auto& e : edges) in->Append(e);
  Handle(TopTools_HSequenceOfShape) wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(in, 1e-5, false, wires);
  std::vector<TopoDS_Shape> out;
  for (int i = 1; i <= wires->Length(); ++i) out.push_back(wires->Value(i));
  return out;
}

// Rounded outside corners (arcs about a corner of the input) swapped for another filling.
std::vector<TopoDS_Edge> refill(const TopoDS_Shape& rounded, const std::vector<Vec3>& corners, double radius, OffsetStyle::Corner as) {
  std::vector<TopoDS_Edge> out;
  for (TopExp_Explorer x(rounded, TopAbs_EDGE); x.More(); x.Next()) {
    const TopoDS_Edge e = TopoDS::Edge(x.Current());
    BRepAdaptor_Curve c(e);
    bool arc = false;
    if (c.GetType() == GeomAbs_Circle && std::abs(c.Circle().Radius() - radius) <= 1e-6 * std::max(1.0, radius))
      for (const Vec3& k : corners) arc = arc || (occ::toVec(c.Circle().Location()) - k).length() <= 1e-5;
    if (!arc) {
      out.push_back(e);
      continue;
    }
    if (as == OffsetStyle::Corner::None) continue;
    gp_Pnt a, b;
    gp_Vec ta, tb;
    c.D1(c.FirstParameter(), a, ta);
    c.D1(c.LastParameter(), b, tb);
    if (as == OffsetStyle::Corner::Chamfer) {
      out.push_back(BRepBuilderAPI_MakeEdge(a, b).Edge());
      continue;
    }
    // Smooth: one cubic span, tangent to the sides it joins.
    const double reach = a.Distance(b) / 3;
    TColgp_Array1OfPnt poles(1, 4);
    poles.SetValue(1, a);
    poles.SetValue(2, a.Translated(ta.Normalized() * reach));
    poles.SetValue(3, b.Translated(tb.Normalized() * -reach));
    poles.SetValue(4, b);
    Handle(Geom_BezierCurve) bez = new Geom_BezierCurve(poles);
    out.push_back(BRepBuilderAPI_MakeEdge(bez).Edge());
  }
  return out;
}

}  // namespace

std::vector<NamedShape> offsetCurves(const TopoDS_Shape& curve, double distance, const Plane& cplane, const OffsetStyle& style) {
  const TopoDS_Wire w = toWire(curve);
  const Plane plane = curvePlane(w, cplane);
  const std::vector<Piece> in = piecesOf(w);
  require(!in.empty(), "expected a curve");
  const bool closed = isClosedWire(w);
  std::vector<TopoDS_Edge> edges;
  if (!style.loose && style.trim) {
    using Corner = OffsetStyle::Corner;
    const NamedShape made = offsetCurve(w, distance, plane, style.corner == Corner::Sharp);
    if (style.corner == Corner::Sharp || style.corner == Corner::Round) {
      for (TopExp_Explorer x(made.shape, TopAbs_EDGE); x.More(); x.Next()) edges.push_back(TopoDS::Edge(x.Current()));
    } else {
      std::vector<Vec3> corners;
      for (std::size_t i = 0; i < in.size(); ++i) {
        if (i + 1 == in.size() && !closed) break;
        const Piece &a = in[i], &b = in[(i + 1) % in.size()];
        const Vec3 da = a.direction(a.reversed ? a.from : a.to), db = b.direction(b.reversed ? b.to : b.from);
        if (da.dot(db) < 0.99996) corners.push_back(a.end());  // more than half a degree
      }
      edges = refill(made.shape, corners, std::abs(distance), style.corner);
    }
  } else {
    // Each piece on its own. A step of `by` along (direction x normal) is to the same side for all.
    const Vec3 n = plane.normal();
    double by = distance;
    if (closed) {  // positive is outwards
      std::vector<Vec3> ring;
      for (const Piece& p : in)
        for (int i = 0; i < 16; ++i) ring.push_back(p.point(p.reversed ? p.to - (p.to - p.from) * i / 16 : p.from + (p.to - p.from) * i / 16));
      double area = 0;
      for (std::size_t i = 0; i < ring.size(); ++i) area += (ring[i] - plane.origin).cross(ring[(i + 1) % ring.size()] - plane.origin).dot(n);
      if (area < 0) by = -by;
    } else {  // the same side as the trimmed offset of the whole curve
      try {
        const NamedShape whole = offsetCurve(w, distance, plane, true);
        const Piece& p = in.front();
        const double mid = (p.from + p.to) / 2;
        const Vec3 at = p.point(mid), side = p.direction(mid).cross(n).normalized() * std::abs(distance);
        if (geom::distance(whole.shape, geom::point(at - side).shape) < geom::distance(whole.shape, geom::point(at + side).shape)) by = -std::abs(distance);
        else by = std::abs(distance);
      } catch (const std::exception&) {
      }
    }
    for (const Piece& p : in) {
      const double step = p.reversed ? -by : by;  // along the curve's own direction
      Handle(Geom_Curve) made;
      double from = p.from, to = p.to;
      if (Handle(Geom_Line) line = Handle(Geom_Line)::DownCast(p.curve); !line.IsNull()) {
        const Vec3 t = occ::toVec(line->Position().Direction());
        made = Handle(Geom_Curve)::DownCast(line->Translated(occ::V(t.cross(n).normalized() * step)));
      } else if (Handle(Geom_Circle) circle = Handle(Geom_Circle)::DownCast(p.curve); !circle.IsNull()) {
        const double mid = (from + to) / 2;
        gp_Pnt q;
        gp_Vec d;
        circle->D1(mid, q, d);
        const bool away = occ::toVec(d).cross(n).dot(occ::toVec(q) - occ::toVec(circle->Location())) > 0;
        const double radius = circle->Radius() + (away ? step : -step);
        if (radius <= 1e-7) continue;  // shrunk away
        made = new Geom_Circle(circle->Position(), radius);
      } else if (style.loose) {
        Handle(Geom_BSplineCurve) b = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(p.curve, from, to));
        if (b->IsPeriodic()) b->SetNotPeriodic();
        std::vector<double> flat;
        for (int i = 1; i <= b->NbKnots(); ++i)
          for (int k = 0; k < b->Multiplicity(i); ++k) flat.push_back(b->Knot(i));
        for (int i = 1; i <= b->NbPoles(); ++i) {
          double g = 0;  // where on the curve this control point pulls (its Greville place)
          for (int k = 0; k < b->Degree(); ++k) g += flat[std::size_t(i + k)];
          gp_Pnt q;
          gp_Vec d;
          b->D1(std::clamp(g / b->Degree(), b->FirstParameter(), b->LastParameter()), q, d);
          const Vec3 move = occ::toVec(d).cross(n).normalized() * step;
          b->SetPole(i, b->Pole(i).Translated(occ::V(move)));
        }
        made = b;
        from = b->FirstParameter(), to = b->LastParameter();
      } else {
        Handle(Geom_OffsetCurve) o = new Geom_OffsetCurve(new Geom_TrimmedCurve(p.curve, from, to), step, occ::D(n));
        made = refit(o, o->FirstParameter(), o->LastParameter(), 1e-4);
        from = made->FirstParameter(), to = made->LastParameter();
      }
      edges.push_back(BRepBuilderAPI_MakeEdge(made, from, to).Edge());
    }
  }
  if (style.tolerance > 0 && !style.loose)
    for (auto& e : edges) {
      double from, to;
      Handle(Geom_Curve) c = BRep_Tool::Curve(e, from, to);
      if (c.IsNull() || !Handle(Geom_Line)::DownCast(c).IsNull() || !Handle(Geom_Circle)::DownCast(c).IsNull()) continue;
      Handle(Geom_Curve) f = refit(c, from, to, style.tolerance);
      const TopAbs_Orientation side = e.Orientation();
      e = BRepBuilderAPI_MakeEdge(f, f->FirstParameter(), f->LastParameter()).Edge();
      e.Orientation(side);
    }
  std::vector<NamedShape> out;
  for (auto& s : joined(edges)) out.push_back({s, {}});
  return out;
}

NamedShape joinCurves(const std::vector<TopoDS_Shape>& curves, double tol) {
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape;
  for (auto& c : curves)
    for (TopExp_Explorer e(c, TopAbs_EDGE); e.More(); e.Next()) edges->Append(e.Current());
  require(edges->Length() > 0, "nothing to join");
  Handle(TopTools_HSequenceOfShape) wires;
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, tol, false, wires);
  std::vector<TopoDS_Shape> ws;
  for (int i = 1; i <= wires->Length(); ++i) ws.push_back(wires->Value(i));
  return {ws.size() == 1 ? ws[0] : makeCompound(ws), {}};
}

NamedShape filletCurves(const TopoDS_Shape& planarWire, double radius) {
  TopoDS_Wire w = toWire(planarWire);
  require(isClosedWire(w), "curve fillet needs a closed planar curve");
  BRepBuilderAPI_MakeFace mf(w, true);
  require(mf.IsDone(), "the curve must be flat");
  BRepFilletAPI_MakeFillet2d f(mf.Face());
  TopTools_IndexedMapOfShape verts;
  TopExp::MapShapes(mf.Face(), TopAbs_VERTEX, verts);
  for (int i = 1; i <= verts.Extent(); ++i) f.AddFillet(TopoDS::Vertex(verts(i)), radius);
  f.Build();
  require(f.IsDone(), "the fillet radius is too large for these corners");
  TopoDS_Wire out;
  for (TopExp_Explorer e(f.Shape(), TopAbs_WIRE); e.More(); e.Next()) {
    out = TopoDS::Wire(e.Current());
    break;
  }
  return {out, {}};
}

// ---- solids and surfaces ---------------------------------------------------------

NamedShape box(const Vec3& c1, const Vec3& c2) {
  Vec3 lo{std::min(c1.x, c2.x), std::min(c1.y, c2.y), std::min(c1.z, c2.z)};
  Vec3 hi{std::max(c1.x, c2.x), std::max(c1.y, c2.y), std::max(c1.z, c2.z)};
  Vec3 s = hi - lo;
  require(s.x > kTol && s.y > kTol && s.z > kTol, "the box needs length, width and height");
  return fresh(BRepPrimAPI_MakeBox(P(lo), P(hi)).Shape(), "box");
}

NamedShape boxOnPlane(const Plane& plane, const Vec3& corner, double dx, double dy, double dz) {
  require(std::abs(dx) > kTol && std::abs(dy) > kTol && std::abs(dz) > kTol, "the box needs length, width and height");
  Vec3 o = corner;
  if (dx < 0) { o += plane.xAxis * dx; dx = -dx; }
  if (dy < 0) { o += plane.yAxis * dy; dy = -dy; }
  if (dz < 0) { o += plane.normal() * dz; dz = -dz; }
  gp_Ax2 ax(P(o), D(plane.normal()), D(plane.xAxis));
  return fresh(BRepPrimAPI_MakeBox(ax, dx, dy, dz).Shape(), "box");
}

NamedShape sphere(const Vec3& center, double radius) {
  require(radius > kTol, "the radius must be more than zero");
  return fresh(BRepPrimAPI_MakeSphere(P(center), radius).Shape(), "sphere");
}

NamedShape cylinder(const Plane& base, double radius, double height) {
  require(radius > kTol && std::abs(height) > kTol, "the cylinder needs a radius and a height");
  Plane b = base;
  if (height < 0) {
    b.yAxis = -b.yAxis;  // flip the normal
    height = -height;
  }
  return fresh(BRepPrimAPI_MakeCylinder(Ax2(b), radius, height).Shape(), "cylinder");
}

NamedShape cone(const Plane& base, double r1, double r2, double height) {
  require(height > kTol, "the cone needs a height");
  return fresh(BRepPrimAPI_MakeCone(Ax2(base), r1, r2, height).Shape(), "cone");
}

NamedShape torus(const Plane& plane, double majorR, double minorR) {
  require(majorR > minorR && minorR > kTol, "the tube radius must be smaller than the ring radius");
  return fresh(BRepPrimAPI_MakeTorus(Ax2(plane), majorR, minorR).Shape(), "torus");
}

std::vector<TopoDS_Shape> planarRegions(const std::vector<TopoDS_Shape>& closedCurves) {
  require(!closedCurves.empty(), "select closed planar curves");
  struct Loop {
    double area;
    TopoDS_Wire wire;
    TopoDS_Face face;
    int parent = -1, depth = 0;
  };
  std::vector<Loop> loops;
  for (auto& c : closedCurves) {
    TopoDS_Wire w = toWire(c);
    require(isClosedWire(w), "every curve must be closed");
    BRepBuilderAPI_MakeFace mf(w, true);
    require(mf.IsDone(), "every curve must be flat");
    loops.push_back({faceArea(mf.Face()), w, mf.Face()});
  }
  std::sort(loops.begin(), loops.end(), [](auto& a, auto& b) { return a.area > b.area; });
  // A curve wholly inside another, on the same plane, is a hole in it; one inside a hole is an
  // island again. Curves that cross or touch are left as regions of their own.
  auto facing = [](const TopoDS_Face& f) {
    BRepAdaptor_Surface su(f);
    gp_Dir n = su.Plane().Axis().Direction();
    return f.Orientation() == TopAbs_REVERSED ? n.Reversed() : n;
  };
  auto inside = [&](const Loop& in, const Loop& out) {
    if (std::abs(facing(in.face).Dot(facing(out.face))) < 1 - 1e-9) return false;
    BRepExtrema_DistShapeShape apart(out.wire, in.wire);
    if (!apart.IsDone() || apart.Value() < 1e-4) return false;
    TopExp_Explorer v(in.wire, TopAbs_VERTEX);
    if (!v.More()) return false;
    BRepExtrema_DistShapeShape d(out.face, v.Current());
    return d.IsDone() && d.Value() < 1e-4;
  };
  for (std::size_t i = 1; i < loops.size(); ++i)
    for (std::size_t j = i; j-- > 0;)  // the smallest one around it
      if (inside(loops[i], loops[j])) {
        loops[i].parent = int(j);
        loops[i].depth = loops[j].depth + 1;
        break;
      }
  std::vector<TopoDS_Shape> regions;
  for (std::size_t i = 0; i < loops.size(); ++i) {
    if (loops[i].depth % 2) continue;
    BRepBuilderAPI_MakeFace mf(loops[i].face);
    bool holes = false;
    for (std::size_t k = i + 1; k < loops.size(); ++k)
      if (loops[k].parent == int(i)) {
        TopoDS_Wire hole = loops[k].wire;
        if (facing(loops[k].face).Dot(facing(loops[i].face)) > 0) hole.Reverse();
        mf.Add(hole);
        holes = true;
      }
    TopoDS_Shape f = holes ? TopoDS_Shape(mf.Face()) : TopoDS_Shape(loops[i].face);
    ShapeFix_Shape fix(f);
    fix.Perform();
    regions.push_back(fix.Shape());
  }
  return regions;
}

NamedShape planarSurface(const std::vector<TopoDS_Shape>& closedCurves) {
  const std::vector<TopoDS_Shape> faces = planarRegions(closedCurves);
  return fresh(faces.size() == 1 ? faces[0] : makeCompound(faces), "planarsrf");
}

NamedShape planeSurface(const Plane& plane, double w, double h) {
  require(w > kTol && h > kTol, "the plane needs a width and a height");
  return fresh(BRepBuilderAPI_MakeFace(Pln(plane), 0, w, 0, h).Face(), "plane");
}

NamedShape extrude(const NamedShape& profile, const Vec3& direction, bool cap) {
  require(direction.length() > kTol, "the extrusion distance must be more than zero");
  TopoDS_Shape prof = asProfile(profile.shape, cap);
  NamedShape src{prof, prof.IsSame(profile.shape) ? profile.names : nameFresh(prof, nextTag("profile"))};
  BRepPrimAPI_MakePrism mk(prof, V(direction));
  mk.Build();
  require(mk.IsDone(), "the extrusion failed");
  std::string tag = nextTag("extrude");
  NamedShape out{mk.Shape(), propagateNames({src}, mk.Shape(), &mk, tag)};
  // Name the caps so later operations can refer to them.
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
  auto setCap = [&](const TopoDS_Shape& s, const char* which) {
    if (s.IsNull()) return;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
      int i = faces.FindIndex(e.Current());
      if (i > 0) out.names.faces[i - 1] = tag + "." + which;
    }
  };
  if (prof.ShapeType() == TopAbs_FACE) {
    setCap(mk.FirstShape(), "Bottom");
    setCap(mk.LastShape(), "Top");
  }
  return out;
}

NamedShape revolve(const NamedShape& profile, const Vec3& axisPoint, const Vec3& axisDir, double angleDeg) {
  require(axisDir.length() > kTol, "the axis needs a direction");
  bool full = std::abs(std::abs(angleDeg) - 360.0) < 1e-9;
  TopoDS_Shape prof = asProfile(profile.shape, true);
  NamedShape src{prof, prof.IsSame(profile.shape) ? profile.names : nameFresh(prof, nextTag("profile"))};
  gp_Ax1 axis(P(axisPoint), D(axisDir));
  BRepPrimAPI_MakeRevol mk = full ? BRepPrimAPI_MakeRevol(prof, axis) : BRepPrimAPI_MakeRevol(prof, axis, angleDeg * kPi / 180.0);
  mk.Build();
  require(mk.IsDone(), "the revolve failed; the profile may cross the axis");
  return {mk.Shape(), propagateNames({src}, mk.Shape(), &mk, nextTag("revolve"))};
}

NamedShape loft(const std::vector<NamedShape>& sections, bool solid, bool ruled) {
  require(sections.size() >= 2, "a loft needs at least two curves");
  BRepOffsetAPI_ThruSections mk(solid, ruled, 1e-6);
  for (auto& s : sections) {
    if (s.shape.ShapeType() == TopAbs_VERTEX) mk.AddVertex(TopoDS::Vertex(s.shape));
    else mk.AddWire(toWire(s.shape));
  }
  mk.CheckCompatibility(true);
  mk.Build();
  require(mk.IsDone(), "the loft failed; check the curves run the same way");
  std::vector<NamedShape> in;
  for (auto& s : sections) in.push_back(s);
  return {mk.Shape(), propagateNames(in, mk.Shape(), &mk, nextTag("loft"))};
}

NamedShape sweep1(const NamedShape& rail, const NamedShape& profile, bool solid) {
  TopoDS_Wire spine = toWire(rail.shape);
  // A solid has no single outline to sweep, and OpenCASCADE reads outside its own lists when given one.
  const GeomKind kind = classify(profile.shape);
  require(kind == GeomKind::Curve || kind == GeomKind::Surface, "sweep a curve or a single surface along the rail");
  TopoDS_Shape prof = asProfile(profile.shape, solid);
  NamedShape src{prof, prof.IsSame(profile.shape) ? profile.names : nameFresh(prof, nextTag("profile"))};
  BRepOffsetAPI_MakePipe mk(spine, prof);
  mk.Build();
  require(mk.IsDone(), "the sweep failed");
  return {mk.Shape(), propagateNames({src}, mk.Shape(), &mk, nextTag("sweep"))};
}

NamedShape pipe(const NamedShape& rail, double radius, double endRadius, const std::vector<std::pair<double, double>>& along) {
  require(radius > kTol, "the radius must be more than zero");
  TopoDS_Wire spine = toWire(rail.shape);
  TopExp_Explorer e(spine, TopAbs_EDGE);
  BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
  gp_Pnt p;
  gp_Vec t;
  double u = TopoDS::Edge(e.Current()).Orientation() == TopAbs_REVERSED ? c.LastParameter() : c.FirstParameter();
  c.D1(u, p, t);
  if (TopoDS::Edge(e.Current()).Orientation() == TopAbs_REVERSED) t.Reverse();
  require(t.Magnitude() > kTol, "the rail has no direction at its start");
  gp_Circ circ(gp_Ax2(p, gp_Dir(t)), radius);
  TopoDS_Wire w = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(circ).Edge()).Wire();
  TopoDS_Face f = BRepBuilderAPI_MakeFace(w, true).Face();
  // A rail with corners: the kernel's plain pipe is only for smooth ones, so mitre it.
  bool corners = false;
  {
    gp_Vec last;
    bool first = true;
    for (BRepTools_WireExplorer x(spine); x.More(); x.Next()) {
      BRepAdaptor_Curve q(x.Current());
      const bool back = x.Current().Orientation() == TopAbs_REVERSED;
      gp_Pnt at;
      gp_Vec from, to;
      q.D1(back ? q.LastParameter() : q.FirstParameter(), at, from);
      q.D1(back ? q.FirstParameter() : q.LastParameter(), at, to);
      if (back) from.Reverse(), to.Reverse();
      if (!first && last.Magnitude() > kTol && from.Magnitude() > kTol && last.Angle(from) > 1e-3) corners = true;
      last = to, first = false;
    }
  }
  if (!along.empty()) {
    require(!corners, "a pipe with radii part way needs a rail without corners");
    std::vector<std::pair<double, double>> at{{0.0, 1.0}};
    for (const auto& [t, r] : along) {
      require(t > at.back().first + 1e-6 && t < 1 - 1e-6, "give the places part way in order, each between 0 and 1");
      require(r > kTol, "each radius must be more than zero");
      at.push_back({t, r / radius});
    }
    at.push_back({1.0, endRadius > 0 ? endRadius / radius : 1.0});
    TColgp_Array1OfPnt2d values(1, int(at.size()));
    // Circles set along the rail and lofted through: the size eases from each place to the next and
    // never goes past the ones given.
    BRepAdaptor_CompCurve whole(spine);
    const double first = whole.FirstParameter(), length = GCPnts_AbscissaPoint::Length(whole);
    require(length > kTol, "the rail is too short");
    std::vector<std::pair<double, double>> sections;   // place along the rail, size
    for (std::size_t i = 1; i < at.size(); ++i) {
      const int steps = std::max(6, int(std::ceil((at[i].first - at[i - 1].first) * 64)));
      for (int k = i == 1 ? 0 : 1; k <= steps; ++k) {
        const double f = double(k) / steps, eased = f * f * (3 - 2 * f);
        sections.push_back({at[i - 1].first + (at[i].first - at[i - 1].first) * f, radius * (at[i - 1].second + (at[i].second - at[i - 1].second) * eased)});
      }
    }
    BRepOffsetAPI_ThruSections loft(Standard_True, Standard_False);
    gp_Vec side;
    for (std::size_t i = 0; i < sections.size(); ++i) {
      const GCPnts_AbscissaPoint place(1e-7, whole, sections[i].first * length, first);
      require(place.IsDone(), "could not find the places along the rail");
      gp_Pnt here;
      gp_Vec way;
      whole.D1(place.Parameter(), here, way);
      require(way.Magnitude() > kTol, "the rail has no direction at one of the places");
      way.Normalize();
      // The circles' starting points are carried along so that the surface does not twist.
      if (i == 0) side = gp_Vec(gp_Ax2(here, gp_Dir(way)).XDirection());
      else side -= way * side.Dot(way);
      require(side.Magnitude() > kTol, "the rail turns too sharply");
      side.Normalize();
      const gp_Circ round(gp_Ax2(here, gp_Dir(way), gp_Dir(side)), sections[i].second);
      loft.AddWire(BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(round).Edge()).Wire());
    }
    loft.Build();
    require(loft.IsDone(), "the pipe failed; a radius may be too large for the bends");
    return fresh(loft.Shape(), "pipe");
  }
  if (endRadius > 0 && std::abs(endRadius - radius) > kTol) {   // the circle grows or shrinks evenly along the rail
    require(!corners, "a pipe with two radii needs a rail without corners");
    BRepOffsetAPI_MakePipeShell ps(spine);
    ps.SetMode(Standard_False);
    Handle(Law_Linear) law = new Law_Linear();
    law->Set(0, 1, 1, endRadius / radius);
    ps.SetLaw(w, law);
    ps.Build();
    require(ps.IsDone() && ps.MakeSolid(), "the pipe failed; a radius may be too large for the bends");
    return fresh(ps.Shape(), "pipe");
  }
  if (corners) {
    BRepOffsetAPI_MakePipeShell ps(spine);
    ps.SetMode(Standard_False);
    ps.SetTransitionMode(BRepBuilderAPI_RightCorner);
    ps.Add(w);
    ps.Build();
    require(ps.IsDone() && ps.MakeSolid(), "the pipe failed; the radius may be too large for the corners");
    return fresh(ps.Shape(), "pipe");
  }
  BRepOffsetAPI_MakePipe mk(spine, f);
  mk.Build();
  require(mk.IsDone(), "the pipe failed; the radius may be too large for the bends");
  return fresh(mk.Shape(), "pipe");
}

template <class Algo>
static NamedShape runBoolean(Algo& alg, const std::vector<NamedShape>& inputs, const char* op, const char* whenEmpty, bool merge = true) {
  alg.SetRunParallel(true);
  alg.SetFuzzyValue(1e-7);
  alg.SetNonDestructive(true);  // the inputs stay untouched, so a stop really leaves them as they were
  alg.Build(work::Progress().range());
  work::check();
  require(alg.IsDone() && !alg.HasErrors(), std::string("the ") + op + " failed");
  require(TopExp_Explorer(alg.Shape(), TopAbs_FACE).More(), whenEmpty);
  // Merge coplanar faces so the result is clean, then follow both histories.
  if (merge) alg.SimplifyResult(true, true);
  work::check();
  TopoDS_Shape r = unwrap(alg.Shape());
  return {r, propagateNames(inputs, r, &alg, nextTag(op))};
}

NamedShape booleanUnion(const std::vector<NamedShape>& shapes, bool mergeFaces) {
  require(shapes.size() >= 2, "select at least two objects to union");
  BRepAlgoAPI_Fuse alg;
  TopTools_ListOfShape args, tools;
  args.Append(shapes[0].shape);
  for (std::size_t i = 1; i < shapes.size(); ++i) tools.Append(shapes[i].shape);
  alg.SetArguments(args);
  alg.SetTools(tools);
  return runBoolean(alg, shapes, "union", "the union came out empty", mergeFaces);
}

NamedShape booleanDifference(const NamedShape& a, const std::vector<NamedShape>& toolsIn) {
  require(!toolsIn.empty(), "select the objects to subtract");
  BRepAlgoAPI_Cut alg;
  TopTools_ListOfShape args;
  args.Append(a.shape);
  alg.SetArguments(args);
  alg.SetTools(toList(toolsIn));
  std::vector<NamedShape> all{a};
  all.insert(all.end(), toolsIn.begin(), toolsIn.end());
  return runBoolean(alg, all, "difference", "nothing would be left of the object: the cutters cover all of it");
}

NamedShape booleanIntersection(const NamedShape& a, const NamedShape& b) {
  BRepAlgoAPI_Common alg;
  TopTools_ListOfShape args, tools;
  args.Append(a.shape);
  tools.Append(b.shape);
  alg.SetArguments(args);
  alg.SetTools(tools);
  return runBoolean(alg, {a, b}, "intersection", "the objects do not overlap");
}

bool sameExtent(const TopoDS_Shape& before, const TopoDS_Shape& after) {
  auto faces = [](const TopoDS_Shape& s) {
    int n = 0;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++n;
    return n;
  };
  // Every ordinary cut leaves new faces. (Fewer can be neighbours in one plane that were merged.)
  if (faces(after) > faces(before)) return false;
  auto near = [](double a, double b) { return std::abs(a - b) <= 1e-8 * std::max(std::abs(a), std::abs(b)); };
  if (!near(area(before), area(after))) return false;
  return !TopExp_Explorer(before, TopAbs_SOLID).More() || near(volume(before), volume(after));
}

NamedShape fillet(const NamedShape& s, double radius, const std::vector<std::string>& names) {
  require(radius > kTol, "the radius must be more than zero");
  BRepFilletAPI_MakeFillet mk(s.shape);
  if (names.empty()) {
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(s.shape, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i)
      if (!BRep_Tool::Degenerated(TopoDS::Edge(edges(i)))) mk.Add(radius, TopoDS::Edge(edges(i)));
  } else {
    for (auto& n : names) {
      TopoDS_Shape e = findEdge(s.shape, s.names, n);
      require(!e.IsNull(), "edge " + n + " no longer exists");
      mk.Add(radius, TopoDS::Edge(e));
    }
  }
  mk.Build();
  require(mk.IsDone(), "the fillet failed; try a smaller radius");
  return {mk.Shape(), propagateNames({s}, mk.Shape(), &mk, nextTag("fillet"))};
}

NamedShape chamfer(const NamedShape& s, double distance, const std::vector<std::string>& names) {
  require(distance > kTol, "the distance must be more than zero");
  BRepFilletAPI_MakeChamfer mk(s.shape);
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(s.shape, TopAbs_EDGE, edges);
  if (names.empty()) {
    for (int i = 1; i <= edges.Extent(); ++i)
      if (!BRep_Tool::Degenerated(TopoDS::Edge(edges(i)))) mk.Add(distance, TopoDS::Edge(edges(i)));
  } else {
    for (auto& n : names) {
      TopoDS_Shape e = findEdge(s.shape, s.names, n);
      require(!e.IsNull(), "edge " + n + " no longer exists");
      mk.Add(distance, TopoDS::Edge(e));
    }
  }
  mk.Build();
  require(mk.IsDone(), "the chamfer failed; try a smaller distance");
  return {mk.Shape(), propagateNames({s}, mk.Shape(), &mk, nextTag("chamfer"))};
}

NamedShape shell(const NamedShape& s, double thickness, const std::vector<std::string>& openFaces) {
  TopTools_ListOfShape faces;
  for (auto& n : openFaces) {
    TopoDS_Shape f = findFace(s.shape, s.names, n);
    require(!f.IsNull(), "face " + n + " no longer exists");
    faces.Append(f);
  }
  if (faces.IsEmpty()) {
    // No open faces: a closed hollow solid. OCCT's thick solid would return only the inner offset here,
    // so build the void ourselves: the outer shell plus the inward offset shell, reversed.
    BRepOffsetAPI_MakeOffsetShape off;
    // Sharp where the walls meet; rounded only where the kernel cannot do it sharp.
    off.PerformByJoin(s.shape, -std::abs(thickness), 1e-5, BRepOffset_Skin, false, false, GeomAbs_Intersection, false, work::Progress().range());
    work::check();
    if (!off.IsDone()) off.PerformByJoin(s.shape, -std::abs(thickness), 1e-5, BRepOffset_Skin, false, false, GeomAbs_Arc, false, work::Progress().range());
    work::check();
    require(off.IsDone(), "the shell failed; try a thinner wall");
    BRep_Builder bb;
    TopoDS_Solid solid;
    bb.MakeSolid(solid);
    for (TopExp_Explorer e(s.shape, TopAbs_SHELL); e.More(); e.Next()) bb.Add(solid, e.Current());
    for (TopExp_Explorer e(off.Shape(), TopAbs_SHELL); e.More(); e.Next()) bb.Add(solid, e.Current().Reversed());
    return {solid, propagateNames({s}, solid, static_cast<BRepBuilderAPI_MakeShape*>(nullptr), nextTag("shell"))};
  }
  BRepOffsetAPI_MakeThickSolid mk;
  mk.MakeThickSolidByJoin(s.shape, faces, -std::abs(thickness), 1e-5, BRepOffset_Skin, false, false, GeomAbs_Intersection, false, work::Progress().range());
  work::check();
  if (!mk.IsDone() || !BRepCheck_Analyzer(mk.Shape()).IsValid())
    mk.MakeThickSolidByJoin(s.shape, faces, -std::abs(thickness), 1e-5, BRepOffset_Skin, false, false, GeomAbs_Arc, false, work::Progress().range());
  work::check();
  mk.Build();
  require(mk.IsDone(), "the shell failed; try a thinner wall");
  return {mk.Shape(), propagateNames({s}, mk.Shape(), &mk, nextTag("shell"))};
}

NamedShape offsetSurface(const NamedShape& s, double distance, bool sharp) {
  require(std::abs(distance) > 1e-9, "the distance must not be zero");
  BRepOffsetAPI_MakeOffsetShape mk;
  mk.PerformByJoin(s.shape, distance, 1e-5, BRepOffset_Skin, false, false, sharp ? GeomAbs_Intersection : GeomAbs_Arc, false, work::Progress().range());
  work::check();
  require(mk.IsDone(), "the offset failed");
  TopoDS_Shape out = mk.Shape();
  // A solid with rounded edges comes back as its bare shell.
  if (TopExp_Explorer(s.shape, TopAbs_SOLID).More() && !TopExp_Explorer(out, TopAbs_SOLID).More())
    if (TopExp_Explorer e(out, TopAbs_SHELL); e.More() && BRep_Tool::IsClosed(e.Current())) {
      BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(e.Current()));
      if (ms.IsDone()) {
        TopoDS_Solid solid = ms.Solid();
        if (BRepLib::OrientClosedSolid(solid)) out = solid;
      }
    }
  return {out, propagateNames({s}, out, &mk, nextTag("offset"))};
}

// A surface given thickness: the face, its copy a distance away and the walls between them.
NamedShape thickenSurface(const NamedShape& s, double distance, bool sharp) {
  require(std::abs(distance) > 1e-9, "the distance must not be zero");
  require(!TopExp_Explorer(s.shape, TopAbs_SOLID).More(), "that is a solid already; use Shell, or Solid=No");
  // Several faces: the copies have to be trimmed or run on where they meet, and walls go round the outside only.
  if (TopExp_Explorer f(s.shape, TopAbs_FACE); f.More() && (f.Next(), f.More())) {
    BRepOffset_MakeOffset off(s.shape, distance, 1e-5, BRepOffset_Skin, false, false, sharp ? GeomAbs_Intersection : GeomAbs_Arc, true);
    require(off.IsDone(), "the surfaces could not be given thickness; try a smaller distance");
    TopoDS_Shape out = off.Shape();
    if (volume(out) < 0) out.Reverse();
    return {out, nameFresh(out, nextTag("thick"))};
  }
  BRepOffsetAPI_MakeThickSolid mk;
  mk.MakeThickSolidBySimple(s.shape, distance);
  require(mk.IsDone(), "the surface could not be given thickness");
  TopoDS_Shape out = mk.Shape();
  if (volume(out) < 0) out.Reverse();
  return {out, propagateNames({s}, out, &mk, nextTag("thick"))};
}

NamedShape cap(const NamedShape& s) {
  // Solids that are closed already stay as they are; everything else is sewn with the new faces.
  BRep_Builder bb;
  TopoDS_Compound loose;
  bb.MakeCompound(loose);
  std::vector<TopoDS_Shape> pieces;
  std::function<void(const TopoDS_Shape&)> sort = [&](const TopoDS_Shape& part) {
    if (part.ShapeType() == TopAbs_COMPOUND || part.ShapeType() == TopAbs_COMPSOLID) {
      for (TopoDS_Iterator it(part); it.More(); it.Next()) sort(it.Value());
    } else if (part.ShapeType() == TopAbs_SOLID) {
      bool closed = true;
      for (TopExp_Explorer e(part, TopAbs_SHELL); e.More(); e.Next()) closed = closed && BRep_Tool::IsClosed(e.Current());
      if (closed) pieces.push_back(part);
      else
        for (TopoDS_Iterator it(part); it.More(); it.Next()) bb.Add(loose, it.Value());
    } else {
      bb.Add(loose, part);
    }
  };
  sort(s.shape);
  require(TopExp_Explorer(loose, TopAbs_FACE).More(), "no flat openings to cap");
  ShapeAnalysis_FreeBounds fb(loose, 1e-4, false, false);
  TopoDS_Compound closed = fb.GetClosedWires();
  BRepBuilderAPI_Sewing sew(1e-4);
  sew.Add(loose);
  int added = 0;
  for (TopExp_Explorer e(closed, TopAbs_WIRE); e.More(); e.Next()) {
    BRepBuilderAPI_MakeFace mf(TopoDS::Wire(e.Current()), true);
    if (mf.IsDone()) {
      sew.Add(mf.Face());
      ++added;
    }
  }
  require(added > 0, "no flat openings to cap");
  sew.Perform(work::Progress().range());
  work::check();
  // Every body that comes out is kept: the closed ones as solids, the others as they are.
  std::vector<TopoDS_Shape> made;
  std::function<void(const TopoDS_Shape&)> gather = [&](const TopoDS_Shape& part) {
    if (part.ShapeType() == TopAbs_COMPOUND)
      for (TopoDS_Iterator it(part); it.More(); it.Next()) gather(it.Value());
    else
      made.push_back(part);
  };
  gather(sew.SewedShape());
  const bool alone = pieces.empty() && made.size() == 1;
  for (auto& part : made) {
    if (part.ShapeType() == TopAbs_SHELL && (alone || BRep_Tool::IsClosed(part)) &&
        BRepBuilderAPI_MakeSolid(TopoDS::Shell(part)).IsDone()) {
      ShapeFix_Solid fix;
      pieces.push_back(fix.SolidFromShell(TopoDS::Shell(part)));
    } else {
      pieces.push_back(part);
    }
  }
  require(!pieces.empty(), "no flat openings to cap");
  TopoDS_Shape r = pieces[0];
  if (pieces.size() > 1) {
    TopoDS_Compound all;
    bb.MakeCompound(all);
    for (auto& p : pieces) bb.Add(all, p);
    r = all;
  }
  BRepTools_History h;
  TopTools_IndexedMapOfShape inFaces;
  TopExp::MapShapes(s.shape, TopAbs_FACE, inFaces);
  for (int i = 1; i <= inFaces.Extent(); ++i)
    if (sew.IsModified(inFaces(i))) h.AddModified(inFaces(i), sew.Modified(inFaces(i)));
  return {r, propagateNames({s}, r, &h, nextTag("cap"))};
}

std::vector<NamedShape> explode(const NamedShape& s) {
  std::vector<NamedShape> out;
  if (auto m = mesh::of(s.shape)) {
    // At the unwelded edges.
    const auto parts = mesh::pieces(*m, true);
    require(parts.size() <= 5000, "this mesh would fall into more than 5000 pieces; weld it first");
    for (auto& f : parts) out.push_back({mesh::toShape(mesh::withFaces(*m, f)), {}});
    return out;
  }
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(s.shape, TopAbs_FACE, faces);
  if (faces.Extent() > 1) {
    for (int i = 1; i <= faces.Extent(); ++i) {
      FaceNames n;
      n.faces.push_back(i - 1 < (int)s.names.faces.size() ? s.names.faces[i - 1] : nextTag("face") + ".F1");
      out.push_back({faces(i), n});
    }
    return out;
  }
  if (faces.Extent() == 0) {
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(s.shape, TopAbs_EDGE, edges);
    if (edges.Extent() > 1)
      for (int i = 1; i <= edges.Extent(); ++i) out.push_back({edges(i), {}});
  }
  if (out.empty()) out.push_back(s);
  return out;
}

NamedShape section(const TopoDS_Shape& shape, const Plane& plane) {
  if (auto m = mesh::of(shape)) {
    std::vector<TopoDS_Shape> lines;
    for (auto l : mesh::section(*m, plane)) {
      const bool ring = l.size() > 3 && (l.front() - l.back()).length() < 1e-5;
      if (ring) l.pop_back();
      lines.push_back(polyline(l, ring).shape);
    }
    require(!lines.empty(), "the plane does not cut the object");
    return {lines.size() == 1 ? lines[0] : makeCompound(lines), {}};
  }
  if (auto parts = mesh::mixed(shape); !parts.empty()) {
    std::vector<TopoDS_Shape> cut;
    for (auto& p : parts) {
      try {
        cut.push_back(section(p, plane).shape);
      } catch (const GeometryError&) {
        // not reached by the plane
      }
    }
    require(!cut.empty(), "the plane does not cut the object");
    return {makeCompound(cut), {}};
  }
  BRepAlgoAPI_Section sec(shape, Pln(plane), false);
  sec.ComputePCurveOn1(true);
  sec.Approximation(true);
  sec.Build();
  require(sec.IsDone(), "the section failed");
  std::vector<TopoDS_Shape> edges;
  for (TopExp_Explorer e(sec.Shape(), TopAbs_EDGE); e.More(); e.Next()) edges.push_back(e.Current());
  require(!edges.empty(), "the plane does not cut the object");
  return joinCurves(edges, 1e-4);
}

NamedShape splitByPlane(const NamedShape& s, const Plane& plane) {
  BBox b = boundingBox(s.shape);
  double size = std::max(1.0, b.diagonal() * 2);
  Plane p = plane;
  // Centre a large square face on the plane near the object.
  Vec3 c = b.center();
  Vec3 n = p.normal();
  p.origin = c - n * ((c - plane.origin).dot(n)) - p.xAxis * size - p.yAxis * size;
  TopoDS_Face tool = BRepBuilderAPI_MakeFace(Pln(p), 0, 2 * size, 0, 2 * size).Face();
  BRepAlgoAPI_Splitter sp;
  TopTools_ListOfShape args, tools;
  args.Append(s.shape);
  tools.Append(tool);
  sp.SetArguments(args);
  sp.SetTools(tools);
  sp.Build();
  require(sp.IsDone() && !sp.HasErrors(), "the split failed");
  return {sp.Shape(), propagateNames({s}, sp.Shape(), &sp, nextTag("split"))};
}

// ---- transforms ---------------------------------------------------------------------

NamedShape transform(const NamedShape& s, const gp_Trsf& t) {
  if (auto m = mesh::of(s.shape))
    return {mesh::toShape(mesh::mapped(*m, [&](const Vec3& p) { return toVec(P(p).Transformed(t)); }, t.IsNegative())), s.names};
  if (auto parts = mesh::mixed(s.shape); !parts.empty()) {
    for (auto& p : parts) p = transform({p, {}}, t).shape;
    return {makeCompound(parts), s.names};
  }
  BRepBuilderAPI_Transform mk(s.shape, t, true);
  require(mk.IsDone(), "the transform failed");
  // A transform keeps the topology and its order, so names carry over by position.
  return {mk.Shape(), s.names};
}

NamedShape move(const NamedShape& s, const Vec3& d) {
  gp_Trsf t;
  t.SetTranslation(V(d));
  return transform(s, t);
}

NamedShape rotate(const NamedShape& s, const Vec3& c, const Vec3& axis, double angleDeg) {
  gp_Trsf t;
  t.SetRotation(gp_Ax1(P(c), D(axis)), angleDeg * kPi / 180.0);
  return transform(s, t);
}

NamedShape scale(const NamedShape& s, const Vec3& c, double f) {
  require(std::abs(f) > 1e-12, "the scale factor must not be zero");
  gp_Trsf t;
  t.SetScale(P(c), f);
  return transform(s, t);
}

NamedShape scaleNonUniform(const NamedShape& s, const Vec3& c, const Vec3& f) {
  if (auto m = mesh::of(s.shape))
    return {mesh::toShape(mesh::mapped(*m, [&](const Vec3& p) { return Vec3{c.x + (p.x - c.x) * f.x, c.y + (p.y - c.y) * f.y, c.z + (p.z - c.z) * f.z}; },
                                       f.x * f.y * f.z < 0)), s.names};
  gp_GTrsf g;
  g.SetValue(1, 1, f.x);
  g.SetValue(2, 2, f.y);
  g.SetValue(3, 3, f.z);
  g.SetTranslationPart(gp_XYZ(c.x * (1 - f.x), c.y * (1 - f.y), c.z * (1 - f.z)));
  BRepBuilderAPI_GTransform mk(s.shape, g, true);
  require(mk.IsDone(), "the scale failed");
  return {analytic::restore(mk.Shape(), s.shape, [c, f](const gp_Pnt& p) { return gp_Pnt(c.x + (p.X() - c.x) * f.x, c.y + (p.Y() - c.y) * f.y, c.z + (p.Z() - c.z) * f.z); }), s.names};
}

NamedShape mirror(const NamedShape& s, const Vec3& p, const Vec3& normal) {
  gp_Trsf t;
  t.SetMirror(gp_Ax2(P(p), D(normal)));
  return transform(s, t);
}

// ---- analysis -------------------------------------------------------------------------

namespace {

// Open CASCADE 8 can miss the farthest place of a free-form face (an ellipsoid of 40 came out as 39.83). Where its
// control points say that a face may reach past the box, the farthest place is looked for on the face itself.
void reachFarthest(const TopoDS_Shape& s, Bnd_Box& box) {
  constexpr double kSame = 1e-6;
  for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
    const TopoDS_Face face = TopoDS::Face(x.Current());
    if (BRep_Tool::Surface(face).IsNull()) continue;
    const BRepAdaptor_Surface on(face, false);
    if (const auto kind = on.GetType(); kind <= GeomAbs_Torus) continue;  // plane, cylinder, cone, ball, ring: exact already
    Bnd_Box hull;
    BRepBndLib::Add(face, hull, false);
    if (hull.IsVoid() || hull.IsOpen()) continue;
    std::array<double, 6> now{}, may{};
    auto corners = [](const Bnd_Box& b, std::array<double, 6>& c) { b.Get(c[0], c[1], c[2], c[3], c[4], c[5]); };
    corners(box, now), corners(hull, may);
    auto beyond = [&](double value, int side) { return side < 3 ? now[size_t(side)] - value : value - now[size_t(side)]; };
    bool any = false;
    for (int side = 0; side < 6; ++side) any = any || beyond(may[size_t(side)], side) > kSame;
    if (!any) continue;
    double u0, u1, v0, v1;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    if (!(u1 > u0) || !(v1 > v0) || Precision::IsInfinite(u0) || Precision::IsInfinite(u1) || Precision::IsInfinite(v0) || Precision::IsInfinite(v1)) continue;
    // a few places in every span, within reason
    const int nu = std::clamp(4 * on.NbUIntervals(GeomAbs_CN), 8, 64), nv = std::clamp(4 * on.NbVIntervals(GeomAbs_CN), 8, 64);
    auto valueAt = [&](double u, double v, int side) { return on.Value(u, v).Coord(side % 3 + 1) * (side < 3 ? -1 : 1); };
    std::array<double, 6> best;
    std::array<std::pair<double, double>, 6> at;
    best.fill(-1e300);
    for (int j = 0; j <= nv; ++j)
      for (int i = 0; i <= nu; ++i) {
        const double u = u0 + (u1 - u0) * i / nu, v = v0 + (v1 - v0) * j / nv;
        const gp_Pnt p = on.Value(u, v);
        for (int side = 0; side < 6; ++side)
          if (const double value = p.Coord(side % 3 + 1) * (side < 3 ? -1 : 1); value > best[size_t(side)]) best[size_t(side)] = value, at[size_t(side)] = {u, v};
      }
    for (int side = 0; side < 6; ++side) {
      if (beyond(may[size_t(side)], side) <= kSame) continue;
      auto [u, v] = at[size_t(side)];
      double value = best[size_t(side)], du = (u1 - u0) / nu, dv = (v1 - v0) / nv;
      for (int halved = 0; halved < 26;) {
        bool moved = false;
        for (int step = 0; step < 9; ++step) {
          const double nextU = std::clamp(u + (step % 3 - 1) * du, u0, u1), nextV = std::clamp(v + (step / 3 - 1) * dv, v0, v1);
          if (const double next = valueAt(nextU, nextV, side); next > value + 1e-12) value = next, u = nextU, v = nextV, moved = true;
        }
        if (!moved) du /= 2, dv /= 2, ++halved;
      }
      const double reached = side < 3 ? -value : value;
      if (beyond(reached, side) <= kSame) continue;
      // (cut away there? then the face's edges say how far it goes, and those are in the box)
      BRepTopAdaptor_FClass2d inside(face, Precision::PConfusion());
      if (inside.Perform(gp_Pnt2d(u, v)) == TopAbs_OUT) continue;
      box.Add(on.Value(u, v));
      corners(box, now);
    }
  }
}

}  // namespace

BBox boundingBox(const TopoDS_Shape& s, bool optimal) {
  BBox out;
  if (s.IsNull()) return out;
  if (auto m = mesh::of(s)) return mesh::box(*m);
  if (auto parts = mesh::mixed(s); !parts.empty()) {
    for (auto& p : parts) out.add(boundingBox(p, optimal));
    return out;
  }
  Bnd_Box b;
  if (optimal) BRepBndLib::AddOptimal(s, b, false, false);
  else BRepBndLib::Add(s, b, false);
  if (b.IsVoid()) return out;
  if (optimal && !b.IsOpen()) reachFarthest(s, b);
  double x0, y0, z0, x1, y1, z1;
  b.Get(x0, y0, z0, x1, y1, z1);
  out.add({x0, y0, z0});
  out.add({x1, y1, z1});
  return out;
}

BBox boundingBox(const Shape& s, bool optimal) {
  return s.flat() ? s.flat()->box(s.Location()) : boundingBox(s.get(), optimal);
}

GProp_GProps massProperties(const TopoDS_Shape& s, bool volume) {
  if (auto m = mesh::of(s)) {
    require(!volume || mesh::closed(*m), "an open mesh has no volume");
    return massProperties(mesh::toBrep(*m, false), volume);
  }
  GProp_GProps p;
  if (volume) BRepGProp::VolumeProperties(s, p, 1e-9, true);
  else BRepGProp::SurfaceProperties(s, p, 1e-9);
  return p;
}

double volume(const TopoDS_Shape& s) {
  if (auto m = mesh::of(s)) return mesh::closed(*m) ? std::abs(mesh::volume(*m)) : 0;
  return massProperties(s, true).Mass();
}

double area(const TopoDS_Shape& s) {
  if (auto m = mesh::of(s)) return mesh::area(*m);
  return massProperties(s, false).Mass();
}

double length(const TopoDS_Shape& s) {
  // Adaptive integration per edge: BRepGProp's fixed Gauss points are off by 0.1% on an ellipse.
  double total = 0;
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(s, TopAbs_EDGE, edges);
  for (int i = 1; i <= edges.Extent(); ++i) {
    const TopoDS_Edge& e = TopoDS::Edge(edges(i));
    if (BRep_Tool::Degenerated(e)) continue;
    BRepAdaptor_Curve c(e);
    total += GCPnts_AbscissaPoint::Length(c, c.FirstParameter(), c.LastParameter(), 1e-9);
  }
  return total;
}

Vec3 centroid(const TopoDS_Shape& s) {
  if (auto m = mesh::of(s)) return mesh::centroid(*m);
  GProp_GProps p;
  if (TopExp_Explorer(s, TopAbs_SOLID).More()) p = massProperties(s, true);
  else if (TopExp_Explorer(s, TopAbs_FACE).More()) p = massProperties(s, false);
  else BRepGProp::LinearProperties(s, p);
  return toVec(p.CentreOfMass());
}

double distance(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  const auto ma = mesh::of(a), mb = mesh::of(b);
  if (ma || mb) {
    const Mesh& m = ma ? *ma : *mb;
    const TopoDS_Shape& other = ma ? b : a;
    if (other.ShapeType() == TopAbs_VERTEX) {
      const Vec3 p = toVec(BRep_Tool::Pnt(TopoDS::Vertex(other)));
      return (mesh::closestPoint(m, p) - p).length();
    }
    // From the points of each to the other: close enough for picking and reports.
    double best = 1e300;
    const Mesh o = ma && mb ? *mb : Mesh{};
    std::vector<Vec3> pts = o.v;
    if (pts.empty())
      for (auto& l : tessellate(other).edgePolylines) pts.insert(pts.end(), l.begin(), l.end());
    for (std::size_t i = 0, step = std::max<std::size_t>(1, pts.size() / 500); i < pts.size(); i += step)
      best = std::min(best, (mesh::closestPoint(m, pts[i]) - pts[i]).length());
    return best;
  }
  BRepExtrema_DistShapeShape d(a, b);
  require(d.IsDone(), "could not measure the distance");
  return d.Value();
}

Vec3 closestPoint(const TopoDS_Shape& s, const Vec3& p) {
  if (auto m = mesh::of(s)) return mesh::closestPoint(*m, p);
  // Solids measure from their skin, so that a point inside still lands on the surface.
  TopoDS_Shape target = s;
  if (TopExp_Explorer(s, TopAbs_SOLID).More()) {
    std::vector<TopoDS_Shape> faces;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) faces.push_back(e.Current());
    target = makeCompound(faces);
  }
  BRepExtrema_DistShapeShape d(target, BRepBuilderAPI_MakeVertex(P(p)).Vertex());
  require(d.IsDone() && d.NbSolution() > 0, "could not find the nearest point");
  return toVec(d.PointOnShape1(1));
}

bool isValid(const TopoDS_Shape& s) { return !s.IsNull() && (mesh::isMesh(s) || BRepCheck_Analyzer(s).IsValid()); }

std::string describe(const TopoDS_Shape& s) {
  if (s.IsNull()) return "empty";
  if (auto m = mesh::of(s)) return mesh::describe(*m);
  TopTools_IndexedMapOfShape f, e, v, so;
  TopExp::MapShapes(s, TopAbs_FACE, f);
  TopExp::MapShapes(s, TopAbs_EDGE, e);
  TopExp::MapShapes(s, TopAbs_VERTEX, v);
  TopExp::MapShapes(s, TopAbs_SOLID, so);
  std::ostringstream os;
  if (so.Extent() == 1) os << "closed solid";
  else if (so.Extent() > 1) os << so.Extent() << " solids";
  else if (f.Extent() == 1) os << "surface";
  else if (f.Extent() > 1) os << "open polysurface";
  else if (e.Extent() > 0) os << (e.Extent() == 1 ? "curve" : "polycurve");
  else os << "point";
  if (f.Extent()) os << ", " << f.Extent() << " face" << (f.Extent() == 1 ? "" : "s");
  if (e.Extent()) os << ", " << e.Extent() << " edge" << (e.Extent() == 1 ? "" : "s");
  if (!isValid(s)) os << " (has geometry problems)";
  return os.str();
}

// ---- fabrication ------------------------------------------------------------------------

NamedShape flattenToPlane(const TopoDS_Shape& s, const Plane& plane) {
  Vec3 n = plane.normal();
  if (auto m = mesh::of(s)) return {mesh::toShape(mesh::mapped(*m, [&](const Vec3& p) { return p - n * n.dot(p - plane.origin); })), {}};
  // P' = P - n (n . (P - O))  ->  matrix I - n n^T, translation n (n . O)
  gp_GTrsf g;
  double m[3][3] = {{1 - n.x * n.x, -n.x * n.y, -n.x * n.z},
                    {-n.y * n.x, 1 - n.y * n.y, -n.y * n.z},
                    {-n.z * n.x, -n.z * n.y, 1 - n.z * n.z}};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) g.SetValue(r + 1, c + 1, m[r][c]);
  double k = n.dot(plane.origin);
  g.SetTranslationPart(gp_XYZ(n.x * k, n.y * k, n.z * k));
  // Flattening only makes sense for curves; take the edges.
  std::vector<TopoDS_Shape> edges;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    BRepBuilderAPI_GTransform mk(e.Current(), g, true);
    if (mk.IsDone()) edges.push_back(analytic::restore(mk.Shape(), e.Current()));
  }
  require(!edges.empty(), "nothing to flatten");
  return {makeCompound(edges), {}};
}

Make2DResult make2D(const std::vector<TopoDS_Shape>& given, const Vec3& viewDir, const Vec3& up, bool exact) {
  require(!given.empty(), "select objects to draw");
  std::vector<TopoDS_Shape> shapes = given;
  for (auto& s : shapes)
    if (auto m = mesh::of(s)) s = mesh::toBrep(*m, true);
  Vec3 toEye = (-viewDir).normalized();
  Vec3 x = up.cross(toEye).normalized();
  require(x.length() > 0.5, "the up direction must not be parallel to the view");
  HLRAlgo_Projector proj(gp_Ax2(gp_Pnt(0, 0, 0), D(toEye), D(x)));
  Make2DResult r;
  std::vector<TopoDS_Shape> vis, hid;
  auto collect = [](std::vector<TopoDS_Shape>& v, const TopoDS_Shape& s) {
    if (!s.IsNull()) v.push_back(s);
  };
  if (exact) {
    Handle(HLRBRep_Algo) algo = new HLRBRep_Algo();
    for (auto& s : shapes) algo->Add(s);
    algo->Projector(proj);
    algo->Update();
    algo->Hide();
    HLRBRep_HLRToShape out(algo);
    collect(vis, out.VCompound());
    collect(vis, out.OutLineVCompound());
    collect(vis, out.Rg1LineVCompound());
    collect(hid, out.HCompound());
    collect(hid, out.OutLineHCompound());
  } else {
    Handle(HLRBRep_PolyAlgo) algo = new HLRBRep_PolyAlgo();
    for (auto& s : shapes) algo->Load(s);
    algo->Projector(proj);
    algo->Update();
    HLRBRep_PolyHLRToShape out;
    out.Update(algo);
    collect(vis, out.VCompound());
    collect(vis, out.OutLineVCompound());
    collect(hid, out.HCompound());
  }
  r.visible = makeCompound(vis);
  r.hidden = makeCompound(hid);
  // Fill in 3D curves for the 2D results so they can be displayed and exported.
  BRepLib::BuildCurves3d(r.visible);
  BRepLib::BuildCurves3d(r.hidden);
  return r;
}

NamedShape flatProfile(const TopoDS_Shape& s) {
  TopoDS_Face best;
  double bestArea = -1;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
    if (a.GetType() != GeomAbs_Plane) continue;
    double ar = faceArea(e.Current());
    if (ar > bestArea) {
      bestArea = ar;
      best = TopoDS::Face(e.Current());
    }
  }
  require(!best.IsNull(), "no flat face found");
  BRepAdaptor_Surface a(best);
  gp_Pln pl = a.Plane();
  gp_Ax3 ax = pl.Position();
  if (best.Orientation() == TopAbs_REVERSED) ax.ZReverse();
  gp_Trsf t;
  t.SetTransformation(ax);
  BRepBuilderAPI_Transform mk(best, t, true);
  return fresh(mk.Shape(), "profile");
}

}  // namespace ak::geom
