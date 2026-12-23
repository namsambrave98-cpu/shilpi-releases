// A curve object as an ordered run of pieces.
#include "curve_chain.hpp"

#include <akriti/geometry.hpp>

#include "nurbs_core.hpp"
#include "occt_util.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomAPI_ExtremaCurveCurve.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomLib.hxx>
#include <Geom_Circle.hxx>
#include <Geom_BoundedCurve.hxx>
#include <Geom_Line.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>

namespace ak {

using occ::P;
using occ::toVec;

namespace {

Handle(Geom_Curve) basis(Handle(Geom_Curve) c) {
  while (auto t = Handle(Geom_TrimmedCurve)::DownCast(c)) c = t->BasisCurve();
  return c;
}

Chain::Seg segOf(const TopoDS_Edge& e) {
  double a, b;
  TopLoc_Location loc;
  Handle(Geom_Curve) c = BRep_Tool::Curve(e, loc, a, b);
  if (c.IsNull()) throw GeometryError("that curve has no shape of its own");
  if (!loc.IsIdentity()) c = Handle(Geom_Curve)::DownCast(c->Transformed(loc.Transformation()));
  Chain::Seg s{basis(c), a, b};
  if (e.Orientation() == TopAbs_REVERSED) std::swap(s.a, s.b);
  return s;
}

double segLength(const Chain::Seg& s, double f0, double f1) {
  GeomAdaptor_Curve c(s.c, std::min(s.a, s.b), std::max(s.a, s.b));
  double u0 = s.at(f0), u1 = s.at(f1);
  if (std::abs(u0 - u1) < 1e-15) return 0;
  return GCPnts_AbscissaPoint::Length(c, std::min(u0, u1), std::max(u0, u1), 1e-9);
}

}  // namespace

Chain::Chain(const TopoDS_Shape& s) {
  if (s.IsNull()) throw GeometryError("there is no curve");
  std::vector<TopoDS_Edge> edges;
  for (TopExp_Explorer w(s, TopAbs_WIRE); w.More(); w.Next()) {
    for (BRepTools_WireExplorer e(TopoDS::Wire(w.Current())); e.More(); e.Next())
      if (!BRep_Tool::Degenerated(e.Current())) edges.push_back(e.Current());
    break;
  }
  int all = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++all;
  if (int(edges.size()) != all) {  // no wire, or one the explorer could not walk
    edges.clear();
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next())
      if (!BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) edges.push_back(TopoDS::Edge(e.Current()));
  }
  if (edges.empty()) throw GeometryError("there is no curve");
  for (auto& e : edges) segs.push_back(segOf(e));
  // Each piece starts where the one before it ends.
  auto start = [](const Seg& g) { return toVec(g.c->Value(g.a)); };
  auto stop = [](const Seg& g) { return toVec(g.c->Value(g.b)); };
  if (segs.size() > 1) {
    const Vec3 a0 = start(segs[0]), b0 = stop(segs[0]), a1 = start(segs[1]), b1 = stop(segs[1]);
    if (std::min((a0 - a1).length(), (a0 - b1).length()) < std::min((b0 - a1).length(), (b0 - b1).length())) std::swap(segs[0].a, segs[0].b);
    for (std::size_t i = 1; i < segs.size(); ++i)
      if ((start(segs[i]) - stop(segs[i - 1])).length() > (stop(segs[i]) - stop(segs[i - 1])).length()) std::swap(segs[i].a, segs[i].b);
  }
}

