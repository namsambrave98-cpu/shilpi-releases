// Knots, control points, weights, degree and seams. See akriti/nurbs.hpp.
#include <TopoDS.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <TopExp_Explorer.hxx>
#include <TopExp.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_core.hpp"
#include "nurbs_joined.hpp"
#include "occt_util.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Precision.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <functional>

namespace ak::nurbs {

using occ::P;
using occ::toVec;

namespace {

void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}

bool wantsU(Dir d) { return d != Dir::V; }
bool wantsV(Dir d) { return d != Dir::U; }

// Run an operation on a curve, or on a surface in the directions asked for. `f` gets the spline
// in that direction and the parameter of the picked point there.
using Op = std::function<void(Spline&, double)>;
TopoDS_Shape apply(const TopoDS_Shape& s, const Vec3* at, Dir dir, bool sameShape, const Op& f) {
  if (isJoined(s)) {
    Joined j(s);  // the piece that was picked, or each
    const std::size_t one = at ? j.nearestPiece(*at) : 0;
    for (std::size_t i = at ? one : 0; i < (at ? one + 1 : j.pieces.size()); ++i) j.set(i, apply(curveShape(j.pieces[i].c), at, dir, sameShape, f));
    return j.shape();
  }
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    const double t = at ? nearestParameter(c, c->FirstParameter(), c->LastParameter(), P(*at)) : 0;
    Spline sp = fromCurve(c);
    f(sp, t);
    return curveShape(toCurve(sp));
  }
  Handle(Geom_BSplineSurface) bs;
  const TopoDS_Face face = faceNurbs(s, bs);
  const gp_Pnt2d uv = at ? nearestParameters(bs, P(*at)) : gp_Pnt2d();
  Net n = fromSurface(bs);
  if (wantsU(dir)) f(n.u, uv.X());
  if (wantsV(dir)) {
    n = n.transposed();
    f(n.u, uv.Y());
    n = n.transposed();
  }
  return withSurface(face, toSurface(n), sameShape);
}

Num lerp(const Num& a, const Num& b, double f) {
  Num r(a.size());
  for (std::size_t i = 0; i < r.size(); ++i) r[i] = a[i] * (1 - f) + b[i] * f;
  return r;
}

// Angle in degrees between the two sides of a spline at a knot (the largest over its rows).
double kinkAt(const Spline& s, double t) {
  const double h = 1e-7 * (s.b() - s.a());
  const Spline d = s.derivative();
  double worst = 0;
  const Num l = d.eval(t - h), r = d.eval(t + h), p = s.eval(t);
  for (std::size_t j = 0; j + 3 < l.size(); j += 4) {
    auto vel = [&](const Num& q) {  // (H' - w' P) / w
      const double w = p[j + 3];
      return gp_Vec((q[j] - q[j + 3] * p[j] / w) / w, (q[j + 1] - q[j + 3] * p[j + 1] / w) / w, (q[j + 2] - q[j + 3] * p[j + 2] / w) / w);
    };
    const gp_Vec a = vel(l), b = vel(r);
    if (a.Magnitude() > 1e-9 && b.Magnitude() > 1e-9) worst = std::max(worst, a.Angle(b) * 57.29577951308232);
  }
  return worst;
}

// The spline without one interior knot: the control points next to it are worked out from both
// sides and averaged, the rest stay.
void takeOutKnot(Spline& s, double at) {
  const auto in = s.interiorKnots();
  require(!in.empty(), "there is no interior knot to remove");
  double x = in[0];
  for (double k : in)
    if (std::abs(k - at) < std::abs(x - at)) x = k;
  Num t = s.t;
  t.erase(std::find(t.begin() + s.deg + 1, t.end(), x));
  // The best fit in the smaller space that keeps both ends: interpolation at its Greville points.
  // Far from the knot nothing changes to begin with, so those control points are kept as they are.
  const Spline old = s;
  Spline r = interpolate(s.deg, t, [&](double u) { return old.eval(u); });
  int last = 0;  // index of the removed knot in the old list
  while (old.t[std::size_t(last)] != x) ++last;
  while (old.t[std::size_t(last + 1)] == x) ++last;
  const int mult = old.multiplicity(x);
  for (int i = 0; i < r.n(); ++i) {
    if (i < last - old.deg - (mult - 1)) r.cp[std::size_t(i)] = old.cp[std::size_t(i)];
    else if (i >= last) r.cp[std::size_t(i)] = old.cp[std::size_t(i + 1)];
  }
  // With the outer ones fixed, choose the rest by least squares against the old curve.
  const int lo = std::max(1, last - old.deg - (mult - 1)), hi = std::min(r.n() - 2, last - 1);
  const int m = hi - lo + 1;
  if (m > 0) {
    const std::size_t K = r.cp[0].size();
    std::vector<Num> A(std::size_t(m), Num(std::size_t(m), 0.0)), B(std::size_t(m), Num(K, 0.0));
    const double ua = r.t[std::size_t(lo)], ub = r.t[std::size_t(hi + r.deg + 1)];
    const int N = 24 * (m + r.deg);
    for (int q = 0; q <= N; ++q) {
      const double u = ua + (ub - ua) * q / N;
      const int k = r.span(u);
      const Num b = r.basis(k, u);
      Num e = old.eval(u);
      for (int j = 0; j <= r.deg; ++j) {
        const int i = k - r.deg + j;
        if (i >= lo && i <= hi) continue;
        for (std::size_t c = 0; c < K; ++c) e[c] -= b[std::size_t(j)] * r.cp[std::size_t(i)][c];
      }
      for (int j = 0; j <= r.deg; ++j) {
        const int i = k - r.deg + j - lo;
        if (i < 0 || i >= m) continue;
        for (std::size_t c = 0; c < K; ++c) B[std::size_t(i)][c] += b[std::size_t(j)] * e[c];
        for (int g = 0; g <= r.deg; ++g) {
          const int h = k - r.deg + g - lo;
          if (h >= 0 && h < m) A[std::size_t(i)][std::size_t(h)] += b[std::size_t(j)] * b[std::size_t(g)];
        }
      }
    }
    for (int i = 0; i < m; ++i)
      for (int j = i + 1; j < m; ++j) {
        const double f = A[std::size_t(j)][std::size_t(i)] / A[std::size_t(i)][std::size_t(i)];
        for (int c = i; c < m; ++c) A[std::size_t(j)][std::size_t(c)] -= f * A[std::size_t(i)][std::size_t(c)];
        for (std::size_t c = 0; c < K; ++c) B[std::size_t(j)][c] -= f * B[std::size_t(i)][c];
      }
    for (int i = m - 1; i >= 0; --i) {
      for (int c = i + 1; c < m; ++c)
        for (std::size_t q = 0; q < K; ++q) B[std::size_t(i)][q] -= A[std::size_t(i)][std::size_t(c)] * B[std::size_t(c)][q];
      for (double& q : B[std::size_t(i)]) q /= A[std::size_t(i)][std::size_t(i)];
      r.cp[std::size_t(lo + i)] = B[std::size_t(i)];
    }
  }
  s = std::move(r);
}

}  // namespace

