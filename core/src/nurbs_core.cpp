#include "nurbs_core.hpp"

#include <akriti/geometry.hpp>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dAdaptor_Curve.hxx>
#include <GeomConvert.hxx>
#include <Geom_BezierSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_DataMapOfShapeShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>

namespace ak::nurbs {

// ---- splines ------------------------------------------------------------------------------

int Spline::span(double x) const {
  const int hi = n();
  if (x >= t[std::size_t(hi)]) {
    int k = hi - 1;
    while (k > deg && t[std::size_t(k)] >= t[std::size_t(k + 1)]) --k;
    return k;
  }
  if (x <= t[std::size_t(deg)]) {
    int k = deg;
    while (k < hi - 1 && t[std::size_t(k + 1)] <= t[std::size_t(k)]) ++k;
    return k;
  }
  return int(std::upper_bound(t.begin() + deg, t.begin() + hi + 1, x) - t.begin()) - 1;
}

Num Spline::basis(int k, double x) const {
  Num N(std::size_t(deg + 1), 0.0), l(N), r(N);
  N[0] = 1;
  for (int j = 1; j <= deg; ++j) {
    l[std::size_t(j)] = x - t[std::size_t(k + 1 - j)];
    r[std::size_t(j)] = t[std::size_t(k + j)] - x;
    double saved = 0;
    for (int i = 0; i < j; ++i) {
      const double den = r[std::size_t(i + 1)] + l[std::size_t(j - i)];
      const double q = den != 0 ? N[std::size_t(i)] / den : 0;
      N[std::size_t(i)] = saved + r[std::size_t(i + 1)] * q;
      saved = l[std::size_t(j - i)] * q;
    }
    N[std::size_t(j)] = saved;
  }
  return N;
}

Num Spline::eval(double x) const {
  const int k = span(x);
  const Num N = basis(k, x);
  Num r(cp[0].size(), 0.0);
  for (int j = 0; j <= deg; ++j) {
    const Num& p = cp[std::size_t(k - deg + j)];
    for (std::size_t c = 0; c < r.size(); ++c) r[c] += N[std::size_t(j)] * p[c];
  }
  return r;
}

Spline Spline::derivative() const {
  Spline d;
  if (deg == 0) return *this;
  d.deg = deg - 1;
  d.t.assign(t.begin() + 1, t.end() - 1);
  for (int i = 0; i + 1 < n(); ++i) {
    const double den = t[std::size_t(i + deg + 1)] - t[std::size_t(i + 1)];
    const double f = den > 0 ? deg / den : 0;
    Num q(cp[0].size());
    for (std::size_t c = 0; c < q.size(); ++c) q[c] = f * (cp[std::size_t(i + 1)][c] - cp[std::size_t(i)][c]);
    d.cp.push_back(std::move(q));
  }
  return d;
}

double Spline::greville(int i) const {
  double s = 0;
  for (int k = 1; k <= deg; ++k) s += t[std::size_t(i + k)];
  return s / deg;
}

int Spline::multiplicity(double x) const {
  const double eps = 1e-12 * std::max(1e-300, b() - a());
  return int(std::count_if(t.begin(), t.end(), [&](double k) { return std::abs(k - x) <= eps; }));
}

void Spline::insertKnot(double x) {
  // Snap onto a knot that is already there, so repeats are exact.
  for (double k : t)
    if (std::abs(k - x) <= 1e-12 * (b() - a())) x = k;
  const int k = span(x), s = multiplicity(x);
  if (s >= deg) return;
  std::vector<Num> q;
  q.reserve(cp.size() + 1);
  for (int i = 0; i <= n(); ++i) {
    if (i <= k - deg) q.push_back(cp[std::size_t(i)]);
    else if (i > k - s) q.push_back(cp[std::size_t(i - 1)]);
    else {
      const double al = (x - t[std::size_t(i)]) / (t[std::size_t(i + deg)] - t[std::size_t(i)]);
      Num p(cp[0].size());
      for (std::size_t c = 0; c < p.size(); ++c) p[c] = al * cp[std::size_t(i)][c] + (1 - al) * cp[std::size_t(i - 1)][c];
      q.push_back(std::move(p));
    }
  }
  t.insert(t.begin() + k + 1, x);
  cp = std::move(q);
}

std::vector<double> Spline::interiorKnots() const {
  const double eps = 1e-12 * (b() - a());
  std::vector<double> r;
  for (double k : t)
    if (k > a() + eps && k < b() - eps) r.push_back(k);
  return r;
}

void Spline::raiseDegreeTo(int d) {
  while (deg < d) {
    // One degree up: every knot repeated once more, and the same function interpolated in that space.
    Num in;
    const auto old = interiorKnots();
    for (std::size_t i = 0; i < old.size(); ++i) {
      in.push_back(old[i]);
      if (i + 1 == old.size() || old[i + 1] != old[i]) in.push_back(old[i]);
    }
    const Spline s = *this;
    *this = interpolate(deg + 1, clampedKnots(deg + 1, a(), b(), in), [&](double x) { return s.eval(x); });
    cp.front() = s.eval(s.a());
    cp.back() = s.eval(s.b());
  }
}

void Spline::setDomain(double na, double nb) {
  const double oa = a(), ob = b(), f = (nb - na) / (ob - oa);
  for (double& k : t) k = k == ob ? nb : na + (k - oa) * f;
}

void Spline::reverse() {
  const double s = a() + b();
  Num r;
  for (auto it = t.rbegin(); it != t.rend(); ++it) r.push_back(s - *it);
  t = r;
  std::reverse(cp.begin(), cp.end());
}

Spline interpolate(int deg, const Num& t, const std::function<Num(double)>& f) {
  Spline s;
  s.deg = deg;
  s.t = t;
  const int n = int(t.size()) - deg - 1;
  s.cp.assign(std::size_t(n), Num(1, 0.0));
  // Collocation at the Greville points: banded and totally positive, so elimination without
  // pivoting is stable.
  std::vector<Num> rhs(static_cast<std::size_t>(n));
  std::vector<Num> A(std::size_t(n), Num(std::size_t(2 * deg + 1), 0.0));  // A[i][j - i + deg]
  for (int i = 0; i < n; ++i) {
    const double x = std::clamp(s.greville(i), s.a(), s.b());
    const int k = s.span(x);
    const Num N = s.basis(k, x);
    for (int j = 0; j <= deg; ++j) {
      const int off = k - deg + j - i + deg;
      if (off >= 0 && off <= 2 * deg) A[std::size_t(i)][std::size_t(off)] = N[std::size_t(j)];
    }
    rhs[std::size_t(i)] = f(x);
  }
  for (int i = 0; i < n; ++i)
    for (int r = i + 1; r <= std::min(n - 1, i + deg); ++r) {
      const double m = A[std::size_t(r)][std::size_t(i - r + deg)] / A[std::size_t(i)][std::size_t(deg)];
      if (m == 0) continue;
      for (int c = i; c <= std::min(n - 1, i + deg); ++c) A[std::size_t(r)][std::size_t(c - r + deg)] -= m * A[std::size_t(i)][std::size_t(c - i + deg)];
      for (std::size_t q = 0; q < rhs[0].size(); ++q) rhs[std::size_t(r)][q] -= m * rhs[std::size_t(i)][q];
    }
  for (int i = n - 1; i >= 0; --i) {
    for (int c = i + 1; c <= std::min(n - 1, i + deg); ++c)
      for (std::size_t q = 0; q < rhs[0].size(); ++q) rhs[std::size_t(i)][q] -= A[std::size_t(i)][std::size_t(c - i + deg)] * rhs[std::size_t(c)][q];
    for (double& q : rhs[std::size_t(i)]) q /= A[std::size_t(i)][std::size_t(deg)];
  }
  s.cp = std::move(rhs);
  return s;
}

Num clampedKnots(int deg, double a, double b, const std::vector<double>& interior) {
  Num t(std::size_t(deg + 1), a);
  t.insert(t.end(), interior.begin(), interior.end());
  t.insert(t.end(), std::size_t(deg + 1), b);
  return t;
}

std::vector<double> mergeKnots(const std::vector<double>& x, const std::vector<double>& y, double eps) {
  std::vector<double> r;
  std::size_t i = 0, j = 0;
  while (i < x.size() || j < y.size()) {
    if (j == y.size() || (i < x.size() && x[i] < y[j] - eps)) r.push_back(x[i++]);
    else if (i == x.size() || y[j] < x[i] - eps) r.push_back(y[j++]);
    else r.push_back(x[i]), ++i, ++j;
  }
  return r;
}

void makeCompatible(Spline& x, Spline& y) {
  const int d = std::max(x.deg, y.deg);
  x.raiseDegreeTo(d);
  y.raiseDegreeTo(d);
  const auto all = mergeKnots(x.interiorKnots(), y.interiorKnots(), 1e-9 * (x.b() - x.a()));
  auto fill = [&](Spline& s) {
    const Num t = clampedKnots(d, s.a(), s.b(), all);
    if (int(t.size()) - d - 1 == s.n()) {
      s.t = t;  // the same knots to the last digit
      return;
    }
    // Insert what is missing, then use the shared values.
    const auto mine = s.interiorKnots();
    std::size_t i = 0;
    for (double k : all) {
      if (i < mine.size() && std::abs(mine[i] - k) <= 1e-9 * (s.b() - s.a())) ++i;
      else s.insertKnot(k);
    }
    if (int(t.size()) - d - 1 == s.n()) s.t = t;
  };
  fill(x);
  fill(y);
}

// ---- nets ---------------------------------------------------------------------------------

Net Net::transposed() const {
  Net r;
  const int U = nu(), V = nv();
  r.u.deg = degV;
  r.u.t = tv;
  r.degV = u.deg;
  r.tv = u.t;
  r.u.cp.assign(std::size_t(V), Num(std::size_t(4 * U)));
  for (int i = 0; i < U; ++i)
    for (int j = 0; j < V; ++j)
      for (int c = 0; c < 4; ++c) r.u.cp[std::size_t(j)][std::size_t(4 * i + c)] = u.cp[std::size_t(i)][std::size_t(4 * j + c)];
  return r;
}

Spline fromCurve(const Handle(Geom_BSplineCurve)& in) {
  Handle(Geom_BSplineCurve) c = in;
  if (c->IsPeriodic()) {
    c = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
    c->SetNotPeriodic();
  }
  Spline s;
  s.deg = c->Degree();
  TColStd_Array1OfReal f(1, c->NbPoles() + s.deg + 1);
  c->KnotSequence(f);
  s.t.assign(f.begin(), f.end());
  for (int i = 1; i <= c->NbPoles(); ++i) {
    const gp_Pnt p = c->Pole(i);
    const double w = c->Weight(i);
    s.cp.push_back({p.X() * w, p.Y() * w, p.Z() * w, w});
  }
  return s;
}

namespace {
void occtKnots(const Num& t, TColStd_Array1OfReal*& k, TColStd_Array1OfInteger*& m) {
  std::vector<double> kv;
  std::vector<int> mv;
  const double eps = 1e-13 * std::max(1e-300, t.back() - t.front());
  for (double x : t) {
    if (!kv.empty() && x - kv.back() <= eps) ++mv.back();
    else kv.push_back(x), mv.push_back(1);
  }
  k = new TColStd_Array1OfReal(1, int(kv.size()));
  m = new TColStd_Array1OfInteger(1, int(mv.size()));
  for (std::size_t i = 0; i < kv.size(); ++i) k->SetValue(int(i) + 1, kv[i]), m->SetValue(int(i) + 1, mv[i]);
}
struct Knots {
  TColStd_Array1OfReal* k = nullptr;
  TColStd_Array1OfInteger* m = nullptr;
  explicit Knots(const Num& t) { occtKnots(t, k, m); }
  Knots(const Knots&) = delete;
  Knots& operator=(const Knots&) = delete;
  ~Knots() { delete k, delete m; }
};
void checkWeight(double w) {
  if (!(w > 1e-9)) throw GeometryError("this would give a control point no weight");
}
}  // namespace

Handle(Geom_BSplineCurve) toCurve(const Spline& s) {
  TColgp_Array1OfPnt p(1, s.n());
  TColStd_Array1OfReal w(1, s.n());
  bool rat = false;
  for (int i = 0; i < s.n(); ++i) {
    const Num& q = s.cp[std::size_t(i)];
    checkWeight(q[3]);
    p.SetValue(i + 1, gp_Pnt(q[0] / q[3], q[1] / q[3], q[2] / q[3]));
    w.SetValue(i + 1, q[3]);
    rat = rat || std::abs(q[3] - s.cp[0][3]) > 1e-12 * s.cp[0][3];
  }
  Knots k(s.t);
  if (rat) return new Geom_BSplineCurve(p, w, *k.k, *k.m, s.deg);
  return new Geom_BSplineCurve(p, *k.k, *k.m, s.deg);
}

Net fromSurface(const Handle(Geom_BSplineSurface)& in) {
  Handle(Geom_BSplineSurface) s = in;
  if (s->IsUPeriodic() || s->IsVPeriodic()) {
    s = Handle(Geom_BSplineSurface)::DownCast(s->Copy());
    if (s->IsUPeriodic()) s->SetUNotPeriodic();
    if (s->IsVPeriodic()) s->SetVNotPeriodic();
  }
  Net n;
  n.u.deg = s->UDegree();
  n.degV = s->VDegree();
  TColStd_Array1OfReal fu(1, s->NbUPoles() + s->UDegree() + 1), fv(1, s->NbVPoles() + s->VDegree() + 1);
  s->UKnotSequence(fu);
  s->VKnotSequence(fv);
  n.u.t.assign(fu.begin(), fu.end());
  n.tv.assign(fv.begin(), fv.end());
  for (int i = 1; i <= s->NbUPoles(); ++i) {
    Num row;
    for (int j = 1; j <= s->NbVPoles(); ++j) {
      const gp_Pnt p = s->Pole(i, j);
      const double w = s->Weight(i, j);
      row.insert(row.end(), {p.X() * w, p.Y() * w, p.Z() * w, w});
    }
    n.u.cp.push_back(std::move(row));
  }
  return n;
}

Handle(Geom_BSplineSurface) toSurface(const Net& n) {
  TColgp_Array2OfPnt p(1, n.nu(), 1, n.nv());
  TColStd_Array2OfReal w(1, n.nu(), 1, n.nv());
  bool rat = false;
  const double w0 = n.u.cp[0][3];
  for (int i = 0; i < n.nu(); ++i)
    for (int j = 0; j < n.nv(); ++j) {
      const double* q = &n.u.cp[std::size_t(i)][std::size_t(4 * j)];
      checkWeight(q[3]);
      p.SetValue(i + 1, j + 1, gp_Pnt(q[0] / q[3], q[1] / q[3], q[2] / q[3]));
      w.SetValue(i + 1, j + 1, q[3]);
      rat = rat || std::abs(q[3] - w0) > 1e-12 * w0;
    }
  Knots ku(n.u.t), kv(n.tv);
  if (rat) return new Geom_BSplineSurface(p, w, *ku.k, *kv.k, *ku.m, *kv.m, n.u.deg, n.degV);
  return new Geom_BSplineSurface(p, *ku.k, *kv.k, *ku.m, *kv.m, n.u.deg, n.degV);
}

// ---- shapes -------------------------------------------------------------------------------

bool isCurveShape(const TopoDS_Shape& s) {
  return !TopExp_Explorer(s, TopAbs_FACE).More() && TopExp_Explorer(s, TopAbs_EDGE).More();
}

Handle(Geom_BSplineCurve) curveNurbs(const TopoDS_Shape& s) {
  int edges = 0;
  TopoDS_Edge edge;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) edge = TopoDS::Edge(e.Current()), ++edges;
  if (edges != 1) throw GeometryError("this works on a single curve; Explode a polycurve or Rebuild it first");
  double a, b;
  Handle(Geom_Curve) c = BRep_Tool::Curve(edge, a, b);
  if (c.IsNull()) throw GeometryError("the curve has no geometry");
  Handle(Geom_BSplineCurve) bs = Handle(Geom_BSplineCurve)::DownCast(c);
  const double eps = 1e-12 * std::max(1.0, b - a);
  if (!bs.IsNull() && std::abs(bs->FirstParameter() - a) < eps && std::abs(bs->LastParameter() - b) < eps)
    bs = Handle(Geom_BSplineCurve)::DownCast(bs->Copy());
  else if (c->IsPeriodic() && std::abs(b - a - c->Period()) < 1e-9 && std::abs(a - c->FirstParameter()) < 1e-9)
    bs = GeomConvert::CurveToBSplineCurve(c);
  else
    bs = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, a, b));
  if (edge.Orientation() == TopAbs_REVERSED) bs->Reverse();
  return bs;
}

