// Continuity between curves and surfaces: measuring it, and making it. See akriti/nurbs.hpp.
//
// Matching works on the derivatives at the edge. A surface leaving an edge of another one is
// written as the other surface run on past its edge, S(s, t) = B(-k(t) s, t). Its first rows of
// control points follow from the value and the first two derivatives across the edge, so position,
// tangent plane and curvature agree along the whole edge and not only at sample points. For an
// edge that is a side of the other surface this is exact; along a trim it is refined until it is
// within tolerance.
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_core.hpp"
#include "occt_util.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRep_Tool.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace ak::nurbs {

using occ::P;
using occ::toVec;

namespace {

constexpr double kDeg = 57.29577951308232;

void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}

TopoDS_Edge oneEdge(const TopoDS_Shape& s) {
  TopExp_Explorer e(s, TopAbs_EDGE);
  require(e.More(), "pick an edge or a curve");
  TopoDS_Edge r = TopoDS::Edge(e.Current());
  e.Next();
  require(!e.More(), "pick a single edge or curve");
  return r;
}

gp_Vec euclid(const double* h, const double* d) {  // velocity from homogeneous value and derivative
  const double w = h[3];
  return gp_Vec((d[0] - d[3] * h[0] / w) / w, (d[1] - d[3] * h[1] / w) / w, (d[2] - d[3] * h[2] / w) / w);
}

// ---- the face next to an edge, seen from points of the edge

struct Local {
  gp_Pnt p;
  gp_Vec t;    // along the edge, unit
  gp_Vec n;    // surface normal, unit
  gp_Vec out;  // in the tangent plane, across the edge, away from the face, unit
  double k = 0;  // normal curvature in that direction, along n
  bool ok = false;
};

class EdgeOnFace {
 public:
  EdgeOnFace(const TopoDS_Edge& e, const TopoDS_Face& f) {
    // The edge as this face holds it, with its own trim curve.
    face_ = TopoDS::Face(f.Oriented(TopAbs_FORWARD));
    TopoDS_Edge mine = e;
    for (TopExp_Explorer x(face_, TopAbs_EDGE); x.More(); x.Next())
      if (x.Current().IsSame(e)) {
        mine = TopoDS::Edge(x.Current());
        break;
      }
    rev_ = mine.Orientation() == TopAbs_REVERSED;
    curve_ = BRep_Tool::Curve(mine, a_, b_);
    s_ = BRep_Tool::Surface(face_);
    double f2, l2;
    pc_ = BRep_Tool::CurveOnSurface(mine, face_, f2, l2);
    require(!curve_.IsNull(), "that edge has no curve");
    require(!pc_.IsNull(), "that edge does not belong to the surface");
  }
  double a() const { return a_; }
  double b() const { return b_; }
  const Handle(Geom_Curve)& curve() const { return curve_; }
  Local at(double x) const {
    Local r;
    gp_Vec d;
    curve_->D1(x, r.p, d);
    if (d.Magnitude() < 1e-14) return r;
    r.t = d.Normalized();
    gp_Pnt2d q;
    gp_Vec2d dq;
    pc_->D1(x, q, dq);
    GeomLProp_SLProps sl(s_, q.X(), q.Y(), 2, 1e-12);
    if (!sl.IsNormalDefined()) return r;
    r.n = gp_Vec(sl.Normal());
    // The face lies to the left of its boundary in (u, v).
    if (rev_) dq.Reverse();
    const gp_Vec in = sl.D1U() * -dq.Y() + sl.D1V() * dq.X();
    r.out = r.n.Crossed(r.t);
    if (r.out.Magnitude() < 1e-12) return r;
    r.out.Normalize();
    if (r.out.Dot(in) > 0) r.out.Reverse();
    // Second fundamental form in that direction.
    const gp_Vec &u = sl.D1U(), &v = sl.D1V();
    const double E = u.Dot(u), F = u.Dot(v), G = v.Dot(v), D = E * G - F * F;
    if (D < 1e-30) return r;
    const double xu = u.Dot(r.out), xv = v.Dot(r.out), A = (G * xu - F * xv) / D, B = (E * xv - F * xu) / D;
    r.k = sl.D2U().Dot(r.n) * A * A + 2 * sl.DUV().Dot(r.n) * A * B + sl.D2V().Dot(r.n) * B * B;
    r.ok = true;
    return r;
  }

 private:
  TopoDS_Face face_;
  bool rev_ = false;
  Handle(Geom_Curve) curve_;
  Handle(Geom_Surface) s_;
  Handle(Geom2d_Curve) pc_;
  double a_ = 0, b_ = 1;
};

// ---- sides of a NURBS surface

// The side of the surface an edge runs along from corner to corner: 0 u start, 1 u end,
// 2 v start, 3 v end; -1 when it is not a whole side.
int sideOf(const Handle(Geom_BSplineSurface)& s, const TopoDS_Edge& e, double tol) {
  double u0, u1, v0, v1;
  s->Bounds(u0, u1, v0, v1);
  BRepAdaptor_Curve c(e);
  const gp_Pnt p = c.Value(c.FirstParameter()), q = c.Value(c.LastParameter());
  int best = -1;
  double bestGap = tol;
  for (int i = 0; i < 4; ++i) {
    Handle(Geom_Curve) iso = i < 2 ? s->UIso(i == 0 ? u0 : u1) : s->VIso(i == 2 ? v0 : v1);
    const double a = i < 2 ? v0 : u0, b = i < 2 ? v1 : u1;
    const gp_Pnt x = iso->Value(a), y = iso->Value(b);
    double g = std::min(std::max(p.Distance(x), q.Distance(y)), std::max(p.Distance(y), q.Distance(x)));
    for (int k = 1; k < 8 && g < bestGap; ++k) {
      const gp_Pnt m = c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * k / 8);
      g = std::max(g, m.Distance(iso->Value(nearestParameter(iso, a, b, m))));
    }
    if (g < bestGap) bestGap = g, best = i;
  }
  return best;
}

