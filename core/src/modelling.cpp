// Curve, transform and solid tools. See modelling.hpp.
#include <functional>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <akriti/modelling.hpp>
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include "occt_util.hpp"
#include "curve_chain.hpp"

#include <BOPAlgo_MakerVolume.hxx>
#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <akriti/work.hpp>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepAlgoAPI_BuilderAlgo.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepCheck_ListOfStatus.hxx>
#include <BRepCheck_Result.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GCPnts_UniformAbscissa.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GC_MakeSegment.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_Hyperbola.hxx>
#include <Geom_Parabola.hxx>
#include <Geom_Plane.hxx>
#include <Geom_Surface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax3.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Mat.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace ak::mdl {

using occ::D;
using occ::P;
using occ::V;
using occ::toVec;

namespace {

constexpr double kPi = 3.14159265358979323846;

void require(bool ok, const char* msg) {
  if (!ok) throw GeometryError(msg);
}

Vec3 perpendicularTo(const Vec3& n, const Vec3& hint) {
  Vec3 h = hint - n * hint.dot(n);
  if (h.length() < 1e-9) {
    Vec3 a = std::abs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    h = a - n * a.dot(n);
  }
  return h.normalized();
}

TopoDS_Shape edgeOf(const Handle(Geom_Curve)& c) {
  BRepBuilderAPI_MakeEdge mk(c);
  require(mk.IsDone(), "could not make the curve");
  return mk.Edge();
}

TopoDS_Shape interpolate(const std::vector<Vec3>& pts, bool closed = false) {
  require(pts.size() >= 2, "need at least two points");
  Handle(TColgp_HArray1OfPnt) a = new TColgp_HArray1OfPnt(1, int(pts.size()));
  for (std::size_t i = 0; i < pts.size(); ++i) a->SetValue(int(i) + 1, P(pts[i]));
  GeomAPI_Interpolate in(a, closed, 1e-9);
  in.Perform();
  require(in.IsDone(), "could not fit a curve through the points");
  return edgeOf(in.Curve());
}

// The curve as one wire, so the adaptor follows edge orientation and order.
TopoDS_Wire wireOf(const TopoDS_Shape& s) {
  require(!s.IsNull(), "no curve");
  if (s.ShapeType() == TopAbs_WIRE) return TopoDS::Wire(s);
  if (s.ShapeType() == TopAbs_EDGE) return BRepBuilderAPI_MakeWire(TopoDS::Edge(s)).Wire();
  TopExp_Explorer w(s, TopAbs_WIRE);
  if (w.More()) return TopoDS::Wire(w.Current());
  BRepBuilderAPI_MakeWire mk;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) mk.Add(TopoDS::Edge(e.Current()));
  require(mk.IsDone(), "the curve's pieces do not join end to end");
  return mk.Wire();
}

struct EndInfo {
  Vec3 p, t, k;  // point, unit tangent along the curve, curvature vector
  Vec3 j;        // how the curvature changes along the curve (third derivative by length)
};

EndInfo evalAt(const BRepAdaptor_CompCurve& cc, double u) {
  gp_Pnt p;
  gp_Vec d1, d2, d3;
  cc.D3(u, p, d1, d2, d3);
  Vec3 v1 = toVec(d1), v2 = toVec(d2), v3 = toVec(d3);
  double l2 = v1.dot(v1);
  require(l2 > 1e-24, "the curve has no direction at its end");
  Vec3 t = v1 / std::sqrt(l2);
  Vec3 k = (v2 - t * v2.dot(t)) / l2;
  const double v = std::sqrt(l2), dv = v2.dot(t), ddv = v3.dot(t) + (v2.dot(v2) - dv * dv) / v;
  Vec3 j = (v3 - k * (3 * v * dv) - t * ddv) / (l2 * v);
  return {toVec(p), t, k, j};
}

// The ends of two curves to be joined: c1's end with an outward tangent, c2's end with the tangent
// pointing into c2. The end nearest a given place; where none is given, the one nearest the other curve's.
void facingEnds(const TopoDS_Shape& c1, const TopoDS_Shape& c2, const Vec3* near1, const Vec3* near2, EndInfo& e1, EndInfo& e2) {
  BRepAdaptor_CompCurve a(wireOf(c1)), b(wireOf(c2));
  EndInfo as = evalAt(a, a.FirstParameter()), ae = evalAt(a, a.LastParameter());
  EndInfo bs = evalAt(b, b.FirstParameter()), be = evalAt(b, b.LastParameter());
  double best = 1e300;
  int pick = 0;
  const EndInfo* A[2] = {&as, &ae};
  const EndInfo* B[2] = {&bs, &be};
  auto wanted = [](const EndInfo* const* e, const Vec3* at) { return !at ? -1 : (e[1]->p - *at).length() < (e[0]->p - *at).length() ? 1 : 0; };
  const int wantA = wanted(A, near1), wantB = wanted(B, near2);
  const bool same = c1.IsSame(c2);
  require(!same || wantA < 0 || wantA != wantB, "pick two different ends");
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 2; ++j) {
      if ((wantA >= 0 && i != wantA) || (wantB >= 0 && j != wantB) || (same && i == j)) continue;
      double d = (A[i]->p - B[j]->p).length();
      if (d < best) best = d, pick = i * 2 + j;
    }
  e1 = *A[pick / 2];
  e2 = *B[pick % 2];
  if (pick / 2 == 0) e1.t = -e1.t, e1.j = -e1.j;  // leaving c1 from its start: go backwards
  if (pick % 2 == 1) e2.t = -e2.t, e2.j = -e2.j;  // entering c2 at its end: go backwards into it
  require(best > 1e-9, "the curve ends already touch");
}

TopoDS_Shape asBSplineEdge(const Handle(Geom_Curve)& c) {
  return edgeOf(GeomConvert::CurveToBSplineCurve(c));
}

std::vector<TopoDS_Face> facesOf(const TopoDS_Shape& s) {
  std::vector<TopoDS_Face> out;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) out.push_back(TopoDS::Face(e.Current()));
  return out;
}

// Nearest point on a set of faces: face index, uv and the unit normal (face orientation honoured).
struct SurfHit {
  int face = -1;
  double u = 0, v = 0, gap = 1e300;
  Vec3 p, n;
};

SurfHit projectOnFaces(const std::vector<TopoDS_Face>& faces, const std::vector<Handle(ShapeAnalysis_Surface)>& sas,
                       const Vec3& q) {
  SurfHit best;
  for (std::size_t i = 0; i < faces.size(); ++i) {
    gp_Pnt2d uv = sas[i]->ValueOfUV(P(q), 1e-7);
    double gap = sas[i]->Gap();
    if (gap < best.gap) {
      best.gap = gap;
      best.face = int(i);
      best.u = uv.X();
      best.v = uv.Y();
    }
  }
  require(best.face >= 0, "the surface has no faces");
  gp_Pnt p;
  gp_Vec du, dv;
  sas[best.face]->Surface()->D1(best.u, best.v, p, du, dv);
  Vec3 n = toVec(du).cross(toVec(dv)).normalized();
  if (faces[best.face].Orientation() == TopAbs_REVERSED) n = -n;
  best.p = toVec(p);
  best.n = n;
  return best;
}

TopoDS_Shape compoundOf(const std::vector<TopoDS_Shape>& v) {
  TopoDS_Compound c;
  BRep_Builder b;
  b.MakeCompound(c);
  for (auto& s : v) b.Add(c, s);
  return c;
}

}  // namespace

// ---- curves -------------------------------------------------------------------------------

TopoDS_Shape helix(const Vec3& a, const Vec3& b, double radius, double turns, bool leftHanded, const Vec3& startDir) {
  Vec3 axis = b - a;
  double h = axis.length();
  require(h > 1e-9, "the helix axis needs two different points");
  require(radius > 0, "the radius must be more than zero");
  require(turns > 0, "the number of turns must be more than zero");
  Vec3 z = axis / h, x = perpendicularTo(z, startDir), y = z.cross(x);
  if (leftHanded) y = -y;
  int n = std::max(64, int(std::ceil(turns * 48)));
  std::vector<Vec3> pts;
  for (int i = 0; i <= n; ++i) {
    double t = double(i) / n, ang = 2 * kPi * turns * t;
    pts.push_back(a + z * (h * t) + x * (radius * std::cos(ang)) + y * (radius * std::sin(ang)));
  }
  return interpolate(pts);
}

TopoDS_Shape coil(const TopoDS_Shape& path, double radius, double radius1, double turns, bool leftHanded) {
  require(radius >= 0 && radius1 >= 0 && (radius > 0 || radius1 > 0), "the radii must be zero or more, and not both zero");
  require(turns > 0, "the number of turns must be more than zero");
  require(turns <= 2000, "that is too many turns");
  const int n = std::max(64, int(std::ceil(turns * 48)));
  const std::vector<Vec3> along = divideCount(path, n);
  require(along.size() >= 3, "that curve is too short to wind round");
  const int last = int(along.size()) - 1;
  auto way = [&](int i) { return (along[std::min(i + 1, last)] - along[std::max(i - 1, 0)]).normalized(); };
  // A frame carried along the curve with as little turning of its own as it can.
  Vec3 x = perpendicularTo(way(0), Vec3{0, 0, 1});
  std::vector<Vec3> pts;
  for (int i = 0; i <= last; ++i) {
    const Vec3 t = way(i);
    Vec3 kept = x - t * x.dot(t);
    x = kept.length() > 1e-9 ? kept.normalized() : perpendicularTo(t, x);
    const Vec3 y = t.cross(x) * (leftHanded ? -1.0 : 1.0);
    const double angle = 2 * kPi * turns * i / last;
    const double out = radius + (radius1 - radius) * i / last;
    pts.push_back(along[i] + x * (out * std::cos(angle)) + y * (out * std::sin(angle)));
  }
  return interpolate(pts);
}

