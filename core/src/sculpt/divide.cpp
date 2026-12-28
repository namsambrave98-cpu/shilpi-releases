// Dividing a mesh, and the levels made that way (levels.hpp).
#include "levels.hpp"

#include <cmath>
#include <stdexcept>

namespace ak::sculpt {

Division::Division(const TriMesh& m) : m_(m), nv_(m.v.size()), at_(m), side_(m.t.size()) {
  // The sides of each point's faces that lead to a later point, in order: that numbers the edges, and
  // every point can be done by itself.
  auto round = [&](std::size_t v, std::vector<std::pair<int, int>>& out) {  // other end, face * 3 + side
    out.clear();
    for (const int* f = at_.begin(int(v)); f != at_.end(int(v)); ++f) {
      const Tri& t = m.t[std::size_t(*f)];
      for (int k = 0; k < 3; ++k) {
        if (t[k] == int(v) && t[(k + 1) % 3] > int(v)) out.push_back({t[(k + 1) % 3], *f * 3 + k});
        if (t[(k + 1) % 3] == int(v) && t[k] > int(v)) out.push_back({t[k], *f * 3 + k});
      }
    }
    std::sort(out.begin(), out.end());
  };
  std::vector<int> first(nv_ + 1, 0);
  parallelFor(nv_, 10000, [&](std::size_t from, std::size_t to) {
    std::vector<std::pair<int, int>> r;
    for (std::size_t v = from; v < to; ++v) {
      round(v, r);
      int n = 0;
      for (std::size_t i = 0; i < r.size(); ++i) n += i == 0 || r[i].first != r[i - 1].first;
      first[v + 1] = n;
    }
  });
  for (std::size_t v = 0; v < nv_; ++v) first[v + 1] += first[v];
  edge_.resize(std::size_t(first[nv_]));
  parallelFor(nv_, 10000, [&](std::size_t from, std::size_t to) {
    std::vector<std::pair<int, int>> r;
    for (std::size_t v = from; v < to; ++v) {
      round(v, r);
      int at = first[v] - 1;
      for (std::size_t i = 0; i < r.size(); ++i) {
        const int f = r[i].second / 3, k = r[i].second % 3;
        if (i == 0 || r[i].first != r[i - 1].first) {
          Edge& e = edge_[std::size_t(++at)];
          e.a = int(v), e.b = r[i].first, e.f = f, e.g = -1, e.open = e.hard = true;
        } else {
          Edge& e = edge_[std::size_t(at)];
          e.open = false;
          e.hard = e.g >= 0;  // more than two faces: held like an open side
          if (e.g < 0) e.g = f;
        }
        side_[std::size_t(f)][std::size_t(k)] = at;
      }
      for (int e = first[v]; e < first[v + 1]; ++e) {
        Edge& E = edge_[std::size_t(e)];
        for (int f : {E.f, E.g})
          for (int k = 0; f >= 0 && k < 3; ++k)
            if (side_[std::size_t(f)][std::size_t(k)] == e && m.creased(std::size_t(f), k)) E.hard = true;
      }
    }
  });
}

int Division::far(int f) const {
  const int g = std::size_t(f) < m_.mate.size() ? m_.mate[std::size_t(f)] : -1;
  if (g < 0) return -1;
  for (int k : m_.t[std::size_t(g)])
    if (!holds(m_.t[std::size_t(f)], k)) return k;
  return -1;
}

std::vector<V3> Division::place(const std::vector<V3>& v, bool smooth) const {
  std::vector<V3> out(points());
  const bool quads = !m_.mate.empty();
  parallelFor(edge_.size(), 20000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const Edge& e = edge_[i];
      const V3 a = v[std::size_t(e.a)], b = v[std::size_t(e.b)];
      V3& p = out[nv_ + i];
      const int c = third(m_.t[std::size_t(e.f)], e.a, e.b);
      if (quads && e.g >= 0 && m_.mate[std::size_t(e.f)] == e.g) {  // across a quad: its middle
        p = (a + b + v[std::size_t(c)] + v[std::size_t(third(m_.t[std::size_t(e.g)], e.a, e.b))]) * 0.25f;
        continue;
      }
      if (!smooth || e.hard) {
        p = (a + b) * 0.5f;
        continue;
      }
      p = (a + b) * 0.375f;
      for (int f : {e.f, e.g}) {
        const V3 o = v[std::size_t(third(m_.t[std::size_t(f)], e.a, e.b))];
        const int q = quads ? far(f) : -1;
        p += q >= 0 ? (o + v[std::size_t(q)]) * 0.0625f : o * 0.125f;
      }
    }
  });
  parallelFor(nv_, 10000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const V3 p = v[i];
      out[i] = p;
      if (!smooth) continue;
      V3 round, hard, across;
      int n = 0, hards = 0, whole = 0, faces = 0;
      for (const int* f = at_.begin(int(i)); f != at_.end(int(i)); ++f) {
        const Tri& t = m_.t[std::size_t(*f)];
        const int k = t[0] == int(i) ? 0 : t[1] == int(i) ? 1 : 2;
        const Edge &e = edge_[std::size_t(side_[std::size_t(*f)][std::size_t(k)])], &in = edge_[std::size_t(side_[std::size_t(*f)][std::size_t((k + 2) % 3)])];
        const int next = t[(k + 1) % 3], prev = t[(k + 2) % 3];
        ++faces;
        const int g = quads ? m_.mate[std::size_t(*f)] : -1;
        whole += g >= 0;
        if (g >= 0 && e.f != e.g && ((e.f == *f && e.g == g) || (e.g == *f && e.f == g))) across += v[std::size_t(next)];  // the diagonal, met once
        else round += v[std::size_t(next)], ++n;
        if (g >= 0 && !holds(m_.t[std::size_t(g)], int(i))) {
          const int q = far(*f);
          if (q >= 0) across += v[std::size_t(q)];
        }
        if (e.hard) hard += v[std::size_t(next)], ++hards;
        if (in.open) hard += v[std::size_t(prev)], ++hards;
      }
      if (hards == 2) out[i] = p * 0.75f + hard * 0.125f;
      else if (hards < 2 && n > 2) {
        const float N = float(n);
        if (whole == faces) {
          out[i] = p * (1 - 1.75f / N) + round * (1.5f / (N * N)) + across * (0.25f / (N * N));
        } else {
          const float beta = n == 3 ? 3.0f / 16 : 3.0f / (8 * N);
          out[i] = p * (1 - N * beta) + round * beta;
        }
      }
    }
  });
  return out;
}