std::pair<std::size_t, double> Chain::piece(double s) const {
  s = std::clamp(s, 0.0, end());
  std::size_t i = std::min(std::size_t(s), segs.size() - 1);
  return {i, s - double(i)};
}
bool Chain::closed(double tol) const { return !segs.empty() && (point(0) - point(end())).length() < tol; }
Vec3 Chain::point(double s) const {
  auto [i, f] = piece(s);
  return toVec(segs[i].c->Value(segs[i].at(f)));
}
Vec3 Chain::tangent(double s, bool before) const {
  auto [i, f] = piece(s);
  if (before && f < 1e-12 && (i > 0 || closed())) i = i ? i - 1 : segs.size() - 1, f = 1;
  const Seg& g = segs[i];
  gp_Pnt p;
  gp_Vec v, w;
  g.c->D1(g.at(f), p, v);
  if (v.Magnitude() < 1e-12) {  // a stalled end: look a little further in
    const double in = f < 0.5 ? f + 1e-4 : f - 1e-4;
    const Vec3 d = toVec(g.c->Value(g.at(in))) - toVec(p);
    return (f < 0.5 ? d : -d).normalized();
  }
  Vec3 d = toVec(v).normalized();
  return g.b < g.a ? -d : d;
}
double Chain::nearest(const Vec3& p) const {
  double best = 1e300, at = 0;
  for (std::size_t i = 0; i < segs.size(); ++i) {
    const Seg& g = segs[i];
    const double lo = std::min(g.a, g.b), hi = std::max(g.a, g.b);
    auto test = [&](double u) {
      const double d = (toVec(g.c->Value(u)) - p).length();
      if (d < best - 1e-12) best = d, at = double(i) + (g.b == g.a ? 0 : std::clamp((u - g.a) / (g.b - g.a), 0.0, 1.0));
    };
    test(g.a), test(g.b);
    test(nurbs::nearestParameter(g.c, lo, hi, P(p)));
  }
  return at;
}
double Chain::length(double s0, double s1) const {
  auto [i, f] = piece(s0);
  auto [j, g] = piece(s1);
  if (i == j) return segLength(segs[i], f, g);
  double l = segLength(segs[i], f, 1) + segLength(segs[j], 0, g);
  for (std::size_t k = i + 1; k < j; ++k) l += segLength(segs[k], 0, 1);
  return l;
}
double Chain::atLength(double l) const {
  for (std::size_t i = 0; i < segs.size(); ++i) {
    const double n = segLength(segs[i], 0, 1);
    if (l > n && i + 1 < segs.size()) {
      l -= n;
      continue;
    }
    if (l >= n) return double(i) + 1;
    const Seg& g = segs[i];
    GeomAdaptor_Curve c(g.c, std::min(g.a, g.b), std::max(g.a, g.b));
    GCPnts_AbscissaPoint ap(c, g.b < g.a ? -l : l, g.a);
    return double(i) + (ap.IsDone() ? std::clamp((ap.Parameter() - g.a) / (g.b - g.a), 0.0, 1.0) : l / n);
  }
  return end();
}
Chain Chain::part(double s0, double s1) const {
  Chain r;
  auto put = [&](double a, double b) {
    auto [i, f] = piece(a);
    auto [j, g] = piece(b);
    if (f > 1 - 1e-12 && i + 1 < segs.size()) ++i, f = 0;
    if (g < 1e-12 && j > i) --j, g = 1;
    for (std::size_t k = i; k <= j && k < segs.size(); ++k) {
      const double x = k == i ? f : 0, y = k == j ? g : 1;
      if (y - x > 1e-12) r.segs.push_back({segs[k].c, segs[k].at(x), segs[k].at(y)});
    }
  };
  if (s1 >= s0) put(s0, s1);
  else put(s0, end()), put(0, s1);
  return r;
}
void Chain::reverse() {
  std::reverse(segs.begin(), segs.end());
  for (auto& g : segs) std::swap(g.a, g.b);
}
void Chain::append(const Chain& o) { segs.insert(segs.end(), o.segs.begin(), o.segs.end()); }

