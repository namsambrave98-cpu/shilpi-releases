// Triangles of meshes in a tree, for nearest points and rays. Internal to akriti_core.
#pragma once
#include <akriti/mesh.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <thread>
#include <utility>
#include <vector>

namespace ak::meshtree {

struct Tris {
  std::vector<Vec3> v;
  std::vector<std::array<int, 3>> t;
};
inline void gather(Tris& all, const Mesh& m) {
  const int base = int(all.v.size());
  all.v.insert(all.v.end(), m.v.begin(), m.v.end());
  for (auto& t : mesh::triangles(m)) all.t.push_back({t[0] + base, t[1] + base, t[2] + base});
}

inline Vec3 nearestOn(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
  // Ericson's regions: corner, side or inside.
  const Vec3 ab = b - a, ac = c - a, ap = p - a;
  const double d1 = ab.dot(ap), d2 = ac.dot(ap);
  if (d1 <= 0 && d2 <= 0) return a;
  const Vec3 bp = p - b;
  const double d3 = ab.dot(bp), d4 = ac.dot(bp);
  if (d3 >= 0 && d4 <= d3) return b;
  const double vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / std::max(d1 - d3, 1e-300));
  const Vec3 cp = p - c;
  const double d5 = ab.dot(cp), d6 = ac.dot(cp);
  if (d6 >= 0 && d5 <= d6) return c;
  const double vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / std::max(d2 - d6, 1e-300));
  const double va = d3 * d6 - d5 * d4;
  if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return b + (c - b) * ((d4 - d3) / std::max((d4 - d3) + (d5 - d6), 1e-300));
  const double den = va + vb + vc;
  return den > 0 ? a + ab * (vb / den) + ac * (vc / den) : a;
}

