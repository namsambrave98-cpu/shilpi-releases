// What the reverse engineering files share. Internal to akriti_core.
#pragma once
#include <akriti/work.hpp>
#include <akriti/geometry.hpp>
#include <akriti/reverse.hpp>

#include "mesh_tree.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <thread>
#include <vector>

namespace ak::reverse {

constexpr double kPi = 3.14159265358979323846;
using Tri = std::array<int, 3>;
using Soup = meshtree::Tris;  // v: points, t: triangles

inline std::uint64_t edgeKey(int a, int b) {
  if (a > b) std::swap(a, b);
  return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b);
}

// A flat hash from a 64-bit key to an int: much faster to build than a std::unordered_map, which
// allocates for every entry. -1 = not there.
struct FlatMap {
  std::vector<std::uint64_t> key;
  std::vector<int> val;
  unsigned shift = 64;
  explicit FlatMap(std::size_t most) {
    std::size_t cap = 16;
    unsigned bits = 4;
    while (cap < most * 2) cap *= 2, ++bits;
    key.assign(cap, 0), val.assign(cap, -1);
    shift = 64 - bits;
  }
  // The value of `k`; the reference stays good while the map lives.
  int& operator[](std::uint64_t k) {
    std::size_t i = std::size_t((k * 0x9E3779B97F4A7C15ull) >> shift);
    while (val[i] >= 0 && key[i] != k) i = (i + 1) & (val.size() - 1);
    key[i] = k;
    return val[i];
  }
  int get(std::uint64_t k) const {
    std::size_t i = std::size_t((k * 0x9E3779B97F4A7C15ull) >> shift);
    while (val[i] >= 0) {
      if (key[i] == k) return val[i];
      i = (i + 1) & (val.size() - 1);
    }
    return -1;
  }
};