void Chain::extend(bool atEnd, double len, By by) {
  if (len <= 0 || segs.empty()) return;
  if (!atEnd) reverse();
  Seg& g = segs.back();
  const Vec3 p = point(end()), t = tangent(end(), true);
  const double dir = g.b >= g.a ? 1 : -1;
  if (auto line = Handle(Geom_Line)::DownCast(g.c); !line.IsNull()) {
    g.b += dir * len;   // a line is measured in mm
  } else if (auto ci = Handle(Geom_Circle)::DownCast(g.c); by == By::Arc && !ci.IsNull()) {
    const double room = 2 * 3.14159265358979323846 - std::abs(g.b - g.a) - 1e-6;
    g.b += dir * std::min(len / ci->Radius(), std::max(room, 0.0));
  } else if (by == By::Smooth) {
    // The curve itself, carried on past its end.
    Handle(Geom_BoundedCurve) c = new Geom_TrimmedCurve(g.c, std::min(g.a, g.b), std::max(g.a, g.b));
    const gp_Pnt to = P(p + t * len);
    GeomLib::ExtendCurveToPoint(c, to, 2, dir > 0);
    g.c = c;
    g.a = c->FirstParameter(), g.b = c->LastParameter();
    if (dir < 0) std::swap(g.a, g.b);
  } else {
    Handle(Geom_Curve) add;
    if (by == By::Arc) {
      gp_Pnt q;
      gp_Vec d1, d2;
      g.c->D2(g.b, q, d1, d2);
      const Vec3 a = toVec(d2), n = a - t * a.dot(t);
      const double k = n.length() / std::max(toVec(d1).dot(toVec(d1)), 1e-300);
      if (k * len > 1e-6) {
        const double r = 1 / k, w = std::min(len / r, 6.2);
        const Vec3 c = p + n.normalized() * r, x = -n.normalized();
        Handle(Geom_Circle) full = new Geom_Circle(gp_Ax2(P(c), occ::D(x.cross(t)), occ::D(x)), r);
        segs.push_back({full, 0, w});
        if (!atEnd) reverse();
        return;
      }
    }
    segs.push_back({new Geom_Line(P(p), occ::D(t)), 0, len});
  }
  if (!atEnd) reverse();
}

std::vector<double> Chain::kinks(double degrees) const {
  std::vector<double> out;
  const double c = std::cos(degrees * 3.14159265358979323846 / 180);
  for (std::size_t i = 1; i < segs.size(); ++i)
    if (tangent(double(i), true).dot(tangent(double(i))) < c) out.push_back(double(i));
  return out;
}

std::vector<Vec3> Chain::polyline(double defl) const {
  std::vector<Vec3> out;
  for (std::size_t i = 0; i < segs.size(); ++i) {
    const Seg& g = segs[i];
    std::vector<Vec3> p;
    GeomAdaptor_Curve c(g.c, std::min(g.a, g.b), std::max(g.a, g.b));
    if (c.GetType() == GeomAbs_Line) p = {toVec(c.Value(c.FirstParameter())), toVec(c.Value(c.LastParameter()))};
    else {
      GCPnts_QuasiUniformDeflection q(c, defl);
      if (q.IsDone())
        for (int k = 1; k <= q.NbPoints(); ++k) p.push_back(toVec(q.Value(k)));
      if (p.size() < 3) p = {point(double(i)), point(double(i) + 0.5), point(double(i) + 1)};
      else if (g.b < g.a) std::reverse(p.begin(), p.end());
    }
    if (c.GetType() == GeomAbs_Line && g.b < g.a) std::reverse(p.begin(), p.end());
    out.insert(out.end(), p.begin() + (out.empty() ? 0 : 1), p.end());
  }
  return out;
}

std::vector<std::pair<double, double>> Chain::crossings(const Chain& o, double tol) const {
  std::vector<std::pair<double, double>> out;
  auto put = [&](double s, double t) {
    for (auto& [a, b] : out)
      if ((point(a) - point(s)).length() < tol * 10 + 1e-9 && std::abs(a - s) < 1.01) return;
    out.push_back({s, t});
  };
  for (std::size_t i = 0; i < segs.size(); ++i)
    for (std::size_t j = 0; j < o.segs.size(); ++j) {
      const Seg &x = segs[i], &y = o.segs[j];
      auto frac = [](const Seg& g, double u) { return std::clamp((u - g.a) / (g.b - g.a), 0.0, 1.0); };
      try {
        GeomAPI_ExtremaCurveCurve ex(x.c, y.c, std::min(x.a, x.b), std::max(x.a, x.b), std::min(y.a, y.b), std::max(y.a, y.b));
        for (int k = 1; k <= ex.NbExtrema(); ++k)
          if (ex.Distance(k) < tol) {
            double u, v;
            ex.Parameters(k, u, v);
            put(double(i) + frac(x, u), double(j) + frac(y, v));
          }
      } catch (const Standard_Failure&) {
        // parallel lines
      }
      // Ends that lie on the other curve.
      for (double f : {0.0, 1.0}) {
        const Vec3 p = point(double(i) + f), q = o.point(double(j) + f);
        const double v = nurbs::nearestParameter(y.c, std::min(y.a, y.b), std::max(y.a, y.b), P(p));
        if ((toVec(y.c->Value(v)) - p).length() < tol) put(double(i) + f, double(j) + frac(y, v));
        const double u = nurbs::nearestParameter(x.c, std::min(x.a, x.b), std::max(x.a, x.b), P(q));
        if ((toVec(x.c->Value(u)) - q).length() < tol) put(double(i) + frac(x, u), double(j) + f);
      }
    }
  return out;
}

