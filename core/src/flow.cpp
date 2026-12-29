// Flow and FlowAlongSrf: the maps that carry objects from one curve or surface to another.
#include <akriti/geometry.hpp>
#include <akriti/surfaces.hpp>

#include "nurbs_through.hpp"
#include "occt_util.hpp"

#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Surface.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <memory>

namespace ak::srf {

using occ::P;
using occ::toVec;

namespace {
void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}

// A curve that finds its nearest place and a place by length quickly: a preview asks thousands of times.
class Track {
 public:
  Track(const TopoDS_Shape& s, const Vec3& up) : c_(nurbs::wholeCurve(s)), len_(c_), up_(occ::V(up)) {
    a_ = c_->FirstParameter(), b_ = c_->LastParameter();
    length = geom::length(s);
    closed = c_->StartPoint().Distance(c_->EndPoint()) < 1e-6;
    const int n = std::max(200, 24 * c_->NbKnots());
    for (int i = 0; i <= n; ++i) t_.push_back(a_ + (b_ - a_) * i / n), p_.push_back(c_->Value(t_.back()));
  }
  struct Frame {
    gp_Pnt o;
    gp_Vec x, y, z;
  };
  Frame at(double t, bool back) const {
    Frame f;
    gp_Vec d;
    c_->D1(t, f.o, d);
    if (d.Magnitude() < 1e-12) c_->D1(t < 0.5 * (a_ + b_) ? t + 1e-5 * (b_ - a_) : t - 1e-5 * (b_ - a_), f.o, d);
    f.x = d.Magnitude() > 1e-300 ? d.Normalized() : gp_Vec(1, 0, 0);
    f.z = up_ - f.x * up_.Dot(f.x);
    if (f.z.Magnitude() < 1e-9) f.z = gp_Vec(f.x.Y(), -f.x.X(), 0).Magnitude() > 1e-9 ? gp_Vec(-f.x.Y(), f.x.X(), 0) : gp_Vec(0, 1, 0);
    f.z.Normalize();
    if (back) f.x.Reverse();
    f.y = f.z.Crossed(f.x);
    return f;
  }
  double nearest(const gp_Pnt& p) const {
    std::size_t k = 0;
    double best = 1e300;
    for (std::size_t i = 0; i < p_.size(); ++i)
      if (const double d = p_[i].SquareDistance(p); d < best) best = d, k = i;
    double lo = t_[k ? k - 1 : 0], hi = t_[std::min(k + 1, t_.size() - 1)], t = t_[k];
    // Where the way to p stands square to the curve; at an end or a corner, that place itself.
    auto slope = [&](double u) {
      gp_Pnt q;
      gp_Vec d;
      c_->D1(u, q, d);
      return std::pair{gp_Vec(q, p).Dot(d), d.SquareMagnitude()};
    };
    if (slope(lo).first <= 0) return lo;
    if (slope(hi).first >= 0) return hi;
    for (int i = 0; i < 80 && hi - lo > 1e-14 * std::max(1.0, std::abs(hi)); ++i) {
      const auto [g, v] = slope(t);
      if (g == 0) break;
      (g > 0 ? lo : hi) = t;
      const double n = v > 0 ? t + g / v : lo;
      const double was = t;
      t = i % 4 < 3 && n > lo && n < hi ? n : 0.5 * (lo + hi);
      if (std::abs(t - was) < 1e-14 * std::max(1.0, std::abs(t))) break;
    }
    return t;
  }
  double before(double t) const { return length * len_.share(t); }  // length up to there
  double atLength(double s) const { return len_.at(s / length); }
  bool end(double t) const { return t <= a_ + 1e-12 * (b_ - a_) || t >= b_ - 1e-12 * (b_ - a_); }
  double length = 0;
  bool closed = false;

 private:
  Handle(Geom_BSplineCurve) c_;
  nurbs::Lengths len_;
  gp_Vec up_;
  double a_, b_;
  std::vector<double> t_;
  std::vector<gp_Pnt> p_;
};
}  // namespace

bool nearEnd(const TopoDS_Shape& curve, const Vec3& p) {
  const Track t(curve, {0, 0, 1});
  return !t.closed && t.before(t.nearest(P(p))) > 0.5 * t.length;
}

Warp flowWarp(const TopoDS_Shape& baseCurve, const TopoDS_Shape& targetCurve, const Vec3& up, const FlowOptions& o) {
  auto from = std::make_shared<Track>(baseCurve, up), to = std::make_shared<Track>(targetCurve, up);
  require(from->length > 1e-9 && to->length > 1e-9, "both curves need a length");
  return [=](const Vec3& p) {
    const double t = from->nearest(P(p));
    const Track::Frame f = from->at(t, o.baseFromEnd);
    const gp_Vec rel(f.o, P(p));
    double along = from->before(t);
    if (o.baseFromEnd) along = from->length - along;
    if (!from->closed && from->end(t)) along += rel.Dot(f.x);  // hanging over an end
    double want = along, over = 0;
    if (o.stretch) {
      const double share = std::clamp(along / from->length, 0.0, 1.0);
      want = share * to->length, over = along - share * from->length;
    } else if (to->closed) {
      want = std::fmod(along, to->length);
      if (want < 0) want += to->length;
    } else {
      want = std::clamp(along, 0.0, to->length), over = along - want;
    }
    const Track::Frame g = to->at(to->atLength(o.targetFromEnd ? to->length - want : want), o.targetFromEnd);
    return toVec(g.o.Translated(g.x * over + g.y * rel.Dot(f.y) + g.z * rel.Dot(f.z)));
  };
}

