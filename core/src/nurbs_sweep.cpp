// Sweep2: sections carried along two rails. See akriti/nurbs.hpp.
//
// A section is moved from place to place by a map that takes its ends to the rails, so every row of
// control points along the rails is the first rail, plus a share of the way to the second one, plus
// some height. The rows get the knots of the rails and more only where they need them. The outer
// rows are the rails themselves, exactly, and the control points across are those of the section.
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_target.hpp"
#include "nurbs_through.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <GeomConvert_CompCurveToBSplineCurve.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <optional>

namespace ak::nurbs {

namespace {
void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}

// Length along a curve as a share of the whole, and the way back.
class Lengths {
 public:
  explicit Lengths(const Handle(Geom_BSplineCurve)& c) : c_(c) {
    at_ = {c->FirstParameter()}, sum_ = {0};
    for (int k = 1; k < c->NbKnots(); ++k)
      for (int i = 1; i <= 8; ++i) {
        const double b = c->Knot(k) + (c->Knot(k + 1) - c->Knot(k)) * i / 8;
        sum_.push_back(sum_.back() + piece(at_.back(), b));
        at_.push_back(b);
      }
  }
  double share(double u) const {
    std::size_t i = std::size_t(std::upper_bound(at_.begin(), at_.end(), u) - at_.begin());
    i = std::clamp<std::size_t>(i, 1, at_.size() - 1) - 1;
    return (sum_[i] + piece(at_[i], u)) / sum_.back();
  }
  double at(double share) const {
    const double want = std::clamp(share, 0.0, 1.0) * sum_.back();
    std::size_t i = std::size_t(std::upper_bound(sum_.begin(), sum_.end(), want) - sum_.begin());
    i = std::clamp<std::size_t>(i, 1, sum_.size() - 1) - 1;
    double u = at_[i] + (at_[i + 1] - at_[i]) * (want - sum_[i]) / std::max(1e-300, sum_[i + 1] - sum_[i]);
    for (int k = 0; k < 8; ++k) {
      const double v = speed(u);
      if (v < 1e-12) break;
      u = std::clamp(u - (sum_[i] + piece(at_[i], u) - want) / v, at_[i], at_[i + 1]);
    }
    return u;
  }

 private:
  double speed(double u) const {
    gp_Pnt p;
    gp_Vec d;
    c_->D1(u, p, d);
    return d.Magnitude();
  }
  double piece(double a, double b) const {  // Gauss, 5 points
    static const double x[] = {0, 0.5384693101056831, 0.9061798459386640}, w[] = {0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
    const double m = 0.5 * (a + b), h = 0.5 * (b - a);
    double s = w[0] * speed(m);
    for (int i = 1; i < 3; ++i) s += w[i] * (speed(m - h * x[i]) + speed(m + h * x[i]));
    return s * h;
  }
  Handle(Geom_BSplineCurve) c_;
  std::vector<double> at_, sum_;
};

struct Rails {
  Spline a, b;                 // over [0, 1]
  Handle(Geom_BSplineCurve) ca, cb;
  std::function<double(double)> g;  // where on the second rail, for a place on the first
  bool same = true;            // g(t) = t
  double size = 1;

