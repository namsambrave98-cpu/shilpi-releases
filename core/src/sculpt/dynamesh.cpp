// DynaMesh: the form is read on a grid and written again as even four-sided faces.
//
// Inside and outside come from counting crossings along grid lines in all three directions, with the
// way each face looks (so overlapping parts become one and a reversed part cuts). The new surface
// has one point in every grid cell the old one passes through (two where two sheets share a cell),
// and one quad across every grid edge with inside at one end only.
#include "internal.hpp"

#include <array>
#include <cmath>
#include <numeric>

namespace ak::sculpt {
namespace {

struct Grid {
  double o[3], h;
  int n[3];  // grid points along each axis
};

// Crossings of the surface with the grid lines that run along one axis.
struct Lines {
  int axis = 0, u = 1, v = 2;
  std::vector<std::uint32_t> start;  // per line, into the two below
  std::vector<float> at;             // where along the axis, in grid steps, sorted
  std::vector<std::int16_t> wind;    // the winding after passing this crossing

  std::size_t line(int iu, int iv, const Grid& g) const { return std::size_t(iv) * std::size_t(g.n[u]) + std::size_t(iu); }
  bool inside(const int p[3], const Grid& g) const {
    const std::size_t l = line(p[u], p[v], g);
    const float c = float(p[axis]);
    const auto from = at.begin() + start[l], to = at.begin() + start[l + 1];
    const auto it = std::lower_bound(from, to, c);
    return it != from && wind[std::size_t(it - at.begin()) - 1] != 0;
  }
};

struct Hit {
  std::uint32_t line;
  float at;
  std::int16_t dir;
};

Lines scan(const TriMesh& m, const std::vector<std::array<double, 3>>& q, const Grid& g, int axis) {
  Lines out;
  out.axis = axis, out.u = (axis + 1) % 3, out.v = (axis + 2) % 3;
  const int U = out.u, V = out.v;
  std::vector<Hit> hits;
  for (auto& f : m.t) {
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
  const std::size_t lines = std::size_t(g.n[U]) * std::size_t(g.n[V]);
  out.start.assign(lines + 1, 0);
  for (auto& h : hits) ++out.start[h.line + 1];
  for (std::size_t i = 0; i < lines; ++i) out.start[i + 1] += out.start[i];
  std::vector<Hit> sorted(hits.size());
  {
    std::vector<std::uint32_t> to(out.start.begin(), out.start.end() - 1);
    for (auto& h : hits) sorted[to[h.line]++] = h;
  }
  hits.clear(), hits.shrink_to_fit();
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

// Which of a cell's twelve edges belong together, for each of the 256 ways its corners can be in.
// Edge a*4 + du + 2*dv runs along axis a at offsets du, dv on the other two. Where a face has its
// inside corners on a diagonal they are kept apart, the same from both cells that share the face.
struct CellTable {
  std::array<std::array<std::int8_t, 12>, 256> group;  // -1: the edge is not cut
  std::array<std::uint8_t, 256> groups;
  static int corner(const int c[3]) { return c[0] + 2 * c[1] + 4 * c[2]; }
  static void ends(int e, int& a, int& b) {
    const int axis = e / 4, u = (axis + 1) % 3, v = (axis + 2) % 3;
    int c[3];
    c[axis] = 0, c[u] = e & 1, c[v] = (e >> 1) & 1;
    a = corner(c);
    c[axis] = 1;
    b = corner(c);
  }
  CellTable() {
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
        ends(e, a, b);
        return in(a) != in(b);
      };
      for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side) {
          int on[4], n = 0;
          for (int e = 0; e < 12; ++e) {
            int a, b;
            ends(e, a, b);
            if (((a >> axis) & 1) == side && ((b >> axis) & 1) == side && cut(e)) on[n++] = e;
          }
          if (n == 2) up[root(on[0])] = root(on[1]);
          if (n == 4)
            for (int c = 0; c < 8; ++c) {
              if (((c >> axis) & 1) != side || !in(c)) continue;
              int pair[2], k = 0;
              for (int i = 0; i < 4; ++i) {
                int a, b;
                ends(on[i], a, b);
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
};

// One quad across every cut grid edge. `cells` are sorted cell numbers, `mask` says which of a
// cell's corners are inside, `first` is the number of its first new point.
void facesAcross(const std::vector<std::uint64_t>& cells, const std::vector<std::uint8_t>& mask, const std::vector<std::uint32_t>& first,
                 const CellTable& table, std::uint64_t cx, std::uint64_t cy, TriMesh& out) {
  auto key = [&](int i, int j, int k) { return std::uint64_t(i) + cx * (std::uint64_t(j) + cy * std::uint64_t(k)); };
  // One quad across every cut grid edge.
  auto cellAt = [&](int i, int j, int k) -> std::ptrdiff_t {
    const std::uint64_t want = key(i, j, k);
    const auto it = std::lower_bound(cells.begin(), cells.end(), want);
    return it != cells.end() && *it == want ? it - cells.begin() : -1;
  };
  for (std::size_t c = 0; c < cells.size(); ++c) {
    const int base[3] = {int(cells[c] % cx), int((cells[c] / cx) % cy), int(cells[c] / (cx * cy))};
    for (int axis = 0; axis < 3; ++axis) {
      const bool a = mask[c] & 1, bb = (mask[c] >> (1 << axis)) & 1;
      if (a == bb) continue;
      const int u = (axis + 1) % 3, v = (axis + 2) % 3;
      const int du[4] = {0, 1, 1, 0}, dv[4] = {0, 0, 1, 1};
      int quad[4];
      bool whole = true;
      for (int k = 0; k < 4 && whole; ++k) {
        int at[3] = {base[0], base[1], base[2]};
        at[u] -= du[k], at[v] -= dv[k];
        if (at[u] < 0 || at[v] < 0) {
          whole = false;
          break;
        }
        const std::ptrdiff_t other = k == 0 ? std::ptrdiff_t(c) : cellAt(at[0], at[1], at[2]);
        const int grp = other < 0 ? -1 : table.group[mask[std::size_t(other)]][std::size_t(axis * 4 + du[k] + 2 * dv[k])];
        if (grp < 0) whole = false;
        else quad[k] = int(first[std::size_t(other)]) + grp;
      }
      if (!whole) continue;
      if (!a) std::swap(quad[1], quad[3]);  // outwards runs from the inside end to the outside end
      const int f = int(out.t.size());
      if ((out.v[std::size_t(quad[0])] - out.v[std::size_t(quad[2])]).length2() <= (out.v[std::size_t(quad[1])] - out.v[std::size_t(quad[3])]).length2()) {
        out.t.push_back({quad[0], quad[1], quad[2]}), out.t.push_back({quad[0], quad[2], quad[3]});
      } else {
        out.t.push_back({quad[1], quad[2], quad[3]}), out.t.push_back({quad[1], quad[3], quad[0]});
      }
      out.mate.push_back(f + 1), out.mate.push_back(f);
    }
  }
}

}  // namespace

TriMesh dynamesh(const TriMesh& source, const DynaMeshOptions& opt, const Progress& progress) {
  auto step = [&](float f) { return !progress || progress(f); };
  TriMesh m = source;
  m.mate.clear();
  cleanUp(m);
  closeHoles(m);
  if (m.t.empty()) return source;
  if (!step(0.1f)) return source;

  const Box3 b = bounds(m);
  const V3 size = b.size();
  const int res = std::clamp(opt.resolution, 16, 1024);
  Grid g;
  g.h = std::max({double(size.x), double(size.y), double(size.z), 1e-9}) / res;
  // Set off by an odd amount, so that flat faces don't lie exactly on grid planes.
  const double off[3] = {2.3178, 2.6291, 2.4513};
  for (int a = 0; a < 3; ++a) {
    g.o[a] = double(b.lo[a]) - off[a] * g.h;
    g.n[a] = int(std::ceil(double(size[a]) / g.h)) + 7;
  }
  std::vector<std::array<double, 3>> q(m.v.size());
  for (std::size_t i = 0; i < m.v.size(); ++i)
    for (int a = 0; a < 3; ++a) q[i][std::size_t(a)] = (double(m.v[i][a]) - g.o[a]) / g.h;

  std::array<Lines, 3> lines;
  for (int a = 0; a < 3; ++a) {
    lines[std::size_t(a)] = scan(m, q, g, a);
    if (!step(0.15f + 0.1f * float(a))) return source;
  }

  // The cells round every crossing.
  const std::uint64_t cx = std::uint64_t(g.n[0]), cy = std::uint64_t(g.n[1]);
  auto key = [&](int i, int j, int k) { return std::uint64_t(i) + cx * (std::uint64_t(j) + cy * std::uint64_t(k)); };
  std::vector<std::uint64_t> cells;
  {
    std::vector<std::uint64_t> bits((cx * cy * std::uint64_t(g.n[2]) + 63) / 64, 0);
    for (auto& L : lines)
      for (int iv = 0; iv < g.n[L.v]; ++iv)
        for (int iu = 0; iu < g.n[L.u]; ++iu) {
          const std::size_t l = L.line(iu, iv, g);
          for (std::uint32_t i = L.start[l]; i < L.start[l + 1]; ++i) {
            int c[3];
            c[L.axis] = std::clamp(int(std::floor(L.at[i])), 0, g.n[L.axis] - 2);
            for (int du = 0; du < 2; ++du)
              for (int dv = 0; dv < 2; ++dv) {
                c[L.u] = iu - du, c[L.v] = iv - dv;
                if (c[L.u] < 0 || c[L.v] < 0 || c[L.u] > g.n[L.u] - 2 || c[L.v] > g.n[L.v] - 2) continue;
                const std::uint64_t k = key(c[0], c[1], c[2]);
                bits[k / 64] |= 1ull << (k % 64);
              }
          }
        }
    for (std::size_t w = 0; w < bits.size(); ++w)
      for (std::uint64_t x = bits[w]; x; x &= x - 1) {
#if defined(__GNUC__)
        const int bit = __builtin_ctzll(x);
#else
        int bit = 0;
        while (!((x >> bit) & 1)) ++bit;
#endif
        cells.push_back(std::uint64_t(w) * 64 + std::uint64_t(bit));
      }
  }
  if (!step(0.5f)) return source;

  // In or out at each corner: two of the three directions decide.
  auto inside = [&](int i, int j, int k) {
    const int p[3] = {i, j, k};
    const bool x = lines[0].inside(p, g), y = lines[1].inside(p, g);
    return x == y ? x : lines[2].inside(p, g);
  };
  std::vector<std::uint8_t> mask(cells.size());
  parallelFor(cells.size(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c) {
      const int i = int(cells[c] % cx), j = int((cells[c] / cx) % cy), k = int(cells[c] / (cx * cy));
      int bits = 0;
      for (int n = 0; n < 8; ++n) bits |= int(inside(i + (n & 1), j + ((n >> 1) & 1), k + ((n >> 2) & 1))) << n;
      mask[c] = std::uint8_t(bits);
    }
  });

  static const CellTable table;
  std::vector<std::uint32_t> first(cells.size() + 1, 0);
  for (std::size_t c = 0; c < cells.size(); ++c) first[c + 1] = first[c] + table.groups[mask[c]];
  TriMesh out;
  out.v.resize(first.back());
  parallelFor(cells.size(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c) {
      if (!table.groups[mask[c]]) continue;
      const int base[3] = {int(cells[c] % cx), int((cells[c] / cx) % cy), int(cells[c] / (cx * cy))};
      double sum[4][3] = {};
      int n[4] = {};
      for (int e = 0; e < 12; ++e) {
        const int grp = table.group[mask[c]][std::size_t(e)];
        if (grp < 0) continue;
        const int axis = e / 4;
        const Lines& L = lines[std::size_t(axis)];
        double p[3] = {double(base[0]), double(base[1]), double(base[2])};
        p[L.u] += e & 1, p[L.v] += (e >> 1) & 1;
        const std::size_t l = L.line(int(p[L.u]), int(p[L.v]), g);
        const float lo = float(base[axis]), hi = lo + 1;
        auto it = std::lower_bound(L.at.begin() + L.start[l], L.at.begin() + L.start[l + 1], lo);
        double at = 0;
        int k = 0;
        for (; it != L.at.begin() + L.start[l + 1] && *it <= hi; ++it) at += *it, ++k;
        p[axis] = k ? at / k : base[axis] + 0.5;
        for (int a = 0; a < 3; ++a) sum[grp][a] += p[a];
        ++n[grp];
      }
      for (int grp = 0; grp < table.groups[mask[c]]; ++grp) {
        V3& v = out.v[first[c] + std::uint32_t(grp)];
        for (int a = 0; a < 3; ++a) v[a] = float(g.o[a] + g.h * sum[grp][a] / std::max(n[grp], 1));
      }
    }
  });
  if (!step(0.65f)) return source;

  facesAcross(cells, mask, first, table, cx, cy, out);
  if (!step(0.75f)) return source;
  cells.clear(), mask.clear(), first.clear();
  for (auto& L : lines) L = Lines{};

  // Back onto the old surface, and evened out.
  const Surface old(m);
  const float reach = float(4 * g.h * g.h);
  auto project = [&] {
    if (!opt.project) return;
    parallelFor(out.v.size(), 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        const auto near = old.nearest(out.v[i], reach);
        if (near.tri >= 0) out.v[i] = near.point;
      }
    });
  };
  project();
  if (!step(0.9f)) return source;
  for (int r = 0; r < opt.relax; ++r) {
    const auto n = vertexNormals(out);
    std::vector<V3> sum(out.v.size());
    std::vector<int> count(out.v.size(), 0);
    for (auto& f : out.t)
      for (int k = 0; k < 3; ++k) {
        sum[std::size_t(f[k])] += out.v[std::size_t(f[(k + 1) % 3])] + out.v[std::size_t(f[(k + 2) % 3])];
        count[std::size_t(f[k])] += 2;
      }
    for (std::size_t i = 0; i < out.v.size(); ++i) {
      if (!count[i]) continue;
      V3 d = sum[i] / float(count[i]) - out.v[i];
      d -= n[i] * d.dot(n[i]);  // along the surface only
      out.v[i] += d * 0.6f;
    }
    project();
  }
  if (!source.mask.empty()) {
    const Surface held(source);
    out.mask.resize(out.v.size(), 0);
    parallelFor(out.v.size(), 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        const auto near = held.nearest(out.v[i]);
        if (near.tri < 0) continue;
        const Tri& f = source.t[std::size_t(near.tri)];
        out.mask[i] = near.u * source.maskAt(std::size_t(f[0])) + near.v * source.maskAt(std::size_t(f[1])) + near.w * source.maskAt(std::size_t(f[2]));
      }
    });
  }
  removeDegenerate(out);
  removeSmallParts(out, 64);  // crumbs broken off spikes thinner than the grid (the largest part always stays)
  step(1);
  return out;
}