TopoDS_Shape curveShape(const Handle(Geom_BSplineCurve)& c) { return BRepBuilderAPI_MakeEdge(c).Edge(); }

TopoDS_Face faceNurbs(const TopoDS_Shape& s, Handle(Geom_BSplineSurface)& surface) {
  int faces = 0;
  TopoDS_Face f;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) f = TopoDS::Face(e.Current()), ++faces;
  if (faces != 1) throw GeometryError("this works on a single surface; use ExtractSrf or Explode on a polysurface first");
  TopLoc_Location loc;
  Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f, loc));
  if (auto bz = Handle(Geom_BezierSurface)::DownCast(BRep_Tool::Surface(f)); !bz.IsNull()) {
    surface = GeomConvert::SurfaceToBSplineSurface(bz);
    return withSurface(f, surface, true);
  }
  if (bs.IsNull()) {
    f = TopoDS::Face(BRepBuilderAPI_NurbsConvert(f, true).Shape());
    bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f, loc));
  }
  if (bs.IsNull()) throw GeometryError("this surface has no NURBS form");
  if (!loc.IsIdentity()) {
    const gp_Trsf t = loc.Transformation();
    const TopAbs_Orientation o = f.Orientation();
    f = TopoDS::Face(BRepBuilderAPI_Transform(f.Located(TopLoc_Location()), t, true).Shape());
    f.Orientation(o);
    bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f, loc));
  }
  surface = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
  return f;
}

