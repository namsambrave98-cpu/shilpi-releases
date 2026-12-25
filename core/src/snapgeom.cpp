#include <akriti/snapgeom.hpp>

#include <akriti/mesh.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <Geom_BSplineCurve.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <cmath>
#include <functional>

namespace ak::snapgeom {

namespace {

Vec3 V(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
Vec3 V(const gp_Vec& p) { return {p.X(), p.Y(), p.Z()}; }

struct C {
  BRepAdaptor_Curve c;
  double a, b;
  explicit C(const TopoDS_Shape& e) : c(TopoDS::Edge(e)), a(c.FirstParameter()), b(c.LastParameter()) {}
  Vec3 at(double t) const { return V(c.Value(t)); }
  Vec3 d1(double t) const {
    gp_Pnt p;
    gp_Vec v;
    c.D1(t, p, v);
    return V(v);
  }
  int samples() const {
    if (c.GetType() == GeomAbs_Line) return 2;
    if (c.GetType() == GeomAbs_BSplineCurve) return std::clamp(c.NbKnots() * 8, 48, 600);
    return 48;
  }
};

template <class F>
auto guarded(F f) -> decltype(f()) {
  try {
    return f();
  } catch (...) {
    return {};
  }
}

// Every root of f on the curve, by sampling for sign changes and bisecting.
std::vector<Vec3> roots(const C& c, const std::function<double(double)>& f) {
  std::vector<Vec3> out;
  int n = c.samples();
  double t0 = c.a, f0 = f(t0);
  for (int i = 1; i <= n; ++i) {
    double t1 = c.a + (c.b - c.a) * i / n, f1 = f(t1);
    double r = std::nan("");
    if (std::abs(f0) < 1e-12) r = t0;
    else if (f0 * f1 < 0) {
      double lo = t0, hi = t1, fl = f0;
      for (int k = 0; k < 60; ++k) {
        double m = 0.5 * (lo + hi), fm = f(m);
        if (fl * fm <= 0) hi = m;
        else lo = m, fl = fm;
      }
      r = 0.5 * (lo + hi);
    } else if (i == n && std::abs(f1) < 1e-12) {
      r = t1;
    }
    if (std::isfinite(r)) {
      Vec3 p = c.at(r);
      bool seen = false;
      for (auto& q : out) seen = seen || (q - p).length() < 1e-7;
      if (!seen) out.push_back(p);
    }
    t0 = t1, f0 = f1;
  }
  return out;
}

double nearestParam(const C& c, const Vec3& p) {
  int n = c.samples();
  double bt = c.a, bd = 1e300;
  for (int i = 0; i <= n; ++i) {
    double t = c.a + (c.b - c.a) * i / n, d = (c.at(t) - p).length();
    if (d < bd) bd = d, bt = t;
  }
  double h = (c.b - c.a) / n, lo = std::max(c.a, bt - h), hi = std::min(c.b, bt + h);
  // Golden-section search on the bracket; the distance has one minimum there.
  const double g = 0.6180339887498949;
  double x1 = hi - g * (hi - lo), x2 = lo + g * (hi - lo);
  double f1 = (c.at(x1) - p).length(), f2 = (c.at(x2) - p).length();
  for (int k = 0; k < 90 && hi - lo > 1e-14 * std::max(1.0, std::abs(hi)); ++k) {
    if (f1 < f2) hi = x2, x2 = x1, f2 = f1, x1 = hi - g * (hi - lo), f1 = (c.at(x1) - p).length();
    else lo = x1, x1 = x2, f1 = f2, x2 = lo + g * (hi - lo), f2 = (c.at(x2) - p).length();
  }
  double t = 0.5 * (lo + hi);
  // Newton steps sharpen it past the square-root limit of comparing distances.
  for (int k = 0; k < 4; ++k) {
    gp_Pnt q;
    gp_Vec d1, d2;
    c.c.D2(t, q, d1, d2);
    Vec3 w = V(q) - p, d = V(d1);
    double f = w.dot(d), df = d.dot(d) + w.dot(V(d2));
    if (df < 1e-24) break;
    double nt = std::clamp(t - f / df, c.a, c.b);
    if ((c.at(nt) - p).length() > w.length() + 1e-9) break;
    t = nt;
  }
  return t;
}

}  // namespace

TopoDS_Shape edgeOf(const TopoDS_Shape& shape, int index) {
  if (auto m = mesh::of(shape)) {
    const auto t = mesh::topologyOf(shape);
    return index >= 1 && index <= int(t->edges.size()) ? mesh::edgeShape(*m, *t, index - 1) : TopoDS_Shape();
  }
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(shape, TopAbs_EDGE, m);
  return index >= 1 && index <= m.Extent() ? m(index) : TopoDS_Shape();
}

std::optional<Vec3> nearest(const TopoDS_Shape& e, const Vec3& p) {
  return guarded([&]() -> std::optional<Vec3> {
    C c(e);
    return c.at(nearestParam(c, p));
  });
}

std::vector<Vec3> perpendicular(const TopoDS_Shape& e, const Vec3& from) {
  return guarded([&]() -> std::vector<Vec3> {
    C c(e);
    if (c.c.GetType() == GeomAbs_Line) {
      Vec3 a = c.at(c.a), d = (c.at(c.b) - a).normalized();
      // The foot on the whole line, as the line may be extended to it.
      return {a + d * (from - a).dot(d)};
    }
    return roots(c, [&](double t) { return (c.at(t) - from).dot(c.d1(t).normalized()); });
  });
}

std::vector<Vec3> tangent(const TopoDS_Shape& e, const Vec3& from, const Plane& pl) {
  return guarded([&]() -> std::vector<Vec3> {
    C c(e);
    if (c.c.GetType() == GeomAbs_Line) return {};
    Vec3 n = pl.normal();
    auto r = roots(c, [&](double t) { return (c.at(t) - from).cross(c.d1(t).normalized()).dot(n); });
    r.erase(std::remove_if(r.begin(), r.end(), [&](const Vec3& p) { return (p - from).length() < 1e-6; }), r.end());
    return r;
  });
}

std::vector<Vec3> quadrants(const TopoDS_Shape& e, const Plane& pl) {
  return guarded([&]() -> std::vector<Vec3> {
    C c(e);
    if (c.c.GetType() == GeomAbs_Line) return {};
    auto r = roots(c, [&](double t) { return c.d1(t).normalized().dot(pl.xAxis); });
    for (auto& p : roots(c, [&](double t) { return c.d1(t).normalized().dot(pl.yAxis); })) r.push_back(p);
    if (c.c.GetType() == GeomAbs_Ellipse) {
      // The ends of a turned ellipse's own axes as well.
      gp_Elips el = c.c.Ellipse();
      for (double t : {0.0, 0.5, 1.0, 1.5}) {
        double u = t * 3.14159265358979323846;
        if (u < c.a - 1e-9) u += 2 * 3.14159265358979323846;
        if (u <= c.b + 1e-9) r.push_back(c.at(u));
      }
    }
    return r;
  });
}

std::vector<Vec3> knots(const TopoDS_Shape& e) {
  return guarded([&]() -> std::vector<Vec3> {
    C c(e);
    std::vector<Vec3> r;
    if (c.c.GetType() == GeomAbs_BSplineCurve) {
      Handle(Geom_BSplineCurve) b = c.c.BSpline();
      for (int i = 1; i <= b->NbKnots(); ++i)
        if (double k = b->Knot(i); k >= c.a - 1e-9 && k <= c.b + 1e-9) r.push_back(c.at(std::clamp(k, c.a, c.b)));
    } else if (c.c.GetType() == GeomAbs_Circle || c.c.GetType() == GeomAbs_Ellipse) {
      for (int i = 0; i <= 4; ++i)
        if (double k = c.a + i * 1.57079632679489662; k <= c.b + 1e-9) r.push_back(c.at(k));
    } else {
      r = {c.at(c.a), c.at(c.b)};
    }
    return r;
  });
}

std::vector<Vec3> tangentsAt(const TopoDS_Shape& shape, const Vec3& p, double tol) {
  std::vector<Vec3> out;
  for (TopExp_Explorer x(shape, TopAbs_EDGE); x.More(); x.Next()) {
    guarded([&]() -> bool {
      const TopoDS_Edge e = TopoDS::Edge(x.Current());
      if (BRep_Tool::Degenerated(e)) return false;
      C k(e);
      // The nearest parameter by sampling, then closer by halving the step.
      double best = k.a, d = (k.at(k.a) - p).length();
      const int n = k.samples() < 48 ? 48 : k.samples();
      for (int i = 1; i <= n; ++i) {
        const double t = k.a + (k.b - k.a) * i / n, q = (k.at(t) - p).length();
        if (q < d) d = q, best = t;
      }
      for (double step = (k.b - k.a) / n / 2; std::abs(step) > 1e-12 * std::max(1.0, std::abs(k.b - k.a)); step /= 2)
        for (const double t : {best - step, best + step}) {
          if (t < k.a || t > k.b) continue;
          if (const double q = (k.at(t) - p).length(); q < d) d = q, best = t;
        }
      if (d > tol) return false;
      const Vec3 v = k.d1(best);
      if (v.length() < 1e-12) return false;
      const Vec3 u = v.normalized();
      for (const Vec3& had : out)
        if (std::abs(had.dot(u)) > 1 - 1e-9) return true;
      out.push_back(u);
      return true;
    });
  }
  return out;
}

std::optional<Vec3> centre(const TopoDS_Shape& e) {
  return guarded([&]() -> std::optional<Vec3> {
    BRepAdaptor_Curve c(TopoDS::Edge(e));
    if (c.GetType() == GeomAbs_Circle) return V(c.Circle().Location());
    if (c.GetType() == GeomAbs_Ellipse) return V(c.Ellipse().Location());
    if (c.GetType() != GeomAbs_BSplineCurve) return std::nullopt;
    // A NURBS arc: three points give the circle, more points confirm it.
    C k(e);
    Vec3 p = k.at(k.a), q = k.at(k.a + (k.b - k.a) / 3), r = k.at(k.a + (k.b - k.a) * 2 / 3);
    Vec3 u = q - p, v = r - p, w = u.cross(v);
    double ww = w.dot(w);
    if (ww < 1e-18) return std::nullopt;
    Vec3 o = p + (w.cross(u) * v.dot(v) + v.cross(w) * u.dot(u)) / (2 * ww);
    double rad = (p - o).length();
    for (int i = 0; i <= 12; ++i)
      if (std::abs((k.at(k.a + (k.b - k.a) * i / 12) - o).length() - rad) > 1e-4 * std::max(1.0, rad)) return std::nullopt;
    return o;
  });
}

std::optional<Vec3> middle(const TopoDS_Shape& e) {
  return guarded([&]() -> std::optional<Vec3> {
    C c(e);
    return c.at(0.5 * (c.a + c.b));
  });
}

std::optional<Vec3> intersection(const TopoDS_Shape& ea, const TopoDS_Shape& eb, const Vec3& guess, double tol) {
  return guarded([&]() -> std::optional<Vec3> {
    C a(ea), b(eb);
    double s = nearestParam(a, guess), t = nearestParam(b, guess);
    for (int k = 0; k < 40; ++k) {
      Vec3 d = a.at(s) - b.at(t), da = a.d1(s), db = b.d1(t);
      // Least squares step towards the closest approach.
      double aa = da.dot(da), bb = db.dot(db), ab = da.dot(db), ad = da.dot(d), bd = db.dot(d);
      double det = aa * bb - ab * ab;
      if (std::abs(det) < 1e-14 * aa * bb || aa < 1e-24 || bb < 1e-24) break;
      double ds = (ab * bd - bb * ad) / det, dt = (aa * bd - ab * ad) / det;
      double ns = std::clamp(s + ds, a.a, a.b), nt = std::clamp(t + dt, b.a, b.b);
      bool still = std::abs(ns - s) + std::abs(nt - t) < 1e-15 * (1 + std::abs(s) + std::abs(t));
      s = ns, t = nt;
      if (still) break;
    }
    Vec3 p = a.at(s), q = b.at(t);
    if ((p - q).length() > tol) return std::nullopt;
    return (p + q) * 0.5;
  });
}

std::optional<Vec3> polylineCentre(const TopoDS_Shape& wire) {
  return guarded([&]() -> std::optional<Vec3> {
    if (wire.ShapeType() != TopAbs_WIRE || !BRep_Tool::IsClosed(wire)) return std::nullopt;
    for (TopExp_Explorer x(wire, TopAbs_EDGE); x.More(); x.Next())
      if (BRepAdaptor_Curve(TopoDS::Edge(x.Current())).GetType() != GeomAbs_Line) return std::nullopt;
    TopTools_IndexedMapOfShape v;
    TopExp::MapShapes(wire, TopAbs_VERTEX, v);
    if (v.Extent() < 3) return std::nullopt;
    Vec3 c;
    for (int i = 1; i <= v.Extent(); ++i) c += V(BRep_Tool::Pnt(TopoDS::Vertex(v(i))));
    return c / v.Extent();
  });
}

}  // namespace ak::snapgeom
