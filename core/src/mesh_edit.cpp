// Meshes: changing them - welding, repair, single faces and edges, joining, offset, reduction.
#include <akriti/work.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>

#include "mesh_tree.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <unordered_map>

namespace ak::mesh {

namespace {

constexpr double kPi = 3.14159265358979323846;

void dropLooks(Mesh& m) { m.n.clear(); }

double angleBetween(const Vec3& a, const Vec3& b) {
  return std::atan2(a.cross(b).length(), a.dot(b)) * 180 / kPi;
}

// Appends vertex `i` of `from` to `to`, with everything it carries.
int copyVertex(Mesh& to, const Mesh& from, int i) {
  to.v.push_back(from.v[i]);
  if (!from.n.empty()) to.n.push_back(from.n[i]);
  if (!from.color.empty()) to.color.push_back(from.color[i]);
  if (!from.uv.empty()) to.uv.push_back(from.uv[i]);
  return int(to.v.size()) - 1;
}

// Makes the arrays that go with the vertices as long as the vertices again.
void even(Mesh& m) {
  auto fit = [&](auto& a, auto fill) {
    if (!a.empty()) a.resize(m.v.size(), fill);
  };
  fit(m.n, Vec3{0, 0, 1});
  fit(m.color, Color{});
  fit(m.uv, std::array<double, 2>{0, 0});
}

// Ngons after faces were renumbered: `now[old]` is the new number or -1.
void renumber(Mesh& m, const std::vector<int>& now) {
  std::vector<std::vector<int>> out;
  for (auto& g : m.ngons) {
    std::vector<int> k;
    for (int f : g)
      if (f >= 0 && f < int(now.size()) && now[f] >= 0) k.push_back(now[f]);
    if (k.size() == g.size()) out.push_back(k);
  }
  m.ngons = std::move(out);
}

// A face whose corners fell together: turns into a triangle, or false when nothing is left.
bool tidy(Mesh::Face& f, const std::function<int(int)>& place) {
  std::vector<int> k;
  for (int i = 0; i < f.size(); ++i)
    if (k.empty() || place(k.back()) != place(f[i])) k.push_back(f[i]);
  while (k.size() > 1 && place(k.front()) == place(k.back())) k.pop_back();
  if (k.size() < 3) return false;
  if (k.size() == 4 && (place(k[0]) == place(k[2]) || place(k[1]) == place(k[3]))) return false;
  f = k.size() == 3 ? Mesh::Face{k[0], k[1], k[2]} : Mesh::Face{k[0], k[1], k[2], k[3]};
  return true;
}

// Rebuilds with every topological vertex moved to a new one: used for all collapsing.
Mesh collapsed(const Mesh& m, const Topology& t, const std::vector<int>& to, const std::vector<Vec3>& place) {
  work::check();
  Mesh out = m;
  dropLooks(out);
  for (std::size_t i = 0; i < out.v.size(); ++i) out.v[i] = place[std::size_t(to[t.at[i]])];
  std::vector<int> now(m.f.size(), -1);
  std::vector<Mesh::Face> f;
  std::vector<Color> fc;
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    Mesh::Face g = m.f[i];
    if (!tidy(g, [&](int v) { return to[t.at[v]]; })) continue;
    now[i] = int(f.size());
    f.push_back(g);
    if (!m.faceColor.empty()) fc.push_back(m.faceColor[i]);
  }
  if (f.empty()) throw GeometryError("nothing would be left of the mesh");
  out.f = std::move(f), out.faceColor = std::move(fc);
  renumber(out, now);
  return compact(out);
}

struct Groups {  // union-find
  std::vector<int> p;
  explicit Groups(std::size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
  int find(int x) {
    while (p[x] != x) x = p[x] = p[p[x]];
    return x;
  }
  void join(int a, int b) { p[find(a)] = find(b); }
};

}  // namespace

Mesh mapped(const Mesh& m, const std::function<Vec3(const Vec3&)>& f, bool over) {
  Mesh out = m;
  if (!m.n.empty()) {
    // Normals follow by moving a small step along two directions across them.
    const double h = std::max(1e-4, box(m).diagonal() * 1e-6);
    for (std::size_t i = 0; i < m.v.size(); ++i) {
      Vec3 n = m.n[i], u = n.cross(std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized(), w = n.cross(u);
      const Vec3 o = f(m.v[i]);
      Vec3 r = (f(m.v[i] + u * h) - o).cross(f(m.v[i] + w * h) - o).normalized();
      out.n[i] = r.length() < 0.5 ? n : over ? -r : r;
    }
  }
  for (auto& p : out.v) p = f(p);
  if (over) {
    Mesh g = flipped(out);
    for (auto& n : g.n) n = -n;  // already turned above
    return g;
  }
  return out;
}

Mesh joined(const std::vector<MeshPtr>& parts) {
  Mesh out;
  bool n = true, c = true, uv = true, fc = true;
  for (auto& p : parts) n &= !p->n.empty(), c &= !p->color.empty(), uv &= !p->uv.empty(), fc &= !p->faceColor.empty();
  for (auto& p : parts) {
    const int b = int(out.v.size()), fb = int(out.f.size());
    out.v.insert(out.v.end(), p->v.begin(), p->v.end());
    if (n) out.n.insert(out.n.end(), p->n.begin(), p->n.end());
    if (c) out.color.insert(out.color.end(), p->color.begin(), p->color.end());
    if (uv) out.uv.insert(out.uv.end(), p->uv.begin(), p->uv.end());
    if (fc) out.faceColor.insert(out.faceColor.end(), p->faceColor.begin(), p->faceColor.end());
    for (auto f : p->f) {
      for (int i = 0; i < 4; ++i) f[i] += b;
      out.f.push_back(f);
    }
    for (auto g : p->ngons) {
      for (auto& x : g) x += fb;
      out.ngons.push_back(g);
    }
  }
  return out;
}

Mesh compact(const Mesh& m) {
  work::check();
  std::vector<int> now(m.v.size(), -1);
  Mesh out;
  out.f = m.f, out.faceColor = m.faceColor, out.ngons = m.ngons;
  for (auto& f : out.f)
    for (int i = 0; i < 4; ++i) {
      int& k = now[f[i]];
      if (k < 0) k = copyVertex(out, m, f[i]);
      f[i] = k;
    }
  return out;
}

Mesh withFaces(const Mesh& m, const std::vector<int>& faces) {
  std::vector<char> in(m.f.size(), 0);
  for (int f : faces)
    if (f >= 0 && f < int(m.f.size())) in[f] = 1;
  Mesh out = m;
  out.f.clear(), out.faceColor.clear();
  std::vector<int> now(m.f.size(), -1);
  for (std::size_t i = 0; i < m.f.size(); ++i)
    if (in[i]) {
      now[i] = int(out.f.size());
      out.f.push_back(m.f[i]);
      if (!m.faceColor.empty()) out.faceColor.push_back(m.faceColor[i]);
    }
  renumber(out, now);
  return compact(out);
}

Mesh withoutFaces(const Mesh& m, const std::vector<int>& faces) {
  std::vector<char> gone(m.f.size(), 0);
  for (int f : faces)
    if (f >= 0 && f < int(m.f.size())) gone[f] = 1;
  std::vector<int> keep;
  for (std::size_t i = 0; i < m.f.size(); ++i)
    if (!gone[i]) keep.push_back(int(i));
  return withFaces(m, keep);
}

std::vector<std::vector<int>> pieces(const Mesh& m, bool byWeld) {
  Groups g(m.f.size());
  if (byWeld) {
    // Faces hang together only where they share the same vertices along an edge.
    std::map<std::array<int, 2>, int> seen;
    for (std::size_t i = 0; i < m.f.size(); ++i)
      for (int s = 0; s < m.f[i].size(); ++s) {
        auto [a, b] = std::minmax({m.f[i][s], m.f[i][(s + 1) % m.f[i].size()]});
        auto [it, fresh] = seen.emplace(std::array<int, 2>{a, b}, int(i));
        if (!fresh) g.join(int(i), it->second);
      }
  } else {
    Topology t(m);
    for (auto& e : t.edges)
      for (std::size_t k = 1; k < e.uses.size(); ++k) g.join(e.uses[0][0], e.uses[k][0]);
  }
  std::map<int, std::vector<int>> by;
  for (std::size_t i = 0; i < m.f.size(); ++i) by[g.find(int(i))].push_back(int(i));
  std::vector<std::vector<int>> out;
  for (auto& [k, v] : by) out.push_back(std::move(v));
  std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a[0] < b[0]; });
  return out;
}

Mesh flipped(const Mesh& m) {
  Mesh out = m;
  for (auto& f : out.f) f = f.quad() ? Mesh::Face{f.a, f.d, f.c, f.b} : Mesh::Face{f.a, f.c, f.b};
  for (auto& n : out.n) n = -n;
  return out;
}

