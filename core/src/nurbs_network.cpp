// NetworkSrf: a surface through curves that cross in two directions. See akriti/nurbs.hpp.
//
// A Gordon surface: a skin through the curves of one direction, plus a skin through those of the
// other, less the surface through the crossings, which both skins hold. It holds every curve as
// well as the curves can be given common parameters; where they need none, exactly.
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_target.hpp"
#include "nurbs_through.hpp"

#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace ak::nurbs {

namespace {

// Where two curves come nearest: from a grid of samples, then Newton steps.
struct Crossing {
  double a = 0, b = 0, gap = 1e300;
};
Crossing nearest(const Handle(Geom_BSplineCurve)& x, const Handle(Geom_BSplineCurve)& y) {
  const double a0 = x->FirstParameter(), a1 = x->LastParameter(), b0 = y->FirstParameter(), b1 = y->LastParameter();
  const int N = 40 + 4 * x->NbKnots(), M = 40 + 4 * y->NbKnots();
  std::vector<gp_Pnt> q;
  for (int j = 0; j <= M; ++j) q.push_back(y->Value(b0 + (b1 - b0) * j / M));
  Crossing best;
  std::vector<Crossing> starts;
  for (int i = 0; i <= N; ++i) {
    const double a = a0 + (a1 - a0) * i / N;
    const gp_Pnt p = x->Value(a);
    Crossing c;
    for (int j = 0; j <= M; ++j)
      if (const double d = p.Distance(q[std::size_t(j)]); d < c.gap) c = {a, b0 + (b1 - b0) * j / M, d};
    starts.push_back(c);
  }
  std::sort(starts.begin(), starts.end(), [](const Crossing& p, const Crossing& r) { return p.gap < r.gap; });
  starts.resize(std::min<std::size_t>(starts.size(), 6));
  for (Crossing c : starts) {
    for (int k = 0; k < 30; ++k) {
      gp_Pnt p, r;
      gp_Vec d1, d2, e1, e2;
      x->D2(c.a, p, d1, d2), y->D2(c.b, r, e1, e2);
      const gp_Vec w(r, p);
      // Gauss-Newton is enough where curves cross; the second derivatives help where they pass by.
      const double f = w.Dot(d1), g = -w.Dot(e1), A = d1.Dot(d1) + w.Dot(d2), B = -d1.Dot(e1), D = e1.Dot(e1) - w.Dot(e2);
      double det = A * D - B * B, A1 = A, D1 = D;
      if (det < 1e-12 * d1.Dot(d1) * e1.Dot(e1)) A1 = d1.Dot(d1), D1 = e1.Dot(e1), det = A1 * D1 - B * B;
      if (std::abs(det) < 1e-300) break;
      const double na = std::clamp(c.a - (D1 * f - B * g) / det, a0, a1), nb = std::clamp(c.b - (A1 * g - B * f) / det, b0, b1);
      const bool still = std::abs(na - c.a) <= 1e-15 * (a1 - a0) && std::abs(nb - c.b) <= 1e-15 * (b1 - b0);
      c.a = na, c.b = nb;
      if (still) break;
    }
    c.gap = x->Value(c.a).Distance(y->Value(c.b));
    if (c.gap < best.gap) best = c;
  }
  return best;
}

struct Family {
  std::vector<Handle(Geom_BSplineCurve)> c;
  std::vector<Num> at;  // own parameters where each curve meets the curves of the other family
  Num common;           // the shared ones
  std::vector<Lengths> len;  // when not empty, `at` counts by length: some curve does not run evenly
  bool closed = false;  // its curves are; the first crossing then counts again at the end
  bool smooth = false;  // and they run on smoothly there
};

// Shared parameters for a family: the average of what the curves have.
void share(Family& f) {
  const std::size_t n = f.at[0].size();
  f.common.assign(n, 0.0);
  for (auto& a : f.at)
    for (std::size_t j = 0; j < n; ++j) f.common[j] += (a[j] - a[0]) / (a[n - 1] - a[0]) / double(f.at.size());
  f.common[0] = 0, f.common[n - 1] = 1;
}

// How a curve carries on over a place: 3 for a corner, 2 where the curvature jumps, else 1. Its
// parameters may jump there without that; `even` says whether they do.
int breakBetween(const Handle(Geom_BSplineCurve)& c, double before, double after, bool& even) {
  gp_Pnt p;
  gp_Vec a, b, a2, b2;
  c->D2(before, p, a, a2), c->D2(after, p, b, b2);
  const double la = a.Magnitude(), lb = b.Magnitude();
  if ((a - b).Magnitude() > 1e-5 * (la + lb) || (a2 - b2).Magnitude() > 1e-4 * (a2.Magnitude() + b2.Magnitude()) + 1e-9 * la) even = false;
  if (la < 1e-12 || lb < 1e-12 || a.Angle(b) > 1e-4) return 3;
  const gp_Vec ka = a.Crossed(a2) / (la * la * la), kb = b.Crossed(b2) / (lb * lb * lb);
  return (ka - kb).Magnitude() > 1e-4 * (ka.Magnitude() + kb.Magnitude()) ? 2 : 1;
}
int breakAt(const Handle(Geom_BSplineCurve)& c, int k, bool& even) {
  if (c->Degree() - c->Multiplicity(k) >= 2) return 1;
  const double x = c->Knot(k), e = 1e-9 * (c->LastParameter() - c->FirstParameter());
  return breakBetween(c, x - e, x + e, even);
}
// Curves whose parameters jump, like circles made of arcs, are taken by length instead.
void even(Family& f) {
  bool ok = true;
  f.smooth = f.closed;
  for (auto& c : f.c) {
    for (int k = 2; k < c->NbKnots(); ++k) breakAt(c, k, ok);
    if (f.closed) f.smooth &= breakBetween(c, c->LastParameter(), c->FirstParameter(), ok) < 3;
  }
  if (ok) return;
  for (std::size_t i = 0; i < f.c.size(); ++i) {
    f.len.emplace_back(f.c[i]);
    for (double& p : f.at[i]) p = f.len[i].share(p);
  }
}

// The two ends of a closed direction brought to the same first and second derivative. They differ
// by no more than the curves were allowed to when they got their common knots.
void closeUp(Spline& s) {
  Spline r = s;
  r.reverse();
  auto ends = [](const Spline& x) {
    const Spline d = x.derivative(), e = d.derivative();
    return Start{{x.cp.front(), d.cp.front(), e.cp.front()}};
  };
  if (s.n() < 7) return;
  Start a = ends(s), b = ends(r);
  for (std::size_t c = 0; c < a.h[0].size(); ++c) {
    const double p = 0.5 * (a.h[0][c] + b.h[0][c]), d = 0.5 * (a.h[1][c] - b.h[1][c]), e = 0.5 * (a.h[2][c] + b.h[2][c]);
    a.h[0][c] = b.h[0][c] = p, a.h[1][c] = d, b.h[1][c] = -d, a.h[2][c] = b.h[2][c] = e;
  }
  Num q[3], w[3];
  startRows(s.deg, s.t, a, q[0], q[1], q[2]), startRows(r.deg, r.t, b, w[0], w[1], w[2]);
  for (std::size_t i = 0; i < 3; ++i) s.cp[i] = q[i], s.cp[s.cp.size() - 1 - i] = w[i];
}

// All curves of a family as cubics with the same knots over [0, 1], within tol.
std::vector<Spline> commonKnots(const Family& f, double tol) {
  std::vector<Pace> pace;
  for (auto& a : f.at) pace.emplace_back(f.common, a, f.smooth);
  auto value = [&](std::size_t i, double u) {
    const double q = f.len.empty() ? pace[i](u) : f.len[i].at(pace[i](u));
    const gp_Pnt p = f.c[i]->Value(std::clamp(q, f.c[i]->FirstParameter(), f.c[i]->LastParameter()));
    return Num{p.X(), p.Y(), p.Z()};
  };
  std::vector<double> knots;
  for (std::size_t i = 0; i < f.c.size(); ++i) {
    std::vector<double> own;
    for (int k = 1; k <= f.c[i]->NbKnots(); ++k) {
      const double x = f.len.empty() ? f.c[i]->Knot(k) : f.len[i].share(f.c[i]->Knot(k));
      if (x <= f.at[i].front() + 1e-9 || x >= f.at[i].back() - 1e-9) continue;
      bool jumps = true;
      int mult = breakAt(f.c[i], k, jumps);
      if (!f.len.empty() && mult == 1) continue;  // nothing happens there by length
      own.insert(own.end(), std::size_t(mult), pace[i].inverse(x));
    }
    knots = mergeKnots(knots, own, 1e-6);
  }
  std::vector<Spline> r;
  for (int pass = 0; pass < 12; ++pass) {
    const Num t = clampedKnots(3, 0, 1, knots);
    r.clear();
    for (std::size_t i = 0; i < f.c.size(); ++i) {
      r.push_back(interpolate(3, t, [&](double u) { return value(i, u); }));
      if (f.smooth) closeUp(r.back());
    }
    std::vector<double> x{0};
    for (double k : knots)
      if (k > x.back() + 1e-12) x.push_back(k);
    x.push_back(1);
    std::vector<double> more;
    for (std::size_t s = 0; s + 1 < x.size(); ++s) {
      double e = 0;
      for (std::size_t i = 0; i < r.size(); ++i)
        for (int q = 1; q < 8; ++q) {
          const double u = x[s] + (x[s + 1] - x[s]) * q / 8;
          const Num a = r[i].eval(u), b = value(i, u);
          e = std::max(e, std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]));
        }
      if (e > tol) more.push_back(0.5 * (x[s] + x[s + 1]));
    }
    if (more.empty() || knots.size() > 400) break;
    knots.insert(knots.end(), more.begin(), more.end());
    std::sort(knots.begin(), knots.end());
  }
  return r;
}