// ---- knots --------------------------------------------------------------------------------

TopoDS_Shape insertKnot(const TopoDS_Shape& s, const Vec3& at, Dir dir, bool symmetrical) {
  return apply(s, &at, dir, true, [&](Spline& x, double t) {
    const double eps = 1e-9 * (x.b() - x.a());
    if (t <= x.a() + eps || t >= x.b() - eps) throw GeometryError("pick a place inside, not at an end");
    x.insertKnot(t);
    const double other = x.a() + x.b() - t;
    if (symmetrical && std::abs(other - t) > eps) x.insertKnot(other);
  });
}

TopoDS_Shape insertMidKnots(const TopoDS_Shape& s, Dir dir) {
  return apply(s, nullptr, dir, true, [](Spline& x, double) {
    Num at{x.a()};
    for (double k : x.interiorKnots())
      if (k != at.back()) at.push_back(k);
    at.push_back(x.b());
    for (std::size_t i = 0; i + 1 < at.size(); ++i) x.insertKnot(0.5 * (at[i] + at[i + 1]));
  });
}

TopoDS_Shape removeKnot(const TopoDS_Shape& s, const Vec3& nearTo, Dir dir) {
  if (isJoined(s)) {
    // The knots of a polyline are its corners.
    Joined j(s);
    if (std::all_of(j.pieces.begin(), j.pieces.end(), [](auto& p) { return p.line(); })) {
      j.remove(nearestControlPoint(s, nearTo));
      return j.shape();
    }
  }
  return apply(s, &nearTo, dir, false, takeOutKnot);
}

TopoDS_Shape removeMultiKnots(const TopoDS_Shape& s, bool kinks, double maxKink, int& removed) {
  removed = 0;
  return apply(s, nullptr, Dir::Both, false, [&](Spline& x, double) {
    for (bool again = true; again;) {
      again = false;
      const auto in = x.interiorKnots();
      for (std::size_t i = 0; i + 1 < in.size() && !again; ++i) {
        if (in[i] != in[i + 1]) continue;
        if (x.multiplicity(in[i]) >= x.deg && (!kinks || kinkAt(x, in[i]) > maxKink) && kinkAt(x, in[i]) > 1e-3) continue;
        takeOutKnot(x, in[i]);
        ++removed;
        again = true;
      }
    }
  });
}

TopoDS_Shape makeUniform(const TopoDS_Shape& s, Dir dir) {
  if (isCurveShape(s) && !isJoined(s)) {
    // Closed smooth curves keep going round.
    auto c = curveNurbs(s);
    if (c->IsPeriodic()) {
      const int n = c->NbPoles();
      TColStd_Array1OfReal k(1, n + 1);
      TColStd_Array1OfInteger m(1, n + 1);
      for (int i = 1; i <= n + 1; ++i)
        k(i) = c->FirstParameter() + (c->LastParameter() - c->FirstParameter()) * (i - 1) / n, m(i) = 1;
      TColgp_Array1OfPnt p(1, n);
      TColStd_Array1OfReal w(1, n);
      for (int i = 1; i <= n; ++i) p(i) = c->Pole(i), w(i) = c->Weight(i);
      return curveShape(new Geom_BSplineCurve(p, w, k, m, c->Degree(), true));
    }
  }
  return apply(s, nullptr, dir, false, [](Spline& x, double) {
    const int spans = x.n() - x.deg;
    std::vector<double> in;
    for (int i = 1; i < spans; ++i) in.push_back(x.a() + (x.b() - x.a()) * i / spans);
    x.t = clampedKnots(x.deg, x.a(), x.b(), in);
  });
}

// ---- control points -----------------------------------------------------------------------

TopoDS_Shape insertControlPoint(const TopoDS_Shape& s, const Vec3& at, Dir dir) {
  return apply(s, &at, dir, false, [&](Spline& x, double t) {
    const double eps = 1e-6 * (x.b() - x.a());
    t = std::clamp(t, x.a() + eps, x.b() - eps);
    // A new knot at the picked place makes room for one more control point; it goes on the
    // control polygon, where its share of the curve is centred.
    Spline r = x;
    r.t.insert(r.t.begin() + x.span(t) + 1, t);
    r.cp.insert(r.cp.begin(), x.cp[0]);
    int j = 1;
    for (int i = 1; i + 1 < r.n(); ++i)
      if (std::abs(r.greville(i) - t) < std::abs(r.greville(j) - t)) j = i;
    const double g0 = x.greville(j - 1), g1 = x.greville(j);
    const double f = g1 > g0 ? std::clamp((r.greville(j) - g0) / (g1 - g0), 0.1, 0.9) : 0.5;
    r.cp = x.cp;
    r.cp.insert(r.cp.begin() + j, lerp(x.cp[std::size_t(j - 1)], x.cp[std::size_t(j)], f));
    x = std::move(r);
  });
}

