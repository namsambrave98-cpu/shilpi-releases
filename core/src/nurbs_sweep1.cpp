// Sweep1: sections carried along one rail. See akriti/nurbs.hpp.
//
// The rail is cut at its corners. Along each piece a frame travels with it, and each control point of
// the section keeps its place in that frame, so it draws a row along the rail. At a corner the rows
// are lengthened or shortened to end on the plane halfway between the two directions (a mitre).
// Between several sections the places in the frame change smoothly.
#include <Geom_Surface.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS.hxx>
#include <TopExp_Explorer.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_skin.hpp"
#include "nurbs_target.hpp"
#include "nurbs_through.hpp"

#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>

namespace ak::nurbs {

namespace {
void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}
using Curve = Handle(Geom_BSplineCurve);

struct Frame {
  gp_Pnt o;
  gp_Vec x, y, z;  // z runs along the rail; all unit
};
gp_Vec squared(const gp_Vec& z, gp_Vec x) {
  x -= z * x.Dot(z);
  if (x.Magnitude() < 1e-9) x = std::abs(z.Z()) < 0.9 ? gp_Vec(0, 0, 1).Crossed(z) : gp_Vec(1, 0, 0).Crossed(z);
  return x.Normalized();
}
// One step of a frame that does not spin (two reflections).
gp_Vec carried(const gp_Pnt& p, const gp_Vec& z, const gp_Vec& x, const gp_Pnt& q, const gp_Vec& z2) {
  const gp_Vec v(p, q);
  const double c = v.SquareMagnitude();
  if (c < 1e-24) return squared(z2, x);
  const gp_Vec xl = x - v * (2 / c * v.Dot(x)), zl = z - v * (2 / c * v.Dot(z)), w = z2 - zl;
  const double d = w.SquareMagnitude();
  return squared(z2, d > 1e-24 ? xl - w * (2 / d * w.Dot(xl)) : xl);
}
gp_Vec turnedOver(const gp_Vec& x, const gp_Vec& from, const gp_Vec& to) {  // the smallest turn that takes `from` to `to`
  const gp_Vec axis = from.Crossed(to);
  if (axis.Magnitude() < 1e-12) return squared(to, x);
  gp_Vec r = x;
  r.Rotate(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(axis)), from.Angle(to));
  return squared(to, r);
}

struct Piece {
  Curve c;
  double a = 0, b = 1;
  std::vector<double> t;
  std::vector<gp_Vec> x;  // the frame's side direction at each t
  gp_Pnt at(double u) const { return c->Value(std::clamp(u, a, b)); }
  gp_Vec speed(double u) const {
    gp_Pnt p;
    gp_Vec d;
    c->D1(std::clamp(u, a, b), p, d);
    for (double e = 1e-6; d.Magnitude() < 1e-12 && e < 0.1; e *= 10) c->D1(u < 0.5 * (a + b) ? a + e * (b - a) : b - e * (b - a), p, d);
    require(d.Magnitude() > 1e-12, "the rail has no direction at one of its points");
    return d;
  }
  gp_Vec along(double u) const { return speed(u).Normalized(); }
};

struct Rail {
  std::vector<Piece> p;
  bool closed = false, upright = false;
  gp_Vec up;
  double spin = 0;  // over the whole closed rail, so that the end meets the start
  std::vector<TopoDS_Face> beside;  // surfaces the sections stay square to (AlignWithSurface)

  // Which way the surface beside the rail faces at a place.
  gp_Vec facing(const gp_Pnt& q) const {
    double least = 1e300;
    gp_Vec out(0, 0, 1);
    for (const TopoDS_Face& f : beside) {
      const Handle(Geom_Surface) g = BRep_Tool::Surface(f);
      GeomAPI_ProjectPointOnSurf on(q, g);
      if (!on.NbPoints() || on.LowerDistance() >= least) continue;
      double u, v;
      on.LowerDistanceParameters(u, v);
      gp_Pnt at;
      gp_Vec du, dv;
      g->D1(u, v, at, du, dv);
      gp_Vec n = du.Crossed(dv);
      if (n.Magnitude() < 1e-12) continue;
      if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
      least = on.LowerDistance(), out = n.Normalized();
    }
    return out;
  }

