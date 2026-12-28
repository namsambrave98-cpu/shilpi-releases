#include "lines.hpp"

#include <cmath>
#include <numeric>

namespace ak::sculpt {
namespace {

V3 onSegment(const V3& p, const V3& a, const V3& b) {
  const V3 d = b - a;
  const float l = d.length2();
  return l > 0 ? a + d * std::clamp((p - a).dot(d) / l, 0.0f, 1.0f) : a;
}

}  // namespace

KeptLines::KeptLines(const TriMesh& m, const Surface& surface, const EdgeRules& rules, float scale) {
  cell_ = std::max(scale * 2, 1e-12f);
  lo_ = bounds(m).lo;
  const Adjacency adj(m);
  const float cosAngle = std::cos(rules.angle * 3.14159265f / 180);
  struct Cand {
    int a, b;
    bool rim, crease, sure;
  };
  std::vector<std::vector<Cand>> found(64);
  const std::size_t chunk = m.t.size() / found.size() + 1;
  parallelFor(found.size(), 1, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c)
      for (std::size_t i = c * chunk; i < std::min((c + 1) * chunk, m.t.size()); ++i)
        for (int k = 0; k < 3; ++k) {
          const int a = m.t[i][k], b = m.t[i][(k + 1) % 3];
          int other = -1, faces = 1, side = 0;
          for (const int* f = adj.begin(a); f != adj.end(a); ++f)
            if (*f != int(i) && holds(m.t[std::size_t(*f)], b)) {
              other = *f, ++faces;
              const Tri& o = m.t[std::size_t(other)];
              side = o[0] != a && o[0] != b ? 1 : o[1] != a && o[1] != b ? 2 : 0;
            }
          if (faces == 1) {
            found[c].push_back({a, b, true, m.creased(i, k), true});
            continue;
          }
          if (std::size_t(other) < i) continue;  // seen from the other face
          const bool crease = rules.creases && (m.creased(i, k) || m.creased(std::size_t(other), side));
          if (crease || (rules.groups && m.groupAt(i) != m.groupAt(std::size_t(other))) || faces > 2) {
            found[c].push_back({a, b, false, crease, true});
            continue;
          }
          if (!rules.sharp) continue;
          const V3 n = faceVector(m, int(i)).normalized(), o = faceVector(m, other).normalized();
          if (n.dot(o) > cosAngle || n.length2() == 0 || o.length2() == 0) continue;
          // A fold counts when the ground on both sides still disagrees about a cell away from it.
          const V3 pa = m.v[std::size_t(a)], pb = m.v[std::size_t(b)], e = (pb - pa).normalized(), mid = (pa + pb) * 0.5f;
          V3 l, r;
          for (float s : {0.5f, 1.0f, 1.5f}) {
            const auto u = surface.nearest(mid + n.cross(e) * (s * scale)), w = surface.nearest(mid - o.cross(e) * (s * scale));
            if (u.tri >= 0) l += faceVector(m, u.tri).normalized();
            if (w.tri >= 0) r += faceVector(m, w.tri).normalized();
          }
          if (l.normalized().dot(r.normalized()) > std::cos(rules.angle * 0.7f * 3.14159265f / 180) || l.length() < 2.0f || r.length() < 2.0f) continue;
          found[c].push_back({a, b, false, false, false});
        }
  });
  std::vector<Cand> cand;
  for (auto& f : found) cand.insert(cand.end(), f.begin(), f.end());
  if (cand.empty()) return;

  // How the lines run on from point to point.
  std::vector<int> start(m.v.size() + 1, 0);
  for (auto& c : cand) ++start[std::size_t(c.a) + 1], ++start[std::size_t(c.b) + 1];
  std::partial_sum(start.begin(), start.end(), start.begin());
  std::vector<int> at(cand.size() * 2);
  {
    auto to = start;
    for (std::size_t i = 0; i < cand.size(); ++i) at[std::size_t(to[std::size_t(cand[i].a)]++)] = int(i), at[std::size_t(to[std::size_t(cand[i].b)]++)] = int(i);
  }
  std::vector<char> gone(cand.size(), 0);
  auto lengthOf = [&](int c) { return (m.v[std::size_t(cand[std::size_t(c)].a)] - m.v[std::size_t(cand[std::size_t(c)].b)]).length(); };
  // The lines at a point, but for one: how many, and the first of them.
  auto liveAt = [&](int p, int not_, int& one) {
    int n = 0;
    for (int i = start[std::size_t(p)]; i < start[std::size_t(p) + 1]; ++i)
      if (!gone[std::size_t(at[std::size_t(i)])] && at[std::size_t(i)] != not_) one = at[std::size_t(i)], ++n;
    return n;
  };
  // Short stubs and specks of folds are roughness, not edges.
  for (int round = 0; round < 3; ++round) {
    bool any = false;
    for (std::size_t s = 0; s < cand.size(); ++s) {
      if (gone[s] || cand[s].sure) continue;
      for (int end : {cand[s].a, cand[s].b}) {
        int one = -1;
        if (liveAt(end, int(s), one)) continue;
        std::vector<int> run{int(s)};
        float len = lengthOf(int(s));
        int p = end == cand[s].a ? cand[s].b : cand[s].a;
        bool sure = false;
        while (len < 3 * scale) {
          int next = -1;
          if (liveAt(p, run.back(), next) != 1) break;
          sure = sure || cand[std::size_t(next)].sure;
          if (sure) break;
          run.push_back(next), len += lengthOf(next);
          p = cand[std::size_t(next)].a == p ? cand[std::size_t(next)].b : cand[std::size_t(next)].a;
        }
        if (!sure && len < 3 * scale) {
          for (int c : run) gone[std::size_t(c)] = 1;
          any = true;
          break;
        }
      }
    }
    if (!any) break;
  }

  // Corners: where a line ends, where more than two meet, and where one turns within a cell's length.
  auto otherEnd = [&](int c, int p) { return cand[std::size_t(c)].a == p ? cand[std::size_t(c)].b : cand[std::size_t(c)].a; };
  auto walk = [&](int p, int c) {
    const V3 from = m.v[std::size_t(p)];
    int q = otherEnd(c, p);
    for (int n = 0; n < 200 && (m.v[std::size_t(q)] - from).length() < scale; ++n) {
      int next = -1;
      if (liveAt(q, c, next) != 1) break;
      c = next, q = otherEnd(c, q);
      if (q == p) break;
    }
    return (m.v[std::size_t(q)] - from).normalized();
  };
  std::vector<char> corner(m.v.size(), 0);
  std::vector<std::pair<float, int>> turns;  // how far a line is from running straight on, and where
  for (std::size_t p = 0; p < m.v.size(); ++p) {
    if (start[p] == start[p + 1]) continue;
    int one = -1, two = -1;
    const int n = liveAt(int(p), -1, one);
    if (!n) continue;
    if (n != 2) {
      corner[p] = 1;
      continue;
    }
    liveAt(int(p), one, two);
    const float c = walk(int(p), one).dot(walk(int(p), two));
    if (c > -0.76f) turns.push_back({c, int(p)});  // turns by more than about 40 degrees
  }
  // Of several turning points within a cell of each other the sharpest is the corner; the rest run on.
  std::sort(turns.begin(), turns.end(), [](auto& x, auto& y) { return x.first != y.first ? x.first > y.first : x.second < y.second; });
  for (auto& [c0, p] : turns) {
    bool alone = true;
    for (int i = start[std::size_t(p)]; i < start[std::size_t(p) + 1] && alone; ++i) {
      int c = at[std::size_t(i)], q = p;
      if (gone[std::size_t(c)]) continue;
      for (int n = 0; n < 200; ++n) {
        q = otherEnd(c, q);
        if (q == p || (m.v[std::size_t(q)] - m.v[std::size_t(p)]).length() > scale) break;
        if (corner[std::size_t(q)]) {
          alone = false;
          break;
        }
        int next = -1;
        if (liveAt(q, c, next) != 1) break;
        c = next;
      }
    }
    corner[std::size_t(p)] = alone;
  }
  std::vector<int> chain(cand.size(), -1);
  int chains = 0;
  for (std::size_t s = 0; s < cand.size(); ++s) {
    if (gone[s] || chain[s] >= 0) continue;
    chain[s] = chains;
    for (int end : {cand[s].a, cand[s].b}) {
      int c = int(s), p = end;
      while (!corner[std::size_t(p)]) {
        int next = -1;
        if (liveAt(p, c, next) != 1 || chain[std::size_t(next)] >= 0) break;
        chain[std::size_t(next)] = chains;
        c = next, p = otherEnd(c, p);
      }
    }
    ++chains;
  }
  for (std::size_t s = 0; s < cand.size(); ++s)
    if (!gone[s]) seg.push_back({m.v[std::size_t(cand[s].a)], m.v[std::size_t(cand[s].b)], cand[s].a, cand[s].b, chain[s], cand[s].rim, cand[s].crease});
  for (std::size_t p = 0; p < m.v.size(); ++p)
    if (corner[p]) corners.push_back({int(p), m.v[p]});
  index();
}