namespace {
// Take control point i out. One interior knot goes with it, or one degree when there are none.
void dropControlPoint(Spline& x, int i) {
  require(x.n() > 2, "two control points have to stay");
  if (x.n() == x.deg + 1) {
    x.t = clampedKnots(x.deg - 1, x.a(), x.b(), {});   // before the point goes: where the curve ends is counted by its points
    x.cp.erase(x.cp.begin() + i);
    --x.deg;
    return;
  }
  const double g = x.greville(i);
  int k = x.deg + 1;
  for (int j = x.deg + 1; j < x.n(); ++j)
    if (std::abs(x.t[std::size_t(j)] - g) < std::abs(x.t[std::size_t(k)] - g)) k = j;
  x.t.erase(x.t.begin() + k);
  x.cp.erase(x.cp.begin() + i);
}
}  // namespace

TopoDS_Shape removeControlPoint(const TopoDS_Shape& s, const Vec3& nearTo, Dir dir) {
  const int k = nearestControlPoint(s, nearTo);
  if (isJoined(s)) {
    Joined j(s);
    j.remove(k);
    return j.shape();
  }
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    if (c->IsPeriodic()) {
      // Round a closed smooth curve: the point goes and the knots even out.
      const int n = c->NbPoles() - 1;
      require(n > c->Degree(), "the curve has too few control points to lose one");
      TColgp_Array1OfPnt p(1, n);
      TColStd_Array1OfReal w(1, n), kn(1, n + 1);
      TColStd_Array1OfInteger m(1, n + 1);
      for (int i = 1, j = 1; i <= n + 1; ++i)
        if (i != k + 1) p(j) = c->Pole(i), w(j) = c->Weight(i), ++j;
      for (int i = 1; i <= n + 1; ++i)
        kn(i) = c->FirstParameter() + (c->LastParameter() - c->FirstParameter()) * (i - 1) / n, m(i) = 1;
      return curveShape(new Geom_BSplineCurve(p, w, kn, m, c->Degree(), true));
    }
    Spline x = fromCurve(c);
    dropControlPoint(x, k);
    return curveShape(toCurve(x));
  }
  require(dir != Dir::Both, "choose the u or the v row to take out");
  Handle(Geom_BSplineSurface) bs;
  const TopoDS_Face face = faceNurbs(s, bs);
  Net n = fromSurface(bs);
  const int nv = bs->NbVPoles();
  if (dir == Dir::U) {
    dropControlPoint(n.u, k / nv);
  } else {
    n = n.transposed();
    dropControlPoint(n.u, k % nv);
    n = n.transposed();
  }
  return withSurface(face, toSurface(n), false);
}

Points controlPoints(const TopoDS_Shape& s) {
  Points r;
  if (isJoined(s)) {
    const Joined j(s);
    for (auto& p : j.pieces)
      for (int i = p.c.get() == j.pieces.front().c.get() ? 1 : 2; i <= p.c->NbPoles(); ++i) r.at.push_back(toVec(p.c->Pole(i))), r.weight.push_back(p.c->Weight(i));
    if (j.closed) r.at.pop_back(), r.weight.pop_back();
    r.closedU = j.closed;
    return r;
  }
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    for (int i = 1; i <= c->NbPoles(); ++i) r.at.push_back(toVec(c->Pole(i))), r.weight.push_back(c->Weight(i));
    r.closedU = c->IsPeriodic();
    return r;
  }
  Handle(Geom_BSplineSurface) b;
  faceNurbs(s, b);
  r.uCount = b->NbUPoles(), r.vCount = b->NbVPoles();
  r.closedU = b->IsUPeriodic(), r.closedV = b->IsVPeriodic();
  for (int i = 1; i <= r.uCount; ++i)
    for (int j = 1; j <= r.vCount; ++j) r.at.push_back(toVec(b->Pole(i, j))), r.weight.push_back(b->Weight(i, j));
  return r;
}

int nearestControlPoint(const TopoDS_Shape& s, const Vec3& p) {
  const Points c = controlPoints(s);
  int best = 0;
  for (std::size_t i = 1; i < c.at.size(); ++i)
    if ((c.at[i] - p).length() < (c.at[std::size_t(best)] - p).length()) best = int(i);
  return best;
}

TopoDS_Shape setControlPoints(const TopoDS_Shape& s, const std::vector<int>& which, const std::vector<Vec3>& to) {
  require(which.size() == to.size(), "one place for each control point");
  if (isJoined(s)) {
    Joined j(s);
    for (std::size_t k = 0; k < which.size(); ++k) {
      require(which[k] >= 0 && which[k] < j.count(), "no such control point");
      j.at(which[k], [&](std::size_t i, int pole) { j.pieces[i].c->SetPole(pole + 1, P(to[k])), j.pieces[i].changed = true; });
    }
    return j.shape();
  }
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    for (std::size_t k = 0; k < which.size(); ++k) {
      require(which[k] >= 0 && which[k] < c->NbPoles(), "no such control point");
      c->SetPole(which[k] + 1, P(to[k]));
    }
    return curveShape(c);
  }
  Handle(Geom_BSplineSurface) b;
  const TopoDS_Face f = faceNurbs(s, b);
  const int nv = b->NbVPoles();
  // The side of a closed surface, and a pole, are several control points in one place: they go
  // together, so the surface stays closed.
  const bool closedU = !b->IsUPeriodic() && b->IsUClosed(), closedV = !b->IsVPeriodic() && b->IsVClosed();
  const Handle(Geom_BSplineSurface) was = Handle(Geom_BSplineSurface)::DownCast(b->Copy());
  for (std::size_t k = 0; k < which.size(); ++k) {
    const int i = which[k] / nv + 1, j = which[k] % nv + 1;
    require(which[k] >= 0 && i <= b->NbUPoles(), "no such control point");
    const gp_Pnt from = was->Pole(i, j);
    auto put = [&](int a, int c) {
      if (was->Pole(a, c).Distance(from) < Precision::Confusion()) b->SetPole(a, c, P(to[k]));
    };
    b->SetPole(i, j, P(to[k]));
    if (closedU && (i == 1 || i == b->NbUPoles())) put(1, j), put(b->NbUPoles(), j);
    if (closedV && (j == 1 || j == nv)) put(i, 1), put(i, nv);
    auto pole = [&](bool alongU, int fixed) {
      const int n = alongU ? b->NbUPoles() : nv;
      for (int q = 1; q <= n; ++q)
        if (!(alongU ? was->Pole(q, fixed) : was->Pole(fixed, q)).IsEqual(from, Precision::Confusion())) return;
      for (int q = 1; q <= n; ++q) alongU ? put(q, fixed) : put(fixed, q);
    };
    if (j == 1 || j == nv) pole(true, j);
    if (i == 1 || i == b->NbUPoles()) pole(false, i);
  }
  return withSurface(f, b, false);
}

