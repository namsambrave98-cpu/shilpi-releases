#include <akriti/draft/entity.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>
#include <array>
#include <cstdio>

namespace ak::draft {

Xform Xform::rotate(P2 o, double g) {
  double c = std::cos(g), s = std::sin(g);
  // Keep quarter turns exact, so rotated drawings stay on the grid.
  if (std::fabs(c) < 1e-15) c = 0;
  if (std::fabs(s) < 1e-15) s = 0;
  return {c, s, -s, c, o.x - c * o.x + s * o.y, o.y - s * o.x - c * o.y};
}
Xform Xform::scale(P2 o, double sx, double sy) { return {sx, 0, 0, sy, o.x * (1 - sx), o.y * (1 - sy)}; }
Xform Xform::mirror(P2 p, P2 q) {
  P2 u = (q - p).unit();
  double a = u.x * u.x - u.y * u.y, b = 2 * u.x * u.y;
  Xform m{a, b, b, -a, 0, 0};
  P2 r = m(p);
  m.tx = p.x - r.x;
  m.ty = p.y - r.y;
  return m;
}

namespace {
struct TN { EType t; const char* n; };
constexpr std::array<TN, 20> kNames{{{EType::Point, "POINT"}, {EType::Line, "LINE"}, {EType::XLine, "XLINE"}, {EType::Ray, "RAY"},
  {EType::Circle, "CIRCLE"}, {EType::Arc, "ARC"}, {EType::Ellipse, "ELLIPSE"}, {EType::Polyline, "LWPOLYLINE"}, {EType::Spline, "SPLINE"},
  {EType::Solid, "SOLID"}, {EType::Text, "TEXT"}, {EType::MText, "MTEXT"}, {EType::Dimension, "DIMENSION"}, {EType::Leader, "LEADER"}, {EType::Viewport, "VIEWPORT"},
  {EType::Hatch, "HATCH"}, {EType::Insert, "INSERT"}, {EType::AttDef, "ATTDEF"}, {EType::Wipeout, "WIPEOUT"}, {EType::Image, "IMAGE"}}};
}  // namespace

const char* typeName(EType t) {
  for (auto& k : kNames) if (k.t == t) return k.n;
  return "?";
}
std::optional<EType> typeFromName(const std::string& s) {
  for (auto& k : kNames) if (s == k.n) return k.t;
  return std::nullopt;
}

Entity makeLine(P2 a, P2 b) { Entity e; e.type = EType::Line; e.v = {{a}, {b}}; return e; }
Entity makeCircle(P2 c, double r) { Entity e; e.type = EType::Circle; e.v = {{c}}; e.radius = r; e.closed = true; return e; }
Entity makeArc(P2 c, double r, double a0, double a1) {
  Entity e;
  e.type = EType::Arc;
  e.v = {{c}};
  e.radius = r;
  e.a0 = norm2pi(a0);
  e.a1 = norm2pi(a1);
  if (e.a1 <= e.a0 + 1e-12) e.a1 += 2 * kPi;
  return e;
}
Entity makePolyline(const std::vector<P2>& pts, bool closed) {
  Entity e;
  e.type = EType::Polyline;
  for (auto p : pts) e.v.push_back({p});
  e.closed = closed;
  return e;
}
Entity makeText(P2 at, const std::string& s, double h, double rot) {
  Entity e;
  e.type = EType::Text;
  e.v = {{at}};
  e.text = s;
  e.height = h;
  e.rotation = rot;
  e.attach = 0;
  return e;
}

std::optional<Entity> circle3(P2 a, P2 b, P2 c) {
  P2 u = b - a, w = c - a;
  double d = 2 * u.cross(w);
  if (std::fabs(d) < 1e-12 * (1 + u.dot(u) + w.dot(w))) return std::nullopt;
  double uu = u.dot(u), ww = w.dot(w);
  P2 o = a + P2{(w.y * uu - u.y * ww) / d, (u.x * ww - w.x * uu) / d};
  return makeCircle(o, dist(o, a));
}
std::optional<Entity> arc3(P2 a, P2 b, P2 c) {
  auto k = circle3(a, b, c);
  if (!k) return std::nullopt;
  P2 o = k->p();
  double s = (a - o).angle(), e = (c - o).angle();
  return (b - a).cross(c - a) > 0 ? makeArc(o, k->radius, s, e) : makeArc(o, k->radius, e, s);
}

// Interpolating cubic: solve for the Bezier-free B-spline control points with
// natural ends (clamped knots, chord-length parameters).
Entity splineThrough(const std::vector<P2>& in, bool closed) {
  Entity e;
  e.type = EType::Spline;
  std::vector<P2> q;
  for (auto p : in) if (q.empty() || dist(q.back(), p) > 1e-12) q.push_back(p);
  if (closed && q.size() > 2 && dist(q.front(), q.back()) > 1e-12) q.push_back(q.front());
  e.fit = q;
  int n = int(q.size()) - 1;
  if (n < 1) return e;
  if (n == 1) {
    e.degree = 1;
    e.v = {{q[0]}, {q[1]}};
    e.knots = {0, 0, 1, 1};
    return e;
  }
  std::vector<double> t(n + 1, 0.0);
  for (int i = 1; i <= n; ++i) t[i] = t[i - 1] + dist(q[i], q[i - 1]);
  // Piecewise cubic through q with continuous second derivative: solve for tangents m.
  std::vector<double> lo(n + 1, 0), di(n + 1, 0), up(n + 1, 0);
  std::vector<P2> r(n + 1);
  auto h = [&](int i) { return t[i + 1] - t[i]; };
  std::vector<P2> m(n + 1);
  if (closed && n > 2) {
    // Cyclic system through Sherman-Morrison is overkill for drafting sizes: iterate instead.
    for (int i = 0; i <= n; ++i) {
      int a = (i - 1 + n) % n, b = (i + 1) % n, k = i % n;
      m[i] = (q[b] - q[a]) / (h(a) + h(k));
    }
    for (int it = 0; it < 200; ++it) {
      double err = 0;
      for (int i = 0; i < n; ++i) {
        int a = (i - 1 + n) % n;
        double ha = h(a), hb = h(i);
        P2 da = (q[i == 0 ? n : i] - q[a]) / ha, db = (q[i + 1] - q[i]) / hb;
        P2 nw = ((da * hb + db * ha) * 3.0 - m[a] * hb - m[i + 1 == n ? 0 : i + 1] * ha) / (2 * (ha + hb));
        err = std::max(err, dist(nw, m[i]));
        m[i] = nw;
      }
      if (err < 1e-13) break;
    }
    m[n] = m[0];
  } else {
    di[0] = 2; up[0] = 1; r[0] = (q[1] - q[0]) * (3 / h(0));
    di[n] = 2; lo[n] = 1; r[n] = (q[n] - q[n - 1]) * (3 / h(n - 1));
    for (int i = 1; i < n; ++i) {
      double ha = h(i - 1), hb = h(i);
      lo[i] = hb; di[i] = 2 * (ha + hb); up[i] = ha;
      r[i] = ((q[i] - q[i - 1]) * (hb / ha) + (q[i + 1] - q[i]) * (ha / hb)) * 3.0;
    }
    for (int i = 1; i <= n; ++i) {
      double w = lo[i] / di[i - 1];
      di[i] -= w * up[i - 1];
      r[i] = r[i] - r[i - 1] * w;
    }
    m[n] = r[n] / di[n];
    for (int i = n - 1; i >= 0; --i) m[i] = (r[i] - m[i + 1] * up[i]) / di[i];
  }
  // C2 cubic with simple interior knots: control points at the Greville sites.
  e.degree = 3;
  e.closed = closed;
  e.knots = {t[0], t[0], t[0]};
  for (double k : t) e.knots.push_back(k);
  e.knots.insert(e.knots.end(), 3, t[n]);
  e.v.push_back({q[0]});
  e.v.push_back({q[0] + m[0] * (h(0) / 3)});
  // Interior control points by blossoming each span's Bezier form.
  for (int i = 1; i < n; ++i) {
    // P_{i+1} = blossom of span i-1 at (t[i-1], t[i], t[i+1])
    P2 b1 = q[i - 1] + m[i - 1] * (h(i - 1) / 3), b2 = q[i] - m[i] * (h(i - 1) / 3), b3 = q[i];
    double u = (t[i + 1] - t[i - 1]) / h(i - 1);
    // blossom f(0,1,u) over Bezier b0..b3 = lerp(b1.. ) : f(0,1,u) = (1-u) f(0,1,0) + u f(0,1,1) = (1-u) b1 + u b2
    (void)b3;
    e.v.push_back({b1 * (1 - u) + b2 * u});
  }
  e.v.push_back({q[n] - m[n] * (h(n - 1) / 3)});
  e.v.push_back({q[n]});
  return e;
}

void transform(Entity& e, const Xform& m) {
  const bool mir = m.mirrored();
  const double s = m.scale();
  auto turn = [&](double ang) { return m.dir(polar({}, ang, 1)).angle(); };
  if ((e.type == EType::Circle || e.type == EType::Arc) && !m.uniform()) {
    // A circle scaled unevenly is an ellipse.
    Entity el = e;
    el.type = EType::Ellipse;
    el.major = {e.radius, 0};
    el.ratio = 1;
    if (e.type == EType::Circle) el.a0 = 0, el.a1 = 2 * kPi;
    e = el;
  }
  switch (e.type) {
    case EType::Circle:
      e.radius *= s;
      break;
    case EType::Arc: {
      double a = turn(e.a0), b = turn(e.a1), sweep = e.a1 - e.a0;
      e.radius *= s;
      e.a0 = norm2pi(mir ? b : a);
      e.a1 = e.a0 + sweep;
      break;
    }
    case EType::Ellipse: {
      P2 u = e.major, w = e.major.perp() * e.ratio;
      P2 U = m.dir(u), W = m.dir(w);
      // New axes of the image: rotate the pair of conjugate radii until they are square.
      double t = 0.5 * std::atan2(2 * U.dot(W), U.dot(U) - W.dot(W));
      P2 A = U * std::cos(t) + W * std::sin(t), B = W * std::cos(t) - U * std::sin(t);
      double off = t;
      if (B.len() > A.len()) {
        P2 k = A;
        A = B;
        B = -k;
        off += kPi / 2;
      }
      bool flip = A.cross(B) < 0;
      double sweep = e.a1 - e.a0;
      double n0 = e.a0 - off, n1 = e.a1 - off;
      e.major = A;
      e.ratio = A.len() > 0 ? B.len() / A.len() : 1;
      if (sweep >= 2 * kPi - 1e-9) e.a0 = 0, e.a1 = 2 * kPi;
      else {
        e.a0 = norm2pi(flip ? -n1 : n0);
        e.a1 = e.a0 + sweep;
      }
      break;
    }
    case EType::Polyline:
      for (auto& q : e.v) {
        if (mir) q.bulge = -q.bulge;
        q.w0 *= s;
        q.w1 *= s;
      }
      break;
    case EType::Spline:
      for (auto& f : e.fit) f = m(f);
      break;
    case EType::Text:
    case EType::MText:
    case EType::AttDef: {
      // Mirrored text stays readable, as with MIRRTEXT 0.
      e.height *= s;
      e.boxWidth *= s;
      double r = turn(e.rotation);
      if (mir) {
        r = std::remainder(r, 2 * kPi);
        if (r > kPi / 2 + 1e-9 || r <= -kPi / 2 + 1e-9) r += kPi;
      }
      e.rotation = std::remainder(r, 2 * kPi);
      break;
    }
    case EType::Dimension:
      e.block.clear();                                   // the picture that came with it shows the old place
      if (e.dim == "Linear") {
        double r = std::remainder(turn(e.rotation), kPi);
        e.rotation = std::fabs(r) < 1e-12 ? 0 : r;
      }
      if (e.dim == "ArcLength" && mir && e.v.size() > 2) std::swap(e.v[1].p, e.v[2].p);
      if (e.dim == "Ordinate") e.rotation = std::remainder(turn(e.rotation), 2 * kPi);
      for (auto& f : e.fit) f = m(f);
      break;
    case EType::Hatch:
      for (auto& f : e.fit) f = m(f);
      for (auto& l : e.loops)
        for (auto& q : l) {
          q.p = m(q.p);
          if (mir) q.bulge = -q.bulge;
        }
      e.patternScale *= s;
      for (auto& l : e.patternLines) {
        double g = l.angle * kPi / 180;
        l.angle = turn(g) * 180 / kPi;
        l.origin = m(l.origin);
        l.step = {l.step.x * s, l.step.y * (mir ? -s : s)};
        for (auto& d : l.dashes) d *= s;
      }
      e.patternAngle = mir ? -(e.patternAngle - 0) + 2 * turn(0) - turn(0) : e.patternAngle + turn(0);
      break;
    case EType::Insert: {
      P2 X = m.dir(polar({}, e.rotation, 1)), Y = m.dir(polar({}, e.rotation + kPi / 2, 1));
      e.rotation = X.angle();
      e.sx *= X.len();
      e.sy *= Y.len() * (X.cross(Y) < 0 ? -1 : 1);
      for (auto& a : e.attribs) {
        a.pos = m(a.pos);
        a.height *= s;
        a.rotation = std::remainder(turn(a.rotation), 2 * kPi);
      }
      break;
    }
    case EType::Leader:                                  // the other lines of a multileader
      for (auto& l : e.loops) for (auto& q : l) q.p = m(q.p);
      if (e.dim == "MULTILEADER") e.height *= s;
      break;
    case EType::Viewport:
      if (!e.loops.empty() && e.v.size() > 1) {          // its outline turns with it, the view does not
        auto q = viewportOutline(e);
        for (P2& p : q) p = m(p);
        const P2 look = e.p(1);
        e.patternScale *= s;
        setViewportOutline(e, q);
        e.v[1].p = look;
        return;
      }
      e.sx *= s;
      e.sy *= s;
      e.patternScale *= s;
      if (!e.v.empty()) e.v[0].p = m(e.v[0].p);
      return;                                            // the model point it looks at stays
    default: break;
  }
  for (auto& q : e.v) q.p = m(q.p);
}

std::string Gradient::text() const {
  char b[40];
  std::snprintf(b, sizeof b, "|%u|%u|", unsigned(from), unsigned(to));
  std::string s = std::to_string(shift);
  return name + b + s;
}
std::optional<Gradient> gradient(const Entity& e) {
  if (e.type != EType::Hatch || e.block.empty()) return std::nullopt;
  auto k = e.block.find('|');
  Gradient g;
  g.name = e.block.substr(0, k);
  unsigned a = 0, b = 0;
  float s = 0;
  if (k == std::string::npos || std::sscanf(e.block.c_str() + k, "|%u|%u|%f", &a, &b, &s) < 2) return std::nullopt;
  g.from = a & 0xFFFFFF;
  g.to = b & 0xFFFFFF;
  g.shift = double(s);
  return g;
}

}  // namespace ak::draft
