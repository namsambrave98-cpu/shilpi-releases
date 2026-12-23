// Edges as the start of another surface. See nurbs_target.hpp.
#include "nurbs_target.hpp"

#include <akriti/geometry.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <GeomLProp_SLProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>

namespace ak::nurbs {

namespace {
void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}
double frac(double x) { return x - std::floor(x); }
}  // namespace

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

EdgeOnFace::EdgeOnFace(const TopoDS_Edge& e, const TopoDS_Face& f) {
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

Local EdgeOnFace::at(double x) const {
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
  r.du = sl.D1U(), r.dv = sl.D1V();
  r.E = r.du.Dot(r.du), r.F = r.du.Dot(r.dv), r.G = r.dv.Dot(r.dv);
  if (r.E * r.G - r.F * r.F < 1e-30) return r;
  r.L = sl.D2U().Dot(r.n), r.M = sl.DUV().Dot(r.n), r.N = sl.D2V().Dot(r.n);
  r.k = r.bend(r.out);
  r.ok = true;
  return r;
}
double Local::bend(const gp_Vec& dir) const {  // the second fundamental form
  const double D = E * G - F * F, xu = du.Dot(dir), xv = dv.Dot(dir), A = (G * xu - F * xv) / D, B = (E * xv - F * xu) / D;
  return L * A * A + 2 * M * A * B + N * B * B;
}

// ---- sides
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

Rows rowsAt(const Net& n) {
  Rows r;
  r.h0 = along(n, n.u.cp[0]);
  const Spline d1 = n.u.derivative();
  r.h1 = along(n, d1.cp[0]);
  if (n.u.deg >= 2) r.h2 = along(n, d1.derivative().cp[0]);
  else r.h2 = r.h1, std::for_each(r.h2.cp.begin(), r.h2.cp.end(), [](Num& p) { std::fill(p.begin(), p.end(), 0.0); });
  return r;
}


// ---- targets
double Target::xOf(double t) const {
  if (pace) return pace(t);
  const double x = flip ? 1 - t : t;
  return shift == 0 ? x : frac(x + shift);
}
double Target::tOf(double x) const {
  if (pace) {
    const bool up = pace(1) > pace(0);
    double a = 0, b = 1;
    for (int i = 0; i < 60; ++i) ((pace(0.5 * (a + b)) < x) == up ? a : b) = 0.5 * (a + b);
    return 0.5 * (a + b);
  }
  const double y = shift == 0 ? x : frac(x - shift);
  return flip ? 1 - y : y;
}
int Target::run() const { return pace ? (pace(1) > pace(0) ? 1 : -1) : flip ? -1 : 1; }

Start Target::at(double t) const {
  Start s = cross ? raw(xOf(t), cross(t), run()) : plain(t);
  if (weight != 1)
    for (Num& h : s.h)
      for (double& x : h) x *= weight;
  return s;
}

gp_Vec Target::direction(double t, double turn) const {
  Cross c;
  c.turn = turn;
  const Start s = raw(xOf(t), c, run());
  const gp_Vec v = euclid(s.h[0].data(), s.h[1].data());
  return v.Magnitude() > 1e-300 ? v.Normalized() : v;
}

// A break in some derivative stays that break in a spline of a higher degree only when the knot
// repeats more often.
std::vector<double> Target::knotsFor(int deg) const {
  std::vector<double> r;
  auto put = [&](double x, std::size_t mult) {
    const double t = tOf(x);
    if (t > 1e-9 && t < 1 - 1e-9) r.insert(r.end(), mult, t);
  };
  for (std::size_t i = 0; i < knots.size();) {
    std::size_t n = 0;
    while (i + n < knots.size() && std::abs(knots[i + n] - knots[i]) < 1e-12) ++n;
    std::size_t mult = n;
    if (exact || int(n) >= degree) mult = std::size_t(std::clamp(int(n) + deg - degree, 1, deg));
    put(knots[i], mult);
    i += n;
  }
  for (double x : joints) put(x, std::size_t(std::max(1, deg - 1)));
  if (shift != 0) put(1e-300, std::size_t(deg));  // the old seam is inside now
  std::sort(r.begin(), r.end());
  return r;
}

void Target::align(const std::function<gp_Pnt(double)>& p, bool closed) {
  flip = false, shift = 0;
  if (!closed) {
    const gp_Pnt a = point(0), b = point(1);
    flip = p(0).Distance(a) + p(1).Distance(b) > p(0).Distance(b) + p(1).Distance(a);
    return;
  }
  const int N = 48;
  std::vector<gp_Pnt> x, y;
  for (int i = 0; i < N; ++i) x.push_back(p(double(i) / N)), y.push_back(rawPoint(double(i) / N));
  auto cost = [&](bool f, int k) {
    double s = 0;
    for (int i = 0; i < N; ++i) s += x[std::size_t(i)].SquareDistance(y[std::size_t((((f ? N - i : i) + k) % N + N) % N)]);
    return s;
  };
  double best = cost(false, 0);
  int k = 0;
  if (const double c = cost(true, 0); c < best * 0.999) best = c, flip = true;
  for (int f = 0; f < 2; ++f)
    for (int i = 1; i < N; ++i)
      if (const double c = cost(f == 1, i); c < best * 0.99 - 1e-12) best = c, flip = f == 1, k = i;
  if (k == 0) return;
  auto fine = [&](double s) {
    double c = 0;
    for (int i = 0; i < N; ++i) c += x[std::size_t(i)].SquareDistance(rawPoint(frac((flip ? 1 - double(i) / N : double(i) / N) + s)));
    return c;
  };
  double a = double(k - 1) / N, b = double(k + 1) / N;
  for (int i = 0; i < 40; ++i) {
    const double u = a + (b - a) / 3, v = b - (b - a) / 3;
    (fine(u) < fine(v) ? b : a) = fine(u) < fine(v) ? v : u;
  }
  shift = std::clamp(0.5 * (a + b), 1e-6, 1 - 1e-6);
}

namespace {
// The direction asked for, in the tangent plane. `ahead` is the usual one, `side` where t rises.
gp_Vec leaving(const gp_Vec& ahead, const gp_Vec& side, const gp_Vec& n, const Cross& c) {
  if (c.toward.SquareMagnitude() > 0) {
    gp_Vec w = c.toward - n * c.toward.Dot(n);
    // A direction along the edge or back over the surface would fold; the usual one stands in.
    if (w.Magnitude() > 1e-12 && w.Normalized().Dot(ahead) > 0.05) return w.Normalized();
    return ahead;
  }
  return ahead * std::cos(c.turn) + side * std::sin(c.turn);
}
}  // namespace

SideTarget::SideTarget(const Handle(Geom_BSplineSurface)& s, int side) : r_(rowsAt(fromSide(s, side))) {
  degree = r_.h0.deg;
  knots = r_.h0.interiorKnots();
  exact = true;
  x0_ = r_.h0.derivative();
  if (x0_.deg >= 1) xx0_ = x0_.derivative();
  x1_ = r_.h1.derivative();
  c_ = toCurve(r_.h0);
}
double SideTarget::nearest(const gp_Pnt& p) const { return nearestParameter(c_, 0, 1, p); }
double SideTarget::unit(double t) const {
  const double x = xOf(t);
  return euclid(r_.h0.eval(x).data(), r_.h1.eval(x).data()).Magnitude();
}
Start SideTarget::plain(double t) const {
  const double x = xOf(t), k = -(k0 + (k1 - k0) * t);
  Start s{{r_.h0.eval(x), r_.h1.eval(x), r_.h2.eval(x)}};
  for (std::size_t c = 0; c < 4; ++c) s.h[1][c] *= k, s.h[2][c] *= k * k;
  return s;
}
Start SideTarget::raw(double x, const Cross& c, int run) const {
  // S(s, t) = B(-a s, t + b s), with a and b so that it leaves in the direction asked for.
  const Num h = r_.h0.eval(x), hu = r_.h1.eval(x), huu = r_.h2.eval(x), hx = x0_.eval(x), hux = x1_.eval(x);
  const Num hxx = xx0_.cp.empty() ? Num(4, 0.0) : xx0_.eval(x);
  const gp_Vec a = euclid(h.data(), hu.data()).Reversed(), b = euclid(h.data(), hx.data()) * run;
  const gp_Vec n = a.Crossed(b);
  double p = 0, q = 0;
  const double aa = a.Dot(a), ab = a.Dot(b), bb = b.Dot(b), det = aa * bb - ab * ab;
  if (n.Magnitude() > 1e-12 * (aa + bb) && det > 0) {
    const gp_Vec ahead = a.Normalized(), nn = n.Normalized();
    const gp_Vec w = leaving(ahead, nn.Crossed(ahead), nn, c) * c.speed;
    p = (bb * w.Dot(a) - ab * w.Dot(b)) / det, q = (aa * w.Dot(b) - ab * w.Dot(a)) / det;
  } else if (aa > 0) {
    p = c.speed / std::sqrt(aa);
  }
  q *= run;
  Start s{{h, Num(4), Num(4)}};
  for (std::size_t i = 0; i < 4; ++i) {
    s.h[1][i] = -p * hu[i] + q * hx[i];
    s.h[2][i] = p * p * huu[i] - 2 * p * q * hux[i] + q * q * hxx[i] + c.slide * s.h[1][i];
  }
  return s;
}
void SideTarget::settle() {
  const double u0 = unit(0), u1 = unit(1), um = std::max(1e-12, unit(0.5));
  // A pole or a pinched corner has no speed there; the middle's serves instead.
  k0 = speed0 / (u0 > 1e-6 * um ? u0 : um), k1 = speed1 / (u1 > 1e-6 * um ? u1 : um);
  if (std::abs(k0 - k1) < 0.05 * std::max(k0, k1)) k0 = k1 = 0.5 * (k0 + k1);
}

namespace {

class CurveTarget : public Target {  // a free curve: position only
 public:
  explicit CurveTarget(const TopoDS_Shape& e) {
    c_ = fromCurve(curveNurbs(e));
    c_.setDomain(0, 1);
    degree = c_.deg;
    knots = c_.interiorKnots();
    exact = true;
    g_ = toCurve(c_);
  }
  gp_Pnt rawPoint(double x) const override { return place(c_.eval(x)); }
  double nearest(const gp_Pnt& p) const override { return nearestParameter(g_, 0, 1, p); }

 protected:
  Start raw(double x, const Cross&, int) const override { return {{c_.eval(x), Num(4, 0.0), Num(4, 0.0)}}; }

 private:
  Spline c_;
  Handle(Geom_BSplineCurve) g_;
};

// Edges of any faces, end to end. A single one keeps its own parameters; along a chain x goes by
// length, so that the pieces follow each other at the same pace.
class EdgesTarget : public Target {
 public:
  explicit EdgesTarget(const std::vector<EdgeOf>& chain) {
    double total = 0;
    for (auto& e : chain) {
      Piece p{EdgeOnFace(oneEdge(e.edge), TopoDS::Face(e.face))};
      p.len = GCPnts_AbscissaPoint::Length(GeomAdaptor_Curve(p.e.curve()), p.e.a(), p.e.b());
      total += p.len;
      p_.push_back(std::move(p));
    }
    if (p_.size() > 1) {
      auto end = [&](std::size_t i, bool last) { return p_[i].e.curve()->Value(last != p_[i].back ? p_[i].e.b() : p_[i].e.a()); };
      for (std::size_t i = 0; i < p_.size(); ++i) {
        if (i == 0) p_[0].back = std::min(end(0, false).Distance(end(1, false)), end(0, false).Distance(end(1, true))) <
                                 std::min(end(0, true).Distance(end(1, false)), end(0, true).Distance(end(1, true)));
        else p_[i].back = end(i, true).Distance(end(i - 1, true)) < end(i, false).Distance(end(i - 1, true));
      }
    }
    double x = 0;
    for (std::size_t i = 0; i < p_.size(); ++i) {
      Piece& p = p_[i];
      p.x0 = x, p.x1 = i + 1 == p_.size() ? 1 : x + p.len / total;
      x = p.x1;
      if (i) joints.push_back(p.x0);
      if (p_.size() > 1) {  // the same speed at both ends as everywhere on the chain
        gp_Pnt q;
        gp_Vec d;
        const double range = p.e.b() - p.e.a();
        for (int k = 0; k < 2; ++k) {
          p.e.curve()->D1((k == 1) != p.back ? p.e.b() : p.e.a(), q, d);
          p.m[k] = std::clamp(p.len / std::max(1e-12, d.Magnitude() * range), 0.0, 3.0);
        }
      }
      if (Handle(Geom_BSplineCurve) b = Handle(Geom_BSplineCurve)::DownCast(p.e.curve()); !b.IsNull()) {
        degree = std::max(degree, b->Degree());
        for (int k = 1; k <= b->NbKnots(); ++k) {
          const double y = (b->Knot(k) - p.e.a()) / (p.e.b() - p.e.a());
          if (y > 1e-9 && y < 1 - 1e-9) knots.insert(knots.end(), std::size_t(std::min(b->Multiplicity(k), b->Degree())), p.x0 + (p.x1 - p.x0) * p.back_of(y));
        }
      }
    }
    std::sort(knots.begin(), knots.end());
  }
  gp_Pnt rawPoint(double x) const override {
    const Piece& p = piece(x);
    return p.e.curve()->Value(p.par(x));
  }
  double nearest(const gp_Pnt& q) const override {
    double best = 1e300, x = 0;
    for (auto& p : p_) {
      const double u = nearestParameter(p.e.curve(), p.e.a(), p.e.b(), q), d = p.e.curve()->Value(u).Distance(q);
      if (d < best) best = d, x = p.x0 + (p.x1 - p.x0) * p.back_of((u - p.e.a()) / (p.e.b() - p.e.a()));
    }
    return x;
  }

 protected:
  Start raw(double x, const Cross& c, int run) const override {
    const Piece& p = piece(x);
    const double u = p.par(x);
    Local l = p.e.at(u);
    // At a corner where the surface has no normal, the next place along stands in.
    const double mid = 0.5 * (p.e.a() + p.e.b()), r = p.e.b() - p.e.a();
    for (double d = 1e-6; !l.ok && d < 0.1; d *= 10) l = p.e.at(u < mid ? u + d * r : u - d * r);
    require(l.ok, "the surface has no tangent plane along that edge");
    const gp_Pnt q = p.e.curve()->Value(u);
    const gp_Vec w = leaving(l.out, p.back == (run > 0) ? l.t.Reversed() : l.t, l.n, c), d1 = w * c.speed;
    const gp_Vec d2 = l.n * (l.bend(w) * c.speed * c.speed) + d1 * c.slide;
    return {{Num{q.X(), q.Y(), q.Z(), 1}, Num{d1.X(), d1.Y(), d1.Z(), 0}, Num{d2.X(), d2.Y(), d2.Z(), 0}}};
  }

 private:
  struct Piece {
    EdgeOnFace e;
    double len = 0, x0 = 0, x1 = 1;
    bool back = false;     // x runs against the edge
    double m[2] = {1, 1};  // slopes of the way from x to the edge's own parameter
    double along(double y) const {  // 0..1 to 0..1
      if (m[0] == 1 && m[1] == 1) return y;
      const double g = y * y, c = g * y;
      return (c - 2 * g + y) * m[0] + (3 * g - 2 * c) + (c - g) * m[1];
    }
    double par(double x) const {
      const double y = along(std::clamp((x - x0) / (x1 - x0), 0.0, 1.0));
      return back ? e.b() - (e.b() - e.a()) * y : e.a() + (e.b() - e.a()) * y;
    }
    double back_of(double u) const {  // the way back, from the share of the edge's parameters
      if (back) u = 1 - u;
      double a = 0, b = 1;
      if (m[0] == 1 && m[1] == 1) return u;
      for (int i = 0; i < 60; ++i) (along(0.5 * (a + b)) < u ? a : b) = 0.5 * (a + b);
      return 0.5 * (a + b);
    }
  };
  const Piece& piece(double x) const {
    std::size_t i = 0;
    while (i + 1 < p_.size() && x > p_[i].x1) ++i;
    return p_[i];
  }
  std::vector<Piece> p_;
};

}  // namespace

std::unique_ptr<Target> targetOf(const std::vector<EdgeOf>& chain, double tol) {
  require(!chain.empty(), "pick an edge");
  if (chain.size() == 1) {
    const EdgeOf& e = chain[0];
    if (e.face.IsNull()) return std::make_unique<CurveTarget>(e.edge);
    Handle(Geom_BSplineSurface) s;
    try {
      faceNurbs(e.face, s);
      if (const int side = sideOf(s, oneEdge(e.edge), tol); side >= 0) return std::make_unique<SideTarget>(s, side);
    } catch (const Standard_Failure&) {
    }
  }
  for (auto& e : chain) require(!e.face.IsNull(), "a chain can only be made of surface edges");
  return std::make_unique<EdgesTarget>(chain);
}

// ---- rows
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


std::vector<Spline> fitRows(int deg, std::vector<double>& knots, const std::vector<Fit>& rows, double goal) {
  std::vector<Spline> r;
  for (int pass = 0;; ++pass) {
    const Num t = clampedKnots(deg, 0, 1, knots);
    r.clear();
    for (auto& f : rows) r.push_back(interpolate(deg, t, f.f));
    std::vector<double> x{0};
    for (double k : knots)
      if (k > x.back() + 1e-12) x.push_back(k);
    x.push_back(1);
    // Knots go only into the spans that need them.
    std::vector<double> more;
    for (std::size_t i = 0; i + 1 < x.size(); ++i) {
      double e = 0;
      for (std::size_t k = 0; k < rows.size(); ++k) {
        if (rows[k].exact) continue;
        for (int q = 1; q < 6; ++q) {
          const double s = x[i] + (x[i + 1] - x[i]) * q / 6;
          const Num a = r[k].eval(s), b = rows[k].f(s);
          for (std::size_t c = 0; c < 4; ++c) e = std::max(e, std::abs(a[c] - b[c]));
        }
      }
      if (e > goal) more.push_back(0.5 * (x[i] + x[i + 1]));
    }
    if (more.empty() || pass == 8 || knots.size() > 400) return r;
    knots.insert(knots.end(), more.begin(), more.end());
    std::sort(knots.begin(), knots.end());
  }
}

}  // namespace ak::nurbs
