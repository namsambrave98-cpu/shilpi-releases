// DynaMesh: the form is read on a grid and written again as even four-sided faces.
//
// Closed parts: inside and outside come from counting crossings along grid lines in all three
// directions, with the way each face looks, so overlapping parts become one and a reversed part cuts.
// Open parts: every grid edge the surface passes once gets a face, so they stay open.
//
// The new surface has one point in every grid cell the old one passes through (more where several
// sheets share a cell), and one quad across every cut grid edge. Points in cells that a kept line
// runs through (lines.hpp) are put on that line, which keeps sharp edges, creases, group borders and
// rims where they are. The other points are then moved so that the new faces, not only their corners,
// lie on the old surface.
#include "lines.hpp"
#include "topo.hpp"
#include "voxel.hpp"

#include <cmath>
#include <memory>
#include <stdexcept>

namespace ak::sculpt {
namespace {

enum Kind : std::uint8_t { Free, OnLine, Corner };

struct Draft {                       // the new mesh while it is being made
  std::vector<V3> v;
  std::vector<Quad> q;
  std::vector<Kind> kind;
  std::vector<int> chain;            // of the line a point is on
};

// ---- the two ways to read a surface on the grid

Draft readClosed(const TriMesh& m, const Grid& g) {
  const auto q = g.steps(m.v);
  std::array<GridLines, 3> lines;
  for (int a = 0; a < 3; ++a) lines[std::size_t(a)] = scan(m, q, g, a);
  Cells cells(g);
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
              cells.mark(c[0], c[1], c[2]);
            }
        }
      }
  cells.number();
  // In or out at each corner: two of the three directions decide.
  auto inside = [&](int i, int j, int k) {
    const int p[3] = {i, j, k};
    const bool x = lines[0].inside(p, g), y = lines[1].inside(p, g);
    return x == y ? x : lines[2].inside(p, g);
  };
  std::vector<std::uint8_t> mask(cells.count());
  parallelFor(cells.count(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c) {
      int at[3];
      cells.where(c, at);
      int bits = 0;
      for (int n = 0; n < 8; ++n) bits |= int(inside(at[0] + (n & 1), at[1] + ((n >> 1) & 1), at[2] + ((n >> 2) & 1))) << n;
      mask[c] = std::uint8_t(bits);
    }
  });
  const CellTable& table = CellTable::get();
  std::vector<int> first(cells.count() + 1, 0);
  for (std::size_t c = 0; c < cells.count(); ++c) first[c + 1] = first[c] + table.groups[mask[c]];
  Draft d;
  d.v.resize(std::size_t(first.back()));
  parallelFor(cells.count(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c) {
      if (!table.groups[mask[c]]) continue;
      int base[3];
      cells.where(c, base);
      double sum[4][3] = {};
      int n[4] = {};
      for (int e = 0; e < 12; ++e) {
        const int grp = table.group[mask[c]][std::size_t(e)];
        if (grp < 0) continue;
        const int axis = e / 4;
        const GridLines& L = lines[std::size_t(axis)];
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
        const double k = 1.0 / std::max(n[grp], 1);
        d.v[std::size_t(first[c] + grp)] = g.at(sum[grp][0] * k, sum[grp][1] * k, sum[grp][2] * k);
      }
    }
  });
  d.q = facesAcross(
      cells, [&](std::size_t c, int axis) { return int(mask[c] & 1) - int((mask[c] >> (1 << axis)) & 1); },
      [&](std::size_t c, int e) {
        const int grp = table.group[mask[c]][std::size_t(e)];
        return grp < 0 ? -1 : first[c] + grp;
      });
  return d;
}