// Triangles with one index for each place. Points closer than `tol` become one.
inline Soup welded(const Mesh& m, double tol = 0) {
  BBox box = mesh::box(m);
  const double reach = std::max({tol, box.diagonal() * 1e-7, 1e-9});
  const double cell = reach * 8;  // a point only looks next door when it lies close to that side
  Soup s;
  FlatMap grid(m.v.size() + 1);  // cell -> its newest point
  std::vector<int> older;        // the point before this one in the same cell
  auto key = [](long long x, long long y, long long z) {
    return std::uint64_t(x * 73856093LL) ^ std::uint64_t(y * 19349663LL) ^ std::uint64_t(z * 83492791LL);
  };
  std::vector<int> at(m.v.size(), -1);
  auto place = [&](int i) {
    if (at[size_t(i)] >= 0) return at[size_t(i)];
    const Vec3 p = m.v[size_t(i)];
    long long lo[3], hi[3], own[3];
    const double c[3] = {p.x, p.y, p.z};
    for (int k = 0; k < 3; ++k) {
      own[k] = (long long)std::floor(c[k] / cell);
      lo[k] = (long long)std::floor((c[k] - reach) / cell);
      hi[k] = (long long)std::floor((c[k] + reach) / cell);
    }
    for (long long a = lo[0]; a <= hi[0]; ++a)
      for (long long b = lo[1]; b <= hi[1]; ++b)
        for (long long d = lo[2]; d <= hi[2]; ++d)
          for (int q = grid.get(key(a, b, d)); q >= 0; q = older[size_t(q)])
            if ((s.v[size_t(q)] - p).length() <= reach) return at[size_t(i)] = q;
    int& newest = grid[key(own[0], own[1], own[2])];
    older.push_back(newest);
    newest = at[size_t(i)] = int(s.v.size());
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
  const double t = std::max(size / 3000, 1e-4), step = std::pow(10, std::floor(std::log10(t)));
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

// The faces on each edge. All lists sit in one array, so building this is a few passes and no
// allocation per edge: the mesh doctor builds it dozens of times.
struct Edges {
  struct Faces {
    const int* p = nullptr;
    std::uint32_t n = 0;
    std::size_t size() const { return n; }
    bool empty() const { return n == 0; }
    int operator[](std::size_t i) const { return p[i]; }
    const int* begin() const { return p; }
    const int* end() const { return p + n; }
  };
  std::vector<std::pair<std::uint64_t, Faces>> at;  // each edge once, in the order first met

  explicit Edges(const Soup& s) : map_(s.t.size() * 3 + 1) {
    build(s, s.t.size(), [](std::size_t i) { return int(i); });
  }
  // Only the edges of the faces listed.
  Edges(const Soup& s, const std::vector<int>& faces) : map_(faces.size() * 3 + 1) {
    build(s, faces.size(), [&](std::size_t i) { return faces[i]; });
  }
  Edges(const Edges&) = delete;
  Edges& operator=(const Edges&) = delete;

  Faces of(int a, int b) const {
    const int i = map_.get(edgeKey(a, b));
    return i < 0 ? Faces{} : at[size_t(i)].second;
  }
  int other(int a, int b, int f) const {  // the face across the edge, or -1
    const Faces u = of(a, b);
    if (u.size() != 2) return -1;
    return u[0] == f ? u[1] : u[0];
  }

 private:
  FlatMap map_;
  std::vector<int> all_;
  template <class F>
  void build(const Soup& s, std::size_t n, F face) {
    std::vector<int> side(n * 3);
    at.reserve(n * 3 / 2 + 8);
    for (std::size_t i = 0; i < n; ++i) {
      const Tri& t = s.t[size_t(face(i))];
      for (int k = 0; k < 3; ++k) {
        const std::uint64_t key = edgeKey(t[size_t(k)], t[size_t((k + 1) % 3)]);
        int& e = map_[key];
        if (e < 0) e = int(at.size()), at.push_back({key, Faces{}});
        ++at[size_t(e)].second.n;
        side[i * 3 + size_t(k)] = e;
      }
    }
    all_.resize(n * 3);
    std::vector<std::uint32_t> next(at.size());
    std::uint32_t from = 0;
    for (std::size_t e = 0; e < at.size(); ++e) next[e] = from, at[e].second.p = all_.data() + from, from += at[e].second.n;
    for (std::size_t i = 0; i < n * 3; ++i) all_[next[size_t(side[i])]++] = face(i / 3);
  }
};

inline std::vector<std::vector<int>> facesAt(const Soup& s) {
  std::vector<std::vector<int>> out(s.v.size());
  for (int f = 0; f < int(s.t.size()); ++f)
    for (int k : s.t[size_t(f)]) out[size_t(k)].push_back(f);
  return out;
}

// Faces that pass through a face they share no point with.
std::vector<char> crossingFaces(const Soup& s);
inline std::vector<Vec3> vertexNormals(const Soup& s) {
  std::vector<Vec3> n(s.v.size());
  for (int f = 0; f < int(s.t.size()); ++f) {
    const Vec3 r = rawNormal(s, f);
    for (int k : s.t[size_t(f)]) n[size_t(k)] += r;
  }
  for (auto& x : n) x = x.normalized();
  return n;
}

// The same, but nothing at points on an edge, where the form is not round.
inline std::vector<Vec3> roundNormals(const Soup& s) {
  std::vector<Vec3> n = vertexNormals(s);
  std::vector<char> edge(n.size(), 0);
  for (int f = 0; f < int(s.t.size()); ++f) {
    const Vec3 r = triNormal(s, f);
    for (int k : s.t[size_t(f)]) edge[size_t(k)] |= r.dot(n[size_t(k)]) < 0.8;
  }
  for (size_t i = 0; i < n.size(); ++i)
    if (edge[i]) n[i] = {};
  return n;
}

// Runs f(from, to) over 0..n on the processor's cores.
template <class F>
void inParallel(std::size_t n, F f) {
  const std::size_t k = n < 500 ? 1 : std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
  if (k == 1) {
    f(std::size_t(0), n);
    return;
  }
  std::vector<std::thread> t;
  for (std::size_t i = 0; i < k; ++i) t.emplace_back([=, &f] { f(n * i / k, n * (i + 1) / k); });
  for (auto& x : t) x.join();
  work::check();  // only after the join: an exception inside one of the threads would end the program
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