Mesh unified(const Mesh& m, int* turned) {
  work::check();
  Topology t(m);
  std::vector<int> side(m.f.size(), 0);  // 1 keep, -1 turn
  auto turn = [](Mesh::Face& f) { f = f.quad() ? Mesh::Face{f.a, f.d, f.c, f.b} : Mesh::Face{f.a, f.c, f.b}; };
  Mesh out = m;
  int count = 0;
  std::vector<int> local(m.v.size(), -1);  // a vertex's number within the shell being measured
  for (std::size_t s = 0; s < m.f.size(); ++s) {
    if (side[s]) continue;
    work::check();
    std::vector<int> shell{int(s)};
    side[s] = 1;
    bool shut = true;
    for (std::size_t k = 0; k < shell.size(); ++k)
      for (int e : t.sides[shell[k]]) {
        if (e < 0) continue;
        auto& u = t.edges[e].uses;
        if (u.size() != 2) {
          shut = false;
          continue;
        }
        const auto &x = u[0][0] == shell[k] ? u[0] : u[1], &y = u[0][0] == shell[k] ? u[1] : u[0];
        if (y[0] == shell[k] || side[y[0]]) continue;
        const bool ok = t.at[m.f[x[0]][x[1]]] != t.at[m.f[y[0]][y[1]]];
        side[y[0]] = ok ? side[shell[k]] : -side[shell[k]];
        shell.push_back(y[0]);
      }
    // The larger part keeps its side; a closed shell faces out.
    int flip = 0;
    for (int f : shell) flip += side[f] < 0;
    bool other = flip * 2 > int(shell.size());
    if (shut) {
      Mesh part;  // only this shell's vertices: a scan can have thousands of closed pieces
      for (int f : shell) {
        Mesh::Face g = m.f[f];
        for (int i = 0; i < 4; ++i) {
          int& k = local[g[i]];
          if (k < 0) k = int(part.v.size()), part.v.push_back(m.v[g[i]]);
          g[i] = k;
        }
        part.f.push_back(g);
        if (side[f] < 0) turn(part.f.back());
      }
      for (int f : shell)
        for (int i = 0; i < 4; ++i) local[m.f[f][i]] = -1;
      other = volume(part) < 0;
    }
    for (int f : shell)
      if ((side[f] < 0) != other) turn(out.f[f]), ++count;
  }
  if (turned) *turned = count;
  if (count) dropLooks(out);
  return out;
}

namespace {
// Every face gets the corner vertices its group at each corner shares. `same(e)` says whether the
// faces at edge e stay smooth across it.
Mesh regrouped(const Mesh& m, const Topology& t, const std::function<bool(int edge)>& same, const std::function<bool(int topo)>& touch) {
  work::check();
  Mesh out;
  out.f = m.f, out.ngons = m.ngons, out.faceColor = m.faceColor;
  // Corner ids: face * 4 + side.
  Groups g(m.f.size() * 4);
  std::map<std::pair<int, int>, int> cornerOf;  // (topo vertex, mesh vertex) for untouched places
  auto corner = [&](int face, int topo) {
    for (int i = 0; i < m.f[face].size(); ++i)
      if (t.at[m.f[face][i]] == topo) return face * 4 + i;
    return -1;
  };
  for (std::size_t e = 0; e < t.edges.size(); ++e) {
    const auto& E = t.edges[e];
    const bool s = same(int(e));
    for (int end : {E.a, E.b}) {
      if (!touch(end) || !s) continue;
      for (std::size_t k = 1; k < E.uses.size(); ++k) {
        int a = corner(E.uses[0][0], end), b = corner(E.uses[k][0], end);
        if (a >= 0 && b >= 0) g.join(a, b);
      }
    }
  }
  for (std::size_t f = 0; f < m.f.size(); ++f)
    for (int i = 0; i < m.f[f].size(); ++i) {
      const int v = m.f[f][i];
      if (touch(t.at[v])) continue;
      auto [it, fresh] = cornerOf.emplace(std::pair{t.at[v], v}, int(f) * 4 + i);
      if (!fresh) g.join(int(f) * 4 + i, it->second);
    }
  std::unordered_map<int, int> made;
  for (std::size_t f = 0; f < m.f.size(); ++f) {
    const bool tri = !m.f[f].quad();
    for (int i = 0; i < m.f[f].size(); ++i) {
      const int r = g.find(int(f) * 4 + i);
      auto [it, fresh] = made.emplace(r, 0);
      if (fresh) it->second = copyVertex(out, m, m.f[f][i]);
      out.f[f][i] = it->second;
    }
    if (tri) out.f[f].d = out.f[f].c;
  }
  dropLooks(out);
  return out;
}

double bend(const Mesh& m, const Topology::Edge& e) {
  if (e.uses.size() != 2) return 0;
  return angleBetween(faceNormal(m, e.uses[0][0]), faceNormal(m, e.uses[1][0]));
}
bool sameVerts(const Mesh& m, const Topology& t, const Topology::Edge& e) {
  if (e.uses.size() < 2) return false;
  auto ends = [&](const std::array<int, 2>& u) {
    const auto& f = m.f[u[0]];
    int p = f[u[1]], q = f[(u[1] + 1) % f.size()];
    if (t.at[p] != e.a) std::swap(p, q);
    return std::array<int, 2>{p, q};
  };
  for (std::size_t k = 1; k < e.uses.size(); ++k)
    if (ends(e.uses[k]) != ends(e.uses[0])) return false;
  return true;
}
std::vector<char> marks(std::size_t n, const std::vector<int>& on) {
  std::vector<char> x(n, 0);
  for (int i : on)
    if (i >= 0 && i < int(n)) x[i] = 1;
  return x;
}
}  // namespace

Mesh welded(const Mesh& m, double angle) {
  Topology t(m);
  if (angle >= 180) {
    // Everything at one place becomes one vertex.
    Mesh out;
    out.f = m.f, out.ngons = m.ngons, out.faceColor = m.faceColor;
    for (int i : t.first) copyVertex(out, m, i);
    for (auto& f : out.f)
      for (int i = 0; i < 4; ++i) f[i] = t.at[f[i]];
    dropLooks(out);
    return out;
  }
  return regrouped(m, t, [&](int e) { return sameVerts(m, t, t.edges[e]) || (t.edges[e].uses.size() == 2 && bend(m, t.edges[e]) <= angle + 1e-9); },
                   [](int) { return true; });
}

Mesh unwelded(const Mesh& m, double angle) {
  Topology t(m);
  return regrouped(m, t, [&](int e) { return sameVerts(m, t, t.edges[e]) && bend(m, t.edges[e]) < angle - 1e-9 && t.edges[e].uses.size() == 2; },
                   [](int) { return true; });
}

Mesh weldEdges(const Mesh& m, const std::vector<int>& edges) {
  Topology t(m);
  auto on = marks(t.edges.size(), edges);
  std::vector<char> at(t.first.size(), 0);
  for (std::size_t e = 0; e < on.size(); ++e)
    if (on[e]) at[t.edges[e].a] = at[t.edges[e].b] = 1;
  return regrouped(m, t, [&](int e) { return on[e] || sameVerts(m, t, t.edges[e]); }, [&](int v) { return at[v] != 0; });
}

Mesh unweldEdges(const Mesh& m, const std::vector<int>& edges) {
  Topology t(m);
  auto on = marks(t.edges.size(), edges);
  std::vector<char> at(t.first.size(), 0);
  for (std::size_t e = 0; e < on.size(); ++e)
    if (on[e]) at[t.edges[e].a] = at[t.edges[e].b] = 1;
  return regrouped(m, t, [&](int e) { return !on[e] && sameVerts(m, t, t.edges[e]); }, [&](int v) { return at[v] != 0; });
}

Mesh weldVertices(const Mesh& m, const std::vector<int>& tv) {
  Topology t(m);
  auto at = marks(t.first.size(), tv);
  std::vector<int> one(t.first.size(), -1);
  Mesh out = m;
  for (auto& f : out.f)
    for (int i = 0; i < 4; ++i)
      if (int k = t.at[f[i]]; at[k]) {
        if (one[k] < 0) one[k] = f[i];
        f[i] = one[k];
      }
  dropLooks(out);
  return compact(out);
}

Mesh unweldVertices(const Mesh& m, const std::vector<int>& tv) {
  Topology t(m);
  auto at = marks(t.first.size(), tv);
  return regrouped(m, t, [&](int e) { return sameVerts(m, t, t.edges[e]) && !at[t.edges[e].a] && !at[t.edges[e].b]; },
                   [&](int v) { return at[v] != 0; });
}

Mesh withoutDegenerate(const Mesh& m, double tol, int* removed) {
  work::check();
  Topology t(m);
  Mesh out = m;
  out.f.clear(), out.faceColor.clear();
  std::vector<int> now(m.f.size(), -1);
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    Mesh::Face f = m.f[i];
    if (!tidy(f, [&](int v) { return t.at[v]; })) continue;
    Mesh one;
    one.v = m.v.size() < 8 ? m.v : std::vector<Vec3>{m.v[f.a], m.v[f.b], m.v[f.c], m.v[f.d]};
    one.f = {m.v.size() < 8 ? f : f.quad() ? Mesh::Face{0, 1, 2, 3} : Mesh::Face{0, 1, 2}};
    double longest = 0;
    for (int k = 0; k < f.size(); ++k) longest = std::max(longest, (m.v[f[k]] - m.v[f[(k + 1) % f.size()]]).length());
    if (faceArea(one, 0) <= tol * longest) continue;  // no wider than tol
    now[i] = int(out.f.size());
    out.f.push_back(f);
    if (!m.faceColor.empty()) out.faceColor.push_back(m.faceColor[i]);
  }
  if (removed) *removed = int(m.f.size() - out.f.size());
  if (out.f.empty()) throw GeometryError("the mesh has no face with an area");
  if (out.f.size() == m.f.size()) {
    out.ngons = m.ngons;
    return out;
  }
  renumber(out, now);
  return compact(out);
}

