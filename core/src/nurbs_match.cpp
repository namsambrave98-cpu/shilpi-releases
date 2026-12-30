// Continuity between curves and surfaces: measuring it, and making it. See akriti/nurbs.hpp.
//
// Matching works on the derivatives at the edge. A surface leaving an edge of another one is
// written as the other surface run on past its edge, S(s, t) = B(-k(t) s, t). Its first rows of
// control points follow from the value and the first two derivatives across the edge, so position,
// tangent plane and curvature agree along the whole edge and not only at sample points. For an
// edge that is a side of the other surface this is exact; along a trim it is refined until it is
// within tolerance.
#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "nurbs_target.hpp"
#include "nurbs_joined.hpp"
#include "occt_util.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRep_Tool.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace ak::nurbs {

using occ::P;
using occ::toVec;

namespace {

constexpr double kDeg = 57.29577951308232;

void require(bool ok, const char* why) {
  if (!ok) throw GeometryError(why);
}

Continuity compare(const std::vector<std::pair<Local, Local>>& at) {
  Continuity r;
  double worst = -1;
  for (auto& [x, y] : at) {
    const double d = x.p.Distance(y.p);
    r.distance = std::max(r.distance, d);
    if (!x.ok || !y.ok) continue;
    double ang = x.n.Angle(y.n) * kDeg;
    const bool opposite = ang > 90;
    if (opposite) ang = 180 - ang;
    r.angle = std::max(r.angle, ang);
    const double k1 = x.k, k2 = opposite ? -y.k : y.k, dk = std::abs(k1 - k2);
    r.curvature = std::max(r.curvature, dk);
    if (dk > 1e-7) r.curvatureRatio = std::max(r.curvatureRatio, dk / std::max(1e-12, std::abs(k1) + std::abs(k2)));
    if (const double q = d * 1000 + ang; q > worst) worst = q, r.worst = toVec(x.p);
  }
  return r;
}

}  // namespace

// ---- measuring ----------------------------------------------------------------------------

std::string Continuity::grade(double dt, double at, double ct) const {
  if (distance > dt) return "not touching";
  if (angle > at) return "G0";
  return curvatureRatio > ct && curvature > 1e-6 ? "G1" : "G2";
}

Continuity edgeContinuity(const TopoDS_Shape& edgeA, const TopoDS_Shape& faceA, const TopoDS_Shape& edgeB, const TopoDS_Shape& faceB,
                          int samples) {
  require(!faceA.IsNull() && !faceB.IsNull(), "pick two surface edges");
  const EdgeOnFace a(oneEdge(edgeA), TopoDS::Face(faceA)), b(oneEdge(edgeB), TopoDS::Face(faceB));
  std::vector<std::pair<Local, Local>> at;
  for (int i = 0; i <= samples; ++i) {
    const Local x = a.at(a.a() + (a.b() - a.a()) * i / samples);
    at.push_back({x, b.at(nearestParameter(b.curve(), b.a(), b.b(), x.p))});
  }
  return compare(at);
}

namespace {
struct End {
  gp_Pnt p;
  gp_Vec t;     // leaving the curve, unit
  gp_Vec k;     // curvature vector
  gp_Vec d1, d2;  // derivatives into the curve
};
// The end of a spline curve nearest a point; the spline is turned so that end is its start.
bool turnToEnd(Spline& s, const Vec3& nearTo) {
  const Num a = s.cp.front(), b = s.cp.back();
  const gp_Pnt pa(a[0] / a[3], a[1] / a[3], a[2] / a[3]), pb(b[0] / b[3], b[1] / b[3], b[2] / b[3]);
  const bool atEnd = pb.Distance(P(nearTo)) < pa.Distance(P(nearTo));
  if (atEnd) s.reverse();
  return atEnd;
}
End endOf(const Spline& s) {
  const Num h = s.eval(s.a());
  const Spline ds = s.derivative();
  const Num d = ds.eval(s.a()), e = s.deg >= 2 ? ds.derivative().eval(s.a()) : Num(4, 0.0);
  End r;
  const double w = h[3];
  r.p = gp_Pnt(h[0] / w, h[1] / w, h[2] / w);
  r.d1 = euclid(h.data(), d.data());
  // S'' = (H'' - 2 w' S' - w'' S) / w
  r.d2 = gp_Vec((e[0] - 2 * d[3] * r.d1.X() - e[3] * r.p.X()) / w, (e[1] - 2 * d[3] * r.d1.Y() - e[3] * r.p.Y()) / w,
                (e[2] - 2 * d[3] * r.d1.Z() - e[3] * r.p.Z()) / w);
  const double v = r.d1.Magnitude();
  require(v > 1e-12, "the curve has no direction at that end");
  const gp_Vec in = r.d1 / v;
  r.t = in.Reversed();
  r.k = (r.d2 - in * r.d2.Dot(in)) / (v * v);
  return r;
}
Spline curveSpline(const TopoDS_Shape& s) {
  // A joined curve is judged by the piece at the end that is asked about.
  return fromCurve(curveNurbs(s));
}
}  // namespace

