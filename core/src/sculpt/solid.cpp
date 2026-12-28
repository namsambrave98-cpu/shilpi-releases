// Walls, cuts and caps: the tools that make a surface into something that can be made.
#include "internal.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace ak::sculpt {
namespace {

// Edges used by one face only, as that face runs them.
std::vector<std::pair<int, int>> openEdgesOf(const TriMesh& m) {
  const Adjacency a(m);
  std::vector<std::pair<int, int>> open;
  for (std::size_t i = 0; i < m.t.size(); ++i)
    for (int k = 0; k < 3; ++k) {
      const int p = m.t[i][k], q = m.t[i][(k + 1) % 3];
      bool met = false;
      for (const int* f = a.begin(p); f != a.end(p) && !met; ++f) met = *f != int(i) && holds(m.t[std::size_t(*f)], q);
      if (!met) open.push_back({p, q});
    }
  return open;
}

struct P2 {
  double x, y;
};
double turn(const P2& a, const P2& b, const P2& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
double areaOf(const std::vector<int>& ring, const std::vector<P2>& p) {
  double a = 0;
  for (std::size_t i = 0; i < ring.size(); ++i) {
    const P2 &u = p[std::size_t(ring[i])], &v = p[std::size_t(ring[(i + 1) % ring.size()])];
    a += u.x * v.y - v.x * u.y;
  }
  return a / 2;
}
bool within(const P2& q, const std::vector<int>& ring, const std::vector<P2>& p) {
  bool in = false;
  for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
    const P2 &a = p[std::size_t(ring[i])], &b = p[std::size_t(ring[j])];
    if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) in = !in;
  }
  return in;
}

// Ears off a ring that runs anticlockwise in p (holes already joined into it).
void earClip(std::vector<int> ring, const std::vector<P2>& p, const std::vector<int>& ids, std::vector<Tri>& out) {
  const int n = int(ring.size());
  if (n < 3) return;
  std::vector<int> next(static_cast<std::size_t>(n)), prev(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) next[std::size_t(i)] = (i + 1) % n, prev[std::size_t(i)] = (i + n - 1) % n;
  auto point = [&](int i) -> const P2& { return p[std::size_t(ring[std::size_t(i)])]; };
  auto reflex = [&](int i) { return turn(point(prev[std::size_t(i)]), point(i), point(next[std::size_t(i)])) <= 0; };
  std::vector<char> bent(static_cast<std::size_t>(n));
  std::vector<int> bentList;
  for (int i = 0; i < n; ++i)
    if ((bent[std::size_t(i)] = reflex(i))) bentList.push_back(i);
  std::vector<char> gone(static_cast<std::size_t>(n), 0);
  int left = n, at = 0, sinceCut = 0;
  while (left > 3) {
    const int a = prev[std::size_t(at)], c = next[std::size_t(at)];
    bool ear = !bent[std::size_t(at)];
    if (ear) {
      const P2 &A = point(a), &B = point(at), &C = point(c);
      for (int r : bentList) {
        if (gone[std::size_t(r)] || !bent[std::size_t(r)] || r == a || r == at || r == c) continue;
        if (ring[std::size_t(r)] == ring[std::size_t(a)] || ring[std::size_t(r)] == ring[std::size_t(c)] || ring[std::size_t(r)] == ring[std::size_t(at)]) continue;
        const P2& q = point(r);
        if (turn(A, B, q) >= 0 && turn(B, C, q) >= 0 && turn(C, A, q) >= 0) {
          ear = false;
          break;
        }
      }
    }
    // A ring that touches itself can leave no clean ear: cut one anyway rather than stop.
    if (!ear && sinceCut <= left) {
      at = c;
      ++sinceCut;
      continue;
    }
    out.push_back({ids[std::size_t(ring[std::size_t(a)])], ids[std::size_t(ring[std::size_t(at)])], ids[std::size_t(ring[std::size_t(c)])]});
    gone[std::size_t(at)] = 1;
    next[std::size_t(a)] = c, prev[std::size_t(c)] = a;
    --left;
    sinceCut = 0;
    for (int k : {a, c}) {
      const bool now = reflex(k);
      if (now && !bent[std::size_t(k)]) bentList.push_back(k);
      bent[std::size_t(k)] = now;
    }
    at = c;
  }
  out.push_back({ids[std::size_t(ring[std::size_t(prev[std::size_t(at)])])], ids[std::size_t(ring[std::size_t(at)])], ids[std::size_t(ring[std::size_t(next[std::size_t(at)])])]});
}

