// The surface moved outwards or inwards by a distance, read off a grid so that it never folds
// through itself. Sharp edges stay sharp: beyond a fold the planes of its faces are followed, as a
// mitre, not the round that plain distance gives.
#include "voxel.hpp"

#include <cmath>
#include <limits>

namespace ak::sculpt {
namespace {

// How far a place is from the surface, less than nothing inside, and which way that grows.
class Field {
 public:
  Field(const TriMesh& m, const Grid& g, bool mitre) : m_(m), g_(g), surface_(m), around_(m), mitre_(mitre) {
    const auto q = g.steps(m.v);
    for (int a = 0; a < 3; ++a) lines_[std::size_t(a)] = scan(m, q, g, a);
    unit_.resize(m.t.size());
    // A splinter hardly knows which way it looks: it takes over from a neighbour that does.
    std::vector<int> thin;
    for (std::size_t i = 0; i < m.t.size(); ++i) {
      const Tri& f = m.t[i];
      const V3 n = faceVector(m, int(i));
      const float longest = std::max({(m.v[std::size_t(f[1])] - m.v[std::size_t(f[0])]).length2(), (m.v[std::size_t(f[2])] - m.v[std::size_t(f[1])]).length2(), (m.v[std::size_t(f[0])] - m.v[std::size_t(f[2])]).length2()});
      unit_[i] = n.normalized();
      if (n.length() < 0.004f * longest) thin.push_back(int(i));
    }
    std::vector<char> unsure(thin.empty() ? 0 : m.t.size(), 0);
    for (int i : thin) unsure[std::size_t(i)] = 1;
    for (int round = 0; round < 100 && !thin.empty(); ++round) {
      std::vector<std::pair<int, V3>> learnt;
      for (int i : thin) {
        const Tri& f = m.t[std::size_t(i)];
        float best = 0.7f;
        V3 n;
        for (int k = 0; k < 3; ++k)
          for (const int* o = around_.begin(f[k]); o != around_.end(f[k]); ++o)
            if (!unsure[std::size_t(*o)] && holds(m.t[std::size_t(*o)], f[(k + 1) % 3]))
              if (const float c = unit_[std::size_t(*o)].dot(unit_[std::size_t(i)]); c > best) best = c, n = unit_[std::size_t(*o)];
        if (best > 0.7f) learnt.push_back({i, n});
      }
      if (learnt.empty()) break;
      for (auto& [i, n] : learnt) unit_[std::size_t(i)] = n, unsure[std::size_t(i)] = 0;
      std::erase_if(thin, [&](int i) { return !unsure[std::size_t(i)]; });
    }
    for (int i : thin) unit_[std::size_t(i)] = {};  // nobody knows: it is not asked
  }
  bool inside(int i, int j, int k) const {
    const int p[3] = {i, j, k};
    const bool x = lines_[0].inside(p, g_), y = lines_[1].inside(p, g_);
    return x == y ? x : lines_[2].inside(p, g_);
  }
  float at(const V3& p, bool in, float reach, V3* way = nullptr) const {
    const auto near = surface_.nearest(p, reach * reach);
    if (near.tri < 0) return in ? -reach : reach;
    const float d = std::sqrt(near.dist2);
    const float s = in ? -1.0f : 1.0f;
    float best = d;
    V3 n = d > 1e-7f * reach ? (p - near.point) * (s / d) : unit_[std::size_t(near.tri)];
    if (mitre_) {
      // On an edge or a corner: the farthest of the planes that meet there, but no spike longer than
      // two and a half times the distance.
      const float w[3] = {near.u, near.v, near.w};
      const Tri& f = m_.t[std::size_t(near.tri)];
      int zero = 0, corner = 0;
      for (int k = 0; k < 3; ++k) {
        zero += w[k] < 1e-4f;
        if (w[k] >= w[corner]) corner = k;
      }
      if (zero) {
        float far = -1e30f;
        V3 fn = n;
        for (const int* o = around_.begin(f[corner]); o != around_.end(f[corner]); ++o) {
          if (zero == 1) {  // only the faces that share the side
            const Tri& t = m_.t[std::size_t(*o)];
            bool shares = true;
            for (int k = 0; k < 3; ++k) shares = shares && (w[k] < 1e-4f || holds(t, f[k]));
            if (!shares) continue;
          }
          if (unit_[std::size_t(*o)].length2() == 0) continue;
          const float e = s * unit_[std::size_t(*o)].dot(p - near.point);
          if (e > far) far = e, fn = unit_[std::size_t(*o)];
        }
        if (far > d * 0.4f) best = far, n = fn;
        else if (far > -1e29f) best = d * 0.4f;
      }
    }
    if (way) *way = n;
    return s * best;
  }