std::vector<int> duplicateFaces(const Mesh& m) {
  work::check();
  Topology t(m);
  std::set<std::vector<int>> seen;
  std::vector<int> out;
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    std::vector<int> k;
    for (int s = 0; s < m.f[i].size(); ++s) k.push_back(t.at[m.f[i][s]]);
    std::sort(k.begin(), k.end());
    if (!seen.insert(k).second) out.push_back(int(i));
  }
  return out;
}

Mesh triangulated(const Mesh& m, double only) {
  work::check();
  Mesh out = m;
  out.f.clear(), out.faceColor.clear(), out.ngons.clear();
  std::vector<std::vector<int>> now(m.f.size());
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    const auto& f = m.f[i];
    bool cut = f.quad();
    if (cut && only >= 0) {
      const Vec3 n = faceNormal(m, int(i));
      cut = std::abs((m.v[f.b] - m.v[f.a]).dot(n)) > only;  // both diagonals are as far from the middle plane
    }
    auto put = [&](const Mesh::Face& g) {
      now[i].push_back(int(out.f.size()));
      out.f.push_back(g);
      if (!m.faceColor.empty()) out.faceColor.push_back(m.faceColor[i]);
    };
    if (!cut) {
      put(f);
      continue;
    }
    Mesh one;
    one.v = {m.v[f.a], m.v[f.b], m.v[f.c], m.v[f.d]};
    one.f = {{0, 1, 2, 3}};
    for (auto& t : triangles(one)) put({f[t[0]], f[t[1]], f[t[2]]});
  }
  for (auto& g : m.ngons) {
    std::vector<int> k;
    for (int f : g) k.insert(k.end(), now[f].begin(), now[f].end());
    out.ngons.push_back(k);
  }
  return out;
}

Mesh quadrangulated(const Mesh& m, double angle, double ratio) {
  // Pairs of triangles over a shared welded edge, squarest first.
  Topology t(m);
  struct Pair {
    double worst;
    int e;
    Mesh::Face f;
  };
  std::vector<Pair> pairs;
  for (std::size_t e = 0; e < t.edges.size(); ++e) {
    const auto& E = t.edges[e];
    if (E.uses.size() != 2 || !sameVerts(m, t, E)) continue;
    const auto &a = m.f[E.uses[0][0]], &b = m.f[E.uses[1][0]];
    if (a.quad() || b.quad() || bend(m, E) > angle) continue;
    const int s = E.uses[0][1], r = E.uses[1][1];
    const int p = a[s], q = a[(s + 1) % 3], far = a[(s + 2) % 3], other = b[(r + 2) % 3];
    if (b[r] != q) continue;  // the two disagree about the outside
    Mesh::Face f{far, p, other, q};
    double worst = 0;
    double lo = 1e300, hi = 0;
    for (int k = 0; k < 4; ++k) {
      const Vec3 u = m.v[f[(k + 1) % 4]] - m.v[f[k]], w = m.v[f[(k + 3) % 4]] - m.v[f[k]];
      worst = std::max(worst, std::abs(angleBetween(u, w) - 90));
      if (u.cross(w).dot(faceNormal(m, E.uses[0][0])) <= 0) worst = 1e9;
      lo = std::min(lo, u.length()), hi = std::max(hi, u.length());
    }
    if (worst < 60 && (ratio <= 0 || lo / hi >= ratio)) pairs.push_back({worst, int(e), f});
  }
  std::stable_sort(pairs.begin(), pairs.end(), [](auto& a, auto& b) { return a.worst < b.worst - 1e-9; });
  std::vector<int> into(m.f.size(), -1);
  std::vector<Mesh::Face> made(m.f.size());
  for (auto& p : pairs) {
    const int a = t.edges[p.e].uses[0][0], b = t.edges[p.e].uses[1][0];
    if (into[a] >= 0 || into[b] >= 0) continue;
    into[a] = into[b] = std::min(a, b);
    made[std::min(a, b)] = p.f;
  }
  Mesh out = m;
  out.f.clear(), out.faceColor.clear(), out.ngons.clear();
  std::vector<int> now(m.f.size(), -1);
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    if (into[i] >= 0 && into[i] != int(i)) {
      now[i] = now[into[i]];
      continue;
    }
    now[i] = int(out.f.size());
    out.f.push_back(into[i] >= 0 ? made[i] : m.f[i]);
    if (!m.faceColor.empty()) out.faceColor.push_back(m.faceColor[i]);
  }
  for (auto& g : m.ngons) {
    std::set<int> k;
    for (int f : g) k.insert(now[f]);
    if (k.size() > 1) out.ngons.emplace_back(k.begin(), k.end());
  }
  return out;
}

Mesh withNgons(const Mesh& m, double angle, int minFaces) {
  Topology t(m);
  std::vector<char> done(m.f.size(), 0);
  Mesh out = m;
  out.ngons.clear();
  for (std::size_t s = 0; s < m.f.size(); ++s) {
    if (done[s]) continue;
    const Vec3 n = faceNormal(m, int(s));
    std::vector<int> g{int(s)};
    done[s] = 1;
    for (std::size_t k = 0; k < g.size(); ++k)
      for (int e : t.sides[g[k]])
        if (e >= 0 && t.edges[e].uses.size() == 2)
          for (auto& u : t.edges[e].uses)
            if (!done[u[0]] && angleBetween(n, faceNormal(m, u[0])) <= angle) done[u[0]] = 1, g.push_back(u[0]);
    if (int(g.size()) >= std::max(2, minFaces)) {
      std::sort(g.begin(), g.end());
      out.ngons.push_back(g);
    }
  }
  return out;
}

// A piece of a mesh is a sheet when it is flat, or when (with holes in it) all its faces look to the
// same side of its longest ring. The border of a sheet is that longest ring. A tube, a box with a
// side off and a bowl with one opening are not sheets: every ring of theirs is a hole.
std::set<std::size_t> sheetBorders(const Mesh& m, const Topology& t, const std::vector<std::vector<int>>& loops) {
  std::vector<int> piece(t.first.size(), -1);
  std::vector<std::vector<int>> next(t.first.size());
  for (auto& e : t.edges) next[e.a].push_back(e.b), next[e.b].push_back(e.a);
  int pieces = 0;
  for (std::size_t s = 0; s < piece.size(); ++s) {
    if (piece[s] >= 0) continue;
    std::vector<int> todo{int(s)};
    piece[s] = pieces;
    while (!todo.empty()) {
      const int v = todo.back();
      todo.pop_back();
      for (int w : next[std::size_t(v)])
        if (piece[std::size_t(w)] < 0) piece[std::size_t(w)] = pieces, todo.push_back(w);
    }
    ++pieces;
  }
  auto at = [&](int v) { return m.v[std::size_t(t.first[std::size_t(v)])]; };
  std::set<std::size_t> out;
  for (int p = 0; p < pieces; ++p) {
    std::size_t longest = loops.size();
    double most = -1;
    int rings = 0;
    for (std::size_t i = 0; i < loops.size(); ++i) {
      if (loops[i].empty() || piece[std::size_t(loops[i][0])] != p) continue;
      ++rings;
      double length = 0;
      for (std::size_t k = 0; k < loops[i].size(); ++k) length += (at(loops[i][(k + 1) % loops[i].size()]) - at(loops[i][k])).length();
      if (length > most) most = length, longest = i;
    }
    if (!rings) continue;
    const auto& ring = loops[longest];
    Vec3 c{}, n{};
    for (int v : ring) c += at(v) / double(ring.size());
    for (std::size_t k = 0; k < ring.size(); ++k) n += (at(ring[k]) - c).cross(at(ring[(k + 1) % ring.size()]) - c);
    if (n.length() < 1e-12) continue;
    n = n.normalized();
    bool flat = true;
    for (std::size_t v = 0; v < piece.size(); ++v)
      if (piece[v] == p) flat = flat && std::abs((at(int(v)) - c).dot(n)) <= 1e-7 * (1 + (at(int(v)) - c).length());
    bool oneSide = rings > 1;
    int up = 0, down = 0;
    for (std::size_t f = 0; f < m.f.size() && oneSide; ++f) {
      if (piece[std::size_t(t.at[std::size_t(m.f[f].a)])] != p) continue;
      const double d = faceNormal(m, int(f)).dot(n);
      (d > 1e-6 ? up : down) += 1;
      if (std::abs(d) <= 1e-6 || (up && down)) oneSide = false;
    }
    if (flat || oneSide) out.insert(longest);
  }
  return out;
}

