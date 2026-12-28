// Made-up shapes for judging the sculpt tools: a rough ball, a bracket with sharp edges, an open leaf.
#pragma once

#include <akriti/sculpt/trimesh.hpp>

#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace shapes {

using namespace ak::sculpt;

inline float waves(const V3& p, float f) {
  const float x = p.x * f, y = p.y * f, z = p.z * f;
  return std::sin(x) * std::sin(y * 1.3f + 1) + std::sin(y) * std::sin(z * 1.1f + 2) + std::sin(z) * std::sin(x * 1.7f + 3);
}

// About 200 across, 20 * 4^levels triangles: broad forms, lumps, and pores about 3 wide.
inline TriMesh roughBall(int levels) {
  TriMesh m;
  const float t = 1.6180339f;
  const V3 v[12] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
  const int f[20][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                        {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
  for (auto& p : v) m.v.push_back(p.normalized());
  for (auto& x : f) m.t.push_back({x[0], x[1], x[2]});
  for (int i = 0; i < levels; ++i) {
    divide(m, false);
    for (auto& p : m.v) p = p.normalized();
  }
  for (auto& p : m.v) p = p * (100 + 8 * waves(p, 3) + 1.2f * waves(p, 17) + 0.35f * std::fmax(-0.6f, waves(p, 70)));
  return m;
}

inline TriMesh sheet(const V3& o, const V3& u, const V3& v, int n) {
  TriMesh m;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i) m.v.push_back(o + u * (float(i) / float(n)) + v * (float(j) / float(n)));
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      const int a = j * (n + 1) + i, b = a + 1, c = b + n + 1, d = a + n + 1;
      m.t.push_back({a, b, c}), m.t.push_back({a, c, d});
    }
  return m;
}

// An L-shaped block with a slanted side, 100 x 60 x 50, turned so that nothing lies along the grid.
inline TriMesh bracket(int n) {
  const std::vector<std::pair<float, float>> c = {{0, 0}, {100, 0}, {100, 22}, {38, 22}, {20, 60}, {0, 60}};
  std::vector<TriMesh> sides;
  for (std::size_t i = 0; i < c.size(); ++i) {
    const auto [ax, ay] = c[i];
    const auto [bx, by] = c[(i + 1) % c.size()];
    sides.push_back(sheet({ax, ay, 0}, {bx - ax, by - ay, 0}, {0, 0, 50}, n));
  }
  std::vector<const TriMesh*> all;
  for (auto& s : sides) all.push_back(&s);
  TriMesh m = join(all);
  weld(m, 1e-3f);
  capFlat(m);
  orient(m);
  const float a = 0.4f, b = 0.3f;
  for (auto& q : m.v) {
    const V3 r{q.x * std::cos(a) - q.y * std::sin(a), q.x * std::sin(a) + q.y * std::cos(a), q.z};
    q = {r.x, r.y * std::cos(b) - r.z * std::sin(b), r.y * std::sin(b) + r.z * std::cos(b)};
  }
  return m;
}

// An open, wavy leaf, 200 long.
inline TriMesh leaf(int n) {
  TriMesh m = sheet({-1, -1, 0}, {2, 0, 0}, {0, 2, 0}, n);
  for (auto& p : m.v) {
    const float x = p.x, y = p.y, w = 50 * (1 - y * y * 0.6f) * (1 + 0.12f * std::sin(9 * y));
    p = {x * w, y * 100, 12 * std::sin(x * 2.2f) * std::cos(y * 3)};
  }
  return m;
}

// Places along the edges where faces meet more sharply than `degrees`.
inline std::vector<V3> onSharpEdges(const TriMesh& m, float degrees) {
  std::vector<V3> out;
  std::map<std::pair<int, int>, V3> seen;
  const float least = std::cos(degrees * 3.14159265f / 180);
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    const V3 n = faceVector(m, int(i)).normalized();
    for (int k = 0; k < 3; ++k) {
      const int a = m.t[i][k], b = m.t[i][(k + 1) % 3];
      const auto [it, fresh] = seen.insert({{std::min(a, b), std::max(a, b)}, n});
      if (fresh || it->second.dot(n) >= least) continue;
      for (int q = 0; q < 8; ++q) out.push_back(m.v[std::size_t(a)] + (m.v[std::size_t(b)] - m.v[std::size_t(a)]) * (float(q) / 8));
    }
  }
  return out;
}

inline std::vector<V3> onRims(const TriMesh& m) {
  std::vector<V3> out;
  for (auto& loop : boundaryLoops(m))
    for (std::size_t i = 0; i < loop.size(); ++i) out.push_back(m.v[std::size_t(loop[i])]);
  return out;
}

struct Off {
  double mean = 0, most = 0;
};
// How far places are from a surface.
inline Off off(const std::vector<V3>& places, const TriMesh& from) {
  Off r;
  if (places.empty() || from.t.empty()) return r;
  const Surface s(from);
  std::vector<float> d(places.size());
  parallelFor(places.size(), 1000, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) d[i] = std::sqrt(s.nearest(places[i]).dist2);
  });
  for (float x : d) r.mean += x, r.most = std::fmax(r.most, double(x));
  r.mean /= double(d.size());
  return r;
}
// The rims of a mesh as thin faces, so that distances to them can be asked.
inline TriMesh rimsAsFaces(const TriMesh& m) {
  TriMesh r;
  for (auto& loop : boundaryLoops(m))
    for (std::size_t i = 0; i < loop.size(); ++i) {
      const int k = int(r.v.size());
      const V3 a = m.v[std::size_t(loop[i])], b = m.v[std::size_t(loop[(i + 1) % loop.size()])];
      r.v.push_back(a), r.v.push_back(b), r.v.push_back(a + V3{1e-5f, 1e-5f, 1e-5f});
      r.t.push_back({k, k + 1, k + 2});
    }
  return r;
}

}  // namespace shapes
