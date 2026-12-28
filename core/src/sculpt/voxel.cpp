#include "voxel.hpp"

#include <cmath>
#include <numeric>

namespace ak::sculpt {

Grid::Grid(const Box3& b, int resolution, int room) {
  const V3 size = b.size();
  h = std::max({double(size.x), double(size.y), double(size.z), 1e-9}) / resolution;
  // Set off by an odd amount, so that flat faces don't lie exactly on grid planes.
  const double off[3] = {0.3178, 0.6291, 0.4513};
  for (int a = 0; a < 3; ++a) {
    o[a] = double(b.lo[a]) - (off[a] + room) * h;
    n[a] = int(std::ceil(double(size[a]) / h)) + 2 * room + 3;
  }
}

std::vector<std::array<double, 3>> Grid::steps(const std::vector<V3>& v) const {
  std::vector<std::array<double, 3>> q(v.size());
  parallelFor(v.size(), 20000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i)
      for (int a = 0; a < 3; ++a) q[i][std::size_t(a)] = (double(v[i][a]) - o[a]) / h;
  });
  return q;
}

namespace {
struct Hit {
  std::uint32_t line;
  float at;
  std::int16_t dir;
};
}  // namespace

GridLines scan(const TriMesh& m, const std::vector<std::array<double, 3>>& q, const Grid& g, int axis) {
  GridLines out;
  out.axis = axis, out.u = (axis + 1) % 3, out.v = (axis + 2) % 3;
  const int U = out.u, V = out.v;
  constexpr std::size_t kPart = 32768;
  std::vector<std::vector<Hit>> part(m.t.size() / kPart + 1);
  parallelFor(part.size(), 1, [&](std::size_t from, std::size_t to) {
  for (std::size_t n = from; n < to; ++n)
  for (std::size_t face = n * kPart; face < std::min((n + 1) * kPart, m.t.size()); ++face) {
    const Tri& f = m.t[face];
    auto& hits = part[n];
    const std::array<double, 3>* p[3] = {&q[std::size_t(f[0])], &q[std::size_t(f[1])], &q[std::size_t(f[2])]};
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (auto* c : p) {
      lo[0] = std::min(lo[0], (*c)[std::size_t(U)]), hi[0] = std::max(hi[0], (*c)[std::size_t(U)]);
      lo[1] = std::min(lo[1], (*c)[std::size_t(V)]), hi[1] = std::max(hi[1], (*c)[std::size_t(V)]);
    }
    const int u0 = std::max(0, int(std::ceil(lo[0]))), u1 = std::min(g.n[U] - 1, int(std::floor(hi[0])));
    const int v0 = std::max(0, int(std::ceil(lo[1]))), v1 = std::min(g.n[V] - 1, int(std::floor(hi[1])));
    if (u0 > u1 || v0 > v1) continue;
    for (int iv = v0; iv <= v1; ++iv)
      for (int iu = u0; iu <= u1; ++iu) {
        double e[3];
        int side[3];
        for (int k = 0; k < 3; ++k) {
          // Each edge is measured from its lower point, so that the two faces on it agree exactly.
          int a = (k + 1) % 3, b = (k + 2) % 3;
          const bool swapped = f[a] > f[b];
          if (swapped) std::swap(a, b);
          const double ax = (*p[a])[std::size_t(U)], ay = (*p[a])[std::size_t(V)];
          const double bx = (*p[b])[std::size_t(U)], by = (*p[b])[std::size_t(V)];
          double s = (bx - ax) * (iv - ay) - (by - ay) * (iu - ax);
          // A line through the edge itself counts as a little to one side.
          int sg = s > 0 ? 1 : s < 0 ? -1 : (by != ay ? (by < ay ? 1 : -1) : (bx > ax ? 1 : -1));
          if (swapped) s = -s, sg = -sg;
          e[k] = s, side[k] = sg;
        }
        if (side[0] != side[1] || side[1] != side[2]) continue;
        const double sum = e[0] + e[1] + e[2];
        if (sum == 0) continue;
        const double at = (e[0] * (*p[0])[std::size_t(axis)] + e[1] * (*p[1])[std::size_t(axis)] + e[2] * (*p[2])[std::size_t(axis)]) / sum;
        hits.push_back({std::uint32_t(out.line(iu, iv, g)), float(at), std::int16_t(side[0] > 0 ? -1 : 1)});
      }
  }
  });
  const std::size_t lines = std::size_t(g.n[U]) * std::size_t(g.n[V]);
  out.start.assign(lines + 1, 0);
  for (auto& hits : part)
    for (auto& h : hits) ++out.start[h.line + 1];
  for (std::size_t i = 0; i < lines; ++i) out.start[i + 1] += out.start[i];
  std::vector<Hit> sorted(out.start.back());
  {
    std::vector<std::uint32_t> to(out.start.begin(), out.start.end() - 1);
    for (auto& hits : part) {
      for (auto& h : hits) sorted[to[h.line]++] = h;
      hits = {};
    }
  }
  out.at.resize(sorted.size()), out.wind.resize(sorted.size());
  parallelFor(lines, 4096, [&](std::size_t a, std::size_t b) {
    for (std::size_t l = a; l < b; ++l) {
      std::sort(sorted.begin() + out.start[l], sorted.begin() + out.start[l + 1], [](const Hit& x, const Hit& y) { return x.at < y.at; });
      int w = 0;
      for (std::uint32_t i = out.start[l]; i < out.start[l + 1]; ++i) {
        w += sorted[i].dir;
        out.at[i] = sorted[i].at, out.wind[i] = std::int16_t(w);
      }
    }
  });
  return out;
}

