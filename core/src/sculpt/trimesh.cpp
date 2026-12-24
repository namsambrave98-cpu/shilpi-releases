// Whole-mesh basics for sculpting: measures, repair, holes, subdivision, smoothing, nearest point.
#include "internal.hpp"

#include <cstdio>
#include <numeric>
#include <sstream>

namespace ak::sculpt {

Box3 bounds(const TriMesh& m) {
  Box3 b;
  for (auto& p : m.v) b.add(p);
  return b;
}

V3 faceVector(const TriMesh& m, int i) {
  const Tri& f = m.t[std::size_t(i)];
  return (m.v[std::size_t(f[1])] - m.v[std::size_t(f[0])]).cross(m.v[std::size_t(f[2])] - m.v[std::size_t(f[0])]);
}

std::vector<V3> vertexNormals(const TriMesh& m) {
  std::vector<V3> n(m.v.size());
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const V3 a = faceVector(m, int(i));
    for (int k : m.t[i]) n[std::size_t(k)] += a;
  }
  parallelFor(n.size(), 20000, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) n[i] = n[i].normalized();
  });
  return n;
}

double area(const TriMesh& m) {
  double s = 0;
  for (std::size_t i = 0; i < m.t.size(); ++i) s += faceVector(m, int(i)).length();
  return s / 2;
}

double volume(const TriMesh& m) {
  if (m.v.empty()) return 0;
  const V3 o = bounds(m).centre();
  double s = 0;
  for (auto& f : m.t) {
    const V3 a = m.v[std::size_t(f[0])] - o, b = m.v[std::size_t(f[1])] - o, c = m.v[std::size_t(f[2])] - o;
    s += double(a.dot(b.cross(c)));
  }
  return s / 6;
}

namespace {

// Edges of a mesh, seen from the lower point: how many faces run each way.
struct EdgeCount {
  std::size_t open = 0, bad = 0;
};
EdgeCount countEdges(const TriMesh& m, const Adjacency& a) {
  EdgeCount c;
  std::vector<std::pair<int, int>> round;  // other end, faces
  for (int v = 0; v < int(m.v.size()); ++v) {
    round.clear();
    for (const int* f = a.begin(v); f != a.end(v); ++f)
      for (int k : m.t[std::size_t(*f)]) {
        if (k <= v) continue;
        auto it = std::find_if(round.begin(), round.end(), [&](auto& r) { return r.first == k; });
        if (it == round.end()) round.push_back({k, 1});
        else ++it->second;
      }
    for (auto& r : round) c.open += r.second == 1, c.bad += r.second > 2;
  }
  return c;
}

// A part number for every triangle (faces that share a point are one part).
std::vector<int> partsOf(const TriMesh& m, std::size_t& count) {
  std::vector<int> up(m.v.size());
  std::iota(up.begin(), up.end(), 0);
  auto root = [&](int x) {
    while (up[std::size_t(x)] != x) x = up[std::size_t(x)] = up[std::size_t(up[std::size_t(x)])];
    return x;
  };
  for (auto& f : m.t)
    for (int k = 1; k < 3; ++k) {
      const int a = root(f[0]), b = root(f[k]);
      if (a != b) up[std::size_t(a)] = b;
    }
  std::vector<int> name(m.v.size(), -1), out(m.t.size());
  count = 0;
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const int r = root(m.t[i][0]);
    if (name[std::size_t(r)] < 0) name[std::size_t(r)] = int(count++);
    out[i] = name[std::size_t(r)];
  }
  return out;
}

// Keeps the triangles marked, drops points no face uses.
void keepTriangles(TriMesh& m, const std::vector<char>& keep) {
  std::vector<int> now(m.t.size(), -1);
  std::size_t n = 0;
  for (std::size_t i = 0; i < m.t.size(); ++i)
    if (keep[i]) now[i] = int(n++);
  if (!m.mate.empty()) {
    std::vector<int> mate(n, -1);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      if (keep[i] && m.mate[i] >= 0) mate[std::size_t(now[i])] = now[std::size_t(m.mate[i])];
    m.mate = std::move(mate);
  }
  for (std::size_t i = 0; i < m.t.size(); ++i)
    if (keep[i]) m.t[std::size_t(now[i])] = m.t[i];
  m.t.resize(n);
  std::vector<int> at(m.v.size(), -1);
  for (auto& f : m.t)
    for (int k : f) at[std::size_t(k)] = 0;
  int p = 0;
  for (std::size_t i = 0; i < m.v.size(); ++i)
    if (at[i] == 0) {
      at[i] = p;
      m.v[std::size_t(p)] = m.v[i];
      if (!m.mask.empty()) m.mask[std::size_t(p)] = m.mask[i];
      ++p;
    }
  m.v.resize(std::size_t(p));
  if (!m.mask.empty()) m.mask.resize(std::size_t(p));
  for (auto& f : m.t)
    for (int& k : f) k = at[std::size_t(k)];
}

}  // namespace