  explicit Rail(const Curve& whole, bool roadlike, const gp_Vec& upIn) : closed(isClosedCurve(whole)), upright(roadlike), up(upIn) {
    std::vector<double> cut{whole->FirstParameter()};
    for (int i = 2; i < whole->NbKnots(); ++i) {
      if (whole->Multiplicity(i) < whole->Degree()) continue;
      gp_Pnt q;
      gp_Vec l, r;
      whole->LocalD1(whole->Knot(i), i - 1, i, q, l), whole->LocalD1(whole->Knot(i), i, i + 1, q, r);
      if (l.Magnitude() > 1e-12 && r.Magnitude() > 1e-12 && l.Angle(r) > 2e-3) cut.push_back(whole->Knot(i));
    }
    cut.push_back(whole->LastParameter());
    gp_Vec x;
    for (std::size_t i = 0; i + 1 < cut.size(); ++i) {
      Piece s;
      s.c = Handle(Geom_BSplineCurve)::DownCast(whole->Copy());
      s.a = cut[i], s.b = cut[i + 1];
      if (cut.size() > 2) s.c->Segment(s.a, s.b);
      const int n = std::max(120, 16 * s.c->NbKnots());
      for (int k = 0; k <= n; ++k) s.t.push_back(s.a + (s.b - s.a) * k / n);
      x = i ? turnedOver(x, p.back().along(p.back().b), s.along(s.a)) : squared(s.along(s.a), std::abs(s.along(s.a).Dot(up)) < 0.95 ? up.Crossed(s.along(s.a)) : gp_Vec(1, 0.1, 0));
      s.x.push_back(x);
      for (int k = 1; k <= n; ++k) x = carried(s.at(s.t[std::size_t(k - 1)]), s.along(s.t[std::size_t(k - 1)]), x, s.at(s.t[std::size_t(k)]), s.along(s.t[std::size_t(k)])), s.x.push_back(x);
      p.push_back(s);
    }
    if (closed && !upright) {
      const gp_Vec z0 = p[0].along(p[0].a), back = turnedOver(x, p.back().along(p.back().b), z0);
      spin = back.AngleWithRef(p[0].x[0], z0);
      if (std::abs(spin) < 1e-9) spin = 0;
    }
  }
  double a() const { return p.front().a; }
  double b() const { return p.back().b; }
  std::size_t pieceAt(double u) const {
    std::size_t i = 0;
    while (i + 1 < p.size() && u >= p[i].b) ++i;
    return i;
  }
  // Past the ends of a piece its frame goes straight on.
  Frame at(std::size_t i, double u) const {
    const Piece& s = p[i];
    const double v = std::clamp(u, s.a, s.b);
    Frame f;
    f.o = s.at(v);
    const gp_Vec d = s.speed(v);
    f.z = d.Normalized();
    if (!beside.empty()) {
      f.x = facing(f.o).Crossed(f.z);
      require(f.x.Magnitude() > 1e-3, "the rail runs straight out of the surface somewhere; turn AlignWithSurface off");
      f.x.Normalize();
    } else if (upright) {
      f.x = up.Crossed(f.z);
      require(f.x.Magnitude() > 1e-3, "the rail runs straight up somewhere; use Frame=Freeform");
      f.x.Normalize();
    } else {
      const std::size_t k = std::min(std::size_t((v - s.a) / (s.b - s.a) * double(s.t.size() - 1)), s.t.size() - 2);
      f.x = carried(s.at(s.t[k]), s.along(s.t[k]), s.x[k], f.o, f.z);
      if (spin != 0) f.x.Rotate(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(f.z)), spin * (v - a()) / (b() - a()));
    }
    f.y = f.z.Crossed(f.x);
    if (u != v) f.o.Translate(d * (u - v));
    return f;
  }
};