Draft readOpen(const TriMesh& m, const Grid& g) {
  const auto q = g.steps(m.v);
  std::array<GridLines, 3> lines;
  for (int a = 0; a < 3; ++a) lines[std::size_t(a)] = scan(m, q, g, a);
  // Every grid edge the surface passes once more one way than the other.
  auto passes = [&](const GridLines& L, std::size_t l, std::uint32_t& i, int& step, int& way, float& at) {
    const std::uint32_t end = L.start[l + 1];
    while (i < end) {
      step = int(std::floor(L.at[i]));
      way = 0;
      at = 0;
      int n = 0;
      for (; i < end && int(std::floor(L.at[i])) == step; ++i) {
        way += L.wind[i] - (i == L.start[l] ? 0 : L.wind[i - 1]);
        at += L.at[i], ++n;
      }
      at /= float(n);
      if (way && step >= 0 && step < g.n[L.axis] - 1) return true;
    }
    return false;
  };
  Cells cells(g);
  auto everyPass = [&](auto&& f) {
    for (auto& L : lines)
      for (int iv = 0; iv < g.n[L.v]; ++iv)
        for (int iu = 0; iu < g.n[L.u]; ++iu) {
          const std::size_t l = L.line(iu, iv, g);
          std::uint32_t i = L.start[l];
          int c[3], way;
          float at;
          while (passes(L, l, i, c[L.axis], way, at))
            for (int du = 0; du < 2; ++du)
              for (int dv = 0; dv < 2; ++dv) {
                c[L.u] = iu - du, c[L.v] = iv - dv;
                if (c[L.u] < 0 || c[L.v] < 0) continue;
                f(c, L.axis * 4 + du + 2 * dv, way, at);
              }
        }
  };
  everyPass([&](const int c[3], int, int, float) { cells.mark(c[0], c[1], c[2]); });
  cells.number();
  struct Cut {
    std::array<std::int8_t, 12> way{}, group{};
    std::array<float, 12> at{};
  };
  std::vector<Cut> cut(cells.count());
  // 1: the surface looks up the axis there, as when leaving a closed form.
  everyPass([&](const int c[3], int e, int way, float at) {
    Cut& x = cut[std::size_t(cells.find(c[0], c[1], c[2]))];
    x.way[std::size_t(e)] = way > 0 ? -1 : 1, x.at[std::size_t(e)] = at;
  });
  std::vector<int> first(cells.count() + 1, 0);
  for (std::size_t c = 0; c < cells.count(); ++c) {
    Cut& x = cut[c];
    int up[12];
    for (int e = 0; e < 12; ++e) up[e] = e;
    auto root = [&](int e) {
      while (up[e] != e) e = up[e] = up[up[e]];
      return e;
    };
    // On each side of the cell, two cuts round a corner that is inside both, or outside both, meet.
    for (int axis = 0; axis < 3; ++axis)
      for (int side = 0; side < 2; ++side) {
        int on[4], n = 0;
        for (int e = 0; e < 12; ++e) {
          int a, b;
          cellEdgeEnds(e, a, b);
          if (((a >> axis) & 1) == side && ((b >> axis) & 1) == side && x.way[std::size_t(e)]) on[n++] = e;
        }
        auto insideEnd = [&](int e) {
          int a, b;
          cellEdgeEnds(e, a, b);
          return x.way[std::size_t(e)] > 0 ? a : b;
        };
        auto outsideEnd = [&](int e) {
          int a, b;
          cellEdgeEnds(e, a, b);
          return x.way[std::size_t(e)] > 0 ? b : a;
        };
        bool used[4] = {};
        for (int i = 0; i < n; ++i)
          for (int j = i + 1; j < n; ++j)
            if (!used[i] && !used[j] && insideEnd(on[i]) == insideEnd(on[j])) up[root(on[i])] = root(on[j]), used[i] = used[j] = true;
        for (int i = 0; i < n; ++i)
          for (int j = i + 1; j < n; ++j) {
            if (used[i] || used[j]) continue;
            // Side by side: the inside ends are neighbours, not across from each other.
            const int in = insideEnd(on[i]) ^ insideEnd(on[j]);
            if (outsideEnd(on[i]) == outsideEnd(on[j]) || std::popcount(unsigned(in)) == 1) up[root(on[i])] = root(on[j]), used[i] = used[j] = true;
          }
      }
    int name[12], count = 0;
    std::fill(name, name + 12, -1);
    for (int e = 0; e < 12; ++e) {
      x.group[std::size_t(e)] = -1;
      if (!x.way[std::size_t(e)]) continue;
      const int r = root(e);
      if (name[r] < 0) name[r] = count++;
      x.group[std::size_t(e)] = std::int8_t(name[r]);
    }
    first[c + 1] = first[c] + count;
  }
  Draft d;
  d.v.resize(std::size_t(first.back()));
  for (std::size_t c = 0; c < cells.count(); ++c) {
    int base[3];
    cells.where(c, base);
    double sum[12][3] = {};
    int n[12] = {};
    for (int e = 0; e < 12; ++e) {
      const int grp = cut[c].group[std::size_t(e)];
      if (grp < 0) continue;
      const int axis = e / 4, u = (axis + 1) % 3, v = (axis + 2) % 3;
      double p[3] = {double(base[0]), double(base[1]), double(base[2])};
      p[u] += e & 1, p[v] += (e >> 1) & 1, p[axis] = cut[c].at[std::size_t(e)];
      for (int a = 0; a < 3; ++a) sum[grp][a] += p[a];
      ++n[grp];
    }
    for (int grp = 0; grp < first[c + 1] - first[c]; ++grp)
      d.v[std::size_t(first[c] + grp)] = g.at(sum[grp][0] / n[grp], sum[grp][1] / n[grp], sum[grp][2] / n[grp]);
  }
  d.q = facesAcross(
      cells, [&](std::size_t c, int axis) { return int(cut[c].way[std::size_t(axis * 4)]); },
      [&](std::size_t c, int e) {
        const int grp = cut[c].group[std::size_t(e)];
        return grp < 0 ? -1 : first[c] + grp;
      });
  return d;
}

// ---- finishing

struct Old {                          // the surface being remade, ready to be asked
  const TriMesh& m;
  Surface surface;
  std::vector<V3> normal;             // per point, faces across a sharp fold left out of nothing
  explicit Old(const TriMesh& mesh) : m(mesh), surface(mesh), normal(vertexNormals(mesh)) {}
  V3 normalAt(const Surface::Near& x) const {
    const Tri& f = m.t[std::size_t(x.tri)];
    return (normal[std::size_t(f[0])] * x.u + normal[std::size_t(f[1])] * x.v + normal[std::size_t(f[2])] * x.w).normalized();
  }
};

// Puts one point of each cell a line passes through onto that line.
void ontoLines(Draft& d, const KeptLines& lines, const Grid& g) {
  d.kind.assign(d.v.size(), Free);
  d.chain.assign(d.v.size(), -1);
  if (lines.empty()) return;
  auto cellKey = [&](const V3& p) {
    const std::uint64_t i = std::uint64_t(std::max(0.0, (p.x - g.o[0]) / g.h)), j = std::uint64_t(std::max(0.0, (p.y - g.o[1]) / g.h)), k = std::uint64_t(std::max(0.0, (p.z - g.o[2]) / g.h));
    return i | (j << 21) | (k << 42);
  };
  struct Bit {
    std::uint64_t cell;
    int chain;
    float len;
    V3 mid;
    bool operator<(const Bit& o) const { return cell != o.cell ? cell < o.cell : chain < o.chain; }
  };
  std::vector<Bit> bits;
  std::vector<float> cuts;
  for (auto& s : lines.seg) {
    const V3 dir = s.b - s.a;
    const float len = dir.length();
    cuts.assign({0, 1});
    for (int a = 0; a < 3; ++a) {
      if (dir[a] == 0) continue;
      const double x = (s.a[a] - g.o[a]) / g.h, y = (s.b[a] - g.o[a]) / g.h;
      for (double k = std::ceil(std::min(x, y)); k < std::max(x, y); ++k) cuts.push_back(float((k - x) / (y - x)));
    }
    std::sort(cuts.begin(), cuts.end());
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
      const float w = (cuts[i + 1] - cuts[i]) * len;
      if (!(w > 0)) continue;
      const V3 mid = s.a + dir * ((cuts[i] + cuts[i + 1]) / 2);
      bits.push_back({cellKey(mid), s.chain, w, mid});
    }
  }
  std::sort(bits.begin(), bits.end());
  // The new points by their cell. A point that was averaged stays inside its cell.
  std::vector<std::pair<std::uint64_t, int>> byCell(d.v.size());
  parallelFor(d.v.size(), 20000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) byCell[i] = {cellKey(d.v[i]), int(i)};
  });
  std::vector<std::uint64_t> wanted;
  for (auto& b : bits) wanted.push_back(b.cell);
  for (auto& [id, p] : lines.corners) wanted.push_back(cellKey(p));
  std::sort(wanted.begin(), wanted.end());
  std::erase_if(byCell, [&](auto& x) { return !std::binary_search(wanted.begin(), wanted.end(), x.first); });
  std::sort(byCell.begin(), byCell.end());
  auto nearestIn = [&](std::uint64_t cell, const V3& p) {
    int best = -1;
    float d2 = 1e30f;
    for (auto it = std::lower_bound(byCell.begin(), byCell.end(), std::pair<std::uint64_t, int>{cell, -1}); it != byCell.end() && it->first == cell; ++it)
      if (d.kind[std::size_t(it->second)] == Free && (d.v[std::size_t(it->second)] - p).length2() < d2)
        d2 = (d.v[std::size_t(it->second)] - p).length2(), best = it->second;
    return best;
  };
  std::vector<std::pair<int, V3>> put;
  for (auto& [id, p] : lines.corners) {
    const int i = nearestIn(cellKey(p), p);
    if (i >= 0) d.kind[std::size_t(i)] = Corner, d.v[std::size_t(i)] = p;
  }
  // Longest first within a cell, so that a cell with one point gives it to the line that needs it.
  struct Run {
    std::uint64_t cell;
    int chain;
    float len;
    V3 mid;
  };
  std::vector<Run> runs;
  for (std::size_t i = 0; i < bits.size();) {
    Run r{bits[i].cell, bits[i].chain, 0, {}};
    for (; i < bits.size() && bits[i].cell == r.cell && bits[i].chain == r.chain; ++i) r.len += bits[i].len, r.mid += bits[i].mid * bits[i].len;
    r.mid *= 1 / r.len;
    runs.push_back(r);
  }
  std::stable_sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.cell != b.cell ? a.cell < b.cell : a.len > b.len; });
  for (auto& r : runs) {
    const int i = nearestIn(r.cell, r.mid);
    if (i < 0) continue;
    const auto n = lines.nearest(r.mid, r.chain);
    if (n.seg < 0) continue;
    d.kind[std::size_t(i)] = OnLine, d.chain[std::size_t(i)] = r.chain, d.v[std::size_t(i)] = n.point;
  }
}