void cellEdgeEnds(int e, int& a, int& b) {
  const int axis = e / 4, u = (axis + 1) % 3, v = (axis + 2) % 3;
  int c[3];
  c[axis] = 0, c[u] = e & 1, c[v] = (e >> 1) & 1;
  a = cellCorner(c);
  c[axis] = 1;
  b = cellCorner(c);
}

const CellTable& CellTable::get() {
  static const CellTable table;
  return table;
}

CellTable::CellTable() {
  for (int mask = 0; mask < 256; ++mask) {
    int up[12];
    std::iota(up, up + 12, 0);
    auto root = [&](int x) {
      while (up[x] != x) x = up[x] = up[up[x]];
      return x;
    };
    auto in = [&](int c) { return (mask >> c) & 1; };
    auto cut = [&](int e) {
      int a, b;
      cellEdgeEnds(e, a, b);
      return in(a) != in(b);
    };
    for (int axis = 0; axis < 3; ++axis)
      for (int side = 0; side < 2; ++side) {
        int on[4], n = 0;
        for (int e = 0; e < 12; ++e) {
          int a, b;
          cellEdgeEnds(e, a, b);
          if (((a >> axis) & 1) == side && ((b >> axis) & 1) == side && cut(e)) on[n++] = e;
        }
        if (n == 2) up[root(on[0])] = root(on[1]);
        if (n == 4)
          for (int c = 0; c < 8; ++c) {
            if (((c >> axis) & 1) != side || !in(c)) continue;
            int pair[2], k = 0;
            for (int i = 0; i < 4; ++i) {
              int a, b;
              cellEdgeEnds(on[i], a, b);
              if ((a == c || b == c) && k < 2) pair[k++] = on[i];
            }
            if (k == 2) up[root(pair[0])] = root(pair[1]);
          }
      }
    int name[12];
    std::fill(name, name + 12, -1);
    int count = 0;
    for (int e = 0; e < 12; ++e) {
      if (!cut(e)) {
        group[std::size_t(mask)][std::size_t(e)] = -1;
        continue;
      }
      const int r = root(e);
      if (name[r] < 0) name[r] = count++;
      group[std::size_t(mask)][std::size_t(e)] = std::int8_t(name[r]);
    }
    groups[std::size_t(mask)] = std::uint8_t(count);
  }
}

Cells::Cells(const Grid& g) {
  for (int a = 0; a < 3; ++a) n_[a] = g.n[a] / B + 1;
  top_.assign(std::size_t(n_[0]) * std::size_t(n_[1]) * std::size_t(n_[2]), -1);
}

void Cells::number() {
  std::size_t n = 0;
  for (Block& b : blocks_)
    for (std::size_t w = 0; w < 64; ++w) b.first[w] = int(n), n += std::size_t(std::popcount(b.bits[w]));
  pos_.resize(n);
  parallelFor(blocks_.size(), 16, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const Block& b = blocks_[i];
      for (std::size_t w = 0; w < 64; ++w) {
        std::size_t at = std::size_t(b.first[w]);
        for (std::uint64_t x = b.bits[w]; x; x &= x - 1) {
          const int bit = int(w) * 64 + std::countr_zero(x);
          pos_[at++] = std::uint64_t(b.at[0] * B + (bit & 15)) | std::uint64_t(b.at[1] * B + ((bit >> 4) & 15)) << 16 | std::uint64_t(b.at[2] * B + (bit >> 8)) << 32;
        }
      }
    }
  });
}

}  // namespace ak::sculpt