// Flat faces over rings of points that lie (nearly) in one plane. Each ring is given in the order the
// new faces must run; a ring running the other way inside another is a hole in that face.
void fillFlat(TriMesh& m, const std::vector<std::vector<int>>& loops, const V3& normal) {
  if (loops.empty()) return;
  const V3 n = normal.normalized();
  const V3 u = std::abs(n.x) < 0.9f ? V3{1, 0, 0}.cross(n).normalized() : V3{0, 1, 0}.cross(n).normalized();
  const V3 v = n.cross(u);
  std::vector<P2> p;
  std::vector<int> ids;
  std::vector<std::vector<int>> rings;
  for (auto& loop : loops) {
    std::vector<int> ring;
    for (int i : loop) {
      ring.push_back(int(p.size()));
      p.push_back({m.v[std::size_t(i)].dot(u), m.v[std::size_t(i)].dot(v)});
      ids.push_back(i);
    }
    rings.push_back(std::move(ring));
  }
  std::vector<double> area(rings.size());
  for (std::size_t i = 0; i < rings.size(); ++i) area[i] = areaOf(rings[i], p);
  std::vector<std::vector<std::size_t>> holes(rings.size());
  for (std::size_t h = 0; h < rings.size(); ++h) {
    if (area[h] >= 0) continue;
    std::size_t best = rings.size();
    for (std::size_t o = 0; o < rings.size(); ++o)
      if (area[o] > 0 && area[o] > -area[h] && within(p[std::size_t(rings[h][0])], rings[o], p) && (best == rings.size() || area[o] < area[best])) best = o;
    if (best < rings.size()) holes[best].push_back(h);
    else area[h] = -area[h], std::reverse(rings[h].begin(), rings[h].end());
  }
  std::vector<Tri> faces;
  for (std::size_t o = 0; o < rings.size(); ++o) {
    if (area[o] <= 0) continue;
    std::vector<int> ring = rings[o];
    // Each hole is joined to the outer ring by a cut there and back, rightmost hole first.
    auto rightmost = [&](std::size_t h) {
      std::size_t k = 0;
      for (std::size_t i = 1; i < rings[h].size(); ++i)
        if (p[std::size_t(rings[h][i])].x > p[std::size_t(rings[h][k])].x) k = i;
      return k;
    };
    std::sort(holes[o].begin(), holes[o].end(), [&](std::size_t a, std::size_t b) { return p[std::size_t(rings[a][rightmost(a)])].x > p[std::size_t(rings[b][rightmost(b)])].x; });
    for (std::size_t h : holes[o]) {
      const std::size_t start = rightmost(h);
      const P2 q = p[std::size_t(rings[h][start])];
      // The nearest corner of the outer ring that can be reached without crossing it.
      auto crosses = [&](const P2& a, const P2& b) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
          const P2 &c = p[std::size_t(ring[i])], &d = p[std::size_t(ring[(i + 1) % ring.size()])];
          if (turn(a, b, c) * turn(a, b, d) < 0 && turn(c, d, a) * turn(c, d, b) < 0) return true;
        }
        return false;
      };
      std::vector<std::pair<double, std::size_t>> order;
      for (std::size_t i = 0; i < ring.size(); ++i) {
        const P2& c = p[std::size_t(ring[i])];
        order.push_back({(c.x - q.x) * (c.x - q.x) + (c.y - q.y) * (c.y - q.y), i});
      }
      std::sort(order.begin(), order.end());
      std::size_t to = order.front().second;
      for (auto& [d, i] : order)
        if (!crosses(q, p[std::size_t(ring[i])])) {
          to = i;
          break;
        }
      std::vector<int> joined(ring.begin(), ring.begin() + std::ptrdiff_t(to) + 1);
      for (std::size_t i = 0; i <= rings[h].size(); ++i) joined.push_back(rings[h][(start + i) % rings[h].size()]);
      joined.insert(joined.end(), ring.begin() + std::ptrdiff_t(to), ring.end());
      ring = std::move(joined);
    }
    // A cut there and back names a corner twice: give the second its own place in the list.
    earClip(ring, p, ids, faces);
  }
  const std::size_t first = m.t.size();
  for (auto& f : faces) m.t.push_back(f);
  m.fit();
  turnFlat(m, first);
}

}  // namespace