// The rim of the new faces goes onto the rim of the old ones.
void ontoRims(Draft& d, const KeptLines& lines) {
  std::vector<std::pair<int, int>> side;
  side.reserve(d.q.size() * 4);
  for (auto& q : d.q)
    for (std::size_t k = 0; k < 4; ++k) side.push_back({std::min(q[k], q[(k + 1) & 3]), std::max(q[k], q[(k + 1) & 3])});
  std::sort(side.begin(), side.end());
  for (std::size_t i = 0; i < side.size();) {
    std::size_t j = i;
    while (j < side.size() && side[j] == side[i]) ++j;
    if (j - i == 1)
      for (int p : {side[i].first, side[i].second}) {
        if (d.kind[std::size_t(p)] == Corner) continue;
        const auto n = lines.nearest(d.v[std::size_t(p)], -1, true);
        if (n.seg < 0) continue;
        d.kind[std::size_t(p)] = OnLine, d.chain[std::size_t(p)] = lines.seg[std::size_t(n.seg)].chain, d.v[std::size_t(p)] = n.point;
      }
    i = j;
  }
}

// The points next to each point round the faces, packed.
struct Rings {
  std::vector<int> start, at;
  Rings(std::size_t points, const std::vector<Quad>& q) {
    start.assign(points + 1, 0);
    for (auto& f : q)
      for (int p : f) start[std::size_t(p) + 1] += 2;
    for (std::size_t i = 0; i < points; ++i) start[i + 1] += start[i];
    at.resize(q.size() * 8);
    std::vector<int> to(start.begin(), start.end() - 1);
    for (auto& f : q)
      for (std::size_t k = 0; k < 4; ++k) {
        const std::size_t p = std::size_t(f[k]);
        at[std::size_t(to[p]++)] = f[(k + 1) & 3], at[std::size_t(to[p]++)] = f[(k + 3) & 3];
      }
  }
};

void even(Draft& d, const Rings& ring, const Old& old, const KeptLines& lines, bool project, float reach2, float strength) {
  std::vector<V3> to(d.v.size());
  parallelFor(d.v.size(), 1000, [&](std::size_t from, std::size_t until) {
    for (std::size_t i = from; i < until; ++i) {
      const V3 p = d.v[i];
      to[i] = p;
      const int a = ring.start[i], b = ring.start[i + 1];
      if (a == b || d.kind[i] == Corner) continue;
      V3 s;
      int n = 0;
      if (d.kind[i] == OnLine) {
        // Along its own line, between the two next to it there.
        for (int k = a; k < b; ++k) {
          const std::size_t o = std::size_t(ring.at[std::size_t(k)]);
          if (d.kind[o] == Corner || (d.kind[o] == OnLine && d.chain[o] == d.chain[i])) s += d.v[o], ++n;
        }
        if (n < 2) continue;
        const auto near = lines.nearest(p + (s / float(n) - p) * strength, d.chain[i]);
        if (near.seg >= 0) to[i] = near.point;
        continue;
      }
      for (int k = a; k < b; ++k) s += d.v[std::size_t(ring.at[std::size_t(k)])], ++n;
      const V3 move = (s / float(n) - p) * strength;
      const auto near = old.surface.nearest(p + move, reach2);
      if (near.tri < 0) continue;
      if (project) to[i] = near.point;
      else to[i] = p + move - old.normalAt(near) * move.dot(old.normalAt(near));
    }
  });
  d.v = std::move(to);
}

// Points that lie on the old surface leave the faces between them a little inside every bulge and
// outside every dent. Each point is moved by what the faces round it are off: on average when the old
// surface is much finer than the new faces; by the least of them, and only where they all agree, when
// it is about as coarse, because the average would then build up ripples from one remesh to the next.
void settle(Draft& d, const Old& old, float reach, bool finer) {
  const std::size_t nq = d.q.size();
  for (int round = 0; round < (finer ? 2 : 1); ++round) {
    std::vector<V3> normal(nq);
    std::vector<float> off(nq, 0);
    parallelFor(nq, 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        const Quad& q = d.q[i];
        const V3 c = (d.v[std::size_t(q[0])] + d.v[std::size_t(q[1])] + d.v[std::size_t(q[2])] + d.v[std::size_t(q[3])]) * 0.25f;
        const auto near = old.surface.nearest(c, reach * reach);
        normal[i] = (d.v[std::size_t(q[2])] - d.v[std::size_t(q[0])]).cross(d.v[std::size_t(q[3])] - d.v[std::size_t(q[1])]).normalized();
        if (near.tri >= 0) off[i] = (near.point - c).dot(normal[i]);
      }
    });
    struct Sum {
      V3 move, normal;
      float lo = 1e30f, hi = -1e30f;
      int n = 0;
    };
    std::vector<Sum> sum(d.v.size());
    for (std::size_t i = 0; i < nq; ++i)
      for (int p : d.q[i]) {
        Sum& s = sum[std::size_t(p)];
        s.move += normal[i] * off[i], s.normal += normal[i];
        s.lo = std::min(s.lo, off[i]), s.hi = std::max(s.hi, off[i]), ++s.n;
      }
    parallelFor(d.v.size(), 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        const Sum& s = sum[i];
        if (d.kind[i] != Free || !s.n) continue;
        V3 move = finer ? s.move / float(s.n) * 0.67f : s.normal.normalized() * (s.lo > 0 ? s.lo : s.hi < 0 ? s.hi : 0.0f);
        if (round) {  // what the point itself is off by now counts too
          const auto near = old.surface.nearest(d.v[i], reach * reach);
          if (near.tri >= 0) move += (near.point - d.v[i]) * 0.33f;
        }
        const float l = move.length();
        d.v[i] += l > reach * 0.25f ? move * (reach * 0.25f / l) : move;
      }
    });
  }
}