TopoDS_Shape spiral(const Vec3& a, const Vec3& b, double r1, double r2, double turns, const Vec3& normal,
                    const Vec3& startDir, bool clockwise) {
  require(r1 >= 0 && r2 >= 0 && (r1 > 0 || r2 > 0), "the radii must be zero or more, and not both zero");
  require(turns > 0, "the number of turns must be more than zero");
  Vec3 axis = b - a;
  double h = axis.length();
  Vec3 z = h > 1e-9 ? axis / h : normal.normalized();
  Vec3 x = perpendicularTo(z, startDir), y = z.cross(x);
  if (clockwise) y = -y;
  int n = std::max(64, int(std::ceil(turns * 48)));
  std::vector<Vec3> pts;
  for (int i = 0; i <= n; ++i) {
    double t = double(i) / n, ang = 2 * kPi * turns * t, r = r1 + (r2 - r1) * t;
    pts.push_back(a + z * (h * t) + x * (r * std::cos(ang)) + y * (r * std::sin(ang)));
  }
  return interpolate(pts);
}

TopoDS_Shape catenary(const Vec3& a0, const Vec3& b0, double sag, const Vec3& upIn) {
  require(sag > 0, "the sag must be more than zero");
  Vec3 up = upIn.normalized();
  Vec3 lo = a0, hi = b0;
  bool swapped = false;
  if ((b0 - a0).dot(up) < 0) std::swap(lo, hi), swapped = true;
  Vec3 d = hi - lo;
  double hdiff = d.dot(up);
  Vec3 horiz = d - up * hdiff;
  double L = horiz.length();
  require(L > 1e-9, "the two ends are one above the other; a chain needs some horizontal span");
  Vec3 xd = horiz / L;
  // L = a [acosh(1+s/a) + acosh(1+(h+s)/a)]; grows with a.
  auto span = [&](double aa) { return aa * (std::acosh(1 + sag / aa) + std::acosh(1 + (hdiff + sag) / aa)); };
  double lo_a = 1e-9 * (L + sag), hi_a = 1.0;
  while (span(hi_a) < L) hi_a *= 2;
  for (int i = 0; i < 200; ++i) {
    double m = 0.5 * (lo_a + hi_a);
    (span(m) < L ? lo_a : hi_a) = m;
  }
  double aa = 0.5 * (lo_a + hi_a);
  double x0 = aa * std::acosh(1 + sag / aa);  // lowest point, measured from the lower end
  double c = -sag - aa;
  std::vector<Vec3> pts;
  const int n = 64;
  for (int i = 0; i <= n; ++i) {
    double x = L * i / n;
    double y = aa * std::cosh((x - x0) / aa) + c;
    pts.push_back(lo + xd * x + up * y);
  }
  pts.front() = lo;
  pts.back() = hi;
  if (swapped) std::reverse(pts.begin(), pts.end());
  return interpolate(pts);
}

namespace {
// The chain between two ends that hangs `sag` below the lower one: its length, and its height (above the
// lower end) at `x` along the level from the lower end. `L` is the level span and `h` the difference in height.
std::pair<double, double> chainAt(double L, double h, double sag, double x) {
  auto span = [&](double a) { return a * (std::acosh(1 + sag / a) + std::acosh(1 + (h + sag) / a)); };
  double lo = 1e-9 * (L + sag), hi = 1.0;
  while (span(hi) < L) hi *= 2;
  for (int i = 0; i < 200; ++i) {
    const double m = 0.5 * (lo + hi);
    (span(m) < L ? lo : hi) = m;
  }
  const double a = 0.5 * (lo + hi), x0 = a * std::acosh(1 + sag / a);
  return {a * (std::sinh((L - x0) / a) + std::sinh(x0 / a)), a * std::cosh((x - x0) / a) - sag - a};
}
struct Span {
  double L, h;
  Vec3 lo, along;
};
Span chainSpan(const Vec3& a, const Vec3& b, const Vec3& up) {
  const Vec3 lo = (b - a).dot(up) < 0 ? b : a, hi = (b - a).dot(up) < 0 ? a : b, d = hi - lo;
  const double h = d.dot(up);
  const Vec3 level = d - up * h;
  require(level.length() > 1e-9, "the two ends are one above the other; a chain needs some horizontal span");
  return {level.length(), h, lo, level / level.length()};
}
// The sag at which `over` turns from false to true.
double sagWhere(double L, const std::function<bool(double)>& over) {
  double lo = 1e-6 * L, hi = L;
  for (int i = 0; i < 40 && !over(hi); ++i) hi *= 2;
  for (int i = 0; i < 100; ++i) {
    const double m = 0.5 * (lo + hi);
    (over(m) ? hi : lo) = m;
  }
  return 0.5 * (lo + hi);
}
}  // namespace

double catenarySagForLength(const Vec3& a, const Vec3& b, double length, const Vec3& up) {
  const Span s = chainSpan(a, b, up.normalized());
  const double least = chainAt(s.L, s.h, 1e-6 * s.L, 0).first;
  require(length > least * (1 + 1e-9), ("the chain must be longer than " + std::to_string(least)).c_str());
  require(length < 1000 * s.L, "that chain is too long for its span");
  return sagWhere(s.L, [&](double sag) { return chainAt(s.L, s.h, sag, 0).first >= length; });
}

double catenarySagThrough(const Vec3& a, const Vec3& b, const Vec3& through, const Vec3& upIn) {
  const Vec3 up = upIn.normalized();
  const Span s = chainSpan(a, b, up);
  const double x = (through - s.lo).dot(s.along), y = (through - s.lo).dot(up);
  require(x > 1e-9 && x < s.L - 1e-9, "pick a point between the two ends");
  require(y < chainAt(s.L, s.h, 1e-6 * s.L, x).second, "pick a point lower down: the chain cannot go through that one");
  return sagWhere(s.L, [&](double sag) { return chainAt(s.L, s.h, sag, x).second <= y; });
}

TopoDS_Shape parabola(const Vec3& vertex, const Vec3& focus, const Vec3& end, const Vec3& fallbackNormal) {
  Vec3 ax = focus - vertex;
  double f = ax.length();
  require(f > 1e-9, "the focus must be away from the vertex");
  ax = ax / f;
  Vec3 side = end - vertex;
  Vec3 yd = side - ax * side.dot(ax);
  if (yd.length() < 1e-9) yd = fallbackNormal.cross(ax);
  require(yd.length() > 1e-9, "pick an end point off the axis");
  double w = (end - vertex).dot(yd.normalized());
  yd = yd.normalized();
  double u = std::abs(w) > 1e-9 ? std::abs(w) : 4 * f;
  gp_Ax2 a2(P(vertex), D(ax.cross(yd)), D(ax));
  Handle(Geom_Parabola) pc = new Geom_Parabola(a2, f);
  return asBSplineEdge(new Geom_TrimmedCurve(pc, -u, u));
}

TopoDS_Shape hyperbola(const Vec3& centre, const Vec3& vertex, const Vec3& end, const Vec3& fallbackNormal) {
  Vec3 ax = vertex - centre;
  double a = ax.length();
  require(a > 1e-9, "the vertex must be away from the centre");
  ax = ax / a;
  Vec3 rel = end - centre;
  double x = rel.dot(ax);
  Vec3 yv = rel - ax * x;
  double y = yv.length();
  require(x > a * (1 + 1e-9), "the end point must lie beyond the vertex, away from the centre");
  require(y > 1e-9, "pick an end point off the axis");
  Vec3 yd = yv / y;
  (void)fallbackNormal;
  double u = std::acosh(x / a);
  double bb = y / std::sinh(u);
  gp_Ax2 a2(P(centre), D(ax.cross(yd)), D(ax));
  Handle(Geom_Hyperbola) hc = new Geom_Hyperbola(a2, a, bb);
  return asBSplineEdge(new Geom_TrimmedCurve(hc, -u, u));
}

TopoDS_Shape conic(const Vec3& s, const Vec3& apex, const Vec3& e, double rho) {
  require(rho > 0 && rho < 1, "rho must be between 0 and 1 (0.5 is a parabola)");
  require((apex - s).cross(e - s).length() > 1e-12, "the apex must be off the line from start to end");
  TColgp_Array1OfPnt poles(1, 3);
  poles(1) = P(s);
  poles(2) = P(apex);
  poles(3) = P(e);
  TColStd_Array1OfReal w(1, 3);
  w(1) = 1;
  w(2) = rho / (1 - rho);
  w(3) = 1;
  Handle(Geom_BezierCurve) bz = new Geom_BezierCurve(poles, w);
  return asBSplineEdge(bz);
}

TopoDS_Shape arcBlend(const TopoDS_Shape& c1, const TopoDS_Shape& c2, const Vec3* near1, const Vec3* near2, double ratio) {
  require(ratio > 0.01 && ratio < 100, "the ratio is between 0.01 and 100");
  EndInfo e1, e2;
  facingEnds(c1, c2, near1, near2, e1, e2);
  Vec3 p0 = e1.p, t0 = e1.t, p1 = e2.p, t1 = e2.t;
  Vec3 v = p1 - p0;
  Vec3 t = t0 + t1;
  double vt = ratio * v.dot(t0) + v.dot(t1), vv = v.dot(v), tt = 1 - t0.dot(t1);
  // Ends that run the same way: any place on the line between them does, and the ratio says which.
  Vec3 pm = p0 + v * (ratio / (1 + ratio));
  if (tt >= 1e-9) {
    // The two tangent lengths are d1 = ratio * d2; the arcs meet on the line between their ends.
    const double d2 = (-vt + std::sqrt(vt * vt + 2 * ratio * tt * vv)) / (2 * ratio * tt), d1 = ratio * d2;
    require(std::isfinite(d2) && d2 > 0, "these ends cannot be joined by two arcs");
    pm = ((p0 + t0 * d1) * d2 + (p1 - t1 * d2) * d1) * (1.0 / (d1 + d2));
  } else {
    require(v.dot(t0) > 0 || v.cross(t0).length() > 1e-9 * std::sqrt(vv), "these ends cannot be joined by two arcs");
  }
  BRepBuilderAPI_MakeWire mk;
  auto piece = [&](const Vec3& from, const Vec3& dir, const Vec3& to, bool rev) {
    if ((to - from).cross(dir).length() < 1e-10 * std::max(1.0, (to - from).length())) {
      mk.Add(TopoDS::Edge(edgeOf(Handle(Geom_TrimmedCurve)(GC_MakeSegment(P(from), P(to)).Value()))));
      return;
    }
    GC_MakeArcOfCircle arc(P(from), V(dir), P(to));
    require(arc.IsDone(), "could not make the blend arcs");
    Handle(Geom_Curve) cu = Handle(Geom_TrimmedCurve)(arc.Value());
    if (rev) cu = cu->Reversed();
    mk.Add(TopoDS::Edge(edgeOf(cu)));
  };
  piece(p0, t0, pm, false);
  piece(p1, -t1, pm, true);
  require(mk.IsDone(), "could not join the blend arcs");
  return mk.Wire();
}