TopoDS_Shape setWeights(const TopoDS_Shape& s, const std::vector<int>& which, double w) {
  require(w > 0 && std::isfinite(w), "a weight must be more than zero");
  if (isJoined(s)) {
    Joined j(s);
    bool any = false;
    for (int k : which) {
      require(k >= 0 && k < j.count(), "no such control point");
      j.at(k, [&](std::size_t i, int pole) {
        if (!j.pieces[i].line()) j.pieces[i].c->SetWeight(pole + 1, w), j.pieces[i].changed = any = true;
      });
    }
    require(any, "the corners of straight lines have no weight");
    return j.shape();
  }
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    for (int k : which) {
      require(k >= 0 && k < c->NbPoles(), "no such control point");
      c->SetWeight(k + 1, w);
    }
    return curveShape(c);
  }
  Handle(Geom_BSplineSurface) b;
  const TopoDS_Face f = faceNurbs(s, b);
  const int nv = b->NbVPoles();
  for (int k : which) {
    require(k >= 0 && k < nv * b->NbUPoles(), "no such control point");
    b->SetWeight(k / nv + 1, k % nv + 1, w);
  }
  return withSurface(f, b, false);
}

TopoDS_Shape moveUVN(const TopoDS_Shape& s, const std::vector<int>& which, double du, double dv, double dn) {
  const Points c = controlPoints(s);
  std::vector<Vec3> to;
  if (isCurveShape(s)) {
    auto b = curveNurbs(s);
    for (int k : which) {
      require(k >= 0 && k < int(c.at.size()), "no such control point");
      gp_Pnt q;
      gp_Vec d1, d2;
      b->D2(nearestParameter(b, b->FirstParameter(), b->LastParameter(), P(c.at[std::size_t(k)])), q, d1, d2);
      require(d1.Magnitude() > 1e-12, "the curve has no direction there");
      const gp_Vec t = d1.Normalized();
      gp_Vec n = d2 - t * d2.Dot(t);
      if (n.Magnitude() > 1e-9 * d2.Magnitude() && n.Magnitude() > 1e-12) n.Normalize();
      else n = std::abs(t.Z()) < 0.9 ? gp_Vec(0, 0, 1).Crossed(t).Normalized() : gp_Vec(1, 0, 0).Crossed(t).Normalized();
      to.push_back(c.at[std::size_t(k)] + toVec(t * du + t.Crossed(n) * dv + n * dn));
    }
    return setControlPoints(s, which, to);
  }
  Handle(Geom_BSplineSurface) b;
  const TopoDS_Face f = faceNurbs(s, b);
  for (int k : which) {
    require(k >= 0 && k < int(c.at.size()), "no such control point");
    const gp_Pnt2d uv = nearestParameters(b, P(c.at[std::size_t(k)]));
    GeomLProp_SLProps p(b, uv.X(), uv.Y(), 1, 1e-9);
    require(p.IsNormalDefined(), "the surface has no normal there");
    gp_Vec n(p.Normal());
    if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
    to.push_back(c.at[std::size_t(k)] + toVec(p.D1U().Normalized() * du + p.D1V().Normalized() * dv + n * dn));
  }
  return setControlPoints(s, which, to);
}

// A polyline (straight pieces only): its corners move towards their neighbours, the ends stay.
static TopoDS_Shape smoothPolyline(const TopoDS_Shape& s, double f, int steps, bool x, bool y, bool z) {
  if (TopExp_Explorer(s, TopAbs_FACE).More()) return {};
  Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape, wires;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    if (BRepAdaptor_Curve(TopoDS::Edge(e.Current())).GetType() != GeomAbs_Line) return {};
    edges->Append(e.Current());
  }
  if (edges->Length() < 2) return {};
  ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-4, Standard_False, wires);
  if (wires->Length() != 1) return {};
  const TopoDS_Wire w = TopoDS::Wire(wires->Value(1));
  std::vector<gp_Pnt> p;
  BRepTools_WireExplorer at(w);
  TopoDS_Vertex last;
  for (; at.More(); at.Next()) {
    p.push_back(BRep_Tool::Pnt(at.CurrentVertex()));
    last = TopExp::LastVertex(at.Current(), Standard_True);
  }
  const bool closed = BRep_Tool::IsClosed(w);
  if (!closed) p.push_back(BRep_Tool::Pnt(last));
  const int n = int(p.size());
  for (int q = 0; q < steps; ++q) {
    const auto was = p;
    for (int i = closed ? 0 : 1; i < (closed ? n : n - 1); ++i) {
      const gp_XYZ m = (was[std::size_t((i + n - 1) % n)].XYZ() + was[std::size_t((i + 1) % n)].XYZ()) * 0.5;
      gp_XYZ now = was[std::size_t(i)].XYZ();
      if (x) now.SetX(now.X() + (m.X() - now.X()) * f);
      if (y) now.SetY(now.Y() + (m.Y() - now.Y()) * f);
      if (z) now.SetZ(now.Z() + (m.Z() - now.Z()) * f);
      p[std::size_t(i)] = gp_Pnt(now);
    }
  }
  BRepBuilderAPI_MakePolygon poly;
  for (auto& v : p) poly.Add(v);
  if (closed) poly.Close();
  return poly.Wire();
}