  gp_Pnt first(double t) const { return place(a.eval(t)); }
  gp_Pnt second(double t) const { return place(b.eval(g(t))); }
  gp_Vec ahead(double t) const {  // the way both rails run
    gp_Pnt p;
    gp_Vec x, y;
    ca->D1(t, p, x), cb->D1(std::clamp(g(t), 0.0, 1.0), p, y);
    if (x.Magnitude() > 1e-12) x.Normalize();
    if (y.Magnitude() > 1e-12) y.Normalize();
    return (x + y).Magnitude() > 1e-6 ? x + y : x;
  }
  struct Frame {
    gp_Pnt o;
    gp_Vec x, y, z;  // x reaches from rail to rail; y (up) and z (along) are unit
    double width = 0;
  };
  Frame at(double t) const {
    Frame f;
    f.o = first(t);
    f.x = gp_Vec(f.o, second(t));
    f.width = f.x.Magnitude();
    gp_Vec x = f.x, z = ahead(t);
    // Where the rails touch, the way between them just beside that place stands in.
    for (double e = 1e-5; x.Magnitude() < 1e-7 * size && e < 0.3; e *= 4) {
      const double s = t < 0.5 ? t + e : t - e;
      x = gp_Vec(first(s), second(s)), z = ahead(s);
    }
    require(x.Magnitude() > 1e-12, "the rails lie on each other");
    x.Normalize();
    z -= x * z.Dot(x);
    if (z.Magnitude() < 1e-6) z = std::abs(x.Z()) < 0.9 ? x.Crossed(gp_Vec(0, 0, 1)) : x.Crossed(gp_Vec(1, 0, 0));
    f.z = z.Normalized();
    f.y = f.z.Crossed(x);
    return f;
  }
};

struct Section {
  Spline s;
  double u1 = 0, u2 = 0;  // where it stands on the rails
};

}  // namespace

TopoDS_Shape sweepTwoRails(const TopoDS_Shape& rail1, const TopoDS_Shape& rail2, const std::vector<TopoDS_Shape>& sections, bool maintainHeight,
                           double tol) {
  require(!sections.empty(), "pick at least one cross-section curve");
  Rails r;
  r.ca = wholeCurve(rail1), r.cb = wholeCurve(rail2);
  std::vector<Handle(Geom_BSplineCurve)> sec;
  for (auto& s : sections) sec.push_back(wholeCurve(s));
  r.size = std::max(1.0, geom::boundingBox(rail1).diagonal());
  auto closed = [](const Handle(Geom_BSplineCurve)& c) { return c->StartPoint().Distance(c->EndPoint()) < 1e-7; };
  auto nearest = [](const Handle(Geom_BSplineCurve)& c, const gp_Pnt& p, double* gap = nullptr) {
    const double u = nearestParameter(c, c->FirstParameter(), c->LastParameter(), p);
    if (gap) *gap = c->Value(u).Distance(p);
    return u;
  };
  // Which end of a section is on which rail.
  for (auto& s : sec) {
    if (closed(s)) continue;
    double p, q, x, y;
    nearest(r.ca, s->StartPoint(), &p), nearest(r.cb, s->EndPoint(), &q), nearest(r.ca, s->EndPoint(), &x), nearest(r.cb, s->StartPoint(), &y);
    if (x + y < p + q) s->Reverse();
    require(std::min(p + q, x + y) < 0.1 * r.size, "the ends of a cross section must touch the two rails");
  }
  // Closed rails start where the first section stands.
  if (closed(r.ca) && closed(r.cb)) {
    auto turned = [&](const Handle(Geom_BSplineCurve)& c, const gp_Pnt& p) {
      const gp_Pnt q = c->Value(nearest(c, p));
      return curveNurbs(moveSeam(curveShape(c), {q.X(), q.Y(), q.Z()}));
    };
    r.ca = turned(r.ca, sec[0]->StartPoint());
    r.cb = turned(r.cb, closed(sec[0]) ? r.ca->StartPoint() : sec[0]->EndPoint());
    r.a = fromCurve(r.ca), r.b = fromCurve(r.cb);
    r.a.setDomain(0, 1), r.b.setDomain(0, 1);
    double same = 0, back = 0;
    for (double t : {0.2, 0.4, 0.6, 0.8}) same += place(r.a.eval(t)).Distance(place(r.b.eval(t))), back += place(r.a.eval(t)).Distance(place(r.b.eval(1 - t)));
    if (back < same) r.b.reverse(), r.b.setDomain(0, 1);
  } else {
    r.a = fromCurve(r.ca), r.b = fromCurve(r.cb);
    r.a.setDomain(0, 1), r.b.setDomain(0, 1);
    const gp_Pnt a0 = place(r.a.eval(0)), a1 = place(r.a.eval(1)), b0 = place(r.b.eval(0)), b1 = place(r.b.eval(1));
    if (a0.Distance(b0) + a1.Distance(b1) > a0.Distance(b1) + a1.Distance(b0)) r.b.reverse(), r.b.setDomain(0, 1);
  }
  r.ca = toCurve(r.a), r.cb = toCurve(r.b);

  // Places that face each other: the rails' own parameters where those keep pace, else by length.
  const Lengths la(r.ca), lb(r.cb);
  double off = 0;
  for (int i = 1; i < 40; ++i) off = std::max(off, std::abs(la.share(i / 40.0) - lb.share(i / 40.0)));
  const bool own = off < 0.08;
  auto base = [&, own](double t) { return own ? t : lb.at(la.share(t)); };
  auto unbase = [&, own](double u) { return own ? u : la.at(lb.share(u)); };

  std::vector<Section> at;
  for (auto& c : sec) {
    Section s;
    s.s = fromCurve(c);
    s.s.setDomain(0, 1);
    if (closed(c)) {
      double best = 1e300;  // a closed section touches the rails somewhere on the way round
      for (int i = 0; i < 200; ++i) {
        double g;
        const double u = nearest(r.ca, c->Value(c->FirstParameter() + (c->LastParameter() - c->FirstParameter()) * i / 200), &g);
        if (g < best) best = g, s.u1 = u;
      }
      s.u2 = base(s.u1);
    } else {
      s.u1 = nearest(r.ca, c->StartPoint()), s.u2 = nearest(r.cb, c->EndPoint());
    }
    at.push_back(s);
  }
  std::sort(at.begin(), at.end(), [](const Section& x, const Section& y) { return x.u1 < y.u1; });
  for (std::size_t i = 0; i + 1 < at.size(); ++i) require(at[i + 1].u1 - at[i].u1 > 1e-6, "two cross sections stand at the same place of the rail");
  // The sections say which places belong together; between them the pairing changes smoothly.
  Num from{0}, to{0};
  bool shifted = false;
  for (auto& s : at) {
    const double v = unbase(s.u2);
    if (s.u1 < 1e-6 || s.u1 > 1 - 1e-6) continue;
    if (v < to.back() + 1e-6 || v > 1 - 1e-6) continue;
    shifted |= std::abs(v - s.u1) > 1e-7;
    from.push_back(s.u1), to.push_back(v);
  }
  from.push_back(1), to.push_back(1);
  std::optional<Pace> pace;
  if (shifted) pace.emplace(from, to);
  r.same = own && !shifted;
  r.g = [&](double t) { return r.same ? t : std::clamp(base(pace ? (*pace)(t) : t), 0.0, 1.0); };

  // The sections in their own frames, with the same degree and knots.
  for (std::size_t i = 1; i < at.size(); ++i) makeCompatible(at[0].s, at[i].s);
  for (std::size_t i = 1; i + 1 < at.size(); ++i) makeCompatible(at[0].s, at[i].s);
  const std::size_t n = at[0].s.cp.size();
  std::vector<double> places;
  std::vector<std::vector<Num>> local;  // for each section and control point: across, up, along, weight
  for (auto& s : at) {
    const auto f = r.at(s.u1);
    require(f.width > 1e-9, "a cross section stands where the rails touch");
    const gp_Vec x = f.x / f.width;
    const double h = maintainHeight ? 1 : f.width;
    std::vector<Num> l;
    for (auto& p : s.s.cp) {
      const gp_Vec v(f.o, place(p));
      l.push_back({v.Dot(x) / f.width * p[3], v.Dot(f.y) / h * p[3], v.Dot(f.z) / h * p[3], p[3]});
    }
    if (s.s.cp.size() > 1 && place(s.s.cp.front()).Distance(place(s.s.cp.back())) > 1e-7)
      l.front() = {0, 0, 0, l.front()[3]}, l.back() = {l.back()[3], 0, 0, l.back()[3]};  // the ends run on the rails
    places.push_back(s.u1), local.push_back(l);
  }
  // From the outermost sections to the ends of the rails the shape stays the same.
  if (places.size() > 1 && places.front() > 1e-6) places.insert(places.begin(), 0.0), local.insert(local.begin(), local.front());
  if (places.size() > 1 && places.back() < 1 - 1e-6) places.push_back(1.0), local.push_back(local.back());
  if (places.size() > 1) places.front() = 0, places.back() = 1;
  const int q = std::min<int>(3, int(places.size()) - 1);
  std::vector<Spline> shape(n);  // each control point's local place along the rails
  std::vector<double> knots;
  if (q > 0) {
    const Num t = throughKnots(q, places);
    const auto m = toPoints(q, t, places);
    for (std::size_t i = 0; i < n; ++i) {
      shape[i].deg = q, shape[i].t = t;
      for (std::size_t j = 0; j < places.size(); ++j) {
        Num p(4, 0.0);
        for (std::size_t k = 0; k < places.size(); ++k)
          for (std::size_t c = 0; c < 4; ++c) p[c] += m[j][k] * local[k][i][c];
        shape[i].cp.push_back(p);
      }
    }
    knots = shape[0].interiorKnots();
  }
  auto localAt = [&](std::size_t i, double t) { return q > 0 ? shape[i].eval(t) : local[0][i]; };

  // Degree and knots along the rails: enough for both.
  const int deg = std::min(11, std::max({r.a.deg, r.same ? r.b.deg : 3, 3}));
  auto raised = [&](const Spline& s, bool mapped) {
    std::vector<double> k = s.interiorKnots(), out;
    for (std::size_t i = 0; i < k.size();) {
      std::size_t m = 0;
      while (i + m < k.size() && std::abs(k[i + m] - k[i]) < 1e-12) ++m;
      double t = k[i];
      if (mapped) {
        double lo = 0, hi = 1;
        for (int b = 0; b < 60; ++b) (r.g(0.5 * (lo + hi)) < k[i] ? lo : hi) = 0.5 * (lo + hi);
        t = 0.5 * (lo + hi);
      }
      out.insert(out.end(), std::size_t(std::clamp(int(m) + deg - s.deg, 1, deg)), t);
      i += m;
    }
    return out;
  };
  // The weights of a rational rail are kept: both rails' when they agree, else the first one's.
  auto weight = [&](double t) { return r.a.eval(t)[3]; };
  double wb = 0;
  for (int i = 0; i <= 20; ++i) wb = std::max(wb, std::abs(r.a.eval(i / 20.0)[3] / r.a.eval(0)[3] - r.b.eval(r.g(i / 20.0))[3] / r.b.eval(r.g(0))[3]));
  knots = mergeKnots(mergeKnots(raised(r.a, false), raised(r.b, !r.same), 1e-7), knots, 1e-7);
  std::vector<Fit> rows;
  for (std::size_t i = 0; i < n; ++i) {
    const bool onA = local[0][i][0] == 0 && i == 0, onB = i + 1 == n && local[0][i][0] == local[0][i][3];
    rows.push_back({[&, i](double t) {
                      const auto f = r.at(t);
                      const Num l = localAt(i, t);
                      const double h = maintainHeight ? 1 : f.width, w = weight(t);
                      const gp_XYZ p = f.o.XYZ() * l[3] + f.x.XYZ() * l[0] + (f.y.XYZ() * l[1] + f.z.XYZ() * l[2]) * h;
                      return Num{p.X() * w, p.Y() * w, p.Z() * w, l[3] * w};
                    },
                    q == 0 && (onA || (onB && r.same && wb < 1e-9))});
  }
  Net net;
  net.u.deg = at[0].s.deg, net.u.t = at[0].s.t;
  const auto fitted = fitRows(deg, knots, rows, 0.5 * tol);
  for (auto& s : fitted) net.u.cp.push_back(flat(s));
  net.degV = deg;
  net.tv = clampedKnots(deg, 0, 1, knots);
  return creasedSurface(net, tol);
}

Handle(Geom_BSplineCurve) wholeCurve(const TopoDS_Shape& s) {
  TopExp_Explorer e(s, TopAbs_EDGE);
  if (e.More()) e.Next();
  if (!e.More()) return curveNurbs(s);
  GeomConvert_CompCurveToBSplineCurve all;
  for (e.Init(s, TopAbs_EDGE); e.More(); e.Next())
    if (!all.Add(curveNurbs(e.Current()), 1e-4, true, true, 1)) throw GeometryError("the pieces of a curve are not joined end to end");
  return all.BSplineCurve();
}

namespace {
// Interior knots where rows of control points turn a corner.
std::vector<double> creases(const Net& n) {
  std::vector<double> r;
  const Spline& s = n.u;
  double last = s.a();
  for (double k : s.interiorKnots()) {
    if (k - last < 1e-12 || s.multiplicity(k) < s.deg) continue;
    last = k;
    std::size_t i = 0;  // the control point on the surface at that knot
    while (i + 1 < s.cp.size() && s.t[i + 1] < k - 1e-12) ++i;
    if (i == 0 || i + 1 >= s.cp.size()) continue;
    for (std::size_t c = 0; c + 3 < s.cp[i].size(); c += 4) {
      auto p = [&](std::size_t j) { return gp_Pnt(s.cp[j][c] / s.cp[j][c + 3], s.cp[j][c + 1] / s.cp[j][c + 3], s.cp[j][c + 2] / s.cp[j][c + 3]); };
      const gp_Vec x(p(i - 1), p(i)), y(p(i), p(i + 1));
      if (x.Magnitude() > 1e-9 && y.Magnitude() > 1e-9 && x.Angle(y) > 2e-3) {
        r.push_back(k);
        break;
      }
    }
  }
  return r;
}
std::vector<Net> pieces(const Net& n) {
  std::vector<Net> r;
  const auto at = creases(n);
  if (at.empty()) return {n};
  std::vector<double> x{n.u.a()};
  x.insert(x.end(), at.begin(), at.end());
  x.push_back(n.u.b());
  for (std::size_t k = 0; k + 1 < x.size(); ++k) {
    Net p = n;
    p.u.cp.clear();
    std::vector<double> in;
    for (double t : n.u.interiorKnots())
      if (t > x[k] + 1e-12 && t < x[k + 1] - 1e-12) in.push_back(t);
    p.u.t = clampedKnots(n.u.deg, x[k], x[k + 1], in);
    std::size_t first = 0;
    while (k > 0 && n.u.t[first + 1] < x[k] - 1e-12) ++first;
    p.u.cp.assign(n.u.cp.begin() + long(first), n.u.cp.begin() + long(first + in.size() + std::size_t(n.u.deg) + 1));
    r.push_back(p);
  }
  return r;
}
}  // namespace

TopoDS_Shape creasedSurface(const Net& n, double tol) {
  std::vector<TopoDS_Shape> faces;
  for (auto& p : pieces(n))
    for (auto& q : pieces(p.transposed())) {
      BRepBuilderAPI_MakeFace mk(toSurface(q.transposed()), Precision::Confusion());
      require(mk.IsDone(), "the surface came out degenerate");
      faces.push_back(mk.Face());
    }
  return faces.size() == 1 ? faces[0] : joinSurfaces(faces, tol, false);
}

}  // namespace ak::nurbs