// For each point the step that lies `t` along every face that meets there (as nearly as can be), so
// that a second side built from the steps stands `t` from the first also round folds. No step is longer
// than three times `t`. `use` picks the faces that count; a point none of them meets does not move.
static std::vector<V3> wallSteps(const TriMesh& m, float t, const std::vector<char>* use = nullptr) {
  const Adjacency a(m);
  std::vector<V3> out(m.v.size());
  std::vector<V3> unit(m.t.size());
  for (std::size_t f = 0; f < m.t.size(); ++f) unit[f] = faceVector(m, int(f)).normalized();
  parallelFor(m.v.size(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t p = from; p < to; ++p) {
      // Weighted by the corner's angle, so that how a flat side is cut into faces does not tell.
      double A[3][3] = {}, b[3] = {};
      V3 mean;
      for (const int* f = a.begin(int(p)); f != a.end(int(p)); ++f) {
        if (use && !(*use)[std::size_t(*f)]) continue;
        const Tri& x = m.t[std::size_t(*f)];
        const int k = x[0] == int(p) ? 0 : x[1] == int(p) ? 1 : 2;
        const V3 u = (m.v[std::size_t(x[(k + 1) % 3])] - m.v[p]).normalized(), v = (m.v[std::size_t(x[(k + 2) % 3])] - m.v[p]).normalized();
        const double w = std::acos(std::clamp(u.dot(v), -1.0f, 1.0f));
        const V3 n = unit[std::size_t(*f)];
        mean += n * float(w);
        for (int r = 0; r < 3; ++r) {
          for (int c = 0; c < 3; ++c) A[r][c] += w * double(n[r]) * double(n[c]);
          b[r] += w * double(n[r]);
        }
      }
      if (mean.length2() == 0) continue;
      const V3 guess = mean.normalized();
      // Directions the faces say nothing about stay with the average normal.
      for (int r = 0; r < 3; ++r) A[r][r] += 1e-5, b[r] += 1e-5 * double(guess[r]);
      const double c00 = A[1][1] * A[2][2] - A[1][2] * A[2][1], c01 = A[0][2] * A[2][1] - A[0][1] * A[2][2], c02 = A[0][1] * A[1][2] - A[0][2] * A[1][1];
      const double det = A[0][0] * c00 + A[1][0] * c01 + A[2][0] * c02;
      V3 d = guess;
      if (std::abs(det) > 1e-18) {
        const double c11 = A[0][0] * A[2][2] - A[0][2] * A[2][0], c12 = A[0][2] * A[1][0] - A[0][0] * A[1][2], c22 = A[0][0] * A[1][1] - A[0][1] * A[1][0];
        d = {float((c00 * b[0] + c01 * b[1] + c02 * b[2]) / det), float((c01 * b[0] + c11 * b[1] + c12 * b[2]) / det), float((c02 * b[0] + c12 * b[1] + c22 * b[2]) / det)};
      }
      if (d.length() > 3) d = d.normalized() * 3;
      out[p] = d * t;
    }
  });
  return out;
}

