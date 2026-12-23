// BlendSrf: a surface between two edges, with shape curves that can be edited along the way.
// See akriti/nurbs.hpp, and nurbs_target.hpp for how it meets its edges.
//
// Across the gap the blend is one Bezier span. Its first rows come from the first edge and its last
// from the second, so moving a handle changes how strongly, how far and in which direction the
// blend leaves an edge, but never the continuity there.
#include <akriti/geometry.hpp>

#include "nurbs_target.hpp"
#include "occt_util.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <Precision.hxx>

#include <algorithm>

namespace ak::nurbs {

using occ::toVec;

namespace {

constexpr double kQuarter = 1.57079632679489662;  // a quarter turn

void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}

// Values between places along the edges: a cubic spline that is smooth to the second derivative,
// round the seam as well on closed edges.
class Between {
 public:
  Between(std::vector<double> x, std::vector<double> y, bool closed) : x_(std::move(x)), y_(std::move(y)), closed_(closed) {
    const std::size_t n = x_.size();
    m_.assign(n, 0.0);
    flat_ = std::all_of(y_.begin(), y_.end(), [&](double v) { return v == y_[0]; });
    if (flat_ || n < 3 - std::size_t(closed)) return;
    if (closed) x_.push_back(x_[0] + 1), y_.push_back(y_[0]), m_.push_back(0);
    // Second derivatives, by relaxation: a handful of places, strongly diagonal.
    const std::size_t e = x_.size();
    for (int it = 0; it < 200; ++it)
      for (std::size_t i = closed ? 0 : 1; i + 1 < e; ++i) {
        const std::size_t p = i ? i - 1 : e - 2;
        const double h0 = i ? x_[i] - x_[p] : x_[e - 1] - x_[e - 2], h1 = x_[i + 1] - x_[i];
        const double s0 = (y_[i] - y_[p]) / h0, s1 = (y_[i + 1] - y_[i]) / h1;
        m_[i] = (6 * (s1 - s0) - h0 * m_[p] - h1 * m_[i + 1]) / (2 * (h0 + h1));
        if (i == 0) m_[e - 1] = m_[0];
      }
  }
  double operator()(double t) const {
    if (flat_ || x_.size() == 1) return y_[0];
    if (closed_ && t < x_[0]) t += 1;
    std::size_t i = 0;
    while (i + 2 < x_.size() && t > x_[i + 1]) ++i;
    const double h = x_[i + 1] - x_[i], b = std::clamp((t - x_[i]) / h, 0.0, 1.0), a = 1 - b;
    return a * y_[i] + b * y_[i + 1] + ((a * a * a - a) * m_[i] + (b * b * b - b) * m_[i + 1]) * h * h / 6;
  }

 private:
  std::vector<double> x_, y_, m_;
  bool closed_, flat_ = false;
};

}  // namespace

struct Blend::Impl {
  std::unique_ptr<Target> g[2];
  BlendOptions o;
  std::vector<BlendShape> shapes;
  bool closed = false;
  int d = 5;         // degree across
  Num tu;            // knots across
  double size = 1;
  double w0 = 1, w1 = 1, wm = 1;  // width of the gap at both ends and halfway
  std::vector<Between> bulge, slide, turn;  // one for each side

  double width(double t) const { return o.sameHeight ? wm : w0 + (w1 - w0) * t; }
  bool plain(int s) const {
    return !o.sameHeight && !o.planar && std::all_of(shapes.begin(), shapes.end(), [s](const BlendShape& h) {
      return h.bulge[s] == 1 && h.slide[s] == 0 && h.turn[s] == 0;
    });
  }