Mesh filled(const Mesh& m, const std::vector<std::vector<int>>& loops) {
  work::check();
  Topology t(m);
  Mesh out = m;
  dropLooks(out);
  for (auto& loop : loops) {
    const int n = int(loop.size());
    if (n < 3) continue;
    auto at = [&](int i) { return m.v[t.first[loop[std::size_t(i % n)]]]; };
    std::vector<std::array<int, 3>> tris;
    if (n <= 200) {
      // The covering with the least area and bend, corner by corner (dynamic programming).
      std::vector<double> best(std::size_t(n * n), 0);
      std::vector<int> cut(std::size_t(n * n), -1);
      auto cost = [&](int i, int j, int k) {
        const Vec3 a = at(i), b = at(j), c = at(k);
        const double area = (b - a).cross(c - a).length() / 2;
        const double p = (a - b).length() + (b - c).length() + (c - a).length();
        return area + 1e-3 * p * p / 36;  // a little against slivers
      };
      for (int len = 2; len < n; ++len)
        for (int i = 0; i + len < n; ++i) {
          const int j = i + len;
          double lo = 1e300;
          for (int k = i + 1; k < j; ++k) {
            double c = best[std::size_t(i * n + k)] + best[std::size_t(k * n + j)] + cost(i, k, j);
            if (c < lo) lo = c, cut[std::size_t(i * n + j)] = k;
          }
          best[std::size_t(i * n + j)] = lo;
        }
      std::vector<std::array<int, 2>> todo{{0, n - 1}};
      while (!todo.empty()) {
        auto [i, j] = todo.back();
        todo.pop_back();
        if (j - i < 2) continue;
        const int k = cut[std::size_t(i * n + j)];
        tris.push_back({i, k, j});
        todo.push_back({i, k}), todo.push_back({k, j});
      }
    } else {
      Vec3 c{}, nn{};
      for (int i = 0; i < n; ++i) c += at(i) / n;
      for (int i = 0; i < n; ++i) nn += (at(i) - c).cross(at(i + 1) - c);
      nn = nn.normalized();
      Vec3 x = nn.cross(std::abs(nn.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized(), y = nn.cross(x);
      std::vector<std::array<double, 2>> p;
      std::vector<int> ring;
      for (int i = 0; i < n; ++i) p.push_back({(at(i) - c).dot(x), (at(i) - c).dot(y)}), ring.push_back(i);
      tris = triangulate(p, {ring});
    }
    std::vector<int> id;
    for (int i = 0; i < n; ++i) id.push_back(t.first[loop[std::size_t(i)]]);
    for (auto& f : tris) {
      if (f[0] >= n || f[1] >= n || f[2] >= n) continue;
      out.f.push_back({id[f[0]], id[f[1]], id[f[2]]});
      if (!out.faceColor.empty()) out.faceColor.push_back(out.faceColor.front());
    }
  }
  return out;
}

Mesh matchedEdges(const Mesh& m, double dist, int* closedEdges) {
  work::check();
  Topology t(m);
  int before = 0;
  std::vector<int> border;
  std::vector<char> on(t.first.size(), 0);
  for (auto& e : t.edges)
    if (e.uses.size() == 1) on[e.a] = on[e.b] = 1, ++before;
  for (std::size_t i = 0; i < on.size(); ++i)
    if (on[i]) border.push_back(int(i));
  auto pos = [&](int v) { return m.v[t.first[v]]; };
  // Border vertices near each other come together, nearest pairs first, never two ends of one edge.
  struct Near {
    double d;
    int a, b;
  };
  std::vector<Near> near;
  std::map<std::array<std::int64_t, 3>, std::vector<int>> cell;
  auto key = [&](const Vec3& p) {
    return std::array<std::int64_t, 3>{std::int64_t(std::floor(p.x / dist)), std::int64_t(std::floor(p.y / dist)), std::int64_t(std::floor(p.z / dist))};
  };
  for (int v : border) cell[key(pos(v))].push_back(v);
  std::set<std::array<int, 2>> tied;
  for (auto& e : t.edges) tied.insert({e.a, e.b});
  for (int v : border) {
    work::check();
    auto k = key(pos(v));
    for (int x = -1; x <= 1; ++x)
      for (int y = -1; y <= 1; ++y)
        for (int z = -1; z <= 1; ++z)
          if (auto it = cell.find({k[0] + x, k[1] + y, k[2] + z}); it != cell.end())
            for (int w : it->second)
              if (w > v && !tied.count({v, w}))
                if (double d = (pos(v) - pos(w)).length(); d <= dist) near.push_back({d, v, w});
  }
  std::sort(near.begin(), near.end(), [](auto& a, auto& b) { return a.d < b.d; });
  Groups g(t.first.size());
  for (auto& p : near) g.join(p.a, p.b);
  std::map<int, std::pair<Vec3, int>> mean;
  for (int v : border) {
    auto& [s, k] = mean[g.find(v)];
    s += pos(v), ++k;
  }
  std::vector<int> to(t.first.size());
  std::vector<Vec3> place(t.first.size());
  for (std::size_t i = 0; i < to.size(); ++i) to[i] = g.find(int(i)), place[i] = pos(int(i));
  for (auto& [r, s] : mean) place[r] = s.first / s.second;
  Mesh out = collapsed(m, t, to, place);
  // Vertices left beside a longer border edge split that edge, so the two sides share all their points.
  for (int round = 0; round < 50; ++round) {
    Topology u(out);
    std::vector<int> open;
    std::vector<char> b(u.first.size(), 0);
    for (std::size_t e = 0; e < u.edges.size(); ++e)
      if (u.edges[e].uses.size() == 1) open.push_back(int(e)), b[u.edges[e].a] = b[u.edges[e].b] = 1;
    std::map<int, std::pair<double, int>> hit;  // edge -> nearest middle vertex
    std::vector<int> rim;  // the vertices on the border, in rising order
    for (std::size_t v = 0; v < b.size(); ++v)
      if (b[v]) rim.push_back(int(v));
    for (int e : open) {
      work::check();
      const Vec3 p = out.v[u.first[u.edges[e].a]], q = out.v[u.first[u.edges[e].b]];
      const double L = (q - p).length();
      if (L < 1e-9 || open.size() > 4000) continue;
      for (const int v : rim) {
        if (v == u.edges[e].a || v == u.edges[e].b) continue;
        const Vec3 x = out.v[u.first[v]];
        const double s = (x - p).dot(q - p) / (L * L);
        if (s <= 1e-6 || s >= 1 - 1e-6 || (p + (q - p) * s - x).length() > dist) continue;
        // Not the third corner of the very same face.
        const auto& f = out.f[u.edges[e].uses[0][0]];
        bool own = false;
        for (int k = 0; k < f.size(); ++k) own |= u.at[f[k]] == int(v);
        if (own) continue;
        auto [it, fresh] = hit.emplace(e, std::pair{std::abs(s - 0.5), int(v)});
        if (!fresh && std::abs(s - 0.5) < it->second.first) it->second = {std::abs(s - 0.5), int(v)};
      }
    }
    if (hit.empty()) break;
    std::set<int> used;
    Mesh next = out;
    dropLooks(next);
    for (auto& [e, h] : hit) {
      const auto& U = u.edges[e].uses[0];
      if (!used.insert(U[0]).second) continue;
      const auto f = out.f[U[0]];
      const int mid = copyVertex(next, next, u.first[h.second]), n = f.size(), s = U[1];
      if (n == 3) {
        next.f[U[0]] = {f[s], mid, f[(s + 2) % 3]};
        next.f.push_back({mid, f[(s + 1) % 3], f[(s + 2) % 3]});
      } else {
        next.f[U[0]] = {f[s], mid, f[(s + 3) % 4]};
        next.f.push_back({mid, f[(s + 1) % 4], f[(s + 2) % 4]});
        next.f.push_back({mid, f[(s + 2) % 4], f[(s + 3) % 4]});
        if (!next.faceColor.empty()) next.faceColor.push_back(next.faceColor[U[0]]);
      }
      if (!next.faceColor.empty()) next.faceColor.push_back(next.faceColor[U[0]]);
    }
    next.ngons.clear();
    even(next);
    out = std::move(next);
  }
  if (closedEdges) {
    Topology u(out);
    int after = int(std::count_if(u.edges.begin(), u.edges.end(), [](auto& e) { return e.uses.size() == 1; }));
    *closedEdges = before - after;
  }
  return out;
}

Mesh offset(const Mesh& m, double dist, bool solid) {
  Topology t(m);
  // Each place moves so that the planes around it move by the distance (least squares), within reason.
  std::vector<Vec3> dir(t.first.size());
  std::vector<std::vector<Vec3>> planes(t.first.size());
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    const Vec3 n = faceNormal(m, int(i));
    if (n.length() < 0.5) continue;
    for (int k = 0; k < m.f[i].size(); ++k) {
      auto& p = planes[t.at[m.f[i][k]]];
      if (std::none_of(p.begin(), p.end(), [&](auto& q) { return q.dot(n) > 1 - 1e-9; })) p.push_back(n);
    }
  }
  for (std::size_t i = 0; i < dir.size(); ++i) {
    Vec3 d{};
    for (auto& n : planes[i]) d += n;
    d = d.normalized();
    // Kaczmarz steps toward d.n = 1 for every plane there.
    if (planes[i].size() > 1)
      for (int k = 0; k < 200; ++k) {
        double off = 0;
        for (auto& n : planes[i]) {
          const double r = 1 - d.dot(n);
          off = std::max(off, std::abs(r));
          d += n * r;
        }
        if (off < 1e-10) break;
      }
    if (d.length() > 4) d = d.normalized() * 4;  // knife edges
    dir[i] = d;
  }
  Mesh moved = m;
  dropLooks(moved);
  for (std::size_t i = 0; i < m.v.size(); ++i) moved.v[i] = m.v[i] + dir[t.at[i]] * dist;
  if (!solid) return moved;
  // The two skins, and walls along the open borders.
  Mesh in = dist > 0 ? flipped(m) : m, out = dist > 0 ? moved : flipped(moved);
  dropLooks(in), dropLooks(out);
  Mesh both = joined({std::make_shared<Mesh>(in), std::make_shared<Mesh>(out)});
  const int nv = int(m.v.size());
  for (auto& e : t.edges) {
    if (e.uses.size() != 1) continue;
    const auto& f = m.f[e.uses[0][0]];
    int a = f[e.uses[0][1]], b = f[(e.uses[0][1] + 1) % f.size()];
    if (dist < 0) std::swap(a, b);
    const int k = int(both.v.size());
    for (int x : {a, b, b + nv, a + nv}) copyVertex(both, both, x);
    both.f.push_back({k, k + 1, k + 2, k + 3});
    if (!both.faceColor.empty()) both.faceColor.push_back(both.faceColor[e.uses[0][0]]);
  }
  both.ngons.clear();
  return both;
}

Mesh extruded(const Mesh& m, const std::vector<int>& faces, const Vec3& by, bool keep) {
  auto on = marks(m.f.size(), faces);
  Topology t(m);
  Mesh out = m;
  dropLooks(out);
  out.ngons.clear();
  std::unordered_map<int, int> up;
  auto lifted = [&](int v) {
    auto [it, fresh] = up.emplace(v, 0);
    if (fresh) it->second = copyVertex(out, out, v), out.v.back() += by;
    return it->second;
  };
  Vec3 n{};
  for (std::size_t i = 0; i < m.f.size(); ++i)
    if (on[i]) n += faceNormal(m, int(i)) * faceArea(m, int(i));
  const bool under = n.dot(by) < 0;
  for (auto& e : t.edges) {
    // Walls rise where a chosen face borders on one that stays (or on nothing).
    int in = 0;
    std::array<int, 2> u{};
    for (auto& x : e.uses)
      if (on[x[0]]) ++in, u = x;
    if (in != 1) continue;
    const auto& f = m.f[u[0]];
    const int a = f[u[1]], b = f[(u[1] + 1) % f.size()];
    const int k = int(out.v.size());
    for (int x : {a, b}) copyVertex(out, out, x);
    for (int x : {b, a}) copyVertex(out, out, x), out.v.back() += by;
    out.f.push_back({k, k + 1, k + 2, k + 3});
    if (!out.faceColor.empty()) out.faceColor.push_back(out.faceColor[u[0]]);
  }
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    if (!on[i]) continue;
    Mesh::Face f = m.f[i];
    for (int k = 0; k < 4; ++k) f[k] = lifted(f[k]);
    if (keep) {
      // The old face stays as the bottom, looking the other way.
      auto& g = out.f[i];
      g = g.quad() ? Mesh::Face{g.a, g.d, g.c, g.b} : Mesh::Face{g.a, g.c, g.b};
      out.f.push_back(f);
      if (!out.faceColor.empty()) out.faceColor.push_back(out.faceColor[i]);
    } else {
      out.f[i] = f;
    }
  }
  out = compact(out);
  if (under && keep) out = flipped(out);
  return out;
}