Continuity curveContinuity(const TopoDS_Shape& a, const Vec3& nearA, const TopoDS_Shape& b, const Vec3& nearB) {
  auto piece = [](const TopoDS_Shape& s, const Vec3& nearTo) {
    // Of a polycurve, the edge that ends nearest.
    TopoDS_Shape best = s;
    double d = 1e300;
    for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
      BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
      const double x = std::min(c.Value(c.FirstParameter()).Distance(P(nearTo)), c.Value(c.LastParameter()).Distance(P(nearTo)));
      if (x < d) d = x, best = e.Current();
    }
    return best;
  };
  Spline x = curveSpline(piece(a, nearA)), y = curveSpline(piece(b, nearB));
  turnToEnd(x, nearA);
  turnToEnd(y, nearB);
  const End p = endOf(x), q = endOf(y);
  Continuity r;
  r.distance = p.p.Distance(q.p);
  r.angle = p.t.Angle(q.t.Reversed()) * kDeg;
  r.curvature = (p.k - q.k).Magnitude();
  const double sum = p.k.Magnitude() + q.k.Magnitude();
  r.curvatureRatio = r.curvature > 1e-9 && sum > 0 ? r.curvature / sum : 0;
  r.worst = toVec(p.p);
  return r;
}

// ---- making it ----------------------------------------------------------------------------

namespace {
void addRoom(Spline& s, int rows) {
  // Control points come from cutting the longest span in two; the shape stays.
  while (s.n() < rows) {
    std::vector<double> x{s.a()};
    for (double k : s.interiorKnots()) x.push_back(k);
    x.push_back(s.b());
    std::size_t w = 0;
    for (std::size_t i = 0; i + 1 < x.size(); ++i)
      if (x[i + 1] - x[i] > (x[w + 1] - x[w]) * (1 + 1e-9)) w = i;
    s.insertKnot(0.5 * (x[w] + x[w + 1]));
  }
}

void setEnd(Spline& s, const gp_Pnt& p, const gp_Vec& dir, const gp_Vec& k, Match m, double speed = 1) {
  const End was = endOf(s);
  const double v0 = was.d1.Magnitude(), v = v0 * speed;
  const gp_Vec d1 = m >= Match::Tangency ? dir * v : was.d1;
  gp_Vec d2 = was.d2;
  if (m == Match::Curvature) d2 = k * (v * v) + dir * (was.d2.Dot(was.d1 / v0) * speed);
  const Num h = s.eval(s.a());
  const Spline ds = s.derivative();
  const Num d = ds.eval(s.a()), e = s.deg >= 2 ? ds.derivative().eval(s.a()) : Num(4, 0.0);
  const double w = h[3], w1 = d[3], w2 = e[3];
  auto up = [&](double S, double S1, double S2, std::size_t c, Start& r) {
    r.h[0][c] = w * S, r.h[1][c] = w * S1 + w1 * S, r.h[2][c] = w * S2 + 2 * w1 * S1 + w2 * S;
  };
  Start r{{Num(4), Num(4), Num(4)}};
  up(p.X(), d1.X(), d2.X(), 0, r), up(p.Y(), d1.Y(), d2.Y(), 1, r), up(p.Z(), d1.Z(), d2.Z(), 2, r);
  r.h[0][3] = w, r.h[1][3] = w1, r.h[2][3] = w2;
  Num r0, r1, r2;
  startRows(s.deg, s.t, r, r0, r1, r2);
  s.cp[0] = r0;
  if (m >= Match::Tangency) s.cp[1] = r1;
  if (m >= Match::Curvature) s.cp[2] = r2;
}
}  // namespace