// Rows of values at places in the second direction, each a spline in the first, as a net.
Net skin(const std::vector<Spline>& rows, const Through& way) {
  Net n;
  n.degV = way.deg;
  n.tv = way.t;
  n.u.deg = rows[0].deg, n.u.t = rows[0].t;
  for (std::size_t i = 0; i < rows[0].cp.size(); ++i) {
    Num row;
    for (auto& m : way.m) {
      std::array<double, 4> p{0, 0, 0, 1};
      for (std::size_t k = 0; k < m.size(); ++k)
        for (std::size_t c = 0; c < 3; ++c) p[c] += m[k] * rows[k].cp[i][c];
      row.insert(row.end(), p.begin(), p.end());
    }
    n.u.cp.push_back(row);
  }
  return n;
}

bool isClosed(const Handle(Geom_BSplineCurve)& c) { return c->StartPoint().Distance(c->EndPoint()) < 1e-7; }

void matchKnots(Net& a, Net& b) {
  makeCompatible(a.u, b.u);
  Net x = a.transposed(), y = b.transposed();
  makeCompatible(x.u, y.u);
  a = x.transposed(), b = y.transposed();
}

void turn(Family& f, std::size_t i) {
  for (double& p : f.at[i]) p = f.c[i]->ReversedParameter(p);
  f.c[i] = Handle(Geom_BSplineCurve)::DownCast(f.c[i]->Reversed());
}
// Closed curves of a family: the crossings in order along the first, and the others round the same way.
void sameWay(Family& f) {
  const std::size_t n = f.at[0].size();
  auto share = [&](std::size_t i, std::size_t j) { return (f.at[i][j] - f.c[i]->FirstParameter()) / (f.c[i]->LastParameter() - f.c[i]->FirstParameter()); };
  for (std::size_t i = 1; i < f.c.size(); ++i) {
    double same = 0, back = 0;  // how the crossings go round; with few of them, how the curves do
    for (std::size_t j = 1; j + 1 < n; ++j) same += std::abs(share(i, j) - share(0, j)), back += std::abs(1 - share(i, j) - share(0, j));
    if (std::abs(same - back) < 0.05 * double(n)) {
      same = back = 0;
      const gp_Vec off(f.c[0]->StartPoint(), f.c[i]->StartPoint());
      for (double t : {0.2, 0.4, 0.6, 0.8}) {
        auto at = [&](std::size_t k, double x) { return f.c[k]->Value(f.c[k]->FirstParameter() + (f.c[k]->LastParameter() - f.c[k]->FirstParameter()) * x); };
        same += at(0, t).Translated(off).Distance(at(i, t)), back += at(0, t).Translated(off).Distance(at(i, 1 - t));
      }
    }
    if (back < same) {
      turn(f, i);
      std::swap(f.at[i].front(), f.at[i].back());
    }
  }
}

}  // namespace