TopoDS_Shape blendCrv(const TopoDS_Shape& c1, const TopoDS_Shape& c2, int first, int second, double bulge, const Vec3* near1, const Vec3* near2) {
  require(first >= 0 && first <= 3 && second >= 0 && second <= 3, "continuity is Position, Tangency, Curvature or G3");
  EndInfo e1, e2;
  facingEnds(c1, c2, near1, near2, e1, e2);
  // A Bezier of just the degree the two ends need; each end's poles repeat its derivatives by length.
  const int n = first + second + 1;
  const double h = bulge * (e2.p - e1.p).length() / (n <= 5 ? 3.0 : 4.0);   // distance between the first two poles
  const double s = n * h;                                                    // speed at the ends
  std::vector<Vec3> p(std::size_t(n) + 1);
  p[0] = e1.p, p[std::size_t(n)] = e2.p;
  auto at = [&](int i) -> Vec3& { return p[std::size_t(i)]; };
  if (first >= 1) at(1) = e1.p + e1.t * h;
  if (second >= 1) at(n - 1) = e2.p - e2.t * h;
  if (first >= 2) at(2) = at(1) * 2 - at(0) + e1.k * (s * s / (n * (n - 1.0)));
  if (second >= 2) at(n - 2) = at(n - 1) * 2 - at(n) + e2.k * (s * s / (n * (n - 1.0)));
  if (first >= 3) at(3) = at(0) - at(1) * 3 + at(2) * 3 + e1.j * (s * s * s / (n * (n - 1.0) * (n - 2)));
  if (second >= 3) at(n - 3) = at(n) - at(n - 1) * 3 + at(n - 2) * 3 - e2.j * (s * s * s / (n * (n - 1.0) * (n - 2)));
  TColgp_Array1OfPnt poles(1, n + 1);
  for (int i = 0; i <= n; ++i) poles(i + 1) = P(at(i));
  return asBSplineEdge(new Geom_BezierCurve(poles));
}

void curveEnds(const TopoDS_Shape& c, Vec3& start, Vec3& end, Vec3& ts, Vec3& te) {
  BRepAdaptor_CompCurve cc(wireOf(c));
  EndInfo s = evalAt(cc, cc.FirstParameter()), e = evalAt(cc, cc.LastParameter());
  start = s.p, end = e.p, ts = s.t, te = e.t;
}

TopoDS_Shape closeCrv(const TopoDS_Shape& c, bool moveEnd) {
  Vec3 s, e, ts, te;
  curveEnds(c, s, e, ts, te);
  require((s - e).length() > 1e-7, "the curve is already closed");
  TopoDS_Wire w = wireOf(c);
  int edges = 0;
  for (TopExp_Explorer x(w, TopAbs_EDGE); x.More(); x.Next()) ++edges;
  if (moveEnd) {
    // The last piece is bent so that its end lies on the start; the others stay as they are.
    Chain k(c);
    auto& last = k.segs.back();
    Handle(Geom_BSplineCurve) bs = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(last.c, std::min(last.a, last.b), std::max(last.a, last.b)));
    if (last.a > last.b) bs->Reverse();
    bs->SetPole(bs->NbPoles(), P(k.point(0)));
    require(bs->StartPoint().Distance(bs->EndPoint()) > 1e-7 || edges == 1, "the last piece would shrink to nothing; use Method Line");
    last = {bs, bs->FirstParameter(), bs->LastParameter()};
    return k.shape();
  }
  BRepBuilderAPI_MakeWire mk(w);
  mk.Add(TopoDS::Edge(edgeOf(Handle(Geom_TrimmedCurve)(GC_MakeSegment(P(e), P(s)).Value()))));
  require(mk.IsDone(), "could not close the curve");
  return mk.Wire();
}

std::vector<Vec3> divideCount(const TopoDS_Shape& c, int segments) {
  require(segments >= 1, "divide into one or more segments");
  BRepAdaptor_CompCurve cc(wireOf(c));
  bool closed = cc.IsClosed() || cc.Value(cc.FirstParameter()).Distance(cc.Value(cc.LastParameter())) < 1e-7;
  GCPnts_UniformAbscissa ua(cc, segments + 1);
  require(ua.IsDone(), "could not divide the curve");
  std::vector<Vec3> out;
  for (int i = 1; i <= ua.NbPoints(); ++i) out.push_back(toVec(cc.Value(ua.Parameter(i))));
  if (closed && out.size() > 1) out.pop_back();
  return out;
}

std::vector<Vec3> divideLength(const TopoDS_Shape& c, double length) {
  require(length > 0, "the length must be more than zero");
  BRepAdaptor_CompCurve cc(wireOf(c));
  double L = GCPnts_AbscissaPoint::Length(cc);
  require(length <= L + 1e-9, "the length is longer than the curve");
  std::vector<Vec3> out;
  for (double s = 0; s <= L + 1e-9; s += length) {
    GCPnts_AbscissaPoint ap(cc, std::min(s, L), cc.FirstParameter());
    out.push_back(toVec(cc.Value(ap.Parameter())));
  }
  // Where the length goes exactly into a closed curve, the last point lies on the first.
  if (out.size() > 1 && (out.back() - out.front()).length() < 1e-6) out.pop_back();
  return out;
}

TopoDS_Shape fitCrv(const TopoDS_Shape& c, int degree, double tol, int* poleCount) {
  require(degree >= 1 && degree <= 11, "the degree must be from 1 to 11");
  require(tol > 0, "the tolerance must be more than zero");
  Handle(BRepAdaptor_CompCurve) hc = new BRepAdaptor_CompCurve(wireOf(c));
  GeomAbs_Shape cont = degree >= 3 ? GeomAbs_C2 : degree == 2 ? GeomAbs_C1 : GeomAbs_C0;
  GeomConvert_ApproxCurve ap(hc, tol, cont, 400, degree);
  require(ap.HasResult(), "could not fit the curve within that tolerance");
  Handle(Geom_BSplineCurve) bs = ap.Curve();
  if (bs->Degree() < degree) bs->IncreaseDegree(degree);
  if (poleCount) *poleCount = bs->NbPoles();
  return BRepBuilderAPI_MakeWire(TopoDS::Edge(edgeOf(bs))).Wire();
}

namespace {

// One smooth stretch of a curve, offset across a surface: the points, and how far past each end they
// were carried on so that neighbouring stretches can meet in a sharp corner.
struct OffsetRun {
  std::vector<Vec3> pts;
  std::size_t first = 0, last = 0;   // the points of the two real ends
};

// The wire cut where its direction jumps.
std::vector<std::vector<TopoDS_Edge>> smoothRuns(const TopoDS_Wire& w, double kinkDegrees = 1.0) {
  std::vector<std::vector<TopoDS_Edge>> runs;
  Vec3 before;
  auto tangents = [](const TopoDS_Edge& e, Vec3& start, Vec3& end) {
    BRepAdaptor_Curve c(e);
    gp_Pnt p;
    gp_Vec a, b;
    c.D1(c.FirstParameter(), p, a);
    c.D1(c.LastParameter(), p, b);
    start = toVec(a).normalized(), end = toVec(b).normalized();
    if (e.Orientation() == TopAbs_REVERSED) std::swap(start, end), start = -start, end = -end;
  };
  const double smooth = std::cos(kinkDegrees * M_PI / 180.0);
  Vec3 firstTangent;
  for (BRepTools_WireExplorer ex(w); ex.More(); ex.Next()) {
    if (BRep_Tool::Degenerated(ex.Current())) continue;
    Vec3 s, e;
    tangents(ex.Current(), s, e);
    if (runs.empty()) firstTangent = s;
    if (runs.empty() || before.dot(s) < smooth) runs.emplace_back();
    runs.back().push_back(ex.Current());
    before = e;
  }
  // Where a closed curve starts in the middle of a smooth stretch, its two halves are one.
  TopoDS_Vertex v0, v1;
  TopExp::Vertices(w, v0, v1);
  bool closed = !v0.IsNull() && !v1.IsNull() && BRep_Tool::Pnt(v0).Distance(BRep_Tool::Pnt(v1)) < 1e-6;
  if (closed && runs.size() > 1 && before.dot(firstTangent) >= smooth) {
    runs.back().insert(runs.back().end(), runs.front().begin(), runs.front().end());
    runs.erase(runs.begin());
  }
  return runs;
}

// The closest places of two polylines: segment and position on each. False when they stay apart.
bool meet(const std::vector<Vec3>& a, const std::vector<Vec3>& b, const Vec3& near, double tol, std::size_t& ia,
          std::size_t& ib, Vec3& at) {
  double apart = 1e300, best = 1e300;
  for (std::size_t i = 0; i + 1 < a.size(); ++i) {
    for (std::size_t j = 0; j + 1 < b.size(); ++j) {
      Vec3 u = a[i + 1] - a[i], v = b[j + 1] - b[j], r = a[i] - b[j];
      double uu = u.dot(u), vv = v.dot(v), uv = u.dot(v), ur = u.dot(r), vr = v.dot(r), den = uu * vv - uv * uv;
      if (uu < 1e-24 || vv < 1e-24 || den < 1e-12 * uu * vv) continue;
      double s = std::clamp((uv * vr - vv * ur) / den, 0.0, 1.0);
      double t = std::clamp((uv * s + vr) / vv, 0.0, 1.0);
      s = std::clamp((uv * t - ur) / uu, 0.0, 1.0);
      Vec3 pa = a[i] + u * s, pb = b[j] + v * t;
      // A true crossing beats a near miss; of two as good, the one nearer the corner.
      const double gap = (pa - pb).length(), d = ((pa + pb) * 0.5 - near).length(), same = tol * 0.02;
      if (gap > tol || gap > apart + same || (gap >= apart - same && d >= best)) continue;
      apart = std::min(apart, gap), best = d, ia = i, ib = j, at = (pa + pb) * 0.5;
    }
  }
  return best < 1e299;
}

}  // namespace