TriMesh thicken(const TriMesh& source, const ThickenOptions& opt) {
  const float t = opt.thickness;
  if (!(t > 0)) throw std::runtime_error("the thickness must be more than nothing");
  TriMesh m = source;
  cleanUp(m);
  if (m.t.empty()) return m;
  const float out = opt.side == Side::Inside ? 0 : opt.side == Side::Outside ? t : t / 2, in = t - out;
  const auto rim = openEdgesOf(m);
  if (rim.empty()) {
    auto at = [&](float distance) {
      TriMesh s = offsetSurface(m, distance, opt.resolution);
      if (s.t.empty()) throw std::runtime_error("the wall is thicker than the shape");
      return s;
    };
    const TriMesh outer = out > 0 ? at(out) : m;
    TriMesh inner = in > 0 ? at(-in) : m;
    flipInsideOut(inner);
    return join({&outer, &inner});
  }
  // An open surface: the same faces again, moved by the wall's steps, and the rim closed between.
  const auto step = wallSteps(m, t);
  const int points = int(m.v.size()), faces = int(m.t.size());
  const bool masked = !m.mask.empty();
  const float push = out / t, pull = in / t;
  for (int i = 0; i < points; ++i) {
    m.v.push_back(m.v[std::size_t(i)] - step[std::size_t(i)] * pull);
    m.v[std::size_t(i)] += step[std::size_t(i)] * push;
    if (masked) m.mask.push_back(m.mask[std::size_t(i)]);
  }
  if (m.mate.empty()) m.mate.assign(std::size_t(faces), -1);
  m.fit();
  for (int i = 0; i < faces; ++i) {
    const Tri f = m.t[std::size_t(i)];
    m.t.push_back({f[0] + points, f[2] + points, f[1] + points});
    m.mate.push_back(m.mate[std::size_t(i)] < 0 ? -1 : m.mate[std::size_t(i)] + faces);
    if (!m.group.empty()) m.group.push_back(m.group[std::size_t(i)]);
    if (!m.crease.empty()) {
      const int c = m.crease[std::size_t(i)];  // the same sides, met the other way round
      m.crease.push_back(std::uint8_t(((c & 1) << 2) | (c & 2) | ((c >> 2) & 1)));
    }
  }
  if (opt.closeRim)
    for (auto& [a, b] : rim) {
      const int f = int(m.t.size());
      m.t.push_back({b, a, a + points});
      m.t.push_back({b, a + points, b + points});
      m.mate.push_back(f + 1), m.mate.push_back(f);
    }
  m.fit();
  return m;
}

TriMesh thicken(const TriMesh& source, float thickness, int resolution) {
  return thicken(source, ThickenOptions{thickness, Side::Inside, true, resolution});
}