TopoDS_Shape networkSurface(const std::vector<TopoDS_Shape>& first, const std::vector<TopoDS_Shape>& second, double tol) {
  Family a, b;
  for (auto& s : first) a.c.push_back(wholeCurve(s));
  for (auto& s : second) b.c.push_back(wholeCurve(s));
  const std::size_t na = a.c.size(), nb = b.c.size();
  if (na < 2 || nb < 2) throw GeometryError("a network needs at least two curves in each direction");
  double size = 0;
  for (auto& c : a.c) size = std::max(size, c->StartPoint().Distance(c->EndPoint()));
  std::vector<std::vector<Crossing>> x(na, std::vector<Crossing>(nb));
  for (std::size_t i = 0; i < na; ++i)
    for (std::size_t j = 0; j < nb; ++j) {
      x[i][j] = nearest(a.c[i], b.c[j]);
      if (x[i][j].gap > std::max(10 * tol, 1e-3 * size)) throw GeometryError("every curve of one direction must cross every curve of the other");
    }
  // Along a closed curve the order of the others is the order it meets them in.
  if (isClosed(a.c[0]) || isClosed(b.c[0])) {
    std::vector<std::size_t> p(na), q(nb);
    std::iota(p.begin(), p.end(), 0), std::iota(q.begin(), q.end(), 0);
    if (isClosed(a.c[0])) std::sort(q.begin(), q.end(), [&](std::size_t i, std::size_t j) { return x[0][i].a < x[0][j].a; });
    if (isClosed(b.c[0])) std::sort(p.begin(), p.end(), [&](std::size_t i, std::size_t j) { return x[i][0].b < x[j][0].b; });
    const auto was = x;
    const Family fa = a, fb = b;
    for (std::size_t i = 0; i < na; ++i) {
      a.c[i] = fa.c[p[i]];
      for (std::size_t j = 0; j < nb; ++j) b.c[j] = fb.c[q[j]], x[i][j] = was[p[i]][q[j]];
    }
  }
  // Closed curves start on the first curve that crosses them.
  a.closed = std::all_of(a.c.begin(), a.c.end(), isClosed), b.closed = std::all_of(b.c.begin(), b.c.end(), isClosed);
  const bool closed[2] = {a.closed, b.closed};
  for (int way = 0; way < 2; ++way) {
    if (!closed[way]) continue;
    Family& f = way == 0 ? a : b;
    for (std::size_t i = 0; i < f.c.size(); ++i) {
      const gp_Pnt p = f.c[i]->Value(way == 0 ? x[i][0].a : x[0][i].b);
      // One that starts there already is not moved: a crossing found a hair off a corner at the start
      // would otherwise cut a sliver off the surface (it did on a Mac).
      const TopoDS_Shape there = p.Distance(f.c[i]->StartPoint()) <= tol ? curveShape(f.c[i]) : moveSeam(curveShape(f.c[i]), {p.X(), p.Y(), p.Z()});
      f.c[i] = curveNurbs(makeNonPeriodic(there));
    }
  }
  if (a.closed || b.closed)
    for (std::size_t i = 0; i < na; ++i)
      for (std::size_t j = 0; j < nb; ++j) x[i][j] = nearest(a.c[i], b.c[j]);
  // Curves run the same way: the crossings rise along each.
  a.at.assign(na, Num(nb)), b.at.assign(nb, Num(na));
  for (std::size_t i = 0; i < na; ++i)
    for (std::size_t j = 0; j < nb; ++j) a.at[i][j] = x[i][j].a, b.at[j][i] = x[i][j].b;
  for (Family* f : {&a, &b}) {
    if (f->closed) {
      for (std::size_t i = 0; i < f->c.size(); ++i) {
        f->at[i][0] = f->c[i]->FirstParameter();
        f->at[i].push_back(f->c[i]->LastParameter());
      }
      sameWay(*f);
    }
    for (std::size_t i = 0; i < f->c.size(); ++i) {
      if (f->at[i].front() > f->at[i].back()) turn(*f, i);
      for (std::size_t j = 0; j + 1 < f->at[i].size(); ++j)
        if (f->at[i][j + 1] - f->at[i][j] < 1e-9 * (f->c[i]->LastParameter() - f->c[i]->FirstParameter()))
          throw GeometryError("the curves of one direction cross those of the other in different orders");
    }
  }
  // A closed direction ends with its first curve again.
  if (a.closed) b.c.push_back(b.c[0]), b.at.push_back(b.at[0]);
  if (b.closed) a.c.push_back(a.c[0]), a.at.push_back(a.at[0]);
  even(a), even(b);
  share(a), share(b);
  const auto ra = commonKnots(a, 0.2 * tol), rb = commonKnots(b, 0.2 * tol);
  const Through alongA(a.common, a.smooth), alongB(b.common, b.smooth);
  Net s = skin(ra, alongB), t = skin(rb, alongA).transposed();
  // The surface through the crossings.
  std::vector<Spline> rows;
  for (std::size_t i = 0; i < a.c.size(); ++i) {
    Spline r;
    r.deg = alongA.deg, r.t = alongA.t;
    for (auto& m : alongA.m) {
      Num p(3, 0.0);
      for (std::size_t k = 0; k < m.size(); ++k) {
        const gp_Pnt c = b.c[k]->Value(b.len.empty() ? b.at[k][i] : b.len[k].at(b.at[k][i]));
        p[0] += m[k] * c.X(), p[1] += m[k] * c.Y(), p[2] += m[k] * c.Z();
      }
      r.cp.push_back(p);
    }
    rows.push_back(r);
  }
  Net c = skin(rows, alongB);
  matchKnots(s, t), matchKnots(s, c), matchKnots(t, c), matchKnots(s, t);
  for (std::size_t i = 0; i < s.u.cp.size(); ++i)
    for (std::size_t k = 0; k < s.u.cp[i].size(); ++k)
      s.u.cp[i][k] = k % 4 == 3 ? 1.0 : s.u.cp[i][k] + t.u.cp[i][k] - c.u.cp[i][k];
  if (a.smooth) closeUp(s.u);
  if (b.smooth) {
    Net v = s.transposed();
    closeUp(v.u);
    s = v.transposed();
  }
  return creasedSurface(s, tol);
}

}  // namespace ak::nurbs