// The surface turned so the side is at the start of u.
Net fromSide(const Handle(Geom_BSplineSurface)& s, int side) {
  Net n = fromSurface(s);
  if (side >= 2) n = n.transposed();
  if (side == 1 || side == 3) n.u.reverse();
  return n;
}
Handle(Geom_BSplineSurface) backToSurface(Net n, int side) {
  if (side == 1 || side == 3) n.u.reverse();
  if (side >= 2) n = n.transposed();
  return toSurface(n);
}

// One row of a net as a spline along the side, over [0, 1].
Spline along(const Net& n, const Num& row) {
  Spline r;
  r.deg = n.degV;
  r.t = n.tv;
  for (std::size_t j = 0; j + 3 < row.size(); j += 4) r.cp.push_back({row[j], row[j + 1], row[j + 2], row[j + 3]});
  r.setDomain(0, 1);
  return r;
}
Num flat(const Spline& s) {
  Num r;
  for (auto& p : s.cp) r.insert(r.end(), p.begin(), p.end());
  return r;
}

// Value and first two derivatives across a side, as splines along it.
struct Rows {
  Spline h0, h1, h2;
};
Rows rowsAt(const Net& n) {
  Rows r;
  r.h0 = along(n, n.u.cp[0]);
  const Spline d1 = n.u.derivative();
  r.h1 = along(n, d1.cp[0]);
  if (n.u.deg >= 2) r.h2 = along(n, d1.derivative().cp[0]);
  else r.h2 = r.h1, std::for_each(r.h2.cp.begin(), r.h2.cp.end(), [](Num& p) { std::fill(p.begin(), p.end(), 0.0); });
  return r;
}

// ---- what a surface leaving an edge has to start with

// Homogeneous value and derivatives, at fraction t of the edge, of a surface that carries on from
// the edge with speed `speed(t)`.
struct Start {
  std::array<Num, 3> h;
};
class Target {
 public:
  virtual ~Target() = default;
  virtual Start at(double t) const = 0;
  virtual gp_Pnt point(double t) const = 0;
  int degree = 3;               // along the edge, enough to hold it exactly when `exact`
  std::vector<double> knots;    // interior, on [0, 1]
  bool exact = false;
  bool flip = false;            // run the other way
  // Speed across, linear from one end to the other.
  double speed0 = 1, speed1 = 1;
  double weight = 1;            // scale of the homogeneous numbers
  double speed(double t) const { return speed0 + (speed1 - speed0) * t; }
};

class SideTarget : public Target {  // a whole side of a NURBS surface
 public:
  SideTarget(const Handle(Geom_BSplineSurface)& s, int side) : r_(rowsAt(fromSide(s, side))) {
    degree = r_.h0.deg;
    knots = r_.h0.interiorKnots();
    exact = true;
  }
  gp_Pnt point(double t) const override {
    const Num p = r_.h0.eval(flip ? 1 - t : t);
    return gp_Pnt(p[0] / p[3], p[1] / p[3], p[2] / p[3]);
  }
  double unit(double t) const {  // speed of the surface itself across the side
    const double x = flip ? 1 - t : t;
    return euclid(r_.h0.eval(x).data(), r_.h1.eval(x).data()).Magnitude();
  }
  Start at(double t) const override {
    const double x = flip ? 1 - t : t, k = -(k0 + (k1 - k0) * t);
    Start s{{r_.h0.eval(x), r_.h1.eval(x), r_.h2.eval(x)}};
    for (int i = 0; i < 4; ++i) {
      const auto c = std::size_t(i);
      s.h[0][c] *= weight, s.h[1][c] *= k * weight, s.h[2][c] *= k * k * weight;
    }
    return s;
  }
  void settle() {  // from speeds in mm to factors of the surface's own speed
    k0 = speed0 / std::max(1e-12, unit(0)), k1 = speed1 / std::max(1e-12, unit(1));
    // A pole or a pinched corner has no speed there; the other end's factor serves both.
    if (unit(0) < 1e-6 * unit(0.5)) k0 = k1;
    if (unit(1) < 1e-6 * unit(0.5)) k1 = k0;
    if (std::abs(k0 - k1) < 0.05 * std::max(k0, k1)) k0 = k1 = 0.5 * (k0 + k1);
  }
  bool varying() const { return k0 != k1; }
  double k0 = 1, k1 = 1;

 private:
  Rows r_;
};