TriMesh offsetPart(const TriMesh& source, float distance, bool wall) {
  TriMesh m = source;
  m.fit();
  if (!wall) {
    const auto step = wallSteps(m, distance);
    for (std::size_t i = 0; i < m.v.size(); ++i) m.v[i] += step[i] * (1 - m.maskAt(i));
    return m;
  }
  const int faces = int(m.t.size()), points = int(m.v.size());
  std::vector<char> goes(m.t.size(), 0), stays(m.v.size(), 0);
  for (int f = 0; f < faces; ++f) {
    const Tri& t = m.t[std::size_t(f)];
    goes[std::size_t(f)] = m.maskAt(std::size_t(t[0])) + m.maskAt(std::size_t(t[1])) + m.maskAt(std::size_t(t[2])) < 1.5f;
    if (!goes[std::size_t(f)])
      for (int p : t) stays[std::size_t(p)] = 1;
  }
  const auto step = wallSteps(m, distance, &goes);
  // The sides between a face that goes and one that stays, as the face that goes runs them.
  const Adjacency a(m);
  std::vector<std::pair<int, int>> border;
  for (int f = 0; f < faces; ++f) {
    if (!goes[std::size_t(f)]) continue;
    for (int k = 0; k < 3; ++k) {
      const int p = m.t[std::size_t(f)][k], q = m.t[std::size_t(f)][(k + 1) % 3];
      for (const int* g = a.begin(p); g != a.end(p); ++g)
        if (!goes[std::size_t(*g)] && holds(m.t[std::size_t(*g)], q)) {
          border.push_back({p, q});
          break;
        }
    }
  }
  // A point on the border stays for the faces that stay and is copied for those that go.
  std::vector<int> moved(static_cast<std::size_t>(points), -1);
  std::vector<char> used(static_cast<std::size_t>(points), 0);
  for (int f = 0; f < faces; ++f)
    if (goes[std::size_t(f)])
      for (int p : m.t[std::size_t(f)]) used[std::size_t(p)] = 1;
  for (int p = 0; p < points; ++p) {
    if (!used[std::size_t(p)]) continue;
    if (!stays[std::size_t(p)]) {
      moved[std::size_t(p)] = p;
      continue;
    }
    moved[std::size_t(p)] = int(m.v.size());
    m.v.push_back(m.v[std::size_t(p)]);
    if (!m.mask.empty()) m.mask.push_back(0);
  }
  for (int f = 0; f < faces; ++f)
    if (goes[std::size_t(f)])
      for (int& k : m.t[std::size_t(f)]) k = moved[std::size_t(k)];
  for (int p = 0; p < points; ++p)
    if (moved[std::size_t(p)] >= 0) m.v[std::size_t(moved[std::size_t(p)])] += step[std::size_t(p)];
  if (m.mate.empty()) m.mate.assign(std::size_t(faces), -1);
  m.fit();
  for (auto& [p, q] : border) {
    const int f = int(m.t.size()), P = moved[std::size_t(p)], Q = moved[std::size_t(q)];
    if (P == p || Q == q) continue;
    m.t.push_back({p, q, Q}), m.t.push_back({p, Q, P});
    m.mate.push_back(f + 1), m.mate.push_back(f);
  }
  m.fit();
  return m;
}

TriMesh extractMasked(const TriMesh& source, float thickness, Side side, int resolution) {
  TriMesh m = source;
  m.fit();
  std::vector<char> keep(m.t.size(), 0);
  for (std::size_t f = 0; f < m.t.size(); ++f) keep[f] = m.maskAt(std::size_t(m.t[f][0])) + m.maskAt(std::size_t(m.t[f][1])) + m.maskAt(std::size_t(m.t[f][2])) >= 1.5f;
  keepTriangles(m, keep);
  if (m.t.empty()) throw std::runtime_error("nothing is masked");
  m.mask.clear();
  removeDegenerate(m);
  return thickness > 0 ? thicken(m, ThickenOptions{thickness, side, true, resolution}) : m;
}

std::vector<Hole> holes(const TriMesh& m) {
  std::vector<Hole> out;
  for (auto& loop : boundaryLoops(m)) {
    Hole h;
    for (std::size_t i = 0; i < loop.size(); ++i) {
      const V3 a = m.v[std::size_t(loop[i])];
      h.centre += a;
      h.length += (m.v[std::size_t(loop[(i + 1) % loop.size()])] - a).length();
    }
    h.centre = h.centre / float(loop.size());
    h.rim = std::move(loop);
    out.push_back(std::move(h));
  }
  std::stable_sort(out.begin(), out.end(), [](const Hole& a, const Hole& b) { return a.length > b.length; });
  return out;
}

static void flatCap(TriMesh& m, const std::vector<int>& loop) {
  std::vector<int> ring(loop.rbegin(), loop.rend());
  V3 normal;  // Newell's: the way the ring turns
  for (std::size_t i = 0; i < ring.size(); ++i) normal += m.v[std::size_t(ring[i])].cross(m.v[std::size_t(ring[(i + 1) % ring.size()])]);
  if (normal.length2() > 0) fillFlat(m, {ring}, normal);
}