std::string Report::text() const {
  std::ostringstream s;
  s << points << " points, " << triangles << " triangles";
  if (quads) s << " (" << quads << " quads)";
  s << ", " << parts << (parts == 1 ? " part" : " parts");
  if (closed()) s << ", watertight";
  else {
    if (holes) s << ", " << holes << (holes == 1 ? " hole" : " holes");
    if (openEdges) s << ", " << openEdges << " open edges";
    if (badEdges) s << ", " << badEdges << " non-manifold edges";
  }
  if (degenerate) s << ", " << degenerate << " flat faces";
  return s.str();
}

Report report(const TriMesh& m) {
  Report r;
  r.points = m.v.size(), r.triangles = m.t.size();
  for (std::size_t i = 0; i < m.mate.size(); ++i) r.quads += m.mate[i] > int(i);
  const Adjacency a(m);
  const auto e = countEdges(m, a);
  r.openEdges = e.open, r.badEdges = e.bad;
  r.holes = boundaryLoops(m).size();
  partsOf(m, r.parts);
  for (std::size_t i = 0; i < m.t.size(); ++i) r.degenerate += faceVector(m, int(i)).length2() == 0;
  r.area = area(m), r.volume = volume(m);
  return r;
}

std::size_t weld(TriMesh& m, float distance) {
  const float cell = std::max(distance, 0.0f);
  std::vector<int> to(m.v.size()), next(m.v.size(), -1);
  IntMap grid(m.v.size());
  const V3 lo = bounds(m).lo;
  auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) {
    return std::uint64_t((x & 0x1fffff) | ((y & 0x1fffff) << 21) | ((z & 0x1fffff) << 42));
  };
  std::size_t merged = 0;
  for (std::size_t i = 0; i < m.v.size(); ++i) {
    const V3 p = m.v[i];
    to[i] = int(i);
    if (cell == 0) {
      std::uint32_t b[3];
      const float q[3] = {p.x + 0.0f, p.y + 0.0f, p.z + 0.0f};  // -0 is 0
      std::memcpy(b, q, 12);
      std::uint64_t k = (std::uint64_t(b[0]) * 0x9e3779b97f4a7c15ull ^ b[1]) * 0x9e3779b97f4a7c15ull ^ b[2];
      int& head = grid.at(k, -1);
      int j = head;
      while (j >= 0 && !(m.v[std::size_t(j)] == p)) j = next[std::size_t(j)];
      if (j >= 0) to[i] = j, ++merged;
      else next[i] = head, head = int(i);
      continue;
    }
    const std::int64_t c[3] = {std::int64_t((p.x - lo.x) / cell), std::int64_t((p.y - lo.y) / cell), std::int64_t((p.z - lo.z) / cell)};
    int found = -1;
    for (int dx = -1; dx <= 1 && found < 0; ++dx)
      for (int dy = -1; dy <= 1 && found < 0; ++dy)
        for (int dz = -1; dz <= 1 && found < 0; ++dz)
          if (int* head = grid.find(key(c[0] + dx, c[1] + dy, c[2] + dz)))
            for (int j = *head; j >= 0; j = next[std::size_t(j)])
              if ((m.v[std::size_t(j)] - p).length2() <= distance * distance) {
                found = j;
                break;
              }
    if (found >= 0) {
      to[i] = found, ++merged;
    } else {
      int& head = grid.at(key(c[0], c[1], c[2]), -1);
      next[i] = head, head = int(i);
    }
  }
  if (merged) {
    for (auto& f : m.t)
      for (int& k : f) k = to[std::size_t(k)];
    removeDegenerate(m);
  }
  return merged;
}

std::size_t removeDegenerate(TriMesh& m) {
  std::vector<char> keep(m.t.size(), 1);
  std::size_t gone = 0;
  const Adjacency a(m);
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const Tri& f = m.t[i];
    if (f[0] == f[1] || f[1] == f[2] || f[2] == f[0]) {
      keep[i] = 0, ++gone;
      continue;
    }
    // The same three points twice: the first one stays.
    for (const int* j = a.begin(f[0]); j != a.end(f[0]); ++j)
      if (std::size_t(*j) < i && keep[std::size_t(*j)] && holds(m.t[std::size_t(*j)], f[1]) && holds(m.t[std::size_t(*j)], f[2])) {
        keep[i] = 0, ++gone;
        break;
      }
  }
  keepTriangles(m, keep);
  return gone;
}