TriMesh offsetSurface(const TriMesh& source, float distance, int resolution, const Progress& progress) {
  auto step = [&](float f) { return !progress || progress(f); };
  TriMesh m = source;
  m.mate.clear(), m.mask.clear();
  cleanUp(m);
  closeHoles(m);
  orient(m);
  if (m.t.empty()) return {};
  const Box3 b = bounds(m);
  const float grow = std::max(distance, 0.0f);
  const V3 size = b.size() + V3{grow, grow, grow} * 2.0f;
  const int res = std::clamp(resolution, 16, 1024);
  Grid g;
  g.h = std::max({double(size.x), double(size.y), double(size.z), 1e-9}) / res;
  const double off[3] = {3.3178, 3.6291, 3.4513};
  for (int a = 0; a < 3; ++a) {
    g.o[a] = double(b.lo[a]) - grow - off[a] * g.h;
    g.n[a] = int(std::ceil(double(size[a]) / g.h)) + 9;
  }
  std::vector<std::array<double, 3>> q(m.v.size());
  for (std::size_t i = 0; i < m.v.size(); ++i)
    for (int a = 0; a < 3; ++a) q[i][std::size_t(a)] = (double(m.v[i][a]) - g.o[a]) / g.h;
  std::array<Lines, 3> lines;
  for (int a = 0; a < 3; ++a) lines[std::size_t(a)] = scan(m, q, g, a);
  if (!step(0.25f)) return {};
  auto inside = [&](int i, int j, int k) {
    const int p[3] = {i, j, k};
    const bool x = lines[0].inside(p, g), y = lines[1].inside(p, g);
    return x == y ? x : lines[2].inside(p, g);
  };
  const Surface surface(m);
  auto at = [&](int i, int j, int k) { return V3{float(g.o[0] + g.h * i), float(g.o[1] + g.h * j), float(g.o[2] + g.h * k)}; };
  // Distance to the surface (negative inside) less the wanted one: below zero is inside the new form.
  auto value = [&](int i, int j, int k, float reach) {
    const auto near = surface.nearest(at(i, j, k), reach * reach);
    const float d = near.tri < 0 ? reach : std::sqrt(near.dist2);
    return (inside(i, j, k) ? -d : d) - distance;
  };
  // The grid in blocks: a block whose middle is far from the new surface holds none of it.
  constexpr int B = 8;
  const int nb[3] = {(g.n[0] - 1 + B - 1) / B, (g.n[1] - 1 + B - 1) / B, (g.n[2] - 1 + B - 1) / B};
  const float radius = float(g.h) * float(B) * 0.87f;
  const float reach = std::abs(distance) + radius * 3;
  const std::uint64_t cx = std::uint64_t(g.n[0]), cy = std::uint64_t(g.n[1]);
  struct Found {
    std::uint64_t cell;
    std::uint8_t mask;
    float f[8];
  };
  std::vector<std::vector<Found>> found(std::size_t(nb[0]) * std::size_t(nb[1]) * std::size_t(nb[2]));
  parallelFor(found.size(), 1, [&](std::size_t from, std::size_t to) {
    std::vector<float> f((B + 1) * (B + 1) * (B + 1));
    for (std::size_t n = from; n < to; ++n) {
      const int bi = int(n % std::size_t(nb[0])), bj = int((n / std::size_t(nb[0])) % std::size_t(nb[1])), bk = int(n / std::size_t(nb[0]) / std::size_t(nb[1]));
      const int i0 = bi * B, j0 = bj * B, k0 = bk * B;
      const int mi = std::min(i0 + B / 2, g.n[0] - 1), mj = std::min(j0 + B / 2, g.n[1] - 1), mk = std::min(k0 + B / 2, g.n[2] - 1);
      if (std::abs(value(mi, mj, mk, reach)) > radius + float(g.h)) continue;
      const int ni = std::min(B, g.n[0] - 1 - i0), nj = std::min(B, g.n[1] - 1 - j0), nk = std::min(B, g.n[2] - 1 - k0);
      for (int k = 0; k <= nk; ++k)
        for (int j = 0; j <= nj; ++j)
          for (int i = 0; i <= ni; ++i) f[std::size_t((k * (B + 1) + j) * (B + 1) + i)] = value(i0 + i, j0 + j, k0 + k, reach);
      for (int k = 0; k < nk; ++k)
        for (int j = 0; j < nj; ++j)
          for (int i = 0; i < ni; ++i) {
            Found c{std::uint64_t(i0 + i) + cx * (std::uint64_t(j0 + j) + cy * std::uint64_t(k0 + k)), 0, {}};
            for (int corner = 0; corner < 8; ++corner) {
              c.f[corner] = f[std::size_t(((k + ((corner >> 2) & 1)) * (B + 1) + j + ((corner >> 1) & 1)) * (B + 1) + i + (corner & 1))];
              c.mask |= std::uint8_t(int(c.f[corner] < 0) << corner);
            }
            if (c.mask != 0 && c.mask != 255) found[n].push_back(c);
          }
    }
  });
  if (!step(0.8f)) return {};
  std::vector<Found> all;
  for (auto& v : found) {
    all.insert(all.end(), v.begin(), v.end());
    v = {};
  }
  std::sort(all.begin(), all.end(), [](const Found& x, const Found& y) { return x.cell < y.cell; });
  static const CellTable table;
  std::vector<std::uint64_t> cells(all.size());
  std::vector<std::uint8_t> mask(all.size());
  std::vector<std::uint32_t> first(all.size() + 1, 0);
  for (std::size_t c = 0; c < all.size(); ++c) cells[c] = all[c].cell, mask[c] = all[c].mask, first[c + 1] = first[c] + table.groups[all[c].mask];
  TriMesh out;
  out.v.resize(first.back());
  for (std::size_t c = 0; c < all.size(); ++c) {
    const int base[3] = {int(cells[c] % cx), int((cells[c] / cx) % cy), int(cells[c] / (cx * cy))};
    V3 sum[4];
    int n[4] = {};
    for (int e = 0; e < 12; ++e) {
      const int grp = table.group[mask[c]][std::size_t(e)];
      if (grp < 0) continue;
      int a, z;
      CellTable::ends(e, a, z);
      const float fa = all[c].f[a], fz = all[c].f[z], t = fa / (fa - fz);
      const V3 pa = at(base[0] + (a & 1), base[1] + ((a >> 1) & 1), base[2] + ((a >> 2) & 1));
      const V3 pz = at(base[0] + (z & 1), base[1] + ((z >> 1) & 1), base[2] + ((z >> 2) & 1));
      sum[grp] += pa + (pz - pa) * t;
      ++n[grp];
    }
    for (int grp = 0; grp < table.groups[mask[c]]; ++grp) out.v[first[c] + std::uint32_t(grp)] = sum[grp] / float(std::max(n[grp], 1));
  }
  facesAcross(cells, mask, first, table, cx, cy, out);
  removeDegenerate(out);
  removeSmallParts(out, 64);
  step(1);
  return out;
}

}  // namespace ak::sculpt