TopoDS_Shape fitCrvKeeping(const TopoDS_Shape& c, int degree, double tol, double kinkDegrees, int* poleCount) {
  const auto runs = smoothRuns(wireOf(c), kinkDegrees);
  if (runs.size() < 2) return fitCrv(c, degree, tol, poleCount);
  BRepBuilderAPI_MakeWire whole;
  int poles = 0;
  for (const auto& run : runs) {
    BRepBuilderAPI_MakeWire part;
    for (const auto& e : run) part.Add(e);
    require(part.IsDone(), "the curve's pieces do not join");
    int n = 0;
    const TopoDS_Shape fitted = fitCrv(part.Wire(), degree, tol, &n);
    for (TopExp_Explorer x(fitted, TopAbs_EDGE); x.More(); x.Next()) whole.Add(TopoDS::Edge(x.Current()));
    poles += n;
  }
  require(whole.IsDone(), "the fitted pieces no longer meet; allow less tolerance");
  if (poleCount) *poleCount = poles;
  return whole.Wire();
}

TopoDS_Shape offsetCrvOnSrf(const TopoDS_Shape& curve, const TopoDS_Shape& surface, double distance) {
  require(std::abs(distance) > 1e-12, "the distance must not be zero");
  auto faces = facesOf(surface);
  require(!faces.empty(), "pick a surface");
  std::vector<Handle(ShapeAnalysis_Surface)> sas;
  for (auto& f : faces) sas.push_back(new ShapeAnalysis_Surface(BRep_Tool::Surface(f)));
  const TopoDS_Wire whole = wireOf(curve);
  double L = GCPnts_AbscissaPoint::Length(BRepAdaptor_CompCurve(whole));
  const int steps = 24;
  double tolOn = 1e-3 * std::max(1.0, L);

  // Go across the surface from a point of the curve, square to its direction.
  auto across = [&](const Vec3& from, const Vec3& t) {
    Vec3 q = from;
    for (int k = 0; k < steps; ++k) {
      SurfHit hk = projectOnFaces(faces, sas, q);
      Vec3 dir = hk.n.cross(t);
      dir = (dir - hk.n * dir.dot(hk.n)).normalized();
      q = projectOnFaces(faces, sas, hk.p + dir * (distance / steps)).p;
    }
    return q;
  };
  // Carry on past an end, straight on along the surface, so that two offsets can cross.
  auto beyond = [&](Vec3 from, Vec3 t, double sign) {
    std::vector<Vec3> out;
    const double step = std::abs(distance) / 8;
    for (int k = 0; k < 48; ++k) {
      SurfHit h = projectOnFaces(faces, sas, from + t * (sign * step));
      SurfHit was = projectOnFaces(faces, sas, from);
      t = t - h.n * t.dot(h.n);
      if (t.length() < 1e-9 || (h.p - was.p).length() < step * 0.1) break;   // ran off the surface
      t = t.normalized();
      from = h.p;
      out.push_back(across(from, t));
    }
    return out;
  };

  auto runs = smoothRuns(whole);
  require(!runs.empty(), "pick a curve");
  TopoDS_Vertex v0, v1;
  TopExp::Vertices(whole, v0, v1);
  const bool closed = !v0.IsNull() && !v1.IsNull() && BRep_Tool::Pnt(v0).Distance(BRep_Tool::Pnt(v1)) < 1e-6;
  const bool cornerless = runs.size() == 1 && [&] {
    BRepAdaptor_CompCurve cc(whole);
    return !closed || evalAt(cc, cc.FirstParameter()).t.dot(evalAt(cc, cc.LastParameter()).t) > std::cos(M_PI / 180);
  }();
  const std::size_t count = runs.size(), corners = cornerless ? 0 : closed ? count : count - 1;

  std::vector<OffsetRun> offs(count);
  std::vector<Vec3> ends(count);   // the curve's corner after each run
  for (std::size_t r = 0; r < count; ++r) {
    BRepBuilderAPI_MakeWire mk;
    for (auto& e : runs[r]) mk.Add(e);
    require(mk.IsDone(), "could not follow the curve");
    BRepAdaptor_CompCurve cc(mk.Wire());
    const double len = GCPnts_AbscissaPoint::Length(cc);
    const int n = std::max(24, std::min(120, int(60 * len / L) + 24));
    OffsetRun& o = offs[r];
    EndInfo head, tail;
    for (int i = 0; i <= n; ++i) {
      GCPnts_AbscissaPoint ap(cc, len * i / n, cc.FirstParameter());
      EndInfo at = evalAt(cc, ap.Parameter());
      require(projectOnFaces(faces, sas, at.p).gap < tolOn, "the curve does not lie on the surface");
      o.pts.push_back(across(projectOnFaces(faces, sas, at.p).p, at.t));
      if (i == 0) head = at;
      if (i == n) tail = at;
    }
    ends[r] = tail.p;
    o.last = o.pts.size() - 1;
    if (corners && (closed || r > 0)) {
      auto pre = beyond(head.p, head.t, -1);
      o.pts.insert(o.pts.begin(), pre.rbegin(), pre.rend());
      o.first = pre.size(), o.last += pre.size();
    }
    if (corners && (closed || r + 1 < count)) {
      auto post = beyond(tail.p, tail.t, 1);
      o.pts.insert(o.pts.end(), post.begin(), post.end());
    }
  }

  // Trim each pair of neighbours to where they cross.
  std::vector<std::vector<Vec3>> cut(count);
  std::vector<std::size_t> from(count), to(count);
  std::vector<Vec3> start(count), stop(count);
  for (std::size_t r = 0; r < count; ++r) {
    from[r] = offs[r].first, to[r] = offs[r].last;
    start[r] = offs[r].pts[from[r]], stop[r] = offs[r].pts[to[r]];
  }
  for (std::size_t r = 0; r < corners; ++r) {
    const std::size_t q = (r + 1) % count;
    // Only the parts near the corner can make it.
    const std::size_t back = std::min(offs[r].last - offs[r].first, std::size_t(60));
    const std::size_t lo = offs[r].last - back;
    const std::size_t hi = std::min(offs[q].pts.size(), offs[q].first + 61);
    std::vector<Vec3> a(offs[r].pts.begin() + long(lo), offs[r].pts.end());
    std::vector<Vec3> b(offs[q].pts.begin(), offs[q].pts.begin() + long(hi));
    std::size_t ia = 0, ib = 0;
    Vec3 x;
    if (meet(a, b, ends[r], std::max(1e-6, std::abs(distance) * 0.05), ia, ib, x)) {
      x = projectOnFaces(faces, sas, x).p;
      to[r] = lo + ia, stop[r] = x;
      from[q] = ib + 1, start[q] = x;
    }
  }

  BRepBuilderAPI_MakeWire out;
  auto straight = [&](const Vec3& a, const Vec3& b) {
    if ((b - a).length() > 1e-7)
      out.Add(TopoDS::Edge(edgeOf(Handle(Geom_TrimmedCurve)(GC_MakeSegment(P(a), P(b)).Value()))));
  };
  if (cornerless) {
    std::vector<Vec3> pts = offs[0].pts;
    bool loop = (pts.front() - pts.back()).length() < 1e-7;
    if (loop) pts.pop_back();
    return interpolate(pts, loop);
  }
  for (std::size_t r = 0; r < count; ++r) {
    std::vector<Vec3> pts{start[r]};
    const double gap = std::abs(distance) * 0.02;
    for (std::size_t i = from[r]; i <= to[r] && i < offs[r].pts.size(); ++i)
      if ((offs[r].pts[i] - start[r]).length() > gap && (offs[r].pts[i] - stop[r]).length() > gap) pts.push_back(offs[r].pts[i]);
    require(from[r] <= to[r] + 1 && (stop[r] - start[r]).length() + double(pts.size() - 1) > 1e-7,
            "the distance is too large for a stretch between two corners");
    pts.push_back(stop[r]);
    double off = 0;
    Vec3 chord = pts.back() - pts.front();
    for (auto& p : pts)
      off = std::max(off, chord.length() > 1e-9 ? (p - pts.front()).cross(chord.normalized()).length() : 1e300);
    if (off < 1e-6 * std::max(1.0, L))
      straight(pts.front(), pts.back());
    else
      for (TopExp_Explorer e(interpolate(pts, false), TopAbs_EDGE); e.More(); e.Next()) out.Add(TopoDS::Edge(e.Current()));
    // Where two stretches did not cross, a straight piece joins them.
    if (r < corners) straight(stop[r], start[(r + 1) % count]);
    require(out.IsDone(), "could not join the offset");
  }
  return out.Wire();
}

