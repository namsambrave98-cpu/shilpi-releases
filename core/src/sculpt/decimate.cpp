// Decimation: edges are taken out one by one, the one that changes the form least first
// (Garland and Heckbert's quadric error).
#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

namespace ak::sculpt {
namespace {

struct D3 {
  double x, y, z;
};
D3 d3(const V3& v) { return {v.x, v.y, v.z}; }
D3 operator-(const D3& a, const D3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 cross(const D3& a, const D3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double dot(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The sum of squared distances to a set of planes: x'Ax + 2b'x + c.
struct Quadric {
  double a00 = 0, a01 = 0, a02 = 0, a11 = 0, a12 = 0, a22 = 0, b0 = 0, b1 = 0, b2 = 0, c = 0;
  void plane(const D3& n, double d, double w) {
    a00 += w * n.x * n.x, a01 += w * n.x * n.y, a02 += w * n.x * n.z, a11 += w * n.y * n.y, a12 += w * n.y * n.z, a22 += w * n.z * n.z;
    b0 += w * n.x * d, b1 += w * n.y * d, b2 += w * n.z * d, c += w * d * d;
  }
  void add(const Quadric& o) {
    a00 += o.a00, a01 += o.a01, a02 += o.a02, a11 += o.a11, a12 += o.a12, a22 += o.a22, b0 += o.b0, b1 += o.b1, b2 += o.b2, c += o.c;
  }
  double at(const D3& p) const {
    return a00 * p.x * p.x + 2 * a01 * p.x * p.y + 2 * a02 * p.x * p.z + a11 * p.y * p.y + 2 * a12 * p.y * p.z + a22 * p.z * p.z +
           2 * (b0 * p.x + b1 * p.y + b2 * p.z) + c;
  }
  bool best(D3& p) const {
    const double m0 = a11 * a22 - a12 * a12, m1 = a02 * a12 - a01 * a22, m2 = a01 * a12 - a02 * a11;
    const double det = a00 * m0 + a01 * m1 + a02 * m2;
    const double scale = a00 + a11 + a22;
    if (std::abs(det) < 1e-9 * scale * scale * scale || det == 0) return false;
    const double m3 = a00 * a22 - a02 * a02, m4 = a01 * a02 - a00 * a12, m5 = a00 * a11 - a01 * a01;
    p = {-(m0 * b0 + m1 * b1 + m2 * b2) / det, -(m1 * b0 + m3 * b1 + m4 * b2) / det, -(m2 * b0 + m4 * b1 + m5 * b2) / det};
    return true;
  }
};

struct Cand {
  float cost;
  int a, b;
  std::uint32_t va, vb;
  bool operator<(const Cand& o) const { return cost > o.cost; }  // cheapest first
};

}  // namespace

TriMesh decimate(const TriMesh& src, const DecimateOptions& opt, const Progress& progress) {
  TriMesh m = src;
  m.mate.clear();
  if (m.t.size() <= opt.target || m.t.size() < 5) return src;
  const V3 centre = bounds(m).centre();
  for (auto& p : m.v) p -= centre;  // small numbers, exact sums

  const std::size_t nv = m.v.size(), nt = m.t.size();
  std::vector<std::vector<int>> at(nv);
  {
    std::vector<int> n(nv, 0);
    for (auto& f : m.t)
      for (int k : f) ++n[std::size_t(k)];
    for (std::size_t i = 0; i < nv; ++i) at[i].reserve(std::size_t(n[i]) + 2);
    for (std::size_t i = 0; i < nt; ++i)
      for (int k : m.t[i]) at[std::size_t(k)].push_back(int(i));
  }
  std::vector<Quadric> q(nv);
  std::vector<char> fixed(nv, 0);
  std::vector<std::uint32_t> version(nv, 0);
  std::vector<char> dead(nt, 0);
  // Creases and borders between groups are lines: a point on one stays on it, their ends and meetings stay put.
  const bool lined = !m.group.empty() || !m.crease.empty();
  m.fit();
  std::vector<std::uint8_t> line(lined ? nv : 0, 0);
  auto onLine = [&](int a, int b) {
    int g = -1;
    for (int f : at[std::size_t(a)]) {
      const Tri& t = m.t[std::size_t(f)];
      if (!holds(t, b)) continue;
      if (g >= 0 && m.groupAt(std::size_t(f)) != g) return true;
      g = m.groupAt(std::size_t(f));
      for (int k = 0; k < 3; ++k)
        if (m.creased(std::size_t(f), k) && t[k] != third(t, a, b) && t[(k + 1) % 3] != third(t, a, b)) return true;
    }
    return false;
  };
  auto edgeFaces = [&](int a, int b) {
    int n = 0;
    for (int f : at[std::size_t(a)]) n += holds(m.t[std::size_t(f)], b);
    return n;
  };
  for (std::size_t i = 0; i < nt; ++i) {
    const Tri& f = m.t[i];
    const D3 p = d3(m.v[std::size_t(f[0])]);
    D3 n = cross(d3(m.v[std::size_t(f[1])]) - p, d3(m.v[std::size_t(f[2])]) - p);
    const double l = std::sqrt(dot(n, n));
    if (l <= 0) continue;
    n = {n.x / l, n.y / l, n.z / l};
    Quadric k;
    k.plane(n, -dot(n, p), l / 2);
    for (int v : f) q[std::size_t(v)].add(k);
    // An open edge is held by a wall standing on it.
    for (int s = 0; s < 3; ++s) {
      const int a = f[s], b = f[(s + 1) % 3];
      const bool open = edgeFaces(a, b) == 1, kept = lined && onLine(a, b);
      if (!open && !kept) continue;
      if (kept && (a < b || open))
        for (int x : {a, b}) line[std::size_t(x)] = std::uint8_t(std::min(255, line[std::size_t(x)] + 1));
      const D3 pa = d3(m.v[std::size_t(a)]), e = d3(m.v[std::size_t(b)]) - pa;
      D3 w = cross(e, n);
      const double wl = std::sqrt(dot(w, w));
      if (wl <= 0) continue;
      w = {w.x / wl, w.y / wl, w.z / wl};
      Quadric kw;
      kw.plane(w, -dot(w, pa), dot(e, e) * 10);
      q[std::size_t(a)].add(kw), q[std::size_t(b)].add(kw);
      if (open && opt.keepBorder) fixed[std::size_t(a)] = fixed[std::size_t(b)] = 1;
    }
  }
  if (opt.keepMasked)
    for (std::size_t i = 0; i < nv; ++i)
      if (m.maskAt(i) > 0.5f) fixed[i] = 1;

  if (lined) {
    // Each line edge is met once above when its faces run opposite ways. Ends, meetings and bends hold.
    for (std::size_t i = 0; i < nv; ++i)
      if (line[i] && line[i] != 2) fixed[i] = 1;
  }

  // Where the two ends of an edge should meet, and what that costs.
  auto plan = [&](int a, int b, D3& p) {
    Quadric s = q[std::size_t(a)];
    s.add(q[std::size_t(b)]);
    const D3 pa = d3(m.v[std::size_t(a)]), pb = d3(m.v[std::size_t(b)]);
    if (fixed[std::size_t(a)]) return p = pa, s.at(pa);
    if (fixed[std::size_t(b)]) return p = pb, s.at(pb);
    if (lined && bool(line[std::size_t(a)]) != bool(line[std::size_t(b)])) return p = line[std::size_t(a)] ? pa : pb, s.at(p);
    const D3 mid = {(pa.x + pb.x) / 2, (pa.y + pb.y) / 2, (pa.z + pb.z) / 2};
    const D3 e = pb - pa;
    // A solved point far from the edge is a sign of flat ground, where anything goes.
    if (s.best(p) && dot(p - mid, p - mid) <= dot(e, e)) return s.at(p);
    double best = s.at(mid);
    p = mid;
    if (const double c = s.at(pa); c < best) best = c, p = pa;
    if (const double c = s.at(pb); c < best) best = c, p = pb;
    return best;
  };

  std::priority_queue<Cand> heap;
  auto push = [&](int a, int b) {
    if (fixed[std::size_t(a)] && fixed[std::size_t(b)]) return;
    if (lined && line[std::size_t(a)] && line[std::size_t(b)] && !onLine(a, b)) return;
    D3 p;
    const double c = plan(a, b, p);
    const D3 e = d3(m.v[std::size_t(b)]) - d3(m.v[std::size_t(a)]);
    // Among equals (flat places) the short edges go first, which keeps the faces even.
    heap.push({float(std::max(c, 0.0) + 1e-6 * dot(e, e) * dot(e, e)), a, b, version[std::size_t(a)], version[std::size_t(b)]});
  };
  for (std::size_t i = 0; i < nt; ++i)
    for (int s = 0; s < 3; ++s) {
      const int a = m.t[i][s], b = m.t[i][(s + 1) % 3];
      if (a < b || edgeFaces(a, b) == 1) push(a, b);
    }
  if (progress && !progress(0.2f)) return src;

  std::size_t alive = nt;
  const std::size_t toGo = nt - std::max<std::size_t>(opt.target, 4);
  std::vector<int> na, nb, shared;
  auto neighbours = [&](int v, std::vector<int>& out) {
    out.clear();
    for (int f : at[std::size_t(v)])
      for (int k : m.t[std::size_t(f)])
        if (k != v) out.push_back(k);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
  };
  std::size_t tick = 0;
  while (alive > opt.target && !heap.empty()) {
    const Cand c = heap.top();
    heap.pop();
    if (version[std::size_t(c.a)] != c.va || version[std::size_t(c.b)] != c.vb) continue;
    int a = c.a, b = c.b;
    if (fixed[std::size_t(b)] || (lined && line[std::size_t(b)] && !line[std::size_t(a)])) std::swap(a, b);  // `a` stays
    D3 p;
    plan(a, b, p);
    // Only when the two ends share no neighbours but across their common faces.
    shared.clear();
    for (int f : at[std::size_t(a)])
      if (holds(m.t[std::size_t(f)], b)) shared.push_back(f);
    if (shared.empty() || shared.size() > 2) continue;
    neighbours(a, na), neighbours(b, nb);
    int common = 0;
    for (std::size_t i = 0, j = 0; i < na.size() && j < nb.size();) {
      if (na[i] < nb[j]) ++i;
      else if (nb[j] < na[i]) ++j;
      else ++common, ++i, ++j;
    }
    if (common != int(shared.size())) continue;
    if (na.size() + nb.size() < 4 + shared.size() * 2 - 1 || (shared.size() == 2 && na.size() <= 3 && nb.size() <= 3)) continue;
    if (na.size() + nb.size() > 36) continue;  // no stars with dozens of spokes
    // No face may turn over or become a splinter.
    bool ok = true;
    for (int end : {a, b}) {
      for (int f : at[std::size_t(end)]) {
        const Tri& tr = m.t[std::size_t(f)];
        if (holds(tr, a) && holds(tr, b)) continue;
        D3 o[3], n[3];
        for (int k = 0; k < 3; ++k) o[k] = d3(m.v[std::size_t(tr[k])]), n[k] = tr[k] == end ? p : o[k];
        const D3 before = cross(o[1] - o[0], o[2] - o[0]), after = cross(n[1] - n[0], n[2] - n[0]);
        const double lb = std::sqrt(dot(before, before)), la = std::sqrt(dot(after, after));
        const double sides = dot(n[1] - n[0], n[1] - n[0]) + dot(n[2] - n[1], n[2] - n[1]) + dot(n[0] - n[2], n[0] - n[2]);
        const double was = dot(o[1] - o[0], o[1] - o[0]) + dot(o[2] - o[1], o[2] - o[1]) + dot(o[0] - o[2], o[0] - o[2]);
        if (dot(before, after) < 0.2 * lb * la || (la < 0.08 * sides && la / std::max(sides, 1e-30) < lb / std::max(was, 1e-30))) {
          ok = false;
          break;
        }
      }
      if (!ok) break;
    }
    if (!ok) continue;

    q[std::size_t(a)].add(q[std::size_t(b)]);
    if (!m.mask.empty()) m.mask[std::size_t(a)] = std::max(m.mask[std::size_t(a)], m.mask[std::size_t(b)]);
    m.v[std::size_t(a)] = {float(p.x), float(p.y), float(p.z)};
    int creasedTo[2] = {-1, -1};
    if (!m.crease.empty())
      for (std::size_t i = 0; i < shared.size(); ++i) {
        const Tri& t = m.t[std::size_t(shared[i])];
        const int c3 = third(t, a, b);
        for (int k = 0; k < 3; ++k)
          if (m.creased(std::size_t(shared[i]), k) && (t[k] == c3 || t[(k + 1) % 3] == c3)) creasedTo[i] = c3;
      }
    for (int f : shared) {
      dead[std::size_t(f)] = 1;
      --alive;
      for (int k : m.t[std::size_t(f)]) {
        auto& l = at[std::size_t(k)];
        l.erase(std::find(l.begin(), l.end(), f));
      }
    }
    for (int f : at[std::size_t(b)]) {
      for (int& k : m.t[std::size_t(f)])
        if (k == b) k = a;
      at[std::size_t(a)].push_back(f);
    }
    at[std::size_t(b)].clear();
    for (int far : creasedTo)
      if (far >= 0)
        for (int f : at[std::size_t(a)]) {
          const Tri& t = m.t[std::size_t(f)];
          for (int k = 0; k < 3; ++k)
            if ((t[k] == a && t[(k + 1) % 3] == far) || (t[k] == far && t[(k + 1) % 3] == a)) m.crease[std::size_t(f)] |= std::uint8_t(1 << k);
        }
    ++version[std::size_t(a)], ++version[std::size_t(b)];
    neighbours(a, na);
    for (int k : na) push(a, k);
    if (progress && ++tick % 20000 == 0 && !progress(0.2f + 0.75f * float(nt - alive) / float(toGo))) return src;
  }

  TriMesh out;
  std::vector<int> now(nv, -1);
  out.t.reserve(alive);
  for (std::size_t i = 0; i < nt; ++i) {
    if (dead[i]) continue;
    Tri f = m.t[i];
    for (int& k : f) {
      if (now[std::size_t(k)] < 0) {
        now[std::size_t(k)] = int(out.v.size());
        out.v.push_back(m.v[std::size_t(k)] + centre);
        if (!m.mask.empty()) out.mask.push_back(m.mask[std::size_t(k)]);
      }
      k = now[std::size_t(k)];
    }
    out.t.push_back(f);
    if (!m.group.empty()) out.group.push_back(m.group[i]);
    if (!m.crease.empty()) out.crease.push_back(m.crease[i]);
  }
  if (progress) progress(1);
  return out;
}

}  // namespace ak::sculpt