std::vector<float> Division::mask(const std::vector<float>& was) const {
  std::vector<float> out;
  if (was.empty()) return out;
  out = was;
  out.resize(points(), 0);
  for (std::size_t i = 0; i < edge_.size(); ++i) out[nv_ + i] = (out[std::size_t(edge_[i].a)] + out[std::size_t(edge_[i].b)]) / 2;
  return out;
}

void Division::faces(TriMesh& out) const {
  const std::size_t n = m_.t.size();
  std::vector<Tri> t(n * 4);
  std::vector<int> mate(m_.mate.empty() ? 0 : n * 4, -1);
  std::vector<std::uint16_t> group(m_.group.empty() ? 0 : n * 4);
  std::vector<std::uint8_t> crease(m_.crease.empty() ? 0 : n * 4);
  parallelFor(n, 20000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const Tri f = m_.t[i];
      const int ab = int(nv_) + side_[i][0], bc = int(nv_) + side_[i][1], ca = int(nv_) + side_[i][2];
      t[i * 4] = {f[0], ab, ca}, t[i * 4 + 1] = {ab, f[1], bc}, t[i * 4 + 2] = {ca, bc, f[2]}, t[i * 4 + 3] = {ab, bc, ca};
      if (!group.empty())
        for (std::size_t k = 0; k < 4; ++k) group[i * 4 + k] = m_.group[i];
      if (!crease.empty()) {
        const int c = m_.crease[i];
        crease[i * 4] = std::uint8_t(c & 5), crease[i * 4 + 1] = std::uint8_t(c & 3), crease[i * 4 + 2] = std::uint8_t(c & 6), crease[i * 4 + 3] = 0;
      }
      if (mate.empty() || m_.mate[i] < 0) continue;
      const std::size_t j = std::size_t(m_.mate[i]);
      for (int k = 0; k < 3; ++k) {
        // The corner off the diagonal goes with the middle; the two on it with the other half's.
        if (!holds(m_.t[j], f[k])) {
          mate[i * 4 + std::size_t(k)] = int(i * 4 + 3), mate[i * 4 + 3] = int(i * 4) + k;
          continue;
        }
        for (int q = 0; q < 3; ++q)
          if (m_.t[j][q] == f[k]) mate[i * 4 + std::size_t(k)] = int(j * 4) + q;
      }
    }
  });
  out.t = std::move(t), out.mate = std::move(mate), out.group = std::move(group), out.crease = std::move(crease);
}