TriMesh cut(Draft& d, const Old& old, const KeptLines& lines, float h) {
  // Which way each quad is halved: along a kept line first, else the way that follows the surface.
  std::vector<V3> normal(d.v.size());
  parallelFor(d.v.size(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const auto near = old.surface.nearest(d.v[i], h * h);
      if (near.tri >= 0) normal[i] = old.normalAt(near);
    }
  });
  TriMesh out;
  out.t.resize(d.q.size() * 2), out.mate.resize(d.q.size() * 2);
  parallelFor(d.q.size(), 5000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const Quad& q = d.q[i];
      auto off = [&](std::size_t a, std::size_t b) {
        const std::size_t p = std::size_t(q[a]), r = std::size_t(q[b]);
        if (d.kind[p] == Free || d.kind[r] == Free) return 1e9f;
        const V3 mid = (d.v[p] + d.v[r]) * 0.5f;
        const auto n = lines.nearest(mid);
        return n.seg < 0 || n.dist2 > 0.09f * h * h ? 1e9f : n.dist2;
      };
      const float line02 = off(0, 2), line13 = off(1, 3);
      const V3 e02 = d.v[std::size_t(q[2])] - d.v[std::size_t(q[0])], e13 = d.v[std::size_t(q[3])] - d.v[std::size_t(q[1])];
      bool first;
      if (line02 < 1e9f || line13 < 1e9f) first = line02 <= line13;
      else {
        const bool sharp = d.kind[std::size_t(q[0])] || d.kind[std::size_t(q[1])] || d.kind[std::size_t(q[2])] || d.kind[std::size_t(q[3])];
        const float b02 = std::abs((normal[std::size_t(q[2])] - normal[std::size_t(q[0])]).dot(e02)), b13 = std::abs((normal[std::size_t(q[3])] - normal[std::size_t(q[1])]).dot(e13));
        first = sharp || std::abs(b02 - b13) < 0.02f * h ? e02.length2() <= e13.length2() : b02 < b13;
        // Never the way that folds one half over.
        const V3 n = e02.cross(e13);
        auto folds = [&](std::size_t a, std::size_t b, std::size_t c) {
          return (d.v[std::size_t(q[b])] - d.v[std::size_t(q[a])]).cross(d.v[std::size_t(q[c])] - d.v[std::size_t(q[a])]).dot(n) <= 0;
        };
        if (first && (folds(0, 1, 2) || folds(0, 2, 3))) first = false;
        else if (!first && (folds(1, 2, 3) || folds(1, 3, 0))) first = true;
      }
      Tri &a = out.t[i * 2], &b = out.t[i * 2 + 1];
      if (first) a = {q[0], q[1], q[2]}, b = {q[0], q[2], q[3]};
      else a = {q[1], q[2], q[3]}, b = {q[1], q[3], q[0]};
      out.mate[i * 2] = int(i * 2 + 1), out.mate[i * 2 + 1] = int(i * 2);
    }
  });
  out.v = std::move(d.v);
  return out;
}

// Groups, creases and the mask from the nearest place of the old mesh.
void carryOver(TriMesh& out, const TriMesh& from, const Surface& surface, const KeptLines& lines, float h) {
  if (!from.mask.empty()) {
    out.mask.resize(out.v.size());
    parallelFor(out.v.size(), 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        const auto near = surface.nearest(out.v[i]);
        if (near.tri < 0) continue;
        const Tri& f = from.t[std::size_t(near.tri)];
        out.mask[i] = near.u * from.maskAt(std::size_t(f[0])) + near.v * from.maskAt(std::size_t(f[1])) + near.w * from.maskAt(std::size_t(f[2]));
      }
    });
  }
  if (!from.group.empty()) {
    out.group.assign(out.t.size(), 0);
    parallelFor(out.t.size(), 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        // Both halves of a quad ask from its middle, so that they get the same answer.
        auto centre = [&](std::size_t k) {
          const Tri& f = out.t[k];
          return (out.v[std::size_t(f[0])] + out.v[std::size_t(f[1])] + out.v[std::size_t(f[2])]) / 3.0f;
        };
        V3 c = centre(i);
        if (i < out.mate.size() && out.mate[i] >= 0) c = (std::size_t(out.mate[i]) < i ? centre(std::size_t(out.mate[i])) + c : c + centre(std::size_t(out.mate[i]))) * 0.5f;
        const auto near = surface.nearest(c);
        if (near.tri >= 0) out.group[i] = std::uint16_t(from.groupAt(std::size_t(near.tri)));
      }
    });
  }
  if (!from.crease.empty()) {
    out.crease.assign(out.t.size(), 0);
    parallelFor(out.t.size(), 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i)
        for (int k = 0; k < 3; ++k) {
          const V3 p = out.v[std::size_t(out.t[i][k])], q = out.v[std::size_t(out.t[i][(k + 1) % 3])];
          bool on = true;
          for (float s : {0.05f, 0.5f, 0.95f}) {
            const auto n = lines.nearest(p + (q - p) * s);
            on = on && n.seg >= 0 && lines.seg[std::size_t(n.seg)].crease && n.dist2 < 0.01f * h * h;
          }
          if (on) out.crease[i] |= std::uint8_t(1 << k);
        }
    });
  }
}