std::size_t splitNonManifold(TriMesh& m) {
  std::size_t total = 0;
  for (int pass = 0; pass < 3; ++pass) {
    const Adjacency a(m);
    // For every side of every face, the face it is stuck to across that edge (-1: none).
    std::vector<std::array<int, 3>> over(m.t.size(), {-1, -1, -1});
    std::vector<int> round;
    bool anyBad = false;
    for (std::size_t i = 0; i < m.t.size(); ++i)
      for (int s = 0; s < 3; ++s) {
        if (over[i][s] >= 0) continue;
        const int p = m.t[i][s], q = m.t[i][(s + 1) % 3];
        round.clear();
        for (const int* f = a.begin(p); f != a.end(p); ++f)
          if (holds(m.t[std::size_t(*f)], q)) round.push_back(*f);
        if (round.size() < 2) continue;
        if (round.size() > 2) anyBad = true;
        // The partner runs the other way and lies nearest in angle.
        int best = -1;
        float bestCos = -2;
        const V3 n = faceVector(m, int(i)).normalized();
        for (int j : round) {
          if (std::size_t(j) == i || !runs(m.t[std::size_t(j)], q, p)) continue;
          bool taken = false;
          for (int k = 0; k < 3; ++k)
            taken = taken || (over[std::size_t(j)][k] >= 0 && m.t[std::size_t(j)][k] == q && m.t[std::size_t(j)][(k + 1) % 3] == p);
          if (taken) continue;
          const float c = faceVector(m, j).normalized().dot(n);
          if (c > bestCos) bestCos = c, best = j;
        }
        if (best < 0 && round.size() == 2) best = round[0] == int(i) ? round[1] : round[0];  // wound the wrong way
        if (best < 0) continue;
        over[i][s] = best;
        for (int k = 0; k < 3; ++k) {
          const int x = m.t[std::size_t(best)][k], y = m.t[std::size_t(best)][(k + 1) % 3];
          if ((x == p && y == q) || (x == q && y == p)) over[std::size_t(best)][k] = int(i);
        }
      }
    // A point whose faces fall into groups that do not touch becomes one point for each group.
    std::size_t made = 0;
    const std::size_t points = m.v.size();
    std::vector<int> fan, group, stack;
    std::vector<std::pair<int, std::array<int, 2>>> moves;  // face, corner, new point
    for (std::size_t v = 0; v < points; ++v) {
      fan.assign(a.begin(int(v)), a.end(int(v)));
      group.assign(fan.size(), -1);
      int groups = 0;
      for (std::size_t s = 0; s < fan.size(); ++s) {
        if (group[s] >= 0) continue;
        group[s] = groups;
        stack.assign(1, int(s));
        while (!stack.empty()) {
          const int i = stack.back();
          stack.pop_back();
          const Tri& f = m.t[std::size_t(fan[std::size_t(i)])];
          for (int k = 0; k < 3; ++k) {
            if (f[k] != int(v) && f[(k + 1) % 3] != int(v)) continue;
            const int j = over[std::size_t(fan[std::size_t(i)])][k];
            if (j < 0) continue;
            const auto at = std::find(fan.begin(), fan.end(), j) - fan.begin();
            if (at < std::ptrdiff_t(fan.size()) && group[std::size_t(at)] < 0) group[std::size_t(at)] = groups, stack.push_back(int(at));
          }
        }
        ++groups;
      }
      if (groups < 2) continue;
      std::vector<int> ids(static_cast<std::size_t>(groups), static_cast<int>(v));
      for (int g = 1; g < groups; ++g) {
        ids[std::size_t(g)] = int(m.v.size());
        const V3 p = m.v[v];
        m.v.push_back(p);
        if (!m.mask.empty()) m.mask.push_back(m.mask[v]);
        ++made;
      }
      for (std::size_t s = 0; s < fan.size(); ++s)
        if (group[s] > 0)
          for (int k = 0; k < 3; ++k)
            if (m.t[std::size_t(fan[s])][k] == int(v)) moves.push_back({fan[s], {k, ids[std::size_t(group[s])]}});
    }
    for (auto& [f, c] : moves) m.t[std::size_t(f)][c[0]] = c[1];
    total += made;
    if (!anyBad || !made) break;
  }
  return total;
}

