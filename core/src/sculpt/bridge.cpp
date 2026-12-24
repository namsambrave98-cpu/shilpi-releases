#include <akriti/sculpt/bridge.hpp>

#include "internal.hpp"

namespace ak::sculpt {

TriMesh fromMesh(const Mesh& m, const Vec3& origin, std::vector<int>* pointOf) {
  TriMesh s;
  const mesh::Topology topo(m);
  s.v.reserve(std::size_t(topo.count()));
  for (int i : topo.first) {
    const Vec3 p = m.v[std::size_t(i)] - origin;
    s.v.push_back({float(p.x), float(p.y), float(p.z)});
  }
  s.t.reserve(m.f.size() * 2);
  bool anyQuad = false;
  std::vector<int> mate;
  for (const auto& f : m.f) {
    const int a = topo.at[std::size_t(f.a)], b = topo.at[std::size_t(f.b)], c = topo.at[std::size_t(f.c)], d = topo.at[std::size_t(f.d)];
    auto whole = [](int x, int y, int z) { return x != y && y != z && z != x; };
    if (!f.quad() || a == c || b == d) {
      if (whole(a, b, c)) s.t.push_back({a, b, c}), mate.push_back(-1);
      if (f.quad() && whole(a, c, d)) s.t.push_back({a, c, d}), mate.push_back(-1);
      continue;
    }
    // Along the shorter diagonal.
    const bool ac = (s.v[std::size_t(a)] - s.v[std::size_t(c)]).length2() <= (s.v[std::size_t(b)] - s.v[std::size_t(d)]).length2();
    const Tri x = ac ? Tri{a, b, c} : Tri{b, c, d}, y = ac ? Tri{a, c, d} : Tri{b, d, a};
    const bool both = whole(x[0], x[1], x[2]) && whole(y[0], y[1], y[2]);
    const int first = int(s.t.size());
    if (whole(x[0], x[1], x[2])) s.t.push_back(x), mate.push_back(both ? first + 1 : -1);
    if (whole(y[0], y[1], y[2])) s.t.push_back(y), mate.push_back(both ? first : -1);
    anyQuad = anyQuad || both;
  }
  if (anyQuad) s.mate = std::move(mate);
  if (pointOf) *pointOf = topo.at;
  return s;
}

Mesh toMesh(const TriMesh& s, const Vec3& origin) {
  Mesh m;
  m.v.reserve(s.v.size());
  for (const V3& p : s.v) m.v.push_back(origin + Vec3{p.x, p.y, p.z});
  m.f.reserve(s.t.size());
  for (std::size_t i = 0; i < s.t.size(); ++i) {
    const Tri& f = s.t[i];
    const int g = i < s.mate.size() ? s.mate[i] : -1;
    if (g >= 0 && std::size_t(g) < s.t.size()) {
      if (std::size_t(g) < i) continue;
      const Tri& o = s.t[std::size_t(g)];
      // The side of f that the two share: the quad goes round through the other face's far point.
      bool done = false;
      for (int k = 0; k < 3 && !done; ++k) {
        const int a = f[k], b = f[(k + 1) % 3], c = f[(k + 2) % 3];
        if (runs(o, b, a)) m.f.push_back({a, third(o, a, b), b, c}), done = true;
      }
      if (done) continue;
    }
    m.f.push_back({f[0], f[1], f[2]});
  }
  return m;
}

Mesh moved(const Mesh& original, const TriMesh& before, const std::vector<V3>& now, const std::vector<int>& pointOf, const Vec3& origin) {
  Mesh m = original;
  for (std::size_t i = 0; i < m.v.size() && i < pointOf.size(); ++i) {
    const std::size_t p = std::size_t(pointOf[i]);
    if (p >= now.size() || p >= before.v.size() || now[p] == before.v[p]) continue;  // keep the exact numbers
    m.v[i] = origin + Vec3{now[p].x, now[p].y, now[p].z};
  }
  m.n.clear();
  return m;
}

}  // namespace ak::sculpt