 private:
  const TriMesh& m_;
  const Grid& g_;
  Surface surface_;
  Adjacency around_;
  std::array<GridLines, 3> lines_;
  std::vector<V3> unit_;
  bool mitre_;
};

// The place that lies best on all the planes given, starting from their middle.
V3 meet(const V3* p, const V3* n, int count, const V3& mid) {
  double a[3][3] = {}, b[3] = {};
  for (int i = 0; i < count; ++i) {
    const double d = double(n[i].dot(p[i] - mid));
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) a[r][c] += double(n[i][r]) * double(n[i][c]);
      b[r] += double(n[i][r]) * d;
    }
  }
  for (int r = 0; r < 3; ++r) a[r][r] += 0.01;  // directions the planes leave open stay at the middle
  const double c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1], c01 = a[0][2] * a[2][1] - a[0][1] * a[2][2], c02 = a[0][1] * a[1][2] - a[0][2] * a[1][1];
  const double det = a[0][0] * c00 + a[1][0] * c01 + a[2][0] * c02;
  if (std::abs(det) < 1e-12) return mid;
  const double c11 = a[0][0] * a[2][2] - a[0][2] * a[2][0], c12 = a[0][2] * a[1][0] - a[0][0] * a[1][2], c22 = a[0][0] * a[1][1] - a[0][1] * a[1][0];
  return mid + V3{float((c00 * b[0] + c01 * b[1] + c02 * b[2]) / det), float((c01 * b[0] + c11 * b[1] + c12 * b[2]) / det), float((c02 * b[0] + c12 * b[1] + c22 * b[2]) / det)};
}

}  // namespace