std::size_t orient(TriMesh& m) {
  const Adjacency a(m);
  std::vector<char> seen(m.t.size(), 0), flip(m.t.size(), 0);
  std::vector<int> part, stack;
  std::size_t changed = 0;
  struct Shell {
    std::vector<int> part;
    Box3 box;
    bool open, all, cavity;  // cavity: closed, and already facing inwards all over
  };
  std::vector<Shell> shells;
  const V3 o = bounds(m).centre();
  for (std::size_t s = 0; s < m.t.size(); ++s) {
    if (seen[s]) continue;
    seen[s] = 1;
    stack.assign(1, int(s)), part.assign(1, int(s));
    bool open = false;
    while (!stack.empty()) {
      const int i = stack.back();
      stack.pop_back();
      for (int k = 0; k < 3; ++k) {
        int p = m.t[std::size_t(i)][k], q = m.t[std::size_t(i)][(k + 1) % 3];
        if (flip[std::size_t(i)]) std::swap(p, q);
        int uses = 0;
        for (const int* f = a.begin(p); f != a.end(p); ++f) {
          if (*f == i || !holds(m.t[std::size_t(*f)], q)) continue;
          ++uses;
          if (seen[std::size_t(*f)]) continue;
          seen[std::size_t(*f)] = 1;
          flip[std::size_t(*f)] = runs(m.t[std::size_t(*f)], p, q);  // the neighbour must run q to p
          stack.push_back(*f), part.push_back(*f);
        }
        open = open || uses != 1;
      }
    }
    double vol = 0;
    std::size_t turned = 0;
    for (int i : part) {
      const Tri& f = m.t[std::size_t(i)];
      const V3 x = m.v[std::size_t(f[0])] - o, y = m.v[std::size_t(f[1])] - o, z = m.v[std::size_t(f[2])] - o;
      vol += (flip[std::size_t(i)] ? -1.0 : 1.0) * double(x.dot(y.cross(z)));
      turned += flip[std::size_t(i)] != 0;
    }
    // A closed part looks outwards; an open one goes the way most of its faces already did.
    const bool all = open ? turned * 2 > part.size() : vol < 0;
    Box3 box;
    for (int i : part)
      for (int k : m.t[std::size_t(i)]) box.add(m.v[std::size_t(k)]);
    shells.push_back({part, box, open, all, !open && turned == 0 && vol < 0});
  }
  auto holdsBox = [](const Box3& a, const Box3& b) {
    return a.lo.x < b.lo.x && a.lo.y < b.lo.y && a.lo.z < b.lo.z && a.hi.x > b.hi.x && a.hi.y > b.hi.y && a.hi.z > b.hi.z;
  };
  for (const Shell& s : shells) {
    bool all = s.all;
    // An inward shell inside another closed one is the wall of a hollow: it stays as it is.
    if (s.cavity)
      for (const Shell& other : shells)
        if (!other.open && &other != &s && holdsBox(other.box, s.box)) all = false;
    for (int i : s.part)
      if (bool(flip[std::size_t(i)]) != all) {
        std::swap(m.t[std::size_t(i)][1], m.t[std::size_t(i)][2]);
        ++changed;
      }
  }
  return changed;
}

std::size_t removeSmallParts(TriMesh& m, std::size_t keepAtLeast) {
  std::size_t count = 0;
  const auto part = partsOf(m, count);
  if (count < 2) return 0;
  std::vector<std::size_t> size(count, 0);
  for (int p : part) ++size[std::size_t(p)];
  const std::size_t largest = std::size_t(std::max_element(size.begin(), size.end()) - size.begin());
  std::vector<char> keep(m.t.size(), 1);
  std::size_t gone = 0;
  for (std::size_t p = 0; p < count; ++p) gone += p != largest && size[p] < keepAtLeast;
  if (!gone) return 0;
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const std::size_t p = std::size_t(part[i]);
    keep[i] = p == largest || size[p] >= keepAtLeast;
  }
  keepTriangles(m, keep);
  return gone;
}