// What is left where a line went through cells that the surface never cut: faces that cross the line
// instead of meeting on it. Sides that stand off the old surface beside a line are turned, or
// halved with the new point on the line.
void mend(Topo& tp, std::vector<Kind>& kind, std::vector<int>& chain, const Old& old, const KeptLines& lines, float h) {
  auto grow = [&] { kind.resize(tp.v.size(), Free), chain.resize(tp.v.size(), -1); };
  grow();
  std::vector<std::pair<int, V3>> corners;  // those no point was put on
  {
    std::vector<V3> taken;
    for (std::size_t i = 0; i < tp.v.size(); ++i)
      if (kind[i] == Corner && tp.fan(int(i)).size()) taken.push_back(tp.v[i]);
    auto less = [](const V3& x, const V3& y) { return x.x != y.x ? x.x < y.x : x.y != y.y ? x.y < y.y : x.z < y.z; };
    std::sort(taken.begin(), taken.end(), less);
    for (auto& c : lines.corners)
      if (!std::binary_search(taken.begin(), taken.end(), c.second, less)) corners.push_back(c);
  }
  struct Side {
    float off;
    int a, b;
    V3 on;
    int chain;
    bool operator<(const Side& o) const { return off != o.off ? off > o.off : a != o.a ? a < o.a : b < o.b; }
  };
  // How far the middle of a side is off, and the place on a line it should go to.
  auto measure = [&](int a, int b, Side& s) {
    const V3 pa = tp.v[std::size_t(a)], pb = tp.v[std::size_t(b)], mid = (pa + pb) * 0.5f;
    int on[2];
    const bool rim = tp.facesOn(a, b, on) == 1;
    auto n = lines.nearest(mid, -1, rim);
    s = {0, a, b, mid, -1};
    if (n.seg < 0 || n.dist2 > h * h) return;
    float off = 0;
    for (float t : {0.5f, 0.25f, 0.75f}) {
      const V3 p = pa + (pb - pa) * t;
      if (rim) {  // a rim can wave across a side: the place farthest off is the one to put right
        const auto w = t == 0.5f ? n : lines.nearest(p, -1, true);
        if (w.seg >= 0 && w.dist2 > off * 1.5f) off = w.dist2, n = w;
      } else {
        off = std::max(off, old.surface.nearest(p, 4 * h * h).dist2);
      }
    }
    s.off = std::sqrt(off), s.on = n.point, s.chain = lines.seg[std::size_t(n.seg)].chain;
  };
  for (int round = 0; round < 8; ++round) {
    constexpr std::size_t kPart = 8192;
    std::vector<std::vector<std::pair<int, int>>> part(tp.t.size() / kPart + 1);
    parallelFor(part.size(), 1, [&](std::size_t from, std::size_t to) {
      for (std::size_t n = from; n < to; ++n)
        for (std::size_t f = n * kPart; f < std::min((n + 1) * kPart, tp.t.size()); ++f) {
          if (!tp.alive(int(f))) continue;
          const Tri& t = tp.t[f];
          if (!kind[std::size_t(t[0])] && !kind[std::size_t(t[1])] && !kind[std::size_t(t[2])] && lines.nearest(tp.v[std::size_t(t[0])]).dist2 > 2.25f * h * h) continue;
          for (int k = 0; k < 3; ++k) {
            const int a = t[k], b = t[(k + 1) % 3];
            int on[2];
            if (a < b || tp.facesOn(a, b, on) == 1) part[n].push_back({a, b});
          }
        }
    });
    std::vector<std::pair<int, int>> sides;
    for (auto& p : part) sides.insert(sides.end(), p.begin(), p.end());
    std::vector<Side> todo(sides.size());
    parallelFor(sides.size(), 500, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) measure(sides[i].first, sides[i].second, todo[i]);
    });
    std::erase_if(todo, [&](const Side& s) { return s.off < 0.02f * h; });
    std::sort(todo.begin(), todo.end());
    std::size_t did = 0;
    for (auto& was : todo) {
      int on[2];
      const int n = tp.facesOn(was.a, was.b, on);
      if (n != 1 && n != 2) continue;
      Side s;
      measure(was.a, was.b, s);
      if (s.off < 0.02f * h || s.chain < 0) continue;
      if (n == 2) {
        const int c = third(tp.t[std::size_t(on[0])], s.a, s.b), d = third(tp.t[std::size_t(on[1])], s.a, s.b);
        Side across;
        across = {0, c, d, {}, -1};
        const V3 pc = tp.v[std::size_t(c)], pd = tp.v[std::size_t(d)];
        for (float t : {0.25f, 0.5f, 0.75f}) across.off = std::max(across.off, std::sqrt(old.surface.nearest(pc + (pd - pc) * t, 4 * h * h).dist2));
        if (across.off < s.off * 0.4f && tp.flip(s.a, s.b)) {
          ++did;
          continue;
        }
      }
      if (s.off < 0.04f * h) continue;
      // An open corner nearby is taken before the plain nearest place.
      Kind as = OnLine;
      std::size_t taken = corners.size();
      for (std::size_t i = 0; i < corners.size(); ++i)
        if ((corners[i].second - s.on).length2() < 0.36f * h * h && (taken == corners.size() || (corners[i].second - s.on).length2() < (corners[taken].second - s.on).length2())) taken = i;
      if (taken < corners.size()) s.on = corners[taken].second, as = Corner;
      // Not where a point of the same line already is: that one is moved here, or the side is left.
      const V3 pa = tp.v[std::size_t(s.a)], pb = tp.v[std::size_t(s.b)];
      const float near2 = std::min((pa - s.on).length2(), (pb - s.on).length2());
      if (near2 < 0.01f * h * h) {
        const int p = (pa - s.on).length2() < (pb - s.on).length2() ? s.a : s.b;
        if (kind[std::size_t(p)] >= as) continue;
        tp.v[std::size_t(p)] = s.on, kind[std::size_t(p)] = as, chain[std::size_t(p)] = s.chain;
      } else {
        const int p = tp.split(s.a, s.b, s.on);
        if (p < 0) continue;
        grow();
        kind[std::size_t(p)] = as, chain[std::size_t(p)] = s.chain;
      }
      if (as == Corner) corners.erase(corners.begin() + std::ptrdiff_t(taken));
      ++did;
    }
    if (!did && corners.empty()) break;
    // A corner the sides never led to takes the nearest point on its lines.
    if (round < 3) continue;
    for (auto& c : corners) {
      int best = -1;
      float d2 = 1.5f * h * h;
      for (std::size_t p = 0; p < tp.v.size(); ++p)
        if (kind[p] == OnLine && tp.fan(int(p)).size() && (tp.v[p] - c.second).length2() < d2) d2 = (tp.v[p] - c.second).length2(), best = int(p);
      if (best >= 0) tp.v[std::size_t(best)] = c.second, kind[std::size_t(best)] = Corner;
    }
    corners.clear();
  }
}