Mesh swapEdge(const Mesh& m, int edge) {
  Topology t(m);
  if (edge < 0 || edge >= int(t.edges.size())) throw GeometryError("the mesh has no such edge");
  const auto& e = t.edges[edge];
  if (e.uses.size() != 2) throw GeometryError("only an edge between two faces can be swapped");
  const auto [fa, s] = e.uses[0];
  const auto [fb, r] = e.uses[1];
  const auto a = m.f[fa], b = m.f[fb];
  if (a.quad() || b.quad()) throw GeometryError("the edge must lie between two triangles");
  const int p = a[s], q = a[(s + 1) % 3], x = a[(s + 2) % 3], y = b[(r + 2) % 3];
  Mesh out = m;
  dropLooks(out);
  out.f[fa] = {x, p, y}, out.f[fb] = {y, q, x};
  const Vec3 n = faceNormal(m, fa) + faceNormal(m, fb);
  if (faceNormal(out, fa).dot(n) <= 0 || faceNormal(out, fb).dot(n) <= 0) throw GeometryError("swapping this edge would fold the mesh over");
  return compact(out);
}

Mesh splitEdge(const Mesh& m, int edge, const Vec3& at) {
  Topology t(m);
  if (edge < 0 || edge >= int(t.edges.size())) throw GeometryError("the mesh has no such edge");
  Mesh out = m;
  dropLooks(out);
  out.ngons.clear();
  std::map<std::array<int, 2>, int> made;  // one new vertex for faces that share theirs
  for (auto& u : t.edges[edge].uses) {
    const auto f = m.f[u[0]];
    const int n = f.size(), s = u[1], a = f[s], b = f[(s + 1) % n];
    auto k = std::minmax(a, b);
    auto [it, fresh] = made.emplace(std::array<int, 2>{k.first, k.second}, 0);
    if (fresh) it->second = copyVertex(out, out, a), out.v.back() = at;
    const int mid = it->second;
    std::vector<Mesh::Face> g;
    if (n == 3) g = {{a, mid, f[(s + 2) % 3]}, {mid, b, f[(s + 2) % 3]}};
    else g = {{a, mid, f[(s + 3) % 4]}, {mid, b, f[(s + 2) % 4]}, {mid, f[(s + 2) % 4], f[(s + 3) % 4]}};
    out.f[u[0]] = g[0];
    for (std::size_t i = 1; i < g.size(); ++i) {
      out.f.push_back(g[i]);
      if (!out.faceColor.empty()) out.faceColor.push_back(out.faceColor[u[0]]);
    }
  }
  return out;
}

Mesh collapseEdges(const Mesh& m, const std::vector<int>& edges) {
  Topology t(m);
  Groups g(t.first.size());
  for (int e : edges)
    if (e >= 0 && e < int(t.edges.size())) g.join(t.edges[e].a, t.edges[e].b);
  std::vector<int> to(t.first.size()), k(t.first.size(), 0);
  std::vector<Vec3> place(t.first.size());
  for (std::size_t i = 0; i < to.size(); ++i) to[i] = g.find(int(i)), place[to[i]] += m.v[t.first[i]], ++k[to[i]];
  for (std::size_t i = 0; i < to.size(); ++i)
    if (k[i] > 1) place[i] = place[i] / k[i];
  return collapsed(m, t, to, place);
}

Mesh collapseFaces(const Mesh& m, const std::vector<int>& faces) {
  Topology t(m);
  std::vector<int> e;
  for (int f : faces)
    if (f >= 0 && f < int(m.f.size()))
      for (int s : t.sides[f])
        if (s >= 0) e.push_back(s);
  return collapseEdges(m, e);
}

Mesh collapseVertex(const Mesh& m, int v) {
  Topology t(m);
  if (v < 0 || v >= t.count()) throw GeometryError("the mesh has no such vertex");
  // To the neighbour that disturbs the faces around least.
  double best = 1e300;
  int to = -1;
  std::vector<int> ids(t.first.size());
  std::vector<Vec3> place;
  for (int i : t.first) place.push_back(m.v[i]);
  for (auto& e : t.edges) {
    if (e.a != v && e.b != v) continue;
    const int w = e.a == v ? e.b : e.a;
    double bad = 0;
    for (std::size_t f = 0; f < m.f.size(); ++f) {
      bool has = false;
      Mesh one;
      for (int k = 0; k < m.f[f].size(); ++k) {
        const int p = t.at[m.f[f][k]];
        has |= p == v;
        one.v.push_back(place[p == v ? w : p]);
      }
      if (!has) continue;
      one.f = {m.f[f].quad() ? Mesh::Face{0, 1, 2, 3} : Mesh::Face{0, 1, 2}};
      if (faceArea(one, 0) < 1e-12) continue;
      bad += 1 - faceNormal(one, 0).dot(faceNormal(m, int(f)));
    }
    bad = bad * 1e3 + (place[v] - place[w]).length() * 1e-6;
    if (bad < best) best = bad, to = w;
  }
  if (to < 0) throw GeometryError("the vertex belongs to no edge");
  std::iota(ids.begin(), ids.end(), 0);
  ids[v] = to;
  return collapsed(m, t, ids, place);
}

Mesh mergeTwo(const Mesh& m, int a, int b) {
  Topology t(m);
  if (a == b || a < 0 || b < 0 || a >= int(m.f.size()) || b >= int(m.f.size())) throw GeometryError("pick two different faces");
  if (m.f[a].quad() || m.f[b].quad()) throw GeometryError("only two triangles can be merged into one face");
  for (auto& e : t.edges) {
    int s = -1, r = -1;
    for (auto& u : e.uses) {
      if (u[0] == a) s = u[1];
      if (u[0] == b) r = u[1];
    }
    if (s < 0 || r < 0) continue;
    const auto &f = m.f[a], &g = m.f[b];
    Mesh out = m;
    dropLooks(out);
    out.f[a] = {f[(s + 2) % 3], f[s], g[(r + 2) % 3], f[(s + 1) % 3]};
    return withoutFaces(out, {b});
  }
  throw GeometryError("the two triangles must share an edge");
}

