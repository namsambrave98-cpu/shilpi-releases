#include <akriti/parts/light.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ak::parts {

namespace {
constexpr double kPi = 3.14159265358979323846;

void mix(std::uint64_t& h, double v) {
  const std::int64_t q = std::llround(v * 1e4);
  h = (h ^ static_cast<std::uint64_t>(q)) * 1099511628211ull;
}
void mix(std::uint64_t& h, const Vec3& v) { mix(h, v.x), mix(h, v.y), mix(h, v.z); }
void mix(std::uint64_t& h, const std::string& s) {
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  h = (h ^ 0xff) * 1099511628211ull;
}

// The corners of a member's starting length, stretched where a fitting may move an end.
struct Span {
  double s0, s1;
};
Span spanOf(const Part& p) {
  Span sp{0, p.length};
  const double reach = 2 * (p.section.h + p.section.b) + 1000;
  for (auto& c : p.cuts)
    if (c.kind == Cut::Plane && c.fitting) {
      if (c.atEnd == 0) sp.s0 = std::min(sp.s0, c.point.x - reach);
      else sp.s1 = std::max(sp.s1, c.point.x + reach);
    }
  return sp;
}

// Where a prism cut meets this slab, as shapes to take away from it.
void prismOnSlab(const Slab& sl, const Cut& c, double sMin, double sMax, double qMax, std::vector<Loop>& away) {
  if (c.outline.size() < 3) return;
  const Vec3 u = c.dir.normalized();
  const double alongN = u.dot(sl.n);
  if (std::fabs(alongN) > 0.95) {
    // Seen straight on: project the outline along the cut's direction onto the slab.
    // Does the stretch of the cut reach the slab at all?
    const Vec3 o0 = c.outline[0];
    const double d0 = (sl.origin - o0).dot(sl.n) / alongN, d1 = d0 + sl.thick / alongN;
    if (std::max(d0, d1) < c.from - 1e-6 || std::min(d0, d1) > c.to + 1e-6) return;
    Loop l;
    for (auto& v : c.outline) {
      const double w = (sl.origin + sl.n * (sl.thick / 2) - v).dot(sl.n) / alongN;
      const Vec3 at = v + u * w - sl.origin;
      l.push_back({at.dot(sl.s), at.dot(sl.q)});
    }
    away.push_back(std::move(l));
    return;
  }
  // The cut runs across the slab: find the bands where its outline covers the slab's middle plane.
  Vec3 m = c.outline[1] - c.outline[0];
  Vec3 planeN{};
  for (std::size_t i = 2; i < c.outline.size() && planeN.length() < 1e-9; ++i) planeN = m.cross(c.outline[i] - c.outline[0]);
  planeN = planeN.normalized();
  if (planeN.length() < 0.5 || std::fabs(planeN.dot(u)) < 0.05) return;
  const Vec3 up = (u - sl.n * alongN).normalized();    // the cut's direction within the slab
  const Vec3 across = sl.n.cross(up).normalized();     // at right angles to it, within the slab
  const Vec3 mid = sl.origin + sl.n * (sl.thick / 2);
  // A point mid + across*a + up*b lands on the outline's plane, going back along u, at a place
  // that depends on `a` only (b moves it along u, once the slant through the slab is left out).
  auto toPlane = [&](const Vec3& pt) { return pt + u * ((c.outline[0] - pt).dot(planeN) / planeN.dot(u)); };
  const Vec3 base = toPlane(mid), step = toPlane(mid + across) - base;
  const double stepLen2 = step.dot(step);
  if (stepLen2 < 1e-12) return;
  std::vector<double> at;
  for (std::size_t i = 0; i < c.outline.size(); ++i) {
    const Vec3 a = c.outline[i], b = c.outline[(i + 1) % c.outline.size()];
    const Vec3 e = b - a;
    // base + step*t = a + e*v, both in the outline's plane
    const Vec3 n2 = planeN.cross(step).normalized();
    const double fa = (a - base).dot(n2), fb = (b - base).dot(n2);
    if ((fa > 0) == (fb > 0)) continue;
    const double v = fa / (fa - fb);
    at.push_back((a + e * v - base).dot(step) / stepLen2);
  }
  std::sort(at.begin(), at.end());
  // Depth along the cut's direction: from the stretch, measured from the outline's plane.
  const double w0 = (mid - base).dot(u);             // where the slab's middle is along u
  const double k = u.dot(up);
  if (std::fabs(k) < 0.2) return;
  const double bLo = (c.from - w0) / k, bHi = (c.to - w0) / k;
  const double span = std::fabs(sMax - sMin) + qMax + 10;
  const double lo = std::max(std::min(bLo, bHi), -2 * span), hi = std::min(std::max(bLo, bHi), 2 * span);
  if (hi - lo < 1e-6) return;
  for (std::size_t i = 0; i + 1 < at.size(); i += 2) {
    Loop l;
    for (auto [a, b] : {std::pair{at[i], lo}, {at[i + 1], lo}, {at[i + 1], hi}, {at[i], hi}}) {
      const Vec3 pt = mid + across * a + up * b - sl.origin;
      l.push_back({pt.dot(sl.s), pt.dot(sl.q)});
    }
    if (area(l) < 0) std::reverse(l.begin(), l.end());
    away.push_back(std::move(l));
  }
}
}  // namespace