  void settle() {  // work out what the settings mean between the shapes
    bulge.clear(), slide.clear(), turn.clear();
    std::vector<double> x;
    for (auto& h : shapes) x.push_back(h.t);
    for (int s = 0; s < 2; ++s) {
      std::vector<double> b, l, a;
      for (auto& h : shapes) b.push_back(std::log(std::max(1e-6, h.bulge[s]))), l.push_back(h.slide[s]), a.push_back(h.turn[s]);
      bulge.emplace_back(x, b, closed), slide.emplace_back(x, l, closed), turn.emplace_back(x, a, closed);
    }
    for (int s = 0; s < 2; ++s) {
      Target& t = *g[s];
      t.speed0 = o.bulge[s] * w0, t.speed1 = o.bulge[s] * w1;
      if (plain(s)) {
        t.cross = nullptr;
        if (auto* st = dynamic_cast<SideTarget*>(&t)) st->settle();
      } else {
        t.cross = [this, s](double x) { return cross(s, x); };
      }
    }
  }
  Cross cross(int s, double t) const {
    Cross c;
    c.speed = o.bulge[s] * width(t) * std::exp(bulge[std::size_t(s)](t));
    c.slide = slide[std::size_t(s)](t);
    c.turn = turn[std::size_t(s)](t);
    if (o.planar) {  // in the tangent plane and in the section's plane
      const gp_Vec w = g[s]->direction(t, 0), n = normal(s, t), k(o.planeNormal.x, o.planeNormal.y, o.planeNormal.z);
      gp_Vec v = n.Crossed(k);
      if (v.Dot(w) < 0) v.Reverse();
      c.toward = v;
    }
    return c;
  }
  gp_Vec normal(int s, double t) const {  // of the face next to the edge
    const gp_Vec n = g[s]->direction(t, 0).Crossed(g[s]->direction(t, kQuarter));
    return n.Magnitude() > 1e-300 ? n.Normalized() : gp_Vec(0, 0, 1);
  }
  // The control points across at one place, from both sides.
  std::vector<Num> poles(double t) const {
    std::vector<Num> r(std::size_t(d + 1));
    for (int s = 0; s < 2; ++s) {
      Num q[3];
      startRows(d, tu, g[s]->at(t), q[0], q[1], q[2]);
      for (int i = 0; i <= int(o.continuity[s]); ++i) r[std::size_t(s == 0 ? i : d - i)] = q[i];
    }
    return r;
  }
  gp_Pnt handle(int shape, int side, int order) const {
    return place(poles(shapes[std::size_t(shape)].t)[std::size_t(side == 0 ? order : d - order)]);
  }
};

Blend::~Blend() = default;
Blend::Blend(Blend&&) noexcept = default;
Blend& Blend::operator=(Blend&&) noexcept = default;

Blend::Blend(const std::vector<EdgeOf>& first, const std::vector<EdgeOf>& second, const BlendOptions& options) : p_(new Impl) {
  Impl& p = *p_;
  p.o = options;
  require(!first.empty() && !second.empty(), "pick two edges");
  const std::vector<EdgeOf>* e[2] = {&first, &second};
  for (int s = 0; s < 2; ++s) {
    double z = 0;
    for (auto& x : *e[s]) z += geom::boundingBox(x.edge).diagonal();
    p.size = std::max(p.size, z);
    if ((*e[s])[0].face.IsNull()) p.o.continuity[s] = Match::Position;
    require(p.o.bulge[s] > 0, "the bulge must be more than zero");
  }
  for (int s = 0; s < 2; ++s) p.g[s] = targetOf(*e[s], 1e-6 * p.size);
  Target &a = *p.g[0], &b = *p.g[1];
  p.closed = a.point(0).Distance(a.point(1)) < 1e-7;
  require(p.closed == (b.point(0).Distance(b.point(1)) < 1e-7), "a closed edge cannot be blended to an open one");
  b.align([&](double t) { return a.point(t); }, p.closed);
  if (p.o.planar) {
    require(!p.closed, "planar sections need open edges");
    p.o.planeNormal = p.o.planeNormal.normalized();
    require(p.o.planeNormal.length() > 0.5, "planar sections need a direction");
    const gp_Vec k(p.o.planeNormal.x, p.o.planeNormal.y, p.o.planeNormal.z);
    // Places that face each other lie in one plane. Where the edges reach further on one side, the
    // planes are spread over both.
    auto level = [k](const Target& g, double x) { return gp_Vec(g.rawPoint(x).XYZ()).Dot(k); };
    const double a0 = level(a, a.xOf(0)), a1 = level(a, a.xOf(1)), b0 = level(b, b.xOf(0)), b1 = level(b, b.xOf(1));
    require(std::abs(a1 - a0) > 1e-9 && std::abs(b1 - b0) > 1e-9 && (a1 - a0) * (b1 - b0) > 0, "the edges run along that direction; pick one that crosses them");
    for (Target* g : {&a, &b}) {
      double last = level(*g, 0);
      const double up = level(*g, 1) - last;
      for (int i = 1; i <= 64; ++i) {
        const double h = level(*g, i / 64.0);
        require((h - last) * up > 0, "an edge turns back in that direction; pick one that crosses it once");
        last = h;
      }
    }
    const double x0 = b.xOf(0), x1 = b.xOf(1);
    b.pace = [&a, &b, level, a0, a1, b0, b1, x0, x1](double t) {
      const double want = b0 + (b1 - b0) * (level(a, a.xOf(t)) - a0) / (a1 - a0);
      double lo = x0, hi = x1;
      const bool up = b1 > b0;
      for (int i = 0; i < 60 && lo != hi; ++i) ((level(b, 0.5 * (lo + hi)) < want) == up ? lo : hi) = 0.5 * (lo + hi);
      return 0.5 * (lo + hi);
    };
  }
  // Speeds follow the width of the gap, so the blend bulges evenly.
  p.w0 = a.point(0).Distance(b.point(0)), p.w1 = a.point(1).Distance(b.point(1)), p.wm = a.point(0.5).Distance(b.point(0.5));
  require(p.wm > 1e-9 || p.w0 > 1e-9, "the two edges are in the same place");
  p.w0 = std::max(p.w0, 0.05 * p.wm), p.w1 = std::max(p.w1, 0.05 * p.wm), p.wm = std::max(p.wm, 0.05 * p.w0);
  p.d = int(p.o.continuity[0]) + int(p.o.continuity[1]) + 1;
  p.tu = clampedKnots(p.d, 0, 1, {});
  p.shapes = p.o.shapes;
  if (p.shapes.empty()) {
    p.shapes.push_back({});
    if (!p.closed) p.shapes.push_back({}), p.shapes.back().t = 1;
  }
  std::sort(p.shapes.begin(), p.shapes.end(), [](const BlendShape& x, const BlendShape& y) { return x.t < y.t; });
  p.settle();
  for (Target* g : {&a, &b}) {
    double w = 0;
    for (int i = 0; i <= 8; ++i) w += g->at(i / 8.0).h[0][3] / 9;
    g->weight = 1 / w;
  }
}