TriMesh offsetSurface(const TriMesh& source, float distance, int resolution, const Progress& progress, bool sharp) {
  auto step = [&](float f) { return !progress || progress(f); };
  TriMesh m = source;
  m.mate.clear(), m.mask.clear();
  cleanUp(m);
  closeHoles(m);
  orient(m);
  if (m.t.empty()) return {};
  if (sharp) turnFlat(m);
  Box3 room = bounds(m);
  const float grow = std::max(distance, 0.0f) * (sharp ? 2.5f : 1.0f);
  room.lo -= V3{grow, grow, grow}, room.hi += V3{grow, grow, grow};
  // The resolution is meant for the shape itself, however much is added round it.
  const float own = std::max({bounds(m).size().x, bounds(m).size().y, bounds(m).size().z}), all = std::max({room.size().x, room.size().y, room.size().z});
  const Grid g(room, std::clamp(int(float(resolution) * all / std::max(own, 1e-9f)), 16, 4096), 3);
  const Field field(m, g, sharp);
  if (!step(0.25f)) return {};
  const float h = float(g.h);

  // The grid in blocks: a block whose middle is farther from the new surface than its corners are
  // holds none of it. What is left is halved and asked again.
  constexpr int B = 8, S = B + 1;
  const int nb[3] = {(g.n[0] - 2) / B + 1, (g.n[1] - 2) / B + 1, (g.n[2] - 2) / B + 1};
  const float reach = std::abs(distance) * 2.5f + h * float(B) * 3;
  struct Found {
    int c[3];
    std::uint8_t mask;
    float f[8];
  };
  std::vector<std::vector<Found>> found(std::size_t(nb[0]) * std::size_t(nb[1]) * std::size_t(nb[2]));
  parallelFor(found.size(), 4, [&](std::size_t from, std::size_t to) {
    constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> f(S * S * S);
    std::vector<std::array<int, 4>> todo;
    for (std::size_t n = from; n < to; ++n) {
      const int o[3] = {int(n % std::size_t(nb[0])) * B, int(n / std::size_t(nb[0]) % std::size_t(nb[1])) * B, int(n / std::size_t(nb[0]) / std::size_t(nb[1])) * B};
      std::fill(f.begin(), f.end(), kNone);
      auto value = [&](int i, int j, int k) {
        float& x = f[std::size_t((k * S + j) * S + i)];
        if (std::isnan(x)) {
          const int p[3] = {std::min(o[0] + i, g.n[0] - 1), std::min(o[1] + j, g.n[1] - 1), std::min(o[2] + k, g.n[2] - 1)};
          x = field.at(g.at(o[0] + i, o[1] + j, o[2] + k), field.inside(p[0], p[1], p[2]), reach) - distance;
        }
        return x;
      };
      todo.assign(1, {0, 0, 0, B});
      while (!todo.empty()) {
        const auto [i, j, k, size] = todo.back();
        todo.pop_back();
        if (size > 1) {
          const int half = size / 2;
          if (std::abs(value(i + half, j + half, k + half)) > float(size) * h * 0.8661f) continue;
          for (int c = 0; c < 8; ++c) todo.push_back({i + (c & 1) * half, j + ((c >> 1) & 1) * half, k + ((c >> 2) & 1) * half, half});
          continue;
        }
        Found x{{o[0] + i, o[1] + j, o[2] + k}, 0, {}};
        if (x.c[0] > g.n[0] - 2 || x.c[1] > g.n[1] - 2 || x.c[2] > g.n[2] - 2) continue;
        for (int c = 0; c < 8; ++c) {
          x.f[c] = value(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1));
          x.mask |= std::uint8_t(int(x.f[c] < 0) << c);
        }
        if (x.mask != 0 && x.mask != 255) found[n].push_back(x);
      }
    }
  });
  if (!step(0.7f)) return {};
  // A cell next to a cut edge that was passed over is looked at after all, so that nothing stays open.
  {
    Cells have(g);
    std::vector<Found> todo;
    for (auto& v : found)
      for (auto& x : v) have.mark(x.c[0], x.c[1], x.c[2]), todo.push_back(x);
    auto sideOf = [](const Found& x, int e) {
      int a, z;
      cellEdgeEnds(e, a, z);
      return ((x.mask >> a) & 1) != ((x.mask >> z) & 1);
    };
    while (!todo.empty()) {
      std::vector<std::array<int, 3>> more;
      for (auto& x : todo)
        for (int e = 0; e < 12; ++e) {
          if (!sideOf(x, e)) continue;
          const int u = (e / 4 + 1) % 3, v = (e / 4 + 2) % 3;
          for (int n = 1; n < 4; ++n) {
            std::array<int, 3> c{x.c[0], x.c[1], x.c[2]};
            if (n & 1) c[std::size_t(u)] += e & 1 ? 1 : -1;
            if (n & 2) c[std::size_t(v)] += (e >> 1) & 1 ? 1 : -1;
            if (c[0] < 0 || c[1] < 0 || c[2] < 0 || c[0] > g.n[0] - 2 || c[1] > g.n[1] - 2 || c[2] > g.n[2] - 2 || have.marked(c[0], c[1], c[2])) continue;
            have.mark(c[0], c[1], c[2]), more.push_back(c);
          }
        }
      todo.assign(more.size(), {});
      parallelFor(more.size(), 100, [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
          Found& x = todo[i];
          for (int a = 0; a < 3; ++a) x.c[a] = more[i][std::size_t(a)];
          for (int c = 0; c < 8; ++c) {
            const int p[3] = {x.c[0] + (c & 1), x.c[1] + ((c >> 1) & 1), x.c[2] + ((c >> 2) & 1)};
            x.f[c] = field.at(g.at(p[0], p[1], p[2]), field.inside(p[0], p[1], p[2]), reach) - distance;
            x.mask |= std::uint8_t(int(x.f[c] < 0) << c);
          }
        }
      });
      found.push_back(todo);
    }
  }
  Cells cells(g);
  for (auto& v : found)
    for (auto& x : v) cells.mark(x.c[0], x.c[1], x.c[2]);
  cells.number();
  std::vector<std::uint8_t> mask(cells.count());
  std::vector<std::array<float, 8>> value(cells.count());
  for (auto& v : found) {
    for (auto& x : v) {
      const std::size_t c = std::size_t(cells.find(x.c[0], x.c[1], x.c[2]));
      mask[c] = x.mask;
      std::copy(x.f, x.f + 8, value[c].begin());
    }
    v = {};
  }
  const CellTable& table = CellTable::get();
  std::vector<int> first(cells.count() + 1, 0);
  for (std::size_t c = 0; c < cells.count(); ++c) first[c + 1] = first[c] + table.groups[mask[c]];
  TriMesh out;
  out.v.resize(std::size_t(first.back()));
  std::vector<char> fold(out.v.size(), 0);
  parallelFor(cells.count(), 500, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c) {
      int base[3];
      cells.where(c, base);
      V3 p[4][12], n[4][12];
      int count[4] = {};
      for (int e = 0; e < 12; ++e) {
        const int grp = table.group[mask[c]][std::size_t(e)];
        if (grp < 0) continue;
        int a, z;
        cellEdgeEnds(e, a, z);
        const float fa = value[c][std::size_t(a)], fz = value[c][std::size_t(z)], t = fa / (fa - fz);
        const V3 pa = g.at(base[0] + (a & 1), base[1] + ((a >> 1) & 1), base[2] + ((a >> 2) & 1));
        const V3 pz = g.at(base[0] + (z & 1), base[1] + ((z >> 1) & 1), base[2] + ((z >> 2) & 1));
        V3 q = pa + (pz - pa) * t, way;
        const bool in = distance < 0;
        // Near a fold the first guess can be off: once more from there.
        const float rest = field.at(q, in, reach, &way) - distance;
        const V3 along = (pz - pa) / h;
        const float slope = way.dot(along);
        if (std::abs(slope) > 0.2f) {
          const float s = std::clamp((q - pa).dot(along) - rest / slope, 0.0f, h);
          q = pa + along * s;
          field.at(q, in, reach, &way);
        }
        p[grp][count[grp]] = q, n[grp][count[grp]] = way;
        ++count[grp];
      }
      for (int grp = 0; grp < table.groups[mask[c]]; ++grp) {
        V3 mid, sum;
        for (int i = 0; i < count[grp]; ++i) mid += p[grp][i], sum += n[grp][i];
        mid = mid / float(std::max(count[grp], 1));
        sum = sum.normalized();
        float agree = 1;
        for (int i = 0; i < count[grp]; ++i) agree = std::min(agree, sum.dot(n[grp][i]));
        V3 q = meet(p[grp], n[grp], count[grp], mid);
        const V3 lo = g.at(base[0] - 0.05, base[1] - 0.05, base[2] - 0.05), hi = g.at(base[0] + 1.05, base[1] + 1.05, base[2] + 1.05);
        for (int a = 0; a < 3; ++a) q[a] = std::clamp(q[a], lo[a], hi[a]);
        const std::size_t v = std::size_t(first[c] + grp);
        out.v[v] = q;
        fold[v] = sharp && agree < 0.93f;
      }
    }
  });
  const auto quads = facesAcross(
      cells, [&](std::size_t c, int axis) { return int(mask[c] & 1) - int((mask[c] >> (1 << axis)) & 1); },
      [&](std::size_t c, int e) {
        const int grp = table.group[mask[c]][std::size_t(e)];
        return grp < 0 ? -1 : first[c] + grp;
      });
  out.t.reserve(quads.size() * 2), out.mate.reserve(quads.size() * 2);
  for (auto& q : quads) {
    auto len = [&](std::size_t a, std::size_t b) { return (out.v[std::size_t(q[a])] - out.v[std::size_t(q[b])]).length2(); };
    const bool f02 = fold[std::size_t(q[0])] && fold[std::size_t(q[2])], f13 = fold[std::size_t(q[1])] && fold[std::size_t(q[3])];
    const int f = int(out.t.size());
    if (f02 != f13 ? f02 : len(0, 2) <= len(1, 3)) out.t.push_back({q[0], q[1], q[2]}), out.t.push_back({q[0], q[2], q[3]});
    else out.t.push_back({q[1], q[2], q[3]}), out.t.push_back({q[1], q[3], q[0]});
    out.mate.push_back(f + 1), out.mate.push_back(f);
  }
  removeDegenerate(out);
  removeSmallParts(out, 64);
  step(1);
  return out;
}

}  // namespace ak::sculpt