// Where on the rail a section stands: where its plane cuts the rail, else the place nearest to it.
double standing(const Curve& rail, const Curve& s) {
  constexpr int N = 60, M = 400;
  const double a = rail->FirstParameter(), b = rail->LastParameter();
  std::vector<gp_Pnt> p;
  gp_XYZ mid(0, 0, 0);
  for (int i = 0; i <= N; ++i) p.push_back(s->Value(s->FirstParameter() + (s->LastParameter() - s->FirstParameter()) * i / N)), mid += p.back().XYZ() / (N + 1);
  gp_Vec n(0, 0, 0);
  double size = 0, off = 0, cut = 1e300, there = a;
  for (int i = 0; i <= N; ++i) n += gp_Vec(p[std::size_t(i)].XYZ() - mid).Crossed(gp_Vec(p[std::size_t((i + 1) % (N + 1))].XYZ() - mid)), size = std::max(size, (p[std::size_t(i)].XYZ() - mid).Modulus());
  if (n.Magnitude() > 1e-6 * size * size) {
    n.Normalize();
    for (auto& q : p) off = std::max(off, std::abs(gp_Vec(q.XYZ() - mid).Dot(n)));
    auto f = [&](double u) { return gp_Vec(rail->Value(u).XYZ() - mid).Dot(n); };
    double best = 1e300, where = a;
    auto offer = [&](double u) {
      gp_Pnt q;
      gp_Vec d;
      rail->D1(u, q, d);
      if (d.Magnitude() < 1e-12 || std::abs(d.Normalized().Dot(n)) < 0.2) return;
      double gap = q.Distance(gp_Pnt(mid));
      for (auto& x : p) gap = std::min(gap, q.Distance(x));
      if (gap < best) best = gap, where = u;
    };
    if (off < 1e-3 * size) {
      if (std::abs(f(a)) < 1e-3 * size) offer(a);
      if (std::abs(f(b)) < 1e-3 * size) offer(b);
      for (int i = 0; i < M; ++i) {
        double lo = a + (b - a) * i / M, hi = a + (b - a) * (i + 1) / M;
        const double fl = f(lo), fh = f(hi);
        if ((fl > 0) == (fh > 0)) continue;
        for (int k = 0; k < 60; ++k) ((f(0.5 * (lo + hi)) > 0) == (fl > 0) ? lo : hi) = 0.5 * (lo + hi);
        offer(0.5 * (lo + hi));
      }
      cut = best, there = where;
    }
  }
  double best = 1e300, where = a;
  for (auto& q : p) {
    const double u = nearestParameter(rail, a, b, q), d = rail->Value(u).Distance(q);
    if (d < best - 1e-9) best = d, where = u;
  }
  // Where the plane only meets a far part of the rail, the section does not stand there.
  return cut <= best + size ? there : where;
}
}  // namespace