// ---- fewer faces: edges collapse in the order of the error they cause (quadric error metric) --

Mesh reduced(const Mesh& src, int target, bool keepBorder) {
  Mesh m = welded(triangulated(withoutDegenerate(src, 1e-12)), 180);
  m.color.clear(), m.uv.clear(), m.faceColor.clear(), m.ngons.clear();
  target = std::max(target, 4);
  if (int(m.f.size()) <= target) return m;
  using Q = std::array<double, 10>;  // symmetric 4x4
  auto plane = [](const Vec3& n, const Vec3& p, double w) {
    const double d = -n.dot(p);
    return Q{w * n.x * n.x, w * n.x * n.y, w * n.x * n.z, w * n.x * d, w * n.y * n.y, w * n.y * n.z, w * n.y * d, w * n.z * n.z, w * n.z * d, w * d * d};
  };
  auto add = [](Q& a, const Q& b) {
    for (int i = 0; i < 10; ++i) a[i] += b[i];
  };
  const Vec3 origin = box(m).center();
  for (auto& p : m.v) p = p - origin;
  const std::size_t nv = m.v.size();
  std::vector<Q> q(nv, Q{});
  std::vector<std::vector<int>> at(nv);
  std::vector<char> alive(m.f.size(), 1), edgeVertex(nv, 0);
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    const Q k = plane(faceNormal(m, int(i)), m.v[m.f[i].a], faceArea(m, int(i)));
    for (int c = 0; c < 3; ++c) add(q[m.f[i][c]], k), at[m.f[i][c]].push_back(int(i));
  }
  {
    Topology t(m);
    for (auto& e : t.edges)
      if (e.uses.size() != 2) {
        const auto& f = m.f[e.uses[0][0]];
        const int a = f[e.uses[0][1]], b = f[(e.uses[0][1] + 1) % 3];
        const Vec3 d = m.v[b] - m.v[a];
        const Q k = plane(d.cross(faceNormal(m, e.uses[0][0])).normalized(), m.v[a], d.dot(d) * (keepBorder ? 100 : 1));
        add(q[a], k), add(q[b], k);
        edgeVertex[a] = edgeVertex[b] = 1;
      }
  }
  auto err = [](const Q& a, const Vec3& p) {
    return p.x * (a[0] * p.x + 2 * (a[1] * p.y + a[2] * p.z + a[3])) + p.y * (a[4] * p.y + 2 * (a[5] * p.z + a[6])) +
           p.z * (a[7] * p.z + 2 * a[8]) + a[9];
  };
  struct Try {
    double cost;
    int a, b, sa, sb;
    Vec3 p;
    bool operator<(const Try& o) const { return cost > o.cost; }
  };
  std::vector<int> stamp(nv, 0);
  std::priority_queue<Try> heap;
  auto consider = [&](int a, int b) {
    if (a > b) std::swap(a, b);
    Q s = q[a];
    add(s, q[b]);
    // The best place solves a 3x3 system; else the better of the ends and the middle.
    const double det = s[0] * (s[4] * s[7] - s[5] * s[5]) - s[1] * (s[1] * s[7] - s[5] * s[2]) + s[2] * (s[1] * s[5] - s[4] * s[2]);
    const Vec3 mid = (m.v[a] + m.v[b]) * 0.5;
    const double L = (m.v[a] - m.v[b]).length();
    std::vector<Vec3> tryAt{m.v[a], m.v[b], mid};
    const double tr = s[0] + s[4] + s[7];
    if (std::abs(det) > 1e-6 * tr * tr * tr) {
      const Vec3 r{-s[3], -s[6], -s[8]};
      Vec3 p{(r.x * (s[4] * s[7] - s[5] * s[5]) - s[1] * (r.y * s[7] - s[5] * r.z) + s[2] * (r.y * s[5] - s[4] * r.z)) / det,
             (s[0] * (r.y * s[7] - s[5] * r.z) - r.x * (s[1] * s[7] - s[5] * s[2]) + s[2] * (s[1] * r.z - r.y * s[2])) / det,
             (s[0] * (s[4] * r.z - r.y * s[5]) - s[1] * (s[1] * r.z - r.y * s[2]) + r.x * (s[1] * s[5] - s[4] * s[2])) / det};
      if ((p - mid).length() < 2 * L) tryAt.push_back(p);
    }
    Try t{1e300, a, b, stamp[a], stamp[b], mid};
    for (auto& p : tryAt)
      if (double e = std::max(0.0, err(s, p)) + 1e-9 * L * L * L * L; e < t.cost) t.cost = e, t.p = p;
    heap.push(t);
  };
  for (auto& f : m.f)
    for (int c = 0; c < 3; ++c)
      if (f[c] < f[(c + 1) % 3] || edgeVertex[f[c]]) consider(f[c], f[(c + 1) % 3]);
  int left = int(m.f.size());
  while (left > target && !heap.empty()) {
    const Try t = heap.top();
    heap.pop();
    if (stamp[t.a] != t.sa || stamp[t.b] != t.sb) continue;
    // Both ends may share only the vertices of the faces between them, else the mesh pinches.
    std::set<int> ra, rb, shared;
    int between = 0;
    for (int f : at[t.a])
      if (alive[f]) {
        bool has = false;
        for (int c = 0; c < 3; ++c) ra.insert(m.f[f][c]), has |= m.f[f][c] == t.b;
        between += has;
      }
    for (int f : at[t.b])
      if (alive[f])
        for (int c = 0; c < 3; ++c) rb.insert(m.f[f][c]);
    if (!ra.count(t.b)) continue;
    int common = 0;
    for (int v : ra) common += v != t.a && v != t.b && rb.count(v);
    if (common != between) continue;
    if (edgeVertex[t.a] && edgeVertex[t.b] && between != 1) continue;
    bool folds = false;
    for (int end : {t.a, t.b})
      for (int f : at[end]) {
        if (!alive[f] || folds) continue;
        Vec3 p[3], o[3];
        bool both = false;
        for (int c = 0; c < 3; ++c) {
          const int v = m.f[f][c];
          both |= v == (end == t.a ? t.b : t.a);
          o[c] = m.v[v], p[c] = v == end ? t.p : m.v[v];
        }
        if (both) continue;
        const Vec3 n0 = (o[1] - o[0]).cross(o[2] - o[0]).normalized(), n1 = (p[1] - p[0]).cross(p[2] - p[0]).normalized();
        if (n0.dot(n1) < 0.2) folds = true;
      }
    if (folds) continue;
    m.v[t.a] = t.p;
    add(q[t.a], q[t.b]);
    edgeVertex[t.a] |= edgeVertex[t.b];
    for (int f : at[t.b]) {
      if (!alive[f]) continue;
      bool both = false;
      for (int c = 0; c < 3; ++c) both |= m.f[f][c] == t.a;
      if (both) {
        alive[f] = 0, --left;
        continue;
      }
      for (int c = 0; c < 3; ++c)
        if (m.f[f][c] == t.b) m.f[f][c] = t.a;
      m.f[f].d = m.f[f].c;
      at[t.a].push_back(f);
    }
    at[t.b].clear();
    ++stamp[t.a], ++stamp[t.b];
    std::erase_if(at[t.a], [&](int f) { return !alive[f]; });
    std::set<int> around;
    for (int f : at[t.a])
      for (int c = 0; c < 3; ++c)
        if (m.f[f][c] != t.a) around.insert(m.f[f][c]);
    for (int v : around) consider(t.a, v);
  }
  std::vector<int> keep;
  for (std::size_t i = 0; i < alive.size(); ++i)
    if (alive[i]) keep.push_back(int(i));
  Mesh out = withFaces(m, keep);
  for (auto& p : out.v) p = p + origin;
  return out;
}

Mesh subdivided(const Mesh& m, int times) {
  Mesh out = m;
  for (int r = 0; r < times; ++r) {
    if (out.f.size() > 1000000) throw GeometryError("the mesh would get too large");
    Mesh n = out;
    dropLooks(n);
    n.f.clear(), n.ngons.clear(), n.faceColor.clear();
    std::map<std::array<int, 2>, int> made;
    auto mid = [&](int a, int b) {
      auto k = std::minmax(a, b);
      auto [it, fresh] = made.emplace(std::array<int, 2>{k.first, k.second}, 0);
      if (fresh) {
        it->second = copyVertex(n, n, a);
        n.v.back() = (n.v[a] + n.v[b]) * 0.5;
        if (!n.uv.empty()) n.uv.back() = {(n.uv[a][0] + n.uv[b][0]) / 2, (n.uv[a][1] + n.uv[b][1]) / 2};
      }
      return it->second;
    };
    for (std::size_t i = 0; i < out.f.size(); ++i) {
      const auto& f = out.f[i];
      const int ab = mid(f.a, f.b), bc = mid(f.b, f.c);
      if (!f.quad()) {
        const int ca = mid(f.c, f.a);
        for (auto g : {Mesh::Face{f.a, ab, ca}, {ab, f.b, bc}, {ca, bc, f.c}, {ab, bc, ca}}) n.f.push_back(g);
      } else {
        const int cd = mid(f.c, f.d), da = mid(f.d, f.a), c = copyVertex(n, n, f.a);
        n.v[c] = faceCentre(out, int(i));
        for (auto g : {Mesh::Face{f.a, ab, c, da}, {ab, f.b, bc, c}, {c, bc, f.c, cd}, {da, c, cd, f.d}}) n.f.push_back(g);
      }
      if (!out.faceColor.empty())
        for (int k = 0; k < 4; ++k) n.faceColor.push_back(out.faceColor[i]);
    }
    out = std::move(n);
  }
  return out;
}

