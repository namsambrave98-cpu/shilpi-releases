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

TriMesh thicken(const TriMesh& source, float thickness, int resolution) {
  if (!(thickness > 0)) throw std::runtime_error("the thickness must be more than nothing");
  TriMesh m = source;
  cleanUp(m);
  if (m.t.empty()) return m;
  const auto rim = openEdgesOf(m);
  if (rim.empty()) {
    TriMesh inner = offsetSurface(m, -thickness, resolution);
    if (inner.t.empty()) throw std::runtime_error("the wall is thicker than the shape");
    flipInsideOut(inner);
    return join({&m, &inner});
  }
  // An open surface: the same faces again, moved along the normals, and the rim closed between.
  const auto n = vertexNormals(m);
  const int points = int(m.v.size()), faces = int(m.t.size());
  const bool masked = !m.mask.empty();
  for (int i = 0; i < points; ++i) {
    m.v.push_back(m.v[std::size_t(i)] - n[std::size_t(i)] * thickness);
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
  for (auto& [a, b] : rim) {
    const int f = int(m.t.size());
    m.t.push_back({b, a, a + points});
    m.t.push_back({b, a + points, b + points});
    m.mate.push_back(f + 1), m.mate.push_back(f);
  }
  m.fit();
  return m;
}

TriMesh planeCut(const TriMesh& source, int axis, float position, bool keepAbove, bool cap) {
  axis = std::clamp(axis, 0, 2);
  TriMesh m = source;
  m.mate.clear();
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
    kept.push_back({poly[0], poly[1], poly[2]});
    if (n == 4) kept.push_back({poly[0], poly[2], poly[3]});
    auto bit = [&](int side, int to) { return side >= 0 && m.creased(i, side) ? 1 << to : 0; };
    if (!m.group.empty()) group.insert(group.end(), std::size_t(n - 2), m.group[i]);
    if (!m.crease.empty()) {
      crease.push_back(std::uint8_t(bit(from[0], 0) | bit(from[1], 1) | (n == 3 ? bit(from[2], 2) : 0)));
      if (n == 4) crease.push_back(std::uint8_t(bit(from[2], 1) | bit(from[3], 2)));
    }
  }
  m.t = std::move(kept), m.group = std::move(group), m.crease = std::move(crease);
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