TopoDS_Shape sweepOneRail(const TopoDS_Shape& railIn, const std::vector<TopoDS_Shape>& sections, const SweepOptions& o, double tol) {
  require(!sections.empty(), "pick at least one cross-section curve");
  Curve whole = wholeCurve(railIn);
  struct Stand {
    double u;
    Curve c;
  };
  std::vector<Stand> at;
  for (auto& s : sections) {
    const Curve c = wholeCurve(s);
    at.push_back({standing(whole, c), c});
  }
  const bool round = isClosedCurve(whole);
  require(o.tips.empty() || !round, "a sweep can come to a point only along an open rail");
  for (const Vec3& tip : o.tips) {   // a point is a section of no size; it has no curve here
    const gp_Pnt p(tip.x, tip.y, tip.z);
    const bool start = p.Distance(whole->Value(whole->FirstParameter())) < p.Distance(whole->Value(whole->LastParameter()));
    at.push_back({start ? whole->FirstParameter() : whole->LastParameter(), Curve()});
  }
  const gp_Vec up(o.up.x, o.up.y, o.up.z);
  auto order = [&] { std::stable_sort(at.begin(), at.end(), [](const Stand& x, const Stand& y) { return x.u < y.u; }); };
  order();
  if (round) {  // it starts where the first section stands
    std::vector<gp_Pnt> p;
    for (auto& s : at) p.push_back(whole->Value(s.u));
    const double range = whole->LastParameter() - whole->FirstParameter();
    if (at[0].u - whole->FirstParameter() > 1e-7 * range && whole->LastParameter() - at[0].u > 1e-7 * range) whole = curveNurbs(moveSeam(curveShape(whole), {p[0].X(), p[0].Y(), p[0].Z()}));
    for (std::size_t i = 0; i < at.size(); ++i) at[i].u = i ? nearestParameter(whole, whole->FirstParameter(), whole->LastParameter(), p[i]) : whole->FirstParameter();
    order();
  }
  bool endless = round && (at.size() == 1 || o.closed);
  if (round && !endless) {
    whole->Segment(at.front().u, at.back().u);  // from the first section to the last
  }
  Spline line = fromCurve(whole);
  line.setDomain(0, 1);
  {
    const double a = whole->FirstParameter(), b = whole->LastParameter();
    for (auto& s : at) s.u = std::clamp((s.u - a) / (b - a), 0.0, 1.0);
  }
  whole = toCurve(line);
  Rail rail(whole, o.roadlike, up);
  for (const TopoDS_Shape& s : o.align)
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) rail.beside.push_back(TopoDS::Face(e.Current()));
  if (!rail.beside.empty()) rail.spin = 0;
  for (std::size_t i = 0; i + 1 < at.size(); ++i) require(at[i + 1].u - at[i].u > 1e-6, "two cross sections stand at the same place of the rail");

  // The sections as the travelling frame sees them.
  std::vector<Curve> seen;
  for (auto& s : at) {
    if (s.c.IsNull()) continue;
    const Frame f = rail.at(rail.pieceAt(s.u), s.u);
    gp_Trsf t;
    t.SetTransformation(gp_Ax3(f.o, gp_Dir(f.z), gp_Dir(f.x)));
    s.c->Transform(t);
    seen.push_back(s.c);
  }
  if (!o.asDrawn) lineUp(seen);
  for (auto& c : seen) require(isClosedCurve(c) == isClosedCurve(seen[0]), "use only open curves or only closed curves, not both");
  std::vector<Spline> local = compatible(seen);
  if (!o.tips.empty()) {   // each tip takes its place among the sections, made up like them
    std::vector<Spline> every;
    std::size_t next = 0;
    for (auto& s : at) {
      if (!s.c.IsNull()) {
        every.push_back(local[next++]);
        continue;
      }
      const Frame f = rail.at(rail.pieceAt(s.u), s.u);
      const Vec3* tip = nullptr;
      for (const Vec3& q : o.tips)
        if (const bool start = gp_Pnt(q.x, q.y, q.z).Distance(rail.at(rail.pieceAt(0), 0).o) < gp_Pnt(q.x, q.y, q.z).Distance(rail.at(rail.pieceAt(1), 1).o);
            start == (s.u < 0.5))
          tip = &q;
      require(tip, "a sweep can come to one point at each end");
      const gp_Vec d(f.o, gp_Pnt(tip->x, tip->y, tip->z));
      Spline point = local[0];
      for (auto& c : point.cp) c = {d.Dot(gp_Vec(f.x)) * c[3], d.Dot(gp_Vec(f.y)) * c[3], d.Dot(gp_Vec(f.z)) * c[3], c[3]};
      every.push_back(point);
    }
    local = every;
  }
  const std::size_t n = local[0].cp.size();
  Num places;
  std::vector<std::size_t> which;
  for (std::size_t i = 0; i < at.size(); ++i) places.push_back(at[i].u), which.push_back(i);
  Spline mix;  // what each section adds at a place of the rail
  if (at.size() == 1) {
    mix.deg = 0;
  } else if (endless) {
    places[0] = 0, places.push_back(1);
    const Through th(places, true);
    mix.deg = th.deg, mix.t = th.t, mix.cp = th.m;
    for (auto& c : mix.cp) c.pop_back();
  } else {
    // Outside the outermost sections the shape stays the same.
    if (places.front() > 1e-6) places.insert(places.begin(), 0.0), which.insert(which.begin(), which.front());
    if (places.back() < 1 - 1e-6) places.push_back(1.0), which.push_back(which.back());
    places.front() = 0, places.back() = 1;
    const Through th(places, false);
    mix.deg = th.deg, mix.t = th.t;
    for (auto& c : th.m) {
      Num v(at.size(), 0.0);
      for (std::size_t i = 0; i < c.size(); ++i) v[which[i]] += c[i];
      mix.cp.push_back(v);
    }
  }
  auto localAt = [&](std::size_t j, double u) {  // across, up, along, weight
    if (mix.deg == 0) return local[0].cp[j];
    const Num w = mix.eval(std::clamp(u, 0.0, 1.0));
    Num r(4, 0.0);
    for (std::size_t i = 0; i < w.size(); ++i)
      for (std::size_t x = 0; x < 4; ++x) r[x] += w[i] * local[i].cp[j][x];
    return r;
  };
  auto spot = [&](std::size_t k, double u, const Num& l) {
    const Frame f = rail.at(k, u);
    return f.o.Translated((f.x * l[0] + f.y * l[1] + f.z * l[2]) / l[3]);
  };

  // Where each row of a piece begins and ends: at a corner, on the plane halfway round it.
  const std::size_t pieces = rail.p.size();
  std::vector<std::vector<std::array<double, 2>>> run(pieces, std::vector<std::array<double, 2>>(n));
  std::vector<std::vector<std::array<gp_Pnt, 2>>> ends(pieces, std::vector<std::array<gp_Pnt, 2>>(n));
  for (std::size_t k = 0; k < pieces; ++k)
    for (std::size_t j = 0; j < n; ++j) run[k][j] = {rail.p[k].a, rail.p[k].b};
  auto corner = [&](std::size_t k, std::size_t next) {
    const gp_Vec z = rail.p[k].along(rail.p[k].b), y = rail.p[next].along(rail.p[next].a);
    if (z.Angle(y) < 2e-3) return;
    require(z.Angle(y) < 2.9, "the rail turns back on itself at a corner");
    const gp_Vec m = (z + y).Normalized();
    const gp_Pnt o0 = rail.p[k].at(rail.p[k].b);
    for (std::size_t j = 0; j < n; ++j)
      for (int side = 0; side < 2; ++side) {
        const std::size_t w = side ? next : k;
        const Piece& s = rail.p[w];
        const double e = side ? s.a : s.b, step = 1e-6 * (s.b - s.a);
        const Num l = localAt(j, side && next < k ? 0 : e);
        auto f = [&](double u) { return gp_Vec(o0, spot(w, u, l)).Dot(m); };
        double u = e;
        for (int it = 0; it < 40; ++it) {
          const double v = f(u), slope = (f(u + step) - f(u - step)) / (2 * step);
          require(slope > 0, "the section is too wide for the bend beside a corner of the rail");
          const double d = std::clamp(v / slope, -0.5 * (s.b - s.a) - std::abs(u - e), 0.5 * (s.b - s.a));
          u -= d;
          if (std::abs(d) < 1e-13 * (s.b - s.a)) break;
        }
        run[w][j][std::size_t(1 - side)] = u;
      }
  };
  for (std::size_t k = 0; k + 1 < pieces; ++k) corner(k, k + 1);
  if (endless) corner(pieces - 1, 0);
  for (std::size_t k = 0; k < pieces; ++k)
    for (std::size_t j = 0; j < n; ++j) {
      require(run[k][j][1] - run[k][j][0] > 1e-6 * (rail.p[k].b - rail.p[k].a), "the corners of the rail are too close together for this section");
      ends[k][j] = {spot(k, run[k][j][0], localAt(j, rail.p[k].a)), spot(k, run[k][j][1], localAt(j, rail.p[k].b))};
    }

  // Rows, piece by piece, put end to end.
  auto trial = [&](int deg, bool whole1) {
    std::vector<Spline> all(n);
    double worst = 0;
    for (std::size_t k = 0; k < pieces; ++k) {
      const Piece& s = rail.p[k];
      const double a = s.a, b = s.b;
      std::vector<double> knots;
      auto take = [&](const Spline& q) {
        const auto in = q.interiorKnots();
        std::vector<double> out;
        for (std::size_t i = 0; i < in.size();) {
          std::size_t m = 0;
          while (i + m < in.size() && std::abs(in[i + m] - in[i]) < 1e-12) ++m;
          const double x = (in[i] - a) / (b - a);
          if (x > 1e-9 && x < 1 - 1e-9) out.insert(out.end(), std::size_t(std::clamp(int(m) + deg - q.deg, 1, deg)), x);
          i += m;
        }
        knots = mergeKnots(knots, out, 1e-9);
      };
      take(line);
      if (mix.deg > 0) take(mix);
      auto joint = [&](std::size_t j, int e) {  // both pieces end at one point
        const bool first = k == 0, last = k + 1 == pieces;
        if ((e == 0 && first && !endless) || (e == 1 && last && !endless)) return ends[k][j][std::size_t(e)];
        const std::size_t other = e ? (last ? 0 : k + 1) : (first ? pieces - 1 : k - 1);
        return gp_Pnt((ends[k][j][std::size_t(e)].XYZ() + ends[other][j][std::size_t(1 - e)].XYZ()) * 0.5);
      };
      std::vector<Fit> rows;
      for (std::size_t j = 0; j < n; ++j) {
        const gp_Vec d0(ends[k][j][0], joint(j, 0)), d1(ends[k][j][1], joint(j, 1));
        rows.push_back({[&, j, k, a, b, d0, d1](double x) {
                          const double u = a + (b - a) * x;
                          const Num l = localAt(j, u);
                          const double r0 = run[k][j][0], r1 = run[k][j][1];
                          const gp_Pnt p = spot(k, r0 == a && r1 == b ? u : r0 + (r1 - r0) * x, l).Translated(d0 * (1 - x) + d1 * x);
                          const double w = l[3] * line.eval(u)[3];
                          return Num{p.X() * w, p.Y() * w, p.Z() * w, w};
                        },
                        false});
      }
      std::vector<Spline> part;
      if (whole1) {  // as light as the rail itself, when that is exact
        const Num t = clampedKnots(deg, 0, 1, knots);
        for (auto& f : rows) {
          part.push_back(interpolate(deg, t, f.f));
          for (int i = 0; i <= 60; ++i) {
            const Num x = part.back().eval(i / 60.0), y = f.f(i / 60.0);
            for (std::size_t c = 0; c < 4; ++c) worst = std::max(worst, std::abs(x[c] - y[c]));
          }
        }
      } else {
        part = fitRows(deg, knots, rows, 0.5 * tol);
      }
      for (std::size_t j = 0; j < n; ++j) {
        Spline& r = all[j];
        const std::vector<double> in = part[j].interiorKnots();
        if (k == 0) r.deg = deg, r.t = Num(std::size_t(deg) + 1, 0.0);
        else r.t.insert(r.t.end(), std::size_t(deg), a);
        for (double x : in) r.t.push_back(a + (b - a) * x);
        r.cp.insert(r.cp.end(), part[j].cp.begin() + (k ? 1 : 0), part[j].cp.end());
      }
    }
    for (Spline& r : all) {
      r.t.insert(r.t.end(), std::size_t(deg) + 1, 1.0);
      if (endless) r.cp.back() = r.cp.front();
    }
    return std::pair{all, worst};
  };
  auto [rows, off] = trial(std::max({line.deg, mix.deg, 1}), true);
  if (off > 1e-7) rows = trial(std::min(11, std::max(line.deg, 3)), false).first;
  Net net;
  net.u.deg = local[0].deg, net.u.t = local[0].t;
  for (auto& s : rows) net.u.cp.push_back(flat(s));
  net.degV = rows[0].deg, net.tv = rows[0].t;
  return creasedSurface(net, tol);
}

}  // namespace ak::nurbs