bool fillHole(TriMesh& m, std::size_t index, HoleFill how, float bulge) {
  const auto all = holes(m);
  if (index >= all.size()) return false;
  const Hole& h = all[index];
  if (how == HoleFill::Flat) {
    flatCap(m, h.rim);
    return true;
  }
  const std::size_t first = m.v.size(), firstFace = m.t.size();
  fillLoops(m, {h.rim});
  if (how != HoleFill::Bulged || m.v.size() == first) return true;
  // Out along the patch: most in the middle, leaving the rim steeply, as a dome does.
  V3 out;
  for (std::size_t f = firstFace; f < m.t.size(); ++f) out += faceVector(m, int(f));
  out = out.normalized();
  float radius = 0;
  for (int p : h.rim) radius += (m.v[std::size_t(p)] - h.centre).length();
  radius /= float(h.rim.size());
  for (std::size_t i = first; i < m.v.size(); ++i) {
    float near = 1e30f;
    for (int p : h.rim) near = std::min(near, (m.v[std::size_t(p)] - m.v[i]).length2());
    const float s = std::min(1.0f, std::sqrt(near) / std::max(radius, 1e-9f));
    m.v[i] += out * (radius * bulge * std::sqrt(s * (2 - s)));
  }
  return true;
}

std::size_t weldCount(const TriMesh& source, float distance) {
  TriMesh m = source;
  const std::size_t before = m.v.size();
  weld(m, distance);
  removeDegenerate(m);
  return before - std::min(before, m.v.size());
}

std::size_t unweld(TriMesh& m, const UnweldRules& rules) {
  m.fit();
  const Adjacency a(m);
  const float least = rules.angle > 0 ? std::cos(rules.angle * 0.01745329f) : -2;
  std::vector<V3> unit(m.t.size());
  for (std::size_t f = 0; f < m.t.size(); ++f) unit[f] = faceVector(m, int(f)).normalized();
  const std::vector<Tri> was = m.t;
  const std::size_t points = m.v.size();
  // Is there a line between faces f and g, which share the side from p to q?
  auto parted = [&](int f, int g, int p, int q) {
    if (rules.groups && m.groupAt(std::size_t(f)) != m.groupAt(std::size_t(g))) return true;
    if (unit[std::size_t(f)].dot(unit[std::size_t(g)]) < least) return true;
    if (rules.creases)
      for (int face : {f, g})
        for (int k = 0; k < 3; ++k) {
          const int u = was[std::size_t(face)][k], v = was[std::size_t(face)][(k + 1) % 3];
          if (((u == p && v == q) || (u == q && v == p)) && m.creased(std::size_t(face), k)) return true;
        }
    return false;
  };
  std::vector<int> fan, part, todo;
  for (std::size_t p = 0; p < points; ++p) {
    fan.assign(a.begin(int(p)), a.end(int(p)));
    part.assign(fan.size(), -1);
    int parts = 0;
    for (std::size_t s = 0; s < fan.size(); ++s) {
      if (part[s] >= 0) continue;
      part[s] = parts;
      todo.assign(1, int(s));
      while (!todo.empty()) {
        const std::size_t i = std::size_t(todo.back());
        todo.pop_back();
        for (int q : was[std::size_t(fan[i])]) {
          if (q == int(p)) continue;
          for (std::size_t j = 0; j < fan.size(); ++j)
            if (part[j] < 0 && holds(was[std::size_t(fan[j])], q) && !parted(fan[i], fan[j], int(p), q)) part[j] = parts, todo.push_back(int(j));
        }
      }
      ++parts;
    }
    for (int k = 1; k < parts; ++k) {
      const int copy = int(m.v.size());
      m.v.push_back(m.v[p]);
      if (!m.mask.empty()) m.mask.push_back(m.mask[p]);
      for (std::size_t i = 0; i < fan.size(); ++i)
        if (part[i] == k)
          for (int c = 0; c < 3; ++c)
            if (was[std::size_t(fan[i])][c] == int(p)) m.t[std::size_t(fan[i])][c] = copy;
    }
  }
  return m.v.size() - points;
}