TopoDS_Shape smooth(const TopoDS_Shape& s, double f, int steps, bool x, bool y, bool z) {
  if (TopoDS_Shape poly = smoothPolyline(s, f, steps, x, y, z); !poly.IsNull()) return poly;
  Points c = controlPoints(s);
  auto mix = [&](const Vec3& p, const Vec3& m) {
    return Vec3{x ? p.x + (m.x - p.x) * f : p.x, y ? p.y + (m.y - p.y) * f : p.y, z ? p.z + (m.z - p.z) * f : p.z};
  };
  const bool curve = c.uCount == 0;
  const int nu = curve ? int(c.at.size()) : c.uCount, nv = curve ? 1 : c.vCount;
  for (int q = 0; q < steps; ++q) {
    const auto p = c.at;
    auto at = [&](int i, int j) { return p[std::size_t(((i + nu) % nu) * nv + (j + nv) % nv)]; };
    for (int i = 0; i < nu; ++i)
      for (int j = 0; j < nv; ++j) {
        const bool edgeU = !c.closedU && (i == 0 || i == nu - 1), edgeV = curve || (!c.closedV && (j == 0 || j == nv - 1));
        if (edgeU || (!curve && edgeV)) continue;
        Vec3 m = (at(i - 1, j) + at(i + 1, j)) * 0.5;
        if (!curve) m = (m + (at(i, j - 1) + at(i, j + 1)) * 0.5) * 0.5;
        c.at[std::size_t(i * nv + j)] = mix(at(i, j), m);
      }
  }
  std::vector<int> all;
  for (std::size_t i = 0; i < c.at.size(); ++i) all.push_back(int(i));
  return setControlPoints(s, all, c.at);
}

// ---- edit points --------------------------------------------------------------------------

namespace {
// Parameters of the edit points, one per control point.
Num editParameters(const Handle(Geom_BSplineCurve)& c) {
  Num r;
  if (!c->IsPeriodic()) {
    const Spline s = fromCurve(c);
    for (int i = 0; i < s.n(); ++i) r.push_back(std::clamp(s.greville(i), s.a(), s.b()));
    return r;
  }
  // Where each control point has most say.
  const int n = c->NbPoles();
  const double a = c->FirstParameter(), T = c->Period();
  Handle(Geom_BSplineCurve) p = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
  for (int i = 1; i <= n; ++i) p->SetPole(i, gp_Pnt(0, 0, 0)), p->SetWeight(i, 1);
  for (int i = 1; i <= n; ++i) {
    p->SetPole(i, gp_Pnt(1, 0, 0));
    double sx = 0, sy = 0;
    const int N = 40 * n;
    for (int q = 0; q < N; ++q) {
      const double t = double(q) / N, w = p->Value(a + T * t).X();
      sx += w * std::cos(2 * 3.14159265358979323846 * t), sy += w * std::sin(2 * 3.14159265358979323846 * t);
    }
    double t = std::atan2(sy, sx) / (2 * 3.14159265358979323846);
    if (t < -1e-12) t += 1;
    r.push_back(a + T * std::max(0.0, t));
    p->SetPole(i, gp_Pnt(0, 0, 0));
  }
  return r;
}
}  // namespace

std::vector<Vec3> editPoints(const TopoDS_Shape& s) {
  if (isJoined(s)) {
    const Joined j(s);
    std::vector<Vec3> r;
    for (auto& p : j.pieces) {
      const auto e = editPoints(curveShape(p.c));
      r.insert(r.end(), e.begin() + (r.empty() ? 0 : 1), e.end());
    }
    if (j.closed) r.pop_back();
    return r;
  }
  auto c = curveNurbs(s);
  std::vector<Vec3> r;
  for (double t : editParameters(c)) r.push_back(toVec(c->Value(t)));
  return r;
}

TopoDS_Shape moveEditPoint(const TopoDS_Shape& s, int which, const Vec3& to) {
  if (isJoined(s)) {
    Joined j(s);
    require(which >= 0 && which < j.count(), "no such edit point");
    j.at(which, [&](std::size_t i, int k) { j.set(i, moveEditPoint(curveShape(j.pieces[i].c), k, to)); });
    return j.shape();
  }
  auto c = curveNurbs(s);
  const Num ts = editParameters(c);
  const int n = int(ts.size());
  require(which >= 0 && which < n, "no such edit point");
  // Move every control point by the amount that takes this edit point to its place and leaves the
  // others where they are: with R the share of each control point at each edit point, R d = e.
  std::vector<Num> A(std::size_t(n), Num(std::size_t(n + 1), 0.0));
  Handle(Geom_BSplineCurve) p = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
  for (int j = 1; j <= n; ++j) p->SetPole(j, gp_Pnt(0, 0, 0));
  for (int j = 1; j <= n; ++j) {
    p->SetPole(j, gp_Pnt(1, 0, 0));
    for (int i = 0; i < n; ++i) A[std::size_t(i)][std::size_t(j - 1)] = p->Value(ts[std::size_t(i)]).X();
    p->SetPole(j, gp_Pnt(0, 0, 0));
  }
  A[std::size_t(which)][std::size_t(n)] = 1;
  for (int i = 0; i < n; ++i) {
    int b = i;
    for (int r = i + 1; r < n; ++r)
      if (std::abs(A[std::size_t(r)][std::size_t(i)]) > std::abs(A[std::size_t(b)][std::size_t(i)])) b = r;
    std::swap(A[std::size_t(i)], A[std::size_t(b)]);
    require(std::abs(A[std::size_t(i)][std::size_t(i)]) > 1e-12, "this curve's edit points cannot be moved one by one");
    for (int r = 0; r < n; ++r) {
      if (r == i) continue;
      const double m = A[std::size_t(r)][std::size_t(i)] / A[std::size_t(i)][std::size_t(i)];
      if (m != 0)
        for (int q = i; q <= n; ++q) A[std::size_t(r)][std::size_t(q)] -= m * A[std::size_t(i)][std::size_t(q)];
    }
  }
  const gp_Vec move(c->Value(ts[std::size_t(which)]), P(to));
  for (int j = 0; j < n; ++j) c->SetPole(j + 1, c->Pole(j + 1).Translated(move * (A[std::size_t(j)][std::size_t(n)] / A[std::size_t(j)][std::size_t(j)])));
  return curveShape(c);
}