bool untrimmed(const TopoDS_Face& f) {
  Handle(Geom_Surface) s = BRep_Tool::Surface(f);
  double a[4];
  s->Bounds(a[0], a[1], a[2], a[3]);
  int wires = 0;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
  if (wires != 1) return false;
  const double eu = 1e-7 * std::max(1e-9, a[1] - a[0]), ev = 1e-7 * std::max(1e-9, a[3] - a[2]);
  for (TopExp_Explorer e(f, TopAbs_EDGE); e.More(); e.Next()) {
    double p, q;
    Handle(Geom2d_Curve) c = BRep_Tool::CurveOnSurface(TopoDS::Edge(e.Current()), f, p, q);
    if (c.IsNull()) return false;
    bool on[4] = {true, true, true, true};
    for (int i = 0; i <= 4; ++i) {
      const gp_Pnt2d x = c->Value(p + (q - p) * i / 4);
      on[0] = on[0] && std::abs(x.X() - a[0]) < eu, on[1] = on[1] && std::abs(x.X() - a[1]) < eu;
      on[2] = on[2] && std::abs(x.Y() - a[2]) < ev, on[3] = on[3] && std::abs(x.Y() - a[3]) < ev;
    }
    if (!on[0] && !on[1] && !on[2] && !on[3]) return false;
  }
  return true;
}