class TrimTarget : public Target {  // any edge of any face
 public:
  TrimTarget(const TopoDS_Edge& e, const TopoDS_Face& f) : e_(e, f) {
    Handle(Geom_BSplineCurve) b = Handle(Geom_BSplineCurve)::DownCast(e_.curve());
    if (!b.IsNull()) {
      degree = std::max(3, b->Degree());
      for (int i = 1; i <= b->NbKnots(); ++i) {
        const double x = (b->Knot(i) - e_.a()) / (e_.b() - e_.a());
        if (x > 1e-9 && x < 1 - 1e-9) knots.insert(knots.end(), std::size_t(std::min(b->Multiplicity(i), b->Degree())), x);
      }
    }
  }
  gp_Pnt point(double t) const override { return e_.curve()->Value(par(t)); }
  Start at(double t) const override {
    Local l = e_.at(par(t));
    // At a corner where the surface has no normal, the next place along stands in.
    for (double d = 1e-6; !l.ok && d < 0.1; d *= 10) l = e_.at(par(t < 0.5 ? t + d : t - d));
    require(l.ok, "the surface has no tangent plane along that edge");
    const gp_Pnt p = point(t);
    const double v = speed(t);
    const gp_Vec d1 = l.out * v, d2 = l.n * (l.k * v * v);
    const double w = weight;
    return {{Num{p.X() * w, p.Y() * w, p.Z() * w, w}, Num{d1.X() * w, d1.Y() * w, d1.Z() * w, 0}, Num{d2.X() * w, d2.Y() * w, d2.Z() * w, 0}}};
  }

 private:
  double par(double t) const { return e_.a() + (e_.b() - e_.a()) * (flip ? 1 - t : t); }
  EdgeOnFace e_;
};

class CurveTarget : public Target {  // a free curve: position only
 public:
  explicit CurveTarget(const TopoDS_Edge& e) {
    c_ = fromCurve(curveNurbs(e));
    c_.setDomain(0, 1);
    degree = c_.deg;
    knots = c_.interiorKnots();
    exact = true;
  }
  gp_Pnt point(double t) const override {
    const Num p = c_.eval(flip ? 1 - t : t);
    return gp_Pnt(p[0] / p[3], p[1] / p[3], p[2] / p[3]);
  }
  Start at(double t) const override {
    Num p = c_.eval(flip ? 1 - t : t);
    for (double& x : p) x *= weight;
    return {{p, Num(4, 0.0), Num(4, 0.0)}};
  }

 private:
  Spline c_;
};

std::unique_ptr<Target> targetOf(const TopoDS_Edge& e, const TopoDS_Shape& face, double tol) {
  if (face.IsNull()) return std::make_unique<CurveTarget>(e);
  const TopoDS_Face f = TopoDS::Face(face);
  Handle(Geom_BSplineSurface) s;
  try {
    faceNurbs(f, s);
    if (const int side = sideOf(s, e, tol); side >= 0) return std::make_unique<SideTarget>(s, side);
  } catch (const Standard_Failure&) {
  }
  return std::make_unique<TrimTarget>(e, f);
}

// The target's interior knots as a spline of a higher degree needs them: a break in some
// derivative stays that break only when the knot repeats more often.
std::vector<double> knotsFor(const Target& g, int deg) {
  std::vector<double> r;
  for (std::size_t i = 0; i < g.knots.size();) {
    std::size_t n = 0;
    while (i + n < g.knots.size() && std::abs(g.knots[i + n] - g.knots[i]) < 1e-12) ++n;
    std::size_t mult = n;
    if (g.exact || int(n) >= g.degree) mult = std::size_t(std::clamp(int(n) + deg - g.degree, 1, deg));
    r.insert(r.end(), mult, g.flip ? 1 - g.knots[i] : g.knots[i]);
    i += n;
  }
  std::sort(r.begin(), r.end());
  return r;
}

// Turn the target to run the same way as p -> q.
void face(Target& g, const gp_Pnt& p, const gp_Pnt& q) {
  g.flip = false;
  const gp_Pnt a = g.point(0), b = g.point(1);
  if (a.Distance(b) < 1e-7) {
    // Closed edges: compare a quarter of the way round.
    return;
  }
  g.flip = p.Distance(a) + q.Distance(b) > p.Distance(b) + q.Distance(a);
}

// First three control points of a clamped spline from its value and derivatives at the start.
void startRows(int d, const Num& t, const Start& s, Num& r0, Num& r1, Num& r2) {
  const double a = t[std::size_t(d)], h0 = t[std::size_t(d + 1)] - a, h1 = t[std::size_t(std::min(d + 2, int(t.size()) - 1))] - a;
  r0 = s.h[0];
  r1 = r0, r2 = r0;
  for (std::size_t c = 0; c < r0.size(); ++c) {
    const double q0 = s.h[1][c], q1 = d >= 2 ? q0 + s.h[2][c] * h0 / (d - 1) : q0;
    r1[c] = r0[c] + q0 * h0 / d;
    r2[c] = r1[c] + q1 * h1 / d;
  }
}

// How well the new rows hold the target between the places they were worked out at.
double rowError(const Spline& got, const std::function<Num(double)>& want) {
  double e = 0;
  const auto in = got.interiorKnots();
  std::vector<double> x{0};
  for (double k : in)
    if (k > x.back() + 1e-12) x.push_back(k);
  x.push_back(1);
  for (std::size_t i = 0; i + 1 < x.size(); ++i)
    for (int q = 1; q < 6; ++q) {
      const double t = x[i] + (x[i + 1] - x[i]) * q / 6;
      const Num a = got.eval(t), b = want(t);
      for (std::size_t c = 0; c < 4; ++c) e = std::max(e, std::abs(a[c] - b[c]));
    }
  return e;
}