// Boxes in a tree over triangles, for the nearest point and for rays.
struct Tree {
  struct Node {
    BBox b;
    int left = -1, right = -1, from = 0, to = 0;
  };
  const Tris& s;
  std::vector<Node> n;
  std::vector<int> item;
  explicit Tree(const Tris& t) : s(t), item(t.t.size()) {
    std::iota(item.begin(), item.end(), 0);
    if (item.empty()) return;
    std::vector<std::array<double, 3>> mid(item.size());  // three times the middle: only compared
    for (std::size_t i = 0; i < item.size(); ++i) {
      Vec3 q;
      for (int k : s.t[i]) q += s.v[std::size_t(k)];
      mid[i] = {q.x, q.y, q.z};
    }
    n.resize(nodes(item.size()).first);
    build(0, 0, int(item.size()), mid, item.size() > 100000 ? 2 : 0);
  }
  // How many nodes a run of `len` triangles takes, and one of `len + 1`.
  static std::pair<std::size_t, std::size_t> nodes(std::size_t len) {
    if (len < 4) return {1, 1};
    if (len == 4) return {1, 3};
    const auto [a, b] = nodes(len / 2);
    return len % 2 ? std::pair{1 + a + b, 1 + 2 * b} : std::pair{1 + 2 * a, 1 + a + b};
  }
  // The node `id` and all below it. Where each lies in the list follows from the counts alone, so the two halves of a
  // big tree are built side by side, `forks` levels deep.
  void build(int id, int from, int to, const std::vector<std::array<double, 3>>& centre, int forks) {
    BBox b;
    for (int i = from; i < to; ++i)
      for (int k : s.t[std::size_t(item[std::size_t(i)])]) b.add(s.v[std::size_t(k)]);
    n[std::size_t(id)] = {b, -1, -1, from, to};
    if (to - from > 4) {
      const Vec3 z = b.size();
      const int ax = z.x >= z.y && z.x >= z.z ? 0 : z.y >= z.z ? 1 : 2;
      auto c = [&](int i) { return centre[std::size_t(i)][std::size_t(ax)]; };
      const int mid = (from + to) / 2;
      std::nth_element(item.begin() + from, item.begin() + mid, item.begin() + to, [&](int a, int d) { return c(a) < c(d); });
      const int l = id + 1, r = l + int(nodes(std::size_t(mid - from)).first);
      n[std::size_t(id)].left = l, n[std::size_t(id)].right = r;
      if (forks > 0) {
        std::thread other([&, l] { build(l, from, mid, centre, forks - 1); });
        build(r, mid, to, centre, forks - 1);
        other.join();
      } else {
        build(l, from, mid, centre, 0);
        build(r, mid, to, centre, 0);
      }
    }
  }
  static double away(const BBox& b, const Vec3& p) {
    const Vec3 d{std::max({b.min.x - p.x, 0.0, p.x - b.max.x}), std::max({b.min.y - p.y, 0.0, p.y - b.max.y}), std::max({b.min.z - p.z, 0.0, p.z - b.max.z})};
    return d.length();
  }
  // The nearest point within `most`; the distance is `most` when there is none.
  double nearest(const Vec3 p, double most, Vec3& at, int* tri = nullptr) const {   // `at` may be the place asked about
    std::vector<int> todo{0};
    double best = most;
    while (!todo.empty() && !n.empty()) {
      const Node& x = n[std::size_t(todo.back())];
      todo.pop_back();
      if (away(x.b, p) >= best) continue;
      if (x.left < 0) {
        for (int i = x.from; i < x.to; ++i) {
          const auto& t = s.t[std::size_t(item[std::size_t(i)])];
          const Vec3 q = nearestOn(p, s.v[std::size_t(t[0])], s.v[std::size_t(t[1])], s.v[std::size_t(t[2])]);
          if (double d = (q - p).length(); d < best) {
            best = d, at = q;
            if (tri) *tri = item[std::size_t(i)];
          }
        }
      } else {
        const bool l = away(n[std::size_t(x.left)].b, p) < away(n[std::size_t(x.right)].b, p);
        todo.push_back(l ? x.right : x.left), todo.push_back(l ? x.left : x.right);
      }
    }
    return best;
  }
  // How far a ray goes from p before it meets something, beyond `least`.
  double ray(const Vec3& p, const Vec3& d, double least, int* tri = nullptr) const {
    std::vector<int> todo{0};
    double best = 1e300;
    while (!todo.empty() && !n.empty()) {
      const Node& x = n[std::size_t(todo.back())];
      todo.pop_back();
      double t0 = 0, t1 = best;
      for (auto [o, v, lo, hi] : {std::array{p.x, d.x, x.b.min.x, x.b.max.x}, std::array{p.y, d.y, x.b.min.y, x.b.max.y}, std::array{p.z, d.z, x.b.min.z, x.b.max.z}}) {
        if (std::abs(v) < 1e-14) {
          if (o < lo - 1e-9 || o > hi + 1e-9) t1 = -1;
          continue;
        }
        const double a = (lo - 1e-9 - o) / v, b = (hi + 1e-9 - o) / v;
        t0 = std::max(t0, std::min(a, b)), t1 = std::min(t1, std::max(a, b));
      }
      if (t0 > t1) continue;
      if (x.left >= 0) {
        todo.push_back(x.left), todo.push_back(x.right);
        continue;
      }
      for (int i = x.from; i < x.to; ++i) {
        const auto& t = s.t[std::size_t(item[std::size_t(i)])];
        const Vec3 &a = s.v[std::size_t(t[0])], e1 = s.v[std::size_t(t[1])] - a, e2 = s.v[std::size_t(t[2])] - a, h = d.cross(e2);
        const double det = e1.dot(h);
        if (std::abs(det) < 1e-14 * e1.length() * e2.length()) continue;
        const Vec3 q = p - a, k = q.cross(e1);
        const double u = q.dot(h) / det, v = d.dot(k) / det, w = e2.dot(k) / det;
        if (u >= -1e-9 && v >= -1e-9 && u + v <= 1 + 1e-9 && w > least && w < best) {
          best = w;
          if (tri) *tri = item[std::size_t(i)];
        }
      }
    }
    return best;
  }
};

}  // namespace ak::meshtree