// ---- structure ----------------------------------------------------------------------------

TopoDS_Shape changeDegree(const TopoDS_Shape& s, int du, int dv, bool deformable) {
  require(du >= 1 && du <= 11 && dv >= 1 && dv <= 11, "use a degree from 1 to 11");
  if (isJoined(s)) {
    Joined j(s);
    for (std::size_t i = 0; i < j.pieces.size(); ++i)
      if (j.pieces[i].c->Degree() != du || deformable) j.set(i, changeDegree(curveShape(j.pieces[i].c), du, dv, deformable));
    return j.shape();
  }
  auto to = [&](Spline& x, int d) {
    if (d == x.deg && !deformable) return;
    if (d >= x.deg && !deformable) {
      x.raiseDegreeTo(d);
      return;
    }
    Num in;
    for (double k : x.interiorKnots())
      if (in.empty() || in.back() != k) in.push_back(k);
    const Spline old = x;
    x = interpolate(d, clampedKnots(d, x.a(), x.b(), in), [&](double t) { return old.eval(t); });
  };
  if (isCurveShape(s)) {
    Spline x = fromCurve(curveNurbs(s));
    to(x, du);
    return curveShape(toCurve(x));
  }
  Handle(Geom_BSplineSurface) bs;
  const TopoDS_Face f = faceNurbs(s, bs);
  Net n = fromSurface(bs);
  const bool same = !deformable && du >= n.u.deg && dv >= n.degV;
  to(n.u, du);
  n = n.transposed();
  to(n.u, dv);
  n = n.transposed();
  return withSurface(f, toSurface(n), same);
}

namespace {
// Closed rows of control points (the last equal to the first) with even knots that wrap round.
// `rows` are Euclidean control points and weights, first index around.
struct Ring {
  int deg;
  double a, b;
  std::vector<std::vector<gp_Pnt>> p;
  std::vector<std::vector<double>> w;
};
TColStd_Array1OfReal evenKnots(double a, double b, int n) {
  TColStd_Array1OfReal k(1, n + 1);
  for (int i = 1; i <= n + 1; ++i) k(i) = i == n + 1 ? b : a + (b - a) * (i - 1) / n;
  return k;
}
// The angle the curve turns by at a place where it runs through a full knot.
double cornerAt(const Handle(Geom_BSplineCurve)& c, double before, double after) {
  gp_Pnt p;
  gp_Vec a, b;
  c->LocalD1(before, std::max(1, c->LastUKnotIndex() - 1), c->LastUKnotIndex(), p, a);
  c->LocalD1(after, c->FirstUKnotIndex(), c->FirstUKnotIndex() + 1, p, b);
  return a.Magnitude() < 1e-12 || b.Magnitude() < 1e-12 ? 3.14159265358979 : a.Angle(b);
}
constexpr double kNoCorner = 1e-5;  // radians

// A closed curve that already runs on smoothly, as a periodic one of the same shape; null when it
// has a corner. Circles and ellipses keep the repeated knots they need.
Handle(Geom_BSplineCurve) periodicAsIs(const Handle(Geom_BSplineCurve)& c) {
  if (cornerAt(c, c->LastParameter(), c->FirstParameter()) > kNoCorner) return nullptr;
  Handle(Geom_BSplineCurve) r = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
  r->SetPeriodic();
  for (int k = 1; k < r->NbKnots(); ++k)
    while (r->Multiplicity(k) > 1 && r->RemoveKnot(k, r->Multiplicity(k) - 1, 1e-9)) {}
  for (int k = 1; k < r->NbKnots(); ++k)
    if (r->Multiplicity(k) >= r->Degree() && !r->IsRational()) return nullptr;
  return r;
}
Handle(Geom_BSplineSurface) periodicAsIs(const Handle(Geom_BSplineSurface)& s, bool u) {
  double u0, u1, v0, v1;
  s->Bounds(u0, u1, v0, v1);
  for (int i = 0; i <= 8; ++i) {
    gp_Pnt p;
    gp_Vec a, b, x;
    const double t = i / 8.0;
    if (u) s->D1(u0, v0 + (v1 - v0) * t, p, a, x), s->D1(u1, v0 + (v1 - v0) * t, p, b, x);
    else s->D1(u0 + (u1 - u0) * t, v0, p, x, a), s->D1(u0 + (u1 - u0) * t, v1, p, x, b);
    if (a.Magnitude() > 1e-9 && b.Magnitude() > 1e-9 && a.Angle(b) > kNoCorner) return nullptr;
  }
  Handle(Geom_BSplineSurface) r = Handle(Geom_BSplineSurface)::DownCast(s->Copy());
  if (u) r->SetUPeriodic();
  else r->SetVPeriodic();
  const int n = u ? r->NbUKnots() : r->NbVKnots(), d = u ? r->UDegree() : r->VDegree();
  auto mult = [&](int k) { return u ? r->UMultiplicity(k) : r->VMultiplicity(k); };
  for (int k = 1; k < n; ++k)
    while (mult(k) > 1 && (u ? r->RemoveUKnot(k, mult(k) - 1, 1e-9) : r->RemoveVKnot(k, mult(k) - 1, 1e-9))) {}
  for (int k = 1; k < n; ++k)
    if (mult(k) >= d && !(u ? r->IsURational() : r->IsVRational())) return nullptr;
  return r;
}

}  // namespace

