// What the reverse engineering files share. Internal to akriti_core.
#pragma once
#include <akriti/geometry.hpp>
#include <akriti/reverse.hpp>

#include "mesh_tree.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace ak::reverse {

constexpr double kPi = 3.14159265358979323846;
using Tri = std::array<int, 3>;
using Soup = meshtree::Tris;  // v: points, t: triangles

inline std::uint64_t edgeKey(int a, int b) {
  if (a > b) std::swap(a, b);
  return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b);
}

// Triangles with one index for each place. Points closer than `tol` become one.
inline Soup welded(const Mesh& m, double tol = 0) {
  BBox box = mesh::box(m);
  const double cell = std::max({tol, box.diagonal() * 1e-7, 1e-9});
  Soup s;
  std::unordered_map<std::uint64_t, std::vector<int>> grid;
  auto key = [](long long x, long long y, long long z) {
    return std::uint64_t(x * 73856093LL) ^ std::uint64_t(y * 19349663LL) ^ std::uint64_t(z * 83492791LL);
  };
  std::vector<int> at(m.v.size(), -1);
  auto place = [&](int i) {
    if (at[size_t(i)] >= 0) return at[size_t(i)];
    const Vec3 p = m.v[size_t(i)];
    const long long x = (long long)std::floor(p.x / cell), y = (long long)std::floor(p.y / cell), z = (long long)std::floor(p.z / cell);
    for (long long a = x - 1; a <= x + 1; ++a)
      for (long long b = y - 1; b <= y + 1; ++b)
        for (long long c = z - 1; c <= z + 1; ++c)
          if (auto it = grid.find(key(a, b, c)); it != grid.end())
            for (int k : it->second)
              if ((s.v[size_t(k)] - p).length() <= cell) return at[size_t(i)] = k;
    grid[key(x, y, z)].push_back(int(s.v.size()));
    at[size_t(i)] = int(s.v.size());
    s.v.push_back(p);
    return at[size_t(i)];
  };
  for (auto& t : mesh::triangles(m)) {
    const Tri q{place(t[0]), place(t[1]), place(t[2])};
    if (q[0] != q[1] && q[1] != q[2] && q[0] != q[2]) s.t.push_back(q);
  }
  return s;
}

inline Mesh asMesh(const Soup& s) {
  Mesh m;
  m.v = s.v;
  m.f.reserve(s.t.size());
  for (auto& t : s.t) m.f.push_back({t[0], t[1], t[2]});
  return mesh::compact(m);
}

// A round tolerance that suits the size: about a fifteen-hundredth of the diagonal.
inline double niceTolerance(double size) {
  const double t = std::max(size / 1500, 1e-4), step = std::pow(10, std::floor(std::log10(t)));
  const double k = t / step;
  return step * (k < 1.5 ? 1 : k < 3.5 ? 2 : k < 7.5 ? 5 : 10);
}

inline Vec3 rawNormal(const Soup& s, int f) {
  const Tri& t = s.t[size_t(f)];
  return (s.v[size_t(t[1])] - s.v[size_t(t[0])]).cross(s.v[size_t(t[2])] - s.v[size_t(t[0])]);
}
inline Vec3 triNormal(const Soup& s, int f) { return rawNormal(s, f).normalized(); }
inline double triArea(const Soup& s, int f) { return rawNormal(s, f).length() / 2; }
inline Vec3 triCentre(const Soup& s, int f) {
  const Tri& t = s.t[size_t(f)];
  return (s.v[size_t(t[0])] + s.v[size_t(t[1])] + s.v[size_t(t[2])]) / 3;
}
inline double angleBetween(const Vec3& a, const Vec3& b) {
  const double l = a.length() * b.length();
  return l > 0 ? std::acos(std::clamp(a.dot(b) / l, -1.0, 1.0)) * 180 / kPi : 0;
}