std::vector<double> halved(const std::vector<double>& in, int deg) {
  // Every span cut in two, repeats of the old knots kept.
  std::vector<double> r, x{0};
  for (double k : in)
    if (k > x.back() + 1e-12) x.push_back(k);
  x.push_back(1);
  (void)deg;
  for (std::size_t i = 0; i + 1 < x.size(); ++i) {
    if (i > 0)
      for (double k : in)
        if (std::abs(k - x[i]) < 1e-12) r.push_back(k);
    r.push_back(0.5 * (x[i] + x[i + 1]));
  }
  return r;
}

Continuity compare(const std::vector<std::pair<Local, Local>>& at) {
  Continuity r;
  double worst = -1;
  for (auto& [x, y] : at) {
    const double d = x.p.Distance(y.p);
    r.distance = std::max(r.distance, d);
    if (!x.ok || !y.ok) continue;
    double ang = x.n.Angle(y.n) * kDeg;
    const bool opposite = ang > 90;
    if (opposite) ang = 180 - ang;
    r.angle = std::max(r.angle, ang);
    const double k1 = x.k, k2 = opposite ? -y.k : y.k, dk = std::abs(k1 - k2);
    r.curvature = std::max(r.curvature, dk);
    if (dk > 1e-7) r.curvatureRatio = std::max(r.curvatureRatio, dk / std::max(1e-12, std::abs(k1) + std::abs(k2)));
    if (const double q = d * 1000 + ang; q > worst) worst = q, r.worst = toVec(x.p);
  }
  return r;
}

}  // namespace

// ---- measuring ----------------------------------------------------------------------------

std::string Continuity::grade(double dt, double at, double ct) const {
  if (distance > dt) return "not touching";
  if (angle > at) return "G0";
  return curvatureRatio > ct && curvature > 1e-6 ? "G1" : "G2";
}

Continuity edgeContinuity(const TopoDS_Shape& edgeA, const TopoDS_Shape& faceA, const TopoDS_Shape& edgeB, const TopoDS_Shape& faceB,
                          int samples) {
  require(!faceA.IsNull() && !faceB.IsNull(), "pick two surface edges");
  const EdgeOnFace a(oneEdge(edgeA), TopoDS::Face(faceA)), b(oneEdge(edgeB), TopoDS::Face(faceB));
  std::vector<std::pair<Local, Local>> at;
  for (int i = 0; i <= samples; ++i) {
    const Local x = a.at(a.a() + (a.b() - a.a()) * i / samples);
    at.push_back({x, b.at(nearestParameter(b.curve(), b.a(), b.b(), x.p))});
  }
  return compare(at);
}

namespace {
struct End {
  gp_Pnt p;
  gp_Vec t;     // leaving the curve, unit
  gp_Vec k;     // curvature vector
  gp_Vec d1, d2;  // derivatives into the curve
};
// The end of a spline curve nearest a point; the spline is turned so that end is its start.
bool turnToEnd(Spline& s, const Vec3& nearTo) {
  const Num a = s.cp.front(), b = s.cp.back();
  const gp_Pnt pa(a[0] / a[3], a[1] / a[3], a[2] / a[3]), pb(b[0] / b[3], b[1] / b[3], b[2] / b[3]);
  const bool atEnd = pb.Distance(P(nearTo)) < pa.Distance(P(nearTo));
  if (atEnd) s.reverse();
  return atEnd;
}
End endOf(const Spline& s) {
  const Num h = s.eval(s.a());
  const Spline ds = s.derivative();
  const Num d = ds.eval(s.a()), e = s.deg >= 2 ? ds.derivative().eval(s.a()) : Num(4, 0.0);
  End r;
  const double w = h[3];
  r.p = gp_Pnt(h[0] / w, h[1] / w, h[2] / w);
  r.d1 = euclid(h.data(), d.data());
  // S'' = (H'' - 2 w' S' - w'' S) / w
  r.d2 = gp_Vec((e[0] - 2 * d[3] * r.d1.X() - e[3] * r.p.X()) / w, (e[1] - 2 * d[3] * r.d1.Y() - e[3] * r.p.Y()) / w,
                (e[2] - 2 * d[3] * r.d1.Z() - e[3] * r.p.Z()) / w);
  const double v = r.d1.Magnitude();
  require(v > 1e-12, "the curve has no direction at that end");
  const gp_Vec in = r.d1 / v;
  r.t = in.Reversed();
  r.k = (r.d2 - in * r.d2.Dot(in)) / (v * v);
  return r;
}
Spline curveSpline(const TopoDS_Shape& s) {
  // A joined curve is judged by the piece at the end that is asked about.
  return fromCurve(curveNurbs(s));
}
}  // namespace