std::pair<int, int> cornerNear(const TopoDS_Shape& surface, const Vec3& at) {
  TopExp_Explorer e(surface, TopAbs_FACE);
  require(e.More(), "pick a surface");
  const TopoDS_Face f = TopoDS::Face(e.Current());
  const Handle(Geom_Surface) g = BRep_Tool::Surface(f);
  require(!g.IsNull(), "pick a surface");
  double u[2], v[2];
  BRepTools::UVBounds(f, u[0], u[1], v[0], v[1]);
  std::pair<int, int> best{0, 0};
  double least = 1e300;
  for (int i : {0, 1})
    for (int j : {0, 1})
      if (const double d = (toVec(g->Value(u[i], v[j])) - at).length(); d < least - 1e-9) least = d, best = {i, j};
  return best;
}

Warp flowAlongSrfWarp(const TopoDS_Shape& base, const TopoDS_Shape& target, const SrfFlowOptions& o) {
  struct Sheet {
    Handle(Geom_Surface) g;
    std::shared_ptr<ShapeAnalysis_Surface> near;
    double u0, u1, v0, v1;
    bool flip = false;
    struct At {
      gp_Pnt p;
      gp_Vec du, dv, n;
    };
    At at(double u, double v) const {
      At a;
      g->D1(u, v, a.p, a.du, a.dv);
      a.n = a.du.Crossed(a.dv);
      if (a.n.Magnitude() < 1e-12 * (a.du.Magnitude() + a.dv.Magnitude() + 1e-12)) {  // a pole: just beside it
        gp_Pnt q;
        gp_Vec x, y;
        g->D1(u + (0.5 * (u0 + u1) - u) * 1e-4, v + (0.5 * (v0 + v1) - v) * 1e-4, q, x, y);
        a.n = x.Crossed(y);
      }
      a.n = a.n.Magnitude() > 1e-300 ? a.n.Normalized() : gp_Vec(0, 0, 1);
      if (flip) a.n.Reverse();
      return a;
    }
  };
  auto sheet = [](const TopoDS_Shape& s, const char* what) {
    TopExp_Explorer e(s, TopAbs_FACE);
    require(e.More(), what);
    const TopoDS_Face f = TopoDS::Face(e.Current());
    Sheet r;
    r.g = BRep_Tool::Surface(f);
    require(!r.g.IsNull(), what);
    r.near = std::make_shared<ShapeAnalysis_Surface>(r.g);
    BRepTools::UVBounds(f, r.u0, r.u1, r.v0, r.v1);
    r.flip = f.Orientation() == TopAbs_REVERSED;
    return r;
  };
  const Sheet from = sheet(base, "pick the base surface"), to = sheet(target, "pick the target surface");
  return [=](const Vec3& p) {
    gp_Pnt2d uv = from.near->ValueOfUV(P(p), 1e-7);
    auto inside = [](double x, double a, double b, bool turns, double period) {
      if (turns) {
        while (x < a && x + period <= b + 0.5 * (period - (b - a))) x += period;
        while (x > b && x - period >= a - 0.5 * (period - (b - a))) x -= period;
      }
      return std::clamp(x, a, b);
    };
    const double u = inside(uv.X(), from.u0, from.u1, from.g->IsUPeriodic(), from.g->IsUPeriodic() ? from.g->UPeriod() : 0);
    const double v = inside(uv.Y(), from.v0, from.v1, from.g->IsVPeriodic(), from.g->IsVPeriodic() ? from.g->VPeriod() : 0);
    const auto a = from.at(u, v);
    const gp_Vec rel(a.p, P(p));
    // What is left over beside the surface goes on past the border as it does beside the base.
    double su = 0, sv = 0;
    const double E = a.du.Dot(a.du), F = a.du.Dot(a.dv), G = a.dv.Dot(a.dv), D = E * G - F * F;
    if (D > 1e-12 * E * G && D > 0) {
      const double x = rel.Dot(a.du), y = rel.Dot(a.dv);
      su = (G * x - F * y) / D, sv = (E * y - F * x) / D;
    }
    double s = (u - from.u0) / (from.u1 - from.u0), t = (v - from.v0) / (from.v1 - from.v0);
    double ds = su / (from.u1 - from.u0), dt = sv / (from.v1 - from.v0);
    if (o.swap) std::swap(s, t), std::swap(ds, dt);
    if (o.reverseU) s = 1 - s, ds = -ds;
    if (o.reverseV) t = 1 - t, dt = -dt;
    const auto b = to.at(to.u0 + s * (to.u1 - to.u0), to.v0 + t * (to.v1 - to.v0));
    const gp_Vec rise = o.upright.length() > 0 ? gp_Vec(P(o.upright.normalized()).XYZ()) : b.n;
    return toVec(b.p.Translated(b.du * (ds * (to.u1 - to.u0)) + b.dv * (dt * (to.v1 - to.v0)) + rise * (rel.Dot(a.n) * (o.otherSide ? -1 : 1))));
  };
}

}  // namespace ak::srf
