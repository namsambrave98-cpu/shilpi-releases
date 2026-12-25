// Loft: a surface over curves in order. See akriti/nurbs.hpp.
//
// The curves get the same degree and knots, and each row of control points across them becomes a
// spline of its own. The styles differ in how that spline is spaced (Normal, Tight, Uniform), in
// whether the rows are passed through or only pulled towards (Loose), or run straight (Straight).
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_skin.hpp"
#include "nurbs_target.hpp"
#include "nurbs_through.hpp"

#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <BRep_Tool.hxx>

#include <gp_Ax1.hxx>

#include <algorithm>
#include <optional>

namespace ak::nurbs {

namespace {
void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}
}  // namespace

bool isClosedCurve(const Handle(Geom_BSplineCurve)& c) { return c->StartPoint().Distance(c->EndPoint()) < 1e-6; }

void lineUp(std::vector<Handle(Geom_BSplineCurve)>& curves) {
  if (curves.empty()) return;
  const bool closed = isClosedCurve(curves[0]);
  for (auto& c : curves) require(isClosedCurve(c) == closed, "use only open curves or only closed curves, not both");
  constexpr int N = 96;
  // Places round a curve by length, about their own middle.
  auto shape = [](const Handle(Geom_BSplineCurve)& c) {
    const Lengths l(c);
    std::vector<gp_XYZ> p;
    gp_XYZ mid(0, 0, 0);
    for (int i = 0; i < N; ++i) {
      p.push_back(c->Value(l.at(double(i) / N)).XYZ()), mid += p.back() / N;
    }
    for (auto& q : p) q -= mid;
    return p;
  };
  for (std::size_t k = 1; k < curves.size(); ++k) {
    auto& a = curves[k - 1];
    auto& b = curves[k];
    if (!closed) {
      const double same = a->StartPoint().Distance(b->StartPoint()) + a->EndPoint().Distance(b->EndPoint());
      const double crossed = a->StartPoint().Distance(b->EndPoint()) + a->EndPoint().Distance(b->StartPoint());
      if (crossed < same - 1e-9) b->Reverse();
      continue;
    }
    const auto x = shape(a);
    auto turn = [&](bool back, double& at) {  // the best start, and how far the two are apart from there
      Handle(Geom_BSplineCurve) c = Handle(Geom_BSplineCurve)::DownCast(b->Copy());
      if (back) c->Reverse();
      const auto y = shape(c);
      std::vector<double> e(N, 0.0);
      int s = 0;
      for (int k = 0; k < N; ++k) {
        for (int i = 0; i < N; ++i) e[std::size_t(k)] += (x[std::size_t(i)] - y[std::size_t((i + k) % N)]).SquareModulus();
        // Where it starts already, unless another place is plainly better.
        if (k && e[std::size_t(k)] < (s ? e[std::size_t(s)] : 0.98 * e[0] - 1e-12)) s = k;
      }
      at = s;
      if (s) {  // between the samples
        const double l = e[std::size_t(s - 1)], m = e[std::size_t(s)], r = e[std::size_t((s + 1) % N)], d = l - 2 * m + r;
        if (d > 1e-12) at += std::clamp(0.5 * (l - r) / d, -0.5, 0.5);
      }
      return s ? e[std::size_t(s)] : 0.98 * e[0] - 1e-12;
    };
    double on = 0, back = 0;
    if (const double e = turn(false, on); turn(true, back) < 0.98 * e - 1e-12) b->Reverse(), on = back;
    if (on == 0) continue;
    // A circle is turned instead: it stays the same circle, with its own knots.
    const auto y = shape(b);
    const double radius = y[0].Modulus();
    gp_XYZ n(0, 0, 0);
    for (int i = 0; i < N; ++i) n += y[std::size_t(i)].Crossed(y[std::size_t((i + 1) % N)]);
    if (n.Modulus() > 1e-12 && std::all_of(y.begin(), y.end(), [&](const gp_XYZ& q) { return std::abs(q.Modulus() - radius) < 1e-7 * radius && std::abs(q.Dot(n)) < 1e-7 * radius * n.Modulus(); })) {
      b->Rotate(gp_Ax1(gp_Pnt(b->StartPoint().XYZ() - y[0]), gp_Dir(n)), 2 * std::acos(-1.0) * on / N);
      continue;
    }
    const double u = Lengths(b).at(on / N);
    // A corner close by is the better place to start.
    const double reach = 1.6 * (b->LastParameter() - b->FirstParameter()) / N;
    std::optional<double> corner;
    for (int i = 2; i < b->NbKnots(); ++i)
      if (b->Multiplicity(i) >= b->Degree() && std::abs(b->Knot(i) - u) < reach && (!corner || std::abs(b->Knot(i) - u) < std::abs(*corner - u))) corner = b->Knot(i);
    const gp_Pnt p = b->Value(corner.value_or(u));
    b = curveNurbs(moveSeam(curveShape(b), {p.X(), p.Y(), p.Z()}));
  }
}