Continuity curveContinuity(const TopoDS_Shape& a, const Vec3& nearA, const TopoDS_Shape& b, const Vec3& nearB) {
  auto piece = [](const TopoDS_Shape& s, const Vec3& nearTo) {
    // Of a polycurve, the edge that ends nearest.
    TopoDS_Shape best = s;
    double d = 1e300;
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
      BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
      const double x = std::min(c.Value(c.FirstParameter()).Distance(P(nearTo)), c.Value(c.LastParameter()).Distance(P(nearTo)));
      if (x < d) d = x, best = e.Current();
    }
    return best;
  };
  Spline x = curveSpline(piece(a, nearA)), y = curveSpline(piece(b, nearB));
  turnToEnd(x, nearA);
  turnToEnd(y, nearB);
  const End p = endOf(x), q = endOf(y);
  Continuity r;
  r.distance = p.p.Distance(q.p);
  r.angle = p.t.Angle(q.t.Reversed()) * kDeg;
  r.curvature = (p.k - q.k).Magnitude();
  const double sum = p.k.Magnitude() + q.k.Magnitude();
  r.curvatureRatio = r.curvature > 1e-9 && sum > 0 ? r.curvature / sum : 0;
  r.worst = toVec(p.p);
  return r;
}

// ---- making it ----------------------------------------------------------------------------

namespace {
void addRoom(Spline& s, int rows) {
  // Control points come from cutting the longest span in two; the shape stays.
  while (s.n() < rows) {
    std::vector<double> x{s.a()};
    for (double k : s.interiorKnots()) x.push_back(k);
    x.push_back(s.b());
    std::size_t w = 0;
    for (std::size_t i = 0; i + 1 < x.size(); ++i)
      if (x[i + 1] - x[i] > (x[w + 1] - x[w]) * (1 + 1e-9)) w = i;
    s.insertKnot(0.5 * (x[w] + x[w + 1]));
  }
}

void setEnd(Spline& s, const gp_Pnt& p, const gp_Vec& dir, const gp_Vec& k, Match m, double speed = 1) {
  const End was = endOf(s);
  const double v0 = was.d1.Magnitude(), v = v0 * speed;
  const gp_Vec d1 = m >= Match::Tangency ? dir * v : was.d1;
  gp_Vec d2 = was.d2;
  if (m == Match::Curvature) d2 = k * (v * v) + dir * (was.d2.Dot(was.d1 / v0) * speed);
  const Num h = s.eval(s.a());
  const Spline ds = s.derivative();
  const Num d = ds.eval(s.a()), e = s.deg >= 2 ? ds.derivative().eval(s.a()) : Num(4, 0.0);
  const double w = h[3], w1 = d[3], w2 = e[3];
  auto up = [&](double S, double S1, double S2, std::size_t c, Start& r) {
    r.h[0][c] = w * S, r.h[1][c] = w * S1 + w1 * S, r.h[2][c] = w * S2 + 2 * w1 * S1 + w2 * S;
  };
  Start r{{Num(4), Num(4), Num(4)}};
  up(p.X(), d1.X(), d2.X(), 0, r), up(p.Y(), d1.Y(), d2.Y(), 1, r), up(p.Z(), d1.Z(), d2.Z(), 2, r);
  r.h[0][3] = w, r.h[1][3] = w1, r.h[2][3] = w2;
  Num r0, r1, r2;
  startRows(s.deg, s.t, r, r0, r1, r2);
  s.cp[0] = r0;
  if (m >= Match::Tangency) s.cp[1] = r1;
  if (m >= Match::Curvature) s.cp[2] = r2;
}
}  // namespace

TopoDS_Shape matchCurve(const TopoDS_Shape& a, const Vec3& nearA, const TopoDS_Shape& b, const Vec3& nearB, Match m, bool preserve,
                        bool average, TopoDS_Shape* bOut) {
  Spline x = fromCurve(curveNurbs(a)), y = fromCurve(curveNurbs(b));
  auto prepare = [&](Spline& s) {
    s.raiseDegreeTo(std::max(s.deg, int(m)));
    addRoom(s, int(m) + 1 + (preserve ? 3 : 1));
  };
  const bool rx = turnToEnd(x, nearA), ry = turnToEnd(y, nearB);
  prepare(x);
  const End p = endOf(x), q = endOf(y);
  if (!average) {
    // a carries on the way b leaves off.
    setEnd(x, q.p, q.t, q.k, m);
  } else {
    prepare(y);
    const gp_Pnt mid(0.5 * (p.p.XYZ() + q.p.XYZ()));
    gp_Vec dir = q.t - p.t;  // both leave towards each other
    require(m == Match::Position || dir.Magnitude() > 1e-9, "the two ends point the same way; there is no middle to meet in");
    if (dir.Magnitude() > 1e-9) dir.Normalize();
    gp_Vec k = (p.k + q.k) * 0.5;
    k -= dir * k.Dot(dir);
    setEnd(x, mid, dir, k, m);
    setEnd(y, mid, dir.Reversed(), k, m);
    if (ry) y.reverse();
    if (bOut) *bOut = curveShape(toCurve(y));
  }
  if (rx) x.reverse();
  return curveShape(toCurve(x));
}

TopoDS_Shape endBulge(const TopoDS_Shape& curve, const Vec3& nearTo, double factor) {
  require(factor > 0, "the bulge must be more than zero");
  Spline s = fromCurve(curveNurbs(curve));
  const bool turned = turnToEnd(s, nearTo);
  s.raiseDegreeTo(std::max(s.deg, 2));
  addRoom(s, 6);
  const End e = endOf(s);
  setEnd(s, e.p, e.t.Reversed(), e.k, Match::Curvature, factor);
  if (turned) s.reverse();
  return curveShape(toCurve(s));
}