TopoDS_Shape reverseCurve(const TopoDS_Shape& c) {
  TopoDS_Wire w = wireOf(c);
  std::vector<TopoDS_Edge> rev;
  for (BRepTools_WireExplorer ex(w); ex.More(); ex.Next()) {
    const TopoDS_Edge& e = ex.Current();
    double f, l;
    Handle(Geom_Curve) cu = BRep_Tool::Curve(e, f, l);
    require(!cu.IsNull(), "the curve has a piece with no 3D geometry");
    Handle(Geom_Curve) t = new Geom_TrimmedCurve(cu, f, l);
    if (e.Orientation() != TopAbs_REVERSED) t = t->Reversed();
    rev.push_back(TopoDS::Edge(edgeOf(t)));
  }
  BRepBuilderAPI_MakeWire mk;
  for (auto it = rev.rbegin(); it != rev.rend(); ++it) mk.Add(*it);
  require(mk.IsDone(), "could not reverse the curve");
  if (c.ShapeType() == TopAbs_EDGE && rev.size() == 1) return rev.front();
  return mk.Wire();
}

bool sameDirection(const TopoDS_Shape& c, const TopoDS_Shape& ref) {
  BRepAdaptor_CompCurve a(wireOf(c)), b(wireOf(ref));
  // Compare tangents at a few points of c against the reference near the same place.
  double score = 0;
  TopoDS_Shape rs = wireOf(ref);
  for (int i = 1; i <= 5; ++i) {
    double u = a.FirstParameter() + (a.LastParameter() - a.FirstParameter()) * i / 6.0;
    EndInfo ea = evalAt(a, u);
    double best = 1e300, bu = b.FirstParameter();
    for (int k = 0; k <= 200; ++k) {
      double v = b.FirstParameter() + (b.LastParameter() - b.FirstParameter()) * k / 200.0;
      double d = (toVec(b.Value(v)) - ea.p).length();
      if (d < best) best = d, bu = v;
    }
    score += ea.t.dot(evalAt(b, bu).t);
  }
  return score >= 0;
}

// ---- transforms ---------------------------------------------------------------------------

std::vector<gp_Trsf> curveFrames(const TopoDS_Shape& path, int count, FrameMode mode, const Vec3& upIn) {
  require(count >= 1, "need one or more items");
  BRepAdaptor_CompCurve cc(wireOf(path));
  double L = GCPnts_AbscissaPoint::Length(cc);
  bool closed = cc.Value(cc.FirstParameter()).Distance(cc.Value(cc.LastParameter())) < 1e-7;
  int gaps = closed ? count : std::max(1, count - 1);
  const int sub = 40;
  int M = gaps * sub;
  Vec3 up = upIn.normalized();
  std::vector<gp_Trsf> out;
  EndInfo e0 = evalAt(cc, cc.FirstParameter());
  Vec3 r = perpendicularTo(e0.t, up);  // running normal (rotation-minimising)
  auto frame = [&](const EndInfo& e, const Vec3& rr) {
    if (mode == FrameMode::Roadlike) {
      Vec3 z = perpendicularTo(e.t, up);
      return gp_Ax3(P(e.p), D(z), D(e.t));
    }
    return gp_Ax3(P(e.p), D(rr), D(e.t));
  };
  gp_Ax3 ax0 = frame(e0, r);
  EndInfo prev = e0;
  for (int j = 0; j <= M; ++j) {
    double s = L * j / M;
    if (j > 0) {
      GCPnts_AbscissaPoint ap(cc, std::min(s, L), cc.FirstParameter());
      EndInfo e = evalAt(cc, ap.Parameter());
      // double reflection (Wang et al.) to carry r along
      Vec3 v1 = e.p - prev.p;
      double c1 = v1.dot(v1);
      if (c1 > 1e-24) {
        Vec3 rL = r - v1 * (2 / c1 * v1.dot(r));
        Vec3 tL = prev.t - v1 * (2 / c1 * v1.dot(prev.t));
        Vec3 v2 = e.t - tL;
        double c2 = v2.dot(v2);
        r = c2 > 1e-24 ? rL - v2 * (2 / c2 * v2.dot(rL)) : rL;
      }
      r = (r - e.t * r.dot(e.t)).normalized();
      prev = e;
    }
    if (j % sub == 0 && int(out.size()) < count) {
      gp_Trsf t;
      if (mode == FrameMode::NoRotation) t.SetTranslation(gp_Vec(P(e0.p), P(prev.p)));
      else t.SetDisplacement(ax0, frame(prev, r));
      out.push_back(t);
    }
  }
  return out;
}

gp_Trsf orient2(const Vec3& a1, const Vec3& a2, const Vec3& b1, const Vec3& b2, bool scale) {
  Vec3 va = a2 - a1, vb = b2 - b1;
  require(va.length() > 1e-12 && vb.length() > 1e-12, "each pair needs two different points");
  gp_Trsf ta, s, r, tb;
  ta.SetTranslation(V(-a1));
  if (scale) s.SetScale(gp::Origin(), vb.length() / va.length());
  Vec3 ua = va.normalized(), ub = vb.normalized();
  Vec3 ax = ua.cross(ub);
  double ang = std::atan2(ax.length(), ua.dot(ub));
  if (ax.length() < 1e-12) ax = perpendicularTo(ua, Vec3{0, 0, 1});
  if (ang > 1e-12) r.SetRotation(gp_Ax1(gp::Origin(), D(ax)), ang);
  tb.SetTranslation(V(b1));
  gp_Trsf t = tb;
  t.Multiply(r);
  t.Multiply(s);
  t.Multiply(ta);
  return t;
}

gp_Trsf orient3(const Vec3& a1, const Vec3& a2, const Vec3& a3, const Vec3& b1, const Vec3& b2, const Vec3& b3) {
  auto ax = [](const Vec3& p1, const Vec3& p2, const Vec3& p3) {
    Vec3 x = p2 - p1, n = x.cross(p3 - p1);
    require(n.length() > 1e-12, "the three points must not lie in a line");
    return gp_Ax3(P(p1), D(n.normalized()), D(x.normalized()));
  };
  gp_Trsf t;
  t.SetDisplacement(ax(a1, a2, a3), ax(b1, b2, b3));
  return t;
}

TopoDS_Shape affine(const TopoDS_Shape& s, const Vec3& c, const double m[3][3]) {
  gp_GTrsf g;
  gp_Mat mat(m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]);
  require(std::abs(mat.Determinant()) > 1e-15, "a scale factor of zero flattens the object");
  g.SetVectorialPart(mat);
  gp_XYZ cc(c.x, c.y, c.z), mc = cc;
  mc.Multiply(mat);
  g.SetTranslationPart(cc - mc);
  BRepBuilderAPI_GTransform mk(s, g, true);
  require(mk.IsDone(), "the scale failed");
  return mk.Shape();
}

void planeScaleMatrix(const Plane& p, double fx, double fy, double fz, double m[3][3]) {
  Vec3 ax[3] = {p.xAxis.normalized(), p.yAxis.normalized(), p.normal()};
  double f[3] = {fx, fy, fz};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) {
      double v = 0;
      for (int k = 0; k < 3; ++k) {
        double ai = k == 0 ? ax[k].x : 0;
        (void)ai;
        double ri = (i == 0 ? ax[k].x : i == 1 ? ax[k].y : ax[k].z);
        double rj = (j == 0 ? ax[k].x : j == 1 ? ax[k].y : ax[k].z);
        v += f[k] * ri * rj;
      }
      m[i][j] = v;
    }
}

// ---- solids -------------------------------------------------------------------------------

TopoDS_Shape ellipsoid(const Plane& p, double rx, double ry, double rz) {
  require(rx > 0 && ry > 0 && rz > 0, "all three radii must be more than zero");
  TopoDS_Shape sph = BRepPrimAPI_MakeSphere(gp::Origin(), 1.0).Shape();
  Vec3 ax[3] = {p.xAxis.normalized(), p.yAxis.normalized(), p.normal()};
  double r[3] = {rx, ry, rz};
  double m[3][3];
  for (int i = 0; i < 3; ++i)
    for (int k = 0; k < 3; ++k) m[i][k] = (i == 0 ? ax[k].x : i == 1 ? ax[k].y : ax[k].z) * r[k];
  TopoDS_Shape e = affine(sph, Vec3{0, 0, 0}, m);
  gp_Trsf t;
  t.SetTranslation(V(p.origin));
  return e.Moved(TopLoc_Location(t));
}

TopoDS_Shape pyramid(const Plane& base, double radius, int sides, double height) {
  require(sides >= 3, "a pyramid needs three or more sides");
  require(radius > 0, "the radius must be more than zero");
  require(std::abs(height) > 1e-12, "the height must not be zero");
  auto poly = geom::polygon(base, radius, sides).shape;
  return srf::extrudeCrvToPoint(poly, base.origin + base.normal() * height, true);
}

std::vector<TopoDS_Shape> createSolid(const std::vector<TopoDS_Shape>& shapes) {
  require(!shapes.empty(), "pick surfaces or polysurfaces");
  // Joined pieces that already close up become solids directly.
  BRepBuilderAPI_Sewing sew(1e-4);
  for (auto& s : shapes) sew.Add(s);
  sew.Perform(work::Progress().range());
  work::check();
  std::vector<TopoDS_Shape> out;
  TopoDS_Shape sewn = sew.SewedShape();
  bool allClosed = true;
  std::vector<TopoDS_Shell> shells;
  for (TopExp_Explorer e(sewn, TopAbs_SHELL); e.More(); e.Next()) {
    TopoDS_Shell sh = TopoDS::Shell(e.Current());
    if (!BRep_Tool::IsClosed(sh)) allClosed = false;
    shells.push_back(sh);
  }
  if (allClosed && !shells.empty()) {
    for (auto& sh : shells) {
      BRepBuilderAPI_MakeSolid ms(sh);
      if (!ms.IsDone()) {
        allClosed = false;
        break;
      }
      ShapeFix_Solid fix(ms.Solid());
      fix.Perform();
      out.push_back(fix.Solid());
    }
    if (allClosed) return out;
    out.clear();
  }
  // Otherwise let surfaces that cross trim one another.
  BOPAlgo_MakerVolume mv;
  TopTools_ListOfShape args;
  for (auto& s : shapes)
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) args.Append(e.Current());
  mv.SetArguments(args);
  mv.SetIntersect(true);
  mv.SetRunParallel(true);
  mv.SetNonDestructive(true);
  mv.Perform(work::Progress().range());
  work::check();
  require(!mv.HasErrors(), "these surfaces do not enclose a volume");
  for (TopExp_Explorer e(mv.Shape(), TopAbs_SOLID); e.More(); e.Next()) {
    ShapeUpgrade_UnifySameDomain u(e.Current(), true, true, false);
    u.Build();
    out.push_back(u.Shape());
  }
  require(!out.empty(), "these surfaces do not enclose a volume");
  return out;
}