std::uint64_t geometryKey(const Part& p) {
  std::uint64_t h = 1469598103934665603ull;
  mix(h, double(p.form));
  if (p.form == Part::Member) {
    const auto& s = p.section;
    mix(h, double(int(s.shape)));
    for (double v : {s.h, s.b, s.tw, s.tf, s.b2, s.tf2, s.r1, s.r2, s.slope, s.lip, p.length}) mix(h, v);
  } else {
    mix(h, p.thickness);
    for (auto& v : p.outline) mix(h, v);
  }
  mix(h, double(p.cuts.size()));
  for (auto& c : p.cuts) {
    mix(h, double(c.kind)), mix(h, c.point), mix(h, c.normal), mix(h, c.dir);
    mix(h, c.from), mix(h, c.to), mix(h, double(c.atEnd));
    for (auto& v : c.outline) mix(h, v);
  }
  mix(h, double(p.holes.size()));
  for (auto& o : p.holes) mix(h, o.at), mix(h, o.dir), mix(h, o.diameter), mix(h, o.slotLength), mix(h, o.slotDir), mix(h, o.from), mix(h, o.to);
  mix(h, p.material);
  return h;
}

std::vector<Slab> slabs(const Part& p, int holeSides) {
  std::vector<Slab> out;
  struct Raw {
    Slab slab;
    Loop subject;
  };
  std::vector<Raw> raw;
  double sMin = 0, sMax = 0;
  if (p.form == Part::Member) {
    const Span sp = spanOf(p);
    sMin = sp.s0, sMax = sp.s1;
    for (const SlabSpec& spec : slabsOf(p.section)) {
      Raw r;
      r.slab.face = spec.face;
      r.slab.thick = spec.thick;
      r.slab.s = {1, 0, 0};
      if (spec.flange) r.slab.q = {0, 0, 1}, r.slab.n = {0, 1, 0};
      else r.slab.q = {0, 1, 0}, r.slab.n = {0, 0, 1};
      r.slab.origin = {0, spec.y, spec.z};
      r.subject = {{sp.s0, 0}, {sp.s1, 0}, {sp.s1, spec.width}, {sp.s0, spec.width}};
      raw.push_back(std::move(r));
    }
  } else {
    Raw r;
    r.slab.face = 'B';
    r.slab.thick = p.thickness;
    r.slab.s = {1, 0, 0}, r.slab.q = {0, 1, 0}, r.slab.n = {0, 0, 1};
    r.slab.origin = {0, 0, -p.thickness / 2};
    for (auto& v : p.outline) r.subject.push_back({v.x, v.y}), sMin = std::min(sMin, v.x), sMax = std::max(sMax, v.x);
    if (area(r.subject) < 0) std::reverse(r.subject.begin(), r.subject.end());
    raw.push_back(std::move(r));
  }

  for (auto& r : raw) {
    Slab& sl = r.slab;
    Loop subject = r.subject;
    double qMax = 0;
    for (auto& v : subject) qMax = std::max(qMax, std::fabs(v.y));
    std::vector<Loop> cutters, holes;
    for (const Cut& c : p.cuts) {
      if (c.kind == Cut::Plane) {
        const Vec3 n = c.normal.normalized();
        const double a = n.dot(sl.s), b = n.dot(sl.q), cc = n.dot(sl.n), k = n.dot(c.point - sl.origin);
        if (subject.empty()) break;
        subject = clipHalfPlane(subject, a, b, k - cc * sl.thick / 2);
        if (std::fabs(a) > 0.2 && std::fabs(cc) > 1e-6) sl.ends.push_back({a, b, cc, k});
      } else {
        prismOnSlab(sl, c, sMin, sMax, qMax, cutters);
      }
    }
    for (const Hole& h : p.holes) {
      const Vec3 u = h.dir.normalized();
      const double un = u.dot(sl.n);
      if (std::fabs(un) < 0.25) continue;
      const double w = (sl.origin + sl.n * (sl.thick / 2) - h.at).dot(sl.n) / un;
      if (w < h.from - 0.5 || w > h.to + 0.5) continue;
      const Vec3 at = h.at + u * w - sl.origin;
      const P2 c{at.dot(sl.s), at.dot(sl.q)};
      Loop l;
      if (h.slotLength > 1e-6) {
        const Vec3 d = h.slotDir - sl.n * h.slotDir.dot(sl.n);
        l = slot(c, h.diameter / 2, h.slotLength, std::atan2(d.dot(sl.q), d.dot(sl.s)), holeSides);
      } else {
        l = circle(c, h.diameter / 2, holeSides);
      }
      if (std::fabs(un) < 0.999) {
        // A slanting hole cuts an ellipse: stretched along the way the axis leans.
        const Vec3 lean = u - sl.n * un;
        const double ls = lean.dot(sl.s), lq = lean.dot(sl.q), len = std::hypot(ls, lq);
        if (len > 1e-9) {
          const double ex = ls / len, ey = lq / len, k = 1 / std::fabs(un) - 1;
          for (auto& v : l) {
            const double t = (v.x - c.x) * ex + (v.y - c.y) * ey;
            v.x += ex * t * k, v.y += ey * t * k;
          }
        }
      }
      holes.push_back(std::move(l));
    }
    if (!subject.empty()) sl.pieces = subtract(subject, cutters, holes);
    out.push_back(std::move(sl));
  }
  return out;
}