static TriMesh mirrored(const TriMesh& m, int axis, float position) {
  TriMesh o = m;
  for (auto& p : o.v) p[axis] = 2 * position - p[axis];
  flipInsideOut(o);
  return o;
}

TriMesh mirrorWeld(const TriMesh& source, int axis, float position) {
  TriMesh m = source;
  m.fit();
  const float near = std::max(bounds(m).diagonal() * 1e-5f, 1e-9f);
  for (auto& p : m.v)
    if (std::abs(p[axis] - position) <= near) p[axis] = position;
  const TriMesh other = mirrored(m, axis, position);
  TriMesh out = join({&m, &other});
  weld(out, near);
  removeDegenerate(out);
  return out;
}

TriMesh symmetrize(const TriMesh& source, int axis, float position, bool keepAbove) {
  const TriMesh half = planeCut(source, axis, position, keepAbove, false);
  if (half.t.empty()) return half;
  return mirrorWeld(half, axis, position);
}

std::vector<TriMesh> splitParts(const TriMesh& source) {
  TriMesh m = source;
  m.fit();
  // Points joined by a face belong to one part.
  std::vector<int> to(m.v.size());
  for (std::size_t i = 0; i < to.size(); ++i) to[i] = int(i);
  auto root = [&](int p) {
    while (to[std::size_t(p)] != p) p = to[std::size_t(p)] = to[std::size_t(to[std::size_t(p)])];
    return p;
  };
  for (auto& f : m.t)
    for (int k = 1; k < 3; ++k) to[std::size_t(root(f[k]))] = root(f[0]);
  std::vector<int> part(m.v.size(), -1), faces;
  int parts = 0;
  for (auto& f : m.t) {
    const int r = root(f[0]);
    if (part[std::size_t(r)] < 0) part[std::size_t(r)] = parts++, faces.push_back(0);
    ++faces[std::size_t(part[std::size_t(r)])];
  }
  std::vector<int> order(static_cast<std::size_t>(parts));
  for (int i = 0; i < parts; ++i) order[std::size_t(i)] = i;
  std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return faces[std::size_t(x)] > faces[std::size_t(y)]; });
  std::vector<TriMesh> out;
  std::vector<char> keep(m.t.size());
  for (int p : order) {
    for (std::size_t f = 0; f < m.t.size(); ++f) keep[f] = part[std::size_t(root(m.t[f][0]))] == p;
    TriMesh one = m;
    keepTriangles(one, keep);
    removeDegenerate(one);
    out.push_back(std::move(one));
  }
  return out;
}