std::vector<TopoDS_Shape> booleanSplit(const TopoDS_Shape& solid, const std::vector<TopoDS_Shape>& tools) {
  require(!tools.empty(), "pick the cutting objects");
  auto solidsIn = [](const TopoDS_Shape& s) {
    std::vector<TopoDS_Shape> v;
    for (TopExp_Explorer e(s, TopAbs_SOLID); e.More(); e.Next()) v.push_back(e.Current());
    return v;
  };
  const std::size_t before = solidsIn(solid).size();
  if (!before) return srf::splitSurface(solid, tools, {0, 0, 1});  // an open surface comes apart in surfaces
  TopTools_ListOfShape a, t;
  a.Append(solid);
  for (auto& s : tools) t.Append(s);
  if (std::any_of(tools.begin(), tools.end(), [&](const TopoDS_Shape& s) { return solidsIn(s).empty(); })) {
    // An open surface has no inside, so Cut and Common cannot use it: it divides the solid instead.
    BRepAlgoAPI_Splitter sp;
    sp.SetArguments(a);
    sp.SetTools(t);
    sp.Build();
    require(sp.IsDone() && !sp.HasErrors(), "the split failed");
    std::vector<TopoDS_Shape> parts = solidsIn(sp.Shape());
    require(parts.size() > before, "the cutting objects do not cut right through that solid");
    return parts;
  }
  BRepAlgoAPI_Cut cut;
  cut.SetArguments(a);
  cut.SetTools(t);
  cut.SetNonDestructive(true);
  cut.Build(work::Progress().range());
  work::check();
  BRepAlgoAPI_Common com;
  com.SetArguments(a);
  com.SetTools(t);
  com.SetNonDestructive(true);
  com.Build(work::Progress().range());
  work::check();
  require(cut.IsDone() && com.IsDone() && !cut.HasErrors() && !com.HasErrors(), "the split failed");
  require(!solidsIn(cut.Shape()).empty() && !solidsIn(com.Shape()).empty(), "the cutting objects do not cross that solid");
  std::vector<TopoDS_Shape> out;
  for (auto* r : {&cut.Shape(), &com.Shape()})
    for (TopExp_Explorer e(*r, TopAbs_SOLID); e.More(); e.Next()) out.push_back(e.Current());
  require(out.size() >= 2, "the cutting objects do not cross that solid");
  return out;
}

std::vector<TopoDS_Shape> curveBoolean(const std::vector<TopoDS_Shape>& curves, const std::vector<Vec3>& picks,
                                       bool combine, const Plane& fallback, bool everyRegion, std::vector<bool>* used) {
  require(!curves.empty() && (everyRegion || !picks.empty()), "pick curves and points inside the regions you want");
  TopoDS_Shape all = compoundOf(curves);
  gp_Pln pln;
  BRepLib_FindSurface fs(all, 1e-4, true);
  if (fs.Found() && !Handle(Geom_Plane)::DownCast(fs.Surface()).IsNull())
    pln = Handle(Geom_Plane)::DownCast(fs.Surface())->Pln();
  else
    pln = occ::Pln(fallback);
  BBox bb = geom::boundingBox(all);
  double pad = bb.diagonal() * 0.5 + 1;
  // A big face on the plane, cut up by every curve.
  gp_Pnt c = P(bb.center());
  double u0, v0;
  {
    gp_Vec d(pln.Location(), c);
    u0 = d.Dot(gp_Vec(pln.XAxis().Direction()));
    v0 = d.Dot(gp_Vec(pln.YAxis().Direction()));
  }
  double half = bb.diagonal() * 0.5 + pad;
  TopoDS_Face big = BRepBuilderAPI_MakeFace(pln, u0 - half, u0 + half, v0 - half, v0 + half).Face();
  TopTools_ListOfShape args, tools;
  args.Append(big);
  for (auto& cv : curves)
    for (TopExp_Explorer e(cv, TopAbs_EDGE); e.More(); e.Next()) tools.Append(e.Current());
  BRepAlgoAPI_Splitter sp;
  sp.SetArguments(args);
  sp.SetTools(tools);
  sp.SetNonDestructive(true);
  sp.Build(work::Progress().range());
  work::check();
  require(sp.IsDone(), "could not split the curves into regions");
  std::vector<TopoDS_Face> pieces = facesOf(sp.Shape());
  // The outer piece touches the big face's border; it is not a region.
  auto outer = [&](std::size_t i) { return geom::boundingBox(pieces[i]).diagonal() >= 2 * half * 1.414 - 1e-6 * half; };
  std::set<int> chosen;
  if (everyRegion)
    for (std::size_t i = 0; i < pieces.size(); ++i)
      if (!outer(i)) chosen.insert(int(i));
  // A click picks a region, a second click in it lets it go again. Clicks outside every region pick nothing.
  for (auto& q : picks) {
    gp_Pnt qp = P(q);
    double du = gp_Vec(pln.Location(), qp).Dot(gp_Vec(pln.Axis().Direction()));
    qp.Translate(gp_Vec(pln.Axis().Direction()) * -du);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      BRepClass_FaceClassifier fc(pieces[i], qp, 1e-6);
      if (fc.State() != TopAbs_IN || outer(i)) continue;
      if (!chosen.erase(int(i))) chosen.insert(int(i));
      break;
    }
  }
  require(!chosen.empty(), "no region is picked: click inside a closed area (not on a curve)");
  if (used) {
    used->assign(curves.size(), false);
    for (int i : chosen)
      for (TopExp_Explorer e(pieces[i], TopAbs_EDGE); e.More(); e.Next()) {
        BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
        const gp_Pnt mid = c.Value((c.FirstParameter() + c.LastParameter()) / 2);
        const TopoDS_Vertex v = BRepBuilderAPI_MakeVertex(mid);
        for (std::size_t k = 0; k < curves.size(); ++k) {
          BRepExtrema_DistShapeShape d(v, curves[k]);
          if (d.IsDone() && d.Value() < 1e-5) (*used)[k] = true;
        }
      }
  }
  std::vector<TopoDS_Shape> regions;
  if (combine && chosen.size() > 1) {
    TopTools_ListOfShape fa, ft;
    bool first = true;
    for (int i : chosen) (first ? fa : ft).Append(pieces[i]), first = false;
    BRepAlgoAPI_Fuse fu;
    fu.SetArguments(fa);
    fu.SetTools(ft);
    fu.SetNonDestructive(true);
    fu.Build(work::Progress().range());
    work::check();
    require(fu.IsDone(), "could not combine the regions");
    ShapeUpgrade_UnifySameDomain u(fu.Shape(), true, true, false);
    u.Build();
    for (auto& f : facesOf(u.Shape())) regions.push_back(f);
  } else {
    for (int i : chosen) regions.push_back(pieces[i]);
  }
  std::vector<TopoDS_Shape> out;
  for (auto& f : regions)
    for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) {
      TopoDS_Wire wire = TopoDS::Wire(w.Current());
      wire.Orientation(TopAbs_FORWARD);
      out.push_back(wire);
    }
  return out;
}

std::vector<std::optional<std::vector<TopoDS_Shape>>> curveLeftovers(const std::vector<TopoDS_Shape>& curves,
                                                                     const std::vector<TopoDS_Shape>& outlines) {
  // Every curve cut wherever it meets another, so that each stretch is either on an outline or off it.
  std::vector<std::vector<TopoDS_Shape>> edges(curves.size());
  TopTools_ListOfShape args;
  for (std::size_t i = 0; i < curves.size(); ++i)
    for (TopExp_Explorer e(curves[i], TopAbs_EDGE); e.More(); e.Next()) {
      edges[i].push_back(BRepBuilderAPI_Copy(e.Current()).Shape());
      args.Append(edges[i].back());
    }
  require(!args.IsEmpty(), "pick curves");
  BRepAlgoAPI_BuilderAlgo cut;
  cut.SetArguments(args);
  cut.SetNonDestructive(true);
  cut.Build(work::Progress().range());
  work::check();
  require(cut.IsDone() && !cut.HasErrors(), "could not cut the curves where they cross; they stay as they were");
  const TopoDS_Shape taken = compoundOf(outlines);
  auto onOutline = [&](const TopoDS_Edge& e) {
    BRepAdaptor_Curve c(e);
    const double a = c.FirstParameter(), b = c.LastParameter();
    for (double t : {0.2, 0.5, 0.8}) {
      BRepExtrema_DistShapeShape d(BRepBuilderAPI_MakeVertex(c.Value(a + (b - a) * t)).Vertex(), taken);
      if (!d.IsDone() || d.Value() > 1e-5) return false;
    }
    return true;
  };
  std::vector<std::optional<std::vector<TopoDS_Shape>>> out(curves.size());
  for (std::size_t i = 0; i < curves.size(); ++i) {
    Handle(TopTools_HSequenceOfShape) kept = new TopTools_HSequenceOfShape;
    bool gave = false;
    for (auto& edge : edges[i]) {
      std::vector<TopoDS_Shape> parts;
      for (const auto& p : cut.Modified(edge)) parts.push_back(p);
      if (parts.empty()) parts.push_back(edge);
      for (auto& p : parts) {
        const TopoDS_Edge e = TopoDS::Edge(p);
        if (BRep_Tool::Degenerated(e)) continue;
        if (onOutline(e)) gave = true;
        else kept->Append(e);
      }
    }
    if (!gave) continue;
    out[i].emplace();
    if (kept->IsEmpty()) continue;
    Handle(TopTools_HSequenceOfShape) wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(kept, 1e-6, false, wires);
    for (int k = 1; k <= wires->Length(); ++k) {
      const TopoDS_Shape w = wires->Value(k);
      TopExp_Explorer e(w, TopAbs_EDGE);
      const TopoDS_Shape first = e.Current();
      e.Next();
      out[i]->push_back(e.More() ? w : first);
    }
  }
  return out;
}