TopoDS_Shape matchCurve(const TopoDS_Shape& a, const Vec3& nearA, const TopoDS_Shape& b, const Vec3& nearB, Match m, bool preserve,
                        bool average, TopoDS_Shape* bOut) {
  if (isJoined(a) || isJoined(b)) {
    // Joined curves: the piece at the end that is asked about changes, up to where the next one starts.
    auto last = [](const TopoDS_Shape& s, const Vec3& at, std::size_t& piece) {
      if (!isJoined(s)) return s;
      const Joined j(s);
      return curveShape(j.pieces[piece = j.endPiece(at)].c);
    };
    auto back = [](const TopoDS_Shape& s, std::size_t piece, const TopoDS_Shape& now) {
      if (!isJoined(s)) return now;
      Joined j(s);
      j.set(piece, now);
      return j.shape();
    };
    std::size_t ia = 0, ib = 0;
    TopoDS_Shape other;
    const TopoDS_Shape pa = last(a, nearA, ia), pb = last(b, nearB, ib);
    const TopoDS_Shape r = matchCurve(pa, nearA, pb, nearB, m, preserve, average, &other);
    if (average && bOut) *bOut = back(b, ib, other);
    return back(a, ia, r);
  }
  Spline x = fromCurve(curveNurbs(a)), y = fromCurve(curveNurbs(b));
  auto prepare = [&](Spline& s) {
    s.raiseDegreeTo(std::max(s.deg, int(m)));
    addRoom(s, int(m) + 1 + (preserve ? 3 : 1));
  };
  const bool rx = turnToEnd(x, nearA), ry = turnToEnd(y, nearB);
  prepare(x);
  const End p = endOf(x), q = endOf(y);
  if (!average) {
    // a carries on the way b leaves off.
    setEnd(x, q.p, q.t, q.k, m);
  } else {
    prepare(y);
    const gp_Pnt mid(0.5 * (p.p.XYZ() + q.p.XYZ()));
    gp_Vec dir = q.t - p.t;  // both leave towards each other
    require(m == Match::Position || dir.Magnitude() > 1e-9, "the two ends point the same way; there is no middle to meet in");
    if (dir.Magnitude() > 1e-9) dir.Normalize();
    gp_Vec k = (p.k + q.k) * 0.5;
    k -= dir * k.Dot(dir);
    setEnd(x, mid, dir, k, m);
    setEnd(y, mid, dir.Reversed(), k, m);
    if (ry) y.reverse();
    if (bOut) *bOut = curveShape(toCurve(y));
  }
  if (rx) x.reverse();
  return curveShape(toCurve(x));
}

TopoDS_Shape endBulge(const TopoDS_Shape& curve, const Vec3& nearTo, double factor) {
  require(factor > 0, "the bulge must be more than zero");
  if (isJoined(curve)) {
    Joined j(curve);
    const std::size_t i = j.endPiece(nearTo);
    j.set(i, endBulge(curveShape(j.pieces[i].c), nearTo, factor));
    return j.shape();
  }
  Spline s = fromCurve(curveNurbs(curve));
  const bool turned = turnToEnd(s, nearTo);
  s.raiseDegreeTo(std::max(s.deg, 2));
  addRoom(s, 6);
  const End e = endOf(s);
  setEnd(s, e.p, e.t.Reversed(), e.k, Match::Curvature, factor);
  if (turned) s.reverse();
  return curveShape(toCurve(s));
}