std::vector<Spline> compatible(const std::vector<Handle(Geom_BSplineCurve)>& curves) {
  std::vector<Spline> r;
  Num all{0, 1};
  for (auto& c : curves) {
    r.push_back(fromCurve(c)), r.back().setDomain(0, 1);
    // Knots a hair apart (a start moved half way round a circle) are the same knot.
    for (double& k : r.back().t) {
      const auto near = std::find_if(all.begin(), all.end(), [&](double x) { return std::abs(x - k) < 1e-7; });
      if (near != all.end()) k = *near;
      else all.push_back(k);
    }
  }
  for (int pass = 0; pass < 2; ++pass)
    for (std::size_t i = 1; i < r.size(); ++i) makeCompatible(r[0], r[i]);
  return r;
}

TopoDS_Shape loftSurface(const std::vector<TopoDS_Shape>& sections, const LoftOptions& o, double tol) {
  require(sections.size() >= 2, "a loft needs at least two curves");
  require(!o.closed || sections.size() >= 3, "a closed loft needs at least three curves");
  // A point may stand first or last: the surface runs to it.
  std::vector<Handle(Geom_BSplineCurve)> curves;
  std::optional<gp_Pnt> tip[2];
  for (std::size_t i = 0; i < sections.size(); ++i) {
    if (TopExp_Explorer(sections[i], TopAbs_EDGE).More()) {
      curves.push_back(wholeCurve(sections[i]));
      continue;
    }
    TopExp_Explorer v(sections[i], TopAbs_VERTEX);
    require(v.More() && (i == 0 || i + 1 == sections.size()) && !o.closed, "a point can only be the first or the last thing in an open loft");
    tip[i ? 1 : 0] = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
  }
  require(!curves.empty(), "a loft needs a curve");
  if (!o.asDrawn) lineUp(curves);
  for (auto& c : curves) require(isClosedCurve(c) == isClosedCurve(curves[0]), "use only open curves or only closed curves, not both");
  require(o.flip >= 0 && o.flip <= int(curves.size()), "there is no curve with that number");
  if (o.flip) curves[std::size_t(o.flip - 1)]->Reverse();
  std::vector<Spline> s = compatible(curves);
  for (int e = 0; e < 2; ++e)
    if (tip[e]) {
      Spline p = s[0];
      for (auto& q : p.cp) q = {tip[e]->X() * q[3], tip[e]->Y() * q[3], tip[e]->Z() * q[3], q[3]};
      s.insert(e ? s.end() : s.begin(), p);
    }
  const std::size_t n = s[0].cp.size(), k = s.size();

  // How far apart the curves are, for the spacing.
  Num at{0};
  for (std::size_t i = 0; i < (o.closed ? k : k - 1); ++i) {
    double d = 0;
    for (std::size_t c = 0; c < n; ++c) d += place(s[i].cp[c]).Distance(place(s[(i + 1) % k].cp[c])) / double(n);
    require(d > 1e-9, "two of the curves lie in the same place");
    at.push_back(at.back() + (o.style == LoftStyle::Uniform ? 1 : o.style == LoftStyle::Tight ? std::sqrt(d) : d));
  }
  for (double& x : at) x /= at.back();
  at.back() = 1;

  // What each curve adds to each control point across.
  int deg = 1;
  Num t;
  std::vector<Num> m;
  if (o.style == LoftStyle::Straight) {
    t = clampedKnots(1, 0, 1, std::vector<double>(at.begin() + 1, at.end() - 1));
    for (std::size_t i = 0; i < at.size(); ++i) m.push_back(Num(k, 0.0)), m.back()[i % k] = 1;
  } else if (o.style == LoftStyle::Loose && !o.closed) {
    deg = std::min<int>(3, int(k) - 1);
    std::vector<double> in;
    for (int i = 1; i < int(k) - deg; ++i) in.push_back(double(i) / (int(k) - deg));
    t = clampedKnots(deg, 0, 1, in);
    for (std::size_t i = 0; i < k; ++i) m.push_back(Num(k, 0.0)), m.back()[i] = 1;
  } else if (o.style == LoftStyle::Loose) {
    deg = 3;
    std::vector<double> in;
    for (std::size_t i = 1; i < k; ++i) in.push_back(double(i) / double(k));
    t = clampedKnots(3, 0, 1, in);
    // An even cubic with the curves as its control points, all the way round, written with these knots.
    const Spline r = interpolate(3, t, [&](double u) {
      const double x = u * double(k);
      const std::size_t i = std::min(std::size_t(x), k - 1);
      const double f = x - double(i), g = 1 - f;
      Num v(k, 0.0);
      v[(i + k - 1) % k] += g * g * g / 6;
      v[i] += (3 * f * f * f - 6 * f * f + 4) / 6;
      v[(i + 1) % k] += (3 * g * g * g - 6 * g * g + 4) / 6;
      v[(i + 2) % k] += f * f * f / 6;
      return v;
    });
    m = r.cp;
  } else {
    const Through th(at, o.closed);
    deg = th.deg, t = th.t, m = th.m;
  }
  Net net;
  net.u.deg = s[0].deg, net.u.t = s[0].t;
  net.degV = deg, net.tv = t;
  for (std::size_t c = 0; c < n; ++c) {
    Num row;
    for (auto& w : m)
      for (std::size_t x = 0; x < 4; ++x) {
        double v = 0;
        for (std::size_t i = 0; i < w.size(); ++i) v += w[i] * s[i % k].cp[c][x];
        row.push_back(v);
      }
    net.u.cp.push_back(std::move(row));
  }
  return creasedSurface(net, tol);
}

}  // namespace ak::nurbs