std::vector<std::vector<int>> boundaryLoops(const TriMesh& m) {
  const Adjacency a(m);
  // Open sides, as the face runs them.
  std::vector<std::pair<int, int>> open;
  for (std::size_t i = 0; i < m.t.size(); ++i)
    for (int k = 0; k < 3; ++k) {
      const int p = m.t[i][k], q = m.t[i][(k + 1) % 3];
      bool met = false;
      for (const int* f = a.begin(p); f != a.end(p) && !met; ++f) met = *f != int(i) && holds(m.t[std::size_t(*f)], q);
      if (!met) open.push_back({p, q});
    }
  std::sort(open.begin(), open.end());
  std::vector<char> used(open.size(), 0);
  std::vector<std::vector<int>> loops;
  for (std::size_t s = 0; s < open.size(); ++s) {
    if (used[s]) continue;
    std::vector<int> loop;
    std::size_t at = s;
    for (;;) {
      used[at] = 1;
      loop.push_back(open[at].first);
      const int q = open[at].second;
      if (q == open[s].first) break;
      auto it = std::lower_bound(open.begin(), open.end(), std::pair<int, int>{q, -1});
      std::size_t next = open.size();
      for (; it != open.end() && it->first == q; ++it)
        if (!used[std::size_t(it - open.begin())]) {
          next = std::size_t(it - open.begin());
          break;
        }
      if (next == open.size()) break;  // a border that does not come back
      at = next;
    }
    if (loop.size() >= 3 && open[at].second == open[s].first) loops.push_back(std::move(loop));
  }
  return loops;
}

std::size_t closeHoles(TriMesh& m, std::size_t maxEdges) {
  auto loops = boundaryLoops(m);
  std::size_t closed = 0;
  const bool masked = !m.mask.empty();
  for (auto& loop : loops) {
    if (loop.size() > maxEdges) continue;
    ++closed;
    // The patch runs the border the other way.
    std::vector<int> outer(loop.rbegin(), loop.rend());
    V3 c;
    double edge = 0;
    for (std::size_t i = 0; i < outer.size(); ++i) {
      c += m.v[std::size_t(outer[i])];
      edge += (m.v[std::size_t(outer[(i + 1) % outer.size()])] - m.v[std::size_t(outer[i])]).length();
    }
    c = c / float(outer.size());
    edge /= double(outer.size());
    double radius = 0;
    for (int i : outer) radius += (m.v[std::size_t(i)] - c).length();
    radius /= double(outer.size());
    const std::size_t first = m.v.size(), firstFace = m.t.size();
    // Rings drawn in towards the middle, each with fewer points, stitched to the one outside.
    const int rings = std::clamp(int(std::lround(radius / std::max(edge, 1e-12))), 1, 400);
    std::vector<int> ring = outer;
    auto point = [&](const V3& p) {
      m.v.push_back(p);
      if (masked) m.mask.push_back(0);
      return int(m.v.size()) - 1;
    };
    for (int r = 1; r < rings && ring.size() > 6; ++r) {
      const double keep = 1.0 - 1.0 / double(rings - r + 1);
      const int n = std::max(6, int(std::lround(double(ring.size()) * keep)));
      std::vector<int> in;
      in.reserve(std::size_t(n));
      for (int i = 0; i < n; ++i) {
        const double at = double(i) * double(ring.size()) / n;
        const std::size_t k = std::size_t(at);
        const float t = float(at - double(k));
        const V3 p = m.v[std::size_t(ring[k])] * (1 - t) + m.v[std::size_t(ring[(k + 1) % ring.size()])] * t;
        in.push_back(point(p + (c - p) * float(1.0 - keep)));
      }
      // Two rings into a band: whichever is behind in its turn gives the next triangle.
      std::size_t i = 0, j = 0;
      const std::size_t no = ring.size(), ni = in.size();
      while (i < no || j < ni) {
        if (j >= ni || (i < no && double(i + 1) / double(no) <= double(j + 1) / double(ni))) {
          m.t.push_back({ring[i % no], ring[(i + 1) % no], in[j % ni]});
          ++i;
        } else {
          m.t.push_back({in[j % ni], ring[i % no], in[(j + 1) % ni]});
          ++j;
        }
      }
      ring = std::move(in);
    }
    if (ring.size() == 3) {
      m.t.push_back({ring[0], ring[1], ring[2]});
    } else {
      V3 mid;
      for (int i : ring) mid += m.v[std::size_t(i)];
      const int k = point(mid / float(ring.size()));
      for (std::size_t i = 0; i < ring.size(); ++i) m.t.push_back({ring[i], ring[(i + 1) % ring.size()], k});
    }
    // The inside settles like a soap film; the border stays.
    const std::size_t added = m.v.size() - first;
    if (added) {
      std::vector<std::vector<int>> nb(added);
      for (std::size_t f = firstFace; f < m.t.size(); ++f)
        for (int k = 0; k < 3; ++k) {
          const int p = m.t[f][k], q = m.t[f][(k + 1) % 3];
          if (std::size_t(p) >= first) nb[std::size_t(p) - first].push_back(q);
          if (std::size_t(q) >= first) nb[std::size_t(q) - first].push_back(p);
        }
      const int rounds = std::min(20 + 4 * rings * rings, 600);
      for (int it = 0; it < rounds; ++it)
        for (std::size_t i = 0; i < added; ++i) {
          V3 s;
          for (int k : nb[i]) s += m.v[std::size_t(k)];
          if (!nb[i].empty()) m.v[first + i] = s / float(nb[i].size());
        }
    }
    if (!m.mate.empty()) m.mate.resize(m.t.size(), -1);
  }
  return closed;
}