namespace {

// A surface seen from the side that changes, with room for the rows that move.
struct SideNet {
  TopoDS_Face face;
  int side = -1;
  Net n;
  Rows was;
  double v0 = 0, v1 = 1, weight = 0;
  SideNet(const TopoDS_Shape& s, const TopoDS_Edge& e, Match m, Match preserve, double tol, const char* why) {
    Handle(Geom_BSplineSurface) f;
    face = faceNurbs(s, f);
    side = sideOf(f, e, tol);
    require(side >= 0, why);
    n = fromSide(f, side);
    v0 = n.tv.front(), v1 = n.tv.back();
    if (n.u.deg < int(m) + 1) n.u.raiseDegreeTo(m == Match::Position ? n.u.deg : 3);
    addRoom(n.u, int(m) + 1 + int(preserve) + 1);
    was = rowsAt(n);
    for (auto& p : was.h0.cp) weight += p[3] / double(was.h0.cp.size());
  }
  gp_Pnt point(double t) const { return place(was.h0.eval(t)); }
  gp_Vec into(double t) const { return euclid(was.h0.eval(t).data(), was.h1.eval(t).data()); }
  double speed(double t) const { return into(t).Magnitude(); }
  bool closed() const { return point(0).Distance(point(1)) < 1e-7; }
  // The surface with other first rows; everything else stays as it is.
  TopoDS_Face with(const std::function<Start(double)>& start, bool exact, int degree, std::vector<double> knots, Match m, double goal) const {
    Spline v = n.v();
    v.setDomain(0, 1);
    v.raiseDegreeTo(std::min(std::max(v.deg, degree), 11));
    knots = mergeKnots(v.interiorKnots(), knots, 1e-9);
    std::vector<Fit> fit;
    for (int r = 0; r <= int(m); ++r)
      fit.push_back({[&, r](double x) {
                       Num q[3];
                       startRows(n.u.deg, n.u.t, start(x), q[0], q[1], q[2]);
                       return q[r];
                     },
                     exact});
    const std::vector<Spline> rows = fitRows(v.deg, knots, fit, goal);
    Spline same;  // the rows that stay, in the same knots
    same.deg = v.deg, same.t = clampedKnots(v.deg, 0, 1, knots), same.cp.assign(same.t.size() - std::size_t(v.deg) - 1, Num(1, 0.0));
    makeCompatible(v, same);
    v.setDomain(v0, v1);
    Net back;
    back.u = v, back.degV = n.u.deg, back.tv = n.u.t;
    Net out = back.transposed();
    for (int r = 0; r <= int(m); ++r) out.u.cp[std::size_t(r)] = flat(rows[std::size_t(r)]);
    return withSurface(face, backToSurface(out, side), false);
  }
};

// How the finished surface meets the edge it was brought to.
// `whole`: along all of that edge; else along the surface's own, which may be shorter.
Continuity meeting(const TopoDS_Edge& e, const TopoDS_Shape& f, const TopoDS_Face& result, bool whole) {
  BRepAdaptor_Curve c(e);
  const gp_Pnt q = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
  TopoDS_Edge joint;
  double best = 1e300;
  for (TopExp_Explorer x(result, TopAbs_EDGE); x.More(); x.Next()) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(x.Current()))) continue;
    double p0, p1;
    Handle(Geom_Curve) k = BRep_Tool::Curve(TopoDS::Edge(x.Current()), p0, p1);
    const double d = k->Value(nearestParameter(k, p0, p1, q)).Distance(q);
    if (d < best) best = d, joint = TopoDS::Edge(x.Current());
  }
  return whole ? edgeContinuity(e, f, joint, result) : edgeContinuity(joint, result, e, f);
}
void take(Continuity& r, const Continuity& k) {
  if (k.distance * 1000 + k.angle > r.distance * 1000 + r.angle) r.worst = k.worst;
  r.distance = std::max(r.distance, k.distance), r.angle = std::max(r.angle, k.angle);
  r.curvature = std::max(r.curvature, k.curvature), r.curvatureRatio = std::max(r.curvatureRatio, k.curvatureRatio);
}

}  // namespace