TopoDS_Face withSurface(const TopoDS_Face& f, const Handle(Geom_BSplineSurface)& s, bool sameShape) {
  const bool reversed = f.Orientation() == TopAbs_REVERSED;
  if (untrimmed(f)) {
    BRepBuilderAPI_MakeFace mk(s, Precision::Confusion());
    if (!mk.IsDone()) throw GeometryError("the surface came out degenerate");
    TopoDS_Face r = mk.Face();
    if (reversed) r.Reverse();
    return r;
  }
  const TopoDS_Face old = TopoDS::Face(f.Oriented(TopAbs_FORWARD));
  Handle(Geom_Surface) os = BRep_Tool::Surface(old);
  BRep_Builder bb;
  TopoDS_Face r;
  bb.MakeFace(r, s, Precision::Confusion());
  TopTools_DataMapOfShapeShape vs, es;
  auto vertex = [&](const TopoDS_Vertex& v, const gp_Pnt& p) {
    if (vs.IsBound(v)) {
      TopoDS_Vertex n = TopoDS::Vertex(vs.Find(v));
      bb.UpdateVertex(n, std::max(BRep_Tool::Tolerance(n), 1.01 * p.Distance(BRep_Tool::Pnt(n))));
      return n;
    }
    TopoDS_Vertex n;
    bb.MakeVertex(n, p, sameShape ? BRep_Tool::Tolerance(v) : Precision::Confusion());
    vs.Bind(v, n);
    return n;
  };
  auto edge = [&](const TopoDS_Edge& eIn) {
    const TopoDS_Edge e = TopoDS::Edge(eIn.Oriented(TopAbs_FORWARD));
    if (es.IsBound(e)) return TopoDS::Edge(es.Find(e));
    double a, b;
    Handle(Geom2d_Curve) c1 = BRep_Tool::CurveOnSurface(e, old, a, b), c2;
    if (c1.IsNull()) throw GeometryError("a trim has no curve on its surface; RebuildEdges first");
    if (BRep_Tool::IsClosed(e, old)) c2 = BRep_Tool::CurveOnSurface(TopoDS::Edge(e.Reversed()), old, a, b);
    auto at = [&](double t) {
      const gp_Pnt2d q = c1->Value(t);
      return s->Value(q.X(), q.Y());
    };
    TopoDS_Vertex v0, v1;
    TopExp::Vertices(e, v0, v1);
    TopoDS_Edge n;
    bb.MakeEdge(n);
    const double tol = sameShape ? BRep_Tool::Tolerance(e) : Precision::Confusion();
    if (c2.IsNull()) bb.UpdateEdge(n, c1, r, tol);
    else bb.UpdateEdge(n, c1, c2, r, tol);
    bb.Range(n, a, b);
    if (BRep_Tool::Degenerated(e)) {
      if (!sameShape && at(a).Distance(at(0.5 * (a + b))) > 1e-6)
        throw GeometryError("this opens a pole of a trimmed surface; Untrim it first");
      bb.Degenerated(n, true);
    } else if (sameShape) {
      double p, q;
      bb.UpdateEdge(n, BRep_Tool::Curve(e, p, q), tol);
      bb.SameParameter(n, true), bb.SameRange(n, true);
    } else {
      if (!BRepLib::BuildCurve3d(n, 1e-6, GeomAbs_C1, 14, 200)) throw GeometryError("a trim could not follow the surface");
    }
    if (!v0.IsNull()) bb.Add(n, vertex(v0, sameShape ? BRep_Tool::Pnt(v0) : at(a)).Oriented(TopAbs_FORWARD));
    if (!v1.IsNull()) bb.Add(n, vertex(v1, sameShape ? BRep_Tool::Pnt(v1) : at(b)).Oriented(TopAbs_REVERSED));
    es.Bind(e, n);
    return n;
  };
  for (TopoDS_Iterator w(old); w.More(); w.Next()) {
    if (w.Value().ShapeType() != TopAbs_WIRE) continue;
    TopoDS_Wire nw;
    bb.MakeWire(nw);
    for (TopoDS_Iterator e(w.Value().Oriented(TopAbs_FORWARD)); e.More(); e.Next())
      bb.Add(nw, edge(TopoDS::Edge(e.Value())).Oriented(e.Value().Orientation()));
    nw.Closed(true);
    bb.Add(r, nw.Oriented(w.Value().Orientation()));
  }
  if (!sameShape) BRepLib::UpdateTolerances(r, false);
  if (reversed) r.Reverse();
  return r;
}