TopoDS_Shape Blend::surface() const {
  const Impl& p = *p_;
  int deg = 1;
  for (int s = 0; s < 2; ++s) {
    const auto* st = dynamic_cast<const SideTarget*>(p.g[s].get());
    deg = std::max({deg, p.g[s]->degree + (st && p.g[s]->isExact() && st->varying() ? int(p.o.continuity[s]) : 0), p.g[s]->isExact() ? 1 : 3});
  }
  deg = std::min(deg, 11);
  std::vector<double> knots = mergeKnots(p.g[0]->knotsFor(deg), p.g[1]->knotsFor(deg), 1e-9);
  std::vector<Fit> rows;
  for (int i = 0; i <= p.d; ++i) {
    const int s = i <= int(p.o.continuity[0]) ? 0 : 1;
    const std::size_t r = std::size_t(s == 0 ? i : p.d - i);
    const Target* g = p.g[s].get();
    rows.push_back({[&p, g, r](double t) {
                      Num q[3];
                      startRows(p.d, p.tu, g->at(t), q[0], q[1], q[2]);
                      return q[r];
                    },
                    g->isExact()});
  }
  Net n;
  n.u.deg = p.d, n.u.t = p.tu;
  for (auto& r : fitRows(deg, knots, rows, std::max(1e-6, 5e-8 * p.size))) n.u.cp.push_back(flat(r));
  n.degV = deg;
  n.tv = clampedKnots(deg, 0, 1, knots);
  Handle(Geom_BSplineSurface) f = toSurface(n);
  // Knots that hold nothing go, as where the seam of a closed edge was.
  for (int i = f->NbVKnots() - 1; i > 1; --i)
    while (f->VMultiplicity(i) > 1 && f->RemoveVKnot(i, f->VMultiplicity(i) - 1, 1e-9)) {
    }
  BRepBuilderAPI_MakeFace mk(f, Precision::Confusion());
  require(mk.IsDone(), "the blend came out degenerate");
  return mk.Face();
}

const std::vector<BlendShape>& Blend::shapes() const { return p_->shapes; }

std::vector<BlendHandle> Blend::handles() const {
  const Impl& p = *p_;
  std::vector<BlendHandle> r;
  for (int i = 0; i < int(p.shapes.size()); ++i)
    for (int s = 0; s < 2; ++s)
      for (int k = 1; k <= int(p.o.continuity[s]); ++k) {
        const Start b = p.g[s]->at(p.shapes[std::size_t(i)].t);
        const gp_Vec w = euclid(b.h[0].data(), b.h[1].data());
        if (w.Magnitude() < 1e-12) continue;
        r.push_back({i, s, k, toVec(p.handle(i, s, k)), toVec(w.Normalized()), toVec(p.normal(s, p.shapes[std::size_t(i)].t))});
      }
  return r;
}