// Thin and turned-over faces beside the kept lines are put right: a side is turned or taken out, or a
// point moved, whichever leaves the worst face round it best and the surface where it was.
void tidy(Topo& tp, std::vector<Kind>& kind, std::vector<int>& chain, const Old& old, const KeptLines& lines, float h) {
  kind.resize(tp.v.size(), Free), chain.resize(tp.v.size(), -1);
  // The smallest angle of a face in degrees; less than nothing when it looks the wrong way or stands off.
  auto rate = [&](const V3& a, const V3& b, const V3& c) {
    const V3 n = (b - a).cross(c - a);
    const float area2 = n.length(), l0 = (b - a).length2(), l1 = (c - b).length2(), l2 = (a - c).length2();
    const float most = std::max({l0, l1, l2}), least = std::min({l0, l1, l2});
    if (!(area2 > 0)) return -1.0f;
    const float angle = std::asin(std::min(1.0f, area2 / std::sqrt(most * (l0 + l1 + l2 - most - least)))) * 57.29578f;
    const auto near = old.surface.nearest((a + b + c) / 3.0f, h * h * 4);
    if (near.tri < 0) return -90.0f;
    if (area2 > 1e-4f * h * h && old.normalAt(near).dot(n) < 0.1f * area2) return -30.0f - angle;
    const float off = std::sqrt(near.dist2) / h;
    return off > 0.03f ? angle - off * 400 : angle;
  };
  auto at = [&](int p) -> const V3& { return tp.v[std::size_t(p)]; };
  auto rateFace = [&](int f) { return rate(at(tp.t[std::size_t(f)][0]), at(tp.t[std::size_t(f)][1]), at(tp.t[std::size_t(f)][2])); };
  // The worst face round point b, were b at `to`; faces that hold `without` left out.
  auto worstRound = [&](int b, const V3& to, int without) {
    float w = 90;
    for (int f : tp.fan(b)) {
      const Tri& t = tp.t[std::size_t(f)];
      if (without >= 0 && holds(t, without)) continue;
      w = std::min(w, rate(t[0] == b ? to : at(t[0]), t[1] == b ? to : at(t[1]), t[2] == b ? to : at(t[2])));
      if (w < -80) break;
    }
    return w;
  };
  std::vector<int> ring;
  // Would the line through y still be followed when y goes into x?
  auto keepsLine = [&](int x, int y) {
    if (!kind[std::size_t(y)]) return true;
    tp.ring(y, ring);
    for (int z : ring) {
      if (z == x || !(kind[std::size_t(z)] == Corner || (kind[std::size_t(z)] == OnLine && chain[std::size_t(z)] == chain[std::size_t(y)]))) continue;
      const auto was = lines.nearest((at(y) + at(z)) * 0.5f, chain[std::size_t(y)]);
      if (was.seg < 0 || was.dist2 > 0.0025f * h * h) continue;
      if ((at(z) - at(y)).dot(at(x) - at(y)) >= 0) continue;  // the same way along: a fold back, no loss
      for (float t : {0.3f, 0.6f, 0.85f}) {
        const auto n = lines.nearest(at(z) + (at(x) - at(z)) * t, chain[std::size_t(y)]);
        if (n.seg < 0 || n.dist2 > 0.0016f * h * h) return false;
      }
    }
    return true;
  };
  for (int round = 0; round < 6; ++round) {
    std::vector<float> now(tp.t.size(), 90);
    parallelFor(tp.t.size(), 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t f = from; f < to; ++f) {
        if (!tp.alive(int(f))) continue;
        const Tri& t = tp.t[f];
        if (kind[std::size_t(t[0])] || kind[std::size_t(t[1])] || kind[std::size_t(t[2])]) now[f] = rateFace(int(f));
      }
    });
    std::vector<int> bad;
    for (std::size_t f = 0; f < now.size(); ++f)
      if (now[f] < 18) bad.push_back(int(f));
    std::sort(bad.begin(), bad.end(), [&](int a, int b) { return now[std::size_t(a)] != now[std::size_t(b)] ? now[std::size_t(a)] < now[std::size_t(b)] : a < b; });
    std::size_t did = 0;
    for (int f : bad) {
      if (!tp.alive(f)) continue;
      const Tri t = tp.t[std::size_t(f)];
      const float before = rateFace(f);
      if (before >= 18) continue;
      enum { None, Turn, Take, Shift } what = None;
      float best = before + 2;
      int ba = 0, bb = 0;
      V3 where;
      for (int k = 0; k < 3; ++k) {
        const int a = t[k], b = t[(k + 1) % 3];
        int on[2];
        const int n = tp.facesOn(a, b, on);
        if (n == 2 && !(kind[std::size_t(a)] && kind[std::size_t(b)] && chain[std::size_t(a)] == chain[std::size_t(b)] && kind[std::size_t(a)] == OnLine)) {
          const int g = on[0] == f ? on[1] : on[0], c = t[(k + 2) % 3], d = third(tp.t[std::size_t(g)], a, b);
          int tmp[2];
          if (!tp.facesOn(c, d, tmp)) {
            const float r = std::min(rate(at(a), at(d), at(c)), rate(at(b), at(c), at(d)));
            // The other face counts too: turning must not make a good neighbour the worst.
            if (r > best && old.surface.nearest((at(c) + at(d)) * 0.5f, h * h).dist2 < 0.0009f * h * h) best = r, what = Turn, ba = a, bb = b;
          }
        }
        for (int way = 0; way < 2; ++way) {
          const int x = way ? b : a, y = way ? a : b;  // y goes into x
          if (kind[std::size_t(y)] == Corner || (kind[std::size_t(y)] && !kind[std::size_t(x)])) continue;
          if (kind[std::size_t(y)] == OnLine && kind[std::size_t(x)] == OnLine && chain[std::size_t(x)] != chain[std::size_t(y)]) continue;
          if (tp.onBorder(y) && n != 1) continue;
          if (!tp.linked(x, y) || !keepsLine(x, y)) continue;
          // Two faces fewer is worth something by itself: a pile of flat ones goes one by one.
          const float r = worstRound(y, at(x), x) + 2.5f;
          if (r > best) best = r, what = Take, ba = x, bb = y;
        }
      }
      for (int p : t) {
        if (kind[std::size_t(p)] || tp.onBorder(p)) continue;
        tp.ring(p, ring);
        V3 s;
        for (int q : ring) s += at(q);
        const auto near = old.surface.nearest(s / float(ring.size()), h * h * 4);
        if (near.tri < 0) continue;
        const float r = worstRound(p, near.point, -1);
        if (r > best) best = r, what = Shift, ba = p, where = near.point;
      }
      if (what == Turn) did += tp.flip(ba, bb, true);
      else if (what == Take) tp.collapse(ba, bb, V3(at(ba))), ++did;
      else if (what == Shift) tp.v[std::size_t(ba)] = where, ++did;
    }
    if (!did) break;
  }
}