double nearestParameter(const Handle(Geom_Curve)& c, double a, double b, const gp_Pnt& p) {
  int n = 100;
  if (auto bs = Handle(Geom_BSplineCurve)::DownCast(c); !bs.IsNull()) n = std::max(n, 12 * bs->NbKnots());
  int k = 0;
  double best = 1e300;
  for (int i = 0; i <= n; ++i)
    if (const double d = c->Value(a + (b - a) * i / n).SquareDistance(p); d < best) best = d, k = i;
  double lo = a + (b - a) * std::max(0, k - 1) / n, hi = a + (b - a) * std::min(n, k + 1) / n;
  for (int i = 0; i < 100 && hi - lo > 1e-14 * std::max(1.0, std::abs(hi)); ++i) {
    const double x = lo + (hi - lo) / 3, y = hi - (hi - lo) / 3;
    if (c->Value(x).SquareDistance(p) < c->Value(y).SquareDistance(p)) hi = y;
    else lo = x;
  }
  const double x = 0.5 * (lo + hi);
  // Distances stop telling points apart long before parameters do: finish on the tangent.
  double t = x;
  for (int i = 0; i < 4; ++i) {
    gp_Pnt q;
    gp_Vec d;
    c->D1(t, q, d);
    if (d.SquareMagnitude() < 1e-30) break;
    const double nt = std::clamp(t + gp_Vec(q, p).Dot(d) / d.SquareMagnitude(), a, b);
    if (c->Value(nt).SquareDistance(p) > c->Value(t).SquareDistance(p) + 1e-18) break;
    t = nt;
  }
  return t;
}

gp_Pnt2d nearestParameters(const Handle(Geom_Surface)& s, const gp_Pnt& p) {
  ShapeAnalysis_Surface sas(s);
  return sas.ValueOfUV(p, 1e-9);
}

}  // namespace ak::nurbs