TopoDS_Shape matchSurface(const TopoDS_Shape& a, const TopoDS_Shape& edgeA, const TopoDS_Shape& edgeB, const TopoDS_Shape& faceB, Match m,
                          Match preserve, Continuity* reached) {
  require(!faceB.IsNull() || m == Match::Position, "a free curve can only be matched in position; pick a surface edge");
  Handle(Geom_BSplineSurface) sa;
  const TopoDS_Face fa = faceNurbs(a, sa);
  const TopoDS_Edge ea = oneEdge(edgeA), eb = oneEdge(edgeB);
  const double size = std::max(1.0, geom::boundingBox(a).diagonal());
  const int side = sideOf(sa, ea, 1e-5 * size);
  require(side >= 0, "pick an untrimmed edge of the surface to change (a whole side of it)");
  Net n = fromSide(sa, side);
  const double v0 = n.tv.front(), v1 = n.tv.back();
  // Room for the rows that change and the rows that hold the other side.
  const int rows = int(m) + 1 + int(preserve) + 1;
  if (n.u.deg < int(m) + 1) n.u.raiseDegreeTo(m == Match::Position ? n.u.deg : 3);
  addRoom(n.u, rows);

  auto target = targetOf(eb, faceB, 1e-6 * size);
  const Rows was = rowsAt(n);
  auto point = [&](double t) {
    const Num p = was.h0.eval(t);
    return gp_Pnt(p[0] / p[3], p[1] / p[3], p[2] / p[3]);
  };
  const bool closedA = point(0).Distance(point(1)) < 1e-7, closedB = target->point(0).Distance(target->point(1)) < 1e-7;
  require(closedA == closedB, "a closed edge cannot be matched to an open one");
  face(*target, point(0), point(1));
  if (closedA) {
    double d[2] = {0, 0};
    for (int f = 0; f < 2; ++f) {
      target->flip = f == 1;
      for (double t : {0.25, 0.5, 0.75}) d[f] += point(t).Distance(target->point(t));
    }
    target->flip = d[1] < d[0];
  }
  // The surface keeps the speed it has across the edge, so its isocurves stay evenly spaced.
  auto speed = [&](double t) { return euclid(was.h0.eval(t).data(), was.h1.eval(t).data()).Magnitude(); };
  target->speed0 = speed(0), target->speed1 = speed(1);
  const double mid = speed(0.5);
  if (target->speed0 < 1e-3 * mid) target->speed0 = mid;
  if (target->speed1 < 1e-3 * mid) target->speed1 = mid;
  double wa = 0;
  for (auto& p : was.h0.cp) wa += p[3] / double(was.h0.cp.size());
  target->weight = wa;
  auto* st = dynamic_cast<SideTarget*>(target.get());
  if (st) {
    target->weight = 1;
    double wb = 0;
    for (int i = 0; i <= 8; ++i) wb += target->at(i / 8.0).h[0][3] / 9;
    target->weight = wa / wb;
    st->settle();
  }

  // Everything along the edge in one set of degree and knots that also holds the target.
  Spline v = n.v();
  v.setDomain(0, 1);
  int deg = std::max(v.deg, target->degree);
  if (st && st->varying()) deg = std::max(deg, target->degree + int(m));
  v.raiseDegreeTo(std::min(deg, 11));
  std::vector<double> knots = mergeKnots(v.interiorKnots(), knotsFor(*target, v.deg), 1e-9);
  const double goal = 1e-6;
  std::vector<Spline> rowsNew;
  for (int pass = 0; pass < 7; ++pass) {
    const Num t = clampedKnots(v.deg, 0, 1, knots);
    double e = 0;
    rowsNew.clear();
    for (int r = 0; r <= int(m); ++r) {
      auto f = [&](double x) {
        Num q[3];
        startRows(n.u.deg, n.u.t, target->at(x), q[0], q[1], q[2]);
        return q[r];
      };
      rowsNew.push_back(interpolate(v.deg, t, f));
      if (!target->exact) e = std::max(e, rowError(rowsNew.back(), f));
    }
    if (e < goal || knots.size() > 400) break;
    knots = halved(knots, v.deg);
  }
  Spline all;  // bring the untouched rows into the same knots
  all.deg = v.deg, all.t = clampedKnots(v.deg, 0, 1, knots), all.cp.assign(all.t.size() - std::size_t(v.deg) - 1, Num(1, 0.0));
  Spline dummy = all;
  makeCompatible(v, dummy);
  v.setDomain(v0, v1);
  Net vn;  // back to rows across the edge
  vn.u = v;
  vn.degV = n.u.deg;
  vn.tv = n.u.t;
  Net out = vn.transposed();
  for (int r = 0; r <= int(m); ++r) out.u.cp[std::size_t(r)] = flat(rowsNew[std::size_t(r)]);
  const Handle(Geom_BSplineSurface) done = backToSurface(out, side);
  const TopoDS_Face result = withSurface(fa, done, false);
  if (reached) {
    // Measured on the finished surface, along the edge it was matched to.
    *reached = Continuity{};
    if (!faceB.IsNull()) {
      TopoDS_Edge joint;
      double best = 1e300;
      const gp_Pnt q = target->point(0.5);
      for (TopExp_Explorer x(result, TopAbs_EDGE); x.More(); x.Next()) {
        if (BRep_Tool::Degenerated(TopoDS::Edge(x.Current()))) continue;
        double p0, p1;
        Handle(Geom_Curve) c = BRep_Tool::Curve(TopoDS::Edge(x.Current()), p0, p1);
        const double d = c->Value(nearestParameter(c, p0, p1, q)).Distance(q);
        if (d < best) best = d, joint = TopoDS::Edge(x.Current());
      }
      *reached = edgeContinuity(eb, faceB, joint, result);
    }
  }
  return result;
}