// A rim that was put on its line can leave a face with all three corners on it: it covers nothing.
void dropFlatRimFaces(TriMesh& m, const std::vector<Kind>& kind, float h) {
  for (int round = 0; round < 3; ++round) {
    const Adjacency a(m);
    std::vector<char> drop(m.t.size(), 0);
    bool any = false;
    for (std::size_t i = 0; i < m.t.size(); ++i) {
      const Tri& f = m.t[i];
      if (!kind[std::size_t(f[0])] || !kind[std::size_t(f[1])] || !kind[std::size_t(f[2])]) continue;
      int open = 0;
      float longest = 0;
      for (int k = 0; k < 3; ++k) {
        int n = 0;
        for (const int* g = a.begin(f[k]); g != a.end(f[k]); ++g) n += holds(m.t[std::size_t(*g)], f[(k + 1) % 3]);
        open += n == 1;
        longest = std::max(longest, (m.v[std::size_t(f[k])] - m.v[std::size_t(f[(k + 1) % 3])]).length());
      }
      const float height = faceVector(m, int(i)).length() / std::max(longest, 1e-20f);
      if (open && height < 0.06f * h) drop[i] = 1, any = true;
    }
    if (!any) return;
    std::size_t n = 0;
    std::vector<int> now(m.t.size(), -1);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      if (!drop[i]) now[i] = int(n++);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      if (now[i] >= 0) {
        m.t[std::size_t(now[i])] = m.t[i];
        m.mate[std::size_t(now[i])] = m.mate[i] >= 0 ? now[std::size_t(m.mate[i])] : -1;
      }
    m.t.resize(n), m.mate.resize(n);
  }
}

// Points of the new rim that are not on the old one are put there. Returns how many.
std::size_t rimBack(Topo& tp, std::vector<Kind>& kind, std::vector<int>& chain, const KeptLines& lines, float h) {
  kind.resize(tp.v.size(), Free), chain.resize(tp.v.size(), -1);
  std::vector<char> rim(tp.v.size(), 0);
  parallelFor(tp.v.size(), 2000, [&](std::size_t from, std::size_t to) {
    for (std::size_t p = from; p < to; ++p) rim[p] = tp.fan(int(p)).size() && lines.nearest(tp.v[p], -1, true).seg >= 0 && tp.onBorder(int(p));
  });
  std::size_t did = 0;
  for (std::size_t p = 0; p < tp.v.size(); ++p) {
    if (!rim[p] || kind[p] == Corner) continue;
    const auto n = lines.nearest(tp.v[p], -1, true);
    if (n.dist2 < 1e-6f * h * h || n.dist2 > 2.25f * h * h) continue;
    tp.v[p] = n.point, kind[p] = OnLine, chain[p] = lines.seg[std::size_t(n.seg)].chain;
    ++did;
  }
  return did;
}

TriMesh finish(Draft d, const Old& old, const KeptLines& lines, const Grid& g, const DynaMeshOptions& opt, bool open) {
  const float h = float(g.h), reach = 2 * h;
  if (d.q.empty()) return {};
  ontoLines(d, lines, g);
  if (open) ontoRims(d, lines);
  if (opt.project)
    parallelFor(d.v.size(), 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        if (d.kind[i] != Free) continue;
        const auto near = old.surface.nearest(d.v[i], reach * reach);
        if (near.tri >= 0) d.v[i] = near.point;
      }
    });
  if (opt.relax > 0) {
    const Rings ring(d.v.size(), d.q);
    for (int r = 0; r < opt.relax; ++r) even(d, ring, old, lines, opt.project, reach * reach, 0.6f);
  }
  if (opt.project) settle(d, old, reach, area(old.m) / double(old.m.t.size()) < 0.2 * g.h * g.h);
  auto kind = d.kind;
  auto chain = d.chain;
  TriMesh out = cut(d, old, lines, h);
  if (open) dropFlatRimFaces(out, kind, h);
  if (!lines.empty()) {
    Topo tp;
    tp.load(out);
    mend(tp, kind, chain, old, lines, h);
    tidy(tp, kind, chain, old, lines, h);
    if (open && rimBack(tp, kind, chain, lines, h)) {
      mend(tp, kind, chain, old, lines, h);
      tidy(tp, kind, chain, old, lines, h);
    }
    out = tp.store();
  }
  // Little holes where the old surface had none.
  auto loops = boundaryLoops(out);
  std::erase_if(loops, [&](const std::vector<int>& l) {
    if (l.size() > 12) return true;
    for (int p : l)
      if (const auto n = lines.nearest(out.v[std::size_t(p)], -1, true); n.seg >= 0 && n.dist2 < 0.01f * h * h) return true;
    return false;
  });
  if (!loops.empty()) fillLoops(out, loops);
  carryOver(out, old.m, old.surface, lines, h);
  return out;
}

// Where the old surface still stands off the new one, faces there are halved until it does not.
void addDetail(TriMesh& out, const Old& old, const KeptLines& lines, float tolerance, float h) {
  Topo tp;
  tp.load(out);
  const std::size_t most = std::min(kMaxTriangles, out.t.size() * 4 + 1000);
  for (int round = 0; round < 4 && tp.faces() < most; ++round) {
    std::vector<float> off(tp.t.size(), 0);
    parallelFor(tp.t.size(), 1000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        if (!tp.alive(int(i))) continue;
        const Tri& f = tp.t[i];
        const V3 a = tp.v[std::size_t(f[0])], b = tp.v[std::size_t(f[1])], c = tp.v[std::size_t(f[2])];
        for (const V3& p : {(a + b + c) / 3.0f, (a + b) * 0.5f, (b + c) * 0.5f, (c + a) * 0.5f})
          off[i] = std::max(off[i], old.surface.nearest(p, h * h * 4).dist2);
      }
    });
    std::vector<std::pair<float, std::uint64_t>> long_;
    for (std::size_t i = 0; i < tp.t.size(); ++i) {
      if (!tp.alive(int(i)) || off[i] <= tolerance * tolerance) continue;
      const Tri& f = tp.t[i];
      int k = 0;
      auto len = [&](int s) { return (tp.v[std::size_t(f[s])] - tp.v[std::size_t(f[(s + 1) % 3])]).length2(); };
      for (int s = 1; s < 3; ++s)
        if (len(s) > len(k)) k = s;
      if (len(k) < h * h * 0.02f) continue;
      long_.push_back({len(k), edgeKey(f[k], f[(k + 1) % 3])});
    }
    if (long_.empty()) break;
    std::sort(long_.begin(), long_.end(), std::greater<>());
    long_.erase(std::unique(long_.begin(), long_.end()), long_.end());
    for (auto& [l, key] : long_) {
      if (tp.faces() >= most) break;
      const int a = int(key >> 32), b = int(key & 0xffffffffu);
      const V3 mid = (tp.v[std::size_t(a)] + tp.v[std::size_t(b)]) * 0.5f;
      const auto line = lines.nearest(mid);
      if (line.seg >= 0 && line.dist2 < 0.0025f * h * h) {
        tp.split(a, b, line.point);
        continue;
      }
      const auto near = old.surface.nearest(mid, h * h * 4);
      tp.split(a, b, near.tri >= 0 ? near.point : mid);
    }
  }
  out = tp.store();
}

