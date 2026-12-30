#pragma once

#include <akriti/sculpt/trimesh.hpp>

#include <algorithm>
#include <vector>

// Sides of faces of one group that go through a face of another; faces that share a point are left out.
inline std::size_t crossings(const ak::sculpt::TriMesh& m) {
  std::vector<ak::sculpt::Box3> box(m.t.size());
  std::vector<int> order(m.t.size());
  for (std::size_t f = 0; f < m.t.size(); ++f) {
    order[f] = int(f);
    for (int p : m.t[f]) box[f].add(m.v[std::size_t(p)]);
  }
  std::sort(order.begin(), order.end(), [&](int a, int b) { return box[std::size_t(a)].lo.x < box[std::size_t(b)].lo.x; });
  float wide = 0;
  for (auto& b : box) wide = std::max(wide, b.hi.x - b.lo.x);
  auto pierces = [&](int f, int g) {
    const ak::sculpt::Tri &a = m.t[std::size_t(f)], &b = m.t[std::size_t(g)];
    const ak::sculpt::V3 q[3] = {m.v[std::size_t(b[0])], m.v[std::size_t(b[1])], m.v[std::size_t(b[2])]}, n = (q[1] - q[0]).cross(q[2] - q[0]);
    for (int k = 0; k < 3; ++k) {
      const ak::sculpt::V3 p0 = m.v[std::size_t(a[k])], p1 = m.v[std::size_t(a[(k + 1) % 3])];
      const float d0 = n.dot(p0 - q[0]), d1 = n.dot(p1 - q[0]);
      if (d0 * d1 >= 0) continue;
      const ak::sculpt::V3 at = p0 + (p1 - p0) * (d0 / (d0 - d1));
      bool in = true;
      for (int j = 0; j < 3; ++j) in = in && n.dot((q[(j + 1) % 3] - q[j]).cross(at - q[j])) > 0;
      if (in) return true;
    }
    return false;
  };
  std::size_t count = 0;
  for (std::size_t i = 0; i < order.size(); ++i)
    for (std::size_t j = i + 1; j < order.size(); ++j) {
      const int f = order[i], g = order[j];
      const ak::sculpt::Box3 &a = box[std::size_t(f)], &b = box[std::size_t(g)];
      if (b.lo.x > a.hi.x) break;
      if (m.groupAt(std::size_t(f)) == m.groupAt(std::size_t(g)) || a.lo.y > b.hi.y || b.lo.y > a.hi.y || a.lo.z > b.hi.z || b.lo.z > a.hi.z) continue;
      bool joined = false;
      for (int p : m.t[std::size_t(f)])
        for (int q : m.t[std::size_t(g)]) joined = joined || p == q;
      if (!joined && (pierces(f, g) || pierces(g, f))) ++count;
    }
  return count;
}