TopoDS_Shape makePeriodic(const TopoDS_Shape& s, bool refit) {
  auto tol = [](const gp_Pnt& p) { return 1e-6 * std::max(1.0, p.XYZ().Modulus()); };
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    if (c->IsPeriodic()) return s;
    require(c->StartPoint().Distance(c->EndPoint()) < tol(c->StartPoint()), "the curve must be closed");
    if (auto same = periodicAsIs(c); !same.IsNull()) return curveShape(same);
    const int n = c->NbPoles() - 1;
    if (refit) {
      const int m = std::max(8, 2 * n);
      Handle(TColgp_HArray1OfPnt) q = new TColgp_HArray1OfPnt(1, m);
      for (int i = 0; i < m; ++i) q->SetValue(i + 1, c->Value(c->FirstParameter() + (c->LastParameter() - c->FirstParameter()) * i / m));
      GeomAPI_Interpolate it(q, Standard_True, 1e-9);
      it.Perform();
      require(it.IsDone(), "could not make the curve periodic");
      return curveShape(it.Curve());
    }
    const int d = std::min(c->Degree(), n - 1);
    require(n >= 3 && d >= 2, "a smooth closed curve needs degree 2 or more and at least three control points; ChangeDegree first");
    TColStd_Array1OfReal k = evenKnots(c->FirstParameter(), c->LastParameter(), n);
    TColStd_Array1OfInteger m(1, n + 1);
    m.Init(1);
    // Which control point comes first only shifts where the curve starts: keep that near the old start.
    Handle(Geom_BSplineCurve) best;
    for (int shift = 0; shift < n; ++shift) {
      TColgp_Array1OfPnt p(1, n);
      TColStd_Array1OfReal w(1, n);
      for (int i = 0; i < n; ++i) p(i + 1) = c->Pole((i + shift) % n + 1), w(i + 1) = c->Weight((i + shift) % n + 1);
      Handle(Geom_BSplineCurve) r = new Geom_BSplineCurve(p, w, k, m, d, true);
      if (best.IsNull() || r->StartPoint().Distance(c->StartPoint()) < best->StartPoint().Distance(c->StartPoint())) best = r;
    }
    return curveShape(best);
  }
  Handle(Geom_BSplineSurface) b;
  const TopoDS_Face f = faceNurbs(s, b);
  require(untrimmed(f), "this works on untrimmed surfaces; Untrim it first");
  bool any = false;
  for (int dir = 0; dir < 2; ++dir) {
    if (dir == 0 ? (b->IsUPeriodic() || !b->IsUClosed()) : (b->IsVPeriodic() || !b->IsVClosed())) continue;
    const int nu = b->NbUPoles(), nv = b->NbVPoles(), n = (dir == 0 ? nu : nv) - 1;
    const int d = std::min(dir == 0 ? b->UDegree() : b->VDegree(), n - 1);
    // A pole is a closed side of no size: that direction is not a way round.
    double size = 0;
    for (int i = 1; i <= n; ++i)
      for (int j = 1; j <= (dir == 0 ? nv : nu); ++j)
        size = std::max(size, (dir == 0 ? b->Pole(1, j) : b->Pole(j, 1)).Distance(dir == 0 ? b->Pole(i, j) : b->Pole(j, i)));
    if (size < 1e-6) continue;
    if (auto same = periodicAsIs(b, dir == 0); !same.IsNull()) {
      b = same, any = true;
      continue;
    }
    require(n >= 3 && d >= 2, "a smooth closed surface needs degree 2 or more and at least three rows of control points; ChangeDegree first");
    double u0, u1, v0, v1;
    b->Bounds(u0, u1, v0, v1);
    TColStd_Array1OfReal ku(1, dir == 0 ? n + 1 : b->NbUKnots()), kv(1, dir == 1 ? n + 1 : b->NbVKnots());
    TColStd_Array1OfInteger mu(1, ku.Length()), mv(1, kv.Length());
    if (dir == 0) ku = evenKnots(u0, u1, n), mu.Init(1), b->VKnots(kv), b->VMultiplicities(mv);
    else kv = evenKnots(v0, v1, n), mv.Init(1), b->UKnots(ku), b->UMultiplicities(mu);
    Handle(Geom_BSplineSurface) best;
    double bestGap = 1e300;
    for (int shift = 0; shift < n; ++shift) {
      const int NU = dir == 0 ? n : nu, NV = dir == 1 ? n : nv;
      TColgp_Array2OfPnt p(1, NU, 1, NV);
      TColStd_Array2OfReal w(1, NU, 1, NV);
      for (int i = 1; i <= NU; ++i)
        for (int j = 1; j <= NV; ++j) {
          const int a = dir == 0 ? (i - 1 + shift) % n + 1 : i, c = dir == 1 ? (j - 1 + shift) % n + 1 : j;
          p(i, j) = b->Pole(a, c), w(i, j) = b->Weight(a, c);
        }
      Handle(Geom_BSplineSurface) r = new Geom_BSplineSurface(p, w, ku, kv, mu, mv, dir == 0 ? d : b->UDegree(), dir == 1 ? d : b->VDegree(),
                                                              dir == 0 || b->IsUPeriodic(), dir == 1 || b->IsVPeriodic());
      double g = 0;
      for (int q = 0; q <= 4; ++q)
        g += dir == 0 ? r->Value(u0, v0 + (v1 - v0) * q / 4).Distance(b->Value(u0, v0 + (v1 - v0) * q / 4))
                      : r->Value(u0 + (u1 - u0) * q / 4, v0).Distance(b->Value(u0 + (u1 - u0) * q / 4, v0));
      if (g < bestGap) bestGap = g, best = r;
    }
    b = best;
    any = true;
  }
  require(any, "this surface is not closed in either direction, or it is smooth all the way round already");
  TopoDS_Face r = BRepBuilderAPI_MakeFace(b, Precision::Confusion()).Face();
  if (f.Orientation() == TopAbs_REVERSED) r.Reverse();
  return r;
}