void cleanUp(TriMesh& m) {
  weld(m, 0);
  removeDegenerate(m);
  splitNonManifold(m);
  orient(m);
}

void flipInsideOut(TriMesh& m) {
  for (auto& f : m.t) std::swap(f[1], f[2]);
}

TriMesh join(const std::vector<const TriMesh*>& parts) {
  TriMesh m;
  bool masked = false, mated = false;
  for (auto* p : parts) masked = masked || !p->mask.empty(), mated = mated || !p->mate.empty();
  for (auto* p : parts) {
    const int base = int(m.v.size()), faces = int(m.t.size());
    m.v.insert(m.v.end(), p->v.begin(), p->v.end());
    for (auto f : p->t) m.t.push_back({f[0] + base, f[1] + base, f[2] + base});
    if (masked)
      for (std::size_t i = 0; i < p->v.size(); ++i) m.mask.push_back(p->maskAt(i));
    if (mated)
      for (std::size_t i = 0; i < p->t.size(); ++i)
        m.mate.push_back(i < p->mate.size() && p->mate[i] >= 0 ? p->mate[i] + faces : -1);
  }
  return m;
}

void divide(TriMesh& m, bool smooth) {
  IntMap edges(m.t.size() * 2);
  struct Edge {
    int a, b;
    int c = -1, d = -1;  // the points opposite
    int faces = 0;
  };
  std::vector<Edge> list;
  list.reserve(m.t.size() * 3 / 2);
  std::vector<std::array<int, 3>> mid(m.t.size());
  for (std::size_t i = 0; i < m.t.size(); ++i)
    for (int k = 0; k < 3; ++k) {
      const int p = m.t[i][k], q = m.t[i][(k + 1) % 3], o = m.t[i][(k + 2) % 3];
      const int e = edges.at(edgeKey(p, q), int(list.size()));
      if (e == int(list.size())) list.push_back({p, q});
      Edge& E = list[std::size_t(e)];
      (E.faces == 0 ? E.c : E.d) = o;
      ++E.faces;
      mid[i][k] = e;
    }
  const std::size_t nv = m.v.size();
  std::vector<V3> v(nv + list.size());
  std::copy(m.v.begin(), m.v.end(), v.begin());
  for (std::size_t e = 0; e < list.size(); ++e) {
    const Edge& E = list[e];
    V3 p = (m.v[std::size_t(E.a)] + m.v[std::size_t(E.b)]) * 0.5f;
    if (smooth && E.faces == 2) p = (m.v[std::size_t(E.a)] + m.v[std::size_t(E.b)]) * 0.375f + (m.v[std::size_t(E.c)] + m.v[std::size_t(E.d)]) * 0.125f;
    v[nv + e] = p;
  }
  if (smooth) {
    std::vector<V3> sum(nv), edgeSum(nv);
    std::vector<int> n(nv, 0), border(nv, 0);
    for (auto& E : list) {
      sum[std::size_t(E.a)] += m.v[std::size_t(E.b)], sum[std::size_t(E.b)] += m.v[std::size_t(E.a)];
      ++n[std::size_t(E.a)], ++n[std::size_t(E.b)];
      if (E.faces != 2) {
        edgeSum[std::size_t(E.a)] += m.v[std::size_t(E.b)], edgeSum[std::size_t(E.b)] += m.v[std::size_t(E.a)];
        ++border[std::size_t(E.a)], ++border[std::size_t(E.b)];
      }
    }
    for (std::size_t i = 0; i < nv; ++i) {
      if (border[i] == 2) v[i] = m.v[i] * 0.75f + edgeSum[i] * 0.125f;
      else if (!border[i] && n[i] > 2) {
        const float beta = n[i] == 3 ? 3.0f / 16 : 3.0f / (8 * float(n[i]));
        v[i] = m.v[i] * (1 - float(n[i]) * beta) + sum[i] * beta;
      }
    }
  }
  std::vector<Tri> t;
  t.reserve(m.t.size() * 4);
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const Tri f = m.t[i];
    const int ab = int(nv) + mid[i][0], bc = int(nv) + mid[i][1], ca = int(nv) + mid[i][2];
    t.push_back({f[0], ab, ca}), t.push_back({ab, f[1], bc}), t.push_back({ca, bc, f[2]}), t.push_back({ab, bc, ca});
  }
  if (!m.mask.empty()) {
    m.mask.resize(v.size());
    for (std::size_t e = 0; e < list.size(); ++e) m.mask[nv + e] = (m.mask[std::size_t(list[e].a)] + m.mask[std::size_t(list[e].b)]) / 2;
  }
  m.v = std::move(v), m.t = std::move(t);
  m.mate.clear();
}