TriMesh planeCut(const TriMesh& source, int axis, float position, bool keepAbove, bool cap) {
  axis = std::clamp(axis, 0, 2);
  TriMesh m = source;
  cleanUp(m);
  const float side = keepAbove ? 1.0f : -1.0f;
  const float near = std::max(bounds(m).diagonal() * 1e-6f, 1e-9f);
  std::vector<float> d(m.v.size());
  for (std::size_t i = 0; i < m.v.size(); ++i) {
    d[i] = (m.v[i][axis] - position) * side;
    if (std::abs(d[i]) <= near) d[i] = 0, m.v[i][axis] = position;
  }
  const bool masked = !m.mask.empty();
  IntMap cuts(1024);
  auto cutPoint = [&](int a, int b) {
    int& k = cuts.at(edgeKey(a, b), -1);
    if (k < 0) {
      const float t = d[std::size_t(a)] / (d[std::size_t(a)] - d[std::size_t(b)]);
      V3 q = m.v[std::size_t(a)] + (m.v[std::size_t(b)] - m.v[std::size_t(a)]) * t;
      q[axis] = position;
      k = int(m.v.size());
      m.v.push_back(q);
      if (masked) m.mask.push_back(m.mask[std::size_t(a)] * (1 - t) + m.mask[std::size_t(b)] * t);
      d.push_back(0);
    }
    return k;
  };
  m.fit();
  std::vector<Tri> kept;
  std::vector<std::uint16_t> group;
  std::vector<std::uint8_t> crease;
  kept.reserve(m.t.size());
  std::vector<int> whole(m.t.size(), -1);  // where a face the plane leaves alone ends up
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const Tri f = m.t[i];
    int poly[4], from[4], n = 0;  // from: the side of f that runs on from this corner, or -1 along the cut
    bool above = false;
    for (int k = 0; k < 3; ++k) {
      const int a = f[k], b = f[(k + 1) % 3];
      const float da = d[std::size_t(a)], db = d[std::size_t(b)];
      if (da >= 0) from[n] = da > 0 || db >= 0 ? k : -1, poly[n++] = a;
      if (da > 0) above = true;
      if ((da > 0 && db < 0) || (da < 0 && db > 0)) from[n] = da < 0 ? k : -1, poly[n++] = cutPoint(a, b);
    }
    if (!above || n < 3) continue;
    if (n == 3 && poly[0] == f[0] && poly[1] == f[1] && poly[2] == f[2]) whole[i] = int(kept.size());
    kept.push_back({poly[0], poly[1], poly[2]});
    if (n == 4) kept.push_back({poly[0], poly[2], poly[3]});
    auto bit = [&](int side, int to) { return side >= 0 && m.creased(i, side) ? 1 << to : 0; };
    if (!m.group.empty()) group.insert(group.end(), std::size_t(n - 2), m.group[i]);
    if (!m.crease.empty()) {
      crease.push_back(std::uint8_t(bit(from[0], 0) | bit(from[1], 1) | (n == 3 ? bit(from[2], 2) : 0)));
      if (n == 4) crease.push_back(std::uint8_t(bit(from[2], 1) | bit(from[3], 2)));
    }
  }
  // Faces that were not cut stay halves of their quads.
  std::vector<int> mate;
  if (!m.mate.empty()) {
    mate.assign(kept.size(), -1);
    for (std::size_t i = 0; i < whole.size(); ++i)
      if (whole[i] >= 0 && m.mate[i] >= 0) mate[std::size_t(whole[i])] = whole[std::size_t(m.mate[i])];
  }
  m.t = std::move(kept), m.group = std::move(group), m.crease = std::move(crease), m.mate = std::move(mate);
  removeDegenerate(m);
  if (cap && !m.t.empty()) {
    std::vector<std::vector<int>> flat;
    for (auto& loop : boundaryLoops(m)) {
      bool on = true;
      for (int i : loop) on = on && std::abs(m.v[std::size_t(i)][axis] - position) <= near * 4;
      if (on) flat.push_back({loop.rbegin(), loop.rend()});
    }
    V3 normal;
    normal[axis] = -side;
    fillFlat(m, flat, normal);
  }
  return m;
}

std::size_t capFlat(TriMesh& m) {
  const auto loops = boundaryLoops(m);
  for (auto& loop : loops) {
    std::vector<int> ring(loop.rbegin(), loop.rend());
    V3 normal;  // Newell's: the way the ring turns
    for (std::size_t i = 0; i < ring.size(); ++i) normal += m.v[std::size_t(ring[i])].cross(m.v[std::size_t(ring[(i + 1) % ring.size()])]);
    if (normal.length2() > 0) fillFlat(m, {ring}, normal);
  }
  return loops.size();
}

TriMesh setTriangles(const TriMesh& source, std::size_t target) {
  if (target < 4) throw std::runtime_error("too few triangles");
  if (target > 20000000) throw std::runtime_error("20 million triangles is the most");
  TriMesh m = source;
  bool divided = false;
  while (double(m.t.size()) < double(target) * 0.85) divide(m, true), divided = true;
  if (double(m.t.size()) > double(target) * 1.05) {
    DecimateOptions o;
    o.target = target;
    o.keepBorder = !divided;
    return decimate(m, o);
  }
  return m;
}

}  // namespace ak::sculpt