std::vector<Vec3> Blend::section(double t) const {
  std::vector<Vec3> r;
  for (auto& q : p_->poles(t)) r.push_back(toVec(place(q)));
  return r;
}

double Blend::placeOf(const Vec3& v) const {
  const gp_Pnt q(v.x, v.y, v.z);
  double best = 1e300, t = 0;
  for (auto& g : p_->g) {
    const double x = g->tOf(g->nearest(q));
    if (const double d = g->point(x).Distance(q); d < best) best = d, t = x;
  }
  return std::clamp(t, 0.0, 1.0);
}

std::vector<BlendShape> Blend::moved(int handle, const Vec3& to, bool symmetric, bool turning) const {
  const auto all = handles();
  require(handle >= 0 && handle < int(all.size()), "there is no such handle");
  const BlendHandle h = all[std::size_t(handle)];
  BlendOptions o = p_->o;
  Impl& p = const_cast<Impl&>(*p_);  // tried out on the shapes, which are put back at the end
  const auto kept = p.shapes;
  BlendShape& b = p.shapes[std::size_t(h.shape)];
  const std::size_t s = std::size_t(h.side);
  const gp_Pnt goal(to.x, to.y, to.z);
  auto now = [&] { return p.handle(h.shape, h.side, h.order); };
  const gp_Pnt foot = p.g[s]->point(b.t);
  if (h.order == 1) {
    if (turning && !o.planar) {
      const gp_Vec n(h.normal.x, h.normal.y, h.normal.z), w(h.axis.x, h.axis.y, h.axis.z);
      gp_Vec v(foot, goal);
      v -= n * v.Dot(n);
      if (v.Magnitude() > 1e-9) {
        // Turning is counted towards the side where t rises.
        const gp_Vec u = p.g[s]->direction(b.t, 0), side = p.g[s]->direction(b.t, kQuarter);
        b.turn[s] = std::clamp(std::atan2(v.Dot(side), v.Dot(u)), -1.4, 1.4);
        p.settle();
      }
    }
    // The strength that brings the handle as far out as asked; weights bend the way there a little.
    for (int i = 0; i < 8; ++i) {
      const gp_Vec w(foot, now());
      const double is = w.Magnitude(), want = std::max(gp_Vec(foot, goal).Dot(w) / std::max(1e-12, is), 1e-3 * p.wm);
      if (is < 1e-12 || std::abs(want - is) < 1e-10 * p.wm) break;
      b.bulge[s] = std::clamp(b.bulge[s] * want / is, 1e-3, 1e3);
      p.settle();
    }
  } else {
    const gp_Vec w(h.axis.x, h.axis.y, h.axis.z);
    for (int i = 0; i < 8; ++i) {
      const double off = gp_Vec(now(), goal).Dot(w);
      if (std::abs(off) < 1e-10 * p.wm) break;
      b.slide[s] += off * p.d * (p.d - 1) / p.cross(h.side, b.t).speed;
      p.settle();
    }
  }
  if (symmetric) b.bulge[1 - s] = b.bulge[s], b.slide[1 - s] = b.slide[s], b.turn[1 - s] = b.turn[s];
  auto r = p.shapes;
  p.shapes = kept;
  p.settle();
  return r;
}

std::vector<BlendShape> Blend::added(double t) const {
  const Impl& p = *p_;
  for (auto& h : p.shapes) require(std::abs(h.t - t) > 1e-3 && (!p.closed || std::abs(std::abs(h.t - t) - 1) > 1e-3), "there is a shape there already");
  BlendShape n;  // as the blend is there now
  n.t = t;
  for (std::size_t s = 0; s < 2; ++s) n.bulge[s] = std::exp(p.bulge[s](t)), n.slide[s] = p.slide[s](t), n.turn[s] = p.turn[s](t);
  auto r = p.shapes;
  r.insert(std::upper_bound(r.begin(), r.end(), t, [](double x, const BlendShape& h) { return x < h.t; }), n);
  return r;
}

std::vector<BlendShape> Blend::removed(int shape) const {
  auto r = p_->shapes;
  require(shape >= 0 && shape < int(r.size()), "there is no such shape");
  require(r.size() > 1, "the last shape stays");
  r.erase(r.begin() + shape);
  return r;
}

}  // namespace ak::nurbs