namespace {
// Two faces of a plate and the walls round it.
void addPlate(Mesh& m, const Slab& sl, const Piece& piece) {
  const Triangles t = triangulate(piece);
  if (t.tris.empty()) return;
  const bool mirrored = sl.s.cross(sl.q).dot(sl.n) < 0;
  auto at = [&](const P2& p, double d) {
    double s = p.x;
    for (auto& e : sl.ends) {
      // A corner on a sloping end moves along the part as it goes through the thickness.
      if (std::fabs(e.a * p.x + e.b * p.y + e.c * sl.thick / 2 - e.k) < 1e-3) {
        s = (e.k - e.b * p.y - e.c * d) / e.a;
        break;
      }
    }
    return sl.point(s, p.y, d);
  };
  const int n = int(t.points.size()), base = int(m.v.size());
  for (auto& p : t.points) m.v.push_back(at(p, sl.thick));
  for (auto& p : t.points) m.v.push_back(at(p, 0));
  auto face = [&](int a, int b, int c) {
    if (mirrored) m.f.push_back({a, c, b});
    else m.f.push_back({a, b, c});
  };
  std::vector<int> top, bottom;
  for (auto& tri : t.tris) top.push_back(int(m.f.size())), face(base + tri[0], base + tri[1], base + tri[2]);
  for (auto& tri : t.tris) bottom.push_back(int(m.f.size())), face(base + n + tri[0], base + n + tri[2], base + n + tri[1]);
  m.ngons.push_back(std::move(top));
  m.ngons.push_back(std::move(bottom));
  // The walls have corners of their own, so that flat faces are lit flat; a drilled hole's wall
  // shares them round the hole, so that it is lit round.
  for (std::size_t li = 0; li < t.loops.size(); ++li) {
    const auto& loop = t.loops[li];
    const bool round = li > 0 && li - 1 < piece.round.size() && piece.round[li - 1];
    std::vector<int> wall;
    const int first = int(m.v.size()), count = int(loop.size());
    if (round)
      for (int k : loop) m.v.push_back(m.v[std::size_t(base + k)]), m.v.push_back(m.v[std::size_t(base + n + k)]);
    for (int i = 0; i < count; ++i) {
      int a, at, b, bt;  // the corner on top and below, then the next corner
      if (round) {
        const int j = (i + 1) % count;
        a = first + 2 * i, at = first + 2 * i + 1, b = first + 2 * j, bt = first + 2 * j + 1;
      } else {
        const int s = int(m.v.size()), k = loop[std::size_t(i)], l = loop[std::size_t((i + 1) % count)];
        m.v.push_back(m.v[std::size_t(base + k)]), m.v.push_back(m.v[std::size_t(base + n + k)]);
        m.v.push_back(m.v[std::size_t(base + l)]), m.v.push_back(m.v[std::size_t(base + n + l)]);
        a = s, at = s + 1, b = s + 2, bt = s + 3;
      }
      wall.push_back(int(m.f.size()));
      if (mirrored) m.f.push_back({a, b, bt, at});
      else m.f.push_back({a, at, bt, b});
    }
    if (round) m.ngons.push_back(std::move(wall));
  }
}

// Round bars and tubes: a many-sided prism with the end cuts applied to each corner.
void addRound(Mesh& m, const Part& p) {
  const int sides = p.section.h > 250 ? 24 : 16;
  const double ro = p.section.h / 2, ri = p.section.shape == Shape::Pipe ? ro - p.section.tw : 0;
  const Span sp = spanOf(p);
  auto end = [&](double y, double z, int which) {
    double s = which == 0 ? sp.s0 : sp.s1;
    for (auto& c : p.cuts) {
      if (c.kind != Cut::Plane) continue;
      const Vec3 n = c.normal.normalized();
      if (std::fabs(n.x) < 0.2 || (n.x < 0) != (which == 0)) continue;
      const double x = c.point.x - (n.y * (y - c.point.y) + n.z * (z - c.point.z)) / n.x;
      s = which == 0 ? std::max(s, x) : std::min(s, x);
    }
    return s;
  };
  auto ring = [&](double r, int which) {
    const int first = int(m.v.size());
    for (int i = 0; i < sides; ++i) {
      const double a = 2 * kPi * i / sides, y = r * std::cos(a), z = r * std::sin(a);
      m.v.push_back({end(y, z, which), y, z});
    }
    return first;
  };
  const int o0 = ring(ro, 0), o1 = ring(ro, 1);
  const int e0 = ring(ro, 0), e1 = ring(ro, 1);  // corners of the ends, apart from the round wall's
  std::vector<int> outside, inside;
  for (int i = 0; i < sides; ++i) {
    const int j = (i + 1) % sides;
    outside.push_back(int(m.f.size()));
    m.f.push_back({o0 + i, o0 + j, o1 + j, o1 + i});
  }
  m.ngons.push_back(outside);
  if (ri > 0) {
    const int i0 = ring(ri, 0), i1 = ring(ri, 1);
    for (int i = 0; i < sides; ++i) {
      const int j = (i + 1) % sides;
      inside.push_back(int(m.f.size()));
      m.f.push_back({i0 + i, i1 + i, i1 + j, i0 + j});
    }
    m.ngons.push_back(inside);
    const int f0 = ring(ri, 0), f1 = ring(ri, 1);
    std::vector<int> a, b;
    for (int i = 0; i < sides; ++i) {
      const int j = (i + 1) % sides;
      a.push_back(int(m.f.size())), m.f.push_back({e0 + i, f0 + i, f0 + j, e0 + j});
      b.push_back(int(m.f.size())), m.f.push_back({e1 + i, e1 + j, f1 + j, f1 + i});
    }
    m.ngons.push_back(a), m.ngons.push_back(b);
  } else {
    std::vector<int> a, b;
    for (int i = 1; i + 1 < sides; ++i) {
      a.push_back(int(m.f.size())), m.f.push_back({e0, e0 + i, e0 + i + 1});
      b.push_back(int(m.f.size())), m.f.push_back({e1, e1 + i + 1, e1 + i});
    }
    m.ngons.push_back(a), m.ngons.push_back(b);
  }
}
}  // namespace

Mesh lightMesh(const Part& p, int holeSides) {
  Mesh m;
  if (p.form == Part::Member && (p.section.shape == Shape::Pipe || p.section.shape == Shape::Rod)) {
    addRound(m, p);
    return m;
  }
  if (holeSides <= 0 && !p.holes.empty()) {
    Part plain = p;
    plain.holes.clear();
    return lightMesh(plain, 12);
  }
  for (const Slab& sl : slabs(p, holeSides))
    for (const Piece& piece : sl.pieces) addPlate(m, sl, piece);
  return m;
}

}  // namespace ak::parts