TopoDS_Shape moveFace(const TopoDS_Shape& solid, const TopoDS_Shape& faceIn, double distance) {
  require(std::abs(distance) > 1e-12, "the distance must not be zero");
  require(!faceIn.IsNull() && faceIn.ShapeType() == TopAbs_FACE, "pick a face");
  TopoDS_Face face;
  for (TopExp_Explorer e(solid, TopAbs_FACE); e.More(); e.Next())
    if (e.Current().IsSame(faceIn)) face = TopoDS::Face(e.Current());
  require(!face.IsNull(), "that face is not part of the object");
  GProp_GProps g0;
  BRepGProp::VolumeProperties(solid, g0);
  try {
    BRepOffset_MakeOffset mo;
    mo.Initialize(solid, 0.0, 1e-7, BRepOffset_Skin, Standard_True, Standard_False, GeomAbs_Intersection,
                  Standard_False);
    mo.SetOffsetOnFace(face, distance);
    mo.MakeOffsetShape();
    if (mo.IsDone()) {
      TopoDS_Shape r = mo.Shape();
      TopoDS_Shape s;
      for (TopExp_Explorer e(r, TopAbs_SOLID); e.More(); e.Next()) s = e.Current();
      if (s.IsNull()) {
        for (TopExp_Explorer e(r, TopAbs_SHELL); e.More(); e.Next()) {
          BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(e.Current()));
          if (ms.IsDone()) s = ms.Solid();
        }
      }
      if (!s.IsNull() && BRepCheck_Analyzer(s).IsValid()) {
        GProp_GProps g1;
        BRepGProp::VolumeProperties(s, g1);
        if (std::abs(g1.Mass()) > 1e-12 && std::abs(g1.Mass() - g0.Mass()) > 1e-12) {
          // Faces the user had split stay split; only what the offset itself cut up is joined.
          TopTools_IndexedMapOfShape was, is;
          TopExp::MapShapes(solid, TopAbs_FACE, was);
          TopExp::MapShapes(s, TopAbs_FACE, is);
          if (is.Extent() <= was.Extent()) return s;
          ShapeUpgrade_UnifySameDomain u(s, true, true, false);
          u.Build();
          return u.Shape();
        }
      }
    }
  } catch (const Standard_Failure&) {
  }
  // A flat face can still move by adding or cutting a prism of itself.
  BRepAdaptor_Surface as(face);
  require(as.GetType() == GeomAbs_Plane, "this face could not be moved; only flat faces have a fallback");
  Vec3 n = toVec(as.Plane().Axis().Direction());
  if (face.Orientation() == TopAbs_REVERSED) n = -n;
  // A straight bar only does the job where every face beside this one runs straight along its
  // way. Beside a slanted face it would leave a step.
  TopTools_IndexedDataMapOfShapeListOfShape beside;
  TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, beside);
  for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
    if (!beside.Contains(e.Current())) continue;
    for (const auto& other : beside.FindFromKey(e.Current())) {
      if (other.IsSame(face)) continue;
      const BRepAdaptor_Surface o(TopoDS::Face(other));
      bool straight = false;
      if (o.GetType() == GeomAbs_Plane) straight = std::abs(toVec(o.Plane().Axis().Direction()).dot(n)) < 1e-6;
      else if (o.GetType() == GeomAbs_Cylinder) straight = std::abs(std::abs(toVec(o.Cylinder().Axis().Direction()).dot(n)) - 1) < 1e-6;
      else if (o.GetType() == GeomAbs_SurfaceOfExtrusion) straight = std::abs(std::abs(toVec(o.Direction()).dot(n)) - 1) < 1e-6;
      require(straight, "this face could not be moved: the faces beside it are slanted or curved, and it would leave a step");
    }
  }
  TopoDS_Shape prism = BRepPrimAPI_MakePrism(face, V(n * distance)).Shape();
  TopoDS_Shape r;
  if (distance > 0) r = BRepAlgoAPI_Fuse(solid, prism).Shape();
  else r = BRepAlgoAPI_Cut(solid, prism).Shape();
  // Join the bar's sides to the faces they lengthen, and nothing else that happens to lie flat.
  ShapeUpgrade_UnifySameDomain u(r, true, true, false);
  TopTools_IndexedMapOfShape moving, all;
  TopExp::MapShapes(face, TopAbs_EDGE, moving);
  TopExp::MapShapes(solid, TopAbs_EDGE, all);
  for (int i = 1; i <= all.Extent(); ++i)
    if (!moving.Contains(all(i))) u.KeepShape(all(i));
  u.Build();
  return u.Shape();
}

// ---- BlendEdge ----------------------------------------------------------------------------

namespace {

// Normal curvature vector of a face in a tangent direction t at a point.
Vec3 normalCurvatureVector(const TopoDS_Face& f, const Vec3& at, const Vec3& t) {
  Handle(Geom_Surface) s = BRep_Tool::Surface(f);
  ShapeAnalysis_Surface sa(s);
  gp_Pnt2d uv = sa.ValueOfUV(P(at), 1e-7);
  gp_Pnt p;
  gp_Vec su, sv, suu, svv, suv;
  s->D2(uv.X(), uv.Y(), p, su, sv, suu, svv, suv);
  Vec3 Su = toVec(su), Sv = toVec(sv);
  Vec3 n = Su.cross(Sv).normalized();
  double E = Su.dot(Su), F = Su.dot(Sv), G = Sv.dot(Sv);
  double det = E * G - F * F;
  if (det < 1e-24) return {};
  double tu = t.dot(Su), tv = t.dot(Sv);
  double a = (G * tu - F * tv) / det, b = (E * tv - F * tu) / det;
  double L = toVec(suu).dot(n), M = toVec(suv).dot(n), N = toVec(svv).dot(n);
  double I = a * a * E + 2 * a * b * F + b * b * G;
  if (I < 1e-24) return {};
  double kn = (a * a * L + 2 * a * b * M + b * b * N) / I;
  return n * kn;
}

bool tangentAcross(const TopoDS_Edge& e, const TopoDS_Face& f1, const TopoDS_Face& f2) {
  BRepAdaptor_Curve cu(e);
  Vec3 m = toVec(cu.Value(0.5 * (cu.FirstParameter() + cu.LastParameter())));
  auto normalAt = [&](const TopoDS_Face& f) {
    ShapeAnalysis_Surface sa(BRep_Tool::Surface(f));
    gp_Pnt2d uv = sa.ValueOfUV(P(m), 1e-7);
    gp_Pnt p;
    gp_Vec du, dv;
    BRep_Tool::Surface(f)->D1(uv.X(), uv.Y(), p, du, dv);
    return toVec(du).cross(toVec(dv)).normalized();
  };
  return std::abs(normalAt(f1).dot(normalAt(f2))) > 1 - 1e-5;
}

// The quintic G2 surface that replaces a round fillet face. Returns a null face on failure.
TopoDS_Face g2Face(const TopoDS_Face& fillet, const TopoDS_Edge& rail1, const TopoDS_Face& side1,
                   const TopoDS_Edge& rail2, const TopoDS_Face& side2, Handle(Geom_BSplineSurface)& out) {
  Handle(Geom_Surface) S = BRep_Tool::Surface(fillet);
  double f1, l1, f2, l2;
  Handle(Geom2d_Curve) p1 = BRep_Tool::CurveOnSurface(rail1, fillet, f1, l1);
  Handle(Geom2d_Curve) p2 = BRep_Tool::CurveOnSurface(rail2, fillet, f2, l2);
  if (p1.IsNull() || p2.IsNull()) return {};
  gp_Pnt2d a0 = p1->Value(f1), a1 = p1->Value(l1), b0 = p2->Value(f2);
  bool uIsAlong;  // rails are lines of constant v
  if (std::abs(a0.Y() - a1.Y()) < 1e-7 && std::abs(a0.X() - a1.X()) > 1e-9) uIsAlong = true;
  else if (std::abs(a0.X() - a1.X()) < 1e-7) uIsAlong = false;
  else return {};
  double c1 = uIsAlong ? a0.Y() : a0.X();
  double c2 = uIsAlong ? b0.Y() : b0.X();
  double s0 = uIsAlong ? std::min(a0.X(), a1.X()) : std::min(a0.Y(), a1.Y());
  double s1 = uIsAlong ? std::max(a0.X(), a1.X()) : std::max(a0.Y(), a1.Y());
  const int M = 24;
  std::vector<std::array<Vec3, 6>> rows;
  auto eval = [&](double along, double across, gp_Pnt& p, gp_Vec& dAcross) {
    gp_Vec du, dv;
    if (uIsAlong) S->D1(along, across, p, du, dv), dAcross = dv;
    else S->D1(across, along, p, du, dv), dAcross = du;
  };
  double sgn = c2 > c1 ? 1 : -1;
  for (int k = 0; k <= M; ++k) {
    double s = s0 + (s1 - s0) * k / M;
    gp_Pnt q0, q1;
    gp_Vec d0, d1;
    eval(s, c1, q0, d0);
    eval(s, c2, q1, d1);
    Vec3 P0 = toVec(q0), P1 = toVec(q1);
    Vec3 T0 = (toVec(d0) * sgn).normalized(), T1 = (toVec(d1) * sgn).normalized();
    Vec3 K0 = normalCurvatureVector(side1, P0, T0), K1 = normalCurvatureVector(side2, P1, T1);
    // Tangent lengths from where the two tangent lines pass closest (the corner the blend
    // cuts), so the control polygon stays inside the corner and the blend does not bulge.
    double a0 = (P1 - P0).length() * 0.35, a1 = a0;
    {
      Vec3 w = P0 - P1;
      double b = T0.dot(-T1), dd = T0.dot(w), e = (-T1).dot(w), den = 1 - b * b;
      if (den > 1e-6) {
        double sp = (b * e - dd) / den, tq = (e - b * dd) / den;  // P0 + sp T0 ~ P1 - tq T1
        if (sp > 0 && tq > 0) a0 = 0.45 * sp, a1 = 0.45 * tq;
      }
    }
    double f0 = 5.0 / 4.0 * a0 * a0, f1 = 5.0 / 4.0 * a1 * a1;
    rows.push_back({P0, P0 + T0 * a0, P0 + T0 * (2 * a0) + K0 * f0, P1 - T1 * (2 * a1) + K1 * f1, P1 - T1 * a1, P1});
  }
  // Interpolate each pole row along with the same parameters, so all share one knot vector.
  Handle(TColStd_HArray1OfReal) par = new TColStd_HArray1OfReal(1, M + 1);
  for (int k = 0; k <= M; ++k) par->SetValue(k + 1, double(k) / M);
  std::vector<Handle(Geom_BSplineCurve)> along;
  for (int r = 0; r < 6; ++r) {
    Handle(TColgp_HArray1OfPnt) pts = new TColgp_HArray1OfPnt(1, M + 1);
    for (int k = 0; k <= M; ++k) pts->SetValue(k + 1, P(rows[k][r]));
    GeomAPI_Interpolate in(pts, par, false, 1e-9);
    in.Perform();
    if (!in.IsDone()) return {};
    along.push_back(in.Curve());
  }
  int nv = along[0]->NbPoles();
  TColgp_Array2OfPnt poles(1, 6, 1, nv);
  for (int r = 0; r < 6; ++r)
    for (int j = 1; j <= nv; ++j) poles(r + 1, j) = along[r]->Pole(j);
  TColStd_Array1OfReal uk(1, 2), vk(1, along[0]->NbKnots());
  TColStd_Array1OfInteger um(1, 2), vm(1, along[0]->NbKnots());
  uk(1) = 0, uk(2) = 1, um(1) = 6, um(2) = 6;
  along[0]->Knots(vk);
  along[0]->Multiplicities(vm);
  out = new Geom_BSplineSurface(poles, uk, vk, um, vm, 5, along[0]->Degree());
  BRepBuilderAPI_MakeFace mf(out, 1e-6);
  if (!mf.IsDone()) return {};
  return mf.Face();
}

}  // namespace