std::vector<int> facesBy(const Mesh& m, By what, double lo, double hi, const Vec3& up) {
  std::vector<int> out;
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    const auto& f = m.f[i];
    double shortest = 1e300, longest = 0;
    for (int k = 0; k < f.size(); ++k) {
      const double l = (m.v[f[(k + 1) % f.size()]] - m.v[f[k]]).length();
      shortest = std::min(shortest, l), longest = std::max(longest, l);
    }
    double x = 0;
    switch (what) {
      case By::Area: x = faceArea(m, int(i)); break;
      case By::Aspect: {
        const double a = faceArea(m, int(i));
        x = a > 0 ? longest * longest / a * (f.quad() ? 1 : 0.5) : 1e300;  // 1 for a square and for half of one
        break;
      }
      case By::EdgeLength:
        for (int k = 0; k < f.size(); ++k) {
          const double l = (m.v[f[(k + 1) % f.size()]] - m.v[f[k]]).length();
          if (l >= lo && l <= hi) {
            out.push_back(int(i));
            break;
          }
        }
        continue;
      case By::Draft: x = std::asin(std::clamp(faceNormal(m, int(i)).dot(up.normalized()), -1.0, 1.0)) * 180 / kPi; break;
    }
    if (x >= lo && x <= hi) out.push_back(int(i));
  }
  return out;
}

std::vector<int> connected(const Mesh& m, int face, double angle) {
  Topology t(m);
  std::vector<char> in(m.f.size(), 0);
  std::vector<int> g{face};
  in[face] = 1;
  for (std::size_t k = 0; k < g.size(); ++k)
    for (int e : t.sides[g[k]])
      if (e >= 0)
        for (auto& u : t.edges[e].uses)
          if (!in[u[0]] && angleBetween(faceNormal(m, g[k]), faceNormal(m, u[0])) <= angle) in[u[0]] = 1, g.push_back(u[0]);
  std::sort(g.begin(), g.end());
  return g;
}

// ---- what a mesh looks like, carried over an edit ------------------------------------------------------