// The parts of a mesh that are closed, and those that are open.
void sortParts(const TriMesh& m, TriMesh& closed, TriMesh& open) {
  std::vector<int> up(m.v.size());
  for (std::size_t i = 0; i < up.size(); ++i) up[i] = int(i);
  auto root = [&](int x) {
    while (up[std::size_t(x)] != x) x = up[std::size_t(x)] = up[std::size_t(up[std::size_t(x)])];
    return x;
  };
  for (auto& f : m.t)
    for (int k = 1; k < 3; ++k) up[std::size_t(root(f[0]))] = root(f[k]);
  std::vector<char> rim(m.v.size(), 0);
  for (auto& loop : boundaryLoops(m))
    for (int p : loop) rim[std::size_t(root(p))] = 1;
  std::vector<int> now(m.v.size(), -1);
  for (std::size_t i = 0; i < m.t.size(); ++i) {
    TriMesh& to = rim[std::size_t(root(m.t[i][0]))] ? open : closed;
    Tri f = m.t[i];
    for (int& p : f) {
      int& n = now[std::size_t(p)];
      if (n < 0) {
        n = int(to.v.size());
        to.v.push_back(m.v[std::size_t(p)]);
        if (!m.mask.empty()) to.mask.push_back(m.mask[std::size_t(p)]);
      }
      p = n;
    }
    to.t.push_back(f);
    if (!m.group.empty()) to.group.push_back(m.group[i]);
    if (!m.crease.empty()) to.crease.push_back(m.crease[i]);
  }
}

}  // namespace

namespace {
// The pieces that hang together, by their points or by belonging to the same polygroup, one after another.
std::vector<TriMesh> byGroup(const TriMesh& m) {
  constexpr std::size_t kGroups = 65536;
  std::vector<int> to(m.v.size() + kGroups);  // the points, then the groups
  for (std::size_t i = 0; i < to.size(); ++i) to[i] = int(i);
  auto root = [&](int p) {
    while (to[std::size_t(p)] != p) p = to[std::size_t(p)] = to[std::size_t(to[std::size_t(p)])];
    return p;
  };
  for (std::size_t f = 0; f < m.t.size(); ++f) {
    const int r = root(int(m.v.size()) + m.groupAt(f));
    for (int p : m.t[f]) to[std::size_t(root(p))] = r;
  }
  std::vector<int> part(to.size(), -1), of(m.t.size());
  int parts = 0;
  for (std::size_t f = 0; f < m.t.size(); ++f) {
    int& at = part[std::size_t(root(m.t[f][0]))];
    if (at < 0) at = parts++;
    of[f] = at;
  }
  std::vector<TriMesh> out;
  if (parts < 2) return out;
  std::vector<char> keep(m.t.size());
  for (int k = 0; k < parts; ++k) {
    for (std::size_t f = 0; f < m.t.size(); ++f) keep[f] = of[f] == k;
    out.push_back(m);
    keepTriangles(out.back(), keep);
  }
  return out;
}
}  // namespace

TriMesh dynamesh(const TriMesh& source, const DynaMeshOptions& opt, const Progress& progress) {
  if (opt.apart) {
    DynaMeshOptions each = opt;
    each.apart = false;
    const std::vector<TriMesh> pieces = byGroup(source);
    if (pieces.empty()) return dynamesh(source, each, progress);
    const V3 whole = bounds(source).size();
    std::vector<TriMesh> made;
    for (std::size_t i = 0; i < pieces.size(); ++i) {  // cells of one size for all of them
      const V3 z = bounds(pieces[i]).size();
      each.resolution = std::clamp(int(std::lround(float(opt.resolution) * std::max({z.x, z.y, z.z}) / std::max({whole.x, whole.y, whole.z, 1e-30f}))), 16, kMaxResolution);
      made.push_back(dynamesh(pieces[i], each));
      if (progress && !progress(float(i + 1) / float(pieces.size()))) return source;
    }
    std::vector<const TriMesh*> all;
    for (auto& p : made) all.push_back(&p);
    return join(all);
  }
  auto step = [&](float f) { return !progress || progress(f); };
  TriMesh m = source;
  m.mate.clear();
  cleanUp(m);
  if (opt.closeHoles) closeHoles(m);
  if (m.t.empty()) return source;
  const Grid g(bounds(m), std::clamp(opt.resolution, 16, kMaxResolution), 2);
  // About two faces a cell of surface, half as many again for ground that lies aslant.
  const double expect = area(m) / (g.h * g.h) * 3;
  if (expect > double(kMaxTriangles)) throw std::runtime_error("that resolution would make about " + std::to_string(int(expect / 1e6)) + " million triangles");
  if (!step(0.1f)) return source;
  TriMesh closed, open;
  if (boundaryLoops(m).empty()) closed = std::move(m);
  else sortParts(m, closed, open);
  m = {};
  std::vector<TriMesh> made;
  for (int kind = 0; kind < 2; ++kind) {
    const TriMesh& from = kind ? open : closed;
    if (from.t.empty()) continue;
    Draft d = kind ? readOpen(from, g) : readClosed(from, g);
    if (!step(0.35f + 0.3f * float(kind))) return source;
    const Old old(from);
    const KeptLines lines(from, old.surface, opt.keep, float(g.h));
    if (!step(0.45f + 0.3f * float(kind))) return source;
    TriMesh out = finish(std::move(d), old, lines, g, opt, kind == 1);
    if (opt.project && opt.detail > 0) addDetail(out, old, lines, opt.detail * float(g.h), float(g.h));
    removeDegenerate(out);
    removeSmallParts(out, 64);  // crumbs broken off spikes thinner than the grid (the largest part always stays)
    made.push_back(std::move(out));
  }
  step(1);
  if (made.empty()) return source;
  if (made.size() == 1) return std::move(made.front());
  return join({&made[0], &made[1]});
}

}  // namespace ak::sculpt