void divide(TriMesh& m, bool smooth) {
  m.fit();
  const Division d(m);
  TriMesh out;
  out.v = d.place(m.v, smooth);
  out.mask = d.mask(m.mask);
  d.faces(out);
  m = std::move(out);
}

void undivide(TriMesh& m) {
  const std::size_t n = m.t.size() / 4;
  std::vector<int> mate(m.mate.empty() ? 0 : n, -1);
  for (std::size_t i = 0; i < n; ++i) {
    m.t[i] = {m.t[i * 4][0], m.t[i * 4 + 1][1], m.t[i * 4 + 2][2]};
    if (!mate.empty())
      for (std::size_t k = 0; k < 3; ++k)
        if (const int g = m.mate[i * 4 + k]; g >= 0 && std::size_t(g) / 4 != i) mate[i] = g / 4;
    if (!m.group.empty()) m.group[i] = m.group[i * 4 + 3];
    if (!m.crease.empty()) m.crease[i] = std::uint8_t((m.crease[i * 4] & 1) | (m.crease[i * 4 + 1] & 2) | (m.crease[i * 4 + 2] & 4));
  }
  m.t.resize(n), m.mate = std::move(mate);
  m.t.shrink_to_fit();
  if (!m.group.empty()) m.group.resize(n), m.group.shrink_to_fit();
  if (!m.crease.empty()) m.crease.resize(n), m.crease.shrink_to_fit();
}

// ---- levels --------------------------------------------------------------------------------------

std::size_t Levels::Above::bytes() const {
  return (v.size() + base.size()) * sizeof(V3) + (mask.size() + baseMask.size()) * 4 + (group.size() + baseGroup.size()) * 2 + crease.size() + baseCrease.size();
}
std::size_t Levels::bytes() const {
  std::size_t n = 0;
  for (auto& b : below) n += (b.v.size() + b.arrive.size()) * sizeof(V3);
  for (auto& a : above) n += a.bytes();
  return n;
}

void Levels::entered(const TriMesh& m) {
  if (below.empty()) return;
  Below& b = below.back();
  b.arrive.assign(m.v.begin(), m.v.begin() + std::ptrdiff_t(b.v.size()));
}

void Levels::divide(TriMesh& m, bool smooth) {
  if (!above.empty()) throw std::runtime_error("go to the highest level first");
  Below b;
  b.smooth = smooth;
  b.v = m.v;
  sculpt::divide(m, smooth);
  below.push_back(std::move(b));
  entered(m);
}

Levels::Below Levels::down(TriMesh& m) {
  if (below.empty()) return {};
  Below b = std::move(below.back()), used;
  below.pop_back();
  Above a;
  a.smooth = b.smooth;
  const std::size_t n = b.v.size();
  if (!std::equal(b.arrive.begin(), b.arrive.end(), m.v.begin())) used = b;
  std::vector<V3> v = std::move(b.v);
  for (std::size_t i = 0; i < n; ++i)
    if (!(m.v[i] == b.arrive[i])) v[i] += m.v[i] - b.arrive[i];
  a.v = std::move(m.v), a.base = v;
  a.mask = m.mask, a.group = m.group, a.crease = m.crease;
  if (!m.mask.empty()) m.mask.resize(n), m.mask.shrink_to_fit();
  undivide(m);
  m.v = std::move(v);
  a.baseMask = m.mask, a.baseGroup = m.group, a.baseCrease = m.crease;
  above.push_back(std::move(a));
  return used;
}