Mesh keptLooks(Mesh now, const std::vector<MeshPtr>& was) {
  bool hasUv = false, hasColour = false, hasFaceColour = false, hasHard = false;
  struct Old {
    const Mesh* m;
    int f, base;  // face, and the number of the mesh's first vertex among all
  };
  std::vector<Old> old;
  meshtree::Tris tris;
  std::vector<int> triFace;
  BBox all;
  int vertices = 0;
  for (auto& m : was) {
    if (!m) continue;
    hasUv |= !m->uv.empty(), hasColour |= !m->color.empty(), hasFaceColour |= !m->faceColor.empty();
    const int fb = int(old.size()), vb = int(tris.v.size());
    for (int f = 0; f < int(m->f.size()); ++f) old.push_back({m.get(), f, vertices});
    tris.v.insert(tris.v.end(), m->v.begin(), m->v.end());
    std::vector<int> face;
    for (auto& t : triangles(*m, &face)) tris.t.push_back({t[0] + vb, t[1] + vb, t[2] + vb});
    for (int f : face) triFace.push_back(f + fb);
    for (auto& v : m->v) all.add(v);
    vertices += int(m->v.size());
  }
  if (old.empty()) return now;
  const double tol = std::max(1e-9, all.diagonal() * 1e-7), reach = tol * 20;

  // The old places, each one number however many vertices lie there.
  std::map<std::array<long long, 3>, std::vector<std::pair<Vec3, int>>> cells;
  int places = 0;
  auto cell = [&](const Vec3& p) {
    return std::array<long long, 3>{std::llround(p.x / reach), std::llround(p.y / reach), std::llround(p.z / reach)};
  };
  auto find = [&](const Vec3& p) {
    const auto c = cell(p);
    for (long long x = -1; x <= 1; ++x)
      for (long long y = -1; y <= 1; ++y)
        for (long long z = -1; z <= 1; ++z)
          if (auto it = cells.find({c[0] + x, c[1] + y, c[2] + z}); it != cells.end())
            for (auto& [q, k] : it->second)
              if ((q - p).length() <= reach) return k;
    return -1;
  };
  std::vector<std::vector<int>> pid(old.size());
  std::vector<Vec3> oldNormal(old.size());
  std::map<std::vector<int>, int> bySet;
  std::map<int, std::vector<int>> facesAt;
  std::map<std::pair<int, int>, std::vector<std::array<int, 2>>> oldEdges;  // the two vertices each face uses
  for (std::size_t i = 0; i < old.size(); ++i) {
    const Mesh& m = *old[i].m;
    const Mesh::Face& f = m.f[std::size_t(old[i].f)];
    for (int k = 0; k < f.size(); ++k) {
      const Vec3& p = m.v[std::size_t(f[k])];
      int at = find(p);
      if (at < 0) at = places++, cells[cell(p)].push_back({p, at});
      pid[i].push_back(at);
      facesAt[at].push_back(int(i));
    }
    for (int k = 0; k < f.size(); ++k) {
      int a = pid[i][std::size_t(k)], b = pid[i][std::size_t((k + 1) % f.size())];
      std::array<int, 2> use{old[i].base + f[k], old[i].base + f[(k + 1) % f.size()]};
      if (a > b) std::swap(a, b), std::swap(use[0], use[1]);
      oldEdges[{a, b}].push_back(use);
    }
    oldNormal[i] = faceNormal(m, old[i].f);
    auto key = pid[i];
    std::sort(key.begin(), key.end());
    bySet.emplace(key, int(i));
  }
  auto hard = [](const std::vector<std::array<int, 2>>& u) { return u.size() == 2 && u[0] != u[1]; };
  for (auto& [e, u] : oldEdges) hasHard |= hard(u);
  if (!hasUv && !hasColour && !hasFaceColour && !hasHard) return now;

  const meshtree::Tree tree(tris);
  // The nearest point of one old face.
  auto onFace = [&](int i, const Vec3& p, Vec3& at, int* second = nullptr) {
    const Mesh& m = *old[std::size_t(i)].m;
    const Mesh::Face& f = m.f[std::size_t(old[std::size_t(i)].f)];
    double best = 1e300;
    for (int half = 0; half < (f.quad() ? 2 : 1); ++half) {
      const Vec3 q = meshtree::nearestOn(p, m.v[std::size_t(f[0])], m.v[std::size_t(f[half + 1])], m.v[std::size_t(f[half + 2])]);
      if (const double d = (q - p).length(); d < best) {
        best = d, at = q;
        if (second) *second = half;
      }
    }
    return best;
  };

  // Which old face each new one comes from.
  std::vector<int> source(now.f.size(), 0);
  std::vector<Vec3> newNormal(now.f.size());
  std::vector<std::vector<int>> newPid(now.f.size());
  for (std::size_t g = 0; g < now.f.size(); ++g) {
    work::check();
    const Mesh::Face& f = now.f[g];
    Vec3 centre;
    bool known = true;
    for (int k = 0; k < f.size(); ++k) {
      newPid[g].push_back(find(now.v[std::size_t(f[k])]));
      known &= newPid[g].back() >= 0;
      centre += now.v[std::size_t(f[k])] / double(f.size());
    }
    const Vec3 n = newNormal[g] = faceNormal(now, int(g));
    if (known) {
      auto key = newPid[g];
      std::sort(key.begin(), key.end());
      if (g < old.size()) {
        auto mine = pid[g];
        std::sort(mine.begin(), mine.end());
        if (mine == key) {
          source[g] = int(g);
          continue;
        }
      }
      if (auto it = bySet.find(key); it != bySet.end()) {
        source[g] = it->second;
        continue;
      }
    }
    Vec3 at;
    int tri = -1;
    if (tree.nearest(centre, reach, at, &tri) < reach && tri >= 0 && n.dot(oldNormal[std::size_t(triFace[std::size_t(tri)])]) > 0.7) {
      source[g] = triFace[std::size_t(tri)];
      continue;
    }
    // A face moved straight out keeps its number and stays over where it was.
    if (g < old.size() && n.dot(oldNormal[g]) > 0.7) {
      onFace(int(g), centre, at);
      const Vec3 d = centre - at;
      if ((d - oldNormal[g] * d.dot(oldNormal[g])).length() <= reach) {
        source[g] = int(g);
        continue;
      }
    }
    // Otherwise the nearest one that lies the same way, among those it touches.
    std::vector<int> touching;
    for (int k : newPid[g])
      if (k >= 0) touching.insert(touching.end(), facesAt[k].begin(), facesAt[k].end());
    tri = -1;
    tree.nearest(centre, 1e300, at, &tri);
    if (tri >= 0) touching.push_back(triFace[std::size_t(tri)]);
    double best = 1e300;
    for (int i : touching) {
      const double d = (onFace(i, centre, at) + tol) * (2 - n.dot(oldNormal[std::size_t(i)]));
      if (d < best) best = d, source[g] = i;
    }
  }

  // What each corner of the new faces carries.
  struct Corner {
    std::array<double, 2> uv{0, 0};
    Color colour{};
  };
  std::vector<std::array<Corner, 4>> corner(now.f.size());
  auto take = [&](const Old& o, int v) {
    Corner c;
    if (!o.m->uv.empty()) c.uv = o.m->uv[std::size_t(v)];
    if (!o.m->color.empty()) c.colour = o.m->color[std::size_t(v)];
    return c;
  };
  // The values at a point of an old face's plane, from the triangle of the face nearest to it.
  auto read = [&](int i, const Vec3& p) {
    const Old& o = old[std::size_t(i)];
    const Mesh::Face& f = o.m->f[std::size_t(o.f)];
    Vec3 at;
    int half = 0;
    onFace(i, p, at, &half);
    const std::array<int, 3> t{f[0], f[half + 1], f[half + 2]};
    const Vec3 a = o.m->v[std::size_t(t[0])], e1 = o.m->v[std::size_t(t[1])] - a, e2 = o.m->v[std::size_t(t[2])] - a, d = p - a;
    const double d11 = e1.dot(e1), d12 = e1.dot(e2), d22 = e2.dot(e2), den = d11 * d22 - d12 * d12;
    double u = 0, v = 0;
    if (den > 0) u = (d22 * d.dot(e1) - d12 * d.dot(e2)) / den, v = (d11 * d.dot(e2) - d12 * d.dot(e1)) / den;
    const std::array<double, 3> w{1 - u - v, u, v};
    Corner c;
    double r = 0, g = 0, b = 0, al = 0;
    for (int k = 0; k < 3; ++k) {
      const Corner q = take(o, t[std::size_t(k)]);
      c.uv[0] += q.uv[0] * w[std::size_t(k)], c.uv[1] += q.uv[1] * w[std::size_t(k)];
      r += q.colour.r * w[std::size_t(k)], g += q.colour.g * w[std::size_t(k)];
      b += q.colour.b * w[std::size_t(k)], al += q.colour.a * w[std::size_t(k)];
    }
    auto byte = [](double x) { return std::uint8_t(std::clamp(std::lround(x), 0l, 255l)); };
    c.colour = Color{byte(r), byte(g), byte(b), byte(al)};
    return c;
  };
  for (std::size_t g = 0; g < now.f.size(); ++g) {
    const Mesh::Face& f = now.f[g];
    const int src = source[g];
    const Old& o = old[std::size_t(src)];
    const Mesh::Face& of = o.m->f[std::size_t(o.f)];
    for (int k = 0; k < f.size(); ++k) {
      const Vec3 p = now.v[std::size_t(f[k])];
      int same = -1;
      for (int j = 0; j < of.size(); ++j)
        if (pid[std::size_t(src)][std::size_t(j)] == newPid[g][std::size_t(k)]) same = j;
      Vec3 at;
      int tri = -1;
      if (same >= 0) {
        corner[g][std::size_t(k)] = take(o, of[same]);
      } else if (onFace(src, p, at) < reach) {
        corner[g][std::size_t(k)] = read(src, p);
      } else if (tree.nearest(p, reach, at, &tri) < reach && tri >= 0 &&
                 newNormal[g].dot(oldNormal[std::size_t(triFace[std::size_t(tri)])]) > 0.7) {
        corner[g][std::size_t(k)] = read(triFace[std::size_t(tri)], p);
      } else if (std::size_t(src) == g && of.size() == f.size()) {
        corner[g][std::size_t(k)] = take(o, of[k]);  // a moved face takes its picture along
      } else {
        corner[g][std::size_t(k)] = read(src, p);
      }
    }
  }

  // Corners at one point share a vertex across every edge that was, or should be, smooth.
  Groups join(now.f.size() * 4);
  std::map<std::pair<int, int>, std::vector<std::array<int, 3>>> edges;  // face, corner at the lower, at the higher
  for (std::size_t g = 0; g < now.f.size(); ++g) {
    const Mesh::Face& f = now.f[g];
    for (int k = 0; k < f.size(); ++k) {
      int a = k, b = (k + 1) % f.size();
      if (f[a] > f[b]) std::swap(a, b);
      edges[{f[a], f[b]}].push_back({int(g), a, b});
    }
  }
  // Values read off neighbouring old faces at one point differ a little; a real seam jumps by far more.
  std::array<double, 2> lo{1e300, 1e300}, hi{-1e300, -1e300};
  for (auto& m : was)
    if (m)
      for (auto& t : m->uv)
        for (int i = 0; i < 2; ++i) lo[std::size_t(i)] = std::min(lo[std::size_t(i)], t[std::size_t(i)]), hi[std::size_t(i)] = std::max(hi[std::size_t(i)], t[std::size_t(i)]);
  const double nearU = std::max(1e-9, (hi[0] - lo[0]) / 100), nearV = std::max(1e-9, (hi[1] - lo[1]) / 100);
  auto equal = [&](const Corner& a, const Corner& b) {
    auto close = [](int x, int y) { return std::abs(x - y) <= 2; };
    return (!hasUv || (std::abs(a.uv[0] - b.uv[0]) < nearU && std::abs(a.uv[1] - b.uv[1]) < nearV)) &&
           (!hasColour || (close(a.colour.r, b.colour.r) && close(a.colour.g, b.colour.g) && close(a.colour.b, b.colour.b) && close(a.colour.a, b.colour.a)));
  };
  for (auto& [e, u] : edges) {
    if (u.size() != 2) continue;
    const int g = u[0][0], h = u[1][0];
    int pa = newPid[std::size_t(g)][std::size_t(u[0][1])], pb = newPid[std::size_t(g)][std::size_t(u[0][2])];
    if (pa > pb) std::swap(pa, pb);
    bool smooth = true;
    if (auto it = pa >= 0 && pb >= 0 ? oldEdges.find({pa, pb}) : oldEdges.end(); it != oldEdges.end()) {
      smooth = !hard(it->second);
    } else {
      // A new edge: sharp between faces that met sharply, and at a fold of a mesh that has sharp edges.
      const int a = source[std::size_t(g)], b = source[std::size_t(h)];
      if (a != b)
        for (int k : pid[std::size_t(a)])
          for (int l : pid[std::size_t(a)])
            if (k < l && std::count(pid[std::size_t(b)].begin(), pid[std::size_t(b)].end(), k) &&
                std::count(pid[std::size_t(b)].begin(), pid[std::size_t(b)].end(), l))
              if (auto s = oldEdges.find({k, l}); s != oldEdges.end() && hard(s->second)) smooth = false;
      if (hasHard && angleBetween(newNormal[std::size_t(g)], newNormal[std::size_t(h)]) > 30) smooth = false;
    }
    if (!smooth) continue;
    for (int end : {1, 2}) {
      const int i = u[0][std::size_t(end)], j = u[1][std::size_t(end)];
      if (equal(corner[std::size_t(g)][std::size_t(i)], corner[std::size_t(h)][std::size_t(j)])) join.join(g * 4 + i, h * 4 + j);
    }
  }

  // One vertex for each group, in the order of the points they came from.
  std::vector<std::vector<int>> at(now.v.size());
  for (std::size_t g = 0; g < now.f.size(); ++g)
    for (int k = 0; k < now.f[g].size(); ++k) at[std::size_t(now.f[g][k])].push_back(int(g) * 4 + k);
  Mesh out;
  out.ngons = now.ngons;
  std::vector<std::array<int, 4>> vertex(now.f.size());
  for (std::size_t v = 0; v < now.v.size(); ++v) {
    std::map<int, int> made;
    auto add = [&](const Corner& c) {
      out.v.push_back(now.v[v]);
      if (hasUv) out.uv.push_back(c.uv);
      if (hasColour) out.color.push_back(c.colour);
      return int(out.v.size()) - 1;
    };
    for (int c : at[v]) {
      const int root = join.find(c);
      auto it = made.find(root);
      if (it == made.end()) it = made.emplace(root, add(corner[std::size_t(c / 4)][std::size_t(c % 4)])).first;
      vertex[std::size_t(c / 4)][std::size_t(c % 4)] = it->second;
    }
    if (at[v].empty()) add(Corner{});
  }
  for (std::size_t g = 0; g < now.f.size(); ++g) {
    Mesh::Face f = now.f[g];
    const int n = f.size();
    for (int k = 0; k < n; ++k) f[k] = vertex[g][std::size_t(k)];
    if (n == 3) f.d = f.c;
    out.f.push_back(f);
    if (hasFaceColour) {
      const Old& o = old[std::size_t(source[g])];
      out.faceColor.push_back(o.m->faceColor.empty() ? Color{} : o.m->faceColor[std::size_t(o.f)]);
    }
  }
  return out;
}

}  // namespace ak::mesh