namespace {
// The average of the points joined to each point (along the border only, for border points).
std::vector<V3> neighbourMean(const TriMesh& m, const Adjacency& a, const std::vector<char>& border) {
  std::vector<V3> out(m.v.size());
  parallelFor(m.v.size(), 5000, [&](std::size_t from, std::size_t to) {
    std::vector<int> ring;
    for (std::size_t i = from; i < to; ++i) {
      V3 s;
      int n = 0;
      ring.clear();
      for (const int* f = a.begin(int(i)); f != a.end(int(i)); ++f)
        for (int k : m.t[std::size_t(*f)])
          if (k != int(i)) ring.push_back(k);
      std::sort(ring.begin(), ring.end());
      for (std::size_t k = 0; k < ring.size();) {
        std::size_t j = k;
        while (j < ring.size() && ring[j] == ring[k]) ++j;
        if (!border[i] || j - k == 1) s += m.v[std::size_t(ring[k])], ++n;
        k = j;
      }
      out[i] = n ? s / float(n) : m.v[i];
    }
  });
  return out;
}
std::vector<char> borderPoints(const TriMesh& m) {
  std::vector<char> b(m.v.size(), 0);
  for (auto& l : boundaryLoops(m))
    for (int i : l) b[std::size_t(i)] = 1;
  return b;
}
}  // namespace

void smoothAll(TriMesh& m, int rounds, float strength, bool keepVolume) {
  const Adjacency a(m);
  const auto border = borderPoints(m);
  auto step = [&](float s) {
    const auto mean = neighbourMean(m, a, border);
    for (std::size_t i = 0; i < m.v.size(); ++i) m.v[i] += (mean[i] - m.v[i]) * (s * (1 - m.maskAt(i)));
  };
  for (int r = 0; r < rounds; ++r) {
    step(strength);
    if (keepVolume) step(-strength * 1.04f);  // Taubin: back out again, a little further
  }
}

void inflateAll(TriMesh& m, float distance) {
  const auto n = vertexNormals(m);
  for (std::size_t i = 0; i < m.v.size(); ++i) m.v[i] += n[i] * (distance * (1 - m.maskAt(i)));
}

void blurMask(TriMesh& m, int rounds) {
  if (m.mask.empty()) return;
  const Adjacency a(m);
  for (int r = 0; r < rounds; ++r) {
    std::vector<float> out(m.mask.size());
    for (std::size_t i = 0; i < m.v.size(); ++i) {
      float s = 0;
      int n = 0;
      for (const int* f = a.begin(int(i)); f != a.end(int(i)); ++f)
        for (int k : m.t[std::size_t(*f)]) s += m.mask[std::size_t(k)], ++n;
      out[i] = n ? s / float(n) : m.mask[i];
    }
    m.mask = std::move(out);
  }
}

void sharpenMask(TriMesh& m) {
  for (float& x : m.mask) x = std::clamp((x - 0.5f) * 3 + 0.5f, 0.0f, 1.0f);
}

V3 nearestOnTriangle(const V3& p, const V3& a, const V3& b, const V3& c, float& u, float& v, float& w) {
  const V3 ab = b - a, ac = c - a, ap = p - a;
  const float d1 = ab.dot(ap), d2 = ac.dot(ap);
  if (d1 <= 0 && d2 <= 0) return u = 1, v = 0, w = 0, a;
  const V3 bp = p - b;
  const float d3 = ab.dot(bp), d4 = ac.dot(bp);
  if (d3 >= 0 && d4 <= d3) return u = 0, v = 1, w = 0, b;
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) {
    const float t = d1 - d3 != 0 ? d1 / (d1 - d3) : 0;
    return u = 1 - t, v = t, w = 0, a + ab * t;
  }
  const V3 cp = p - c;
  const float d5 = ab.dot(cp), d6 = ac.dot(cp);
  if (d6 >= 0 && d5 <= d6) return u = 0, v = 0, w = 1, c;
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) {
    const float t = d2 - d6 != 0 ? d2 / (d2 - d6) : 0;
    return u = 1 - t, v = 0, w = t, a + ac * t;
  }
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
    const float sum = (d4 - d3) + (d5 - d6), t = sum != 0 ? (d4 - d3) / sum : 0;
    return u = 0, v = 1 - t, w = t, b + (c - b) * t;
  }
  const float sum = va + vb + vc;
  if (sum == 0) return u = 1, v = 0, w = 0, a;
  v = vb / sum, w = vc / sum, u = 1 - v - w;
  return a + ab * v + ac * w;
}