TopoDS_Shape makeNonPeriodic(const TopoDS_Shape& s) {
  return apply(s, nullptr, Dir::U, true, [](Spline&, double) {});  // opening is part of taking the spline
}

namespace {
void turnStart(Spline& x, double t) {
  const double a = x.a(), b = x.b(), eps = 1e-9 * (b - a);
  if (t <= a + eps || t >= b - eps) return;
  while (x.multiplicity(t) < x.deg) x.insertKnot(t);
  for (double k : x.t)
    if (std::abs(k - t) <= 1e-12 * (b - a)) t = k;
  // The run from t to the end, then the run from the start to t.
  const int first = int(std::find(x.t.begin(), x.t.end(), t) - x.t.begin());  // first of deg equal knots
  Spline r;
  r.deg = x.deg;
  std::vector<double> in;
  for (double k : x.interiorKnots())
    if (k > t) in.push_back(k);
  in.insert(in.end(), std::size_t(x.deg), b);
  for (double k : x.interiorKnots())
    if (k < t) in.push_back(k + (b - a));
  r.t = clampedKnots(x.deg, t, t + (b - a), in);
  const int c = first - 1;  // the control point at t
  for (int i = c; i < x.n(); ++i) r.cp.push_back(x.cp[std::size_t(i)]);
  for (int i = 1; i <= c; ++i) r.cp.push_back(x.cp[std::size_t(i)]);
  // Where the old start was smooth, its repeated knots are not needed.
  for (int k = 0; k < x.deg - 1 && r.n() > r.deg + 1; ++k) {
    Spline q = r;
    takeOutKnot(q, b);
    double g = 0;
    for (int i = 0; i <= 200; ++i) {
      const double u = r.a() + (r.b() - r.a()) * i / 200;
      const Num p = r.eval(u), h = q.eval(u);
      for (std::size_t j = 0; j < p.size(); ++j) g = std::max(g, std::abs(p[j] - h[j]));
    }
    if (g > 1e-9) break;
    r = q;
  }
  x = r;
}
}  // namespace

TopoDS_Shape redirect(const TopoDS_Shape& s, bool reverseU, bool reverseV, bool swapUV) {
  Handle(Geom_BSplineSurface) b;
  const TopoDS_Face f = faceNurbs(s, b);
  require(untrimmed(f), "the direction can be changed on untrimmed surfaces; Untrim it first");
  b = Handle(Geom_BSplineSurface)::DownCast(b->Copy());
  if (reverseU) b->UReverse();
  if (reverseV) b->VReverse();
  if (swapUV) b->ExchangeUV();
  TopoDS_Face r = BRepBuilderAPI_MakeFace(b, Precision::Confusion()).Face();
  if (f.Orientation() == TopAbs_REVERSED) r.Reverse();
  return r;
}

TopoDS_Shape moveSeam(const TopoDS_Shape& s, const Vec3& to, Dir dir) {
  if (isJoined(s)) {
    const Chain k(s);
    require(k.closed(1e-5), "the curve must be closed");
    const double at = k.nearest(to);
    if (at < 1e-9 || at > k.end() - 1e-9) return s;
    Chain r = k.part(at, k.end());
    r.append(k.part(0, at));
    return r.shape();
  }
  if (isCurveShape(s)) {
    auto c = curveNurbs(s);
    require(c->StartPoint().Distance(c->EndPoint()) < 1e-6 * std::max(1.0, c->StartPoint().XYZ().Modulus()), "the curve must be closed");
    const double t = nearestParameter(c, c->FirstParameter(), c->LastParameter(), P(to));
    if (c->IsPeriodic()) {
      c->SetOrigin(t, 1e-9 * c->Period());
      return curveShape(c);
    }
    Spline x = fromCurve(c);
    turnStart(x, t);
    return curveShape(toCurve(x));
  }
  Handle(Geom_BSplineSurface) b;
  const TopoDS_Face f = faceNurbs(s, b);
  require(untrimmed(f), "the seam can be moved on untrimmed surfaces; Untrim it first");
  const gp_Pnt2d uv = nearestParameters(b, P(to));
  bool any = false;
  if (wantsU(dir) && b->IsUClosed()) {
    any = true;
    if (b->IsUPeriodic()) {
      // OpenCASCADE moves the origin of a closed smooth direction to a knot.
      b->InsertUKnot(uv.X(), 1, 1e-9 * b->UPeriod(), Standard_False);
      int k = 1;
      for (int i = 1; i <= b->NbUKnots(); ++i)
        if (std::abs(b->UKnot(i) - uv.X()) < std::abs(b->UKnot(k) - uv.X())) k = i;
      if (k > 1 && k < b->NbUKnots()) b->SetUOrigin(k);
    } else {
      Net n = fromSurface(b);
      turnStart(n.u, uv.X());
      b = toSurface(n);
    }
  }
  if (wantsV(dir) && b->IsVClosed()) {
    any = true;
    if (b->IsVPeriodic()) {
      b->InsertVKnot(uv.Y(), 1, 1e-9 * b->VPeriod(), Standard_False);
      int k = 1;
      for (int i = 1; i <= b->NbVKnots(); ++i)
        if (std::abs(b->VKnot(i) - uv.Y()) < std::abs(b->VKnot(k) - uv.Y())) k = i;
      if (k > 1 && k < b->NbVKnots()) b->SetVOrigin(k);
    } else {
      Net n = fromSurface(b).transposed();
      turnStart(n.u, uv.Y());
      b = toSurface(n.transposed());
    }
  }
  require(any, "the surface is not closed in that direction");
  TopoDS_Face r = BRepBuilderAPI_MakeFace(b, Precision::Confusion()).Face();
  if (f.Orientation() == TopAbs_REVERSED) r.Reverse();
  return r;
}

}  // namespace ak::nurbs
