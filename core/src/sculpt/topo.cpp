#include "topo.hpp"

#include <algorithm>

namespace ak::sculpt {

void Topo::load(const TriMesh& m) {
  v = m.v, t = m.t;
  mask = m.mask;
  mask.resize(v.size(), 0);
  mate = m.mate;
  mate.resize(t.size(), -1);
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
  std::uint32_t at = 0;
  for (std::size_t p = 0; p < v.size(); ++p) {
    Fan& f = fans_[p];
    if (!f.n) freePoints_.push_back(int(p));
    f.off = at, f.cap = std::uint16_t(std::max(8, f.n + 2)), f.n = 0;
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

TriMesh Topo::store(std::vector<int>* newPoint) const {
  TriMesh m;
  std::vector<int> now(v.size(), -1), face(t.size(), -1);
  m.t.reserve(live_);
  bool anyMask = false, anyMate = false;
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
      anyMate = anyMate || mate[i] >= 0;
    }
  if (!anyMask) m.mask.clear();
  if (!anyMate) m.mate.clear();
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

void Topo::put(int f, const Tri& x, int m) {
  while (std::size_t(f) >= t.size()) t.push_back({-1, -1, -1}), mate.push_back(-1), freeFaces_.push_back(int(t.size()) - 1);
  if (alive(f)) {
    for (int k : t[std::size_t(f)]) remove(k, f);
    --live_;
  }
  t[std::size_t(f)] = x, mate[std::size_t(f)] = m;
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
    t.push_back(x), mate.push_back(-1);
  }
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
    t[std::size_t(f)] = keep;
    remove(b, f);
    add(m, f);
    newFace(other, f);
  }
  return m;
}

bool Topo::mayCollapse(int a, int b, const V3& to, float longest2) {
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
  if (n == 2 && ra_.size() <= 3 && rb_.size() <= 3) return false;  // a tetrahedron would fold flat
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
  for (int i = 0; i < std::min(n, 2); ++i) kill(on[i]);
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
  mask[std::size_t(a)] = std::max(mask[std::size_t(a)], mask[std::size_t(b)]);
  v[std::size_t(a)] = to;
}

bool Topo::flip(int a, int b) {
  int on[2];
  if (facesOn(a, b, on) != 2) return false;
  int f = on[0], g = on[1];
  if (!runs(t[std::size_t(f)], a, b)) std::swap(f, g);
  if (!runs(t[std::size_t(f)], a, b) || !runs(t[std::size_t(g)], b, a)) return false;
  const int c = third(t[std::size_t(f)], a, b), d = third(t[std::size_t(g)], a, b);
  if (c == d) return false;
  int tmp[2];
  if (facesOn(c, d, tmp)) return false;
  const V3 before = normal(f).normalized() + normal(g).normalized();
  const V3 n1 = (v[std::size_t(d)] - v[std::size_t(a)]).cross(v[std::size_t(c)] - v[std::size_t(a)]);
  const V3 n2 = (v[std::size_t(c)] - v[std::size_t(b)]).cross(v[std::size_t(d)] - v[std::size_t(b)]);
  if (n1.normalized().dot(before) <= 0.3f || n2.normalized().dot(before) <= 0.3f) return false;
  if (hooks) hooks->face(f), hooks->face(g);
  unmate(f), unmate(g);
  t[std::size_t(f)] = {a, d, c};
  t[std::size_t(g)] = {b, c, d};
  remove(b, f), add(d, f);
  remove(a, g), add(c, g);
  if (hooks) hooks->born(f, f), hooks->born(g, g);
  return true;
}

}  // namespace ak::sculpt