namespace {

constexpr int kLeaf = 6;

// How many tree nodes there are over k triangles and over k + 1: the halves of a split are known in
// advance, so each branch can be given its own stretch of the array and built on its own core.
std::pair<int, int> nodesFor(int k) {
  if (k + 1 <= kLeaf) return {1, 1};
  const int h = k / 2;
  const auto [a, b] = nodesFor(h);
  const int first = k <= kLeaf ? 1 : 1 + (k % 2 ? a + b : 2 * a);
  const int second = 1 + (k % 2 ? 2 * b : a + b);
  return {first, second};
}

}  // namespace

Surface::Surface(const TriMesh& m) : m_(m), item_(m.t.size()) {
  if (m.t.empty()) return;
  std::vector<Item> items(m.t.size());
  parallelFor(m.t.size(), 20000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      Item& it = items[i];
      for (int k : m.t[i]) it.b.add(m.v[std::size_t(k)]);
      it.centre = (m.v[std::size_t(m.t[i][0])] + m.v[std::size_t(m.t[i][1])] + m.v[std::size_t(m.t[i][2])]) / 3.0f;
      it.tri = int(i);
    }
  });
  n_.resize(std::size_t(nodesFor(int(items.size())).first));
  // The first few splits are made here; the branches under them are then built side by side.
  std::vector<std::array<int, 4>> later;
  build(items, 0, 0, int(items.size()), 1, 0, items.size() > 50000 ? &later : nullptr);
  parallelFor(later.size(), 1, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i)
      build(items, later[i][0], later[i][1], later[i][2], later[i][3], 0, nullptr);
  });
  parallelFor(items.size(), 20000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) item_[i] = items[i].tri;
  });
}

void Surface::build(std::vector<Item>& items, int node, int from, int to, int next, int depth, std::vector<std::array<int, 4>>* later) {
  if (later && depth == 4) {
    later->push_back({node, from, to, next});
    return;
  }
  Box3 b, c;
  for (int i = from; i < to; ++i) {
    b.add(items[std::size_t(i)].b.lo), b.add(items[std::size_t(i)].b.hi);
    c.add(items[std::size_t(i)].centre);
  }
  n_[std::size_t(node)] = {b, -1, from, to};
  if (to - from <= kLeaf) return;
  const V3 z = c.size();
  const int ax = z.x >= z.y && z.x >= z.z ? 0 : z.y >= z.z ? 1 : 2;
  const int mid = from + (to - from) / 2;
  std::nth_element(items.begin() + from, items.begin() + mid, items.begin() + to,
                   [ax](const Item& a, const Item& d) { return a.centre[ax] < d.centre[ax]; });
  n_[std::size_t(node)].left = next;
  const int below = next + 2;
  build(items, next, from, mid, below, depth + 1, later);
  build(items, next + 1, mid, to, below + nodesFor(mid - from).first - 1, depth + 1, later);
}

Surface::Near Surface::nearest(const V3& p, float maxDist2) const {
  Near best;
  best.dist2 = maxDist2;
  if (n_.empty()) return best;
  std::pair<int, float> stack[64];
  int top = 0;
  stack[top++] = {0, n_[0].b.distance2(p)};
  while (top) {
    const auto [id, d] = stack[--top];
    if (d >= best.dist2) continue;
    const Node& n = n_[std::size_t(id)];
    if (n.left < 0) {
      for (int i = n.from; i < n.to; ++i) {
        const int t = item_[std::size_t(i)];
        const Tri& f = m_.t[std::size_t(t)];
        float u, v, w;
        const V3 q = nearestOnTriangle(p, m_.v[std::size_t(f[0])], m_.v[std::size_t(f[1])], m_.v[std::size_t(f[2])], u, v, w);
        const float e = (q - p).length2();
        if (e < best.dist2) best = {q, t, u, v, w, e};
      }
      continue;
    }
    const float a = n_[std::size_t(n.left)].b.distance2(p), b = n_[std::size_t(n.left) + 1].b.distance2(p);
    // The nearer one is looked at first.
    if (a < b) stack[top++] = {n.left + 1, b}, stack[top++] = {n.left, a};
    else stack[top++] = {n.left, a}, stack[top++] = {n.left + 1, b};
  }
  return best;
}

}  // namespace ak::sculpt
