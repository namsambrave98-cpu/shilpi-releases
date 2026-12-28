// Shared by the sculpt sources only.
#pragma once

#include <akriti/sculpt/trimesh.hpp>

#include <algorithm>
#include <cstring>

namespace ak::sculpt {

// Which triangles meet at each point, packed: tri[start[v]] .. tri[start[v + 1] - 1].
struct Adjacency {
  std::vector<int> start, tri;
  Adjacency() = default;
  explicit Adjacency(const TriMesh& m) { build(m.v.size(), m.t); }
  void build(std::size_t points, const std::vector<Tri>& t) {
    start.assign(points + 1, 0);
    for (auto& f : t)
      for (int k = 0; k < 3; ++k) ++start[std::size_t(f[k]) + 1];
    for (std::size_t i = 0; i < points; ++i) start[i + 1] += start[i];
    tri.resize(t.size() * 3);
    std::vector<int> at(start.begin(), start.end() - 1);
    for (std::size_t i = 0; i < t.size(); ++i)
      for (int k = 0; k < 3; ++k) tri[std::size_t(at[std::size_t(t[i][k])]++)] = int(i);
  }
  const int* begin(int v) const { return tri.data() + start[std::size_t(v)]; }
  const int* end(int v) const { return tri.data() + start[std::size_t(v) + 1]; }
};

// Does triangle f go from a to b?
inline bool runs(const Tri& f, int a, int b) {
  return (f[0] == a && f[1] == b) || (f[1] == a && f[2] == b) || (f[2] == a && f[0] == b);
}
inline bool holds(const Tri& f, int a) { return f[0] == a || f[1] == a || f[2] == a; }
inline int third(const Tri& f, int a, int b) { return f[0] != a && f[0] != b ? f[0] : f[1] != a && f[1] != b ? f[1] : f[2]; }

// A hash table from a 64-bit key to an int, for millions of entries.
class IntMap {
 public:
  explicit IntMap(std::size_t expect = 16) { rehash(expect * 2 + 16); }
  int* find(std::uint64_t k) {
    for (std::size_t i = slot(k);; i = (i + 1) & mask_) {
      if (val_[i] == kEmpty) return nullptr;
      if (key_[i] == k) return &val_[i];
    }
  }
  // The value for k, put there as `v` when new.
  int& at(std::uint64_t k, int v) {
    if ((n_ + 1) * 2 > key_.size()) rehash(key_.size() * 2);
    for (std::size_t i = slot(k);; i = (i + 1) & mask_) {
      if (val_[i] == kEmpty) {
        key_[i] = k, val_[i] = v, ++n_;
        return val_[i];
      }
      if (key_[i] == k) return val_[i];
    }
  }
  std::size_t size() const { return n_; }

 private:
  static constexpr int kEmpty = INT32_MIN;
  std::size_t slot(std::uint64_t k) const {
    k ^= k >> 33, k *= 0xff51afd7ed558ccdull, k ^= k >> 33;
    return std::size_t(k) & mask_;
  }
  void rehash(std::size_t want) {
    std::size_t cap = 16;
    while (cap < want) cap *= 2;
    auto k = std::move(key_);
    auto v = std::move(val_);
    key_.assign(cap, 0), val_.assign(cap, kEmpty), mask_ = cap - 1, n_ = 0;
    for (std::size_t i = 0; i < v.size(); ++i)
      if (v[i] != kEmpty) at(k[i], v[i]);
  }
  std::vector<std::uint64_t> key_;
  std::vector<int> val_;
  std::size_t mask_ = 0, n_ = 0;
};

inline std::uint64_t edgeKey(int a, int b) {
  if (a > b) std::swap(a, b);
  return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b);
}

// Closes the given rims (as boundaryLoops gives them) with patches that settle like a soap film.
std::size_t fillLoops(TriMesh& m, const std::vector<std::vector<int>>& loops);

// On flat ground, sides are turned until the faces are as far from splinters as they can be (Delaunay).
// Only faces from `first` on are touched, and nothing moves. Returns how many sides were turned.
std::size_t turnFlat(TriMesh& m, std::size_t first = 0);

// Keeps the faces marked, and the points they use.
void keepTriangles(TriMesh& m, const std::vector<char>& keep);

// The nearest point to p on triangle abc, with its weights.
V3 nearestOnTriangle(const V3& p, const V3& a, const V3& b, const V3& c, float& u, float& v, float& w);

}  // namespace ak::sculpt