namespace {

// A direction in the surface at each point besides the normal: towards one neighbour.
std::vector<int> someNeighbour(const TriMesh& m) {
  std::vector<int> to(m.v.size(), -1);
  for (auto& f : m.t)
    for (int k = 0; k < 3; ++k) to[std::size_t(f[k])] = f[(k + 1) % 3];
  return to;
}

struct Frame3 {
  V3 n, u, w;
  Frame3(const V3& normal, const V3& along) : n(normal) {
    u = (along - n * along.dot(n)).normalized();
    if (u.length2() == 0) u = (std::abs(n.x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0}).cross(n).normalized();
    w = n.cross(u);
  }
};

}  // namespace

Levels::Above Levels::up(TriMesh& m) {
  if (above.empty()) return {};
  Above a = std::move(above.back()), used;
  above.pop_back();
  m.fit();
  const bool same = m.v == a.base && m.mask == a.baseMask && m.group == a.baseGroup && m.crease == a.baseCrease;
  if (!same) used = a;
  const Division d(m);
  TriMesh next;
  d.faces(next);
  // Where the coarse level's points are as they were left, the fine ones are too.
  if (m.v == a.base) {
    next.v = std::move(a.v);
  } else {
    TriMesh was;
    was.t = std::move(next.t);
    was.v = d.place(a.base, a.smooth);
    const auto n0 = vertexNormals(was);
    next.v = d.place(m.v, a.smooth);
    next.t = std::move(was.t);
    const auto n1 = vertexNormals(next);
    const auto to = someNeighbour(next);
    std::vector<V3> v(next.v.size());
    parallelFor(v.size(), 10000, [&](std::size_t from, std::size_t until) {
      for (std::size_t i = from; i < until; ++i) {
        const int k = to[i];
        const V3 p0 = was.v[i], p1 = next.v[i];
        if (p0 == p1 && n0[i] == n1[i] && (k < 0 || was.v[std::size_t(k)] == next.v[std::size_t(k)])) {
          v[i] = a.v[i];
          continue;
        }
        const V3 off = a.v[i] - p0;
        if (k < 0) {
          v[i] = p1 + off;
          continue;
        }
        const Frame3 f0(n0[i], was.v[std::size_t(k)] - p0), f1(n1[i], next.v[std::size_t(k)] - p1);
        v[i] = p1 + f1.n * off.dot(f0.n) + f1.u * off.dot(f0.u) + f1.w * off.dot(f0.w);
      }
    });
    next.v = std::move(v);
  }
  // What was marked on the fine level stays marked, but for what has changed below it since.
  if (m.mask == a.baseMask) {
    next.mask = std::move(a.mask);
  } else {
    next.mask = d.mask(m.mask);
    next.mask.resize(next.v.size(), 0);
    auto was = d.mask(a.baseMask);
    was.resize(next.v.size(), 0), a.mask.resize(next.v.size(), 0);
    for (std::size_t i = 0; i < next.mask.size(); ++i) next.mask[i] = std::clamp(next.mask[i] + a.mask[i] - was[i], 0.0f, 1.0f);
  }
  if (!a.group.empty() || !next.group.empty()) {
    a.group.resize(next.t.size(), 0), a.baseGroup.resize(m.t.size(), 0);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      if (m.groupAt(i) != a.baseGroup[i])
        for (std::size_t k = 0; k < 4; ++k) a.group[i * 4 + k] = std::uint16_t(m.groupAt(i));
    next.group = std::move(a.group);
  }
  if (!a.crease.empty() || !next.crease.empty()) {
    a.crease.resize(next.t.size(), 0), a.baseCrease.resize(m.t.size(), 0), next.crease.resize(next.t.size(), 0);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      if ((i < m.crease.size() ? m.crease[i] : 0) != a.baseCrease[i])
        for (std::size_t k = 0; k < 4; ++k) a.crease[i * 4 + k] = next.crease[i * 4 + k];
    next.crease = std::move(a.crease);
  }
  Below b;
  b.smooth = a.smooth;
  b.v = std::move(m.v);
  m = std::move(next);
  below.push_back(std::move(b));
  entered(m);
  return used;
}

}  // namespace ak::sculpt