std::uint64_t KeptLines::cellOf(const V3& p, int dx, int dy, int dz) const {
  const std::int64_t x = std::int64_t(std::floor((p.x - lo_.x) / cell_)) + dx + 8, y = std::int64_t(std::floor((p.y - lo_.y) / cell_)) + dy + 8,
                     z = std::int64_t(std::floor((p.z - lo_.z) / cell_)) + dz + 8;
  return std::uint64_t((x & 0x1fffff) | ((y & 0x1fffff) << 21) | ((z & 0x1fffff) << 42));
}

void KeptLines::index() {
  head_ = IntMap(seg.size() * 2);
  for (std::size_t s = 0; s < seg.size(); ++s) {
    const V3 d = seg[s].b - seg[s].a;
    const int steps = 1 + int(d.length() / cell_ * 4);
    std::uint64_t last = ~0ull;
    for (int i = 0; i <= steps; ++i) {
      const std::uint64_t c = cellOf(seg[s].a + d * (float(i) / float(steps)));
      if (c == last) continue;
      last = c;
      int& h = head_.at(c, -1);
      next_.push_back({int(s), h});
      h = int(next_.size()) - 1;
    }
  }
}

KeptLines::Near KeptLines::nearest(const V3& p, int chain, bool rimOnly) const {
  Near best;
  best.dist2 = cell_ * cell_;
  if (seg.empty()) return best;
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy)
      for (int dz = -1; dz <= 1; ++dz) {
        const int* h = const_cast<IntMap&>(head_).find(cellOf(p, dx, dy, dz));
        for (int i = h ? *h : -1; i >= 0; i = next_[std::size_t(i)].second) {
          const Seg& s = seg[std::size_t(next_[std::size_t(i)].first)];
          if ((chain >= 0 && s.chain != chain) || (rimOnly && !s.rim)) continue;
          const V3 q = onSegment(p, s.a, s.b);
          const float d = (q - p).length2();
          if (d < best.dist2) best = {next_[std::size_t(i)].first, q, d};
        }
      }
  return best;
}

}  // namespace ak::sculpt