TopoDS_Shape blendSurface(const TopoDS_Shape& edge1, const TopoDS_Shape& face1, const TopoDS_Shape& edge2, const TopoDS_Shape& face2,
                          Match m1, Match m2, double bulge1, double bulge2) {
  const TopoDS_Edge e1 = oneEdge(edge1), e2 = oneEdge(edge2);
  const double size = std::max(1.0, geom::boundingBox(edge1).diagonal());
  auto a = targetOf(e1, face1, 1e-6 * size), b = targetOf(e2, face2, 1e-6 * size);
  if (face1.IsNull()) m1 = Match::Position;
  if (face2.IsNull()) m2 = Match::Position;
  const bool closed = a->point(0).Distance(a->point(1)) < 1e-7;
  require(closed == (b->point(0).Distance(b->point(1)) < 1e-7), "a closed edge cannot be blended to an open one");
  face(*b, a->point(0), a->point(1));
  if (closed) {
    double d[2] = {0, 0};
    for (int f = 0; f < 2; ++f) {
      b->flip = f == 1;
      for (double t : {0.25, 0.5, 0.75}) d[f] += a->point(t).Distance(b->point(t));
    }
    b->flip = d[1] < d[0];
  }
  // Speeds follow the width of the gap, so the blend bulges evenly.
  double w0 = a->point(0).Distance(b->point(0)), w1 = a->point(1).Distance(b->point(1));
  const double wm = a->point(0.5).Distance(b->point(0.5));
  require(wm > 1e-9 || w0 > 1e-9, "the two edges are in the same place");
  w0 = std::max(w0, 0.05 * wm), w1 = std::max(w1, 0.05 * wm);
  a->speed0 = bulge1 * w0, a->speed1 = bulge1 * w1;
  b->speed0 = bulge2 * w0, b->speed1 = bulge2 * w1;
  int deg = std::max({a->degree, b->degree, 1});
  for (Target* g : {a.get(), b.get()})
    if (auto* st = dynamic_cast<SideTarget*>(g)) {
      double wb = 0;
      for (int i = 0; i <= 8; ++i) wb += g->at(i / 8.0).h[0][3] / 9;
      g->weight = 1 / wb;
      // Speeds were given along the target as it now runs.
      const double u0 = st->unit(0), u1 = st->unit(1), um = std::max(1e-12, st->unit(0.5));
      st->k0 = g->speed0 / (u0 > 1e-6 * um ? u0 : um), st->k1 = g->speed1 / (u1 > 1e-6 * um ? u1 : um);
      if (std::abs(st->k0 - st->k1) < 0.05 * std::max(st->k0, st->k1)) st->k0 = st->k1 = 0.5 * (st->k0 + st->k1);
      if (st->varying()) deg = std::max(deg, g->degree + int(g == a.get() ? m1 : m2));
    }
  deg = std::min(deg, 11);
  const int d = int(m1) + int(m2) + 1;  // across
  const Num tu = clampedKnots(d, 0, 1, {});
  std::vector<double> knots = mergeKnots(knotsFor(*a, deg), knotsFor(*b, deg), 1e-9);
  std::vector<Spline> rows;
  for (int pass = 0; pass < 7; ++pass) {
    const Num t = clampedKnots(deg, 0, 1, knots);
    double e = 0;
    rows.assign(std::size_t(d + 1), {});
    for (int s = 0; s < 2; ++s) {
      const Target& g = s == 0 ? *a : *b;
      for (int r = 0; r <= int(s == 0 ? m1 : m2); ++r) {
        auto f = [&](double x) {
          Num q[3];
          startRows(d, tu, g.at(x), q[0], q[1], q[2]);
          return q[r];
        };
        Spline sp = interpolate(deg, t, f);
        if (!g.exact) e = std::max(e, rowError(sp, f));
        rows[std::size_t(s == 0 ? r : d - r)] = std::move(sp);
      }
    }
    if (e < 1e-6 || knots.size() > 400) break;
    knots = halved(knots, deg);
  }
  Net n;
  n.u.deg = d;
  n.u.t = tu;
  n.degV = deg;
  n.tv = clampedKnots(deg, 0, 1, knots);
  for (auto& r : rows) n.u.cp.push_back(flat(r));
  BRepBuilderAPI_MakeFace mk(toSurface(n), Precision::Confusion());
  require(mk.IsDone(), "the blend came out degenerate");
  return mk.Face();
}

