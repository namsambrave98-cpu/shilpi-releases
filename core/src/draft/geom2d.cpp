#include <akriti/draft/geom2d.hpp>

#include <algorithm>
#include <limits>
#include <numeric>

namespace ak::draft {

namespace {

constexpr double kInf = 1e300;

// One straight or circular piece. Arcs run from `a0` through `sweep` (signed).
struct Seg {
  bool arc = false;
  P2 a, b;
  P2 c;
  double r = 0, a0 = 0, sweep = 0;
  double t0 = 0, t1 = 1;            // parameters of the owning curve at the ends
  bool extLo = false, extHi = false;  // may run past the end
  P2 at(double u) const { return arc ? polar(c, a0 + sweep * u, r) : a + (b - a) * u; }
  Box2 box() const {
    Box2 x;
    x.add(a);
    x.add(b);
    if (arc)
      for (int k = 0; k < 4; ++k) {
        double q = k * kPi / 2, d = norm2pi(sweep >= 0 ? q - a0 : a0 - q);
        if (d <= std::fabs(sweep) + 1e-12) x.add(polar(c, q, r));
      }
    return x;
  }
};

Seg lineSeg(P2 a, P2 b, double t0 = 0, double t1 = 1) {
  Seg s;
  s.a = a;
  s.b = b;
  s.t0 = t0;
  s.t1 = t1;
  return s;
}
Seg arcSeg(P2 c, double r, double a0, double sweep, double t0, double t1) {
  Seg s;
  s.arc = true;
  s.c = c;
  s.r = r;
  s.a0 = a0;
  s.sweep = sweep;
  s.a = polar(c, a0, r);
  s.b = polar(c, a0 + sweep, r);
  s.t0 = t0;
  s.t1 = t1;
  return s;
}
Seg bulgeSeg(P2 a, P2 b, double bulge, double t0, double t1) {
  double d = dist(a, b);
  if (std::fabs(bulge) < 1e-12 || d < 1e-14) return lineSeg(a, b, t0, t1);
  double sweep = 4 * std::atan(bulge);
  double r = d * (1 + bulge * bulge) / (4 * std::fabs(bulge));
  P2 m = (a + b) * 0.5;
  double h = d * (1 - bulge * bulge) / (4 * bulge);  // signed, centre is on the left for anticlockwise arcs under 180
  P2 c = m + (b - a).unit().perp() * h;
  Seg s = arcSeg(c, r, (a - c).angle(), sweep, t0, t1);
  s.a = a;
  s.b = b;
  return s;
}

int segCount(const Entity& e) { return int(e.v.size()) - (e.closed ? 0 : 1); }
Seg polySeg(const Entity& e, int i) {
  int n = int(e.v.size());
  return bulgeSeg(e.v[i].p, e.v[(i + 1) % n].p, e.v[i].bulge, i, i + 1);
}

// Spline by de Boor, rational when weights are given.
P2 splineAt(const Entity& e, double t, P2* deriv = nullptr) {
  const int p = e.degree, n = int(e.v.size()) - 1;
  if (n < p || int(e.knots.size()) < n + p + 2) return e.v.empty() ? P2{} : e.v.front().p;
  const auto& U = e.knots;
  t = std::clamp(t, U[p], U[n + 1]);
  int k = int(std::upper_bound(U.begin() + p, U.begin() + n + 1, t) - U.begin()) - 1;
  k = std::clamp(k, p, n);
  struct H { double x, y, w; };
  std::vector<H> d(p + 1);
  bool rat = e.weights.size() == e.v.size();
  for (int j = 0; j <= p; ++j) {
    double w = rat ? e.weights[k - p + j] : 1;
    P2 q = e.v[k - p + j].p;
    d[j] = {q.x * w, q.y * w, w};
  }
  H d1{}, d0{};
  double span = 0;
  for (int r = 1; r <= p; ++r) {
    if (r == p) d0 = d[p - 1], d1 = d[p], span = U[k + 1] - U[k];
    for (int j = p; j >= r; --j) {
      double den = U[j + 1 + k - r] - U[j + k - p];
      double al = den > 0 ? (t - U[j + k - p]) / den : 0;
      d[j] = {d[j - 1].x * (1 - al) + d[j].x * al, d[j - 1].y * (1 - al) + d[j].y * al, d[j - 1].w * (1 - al) + d[j].w * al};
    }
  }
  P2 c{d[p].x / d[p].w, d[p].y / d[p].w};
  if (deriv) {
    double f = span > 0 ? p / span : 0;
    double wx = (d1.x - d0.x) * f, wy = (d1.y - d0.y) * f, ww = (d1.w - d0.w) * f;
    *deriv = {(wx - ww * c.x) / d[p].w, (wy - ww * c.y) / d[p].w};
  }
  return c;
}

int sampleCount(const Entity& e) {
  if (e.type == EType::Ellipse) return std::max(8, int(std::ceil(96 * (e.a1 - e.a0) / (2 * kPi))));
  return std::clamp(int(e.v.size()) * 12, 24, 4000);
}

// The curve as exact pieces (or fine chords for ellipses and splines).
std::vector<Seg> segs(const Entity& e) {
  std::vector<Seg> out;
  switch (e.type) {
    case EType::Line: out.push_back(lineSeg(e.p(0), e.p(1))); out[0].extLo = out[0].extHi = false; break;
    case EType::XLine:
    case EType::Ray: out.push_back(lineSeg(e.p(0), e.p(1))); out[0].extHi = true; out[0].extLo = e.type == EType::XLine; break;
    case EType::Circle: out.push_back(arcSeg(e.p(), e.radius, 0, 2 * kPi, 0, 2 * kPi)); break;
    case EType::Arc: out.push_back(arcSeg(e.p(), e.radius, e.a0, e.a1 - e.a0, e.a0, e.a1)); break;
    case EType::Polyline: for (int i = 0; i < segCount(e); ++i) out.push_back(polySeg(e, i)); break;
    case EType::Ellipse:
    case EType::Spline: {
      if (e.v.empty()) break;
      Range r = range(e);
      int n = sampleCount(e);
      P2 a = pointAt(e, r.lo);
      for (int i = 0; i < n; ++i) {
        double t0 = r.lo + (r.hi - r.lo) * i / n, t1 = r.lo + (r.hi - r.lo) * (i + 1) / n;
        P2 b = pointAt(e, t1);
        out.push_back(lineSeg(a, b, t0, t1));
        a = b;
      }
      break;
    }
    default: break;
  }
  return out;
}

bool approx(const Entity& e) { return e.type == EType::Ellipse || e.type == EType::Spline; }

// Position of p along an arc as 0..1 of the sweep; outside values measure past the nearer end.
double arcU(const Seg& s, P2 p) {
  double ang = (p - s.c).angle();
  double d = s.sweep >= 0 ? norm2pi(ang - s.a0) : norm2pi(s.a0 - ang);
  double L = std::fabs(s.sweep);
  if (d > L) {
    double past = d - L, before = 2 * kPi - d;
    if (before < past) d = -before;
  }
  return L > 0 ? d / L : 0;
}

struct SegHit { double u1, u2; P2 p; };
void meet(const Seg& A, const Seg& B, std::vector<SegHit>& out) {
  if (!A.arc && !B.arc) {
    P2 u = A.b - A.a, w = B.b - B.a;
    double d = u.cross(w);
    if (std::fabs(d) < 1e-12 * u.len() * w.len()) return;
    P2 k = B.a - A.a;
    double s = k.cross(w) / d, t = k.cross(u) / d;
    out.push_back({s, t, A.a + u * s});
    return;
  }
  if (!A.arc || !B.arc) {
    const Seg& L = A.arc ? B : A;
    const Seg& C = A.arc ? A : B;
    P2 u = L.b - L.a;
    double ll = u.dot(u);
    if (ll < 1e-28) return;
    double t = (C.c - L.a).dot(u) / ll;
    P2 f = L.a + u * t;
    double h = dist(f, C.c), k = C.r * C.r - h * h;
    double eps = 1e-9 * (C.r + 1);
    if (h > C.r + eps) return;
    double dt = k > 0 ? std::sqrt(k / ll) : 0;
    if (std::fabs(h - C.r) <= eps) dt = 0;  // tangent
    for (int i = 0; i < (dt > 0 ? 2 : 1); ++i) {
      double lt = t + (i ? dt : -dt);
      P2 p = L.a + u * lt;
      double cu = arcU(C, p);
      out.push_back(A.arc ? SegHit{cu, lt, p} : SegHit{lt, cu, p});
    }
    return;
  }
  P2 d = B.c - A.c;
  double L = d.len(), eps = 1e-9 * (A.r + B.r + 1);
  if (L < 1e-12 || L > A.r + B.r + eps || L < std::fabs(A.r - B.r) - eps) return;
  double x = (L * L + A.r * A.r - B.r * B.r) / (2 * L), y2 = A.r * A.r - x * x;
  double y = std::fabs(L - A.r - B.r) <= eps || std::fabs(L - std::fabs(A.r - B.r)) <= eps ? 0 : std::sqrt(std::max(0.0, y2));
  P2 m = A.c + d * (x / L), n = d.perp() / L;
  for (int i = 0; i < (y > 0 ? 2 : 1); ++i) {
    P2 p = m + n * (i ? -y : y);
    out.push_back({arcU(A, p), arcU(B, p), p});
  }
}

double segClosest(const Seg& s, P2 p, double& d) {
  double u;
  if (!s.arc) {
    P2 w = s.b - s.a;
    double L = w.dot(w);
    u = L > 0 ? (p - s.a).dot(w) / L : 0;
    if (!s.extLo) u = std::max(u, 0.0);
    if (!s.extHi) u = std::min(u, 1.0);
  } else {
    u = std::clamp(arcU(s, p), 0.0, 1.0);
    if (dist(p, s.c) < 1e-14) u = 0;
  }
  d = dist(p, s.at(u));
  return u;
}

double segLen(const Seg& s) { return s.arc ? s.r * std::fabs(s.sweep) : dist(s.a, s.b); }


}  // namespace

Range range(const Entity& e) {
  switch (e.type) {
    case EType::Circle: return {0, 2 * kPi};
    case EType::Arc:
    case EType::Ellipse: return {e.a0, e.a1};
    case EType::Polyline: return {0, double(std::max(0, segCount(e)))};
    case EType::Spline: {
      int n = int(e.v.size()) - 1;
      if (n < e.degree || int(e.knots.size()) < n + e.degree + 2) return {0, 0};
      return {e.knots[e.degree], e.knots[n + 1]};
    }
    case EType::XLine: return {-kInf, kInf};
    case EType::Ray: return {0, kInf};
    default: return {0, 1};
  }
}

bool isClosed(const Entity& e) {
  switch (e.type) {
    case EType::Circle: return true;
    case EType::Ellipse: return e.a1 - e.a0 >= 2 * kPi - 1e-9;
    case EType::Polyline: return e.closed;
    case EType::Spline: return e.v.size() > 2 && (e.closed || dist(e.v.front().p, e.v.back().p) < 1e-9);
    default: return false;
  }
}

P2 pointAt(const Entity& e, double t) {
  switch (e.type) {
    case EType::Circle:
    case EType::Arc: return polar(e.p(), t, e.radius);
    case EType::Ellipse: return e.p() + e.major * std::cos(t) + e.major.perp() * (e.ratio * std::sin(t));
    case EType::Polyline: {
      int n = segCount(e);
      if (n < 1) return e.p();
      int i = std::clamp(int(std::floor(t)), 0, n - 1);
      return polySeg(e, i).at(t - i);
    }
    case EType::Spline: return splineAt(e, t);
    default: return e.p(0) + (e.p(1) - e.p(0)) * t;
  }
}

P2 tangentAt(const Entity& e, double t) {
  switch (e.type) {
    case EType::Circle:
    case EType::Arc: return polar({}, t + kPi / 2, e.radius);
    case EType::Ellipse: return e.major * -std::sin(t) + e.major.perp() * (e.ratio * std::cos(t));
    case EType::Polyline: {
      int n = segCount(e);
      if (n < 1) return {1, 0};
      int i = std::clamp(int(std::floor(t)), 0, n - 1);
      Seg s = polySeg(e, i);
      if (!s.arc) return s.b - s.a;
      return polar({}, s.a0 + s.sweep * (t - i) + kPi / 2, s.r * s.sweep);
    }
    case EType::Spline: {
      P2 d;
      splineAt(e, t, &d);
      return d;
    }
    default: return e.p(1) - e.p(0);
  }
}

double closest(const Entity& e, P2 p) {
  double best = kInf, bt = range(e).lo;
  for (auto& s : segs(e)) {
    double d, u = segClosest(s, p, d);
    if (d < best) best = d, bt = s.t0 + (s.t1 - s.t0) * u;
  }
  if (approx(e)) {
    Range r = range(e);
    double step = (r.hi - r.lo) / sampleCount(e);
    double lo = std::max(r.lo, bt - step), hi = std::min(r.hi, bt + step);
    const double g = 0.6180339887498949;
    for (int i = 0; i < 60 && hi - lo > 1e-14 * (1 + std::fabs(hi)); ++i) {
      double m1 = hi - g * (hi - lo), m2 = lo + g * (hi - lo);
      if (dist(pointAt(e, m1), p) < dist(pointAt(e, m2), p)) hi = m2;
      else lo = m1;
    }
    bt = (lo + hi) / 2;
    for (double end : {r.lo, r.hi})
      if (dist(pointAt(e, end), p) < dist(pointAt(e, bt), p)) bt = end;
  }
  return bt;
}

double length(const Entity& e) {
  Range r = range(e);
  if (e.type == EType::XLine || e.type == EType::Ray) return kInf;
  return lengthBetween(e, r.lo, r.hi);
}

double lengthBetween(const Entity& e, double t0, double t1) {
  if (t1 < t0) std::swap(t0, t1);
  if (e.type == EType::Circle || e.type == EType::Arc) return e.radius * (t1 - t0);
  if (e.type == EType::Line) return dist(e.p(0), e.p(1)) * (t1 - t0);
  if (e.type == EType::Polyline) {
    double L = 0;
    for (int i = 0; i < segCount(e); ++i) {
      double a = std::max(t0, double(i)), b = std::min(t1, double(i + 1));
      if (b > a) L += segLen(polySeg(e, i)) * (b - a);
    }
    return L;
  }
  // Gauss-Legendre on small pieces.
  static const double x[5] = {0, 0.5384693101056831, -0.5384693101056831, 0.9061798459386640, -0.9061798459386640};
  static const double w[5] = {0.5688888888888889, 0.4786286704993665, 0.4786286704993665, 0.2369268850561891, 0.2369268850561891};
  int n = sampleCount(e);
  double L = 0;
  for (int i = 0; i < n; ++i) {
    double a = t0 + (t1 - t0) * i / n, b = t0 + (t1 - t0) * (i + 1) / n;
    for (int k = 0; k < 5; ++k) L += w[k] * (b - a) / 2 * tangentAt(e, (a + b) / 2 + x[k] * (b - a) / 2).len();
  }
  return L;
}

double paramAtLength(const Entity& e, double s) {
  Range r = range(e);
  if (e.type == EType::Circle || e.type == EType::Arc) return r.lo + s / e.radius;
  if (e.type == EType::Line || e.type == EType::XLine || e.type == EType::Ray) return s / dist(e.p(0), e.p(1));
  if (e.type == EType::Polyline) {
    int n = segCount(e);
    for (int i = 0; i < n; ++i) {
      double L = segLen(polySeg(e, i));
      if (s <= L || i == n - 1) return i + (L > 0 ? s / L : 0);
      s -= L;
    }
    return r.hi;
  }
  double lo = r.lo, hi = r.hi;
  for (int i = 0; i < 60; ++i) {
    double m = (lo + hi) / 2;
    (lengthBetween(e, r.lo, m) < s ? lo : hi) = m;
  }
  return (lo + hi) / 2;
}

double area(const Entity& e) {
  if (e.type == EType::Circle) return kPi * e.radius * e.radius;
  double A = 0;
  if (e.type == EType::Solid && e.v.size() >= 3) {
    // Corners are stored 1, 2, 4, 3 like DWG.
    std::vector<P2> q{e.v[0].p, e.v[1].p};
    if (e.v.size() > 3) q.push_back(e.v[3].p);
    q.push_back(e.v[2].p);
    for (std::size_t i = 0; i < q.size(); ++i) A += q[i].cross(q[(i + 1) % q.size()]);
    return std::fabs(A) / 2;
  }
  if (e.type == EType::Hatch) {
    for (auto& l : e.loops) {
      Entity p;
      p.type = EType::Polyline;
      p.v = l;
      p.closed = true;
      double a = area(p);
      // Loops inside another loop are holes.
      int depth = 0;
      if (e.loops.size() > 1 && !l.empty()) {
        const P2 in = pointInside(l);
        for (auto& o : e.loops) if (&o != &l && insideLoop(o, in)) ++depth;
      }
      A += depth % 2 ? -a : a;
    }
    return std::fabs(A);
  }
  if (approx(e)) {
    Range r = range(e);
    int n = sampleCount(e) * 4;
    P2 a = pointAt(e, r.lo), first = a;
    for (int i = 1; i <= n; ++i) {
      double tm = r.lo + (r.hi - r.lo) * (i - 0.5) / n;
      P2 b = pointAt(e, r.lo + (r.hi - r.lo) * i / n), m = pointAt(e, tm);
      A += a.cross(b) + (m - a).cross(b - a) * (4.0 / 3.0);
      a = b;
    }
    A += a.cross(first);
    return std::fabs(A) / 2;
  }
  auto ss = segs(e);
  if (ss.empty()) return 0;
  for (auto& s : ss) {
    A += s.a.cross(s.b);
    if (s.arc) A += s.r * s.r * (s.sweep - std::sin(s.sweep));
  }
  A += ss.back().b.cross(ss.front().a);
  return std::fabs(A) / 2;
}

bool insidePolygon(const std::vector<P2>& q, P2 p) {
  bool in = false;
  for (std::size_t i = 0, j = q.size() - 1; i < q.size(); j = i++)
    if ((q[i].y > p.y) != (q[j].y > p.y) && p.x < (q[j].x - q[i].x) * (p.y - q[i].y) / (q[j].y - q[i].y) + q[i].x) in = !in;
  return in;
}

P2 pointInside(const std::vector<Vertex>& l) {
  if (l.empty()) return {};
  for (double off : {1e-4, 1e-2, 0.2})
    for (std::size_t i = 0; i < l.size(); ++i) {
      const P2 a = l[i].p, b = l[(i + 1) % l.size()].p;
      if (dist(a, b) < 1e-12) continue;
      Entity c;
      c.type = EType::Polyline;
      c.v = {{a, l[i].bulge}, {b}};
      const double at = paramAtLength(c, length(c) * 0.37);
      const P2 m = pointAt(c, at), n = tangentAt(c, at).unit().perp() * (dist(a, b) * off);
      if (insideLoop(l, m + n)) return m + n;
      if (insideLoop(l, m - n)) return m - n;
    }
  return l[0].p;
}
bool insideLoop(const std::vector<Vertex>& l, P2 p) {
  // The polygon of the corners, then each arc adds or takes away the piece between it and its chord.
  Entity e;
  e.type = EType::Polyline;
  e.v = l;
  e.closed = true;
  std::vector<P2> corners;
  for (auto& v : l) corners.push_back(v.p);
  bool in = insidePolygon(corners, p), sure = true;
  for (auto& s : segs(e)) {
    if (!s.arc || !sure) continue;
    const P2 u = s.b - s.a;
    const double side = u.cross(p - s.a), way = u.cross(s.at(0.5) - s.a);
    if (std::fabs(side) < 1e-12 * (u.dot(u) + (p - s.a).dot(p - s.a))) sure = false;   // on the line of the chord
    if ((side > 0) == (way > 0) && dist(p, s.c) < s.r) in = !in;
  }
  if (sure) return in;
  Box2 b;
  for (auto& v : l) b.add(v.p);
  double tol = b.valid() ? dist(b.lo, b.hi) * 1e-4 : 1e-3;
  return insidePolygon(flattenLoop(l, true, tol), p);
}

std::vector<P2> flattenLoop(const std::vector<Vertex>& l, bool closed, double tol) {
  Entity e;
  e.type = EType::Polyline;
  e.v = l;
  e.closed = closed;
  auto pts = flatten(e, tol);
  if (closed && pts.size() > 1 && dist(pts.front(), pts.back()) < 1e-12) pts.pop_back();
  return pts;
}

std::vector<P2> flatten(const Entity& e, double tol) {
  std::vector<P2> out;
  auto ss = segs(e);
  if (ss.empty()) {
    for (auto& q : e.v) out.push_back(q.p);
    return out;
  }
  out.push_back(ss[0].a);
  for (auto& s : ss) {
    if (s.arc) {
      double step = tol > 0 && tol < s.r ? 2 * std::acos(1 - tol / s.r) : kPi / 8;
      int n = std::clamp(int(std::ceil(std::fabs(s.sweep) / std::max(step, 1e-3))), 1, 2000);
      if (std::fabs(s.sweep) > kPi / 2) n = std::max(n, 8);
      for (int i = 1; i < n; ++i) out.push_back(s.at(double(i) / n));
    }
    out.push_back(s.b);
  }
  return out;
}

namespace {
// Corners of the box a text is drawn in (estimated from the height; the app measures real glyphs for display).
std::vector<P2> textQuad(P2 at, const std::string& s, double h, double rot, double wf, double boxW, int attach) {
  double lines = 1, longest = 0, cur = 0;
  for (unsigned char c : s) {
    if (c == '\n') ++lines, longest = std::max(longest, cur), cur = 0;
    else if ((c & 0xC0) != 0x80) cur += 0.62;
  }
  longest = std::max(longest, cur);
  double w = longest * h * wf;
  if (boxW > 0 && w > boxW) lines += std::ceil(w / boxW) - 1, w = boxW;
  double H = h + (lines - 1) * h * 5 / 3, x = 0, y = 0;  // lower-left corner relative to the insertion point
  if (attach > 0) {
    int col = (attach - 1) % 3, row = (attach - 1) / 3;
    x = -w * col / 2;
    y = row == 0 ? -H : row == 1 ? -H / 2 : 0;
  }
  P2 u = polar({}, rot, 1), n = u.perp();
  auto q = [&](double a, double b) { return at + u * a + n * b; };
  return {q(x, y), q(x + w, y), q(x + w, y + H), q(x, y + H)};
}
}  // namespace

// Outline of things that are not curves, for picking and boxes.
static std::vector<std::vector<P2>> outline(const Entity& e) {
  switch (e.type) {
    case EType::Text:
    case EType::MText: return {textQuad(e.p(), e.text, e.height, e.rotation, e.widthFactor, e.boxWidth, e.attach)};
    case EType::AttDef: return {textQuad(e.p(), e.attribs.empty() ? "TAG" : e.attribs[0].tag, e.height, e.rotation, 1, 0, 0)};
    case EType::Hatch: {
      std::vector<std::vector<P2>> o;
      for (auto& l : e.loops) o.push_back(flattenLoop(l, true, 0));
      return o;
    }
    case EType::Solid: {
      std::vector<P2> q;
      if (e.v.size() >= 3) {
        q = {e.v[0].p, e.v[1].p};
        if (e.v.size() > 3) q.push_back(e.v[3].p);
        q.push_back(e.v[2].p);
      }
      return {q};
    }
    case EType::Wipeout: {
      std::vector<P2> q;
      for (auto& a : e.v) q.push_back(a.p);
      return {q};
    }
    case EType::Image: return {imageOutline(e)};
    case EType::Viewport: return {viewportOutline(e)};
    default: return {};
  }
}

std::vector<P2> viewportOutline(const Entity& e) {
  P2 c = e.p(), h{e.sx / 2, e.sy / 2};
  if (e.loops.empty() || e.loops[0].size() < 3) return {c - h, {c.x + h.x, c.y - h.y}, c + h, {c.x - h.x, c.y + h.y}};
  std::vector<P2> q;
  for (auto& a : e.loops[0]) q.push_back({c.x + a.p.x * e.sx, c.y + a.p.y * e.sy});
  return q;
}
void setViewportOutline(Entity& e, const std::vector<P2>& q) {
  Box2 b;
  for (P2 p : q) b.add(p);
  if (q.size() < 3 || b.hi.x - b.lo.x < 1e-9 || b.hi.y - b.lo.y < 1e-9) return;
  const P2 c = b.center();
  if (e.v.size() > 1 && e.patternScale > 0) e.v[1].p = e.p(1) + Xform::rotate({}, -e.rotation)(c - e.p()) / e.patternScale;   // the model stays where it is
  e.v[0].p = c;
  e.sx = b.hi.x - b.lo.x;
  e.sy = b.hi.y - b.lo.y;
  bool box = q.size() == 4;                              // a plain rectangle needs no outline
  for (P2 p : q) box = box && std::min(std::fabs(p.x - b.lo.x), std::fabs(p.x - b.hi.x)) < 1e-9 && std::min(std::fabs(p.y - b.lo.y), std::fabs(p.y - b.hi.y)) < 1e-9;
  e.loops.clear();
  if (box) return;
  e.loops.push_back({});
  for (P2 p : q) e.loops[0].push_back({P2{(p.x - c.x) / e.sx, (p.y - c.y) / e.sy}});
}

std::vector<P2> imageOutline(const Entity& e) {
  if (e.v.size() < 3) return {};
  P2 o = e.p(0), u = e.p(1) - o, w = e.p(2) - o;
  if (e.loops.empty() || e.loops[0].size() < 3) return {o, o + u, o + u + w, o + w};
  std::vector<P2> q;
  for (auto& a : e.loops[0]) q.push_back(o + u * a.p.x + w * a.p.y);
  return q;
}

Box2 bounds(const Entity& e) {
  Box2 b;
  if (e.isCurve()) {
    if (e.type == EType::Ellipse) {
      Range r = range(e);
      P2 u = e.major, w = e.major.perp() * e.ratio;
      b.add(pointAt(e, r.lo));
      b.add(pointAt(e, r.hi));
      for (double t : {std::atan2(w.x, u.x), std::atan2(w.y, u.y)})
        for (int k = 0; k < 2; ++k) {
          double q = r.lo + norm2pi(t + k * kPi - r.lo);
          if (q <= r.hi + 1e-12) b.add(pointAt(e, q));
        }
    } else {
      for (auto& s : segs(e)) b.add(s.box());
    }
    return b;
  }
  for (auto& o : outline(e)) for (auto p : o) b.add(p);
  if (!b.valid() || e.type == EType::Dimension || e.type == EType::Leader || e.type == EType::Insert || e.type == EType::Point)
    for (auto& q : e.v) b.add(q.p);
  return b;
}

double distanceTo(const Entity& e, P2 p) {
  if (approx(e)) return dist(pointAt(e, closest(e, p)), p);
  if (e.isCurve()) {
    double best = kInf;
    for (auto& s : segs(e)) {
      double d;
      segClosest(s, p, d);
      best = std::min(best, d);
    }
    return best;
  }
  if (e.type == EType::Leader || e.type == EType::Dimension) {
    double best = kInf;
    for (std::size_t i = 1; i < e.v.size(); ++i) {
      double d;
      segClosest(lineSeg(e.v[i - 1].p, e.v[i].p), p, d);
      best = std::min(best, d);
    }
    return best;
  }
  double best = kInf;
  if (e.type == EType::Hatch) {
    int depth = 0;
    for (auto& l : e.loops) if (insideLoop(l, p)) ++depth;
    if (depth % 2) return 0;
  }
  for (auto& o : outline(e)) {
    if (e.type != EType::Hatch && o.size() > 2 && insidePolygon(o, p)) return 0;
    for (std::size_t i = 0; i < o.size(); ++i) {
      double d;
      segClosest(lineSeg(o[i], o[(i + 1) % o.size()]), p, d);
      best = std::min(best, d);
    }
  }
  for (auto& q : e.v) best = std::min(best, dist(q.p, p));
  return best;
}

std::vector<Hit> intersect(const Entity& a, const Entity& b, bool ext1, bool ext2) {
  std::vector<Hit> out;
  if (!a.isCurve() || !b.isCurve()) return out;
  auto sa = segs(a), sb = segs(b);
  if (sa.empty() || sb.empty()) return out;
  auto open = [](const Entity& e, std::vector<Seg>& s) {
    if (isClosed(e) || e.type == EType::XLine) return;
    s.front().extLo = true;
    s.back().extHi = true;
  };
  if (ext1) open(a, sa);
  if (ext2) open(b, sb);
  const bool newton = approx(a) || approx(b);
  std::vector<Box2> bb(sb.size());
  for (std::size_t j = 0; j < sb.size(); ++j) bb[j] = sb[j].box();
  std::vector<SegHit> h;
  for (auto& s : sa) {
    Box2 ba = s.box();
    const bool ea = s.extLo || s.extHi;
    double slack = 1e-7 * (1 + std::fabs(ba.hi.x) + std::fabs(ba.hi.y)) * 1e-2 + 1e-9;
    ba = ba.grown(slack);
    for (std::size_t j = 0; j < sb.size(); ++j) {
      auto& q = sb[j];
      if (!ea && !q.extLo && !q.extHi && !ba.overlaps(bb[j])) continue;
      h.clear();
      meet(s, q, h);
      for (auto& k : h) {
        double e1 = 1e-9 + 1e-9 / std::max(segLen(s), 1e-9), e2 = 1e-9 + 1e-9 / std::max(segLen(q), 1e-9);
        if ((k.u1 < -e1 && !s.extLo) || (k.u1 > 1 + e1 && !s.extHi)) continue;
        if ((k.u2 < -e2 && !q.extLo) || (k.u2 > 1 + e2 && !q.extHi)) continue;
        Hit r{s.t0 + (s.t1 - s.t0) * k.u1, q.t0 + (q.t1 - q.t0) * k.u2, k.p};
        if (newton)
          for (int it = 0; it < 12; ++it) {
            P2 pa = pointAt(a, r.t1), pb = pointAt(b, r.t2), f = pb - pa;
            if (f.len() < 1e-13 * (1 + pa.len())) { r.p = pa; break; }
            P2 ta = tangentAt(a, r.t1), tb = tangentAt(b, r.t2);
            double det = ta.cross(tb);
            if (std::fabs(det) < 1e-14 * ta.len() * tb.len()) break;
            r.t1 += f.cross(tb) / det;
            r.t2 += f.cross(ta) / det;
            r.p = pointAt(a, r.t1);
          }
        bool dup = false;
        for (auto& o : out) if (dist(o.p, r.p) < 1e-7) dup = true;
        if (!dup) out.push_back(r);
      }
    }
  }
  return out;
}

namespace {

// Insert a knot (Boehm), rational aware.
void insertKnot(Entity& e, double t) {
  int p = e.degree, n = int(e.v.size()) - 1;
  auto& U = e.knots;
  bool rat = e.weights.size() == e.v.size();
  int k = int(std::upper_bound(U.begin(), U.end(), t) - U.begin()) - 1;
  k = std::min(k, n);
  auto W = [&](int i) { return rat ? e.weights[i] : 1.0; };
  std::vector<Vertex> q(n + 2);
  std::vector<double> w(n + 2, 1.0);
  for (int i = 0; i <= n + 1; ++i) {
    double al = i <= k - p ? 1 : i > k ? 0 : (t - U[i]) / (U[i + p] - U[i]);
    double w1 = i <= n ? W(i) : 0, w0 = i > 0 ? W(i - 1) : 0;
    P2 p1 = i <= n ? e.v[i].p : P2{}, p0 = i > 0 ? e.v[i - 1].p : P2{};
    w[i] = al * w1 + (1 - al) * w0;
    q[i].p = (p1 * (al * w1) + p0 * ((1 - al) * w0)) / w[i];
  }
  e.v = q;
  if (rat) e.weights = w;
  U.insert(U.begin() + k + 1, t);
}

Entity subSpline(const Entity& in, double t0, double t1) {
  Entity e = in;
  e.fit.clear();
  e.closed = false;
  int p = e.degree;
  auto mult = [&](double t) { int m = 0; for (double k : e.knots) if (std::fabs(k - t) < 1e-12) ++m; return m; };
  for (double t : {t0, t1})
    for (int m = mult(t); m < p; ++m) insertKnot(e, t);
  // First knot index holding t0 with full multiplicity, and first of t1.
  int i0 = int(std::upper_bound(e.knots.begin(), e.knots.end(), t0 + 1e-12) - e.knots.begin()) - p;
  int i1 = int(std::lower_bound(e.knots.begin(), e.knots.end(), t1 - 1e-12) - e.knots.begin());
  std::vector<double> K{t0};
  for (int i = i0; i < i1 + p; ++i) K.push_back(e.knots[i]);
  K.push_back(t1);
  int count = int(K.size()) - p - 1, first = i0 - 1;
  std::vector<Vertex> v(e.v.begin() + first, e.v.begin() + first + count);
  if (e.weights.size() == e.v.size()) e.weights = std::vector<double>(e.weights.begin() + first, e.weights.begin() + first + count);
  e.v = v;
  e.knots = K;
  return e;
}

Entity subPoly(const Entity& e, double t0, double t1) {
  Entity r = e;
  r.v.clear();
  r.closed = false;
  int n = segCount(e);
  double span = t1 - t0;
  if (e.closed && span <= 0) span += n;
  double t = t0, end = t0 + span;
  auto addPiece = [&](int i, double u0, double u1) {
    Seg s = polySeg(e, i % n);
    const Vertex& a = e.v[(i % n)];
    Vertex q;
    q.p = u0 == 0 ? s.a : s.at(u0);
    if (s.arc) q.bulge = std::tan(s.sweep * (u1 - u0) / 4);
    q.w0 = a.w0 + (a.w1 - a.w0) * u0;
    q.w1 = a.w0 + (a.w1 - a.w0) * u1;
    r.v.push_back(q);
    return u1 == 1 ? s.b : s.at(u1);
  };
  P2 last{};
  while (t < end - 1e-12) {
    int i = int(std::floor(t + 1e-12));
    double u0 = std::max(0.0, t - i), stop = std::min(end, double(i + 1));
    double u1 = stop - i;
    if (u1 > 1 - 1e-12) u1 = 1;
    if (u1 - u0 > 1e-12) last = addPiece(i, u0, u1);
    t = stop;
    if (t < i + 1 - 1e-12) break;
    t = i + 1;
    if (t >= end) break;
  }
  r.v.push_back({last});
  return r;
}

}  // namespace

Entity subcurve(const Entity& e, double t0, double t1) {
  Entity r = e;
  switch (e.type) {
    case EType::Line: r.v = {{pointAt(e, t0)}, {pointAt(e, t1)}}; return r;
    case EType::XLine:
    case EType::Ray: {
      bool lo = t0 <= -kInf / 2, hi = t1 >= kInf / 2;
      if (lo && hi) return r;
      if (lo || hi) {
        r.type = EType::Ray;
        P2 d = tangentAt(e, 0).unit();
        P2 o = pointAt(e, lo ? t1 : t0);
        r.v = {{o}, {lo ? o - d : o + d}};
        return r;
      }
      r.type = EType::Line;
      r.v = {{pointAt(e, t0)}, {pointAt(e, t1)}};
      return r;
    }
    case EType::Circle:
    case EType::Arc: {
      Entity a = makeArc(e.p(), e.radius, t0, t1);
      a.props = e.props;
      return a;
    }
    case EType::Ellipse:
      if (t1 <= t0) t1 += 2 * kPi;
      r.a0 = norm2pi(t0);
      r.a1 = r.a0 + (t1 - t0);
      return r;
    case EType::Polyline: return subPoly(e, t0, t1);
    case EType::Spline: {
      if (t1 > t0) return subSpline(e, t0, t1);
      // Through the start of a closed spline: two parts joined as one curve.
      Range g = range(e);
      Entity a = subSpline(e, t0, g.hi), b = subSpline(e, g.lo, t1);
      double shift = g.hi - g.lo;
      a.knots.pop_back();
      for (std::size_t i = std::size_t(b.degree) + 1; i < b.knots.size(); ++i) a.knots.push_back(b.knots[i] + shift);
      a.v.insert(a.v.end(), b.v.begin() + 1, b.v.end());
      if (!a.weights.empty() && !b.weights.empty()) a.weights.insert(a.weights.end(), b.weights.begin() + 1, b.weights.end());
      return a;
    }
    default: return r;
  }
}

Entity reversed(const Entity& e) {
  Entity r = e;
  switch (e.type) {
    case EType::Line: std::swap(r.v[0], r.v[1]); break;
    case EType::Polyline: {
      int n = int(e.v.size());
      for (int i = 0; i < n; ++i) {
        r.v[i].p = e.v[n - 1 - i].p;
        // Segment i of the result runs back along segment n-2-i.
        int s = e.closed ? (2 * n - 2 - i) % n : n - 2 - i;
        if (s >= 0) r.v[i].bulge = -e.v[s].bulge, r.v[i].w0 = e.v[s].w1, r.v[i].w1 = e.v[s].w0;
        else r.v[i].bulge = 0;
      }
      break;
    }
    case EType::Spline: {
      std::reverse(r.v.begin(), r.v.end());
      std::reverse(r.fit.begin(), r.fit.end());
      std::reverse(r.weights.begin(), r.weights.end());
      double s = e.knots.empty() ? 0 : e.knots.front() + e.knots.back();
      for (std::size_t i = 0; i < e.knots.size(); ++i) r.knots[i] = s - e.knots[e.knots.size() - 1 - i];
      break;
    }
    default: break;
  }
  return r;
}

// ---- trim and extend ---------------------------------------------------------------------------

std::optional<std::vector<Entity>> trimAt(const Entity& e, P2 pick, const std::vector<const Entity*>& cutters, bool edgeExtend) {
  if (!e.isCurve()) return std::nullopt;
  std::vector<double> cuts;
  Range r = range(e);
  for (auto* c : cutters)
    for (auto& h : intersect(e, *c, false, edgeExtend)) cuts.push_back(h.t1);
  if (cuts.empty()) return std::nullopt;
  std::sort(cuts.begin(), cuts.end());
  double t = closest(e, pick);
  const bool closed = isClosed(e);
  auto tiny = [&](double a, double b) { return dist(pointAt(e, a), pointAt(e, b)) < 1e-9 && std::fabs(a - b) < 1e-3; };
  if (closed) {
    cuts.erase(std::unique(cuts.begin(), cuts.end(), tiny), cuts.end());
    if (cuts.size() > 1 && dist(pointAt(e, cuts.front()), pointAt(e, cuts.back())) < 1e-9) cuts.pop_back();
    if (cuts.size() < 2) return std::nullopt;
    auto hi = std::upper_bound(cuts.begin(), cuts.end(), t);
    double after = hi == cuts.end() ? cuts.front() : *hi, before = hi == cuts.begin() ? cuts.back() : *(hi - 1);
    return std::vector<Entity>{subcurve(e, after, before)};
  }
  double lo = r.lo, hi = r.hi;
  bool cutLo = false, cutHi = false;
  for (double c : cuts) {
    if (c <= t) { if (!(c <= r.lo + 1e-12 || (r.lo > -kInf / 2 && tiny(c, r.lo)))) lo = c, cutLo = true; }
    else if (!cutHi) { if (!(c >= r.hi - 1e-12 || (r.hi < kInf / 2 && tiny(c, r.hi)))) hi = c, cutHi = true; }
  }
  if (!cutLo && !cutHi) return std::nullopt;
  std::vector<Entity> out;
  if (cutLo) out.push_back(subcurve(e, r.lo, lo));
  if (cutHi) out.push_back(subcurve(e, hi, r.hi));
  return out;
}

std::optional<Entity> extendTo(const Entity& e, P2 pick, const std::vector<const Entity*>& bnd, bool edgeExtend) {
  if (!e.isCurve() || isClosed(e) || e.type == EType::XLine) return std::nullopt;
  if (e.type == EType::Spline) return std::nullopt;
  Range r = range(e);
  double t = closest(e, pick);
  bool atEnd = e.type == EType::Ray ? false : lengthBetween(e, r.lo, t) > length(e) / 2;
  double best = kInf, bt = 0;
  for (auto* c : bnd)
    for (auto& h : intersect(e, *c, true, edgeExtend)) {
      double d = atEnd ? h.t1 - r.hi : r.lo - h.t1;
      if (d > 1e-9 && d < best) best = d, bt = h.t1;
    }
  if (best >= kInf / 2) return std::nullopt;
  Entity o = e;
  switch (e.type) {
    case EType::Line: o.v[atEnd ? 1 : 0].p = pointAt(e, bt); break;
    case EType::Ray: o.v = {{pointAt(e, bt)}, {pointAt(e, bt) + tangentAt(e, 0).unit()}}; break;
    case EType::Arc:
    case EType::Ellipse:
      (atEnd ? o.a1 : o.a0) = bt;
      if (o.a1 - o.a0 >= 2 * kPi) return std::nullopt;
      if (o.a0 < 0) o.a0 += 2 * kPi, o.a1 += 2 * kPi;
      break;
    case EType::Polyline: {
      int n = segCount(e);
      int i = atEnd ? n - 1 : 0;
      Seg s = polySeg(e, i);
      double u = atEnd ? bt - i : bt;
      P2 np = s.at(u);
      if (atEnd) {
        o.v[n].p = np;
        if (s.arc) o.v[n - 1].bulge = std::tan(s.sweep * u / 4);
      } else {
        o.v[0].p = np;
        if (s.arc) o.v[0].bulge = std::tan(s.sweep * (1 - u) / 4);
      }
      break;
    }
    default: return std::nullopt;
  }
  return o;
}

// ---- offset -------------------------------------------------------------------------------------

namespace {
// Offset one piece by d to its left (negative: right). false when an arc shrinks away.
bool offsetSeg(const Seg& s, double d, Seg& o) {
  if (!s.arc) {
    P2 n = (s.b - s.a).unit().perp() * d;
    o = lineSeg(s.a + n, s.b + n, s.t0, s.t1);
    return true;
  }
  double r = s.sweep > 0 ? s.r - d : s.r + d;
  if (r <= 1e-12) return false;
  o = arcSeg(s.c, r, s.a0, s.sweep, s.t0, s.t1);
  return true;
}

std::vector<Entity> offsetPoly(const Entity& e, double d) {
  int n = segCount(e);
  std::vector<Seg> in, os;
  for (int i = 0; i < n; ++i) {
    Seg s = polySeg(e, i), o;
    if (segLen(s) < 1e-12) continue;
    if (offsetSeg(s, d, o)) in.push_back(s), os.push_back(o);
  }
  int m = int(os.size());
  if (!m) return {};
  // Meet neighbours: at a corner both pieces run on or are cut back to their crossing.
  struct End { P2 p; bool set = false; };
  std::vector<P2> start(m), stop(m);
  std::vector<bool> gapAfter(m, false);
  for (int i = 0; i < m; ++i) start[i] = os[i].a, stop[i] = os[i].b;
  int joints = e.closed ? m : m - 1;
  for (int i = 0; i < joints; ++i) {
    int j = (i + 1) % m;
    if (i == j) break;
    if (dist(os[i].b, os[j].a) < 1e-10) continue;
    std::vector<SegHit> h;
    meet(os[i], os[j], h);
    P2 corner = (in[i].b + in[j].a) * 0.5;
    double best = kInf;
    P2 q{};
    for (auto& k : h) if (dist(k.p, corner) < best) best = dist(k.p, corner), q = k.p;
    if (best < kInf / 2 && best < std::fabs(d) * 1e4) stop[i] = q, start[j] = q;
    else gapAfter[i] = true;  // joined by a straight piece
  }
  // Drop pieces that turned inside out, then join what is left again.
  std::vector<int> keep;
  for (int i = 0; i < m; ++i) {
    bool ok = true;
    if (!os[i].arc) ok = (stop[i] - start[i]).dot(os[i].b - os[i].a) > 0;
    else {
      double u0 = arcU(os[i], start[i]), u1 = arcU(os[i], stop[i]);
      ok = u1 > u0;
    }
    if (ok) keep.push_back(i);
  }
  if (keep.empty()) return {};
  if (int(keep.size()) < m) {
    int k = int(keep.size());
    int js = e.closed ? k : k - 1;
    for (int a = 0; a < js; ++a) {
      int i = keep[a], j = keep[(a + 1) % k];
      if (i == j || (i + 1) % m == j) continue;
      std::vector<SegHit> h;
      meet(os[i], os[j], h);
      double best = kInf;
      P2 q{}, near = (stop[i] + start[j]) * 0.5;
      for (auto& x : h) if (dist(x.p, near) < best) best = dist(x.p, near), q = x.p;
      if (best < kInf / 2) stop[i] = start[j] = q;
    }
    // A closed shape offset past its middle has nothing left.
    if (e.closed && k < 3 && !std::any_of(keep.begin(), keep.end(), [&](int i) { return os[i].arc; })) return {};
  }
  Entity r = e;
  r.v.clear();
  int k = int(keep.size());
  for (int a = 0; a < k; ++a) {
    int i = keep[a];
    Vertex v;
    v.p = start[i];
    if (os[i].arc) {
      double u0 = arcU(os[i], start[i]), u1 = arcU(os[i], stop[i]);
      v.bulge = std::tan(os[i].sweep * (u1 - u0) / 4);
    }
    const Vertex& w = e.v[int(in[i].t0)];
    v.w0 = w.w0;
    v.w1 = w.w1;
    r.v.push_back(v);
    int j = keep[(a + 1) % k];
    if ((a + 1 < k || e.closed) && dist(stop[i], start[j]) > 1e-9) r.v.push_back({stop[i]});
  }
  if (!e.closed) r.v.push_back({stop[keep.back()]});
  // Going round the wrong way means the shape has collapsed.
  if (e.closed) {
    auto signedArea = [](const Entity& q) {
      double A = 0;
      for (int i = 0; i < segCount(q); ++i) {
        Seg s = polySeg(q, i);
        A += s.a.cross(s.b) + (s.arc ? s.r * s.r * (s.sweep - std::sin(s.sweep)) : 0);
      }
      return A;
    };
    if (signedArea(r) * signedArea(e) <= 0) return {};
  }
  return {r};
}
}  // namespace

std::vector<Entity> offset(const Entity& e, double d, P2 side) {
  d = std::fabs(d);
  if (d < 1e-12) return {};
  double t = closest(e, side);
  Entity r = e;
  switch (e.type) {
    case EType::Line:
    case EType::XLine:
    case EType::Ray: {
      P2 u = tangentAt(e, 0).unit();
      P2 n = u.perp() * (u.cross(side - e.p()) >= 0 ? d : -d);
      for (auto& q : r.v) q.p = q.p + n;
      return {r};
    }
    case EType::Circle:
    case EType::Arc:
      r.radius += dist(side, e.p()) >= e.radius ? d : -d;
      if (r.radius <= 1e-12) return {};
      return {r};
    case EType::Polyline: {
      // At a corner the closest point is shared: judge by both neighbours.
      int n = segCount(e);
      int i = std::clamp(int(std::floor(t)), 0, n - 1);
      double u = t - i;
      auto left = [&](int k) {
        Seg s = polySeg(e, k);
        if (s.arc) return (s.sweep > 0) == (dist(side, s.c) < s.r);
        return (s.b - s.a).cross(side - s.a) >= 0;
      };
      bool L = left(i);
      if (u < 1e-9 && (i > 0 || e.closed)) {
        int k = (i + n - 1) % n;
        P2 a = -(tangentAt(e, k + 0.999999).unit()), b = tangentAt(e, i + 1e-6).unit(), w = (side - pointAt(e, t)).unit();
        // Inside the corner's smaller side?
        double turn = (-a).cross(b);
        P2 bis = (a + b).unit();
        L = bis.len() > 0.5 ? ((bis.dot(w) > (a + b).unit().dot(a)) == (turn > 0)) : left(i);
      }
      return offsetPoly(e, L ? d : -d);
    }
    case EType::Ellipse:
    case EType::Spline: {
      P2 u = tangentAt(e, t).unit();
      double sg = u.cross(side - pointAt(e, t)) >= 0 ? d : -d;
      Range g = range(e);
      int n = std::max(24, sampleCount(e) / 2);
      std::vector<P2> q;
      for (int i = 0; i <= n; ++i) {
        double s = g.lo + (g.hi - g.lo) * i / n;
        q.push_back(pointAt(e, s) + tangentAt(e, s).unit().perp() * sg);
      }
      if (isClosed(e)) q.pop_back();
      Entity o = splineThrough(q, isClosed(e));
      o.props = e.props;
      o.fit.clear();
      return {o};
    }
    default: return {};
  }
}

// ---- fillet and chamfer ---------------------------------------------------------------------------

namespace {
// The single line or arc picked: itself, or the segment of a polyline.
struct Leg { Seg s; bool ok = false; };
Leg legOf(const Entity& e, P2 pick) {
  Leg l;
  if (e.type == EType::Line || e.type == EType::XLine || e.type == EType::Ray) l.s = lineSeg(e.p(0), e.p(1)), l.ok = true;
  else if (e.type == EType::Arc || e.type == EType::Circle) l.s = segs(e)[0], l.ok = true;
  else if (e.type == EType::Polyline && segCount(e) > 0) {
    int i = std::clamp(int(std::floor(closest(e, pick))), 0, segCount(e) - 1);
    l.s = polySeg(e, i);
    l.ok = true;
  }
  return l;
}
// Keep the side of `corner` that was picked and move the other end to p.
Entity cutLeg(const Entity& e, P2 pick, P2 corner, P2 p) {
  Entity r = e;
  if (e.type == EType::Line) {
    P2 u = e.p(1) - e.p(0);
    double k = (pick - corner).dot(u);
    if (std::fabs(k) < 1e-12 * u.dot(u)) k = ((e.p(0) + e.p(1)) * 0.5 - corner).dot(u);
    r.v[k > 0 ? 0 : 1].p = p;
  } else if (e.type == EType::XLine || e.type == EType::Ray) {
    P2 u = tangentAt(e, 0).unit();
    double s = (pick - corner).dot(u);
    if (e.type == EType::Ray && s < 0) r.type = EType::Line, r.v = {{e.p()}, {p}};
    else r.type = EType::Ray, r.v = {{p}, {p + u * (s >= 0 ? 1 : -1)}};
  } else if (e.type == EType::Arc) {
    double t = closest(e, pick), c = (corner - e.p()).angle(), a = (p - e.p()).angle();
    double mid = (e.a0 + e.a1) / 2;
    if (std::fabs(std::remainder(t - c, 2 * kPi)) < 1e-9) t = mid;
    if (std::remainder(t - c, 2 * kPi) > 0) r.a0 = e.a1 - norm2pi(e.a1 - a);   // picked anticlockwise of the corner
    else r.a1 = e.a0 + norm2pi(a - e.a0);
    while (r.a0 < 0) r.a0 += 2 * kPi, r.a1 += 2 * kPi;
  }
  return r;
}
// Where the two picked curves (run on if need be) meet, nearest the picks.
P2 cornerOf(const Seg& a, const Seg& b, P2 p1, P2 p2, P2 fallback) {
  std::vector<SegHit> h;
  meet(a, b, h);
  if (h.empty()) return fallback;
  P2 q = h[0].p;
  for (auto& k : h) if (dist(k.p, p1) + dist(k.p, p2) < dist(q, p1) + dist(q, p2)) q = k.p;
  return q;
}
}  // namespace

std::optional<FilletResult> fillet(const Entity& a, P2 p1, const Entity& b, P2 p2, double r, bool trim) {
  Leg A = legOf(a, p1), B = legOf(b, p2);
  if (!A.ok || !B.ok) return std::nullopt;
  FilletResult out{a, b, std::nullopt, false};
  // Parallel lines take a half circle, whatever the radius is.
  if (!A.s.arc && !B.s.arc) {
    P2 u = (A.s.b - A.s.a).unit(), w = (B.s.b - B.s.a).unit();
    if (std::fabs(u.cross(w)) < 1e-10) {
      if (a.type != EType::Line || b.type != EType::Line) return std::nullopt;
      double gap = std::fabs(u.cross(B.s.a - A.s.a));
      if (gap < 1e-10) return std::nullopt;
      // The end of the first line nearer its pick sets the place.
      P2 e1 = dist(p1, a.p(0)) < dist(p1, a.p(1)) ? a.p(0) : a.p(1);
      P2 e2 = B.s.a + w * (e1 - B.s.a).dot(w);
      P2 away = (e1 - (dist(p1, a.p(0)) < dist(p1, a.p(1)) ? a.p(1) : a.p(0))).unit();
      P2 c = (e1 + e2) * 0.5;
      bool ccw = (e2 - c).cross(away) < 0;
      out.arc = ccw ? makeArc(c, gap / 2, (e1 - c).angle(), (e2 - c).angle()) : makeArc(c, gap / 2, (e2 - c).angle(), (e1 - c).angle());
      if (trim) {
        int k = (dist(p2, b.p(0)) < dist(p2, b.p(1))) ? 0 : 1;
        out.second.v[k].p = e2;
      }
      return out;
    }
  }
  std::vector<SegHit> h;
  if (r <= 1e-12) {
    meet(A.s, B.s, h);
    if (h.empty()) return std::nullopt;
    P2 q = h[0].p;
    for (auto& k : h) if (dist(k.p, p1) + dist(k.p, p2) < dist(q, p1) + dist(q, p2)) q = k.p;
    if (trim) out.first = cutLeg(a, p1, q, q), out.second = cutLeg(b, p2, q, q);
    return out;
  }
  // The centre is r away from both: cross the offsets on each side.
  double best = kInf;
  P2 c{}, t1{}, t2{};
  auto foot = [](const Seg& s, P2 o, P2 pick) {
    if (!s.arc) {
      P2 u = (s.b - s.a).unit();
      return s.a + u * (o - s.a).dot(u);
    }
    (void)pick;
    P2 d = (o - s.c).unit();
    return s.c + d * s.r;
  };
  for (int i = -1; i <= 1; i += 2)
    for (int j = -1; j <= 1; j += 2) {
      Seg oa, ob;
      if (!offsetSeg(A.s, r * i, oa) || !offsetSeg(B.s, r * j, ob)) continue;
      h.clear();
      meet(oa, ob, h);
      for (auto& k : h) {
        P2 f1 = foot(A.s, k.p, p1), f2 = foot(B.s, k.p, p2);
        double score = dist(f1, p1) + dist(f2, p2);
        // Two lines: the right centre lies between the picked halves.
        if (!A.s.arc && !B.s.arc) {
          std::vector<SegHit> x;
          meet(A.s, B.s, x);
          if (!x.empty()) {
            P2 o = x[0].p, u = (A.s.b - A.s.a).unit(), w = (B.s.b - B.s.a).unit();
            if ((p1 - o).dot(u) * (f1 - o).dot(u) < 0 || (p2 - o).dot(w) * (f2 - o).dot(w) < 0) score += 1e100;
          }
        }
        if (score < best) best = score, c = k.p, t1 = f1, t2 = f2;
      }
    }
  if (best >= 1e99) return std::nullopt;
  if (trim) {
    out.first = cutLeg(a, p1, cornerOf(A.s, B.s, p1, p2, t1), t1);
    out.second = cutLeg(b, p2, cornerOf(A.s, B.s, p1, p2, t2), t2);
    for (auto* q : {&out.first, &out.second})
      if (q->type == EType::Line && dist(q->p(0), q->p(1)) < 1e-9) return std::nullopt;
  }
  double s1 = (t1 - c).angle(), s2 = (t2 - c).angle();
  out.arc = norm2pi(s2 - s1) <= kPi ? makeArc(c, r, s1, s2) : makeArc(c, r, s2, s1);
  out.arc->props = a.props;
  return out;
}

std::optional<FilletResult> chamfer(const Entity& a, P2 p1, const Entity& b, P2 p2, double d1, double d2, bool trim) {
  Leg A = legOf(a, p1), B = legOf(b, p2);
  if (!A.ok || !B.ok || A.s.arc || B.s.arc) return std::nullopt;
  std::vector<SegHit> h;
  meet(A.s, B.s, h);
  if (h.empty()) return std::nullopt;
  P2 o = h[0].p, u = (A.s.b - A.s.a).unit(), w = (B.s.b - B.s.a).unit();
  if ((p1 - o).dot(u) < 0) u = -u;
  if ((p2 - o).dot(w) < 0) w = -w;
  P2 q1 = o + u * d1, q2 = o + w * d2;
  FilletResult out{a, b, std::nullopt, false};
  if (trim) out.first = cutLeg(a, p1, o, q1), out.second = cutLeg(b, p2, o, q2);
  if (d1 > 1e-12 || d2 > 1e-12) out.arc = makeLine(q1, q2), out.arc->props = a.props;
  return out;
}

namespace {
template <class F>
Entity corners(const Entity& e, F cut, int* done, int* shortOnes) {
  if (e.type != EType::Polyline) return e;
  int n = int(e.v.size());
  Entity r = e;
  r.v.clear();
  int ok = 0, no = 0;
  // How much of each segment a corner may take.
  for (int i = 0; i < n; ++i) {
    bool inner = e.closed || (i > 0 && i < n - 1);
    const Vertex& cur = e.v[i];
    const Vertex& prev = e.v[(i + n - 1) % n];
    if (!inner || std::fabs(cur.bulge) > 1e-12 || std::fabs(prev.bulge) > 1e-12) {
      r.v.push_back(cur);
      continue;
    }
    P2 a = prev.p, o = cur.p, b = e.v[(i + 1) % n].p;
    if (std::fabs((o - a).unit().cross((b - o).unit())) < 1e-9) {
      r.v.push_back(cur);
      continue;
    }
    P2 q1, q2;
    double bulge = 0;
    if (cut(a, o, b, q1, q2, bulge)) {
      Vertex v1 = cur, v2 = cur;
      v1.p = q1;
      v1.bulge = bulge;
      v1.w0 = v1.w1 = prev.w1;
      v2.p = q2;
      r.v.push_back(v1);
      r.v.push_back(v2);
      ++ok;
    } else {
      r.v.push_back(cur);
      ++no;
    }
  }
  if (done) *done = ok;
  if (shortOnes) *shortOnes = no;
  return r;
}
}  // namespace

Entity filletPolyline(const Entity& e, double r, int* done, int* tooShort) {
  return corners(e, [&](P2 a, P2 o, P2 b, P2& q1, P2& q2, double& bulge) {
    P2 u = (a - o).unit(), w = (b - o).unit();
    double ang = std::acos(std::clamp(u.dot(w), -1.0, 1.0));
    double d = r / std::tan(ang / 2);
    if (d > dist(a, o) + 1e-9 || d > dist(b, o) + 1e-9) return false;
    // Neighbouring corners share a side: allow at most what both can take.
    if (2 * d > dist(a, o) + 1e-9 && dist(a, o) > 0 && e.v.size() > 3 && 2 * d > dist(b, o) + 1e-9) return false;
    q1 = o + u * d;
    q2 = o + w * d;
    double turn = kPi - ang;
    bulge = std::tan(turn / 4) * ((o - a).cross(b - o) > 0 ? 1 : -1);
    return true;
  }, done, tooShort);
}

Entity chamferPolyline(const Entity& e, double d1, double d2, int* done) {
  return corners(e, [&](P2 a, P2 o, P2 b, P2& q1, P2& q2, double&) {
    if (d1 > dist(a, o) + 1e-9 || d2 > dist(b, o) + 1e-9) return false;
    q1 = o + (a - o).unit() * d1;
    q2 = o + (b - o).unit() * d2;
    return true;
  }, done, nullptr);
}

std::vector<Entity> explode(const Entity& e) {
  std::vector<Entity> out;
  if (e.type != EType::Polyline) return out;
  for (int i = 0; i < segCount(e); ++i) {
    Seg s = polySeg(e, i);
    if (segLen(s) < 1e-12) continue;
    Entity q = s.arc ? (s.sweep > 0 ? makeArc(s.c, s.r, s.a0, s.a0 + s.sweep) : makeArc(s.c, s.r, s.a0 + s.sweep, s.a0)) : makeLine(s.a, s.b);
    q.props = e.props;
    out.push_back(q);
  }
  return out;
}

Entity toPolyline(const Entity& e, double tol) {
  Entity r;
  r.type = EType::Polyline;
  r.props = e.props;
  if (e.type == EType::Polyline) return e;
  if (e.type == EType::Line) r.v = {{e.p(0)}, {e.p(1)}};
  else if (e.type == EType::Arc) r.v = {{pointAt(e, e.a0), std::tan((e.a1 - e.a0) / 4)}, {pointAt(e, e.a1)}};
  else if (e.type == EType::Circle) r.v = {{pointAt(e, 0), 1}, {pointAt(e, kPi), 1}}, r.closed = true;
  else {
    for (auto p : flatten(e, tol)) r.v.push_back({p});
    if (isClosed(e) && r.v.size() > 2) r.v.pop_back(), r.closed = true;
  }
  return r;
}

std::vector<Entity> join(const std::vector<Entity>& in, double tol, std::vector<int>* used, bool gaps) {
  struct Item { Entity e; std::vector<int> src; bool alive = true; };
  std::vector<Item> it;
  std::vector<int> ref(in.size(), -1);
  for (std::size_t i = 0; i < in.size(); ++i) {
    bool ok = in[i].isCurve() && !isClosed(in[i]) && in[i].type != EType::XLine && in[i].type != EType::Ray;
    it.push_back({in[i], {int(i)}, ok});
    if (!ok) ref[i] = -2;
  }
  auto ends = [](const Entity& e) { Range r = range(e); return std::pair<P2, P2>{pointAt(e, r.lo), pointAt(e, r.hi)}; };
  bool again = true;
  while (again) {
    again = false;
    for (std::size_t i = 0; i < it.size() && !again; ++i) {
      if (!it[i].alive) continue;
      for (std::size_t j = i + 1; j < it.size() && !again; ++j) {
        if (!it[j].alive) continue;
        Entity &a = it[i].e, &b = it[j].e;
        auto merge = [&](const Entity& m) {
          Entity k = m;
          k.props = a.props;
          a = k;
          it[i].src.insert(it[i].src.end(), it[j].src.begin(), it[j].src.end());
          it[j].alive = false;
          again = true;
        };
        // Lines on one infinite line become one line, across gaps too unless these are to stay.
        if (a.type == EType::Line && b.type == EType::Line) {
          P2 u = (a.p(1) - a.p(0)).unit();
          if (std::fabs(u.cross(b.p(0) - a.p(0))) < tol && std::fabs(u.cross(b.p(1) - a.p(0))) < tol) {
            double lo = 0, hi = dist(a.p(0), a.p(1));
            const double b0 = (b.p(0) - a.p(0)).dot(u), b1 = (b.p(1) - a.p(0)).dot(u);
            if (!gaps && (std::min(b0, b1) > hi + tol || std::max(b0, b1) < lo - tol)) continue;
            for (P2 q : {b.p(0), b.p(1)}) lo = std::min(lo, (q - a.p(0)).dot(u)), hi = std::max(hi, (q - a.p(0)).dot(u));
            merge(makeLine(a.p(0) + u * lo, a.p(0) + u * hi));
            break;
          }
        }
        // Arcs of one circle that touch.
        if (a.type == EType::Arc && b.type == EType::Arc && dist(a.p(), b.p()) < tol && std::fabs(a.radius - b.radius) < tol) {
          double L = (a.a1 - a.a0) + (b.a1 - b.a0);
          bool ab = dist(pointAt(a, a.a1), pointAt(b, b.a0)) < tol, ba = dist(pointAt(b, b.a1), pointAt(a, a.a0)) < tol;
          if (ab && ba && std::fabs(L - 2 * kPi) < 1e-6) { merge(makeCircle(a.p(), a.radius)); it[i].alive = true; break; }
          if (ab) { merge(makeArc(a.p(), a.radius, a.a0, a.a0 + L)); break; }
          if (ba) { merge(makeArc(a.p(), a.radius, b.a0, b.a0 + L)); break; }
        }
        if (isClosed(a) || isClosed(b)) continue;
        if (a.type == EType::Ellipse || b.type == EType::Ellipse || a.type == EType::Spline || b.type == EType::Spline) continue;
        auto [a0, a1] = ends(a);
        auto [b0, b1] = ends(b);
        Entity x = toPolyline(a), y = toPolyline(b);
        if (dist(a1, b0) <= tol) {}
        else if (dist(a1, b1) <= tol) y = reversed(y);
        else if (dist(a0, b1) <= tol) std::swap(x, y);
        else if (dist(a0, b0) <= tol) x = reversed(x);
        else continue;
        x.v.back().bulge = y.v.front().bulge;
        x.v.back().w0 = y.v.front().w0;
        x.v.back().w1 = y.v.front().w1;
        x.v.insert(x.v.end(), y.v.begin() + 1, y.v.end());
        if (x.v.size() > 2 && dist(x.v.front().p, x.v.back().p) <= tol) x.v.pop_back(), x.closed = true;
        merge(x);
      }
    }
  }
  std::vector<Entity> out;
  for (auto& k : it)
    if (k.alive && ref[k.src[0]] != -2) {
      for (int s : k.src) ref[s] = int(out.size());
      out.push_back(k.e);
    }
  if (used) *used = ref;
  return out;
}

bool stretch(Entity& e, const std::vector<std::vector<P2>>& w, P2 d) {
  auto in = [&](P2 p) {
    for (auto& q : w) if (insidePolygon(q, p)) return true;
    return false;
  };
  switch (e.type) {
    case EType::Circle:
    case EType::Ellipse:
    case EType::Point:
    case EType::Text:
    case EType::MText:
    case EType::Insert:
    case EType::AttDef:
      if (!in(e.p())) return false;
      transform(e, Xform::move(d));
      return true;
    case EType::Arc: {
      P2 a = pointAt(e, e.a0), b = pointAt(e, e.a1);
      bool ia = in(a), ib = in(b);
      if (!ia && !ib) return false;
      if (ia && ib) { transform(e, Xform::move(d)); return true; }
      // Keep the rise of the arc.
      double bulge = std::tan((e.a1 - e.a0) / 4), rise = bulge * dist(a, b) / 2;
      if (ia) a = a + d;
      else b = b + d;
      double c = dist(a, b);
      if (c < 1e-12) return false;
      Seg s = bulgeSeg(a, b, 2 * rise / c, 0, 1);
      Props p = e.props;
      e = makeArc(s.c, s.r, s.a0, s.a0 + s.sweep);
      e.props = p;
      return true;
    }
    case EType::Hatch: {
      bool all = true;
      for (auto& l : e.loops) for (auto& q : l) all = all && in(q.p);
      if (!all) return false;
      transform(e, Xform::move(d));
      return true;
    }
    case EType::Spline: {
      bool any = false;
      if (!e.fit.empty()) {
        for (auto& f : e.fit) if (in(f)) f = f + d, any = true;
        if (any) {
          Props p = e.props;
          bool c = e.closed;
          auto pts = e.fit;
          e = splineThrough(pts, c);
          e.props = p;
        }
        return any;
      }
      for (auto& q : e.v) if (in(q.p)) q.p = q.p + d, any = true;
      return any;
    }
    default: {
      bool any = false;
      for (auto& q : e.v) if (in(q.p)) q.p = q.p + d, any = true;
      return any;
    }
  }
}

// ---- selection -------------------------------------------------------------------------------------

namespace {
bool segCrossesPath(const Seg& s, const std::vector<P2>& path, bool closed) {
  std::size_t n = path.size();
  std::vector<SegHit> h;
  for (std::size_t i = 0; i + (closed ? 0 : 1) < n; ++i) {
    Seg q = lineSeg(path[i], path[(i + 1) % n]);
    h.clear();
    meet(s, q, h);
    for (auto& k : h)
      if ((k.u1 >= -1e-12 || s.extLo) && (k.u1 <= 1 + 1e-12 || s.extHi) && k.u2 >= -1e-12 && k.u2 <= 1 + 1e-12) return true;
  }
  return false;
}
std::vector<Seg> drawnSegs(const Entity& e) {
  if (e.isCurve()) return segs(e);
  std::vector<Seg> out;
  for (auto& o : outline(e))
    for (std::size_t i = 0; i < o.size(); ++i) out.push_back(lineSeg(o[i], o[(i + 1) % o.size()]));
  if (e.type == EType::Leader || e.type == EType::Dimension)
    for (std::size_t i = 1; i < e.v.size(); ++i) out.push_back(lineSeg(e.v[i - 1].p, e.v[i].p));
  return out;
}
}  // namespace

bool windowed(const Entity& e, const std::vector<P2>& poly) {
  if (e.type == EType::XLine || e.type == EType::Ray) return false;
  Box2 pb;
  for (auto p : poly) pb.add(p);
  Box2 b = bounds(e);
  if (!pb.contains(b)) return false;
  auto ss = drawnSegs(e);
  if (ss.empty()) {
    for (auto& q : e.v) if (!insidePolygon(poly, q.p)) return false;
    return !e.v.empty();
  }
  for (auto& s : ss) if (!insidePolygon(poly, s.a) || !insidePolygon(poly, s.b) || segCrossesPath(s, poly, true)) return false;
  return true;
}
bool crossed(const Entity& e, const std::vector<P2>& poly) {
  Box2 pb;
  for (auto p : poly) pb.add(p);
  if (e.type != EType::XLine && e.type != EType::Ray && !pb.overlaps(bounds(e))) return false;
  auto ss = drawnSegs(e);
  if (ss.empty()) {
    for (auto& q : e.v) if (insidePolygon(poly, q.p)) return true;
    return false;
  }
  for (auto& s : ss) if (insidePolygon(poly, s.a) || segCrossesPath(s, poly, true)) return true;
  return false;
}
bool fenced(const Entity& e, const std::vector<P2>& path) {
  for (auto& s : drawnSegs(e)) if (segCrossesPath(s, path, false)) return true;
  return false;
}

// ---- snaps ---------------------------------------------------------------------------------------------

const char* snapName(Snap s) {
  switch (s) {
    case SnapEnd: return "Endpoint";
    case SnapMid: return "Midpoint";
    case SnapCenter: return "Center";
    case SnapNode: return "Node";
    case SnapQuadrant: return "Quadrant";
    case SnapIntersection: return "Intersection";
    case SnapInsertion: return "Insertion";
    case SnapPerpendicular: return "Perpendicular";
    case SnapTangent: return "Tangent";
    case SnapNearest: return "Nearest";
    case SnapGeoCenter: return "Geometric Center";
    case SnapAppInt: return "Apparent Intersection";
    case SnapExtension: return "Extension";
    case SnapParallel: return "Parallel";
  }
  return "";
}

void staticSnaps(const Entity& e, unsigned m, std::vector<SnapPoint>& out) {
  auto put = [&](P2 p, Snap k) { if (m & k) out.push_back({p, k}); };
  switch (e.type) {
    case EType::Point: put(e.p(), SnapNode); break;
    case EType::Line: put(e.p(0), SnapEnd); put(e.p(1), SnapEnd); put((e.p(0) + e.p(1)) * 0.5, SnapMid); break;
    case EType::Ray: put(e.p(0), SnapEnd); break;
    case EType::XLine: put(e.p(0), SnapMid); break;
    case EType::Circle:
    case EType::Arc:
    case EType::Ellipse: {
      put(e.p(), SnapCenter);
      Range r = range(e);
      if (!isClosed(e)) {
        put(pointAt(e, r.lo), SnapEnd);
        put(pointAt(e, r.hi), SnapEnd);
        put(e.type == EType::Arc ? pointAt(e, (r.lo + r.hi) / 2) : pointAt(e, paramAtLength(e, length(e) / 2)), SnapMid);
      }
      if (m & SnapQuadrant)
        for (int k = 0; k < 4; ++k) {
          double t = r.lo + norm2pi(k * kPi / 2 - r.lo);
          if (t <= r.hi + 1e-12) put(pointAt(e, t), SnapQuadrant);
        }
      break;
    }
    case EType::Polyline: {
      for (auto& q : e.v) put(q.p, SnapEnd);
      if (m & (SnapMid | SnapCenter))
        for (int i = 0; i < segCount(e); ++i) {
          Seg s = polySeg(e, i);
          put(s.at(0.5), SnapMid);
          if (s.arc) put(s.c, SnapCenter);
        }
      if ((m & SnapGeoCenter) && e.closed && e.v.size() > 2) {
        // Centroid of the area.
        auto q = flattenLoop(e.v, true, 0);
        double A = 0;
        P2 c{}, o = q[0];
        for (std::size_t i = 0; i < q.size(); ++i) {
          P2 a = q[i] - o, b = q[(i + 1) % q.size()] - o;
          double k = a.cross(b);
          A += k;
          c = c + (a + b) * k;
        }
        if (std::fabs(A) > 1e-14) put(o + c / (3 * A), SnapGeoCenter);
      }
      break;
    }
    case EType::Spline:
      if (e.v.size() > 1) {
        Range r = range(e);
        if (!isClosed(e)) put(pointAt(e, r.lo), SnapEnd), put(pointAt(e, r.hi), SnapEnd);
        if (m & SnapMid) put(pointAt(e, paramAtLength(e, length(e) / 2)), SnapMid);
      }
      break;
    case EType::Solid: for (auto& q : e.v) put(q.p, SnapEnd); break;
    case EType::Leader:
      for (auto& q : e.v) put(q.p, SnapEnd);
      break;
    case EType::Dimension: for (auto& q : e.v) put(q.p, SnapNode); break;
    case EType::Text:
    case EType::MText:
    case EType::AttDef:
    case EType::Insert: put(e.p(), SnapInsertion); break;
    default: break;
  }
}

void relativeSnaps(const Entity& e, unsigned m, P2 at, std::optional<P2> from, std::vector<SnapPoint>& out) {
  if (!e.isCurve()) return;
  if (m & SnapNearest) out.push_back({pointAt(e, closest(e, at)), SnapNearest});
  if (!from) return;
  if (m & SnapPerpendicular) {
    for (auto& s : segs(e)) {
      if (approx(e)) break;
      if (!s.arc) {
        P2 u = (s.b - s.a).unit();
        P2 f = s.a + u * (*from - s.a).dot(u);
        out.push_back({f, SnapPerpendicular});  // also on the line's extension, as drafters expect
      } else if (dist(*from, s.c) > 1e-12) {
        P2 d = (*from - s.c).unit();
        for (int k = -1; k <= 1; k += 2) {
          P2 f = s.c + d * (s.r * k);
          double u = arcU(s, f);
          if (u >= -1e-9 && u <= 1 + 1e-9) out.push_back({f, SnapPerpendicular});
        }
      }
    }
    if (approx(e)) {
      double t = closest(e, at);
      for (int i = 0; i < 20; ++i) {
        P2 p = pointAt(e, t), d = tangentAt(e, t);
        double g = (p - *from).dot(d), h = 1e-6 * (1 + std::fabs(t));
        P2 p2 = pointAt(e, t + h), d2 = tangentAt(e, t + h);
        double gd = ((p2 - *from).dot(d2) - g) / h;
        if (std::fabs(gd) < 1e-300) break;
        t -= g / gd;
      }
      Range r = range(e);
      if (t >= r.lo && t <= r.hi) out.push_back({pointAt(e, t), SnapPerpendicular});
    }
  }
  if (m & SnapTangent)
    for (auto& s : segs(e)) {
      if (!s.arc) continue;
      double L = dist(*from, s.c);
      if (L <= s.r * (1 + 1e-12)) continue;
      double base = (*from - s.c).angle(), g = std::acos(s.r / L);
      for (int k = -1; k <= 1; k += 2) {
        P2 f = polar(s.c, base + k * g, s.r);
        double u = arcU(s, f);
        if (u >= -1e-9 && u <= 1 + 1e-9) out.push_back({f, SnapTangent});
      }
    }
}

// ---- grips ---------------------------------------------------------------------------------------------

std::vector<Grip> grips(const Entity& e) {
  std::vector<Grip> g;
  switch (e.type) {
    case EType::Line: g = {{e.p(0), 0}, {e.p(1), 1}, {(e.p(0) + e.p(1)) * 0.5, 2, true}}; break;
    case EType::XLine:
    case EType::Ray: g = {{e.p(0), 0}, {e.p(1), 1}}; break;
    case EType::Circle:
      g.push_back({e.p(), 0, true});
      for (int k = 0; k < 4; ++k) g.push_back({polar(e.p(), k * kPi / 2, e.radius), k + 1});
      break;
    case EType::Arc: g = {{e.p(), 0, true}, {pointAt(e, e.a0), 1}, {pointAt(e, e.a1), 2}, {pointAt(e, (e.a0 + e.a1) / 2), 3}}; break;
    case EType::Ellipse:
      g.push_back({e.p(), 0, true});
      for (int k = 0; k < 4; ++k) g.push_back({pointAt(e, k * kPi / 2), k + 1});
      break;
    case EType::Polyline: {
      for (std::size_t i = 0; i < e.v.size(); ++i) g.push_back({e.v[i].p, int(i)});
      for (int i = 0; i < segCount(e); ++i) g.push_back({polySeg(e, i).at(0.5), int(e.v.size()) + i, true});
      break;
    }
    case EType::Spline:
      if (!e.fit.empty()) for (std::size_t i = 0; i < e.fit.size(); ++i) g.push_back({e.fit[i], int(i)});
      else for (std::size_t i = 0; i < e.v.size(); ++i) g.push_back({e.v[i].p, int(i)});
      break;
    case EType::Hatch: {
      Box2 b = bounds(e);
      if (b.valid()) g.push_back({b.center(), 0, true});
      break;
    }
    case EType::Image: {
      if (e.v.size() < 3) break;
      P2 a = e.p(0), b = e.p(1), d = e.p(2), c = b + d - a;
      g = {{(a + c) * 0.5, 0, true}, {a, 1}, {b, 2}, {c, 3}, {d, 4}};
      break;
    }
    case EType::Viewport: {
      P2 c = e.p(), h{e.sx / 2, e.sy / 2};
      if (!e.loops.empty() && e.loops[0].size() <= 40) {
        g = {{c, 0, true}};
        for (P2 p : viewportOutline(e)) g.push_back({p, int(g.size())});
        break;
      }
      g = {{c, 0, true}, {c - h, 1}, {{c.x + h.x, c.y - h.y}, 2}, {c + h, 3}, {{c.x - h.x, c.y + h.y}, 4}};
      break;
    }
    default: for (std::size_t i = 0; i < e.v.size(); ++i) g.push_back({e.v[i].p, int(i)});
  }
  return g;
}

void moveGrip(Entity& e, int i, P2 to) {
  switch (e.type) {
    case EType::Image: {
      // A corner makes it larger or smaller, the opposite corner stays.
      P2 a = e.p(0), b = e.p(1), d = e.p(2), c = b + d - a, all[] = {a, b, c, d};
      if (i == 0) { transform(e, Xform::move(to - (a + c) * 0.5)); break; }
      if (i > 4) break;
      P2 hold = all[(i + 1) % 4], was = all[i - 1] - hold;
      double k = (to - hold).dot(was) / std::max(was.dot(was), 1e-300);
      if (k > 1e-6) transform(e, Xform::scale(hold, k, k));
      break;
    }
    case EType::Viewport: {
      if (i == 0) { e.v[0].p = to; break; }
      if (!e.loops.empty() && e.loops[0].size() <= 40) {
        auto q = viewportOutline(e);
        if (i <= int(q.size())) q[std::size_t(i - 1)] = to, setViewportOutline(e, q);
        break;
      }
      P2 h{e.sx / 2, e.sy / 2}, sgn{i == 1 || i == 4 ? -1.0 : 1.0, i < 3 ? -1.0 : 1.0};
      P2 other = e.p() - P2{h.x * sgn.x, h.y * sgn.y};
      e.sx = std::max(0.01, std::fabs(to.x - other.x));
      e.sy = std::max(0.01, std::fabs(to.y - other.y));
      e.v[0].p = (to + other) * 0.5;
      break;
    }
    case EType::Line:
      if (i == 2) transform(e, Xform::move(to - (e.p(0) + e.p(1)) * 0.5));
      else e.v[i].p = to;
      break;
    case EType::Circle:
      if (i == 0) e.v[0].p = to;
      else if (dist(to, e.p()) > 1e-12) e.radius = dist(to, e.p());
      break;
    case EType::Arc: {
      if (i == 0) { e.v[0].p = to; break; }
      P2 a = pointAt(e, e.a0), b = pointAt(e, e.a1), m = pointAt(e, (e.a0 + e.a1) / 2);
      (i == 1 ? a : i == 2 ? b : m) = to;
      if (auto n = arc3(a, m, b)) e.v = n->v, e.radius = n->radius, e.a0 = n->a0, e.a1 = n->a1;
      break;
    }
    case EType::Ellipse:
      if (i == 0) e.v[0].p = to;
      else if (i % 2) {
        double L = dist(to, e.p()), s = e.major.len() * e.ratio;
        if (L > 1e-12) e.major = e.major.unit() * L, e.ratio = s / L;
      } else if (dist(to, e.p()) > 1e-12) e.ratio = dist(to, e.p()) / e.major.len();
      if (e.ratio > 1) {
        // The long axis is always the major one.
        P2 n = e.major.perp() * e.ratio;
        e.ratio = 1 / e.ratio;
        e.major = n;
        if (!isClosed(e)) e.a0 -= kPi / 2, e.a1 -= kPi / 2;
        if (e.a0 < 0) e.a0 += 2 * kPi, e.a1 += 2 * kPi;
      }
      break;
    case EType::Polyline: {
      int n = int(e.v.size());
      if (i < n) { e.v[i].p = to; break; }
      int s = i - n;
      Seg q = polySeg(e, s);
      if (q.arc) {
        if (auto k = arc3(q.a, to, q.b)) {
          double sw = k->a1 - k->a0;
          bool ccw = (to - q.a).cross(q.b - q.a) > 0;
          e.v[s].bulge = std::tan(sw / 4) * (ccw ? 1 : -1);
        }
      } else {
        P2 d = to - q.at(0.5);
        e.v[s].p = e.v[s].p + d;
        e.v[(s + 1) % n].p = e.v[(s + 1) % n].p + d;
      }
      break;
    }
    case EType::Spline:
      if (!e.fit.empty()) {
        e.fit[i] = to;
        if (e.closed && (i == 0 || i == int(e.fit.size()) - 1)) e.fit.front() = e.fit.back() = to;
        Props p = e.props;
        bool c = e.closed;
        auto f = e.fit;
        e = splineThrough(f, c);
        e.props = p;
      } else e.v[i].p = to;
      break;
    case EType::Hatch: {
      Box2 b = bounds(e);
      transform(e, Xform::move(to - b.center()));
      break;
    }
    case EType::Insert: transform(e, Xform::move(to - e.p())); break;
    default:
      if (i < int(e.v.size())) e.v[i].p = to;
  }
}

}  // namespace ak::draft