TopoDS_Shape blendEdge(const TopoDS_Shape& solid, const std::vector<TopoDS_Shape>& edges, double radius,
                       int* smoothCount, int* total) {
  require(radius > 0, "the radius must be more than zero");
  require(!edges.empty(), "pick edges to blend");
  BRepFilletAPI_MakeFillet mk(solid);
  for (auto& e : edges) {
    require(e.ShapeType() == TopAbs_EDGE, "pick edges");
    mk.Add(radius, TopoDS::Edge(e));
  }
  mk.Build();
  require(mk.IsDone(), "the blend failed: the radius may be too large for the faces around these edges");
  TopoDS_Shape round = mk.Shape();
  std::set<const void*> filletFaces;
  std::vector<TopoDS_Face> fillets;
  for (int i = 1; i <= mk.NbSurfaces(); ++i)
    for (TopTools_ListOfShape::Iterator it(mk.NewFaces(i)); it.More(); it.Next()) {
      fillets.push_back(TopoDS::Face(it.Value()));
      filletFaces.insert(it.Value().TShape().get());
    }
  if (total) *total = int(fillets.size());
  if (smoothCount) *smoothCount = 0;
  TopTools_IndexedDataMapOfShapeListOfShape e2f;
  TopExp::MapShapesAndAncestors(round, TopAbs_EDGE, TopAbs_FACE, e2f);
  auto other = [&](const TopoDS_Edge& e, const TopoDS_Face& f) -> TopoDS_Face {
    if (!e2f.Contains(e)) return {};
    for (TopTools_ListOfShape::Iterator it(e2f.FindFromKey(e)); it.More(); it.Next())
      if (!it.Value().IsSame(f)) return TopoDS::Face(it.Value());
    return {};
  };
  Handle(BRepTools_ReShape) rs = new BRepTools_ReShape;
  int done = 0;
  for (auto& F : fillets) {
    std::vector<std::pair<TopoDS_Edge, TopoDS_Face>> rails, ends;
    bool ok = true;
    for (TopExp_Explorer e(F, TopAbs_EDGE); e.More(); e.Next()) {
      TopoDS_Edge ed = TopoDS::Edge(e.Current());
      if (BRep_Tool::Degenerated(ed)) continue;
      TopoDS_Face g = other(ed, F);
      if (g.IsNull() || filletFaces.count(g.TShape().get())) {
        ok = false;
        break;
      }
      (tangentAcross(ed, F, g) ? rails : ends).push_back({ed, g});
    }
    if (!ok || rails.size() != 2 || ends.size() != 2) continue;
    Handle(Geom_BSplineSurface) bs;
    TopoDS_Face nf = g2Face(F, rails[0].first, rails[0].second, rails[1].first, rails[1].second, bs);
    if (nf.IsNull()) continue;
    // The end faces must be flat and hold the new end curves.
    bool endsOk = true;
    std::vector<std::pair<TopoDS_Face, TopoDS_Face>> newEnds;
    for (auto& [ee, g] : ends) {
      BRepAdaptor_Surface ga(g);
      if (ga.GetType() != GeomAbs_Plane) {
        endsOk = false;
        break;
      }
      gp_Pln pl = ga.Plane();
      // which iso of bs lies in this plane
      Handle(Geom_Curve) iso;
      double best = 1e300;
      for (double v : {bs->VKnot(1), bs->VKnot(bs->NbVKnots())}) {
        Handle(Geom_Curve) c = bs->VIso(v);
        double d = 0;
        for (int k = 0; k <= 8; ++k) d = std::max(d, pl.Distance(c->Value(k / 8.0)));
        if (d < best) best = d, iso = c;
      }
      if (best > 1e-5) {
        endsOk = false;
        break;
      }
      TopoDS_Edge ne = BRepBuilderAPI_MakeEdge(iso).Edge();
      // Rebuild the end face with the new edge in place of the round one.
      Handle(BRepTools_ReShape) er = new BRepTools_ReShape;
      er->Replace(ee, ne);
      TopoDS_Shape gf = er->Apply(g);
      BRepBuilderAPI_MakeFace mf(pl);
      bool first = true;
      TopoDS_Face rebuilt;
      for (TopExp_Explorer w(gf, TopAbs_WIRE); w.More(); w.Next()) {
        // The new edge has its own vertices, so join the wire's edges by position.
        Handle(TopTools_HSequenceOfShape) es = new TopTools_HSequenceOfShape, ws;
        for (TopExp_Explorer x(w.Current(), TopAbs_EDGE); x.More(); x.Next()) es->Append(x.Current());
        ShapeAnalysis_FreeBounds::ConnectEdgesToWires(es, 1e-5 * std::max(1.0, radius), false, ws);
        if (ws.IsNull() || ws->Length() != 1) {
          endsOk = false;
          break;
        }
        TopoDS_Wire wire = TopoDS::Wire(ws->Value(1));
        if (first) {
          rebuilt = BRepBuilderAPI_MakeFace(pl, wire).Face();
          first = false;
        } else {
          BRepBuilderAPI_MakeFace add(rebuilt);
          add.Add(wire);
          rebuilt = add.Face();
        }
      }
      if (!endsOk || rebuilt.IsNull()) {
        endsOk = false;
        break;
      }
      BRepLib::BuildCurves3d(rebuilt);
      {
        ShapeFix_Face sf(rebuilt);
        sf.FixOrientationMode() = 1;
        sf.Perform();
        rebuilt = sf.Face();
      }
      newEnds.push_back({g, rebuilt});
    }
    if (!endsOk) continue;
    rs->Replace(F, nf);
    for (auto& [g, r] : newEnds) rs->Replace(g, r);
    ++done;
  }
  if (done == 0) return round;
  TopoDS_Shape swapped = rs->Apply(round);
  BRepBuilderAPI_Sewing sew(1e-4 * std::max(1.0, radius));
  for (TopExp_Explorer e(swapped, TopAbs_FACE); e.More(); e.Next()) sew.Add(e.Current());
  sew.Perform(work::Progress().range());
  work::check();
  TopoDS_Shape sewn = sew.SewedShape();
  for (TopExp_Explorer e(sewn, TopAbs_SHELL); e.More(); e.Next()) {
    BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(e.Current()));
    if (!ms.IsDone()) break;
    ShapeFix_Shape fix(ms.Solid());
    fix.SetPrecision(1e-6);
    fix.SetMaxTolerance(1e-3 * std::max(1.0, radius));
    fix.Perform();
    TopoDS_Shape s = fix.Shape();
    if (BRepCheck_Analyzer(s).IsValid()) {
      if (smoothCount) *smoothCount = done;
      return s;
    }
  }
  return round;  // keep the round fillet when the smooth one does not close up
}

}  // namespace ak::mdl