TopoDS_Shape mergeSurfaces(const TopoDS_Shape& a, const TopoDS_Shape& b, bool smooth, double tol) {
  Handle(Geom_BSplineSurface) sa, sb;
  const TopoDS_Face fa = faceNurbs(a, sa), fb = faceNurbs(b, sb);
  require(untrimmed(fa) && untrimmed(fb), "both surfaces must be untrimmed; Untrim or ShrinkTrimmedSrf them first");
  int ia = -1, ib = -1;
  for (TopExp_Explorer e(fa, TopAbs_EDGE); e.More() && ia < 0; e.Next()) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) continue;
    ib = sideOf(sb, TopoDS::Edge(e.Current()), tol);
    if (ib >= 0) ia = sideOf(sa, TopoDS::Edge(e.Current()), tol);
  }
  require(ia >= 0 && ib >= 0, "the two surfaces must share a whole untrimmed edge");
  Net x = fromSide(sa, ia), y = fromSide(sb, ib);
  x.u.reverse();  // the joint is at the end of a and the start of b
  Net xv = x.transposed(), yv = y.transposed();
  const double v0 = xv.u.a(), v1 = xv.u.b();
  // Run b along the joint the same way, with the same degree and knots.
  auto end = [](const Net& n, int row, bool last) {
    const Num& r = n.u.cp[std::size_t(row)];
    const std::size_t k = last ? r.size() - 4 : 0;
    return gp_Pnt(r[k] / r[k + 3], r[k + 1] / r[k + 3], r[k + 2] / r[k + 3]);
  };
  if (end(x, x.nu() - 1, false).Distance(end(y, 0, false)) > end(x, x.nu() - 1, false).Distance(end(y, 0, true))) yv.u.reverse();
  xv.u.setDomain(0, 1), yv.u.setDomain(0, 1);
  makeCompatible(xv.u, yv.u);
  xv.u.setDomain(v0, v1), yv.u.setDomain(v0, v1);
  x = xv.transposed(), y = yv.transposed();
  const int d = std::max(x.u.deg, y.u.deg);
  x.u.raiseDegreeTo(d), y.u.raiseDegreeTo(d);
  Num &ra = x.u.cp.back(), &rb = y.u.cp.front();
  double wa = 0, wb = 0;
  for (std::size_t j = 3; j < ra.size(); j += 4) wa += ra[j], wb += rb[j];
  for (auto& r : y.u.cp)
    for (double& q : r) q *= wa / wb;
  double gap = 0;
  for (std::size_t j = 0; j < ra.size(); j += 4) {
    gap = std::max(gap, gp_Pnt(ra[j] / ra[j + 3], ra[j + 1] / ra[j + 3], ra[j + 2] / ra[j + 3])
                            .Distance(gp_Pnt(rb[j] / rb[j + 3], rb[j + 1] / rb[j + 3], rb[j + 2] / rb[j + 3])));
    if (std::abs(ra[j + 3] - rb[j + 3]) > 1e-9 * ra[j + 3]) gap = std::max(gap, 2 * tol);
  }
  require(gap <= std::max(tol, 1e-9), "the shared edge is divided differently on the two surfaces; Rebuild one of them first");
  for (std::size_t j = 0; j < ra.size(); ++j) ra[j] = 0.5 * (ra[j] + rb[j]);
  // Give b the speed across the joint that a has.
  const Num da = x.u.derivative().cp.back(), db = y.u.derivative().cp.front();
  double ab = 0, bb = 0;
  for (std::size_t j = 0; j < da.size(); ++j) ab += da[j] * db[j], bb += db[j] * db[j];
  const double c = ab > 1e-12 * bb ? bb / ab : 1;
  const double joint = x.u.b();
  y.u.setDomain(joint, joint + (y.u.b() - y.u.a()) * c);
  Net n;
  n.degV = x.degV, n.tv = x.tv;
  n.u.deg = d;
  std::vector<double> in = x.u.interiorKnots();
  in.insert(in.end(), std::size_t(d), joint);
  for (double k : y.u.interiorKnots()) in.push_back(k);
  n.u.t = clampedKnots(d, x.u.a(), y.u.b(), in);
  n.u.cp = x.u.cp;
  n.u.cp.insert(n.u.cp.end(), y.u.cp.begin() + 1, y.u.cp.end());
  Handle(Geom_BSplineSurface) s = toSurface(n);
  // Take the repeated knots at the joint out: all of them where the two already run on smoothly,
  // and with `smooth` also where they do not.
  int k = 1;
  for (int i = 1; i <= s->NbUKnots(); ++i)
    if (std::abs(s->UKnot(i) - joint) < std::abs(s->UKnot(k) - joint)) k = i;
  while (s->UMultiplicity(k) > 0) {
    const int mult = s->UMultiplicity(k);
    const double allow = smooth && mult > 1 ? 1e30 : 1e-7;
    if (!s->RemoveUKnot(k, mult - 1, allow) || mult == 1) break;
  }
  BRepBuilderAPI_MakeFace mk(s, Precision::Confusion());
  require(mk.IsDone(), "the merged surface came out degenerate");
  TopoDS_Face r = mk.Face();
  // Face the same way as the first surface.
  const gp_Pnt2d ua = [&] { double p, q, u, v; sa->Bounds(p, q, u, v); return gp_Pnt2d(0.5 * (p + q), 0.5 * (u + v)); }();
  GeomLProp_SLProps na(sa, ua.X(), ua.Y(), 1, 1e-12);
  const gp_Pnt2d um = nearestParameters(s, na.Value());
  GeomLProp_SLProps nm(s, um.X(), um.Y(), 1, 1e-12);
  bool flip = fa.Orientation() == TopAbs_REVERSED;
  if (na.IsNormalDefined() && nm.IsNormalDefined() && na.Normal().Dot(nm.Normal()) < 0) flip = !flip;
  if (flip) r.Reverse();
  return r;
}

}  // namespace ak::nurbs
