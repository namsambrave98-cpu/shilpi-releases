#include "topo.hpp"

#include <algorithm>
#include <cmath>

namespace ak::sculpt {

void Topo::load(const TriMesh& m) {
  v = m.v, t = m.t;
  mask = m.mask;
  mask.resize(v.size(), 0);
  mate = m.mate;
  mate.resize(t.size(), -1);
  group = m.group, crease = m.crease;
  group.resize(t.size(), 0), crease.resize(t.size(), 0);
  rebuildFans();
}

void Topo::rebuildFans() {
  fans_.assign(v.size(), {});
  freeFaces_.clear(), freePoints_.clear();
  live_ = 0;
  for (std::size_t i = 0; i < t.size(); ++i) {
    if (!alive(int(i))) {
      freeFaces_.push_back(int(i));
      continue;
    }
    ++live_;
    for (int k : t[i]) ++fans_[std::size_t(k)].n;
  }
  // Spare places in the lists save moving them later; in very large meshes they cost too much.
  const int spare = v.size() > 1500000 ? 0 : 2, least = spare ? 8 : 0;
  std::uint32_t at = 0;
  for (std::size_t p = 0; p < v.size(); ++p) {
    Fan& f = fans_[p];
    if (!f.n) freePoints_.push_back(int(p));
    f.off = at, f.cap = std::uint16_t(std::max(least, f.n + spare)), f.n = 0;
    at += f.cap;
  }
  pool_.assign(at, 0);
  for (std::size_t i = 0; i < t.size(); ++i)
    if (alive(int(i)))
      for (int k : t[i]) {
        Fan& f = fans_[std::size_t(k)];
        pool_[f.off + f.n++] = int(i);
      }
}

void Topo::room(std::size_t points, std::size_t faces) {
  while (t.size() < faces) t.push_back({-1, -1, -1}), mate.push_back(-1), group.push_back(0), crease.push_back(0), freeFaces_.push_back(int(t.size()) - 1);
  while (v.size() < points) {
    freePoints_.push_back(int(v.size()));
    v.push_back({}), mask.push_back(0), fans_.push_back({std::uint32_t(pool_.size()), 0, 8});
    pool_.resize(pool_.size() + 8);
  }
}

void Topo::cut(std::size_t points, std::size_t faces) {
  while (t.size() > faces && !alive(int(t.size()) - 1)) t.pop_back(), mate.pop_back(), group.pop_back(), crease.pop_back();
  while (v.size() > points && !fans_.back().n) v.pop_back(), mask.pop_back(), fans_.pop_back();
  std::erase_if(freeFaces_, [&](int f) { return std::size_t(f) >= t.size(); });
  std::erase_if(freePoints_, [&](int p) { return std::size_t(p) >= v.size(); });
}

TriMesh Topo::store(std::vector<int>* newPoint) const {
  TriMesh m;
  std::vector<int> now(v.size(), -1), face(t.size(), -1);
  m.t.reserve(live_);
  bool anyMask = false, anyMate = false, anyGroup = false, anyCrease = false;
  for (std::size_t p = 0; p < v.size(); ++p)
    if (fans_[p].n) {
      now[p] = int(m.v.size());
      m.v.push_back(v[p]);
      m.mask.push_back(mask[p]);
      anyMask = anyMask || mask[p] > 0;
    }
  for (std::size_t i = 0; i < t.size(); ++i)
    if (alive(int(i))) {
      face[i] = int(m.t.size());
      m.t.push_back({now[std::size_t(t[i][0])], now[std::size_t(t[i][1])], now[std::size_t(t[i][2])]});
    }
  m.mate.reserve(m.t.size());
  for (std::size_t i = 0; i < t.size(); ++i)
    if (alive(int(i))) {
      m.mate.push_back(mate[i] >= 0 ? face[std::size_t(mate[i])] : -1);
      m.group.push_back(group[i]), m.crease.push_back(crease[i]);
      anyMate = anyMate || mate[i] >= 0, anyGroup = anyGroup || group[i], anyCrease = anyCrease || crease[i];
    }
  if (!anyMask) m.mask.clear();
  if (!anyMate) m.mate.clear();
  if (!anyGroup) m.group.clear();
  if (!anyCrease) m.crease.clear();
  if (newPoint) *newPoint = std::move(now);
  return m;
}

void Topo::add(int p, int face) {
  Fan& f = fans_[std::size_t(p)];
  if (f.n == f.cap) {
    const std::uint16_t cap = std::uint16_t(std::min(65535, std::max(8, int(f.cap) * 2)));
    const std::uint32_t off = std::uint32_t(pool_.size());
    pool_.resize(pool_.size() + cap);
    std::copy_n(pool_.begin() + f.off, f.n, pool_.begin() + off);
    f.off = off, f.cap = cap;
  }
  if (f.n < f.cap) pool_[f.off + f.n++] = face;
}

void Topo::remove(int p, int face) {
  Fan& f = fans_[std::size_t(p)];
  for (std::uint16_t i = 0; i < f.n; ++i)
    if (pool_[f.off + i] == face) {
      pool_[f.off + i] = pool_[f.off + --f.n];
      break;
    }
  if (!f.n) freePoints_.push_back(p);
}

void Topo::put(int f, const Tri& x, int m, std::uint16_t g, std::uint8_t c) {
  while (std::size_t(f) >= t.size()) t.push_back({-1, -1, -1}), mate.push_back(-1), group.push_back(0), crease.push_back(0), freeFaces_.push_back(int(t.size()) - 1);
  if (alive(f)) {
    for (int k : t[std::size_t(f)]) remove(k, f);
    --live_;
  }
  t[std::size_t(f)] = x, mate[std::size_t(f)] = m, group[std::size_t(f)] = g, crease[std::size_t(f)] = c;
  if (alive(f)) {
    for (int k : x) add(k, f);
    ++live_;
  } else {
    freeFaces_.push_back(f);
  }
}

int Topo::newFace(const Tri& x, int from) {
  int f;
  while (!freeFaces_.empty() && alive(freeFaces_.back())) freeFaces_.pop_back();
  if (!freeFaces_.empty()) {
    f = freeFaces_.back();
    freeFaces_.pop_back();
    if (hooks) hooks->face(f);
    t[std::size_t(f)] = x, mate[std::size_t(f)] = -1;
  } else {
    f = int(t.size());
    t.push_back(x), mate.push_back(-1), group.push_back(0), crease.push_back(0);
  }
  group[std::size_t(f)] = from >= 0 ? group[std::size_t(from)] : std::uint16_t(0), crease[std::size_t(f)] = 0;
  for (int k : x) add(k, f);
  ++live_;
  if (hooks) hooks->born(f, from);
  return f;
}

void Topo::kill(int f) {
  if (hooks) hooks->face(f), hooks->died(f);
  unmate(f);
  for (int k : t[std::size_t(f)]) remove(k, f);
  t[std::size_t(f)] = {-1, -1, -1};
  freeFaces_.push_back(f);
  --live_;
}

void Topo::unmate(int f) {
  const int g = mate[std::size_t(f)];
  if (g < 0) return;
  if (hooks) hooks->face(f), hooks->face(g);
  mate[std::size_t(f)] = mate[std::size_t(g)] = -1;
}

bool Topo::creasedEdge(int a, int b) const {
  for (int f : fan(a)) {
    const Tri& x = t[std::size_t(f)];
    for (int k = 0; k < 3; ++k)
      if (((x[k] == a && x[(k + 1) % 3] == b) || (x[k] == b && x[(k + 1) % 3] == a)) && creased(f, k)) return true;
  }
  return false;
}

void Topo::setCrease(int a, int b, bool on) {
  for (int f : fan(a)) {
    const Tri& x = t[std::size_t(f)];
    for (int k = 0; k < 3; ++k) {
      if (!((x[k] == a && x[(k + 1) % 3] == b) || (x[k] == b && x[(k + 1) % 3] == a)) || creased(f, k) == on) continue;
      if (hooks) hooks->face(f);
      crease[std::size_t(f)] ^= std::uint8_t(1 << k);
    }
  }
}

int Topo::facesOn(int a, int b, int out[2]) const {
  int n = 0;
  for (int f : fan(a))
    if (holds(t[std::size_t(f)], b)) {
      if (n < 2) out[n] = f;
      ++n;
    }
  return n;
}

bool Topo::onBorder(int p) const {
  int out[2];
  for (int f : fan(p))
    for (int k : t[std::size_t(f)])
      if (k != p && facesOn(p, k, out) == 1) return true;
  return false;
}

void Topo::ring(int p, std::vector<int>& out) const {
  out.clear();
  for (int f : fan(p))
    for (int k : t[std::size_t(f)])
      if (k != p) out.push_back(k);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

int Topo::split(int a, int b, const V3& where) {
  int on[2];
  const int n = facesOn(a, b, on);
  if (n < 1 || n > 2) return -1;
  int m;
  while (!freePoints_.empty() && fans_[std::size_t(freePoints_.back())].n) freePoints_.pop_back();
  if (!freePoints_.empty()) {
    m = freePoints_.back();
    freePoints_.pop_back();
    if (hooks) hooks->vert(m);
    v[std::size_t(m)] = where;
  } else {
    m = int(v.size());
    v.push_back(where), mask.push_back(0), fans_.push_back({std::uint32_t(pool_.size()), 0, 8});
    pool_.resize(pool_.size() + 8);
  }
  mask[std::size_t(m)] = (mask[std::size_t(a)] + mask[std::size_t(b)]) / 2;
  if (hooks) hooks->bornVert(m);
  for (int i = 0; i < n; ++i) {
    const int f = on[i];
    if (hooks) hooks->face(f);
    unmate(f);
    const Tri was = t[std::size_t(f)];
    Tri keep = was, other = was;
    for (int k = 0; k < 3; ++k) {
      if (keep[k] == b) keep[k] = m;
      if (other[k] == a) other[k] = m;
    }
    std::uint8_t kept = crease[std::size_t(f)];
    for (int k = 0; k < 3; ++k)  // the side that is new runs from the new point to the far corner
      if (was[k] != a && was[k] != b) {
        const int toB = was[(k + 1) % 3] == b ? k : (k + 2) % 3, toA = was[(k + 1) % 3] == a ? k : (k + 2) % 3;
        crease[std::size_t(f)] = std::uint8_t(kept & ~(1 << toB));
        kept = std::uint8_t(kept & ~(1 << toA));
        break;
      }
    t[std::size_t(f)] = keep;
    remove(b, f);
    add(m, f);
    const int made = newFace(other, f);
    crease[std::size_t(made)] = kept;
  }
  return m;
}

bool Topo::linked(int a, int b) {
  int on[2];
  const int n = facesOn(a, b, on);
  if (n < 1 || n > 2) return false;
  ring(a, ra_), ring(b, rb_);
  int common = 0;
  for (std::size_t i = 0, j = 0; i < ra_.size() && j < rb_.size();) {
    if (ra_[i] < rb_[j]) ++i;
    else if (rb_[j] < ra_[i]) ++j;
    else ++common, ++i, ++j;
  }
  if (common != n) return false;
  if (ra_.size() + rb_.size() > 26) return false;
  return !(n == 2 && ra_.size() <= 3 && rb_.size() <= 3);  // a tetrahedron would fold flat
}

bool Topo::mayCollapse(int a, int b, const V3& to, float longest2) {
  if (!linked(a, b)) return false;
  for (int end : {a, b})
    for (int f : fan(end)) {
      const Tri& x = t[std::size_t(f)];
      if (holds(x, a) && holds(x, b)) continue;
      V3 p[3];
      for (int k = 0; k < 3; ++k) p[k] = x[k] == end ? to : v[std::size_t(x[k])];
      if (longest2 > 0)
        for (int k = 0; k < 3; ++k)
          if (x[k] == end && ((p[(k + 1) % 3] - to).length2() > longest2 || (p[(k + 2) % 3] - to).length2() > longest2)) return false;
      const V3 before = normal(f), after = (p[1] - p[0]).cross(p[2] - p[0]);
      if (before.dot(after) < 0.2f * before.length() * after.length()) return false;
      if (after.length2() == 0 && before.length2() > 0) return false;
    }
  return true;
}

void Topo::collapse(int a, int b, const V3& to) {
  int on[2];
  const int n = facesOn(a, b, on);
  if (hooks) hooks->vert(a), hooks->vert(b);
  int far[2] = {-1, -1};
  for (int i = 0; i < std::min(n, 2); ++i) {
    const int c = third(t[std::size_t(on[i])], a, b);
    if (crease[std::size_t(on[i])] && (creasedEdge(a, c) || creasedEdge(b, c))) far[i] = c;
    kill(on[i]);
  }
  std::vector<int> move(fan(b).begin(), fan(b).end());
  for (int f : move) {
    if (hooks) hooks->face(f);
    unmate(f);
    for (int& k : t[std::size_t(f)])
      if (k == b) k = a;
    remove(b, f);
    add(a, f);
    if (hooks) hooks->born(f, f);
  }
  for (int c : far)
    if (c >= 0) setCrease(a, c, true);
  mask[std::size_t(a)] = std::max(mask[std::size_t(a)], mask[std::size_t(b)]);
  v[std::size_t(a)] = to;
}

bool Topo::flip(int a, int b, bool anyShape) {
  int on[2];
  if (facesOn(a, b, on) != 2) return false;
  int f = on[0], g = on[1];
  if (!runs(t[std::size_t(f)], a, b)) std::swap(f, g);
  if (!runs(t[std::size_t(f)], a, b) || !runs(t[std::size_t(g)], b, a)) return false;
  const int c = third(t[std::size_t(f)], a, b), d = third(t[std::size_t(g)], a, b);
  if (c == d) return false;
  int tmp[2];
  if (facesOn(c, d, tmp)) return false;
  const V3 before = (normal(f) + normal(g)).normalized() * 2;
  const V3 n1 = (v[std::size_t(d)] - v[std::size_t(a)]).cross(v[std::size_t(c)] - v[std::size_t(a)]);
  const V3 n2 = (v[std::size_t(c)] - v[std::size_t(b)]).cross(v[std::size_t(d)] - v[std::size_t(b)]);
  if (!anyShape)
    if (n1.normalized().dot(before) <= 0.3f || n2.normalized().dot(before) <= 0.3f) return false;
  if (creasedEdge(a, b)) return false;
  const bool ad = creasedEdge(a, d), ca = creasedEdge(c, a), bc = creasedEdge(b, c), db = creasedEdge(d, b);
  if (hooks) hooks->face(f), hooks->face(g);
  unmate(f), unmate(g);
  crease[std::size_t(f)] = std::uint8_t(int(ad) | int(ca) << 2), crease[std::size_t(g)] = std::uint8_t(int(bc) | int(db) << 2);
  t[std::size_t(f)] = {a, d, c};
  t[std::size_t(g)] = {b, c, d};
  remove(b, f), add(d, f);
  remove(a, g), add(c, g);
  if (hooks) hooks->born(f, f), hooks->born(g, g);
  return true;
}

std::size_t turnFlat(TriMesh& m, std::size_t first) {
  Topo tp;
  tp.load(m);
  std::vector<std::uint64_t> todo;
  for (std::size_t f = first; f < tp.t.size(); ++f)
    for (int k = 0; k < 3; ++k) todo.push_back(edgeKey(tp.t[f][k], tp.t[f][(k + 1) % 3]));
  std::sort(todo.begin(), todo.end());
  todo.erase(std::unique(todo.begin(), todo.end()), todo.end());
  std::size_t did = 0;
  const std::size_t most = todo.size() * 40;
  for (std::size_t i = 0; i < todo.size() && i < most; ++i) {
    const int a = int(todo[i] >> 32), b = int(todo[i] & 0xffffffffu);
    int on[2];
    if (tp.facesOn(a, b, on) != 2 || std::size_t(on[0]) < first || std::size_t(on[1]) < first) continue;
    if (tp.group[std::size_t(on[0])] != tp.group[std::size_t(on[1])]) continue;
    const int c = third(tp.t[std::size_t(on[0])], a, b), d = third(tp.t[std::size_t(on[1])], a, b);
    const V3 A = tp.v[std::size_t(a)], B = tp.v[std::size_t(b)], C = tp.v[std::size_t(c)], D = tp.v[std::size_t(d)];
    // Flat: the two diagonals pass each other at next to no distance, and really cross.
    const V3 n = (B - A).cross(D - C);
    const float l = n.length(), size = std::max((B - A).length(), (D - C).length());
    if (l < 1e-9f * size * size || std::abs((C - A).dot(n)) / l > 2e-4f * size) continue;
    const V3 u = n / l;
    auto side = [&](const V3& p, const V3& q, const V3& r) { return (q - p).cross(r - p).dot(u); };
    const float sa = side(C, D, A), sb = side(C, D, B), sc = side(A, B, C), sd = side(A, B, D), none = 1e-5f * size * size;
    if (sa * sb >= 0 || (sc * sd > 0 && std::min(std::abs(sc), std::abs(sd)) > none)) continue;  // a corner may lie on the side itself
    // Turned when the angles across from it add up to more than half a circle.
    auto cosAt = [](const V3& p, const V3& q, const V3& r) { return (q - p).normalized().dot((r - p).normalized()); };
    const double at = std::acos(std::clamp(double(cosAt(C, A, B)), -1.0, 1.0)) + std::acos(std::clamp(double(cosAt(D, A, B)), -1.0, 1.0));
    if (at < 3.14159265 + 1e-3 || !tp.flip(a, b, true)) continue;
    ++did;
    for (auto [p, q] : {std::pair{a, c}, {c, b}, {b, d}, {d, a}}) todo.push_back(edgeKey(p, q));
  }
  if (did) {
    m.t = tp.t, m.mate = tp.mate;
    if (!m.group.empty()) m.group = tp.group;
    if (!m.crease.empty()) m.crease = tp.crease;
  }
  return did;
}

}  // namespace ak::sculpt