std::vector<std::pair<double, double>> Chain::selfCrossings(double tol) const {
  std::vector<std::pair<double, double>> out;
  // Cut into short pieces that cannot cross themselves, then compare those that are not neighbours.
  std::vector<double> at;
  for (std::size_t i = 0; i < segs.size(); ++i) {
    GeomAdaptor_Curve c(segs[i].c, std::min(segs[i].a, segs[i].b), std::max(segs[i].a, segs[i].b));
    const int n = c.GetType() == GeomAbs_Line ? 1 : c.GetType() == GeomAbs_BSplineCurve ? std::min(400, 6 * c.NbKnots()) : 8;
    for (int k = 0; k < n; ++k) at.push_back(double(i) + double(k) / n);
  }
  at.push_back(end());
  const std::size_t n = at.size() - 1;
  std::vector<BBox> box(n);
  for (std::size_t i = 0; i < n; ++i) {
    for (int k = 0; k <= 8; ++k) box[i].add(point(at[i] + (at[i + 1] - at[i]) * k / 8));
    const double pad = box[i].diagonal() * 0.1 + tol;
    box[i].add(box[i].min - Vec3{pad, pad, pad}), box[i].add(box[i].max + Vec3{pad, pad, pad});
  }
  const bool ring = closed(tol);
  for (std::size_t i = 0; i < n; ++i)
    for (std::size_t j = i + 2; j < n; ++j) {
      if (ring && i == 0 && j == n - 1) continue;
      const BBox &a = box[i], &b = box[j];
      if (a.max.x < b.min.x || b.max.x < a.min.x || a.max.y < b.min.y || b.max.y < a.min.y || a.max.z < b.min.z || b.max.z < a.min.z) continue;
      const Chain p = part(at[i], at[i + 1]), q = part(at[j], at[j + 1]);
      for (auto& [s, t] : p.crossings(q, tol)) {
        const double S = at[i] + s * (at[i + 1] - at[i]), T = at[j] + t * (at[j + 1] - at[j]);
        bool known = false;
        for (auto& [x, y] : out) known |= (point(x) - point(S)).length() < tol * 10 && std::abs(x - S) < 0.2;
        if (!known) out.push_back({S, T});
      }
    }
  return out;
}

TopoDS_Shape Chain::shape() const {
  if (segs.empty()) throw GeometryError("nothing is left of the curve");
  auto edge = [](const Seg& g) {
    const double lo = std::min(g.a, g.b), hi = std::max(g.a, g.b);
    BRepBuilderAPI_MakeEdge mk(g.c, lo, hi);
    if (!mk.IsDone()) throw GeometryError("a piece of the curve could not be made");
    TopoDS_Edge e = mk.Edge();
    if (g.b < g.a) e.Reverse();
    return e;
  };
  if (segs.size() == 1) {
    // One edge that runs the way the curve does.
    const Seg& g = segs[0];
    if (g.b >= g.a) return edge(g);
    Handle(Geom_Curve) c = g.c->Reversed();
    BRepBuilderAPI_MakeEdge mk(c, g.c->ReversedParameter(g.a), g.c->ReversedParameter(g.b));
    if (!mk.IsDone()) throw GeometryError("a piece of the curve could not be made");
    return mk.Edge();
  }
  BRepBuilderAPI_MakeWire w;
  for (auto& g : segs) {
    w.Add(edge(g));
    if (!w.IsDone()) {  // joints a hair apart
      std::vector<TopoDS_Shape> all;
      for (auto& x : segs) all.push_back(edge(x));
      return geom::joinCurves(all, 1e-3).shape;
    }
  }
  return w.Wire();
}

}  // namespace ak