std::vector<EdgeOf> chainFrom(const EdgeOf& start, const std::vector<EdgeOf>& among, double tol, double degrees) {
  struct Tip {
    gp_Pnt p;
    gp_Vec d;  // leaving the edge
  };
  auto tip = [](const TopoDS_Shape& s, bool last) {
    BRepAdaptor_Curve c(oneEdge(s));
    Tip r;
    c.D1(last ? c.LastParameter() : c.FirstParameter(), r.p, r.d);
    if (!last) r.d.Reverse();
    return r;
  };
  std::vector<EdgeOf> r{start};
  std::vector<bool> used(among.size(), false);
  for (std::size_t i = 0; i < among.size(); ++i)
    used[i] = BRep_Tool::Degenerated(TopoDS::Edge(among[i].edge)) || among[i].edge.IsSame(start.edge);
  const Tip first = tip(start.edge, false);
  for (int way = 1; way >= 0; --way) {
    Tip at = tip(start.edge, way == 1);
    if (way == 1 && at.p.Distance(first.p) < tol) return r;  // closed on its own
    for (bool more = true; more;) {
      more = false;
      double best = degrees / kDeg;
      std::size_t pick = 0;
      bool other = false;
      for (std::size_t i = 0; i < among.size(); ++i) {
        if (used[i]) continue;
        for (bool last : {false, true}) {
          const Tip t = tip(among[i].edge, last);
          if (t.p.Distance(at.p) > tol || t.d.Magnitude() < 1e-12 || at.d.Magnitude() < 1e-12) continue;
          if (const double a = t.d.Reversed().Angle(at.d); a < best) best = a, pick = i, other = !last, more = true;
        }
      }
      if (!more) break;
      used[pick] = true;
      if (way == 1) r.push_back(among[pick]);
      else r.insert(r.begin(), among[pick]);
      at = tip(among[pick].edge, other);
      if (way == 1 && at.p.Distance(first.p) < tol) return r;  // all the way round
    }
  }
  return r;
}