// The faces on each edge.
struct Edges {
  std::unordered_map<std::uint64_t, std::vector<int>> at;
  explicit Edges(const Soup& s) {
    at.reserve(s.t.size() * 2);
    for (int f = 0; f < int(s.t.size()); ++f)
      for (int k = 0; k < 3; ++k) at[edgeKey(s.t[size_t(f)][size_t(k)], s.t[size_t(f)][size_t((k + 1) % 3)])].push_back(f);
  }
  const std::vector<int>& of(int a, int b) const {
    static const std::vector<int> none;
    auto it = at.find(edgeKey(a, b));
    return it == at.end() ? none : it->second;
  }
  int other(int a, int b, int f) const {  // the face across the edge, or -1
    const auto& u = of(a, b);
    if (u.size() != 2) return -1;
    return u[0] == f ? u[1] : u[0];
  }
};

inline std::vector<std::vector<int>> facesAt(const Soup& s) {
  std::vector<std::vector<int>> out(s.v.size());
  for (int f = 0; f < int(s.t.size()); ++f)
    for (int k : s.t[size_t(f)]) out[size_t(k)].push_back(f);
  return out;
}

inline std::vector<Vec3> vertexNormals(const Soup& s) {
  std::vector<Vec3> n(s.v.size());
  for (int f = 0; f < int(s.t.size()); ++f) {
    const Vec3 r = rawNormal(s, f);
    for (int k : s.t[size_t(f)]) n[size_t(k)] += r;
  }
  for (auto& x : n) x = x.normalized();
  return n;
}

struct Sets {
  std::vector<int> up;
  explicit Sets(int n) : up(size_t(n)) { std::iota(up.begin(), up.end(), 0); }
  int find(int a) {
    while (up[size_t(a)] != a) a = up[size_t(a)] = up[size_t(up[size_t(a)])];
    return a;
  }
  void join(int a, int b) { up[size_t(find(a))] = find(b); }
};

}  // namespace ak::reverse

namespace ak::reverse {

// Eigenvalues (smallest first) and unit eigenvectors of a symmetric 3x3 matrix (Jacobi rotations).
struct Eigen3 {
  double value[3];
  Vec3 vector[3];
};
struct Sym3 {
  double m[3][3] = {};
  void add(const Vec3& a, double w = 1) {
    const double v[3] = {a.x, a.y, a.z};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) m[i][j] += w * v[i] * v[j];
  }
  Eigen3 eigen() const {
    double a[3][3], v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) a[i][j] = m[i][j];
    for (int sweep = 0; sweep < 50; ++sweep) {
      const double off = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
      if (off <= 1e-30 || off < 1e-15 * (std::abs(a[0][0]) + std::abs(a[1][1]) + std::abs(a[2][2]))) break;
      for (int p = 0; p < 2; ++p)
        for (int q = p + 1; q < 3; ++q) {
          if (std::abs(a[p][q]) < 1e-300) continue;
          const double theta = (a[q][q] - a[p][p]) / (2 * a[p][q]);
          const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
          const double c = 1 / std::sqrt(t * t + 1), s = t * c;
          for (int k = 0; k < 3; ++k) {
            const double x = a[k][p], y = a[k][q];
            a[k][p] = c * x - s * y, a[k][q] = s * x + c * y;
          }
          for (int k = 0; k < 3; ++k) {
            const double x = a[p][k], y = a[q][k];
            a[p][k] = c * x - s * y, a[q][k] = s * x + c * y;
          }
          for (int k = 0; k < 3; ++k) {
            const double x = v[k][p], y = v[k][q];
            v[k][p] = c * x - s * y, v[k][q] = s * x + c * y;
          }
        }
    }
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int i, int j) { return a[i][i] < a[j][j]; });
    Eigen3 e;
    for (int i = 0; i < 3; ++i) {
      const int k = order[i];
      e.value[i] = a[k][k];
      e.vector[i] = Vec3{v[0][k], v[1][k], v[2][k]}.normalized();
    }
    return e;
  }
};

}  // namespace ak::reverse
