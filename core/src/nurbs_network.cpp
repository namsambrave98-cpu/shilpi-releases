// NetworkSrf: a surface through curves that cross in two directions. See akriti/nurbs.hpp.
//
// A Gordon surface: a skin through the curves of one direction, plus a skin through those of the
// other, less the surface through the crossings, which both skins hold. It holds every curve as
// well as the curves can be given common parameters; where they need none, exactly.
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_through.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <Precision.hxx>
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
};

// Shared parameters for a family: the average of what the curves have.
void share(Family& f) {
  const std::size_t n = f.at[0].size();
  f.common.assign(n, 0.0);
  for (auto& a : f.at)
    for (std::size_t j = 0; j < n; ++j) f.common[j] += (a[j] - a[0]) / (a[n - 1] - a[0]) / double(f.at.size());
  f.common[0] = 0, f.common[n - 1] = 1;
}

// All curves of a family as cubics with the same knots over [0, 1], within tol.
std::vector<Spline> commonKnots(const Family& f, double tol) {
  std::vector<Pace> pace;
  for (auto& a : f.at) pace.emplace_back(f.common, a);
  auto value = [&](std::size_t i, double u) {
    const gp_Pnt p = f.c[i]->Value(std::clamp(pace[i](u), f.c[i]->FirstParameter(), f.c[i]->LastParameter()));
    return Num{p.X(), p.Y(), p.Z()};
  };
  std::vector<double> knots;
  for (std::size_t i = 0; i < f.c.size(); ++i) {
    std::vector<double> own;
    for (int k = 1; k <= f.c[i]->NbKnots(); ++k) {
      const double x = f.c[i]->Knot(k);
      if (x <= f.at[i].front() + 1e-9 || x >= f.at[i].back() - 1e-9) continue;
      const int mult = std::clamp(f.c[i]->Multiplicity(k) + 3 - f.c[i]->Degree(), 1, 3);
      own.insert(own.end(), std::size_t(mult), pace[i].inverse(x));
    }
    knots = mergeKnots(knots, own, 1e-6);
  }
  std::vector<Spline> r;
  for (int pass = 0; pass < 12; ++pass) {
    const Num t = clampedKnots(3, 0, 1, knots);
    r.clear();
    for (std::size_t i = 0; i < f.c.size(); ++i) r.push_back(interpolate(3, t, [&](double u) { return value(i, u); }));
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

// Rows of values at `at` in the second direction, each a spline in the first, as a net.
Net skin(const std::vector<Spline>& rows, const Num& at) {
  const int q = std::min<int>(3, int(at.size()) - 1);
  Net n;
  n.degV = q;
  n.tv = throughKnots(q, at);
  const auto m = toPoints(q, n.tv, at);
  n.u.deg = rows[0].deg, n.u.t = rows[0].t;
  for (std::size_t i = 0; i < rows[0].cp.size(); ++i) {
    Num row;
    for (std::size_t j = 0; j < at.size(); ++j) {
      std::array<double, 4> p{0, 0, 0, 1};
      for (std::size_t k = 0; k < at.size(); ++k)
        for (std::size_t c = 0; c < 3; ++c) p[c] += m[j][k] * rows[k].cp[i][c];
      row.insert(row.end(), p.begin(), p.end());
    }
    n.u.cp.push_back(row);
  }
  return n;
}

void matchKnots(Net& a, Net& b) {
  makeCompatible(a.u, b.u);
  Net x = a.transposed(), y = b.transposed();
  makeCompatible(x.u, y.u);
  a = x.transposed(), b = y.transposed();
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
  // Curves run the same way: the crossings rise along each.
  a.at.assign(na, Num(nb)), b.at.assign(nb, Num(na));
  for (std::size_t i = 0; i < na; ++i)
    for (std::size_t j = 0; j < nb; ++j) a.at[i][j] = x[i][j].a, b.at[j][i] = x[i][j].b;
  for (Family* f : {&a, &b})
    for (std::size_t i = 0; i < f->c.size(); ++i) {
      if (f->at[i].front() > f->at[i].back()) {
        for (double& p : f->at[i]) p = f->c[i]->ReversedParameter(p);
        f->c[i] = Handle(Geom_BSplineCurve)::DownCast(f->c[i]->Reversed());
      }
      for (std::size_t j = 0; j + 1 < f->at[i].size(); ++j)
        if (f->at[i][j + 1] - f->at[i][j] < 1e-9 * (f->c[i]->LastParameter() - f->c[i]->FirstParameter()))
          throw GeometryError("the curves of one direction cross those of the other in different orders");
    }
  share(a), share(b);
  const auto ra = commonKnots(a, 0.05 * tol), rb = commonKnots(b, 0.05 * tol);
  Net s = skin(ra, b.common), t = skin(rb, a.common).transposed();
  // The surface through the crossings.
  std::vector<Spline> rows;
  const int q = std::min<int>(3, int(nb) - 1);
  const Num tq = throughKnots(q, a.common);
  const auto m = toPoints(q, tq, a.common);
  for (std::size_t i = 0; i < na; ++i) {
    Spline r;
    r.deg = q, r.t = tq;
    for (std::size_t j = 0; j < nb; ++j) {
      Num p(3, 0.0);
      for (std::size_t k = 0; k < nb; ++k) {
        const gp_Pnt c = b.c[k]->Value(b.at[k][i]);
        p[0] += m[j][k] * c.X(), p[1] += m[j][k] * c.Y(), p[2] += m[j][k] * c.Z();
      }
      r.cp.push_back(p);
    }
    rows.push_back(r);
  }
  Net c = skin(rows, b.common);
  matchKnots(s, t), matchKnots(s, c), matchKnots(t, c), matchKnots(s, t);
  for (std::size_t i = 0; i < s.u.cp.size(); ++i)
    for (std::size_t k = 0; k < s.u.cp[i].size(); ++k)
      s.u.cp[i][k] = k % 4 == 3 ? 1.0 : s.u.cp[i][k] + t.u.cp[i][k] - c.u.cp[i][k];
  BRepBuilderAPI_MakeFace mk(toSurface(s), Precision::Confusion());
  if (!mk.IsDone()) throw GeometryError("the network surface came out degenerate");
  return mk.Face();
}

}  // namespace ak::nurbs