Matched matchSurface(const TopoDS_Shape& a, const TopoDS_Shape& edgeA, const std::vector<EdgeOf>& chain, const MatchOptions& o) {
  const Match m = o.continuity;
  require(!chain.empty(), "pick an edge to match");
  const bool curve = chain[0].face.IsNull();
  require(!curve || m == Match::Position, "a free curve can only be matched in position; pick a surface edge");
  const double size = std::max(1.0, geom::boundingBox(a).diagonal()), goal = std::max(1e-6, 5e-8 * size);
  const SideNet s(a, oneEdge(edgeA), m, o.preserveOtherEnd, 1e-5 * size, "pick an untrimmed edge of the surface to change (a whole side of it)");

  auto target = targetOf(chain, 1e-6 * size);
  const bool closed = s.closed();
  require(closed == (target->point(0).Distance(target->point(1)) < 1e-7), "a closed edge cannot be matched to an open one");
  auto edge = [&](double t) { return s.point(t); };
  target->align(edge, closed);
  auto* st = dynamic_cast<SideTarget*>(target.get());
  if (o.closestPoints && !closed) {
    require(!o.average, "averaging goes end to end; turn ClosestPoints or Average off");
    Target* g = target.get();
    std::vector<double> x;
    for (int i = 0; i <= 32; ++i) x.push_back(g->nearest(edge(i / 32.0)));
    for (std::size_t i = 0; i + 1 < x.size(); ++i)
      require((x[i + 1] - x[i]) * (x.back() - x.front()) > 1e-9, "the edge reaches past the ends of the target, or turns back beside it; match it end to end");
    target->pace = [g, edge](double t) { return g->nearest(edge(t)); };
  }
  // The surface keeps the speed it has across the edge, so its isocurves stay evenly spaced.
  target->speed0 = s.speed(0), target->speed1 = s.speed(1);
  const double mid = s.speed(0.5);
  if (target->speed0 < 1e-3 * mid) target->speed0 = mid;
  if (target->speed1 < 1e-3 * mid) target->speed1 = mid;
  if (o.isocurves == Isocurves::Preserve || o.isocurves == Isocurves::Perpendicular) {
    const Target* g = target.get();
    const bool keep = o.isocurves == Isocurves::Preserve;
    target->cross = [&s, g, keep](double t) {
      Cross c;
      c.speed = g->speed(t);
      if (keep) return c.toward = s.into(t), c;
      // Square to the edge: the part of the usual direction that does not run along it.
      const double e = 1e-5, t0 = std::max(0.0, t - e), t1 = std::min(1.0, t + e);
      gp_Vec along(g->point(t0), g->point(t1));
      Cross plain;
      const Start b = g->straight(t);
      gp_Vec w = euclid(b.h[0].data(), b.h[1].data());
      if (along.Magnitude() > 1e-12) along.Normalize(), w -= along * w.Dot(along);
      return c.toward = w, c;
    };
  }
  target->weight = s.weight;
  if (st) {
    target->weight = 1;
    st->settle();
    double wb = 0;
    for (int i = 0; i <= 8; ++i) wb += target->at(i / 8.0).h[0][3] / 9;
    target->weight = s.weight / wb;
  }
  int degree = target->degree;
  if (st && st->varying()) degree += int(m);
  Matched r;
  if (!o.average) {
    const int d = std::max(degree, s.n.degV);
    const TopoDS_Face f = s.with([&](double t) { return target->at(t); }, target->isExact(), degree, target->knotsFor(d), m, goal);
    r.surface = f;
    if (!curve)
      for (auto& e : chain) take(r.reached, meeting(oneEdge(e.edge), e.face, f, !target->pace));
    return r;
  }

  // Averaging: halfway between the surface as it runs into its edge and the other one carried on
  // across. Both then take their first rows from that one family of curves, each on its side.
  require(!curve && chain.size() == 1 && st, "Average needs an untrimmed edge of a single surface to match");
  const SideNet q(chain[0].face, oneEdge(chain[0].edge), m, o.preserveOtherEnd, 1e-5 * size, "Average needs an untrimmed edge to match");
  st->cross = nullptr;
  const double k = 0.5 * (st->k0 + st->k1);
  st->k0 = st->k1 = k;
  auto half = [&](double t) {
    Start h = target->at(t);
    const Num own[3] = {s.was.h0.eval(t), s.was.h1.eval(t), s.was.h2.eval(t)};
    for (std::size_t i = 0; i < 3; ++i)
      for (std::size_t c = 0; c < 4; ++c) h.h[i][c] = 0.5 * (h.h[i][c] + own[i][c]);
    return h;
  };
  const bool exact = target->isExact();
  const int d = std::max(target->degree, s.n.degV);
  Spline mine = s.was.h0;
  const std::vector<double> theirs = target->knotsFor(d);
  const TopoDS_Face f = s.with(half, exact, d, theirs, m, goal);
  std::vector<double> back;  // this surface's knots along the edge, as the other one counts them
  mine.raiseDegreeTo(d);
  for (double t : mine.interiorKnots())
    if (const double x = target->xOf(t); x > 1e-9 && x < 1 - 1e-9) back.push_back(x);
  if (target->shift != 0) back.insert(back.end(), std::size_t(d), target->xOf(target->flip ? 1 : 0));
  std::sort(back.begin(), back.end());
  const TopoDS_Face e = q.with(
      [&](double x) {
        Start h = half(target->tOf(x));
        const double w = 1 / target->weight;
        for (std::size_t c = 0; c < 4; ++c) h.h[0][c] *= w, h.h[1][c] *= -w / k, h.h[2][c] *= w / (k * k);
        return h;
      },
      exact, d, back, m, goal);
  r.surface = f, r.other = e;
  // Measured between the two new surfaces, along the edge they share.
  const gp_Pnt at = place(half(0.5).h[0]);
  TopoDS_Edge joint;
  double best = 1e300;
  for (TopExp_Explorer x(e, TopAbs_EDGE); x.More(); x.Next()) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(x.Current()))) continue;
    double p0, p1;
    Handle(Geom_Curve) c = BRep_Tool::Curve(TopoDS::Edge(x.Current()), p0, p1);
    if (const double g = c->Value(nearestParameter(c, p0, p1, at)).Distance(at); g < best) best = g, joint = TopoDS::Edge(x.Current());
  }
  r.reached = meeting(joint, e, f, true);
  return r;
}

TopoDS_Shape matchNeighbours(const TopoDS_Shape& made, const std::vector<EdgeOf>& neighbours, Match level, int* matched, Continuity* worst,
                             std::string* why) {
  int faces = 0;
  for (TopExp_Explorer f(made, TopAbs_FACE); f.More(); f.Next()) ++faces;
  if (faces != 1) {
    *why = "only a result of one surface can be matched; this one has " + std::to_string(faces);
    return made;
  }
  auto away = [](const TopoDS_Edge& from, const TopoDS_Shape& to) {   // the farthest of some points of one edge from the other
    const BRepAdaptor_Curve c(from);
    double far = 0;
    for (int i = 0; i <= 8; ++i) {
      const gp_Pnt p = c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / 8.0);
      far = std::max(far, geom::distance(to, geom::point({p.X(), p.Y(), p.Z()}).shape));
    }
    return far;
  };
  TopoDS_Shape now = made;
  std::vector<EdgeOf> done;
  for (const EdgeOf& n : neighbours) {
    if (n.face.IsNull() || n.edge.IsNull()) continue;
    const double tol = std::max(0.001, 0.01 * geom::boundingBox(n.edge).diagonal());
    TopoDS_Edge side;
    double best = tol;
    for (TopExp_Explorer e(now, TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge s = TopoDS::Edge(e.Current());
      if (BRep_Tool::Degenerated(s)) continue;
      if (const double d = std::max(away(s, n.edge), away(TopoDS::Edge(n.edge), s)); d < best) best = d, side = s;
    }
    if (side.IsNull()) {
      *why = "a surface edge picked is not a whole side of the result";
      continue;
    }
    MatchOptions o;
    o.continuity = level;
    o.preserveOtherEnd = done.empty() ? Match::Position : level;   // what was matched across stays matched
    try {
      now = matchSurface(now, side, {n}, o).surface;
      done.push_back(n);
    } catch (const GeometryError& e) {
      *why = e.what();
    }
  }
  // Measured at the end: a later side may have moved an earlier one.
  for (const EdgeOf& n : done)
    for (TopExp_Explorer e(now, TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge s = TopoDS::Edge(e.Current());
      if (BRep_Tool::Degenerated(s) || away(s, n.edge) > std::max(0.001, 0.01 * geom::boundingBox(n.edge).diagonal())) continue;
      TopExp_Explorer f(now, TopAbs_FACE);
      const Continuity k = edgeContinuity(s, f.Current(), n.edge, n.face);
      if (!*matched) *worst = k;
      else
        worst->distance = std::max(worst->distance, k.distance), worst->angle = std::max(worst->angle, k.angle),
        worst->curvature = std::max(worst->curvature, k.curvature), worst->curvatureRatio = std::max(worst->curvatureRatio, k.curvatureRatio);
      ++*matched;
      break;
    }
  return now;
}

TopoDS_Shape mergeSurfaces(const TopoDS_Shape& a, const TopoDS_Shape& b, bool smooth, double tol) {
  Handle(Geom_BSplineSurface) sa, sb;
  const TopoDS_Face fa = faceNurbs(a, sa), fb = faceNurbs(b, sb);
  require(untrimmed(fa) && untrimmed(fb), "both surfaces must be untrimmed; Untrim or ShrinkTrimmedSrf them first");
  int ia = -1, ib = -1;
  for (TopExp_Explorer e(fa, TopAbs_EDGE); e.More() && ia < 0; e.Next()) {
    if (BRep_Tool::Degenerated(TopoDS::Edge(e.Current()))) continue;
    ib = sideOf(sb, TopoDS::Edge(e.Current()), tol);
    if (ib >= 0) ia = sideOf(sa, TopoDS::Edge(e.Current()), tol);
  }
  require(ia >= 0 && ib >= 0, "the two surfaces must share a whole untrimmed edge");
  Net x = fromSide(sa, ia), y = fromSide(sb, ib);
  x.u.reverse();  // the joint is at the end of a and the start of b
  Net xv = x.transposed(), yv = y.transposed();
  const double v0 = xv.u.a(), v1 = xv.u.b();
  // Run b along the joint the same way, with the same degree and knots.
  auto end = [](const Net& n, int row, bool last) {
    const Num& r = n.u.cp[std::size_t(row)];
    const std::size_t k = last ? r.size() - 4 : 0;
    return gp_Pnt(r[k] / r[k + 3], r[k + 1] / r[k + 3], r[k + 2] / r[k + 3]);
  };
  if (end(x, x.nu() - 1, false).Distance(end(y, 0, false)) > end(x, x.nu() - 1, false).Distance(end(y, 0, true))) yv.u.reverse();
  xv.u.setDomain(0, 1), yv.u.setDomain(0, 1);
  makeCompatible(xv.u, yv.u);
  xv.u.setDomain(v0, v1), yv.u.setDomain(v0, v1);
  x = xv.transposed(), y = yv.transposed();
  const int d = std::max(x.u.deg, y.u.deg);
  x.u.raiseDegreeTo(d), y.u.raiseDegreeTo(d);
  Num &ra = x.u.cp.back(), &rb = y.u.cp.front();
  double wa = 0, wb = 0;
  for (std::size_t j = 3; j < ra.size(); j += 4) wa += ra[j], wb += rb[j];
  for (auto& r : y.u.cp)
    for (double& q : r) q *= wa / wb;
  double gap = 0;
  for (std::size_t j = 0; j < ra.size(); j += 4) {
    gap = std::max(gap, gp_Pnt(ra[j] / ra[j + 3], ra[j + 1] / ra[j + 3], ra[j + 2] / ra[j + 3])
                            .Distance(gp_Pnt(rb[j] / rb[j + 3], rb[j + 1] / rb[j + 3], rb[j + 2] / rb[j + 3])));
    if (std::abs(ra[j + 3] - rb[j + 3]) > 1e-9 * ra[j + 3]) gap = std::max(gap, 2 * tol);
  }
  require(gap <= std::max(tol, 1e-9), "the shared edge is divided differently on the two surfaces; Rebuild one of them first");
  for (std::size_t j = 0; j < ra.size(); ++j) ra[j] = 0.5 * (ra[j] + rb[j]);
  // Give b the speed across the joint that a has.
  const Num da = x.u.derivative().cp.back(), db = y.u.derivative().cp.front();
  double ab = 0, bb = 0;
  for (std::size_t j = 0; j < da.size(); ++j) ab += da[j] * db[j], bb += db[j] * db[j];
  const double c = ab > 1e-12 * bb ? bb / ab : 1;
  const double joint = x.u.b();
  y.u.setDomain(joint, joint + (y.u.b() - y.u.a()) * c);
  Net n;
  n.degV = x.degV, n.tv = x.tv;
  n.u.deg = d;
  std::vector<double> in = x.u.interiorKnots();
  in.insert(in.end(), std::size_t(d), joint);
  for (double k : y.u.interiorKnots()) in.push_back(k);
  n.u.t = clampedKnots(d, x.u.a(), y.u.b(), in);
  n.u.cp = x.u.cp;
  n.u.cp.insert(n.u.cp.end(), y.u.cp.begin() + 1, y.u.cp.end());
  Handle(Geom_BSplineSurface) s = toSurface(n);
  // Take the repeated knots at the joint out: all of them where the two already run on smoothly,
  // and with `smooth` also where they do not.
  int k = 1;
  for (int i = 1; i <= s->NbUKnots(); ++i)
    if (std::abs(s->UKnot(i) - joint) < std::abs(s->UKnot(k) - joint)) k = i;
  while (s->UMultiplicity(k) > 0) {
    const int mult = s->UMultiplicity(k);
    const double allow = smooth && mult > 1 ? 1e30 : 1e-7;
    if (!s->RemoveUKnot(k, mult - 1, allow) || mult == 1) break;
  }
  BRepBuilderAPI_MakeFace mk(s, Precision::Confusion());
  require(mk.IsDone(), "the merged surface came out degenerate");
  TopoDS_Face r = mk.Face();
  // Face the same way as the first surface.
  const gp_Pnt2d ua = [&] { double p, q, u, v; sa->Bounds(p, q, u, v); return gp_Pnt2d(0.5 * (p + q), 0.5 * (u + v)); }();
  GeomLProp_SLProps na(sa, ua.X(), ua.Y(), 1, 1e-12);
  const gp_Pnt2d um = nearestParameters(s, na.Value());
  GeomLProp_SLProps nm(s, um.X(), um.Y(), 1, 1e-12);
  bool flip = fa.Orientation() == TopAbs_REVERSED;
  if (na.IsNormalDefined() && nm.IsNormalDefined() && na.Normal().Dot(nm.Normal()) < 0) flip = !flip;
  if (flip) r.Reverse();
  return r;
}

}  // namespace ak::nurbs
