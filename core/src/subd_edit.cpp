// Making and changing the cages of SubD objects: see subd.hpp.
#include <akriti/subd.hpp>

#include "command_helpers.hpp"

#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ak::subd {

using cmdutil::kPi;

namespace {
using std::size_t;
size_t S(int i) { return size_t(i); }

Vec3 normalOf(const SubD& s, const std::vector<int>& f) {   // as long as twice the area
  Vec3 n;
  for (size_t k = 0; k < f.size(); ++k) n += s.v[S(f[k])].cross(s.v[S(f[(k + 1) % f.size()])]);
  // About the first corner, so that far places do not spoil it.
  Vec3 q;
  for (size_t k = 1; k + 1 < f.size(); ++k) q += (s.v[S(f[k])] - s.v[S(f[0])]).cross(s.v[S(f[k + 1])] - s.v[S(f[0])]);
  return q;
}
Vec3 unit(const Vec3& v) { return v.length() > 1e-300 ? v.normalized() : Vec3{}; }

// Where a corner goes when both sides move inwards (to the left, seen from the normal) by `d`.
Vec3 mitre(const Vec3& before, const Vec3& p, const Vec3& after, const Vec3& n, double d) {
  const Vec3 a = unit(n.cross(unit(p - before))), b = unit(n.cross(unit(after - p)));
  const double c = 1 + a.dot(b);
  return p + (a + b) * (d / std::max(c, 0.3));
}

double sizeOf(const SubD& s) {
  BBox b;
  for (auto& p : s.v) b.add(p);
  return b.valid() ? std::max(b.diagonal(), 1e-9) : 1;
}

// Puts points into the sides of faces: `on` gives the points to pass from the lower end to the higher.
std::vector<std::vector<int>> withPointsOnSides(const SubD& s, const Net& n, const std::map<int, std::vector<int>>& on, const std::set<int>& skip) {
  std::vector<std::vector<int>> out;
  for (size_t i = 0; i < s.f.size(); ++i) {
    const auto& f = s.f[i];
    if (skip.count(int(i))) {
      out.push_back(f);
      continue;
    }
    std::vector<int> g;
    for (size_t k = 0; k < f.size(); ++k) {
      g.push_back(f[k]);
      const int e = n.faceEdges[i][k];
      if (auto it = on.find(e); it != on.end()) {
        if (n.edges[S(e)][0] == f[k]) g.insert(g.end(), it->second.begin(), it->second.end());
        else g.insert(g.end(), it->second.rbegin(), it->second.rend());
      }
    }
    out.push_back(g);
  }
  return out;
}
void splitCrease(SubD& s, const Net& n, int e, const std::vector<int>& in) {
  const Key k{n.edges[S(e)][0], n.edges[S(e)][1]};
  const double h = sharpness(s.crease, k);
  if (!s.crease.erase(k)) return;
  int last = k.first;
  for (int q : in) s.crease[key(last, q)] = h, last = q;
  s.crease[key(last, k.second)] = h;
}
}  // namespace

SubD compact(SubD s) {
  std::vector<int> to(s.v.size(), -1);
  std::vector<Vec3> v;
  for (auto& f : s.f)
    for (int& k : f) {
      if (to[S(k)] < 0) to[S(k)] = 0;
    }
  int n = 0;
  for (size_t i = 0; i < to.size(); ++i)
    if (to[i] == 0) to[i] = n++, v.push_back(s.v[i]);
  for (auto& f : s.f)
    for (int& k : f) k = to[S(k)];
  Creases c;
  for (auto& [k, h] : s.crease)
    if (const auto [a, b] = k; S(b) < to.size() && to[S(a)] >= 0 && to[S(b)] >= 0) sharpen(c, key(to[S(a)], to[S(b)]), h);
  std::set<int> q;
  for (int k : s.corner)
    if (S(k) < to.size() && to[S(k)] >= 0) q.insert(to[S(k)]);
  s.v = std::move(v), s.corner = std::move(q), s.crease.clear();
  const Net net(s);
  for (auto& [k, h] : c)
    if (net.byEnds.count(k)) s.crease[k] = h;
  return s;
}

std::set<int> pointsOf(const SubD& s, const Net& n, const std::set<int>& faces, const std::set<int>& edges, const std::set<int>& points) {
  std::set<int> r = points;
  for (int f : faces)
    if (f >= 0 && S(f) < s.f.size()) r.insert(s.f[S(f)].begin(), s.f[S(f)].end());
  for (int e : edges)
    if (e >= 0 && S(e) < n.edges.size()) r.insert(n.edges[S(e)][0]), r.insert(n.edges[S(e)][1]);
  return r;
}

namespace {
Vec3 turnedAbout(const Plane& axis, const Vec3& p, double angle) {
  const Vec3 q = p - axis.origin, z = axis.normal();
  const double x = q.dot(axis.xAxis), y = q.dot(axis.yAxis), c = std::cos(angle), s = std::sin(angle);
  return axis.origin + axis.xAxis * (x * c - y * s) + axis.yAxis * (x * s + y * c) + z * q.dot(z);
}

// Points by where they are.
struct Places {
  double tol;
  std::map<std::array<long, 3>, std::vector<int>> cells;
  const std::vector<Vec3>* v;
  std::array<long, 3> cell(const Vec3& p, int x = 0, int y = 0, int z = 0) const { return {std::lround(p.x / tol / 2) + x, std::lround(p.y / tol / 2) + y, std::lround(p.z / tol / 2) + z}; }
  Places(const std::vector<Vec3>& all, double t) : tol(t), v(&all) {
    for (size_t i = 0; i < all.size(); ++i) cells[cell(all[i])].push_back(int(i));
  }
  int at(const Vec3& p) const {
    for (int x = -1; x <= 1; ++x)
      for (int y = -1; y <= 1; ++y)
        for (int z = -1; z <= 1; ++z)
          if (auto it = cells.find(cell(p, x, y, z)); it != cells.end())
            for (int k : it->second)
              if (((*v)[S(k)] - p).length() <= tol) return k;
    return -1;
  }
};
}  // namespace

SubD moved(SubD s, const std::set<int>& points, const std::function<Vec3(const Vec3&)>& f) {
  const SubD was = s;
  for (int k : points) s.v[S(k)] = f(s.v[S(k)]);
  if (s.around && s.turns > 1) {
    // The first moved point of each round leads, the others follow in their places.
    const Plane& axis = *s.around;
    const Vec3 z = axis.normal();
    const double tol = sizeOf(was) * 1e-5, step = 2 * kPi / s.turns;
    const Places where(was.v, tol);
    std::set<int> done;
    for (int k : points) {
      if (!done.insert(k).second) continue;
      const Vec3 q = was.v[S(k)] - axis.origin;
      if ((q - z * q.dot(z)).length() < tol) {
        s.v[S(k)] = axis.origin + z * (s.v[S(k)] - axis.origin).dot(z);
        continue;
      }
      for (int i = 1; i < s.turns; ++i)
        if (const int twin = where.at(turnedAbout(axis, was.v[S(k)], i * step)); twin >= 0 && done.insert(twin).second) s.v[S(twin)] = turnedAbout(axis, s.v[S(k)], i * step);
    }
  }
  if (s.mirror) {
    // The twins of the moved points move as their mirror images.
    const Plane& p = *s.mirror;
    const Vec3 z = p.normal();
    auto image = [&](const Vec3& q) { return q - z * (2 * (q - p.origin).dot(z)); };
    const double tol = sizeOf(was) * 1e-6;
    for (int k : points) {
      const Vec3 q = image(was.v[S(k)]);
      for (size_t i = 0; i < was.v.size(); ++i)
        if (!points.count(int(i)) && (was.v[i] - q).length() < tol) s.v[i] = image(s.v[S(k)]);
      if (std::abs((was.v[S(k)] - p.origin).dot(z)) < tol) s.v[S(k)] = s.v[S(k)] - z * (s.v[S(k)] - p.origin).dot(z);
    }
  }
  return s;
}

SubD withoutFaces(const SubD& s, const std::set<int>& faces) {
  SubD r = s;
  r.f.clear();
  for (size_t i = 0; i < s.f.size(); ++i)
    if (!faces.count(int(i))) r.f.push_back(s.f[i]);
  if (r.f.empty()) throw GeometryError("that would leave nothing; Delete removes the whole object");
  return compact(std::move(r));
}

SubD dissolved(const SubD& s, const std::set<int>& edges) {
  const Net n(s);
  std::vector<int> group(s.f.size());
  std::iota(group.begin(), group.end(), 0);
  std::function<int(int)> root = [&](int i) { return group[S(i)] == i ? i : group[S(i)] = root(group[S(i)]); };
  for (int e : edges)
    for (size_t k = 1; k < n.edgeFaces[S(e)].size(); ++k) group[S(root(n.edgeFaces[S(e)][k]))] = root(n.edgeFaces[S(e)][0]);
  std::map<int, std::vector<int>> by;
  for (size_t i = 0; i < s.f.size(); ++i) by[root(int(i))].push_back(int(i));
  SubD r = s;
  r.f.clear();
  for (auto& [k, fs] : by) {
    if (fs.size() == 1) {
      r.f.push_back(s.f[S(fs[0])]);
      continue;
    }
    // Round the faces, without the sides they share.
    std::map<int, int> next;
    const std::set<int> in(fs.begin(), fs.end());
    for (int f : fs)
      for (size_t j = 0; j < s.f[S(f)].size(); ++j) {
        const int e = n.faceEdges[S(f)][j];
        int own = 0;
        for (int q : n.edgeFaces[S(e)]) own += in.count(q) ? 1 : 0;
        if (own > 1) continue;
        if (!next.emplace(s.f[S(f)][j], s.f[S(f)][(j + 1) % s.f[S(f)].size()]).second) throw GeometryError("the faces there cannot become one");
      }
    std::vector<int> loop;
    if (!next.empty())
      for (int v = next.begin()->first; loop.size() <= next.size(); v = next[v]) {
        if (!loop.empty() && v == loop[0]) break;
        loop.push_back(v);
      }
    if (loop.size() < 3 || loop.size() != next.size()) throw GeometryError("the faces there cannot become one");
    r.f.push_back(loop);
  }
  if (r.f.size() == s.f.size()) throw GeometryError("there is no face on the other side of that edge");
  std::set<Key> sides;
  for (auto& f : r.f)
    for (size_t j = 0; j < f.size(); ++j) sides.insert(key(f[j], f[(j + 1) % f.size()]));
  std::erase_if(r.crease, [&](auto& c) { return !sides.count(c.first); });
  return compact(std::move(r));
}

SubD extruded(const SubD& s, const std::set<int>& faces, const std::set<int>& openEdges, const std::function<Vec3(int, const Vec3&)>& to, std::vector<int>* made) {
  const Net n(s);
  SubD r = s;
  std::map<int, int> copy;
  auto up = [&](int k) {
    auto [it, fresh] = copy.try_emplace(k, int(r.v.size()));
    if (fresh) r.v.push_back(to(k, s.v[S(k)]));
    return it->second;
  };
  for (int i : faces) {
    auto& f = r.f[S(i)];
    for (int& k : f) k = up(k);
    if (made) made->push_back(i);
  }
  for (int i : faces)
    for (size_t k = 0; k < s.f[S(i)].size(); ++k) {
      const int a = s.f[S(i)][k], b = s.f[S(i)][(k + 1) % s.f[S(i)].size()], e = n.faceEdges[S(i)][k];
      int inside = 0;
      for (int q : n.edgeFaces[S(e)]) inside += faces.count(q) ? 1 : 0;
      if (inside < 2) r.f.push_back({a, b, up(b), up(a)});
      if (const double h = sharpness(s.crease, key(a, b)); h > 0) r.crease[key(up(a), up(b))] = h;
      if (inside < 2 && !faces.empty())
        for (int q : {a, b})
          if (s.corner.count(q)) r.corner.insert(up(q)), r.crease[key(q, up(q))] = kSharp;
    }
  for (int e : openEdges) {
    if (n.edgeFaces[S(e)].size() != 1) continue;
    const auto& f = s.f[S(n.edgeFaces[S(e)][0])];
    const auto [lo, hi] = n.edges[S(e)];
    int a = lo, b = hi;
    for (size_t k = 0; k < f.size(); ++k)
      if (f[k] == hi && f[(k + 1) % f.size()] == lo) a = hi, b = lo;
    r.f.push_back({b, a, up(a), up(b)});
    for (int q : {a, b})
      if (r.corner.count(q)) r.corner.erase(q), r.corner.insert(up(q));
  }
  return compact(std::move(r));
}

namespace {
// An inset larger than the face turns sides of the inner ring back on themselves.
void notTurnedOver(const SubD& before, const SubD& after, const std::set<int>& faces) {
  for (int i : faces) {
    if (std::size_t(i) >= after.f.size()) continue;
    const auto &a = before.f[std::size_t(i)], &b = after.f[std::size_t(i)];
    if (a.size() != b.size()) continue;
    for (std::size_t k = 0; k < a.size(); ++k) {
      const Vec3 was = before.v[std::size_t(a[(k + 1) % a.size()])] - before.v[std::size_t(a[k])];
      const Vec3 is = after.v[std::size_t(b[(k + 1) % b.size()])] - after.v[std::size_t(b[k])];
      if (was.length() > 1e-9 && was.dot(is) <= 0) throw GeometryError("that distance is more than the face can take");
    }
  }
}
}  // namespace

SubD inset(const SubD& s, const std::set<int>& faces, double d, bool each) {
  SubD r = s;
  if (each) {
    for (int i : faces) {
      const auto f = s.f[S(i)];
      const Vec3 n = unit(normalOf(s, f));
      std::vector<int> in;
      for (size_t k = 0; k < f.size(); ++k)
        in.push_back(int(r.v.size())), r.v.push_back(mitre(s.v[S(f[(k + f.size() - 1) % f.size()])], s.v[S(f[k])], s.v[S(f[(k + 1) % f.size()])], n, d));
      r.f[S(i)] = in;
      for (size_t k = 0; k < f.size(); ++k) r.f.push_back({f[k], f[(k + 1) % f.size()], in[(k + 1) % f.size()], in[k]});
    }
    notTurnedOver(s, r, faces);
    return r;
  }
  // The faces as one: only its rim moves.
  const Net n(s);
  std::map<int, int> before, after;
  std::map<int, Vec3> normal;
  for (int i : faces)
    for (size_t k = 0; k < s.f[S(i)].size(); ++k) {
      const int a = s.f[S(i)][k], b = s.f[S(i)][(k + 1) % s.f[S(i)].size()];
      normal[a] += normalOf(s, s.f[S(i)]);
      int inside = 0;
      for (int q : n.edgeFaces[S(n.faceEdges[S(i)][k])]) inside += faces.count(q) ? 1 : 0;
      if (inside < 2) after[a] = b, before[b] = a;
    }
  SubD out = extruded(s, faces, {}, [&](int k, const Vec3& p) {
    if (!after.count(k) || !before.count(k)) return p;
    return mitre(s.v[S(before[k])], p, s.v[S(after[k])], unit(normal[k]), d);
  });
  // Where extruding kept the numbering of the faces, each can be checked against what it was.
  if (out.f.size() >= s.f.size()) notTurnedOver(s, out, faces);
  return out;
}

SubD beveled(const SubD& s, const std::set<int>& picked, double distance, int segments, bool keepMiddle, bool* cut) {
  const Net n(s);
  std::set<int> edges;
  for (int e : picked)
    if (e >= 0 && n.edgeFaces[S(e)].size() == 2) edges.insert(e);
  if (edges.empty()) throw GeometryError("pick edges between two faces");
  segments = keepMiddle ? 2 : std::clamp(segments, 1, 16);
  std::vector<char> hit(s.v.size(), 0);
  for (int e : edges) hit[S(n.edges[S(e)][0])] = hit[S(n.edges[S(e)][1])] = 1;
  SubD r = s;
  r.f.clear();
  for (int e : edges) r.crease.erase({n.edges[S(e)][0], n.edges[S(e)][1]});
  // A point on an edge that is kept, near its end v.
  std::map<std::pair<int, int>, int> on;
  auto slide = [&](int e, int v) {
    auto [it, fresh] = on.try_emplace({e, v}, int(r.v.size()));
    if (fresh) {
      const int o = n.edges[S(e)][0] == v ? n.edges[S(e)][1] : n.edges[S(e)][0];
      const Vec3 d = s.v[S(o)] - s.v[S(v)];
      const double l = d.length();
      const double most = hit[S(o)] ? 0.45 : 0.9;
      if (cut && l > 0 && distance / l > most + 1e-9) *cut = true;
      r.v.push_back(s.v[S(v)] + d * (l > 0 ? std::min(distance / l, most) : 0));
    }
    return it->second;
  };
  // What each face has at each corner, in the order it is gone round.
  std::vector<std::vector<std::vector<int>>> at(s.f.size());
  for (size_t i = 0; i < s.f.size(); ++i) {
    const auto& f = s.f[i];
    const size_t m = f.size();
    const Vec3 nrm = unit(normalOf(s, f));
    std::vector<int> g;
    for (size_t k = 0; k < m; ++k) {
      const int in = n.faceEdges[i][(k + m - 1) % m], out = n.faceEdges[i][k], v = f[k];
      std::vector<int> q;
      if (!hit[S(v)]) {
        q = {v};
      } else if (edges.count(in) && edges.count(out)) {
        const Vec3 a = s.v[S(f[(k + m - 1) % m])], b = s.v[S(f[(k + 1) % m])];
        const double room = 0.45 * std::min((a - s.v[S(v)]).length(), (b - s.v[S(v)]).length());
        q = {int(r.v.size())};
        r.v.push_back(mitre(a, s.v[S(v)], b, nrm, std::min(distance, room)));
      } else if (edges.count(in)) {
        q = {slide(out, v)};
      } else if (edges.count(out)) {
        q = {slide(in, v)};
      } else {
        q = {slide(in, v), slide(out, v)};
      }
      g.insert(g.end(), q.begin(), q.end());
      at[i].push_back(q);
    }
    if (g.size() > 2) r.f.push_back(g);
  }
  auto cornerIn = [&](int f, int v) {
    for (size_t k = 0; k < s.f[S(f)].size(); ++k)
      if (s.f[S(f)][k] == v) return k;
    return size_t(0);
  };
  // Points across each beveled edge at each end, from the face that goes along it forwards to the other.
  std::map<std::pair<int, int>, std::vector<int>> across;
  std::map<int, int> kept;
  for (int e : edges) {
    const auto [a, b] = n.edges[S(e)];
    int f = n.edgeFaces[S(e)][0], g = n.edgeFaces[S(e)][1];
    if (const size_t k = cornerIn(f, a); s.f[S(f)][(k + 1) % s.f[S(f)].size()] != b) std::swap(f, g);
    for (int v : {a, b}) {
      const int p = v == a ? at[S(f)][cornerIn(f, a)].back() : at[S(f)][cornerIn(f, b)].front();
      const int q = v == a ? at[S(g)][cornerIn(g, a)].front() : at[S(g)][cornerIn(g, b)].back();
      std::vector<int> row{p};
      for (int k = 1; k < segments; ++k) {
        const double t = double(k) / segments;
        if (keepMiddle) {
          auto [it, fresh] = kept.try_emplace(v, int(r.v.size()));
          if (fresh) r.v.push_back(s.v[S(v)]);
          row.push_back(it->second);
          continue;
        }
        row.push_back(int(r.v.size()));
        r.v.push_back(r.v[S(p)] * ((1 - t) * (1 - t)) + s.v[S(v)] * (2 * t * (1 - t)) + r.v[S(q)] * (t * t));
      }
      row.push_back(q);
      across[{e, v}] = row;
    }
    const auto &ra = across[{e, a}], &rb = across[{e, b}];
    for (size_t k = 0; k + 1 < ra.size(); ++k) {
      std::vector<int> q{rb[k], ra[k], ra[k + 1], rb[k + 1]};
      q.erase(std::unique(q.begin(), q.end()), q.end());
      if (q.size() > 2) r.f.push_back(q);
    }
  }
  // What is left open at each point.
  for (size_t v = 0; v < s.v.size(); ++v) {
    if (!hit[v]) continue;
    r.corner.erase(int(v));
    // Round the point, from the side a face leaves by to the side it comes in by.
    std::vector<int> ring;
    int f = n.vertexFaces[v][0];
    for (size_t guard = 0; guard < 2 * n.vertexFaces[v].size(); ++guard) {   // back to where the open ends begin, if there are any
      const size_t k = cornerIn(f, int(v));
      const auto& u = n.edgeFaces[S(n.faceEdges[S(f)][k])];
      if (u.size() < 2) break;
      f = u[0] == f ? u[1] : u[0];
      if (guard >= n.vertexFaces[v].size()) break;
    }
    bool whole = true;
    const int first = f;
    for (size_t guard = 0; guard < n.vertexFaces[v].size(); ++guard) {
      const size_t k = cornerIn(f, int(v)), m = s.f[S(f)].size();
      const auto& q = at[S(f)][k];
      ring.insert(ring.end(), q.rbegin(), q.rend());
      const int in = n.faceEdges[S(f)][(k + m - 1) % m];
      if (auto it = across.find({in, int(v)}); it != across.end()) {
        auto row = it->second;
        if (row.front() != q.front()) std::reverse(row.begin(), row.end());
        ring.insert(ring.end(), row.begin() + 1, row.end() - 1);
      }
      const auto& u = n.edgeFaces[S(in)];
      if (u.size() < 2) {
        whole = false;
        break;
      }
      f = u[0] == f ? u[1] : u[0];
      if (f == first) break;
    }
    ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
    while (ring.size() > 1 && ring.front() == ring.back()) ring.pop_back();
    std::set<int> different(ring.begin(), ring.end());
    if (whole && different.size() > 2 && different.size() == ring.size()) r.f.push_back(ring);
  }
  // Creases that were kept end where their edge now ends.
  for (auto& [k, h] : s.crease) {
    const auto [a, b] = k;
    const int e = n.edge(a, b);
    if (e < 0 || edges.count(e)) continue;
    r.crease.erase(k);
    const int from = hit[S(a)] ? slide(e, a) : a, to = hit[S(b)] ? slide(e, b) : b;
    r.crease[key(from, to)] = h;
  }
  return compact(std::move(r));
}

// ---- rows --------------------------------------------------------------------------------------------------

std::vector<int> edgeLoop(const SubD& s, const Net& n, int edge) {
  std::vector<int> r{edge};
  std::set<int> seen{edge};
  for (int way = 0; way < 2; ++way) {
    int e = edge, v = n.edges[S(edge)][S(way)];
    for (;;) {
      const auto& es = n.vertexEdges[S(v)];
      int next = -1;
      if (n.open(edge)) {
        for (int q : es)
          if (q != e && n.open(q)) next = next < 0 ? q : -2;
      } else if (es.size() == 4 && std::none_of(es.begin(), es.end(), [&](int q) { return n.open(q); })) {
        for (int q : es) {
          bool beside = q == e;
          for (int f : n.edgeFaces[S(q)])
            for (int g : n.edgeFaces[S(e)]) beside |= f == g;
          if (!beside) next = q;
        }
      }
      if (next < 0 || !seen.insert(next).second) break;
      way ? r.insert(r.begin(), next) : r.insert(r.end(), next);
      v = n.edges[S(next)][0] == v ? n.edges[S(next)][1] : n.edges[S(next)][0], e = next;
    }
  }
  (void)s;
  return r;
}

namespace {
// Edges crossed on the way over four-sided faces, with the end that lies on the picked edge's lower side.
struct Rung {
  int edge, low;
};
std::vector<Rung> rungs(const SubD& s, const Net& n, int edge, std::vector<int>* faces, bool* closedRing) {
  std::vector<Rung> r{{edge, n.edges[S(edge)][0]}};
  std::set<int> seen;
  if (closedRing) *closedRing = false;
  const auto& starts = n.edgeFaces[S(edge)];
  for (size_t way = 0; way < starts.size() && way < 2; ++way) {
    int e = edge, low = r[way ? 0 : 0].low, f = starts[way];
    low = n.edges[S(edge)][0];
    for (;;) {
      if (!seen.insert(f).second) break;
      const auto& c = s.f[S(f)];
      if (c.size() != 4) {
        seen.erase(f);
        break;
      }
      size_t k = 0;
      while (n.faceEdges[S(f)][k] != e) ++k;
      // Along side k from c[k] to c[k+1]; across lies the side from c[k+2] to c[k+3], whose end by c[k] is c[k+3].
      const int o = n.faceEdges[S(f)][(k + 2) % 4], lo = c[k] == low ? c[(k + 3) % 4] : c[(k + 2) % 4];
      if (faces) way ? faces->insert(faces->begin(), f) : faces->insert(faces->end(), f);
      if (o == edge) {
        if (closedRing) *closedRing = true;
        return r;
      }
      way ? r.insert(r.begin(), {o, lo}) : r.insert(r.end(), {o, lo});
      if (n.edgeFaces[S(o)].size() != 2) break;
      f = n.edgeFaces[S(o)][0] == f ? n.edgeFaces[S(o)][1] : n.edgeFaces[S(o)][0], e = o, low = lo;
    }
  }
  return r;
}
}  // namespace

std::vector<int> edgeRing(const SubD& s, const Net& n, int edge) {
  std::vector<int> r;
  for (auto& q : rungs(s, n, edge, nullptr, nullptr)) r.push_back(q.edge);
  return r;
}
std::vector<int> faceLoop(const SubD& s, const Net& n, int edge) {
  std::vector<int> r;
  rungs(s, n, edge, &r, nullptr);
  return r;
}

SubD withLoop(const SubD& s, int edge, double t, bool ring, bool both, double distance) {
  t = std::clamp(t, 0.01, 0.99);
  const Net n(s);
  std::map<int, std::vector<int>> on;              // new points of each edge, from its lower end
  SubD r = s;
  std::vector<std::pair<int, std::array<int, 2>>> cuts;   // face, points to join
  auto cut = [&](int e, int low, double at) {
    std::vector<int> fs;
    bool round = false;
    // `low` tells which end of the first edge the place is measured from.
    const auto rs = rungs(s, n, e, &fs, &round);
    std::map<int, int> made;
    const bool turned = low != n.edges[S(e)][0];
    for (auto& q : rs) {
      const int lo = q.low, hi = n.edges[S(q.edge)][0] == lo ? n.edges[S(q.edge)][1] : n.edges[S(q.edge)][0];
      const double far = distance > 0 ? std::clamp(distance / std::max(1e-12, (s.v[S(hi)] - s.v[S(lo)]).length()), 0.01, 0.99) : at;
      const double k = turned ? 1 - far : far;
      if (made.count(q.edge)) continue;
      const int p = int(r.v.size());
      r.v.push_back(s.v[S(lo)] + (s.v[S(hi)] - s.v[S(lo)]) * k);
      made[q.edge] = p;
      auto& l = on[q.edge];
      l.push_back(p);
      const Vec3 a = s.v[S(n.edges[S(q.edge)][0])];
      std::sort(l.begin(), l.end(), [&](int x, int y) { return (r.v[S(x)] - a).length() < (r.v[S(y)] - a).length(); });
    }
    for (int f : fs) {
      std::array<int, 2> ends{-1, -1};
      for (int q : n.faceEdges[S(f)])
        if (made.count(q)) ends[ends[0] < 0 ? 0 : 1] = made[q];
      if (ends[1] >= 0) cuts.push_back({f, ends});
    }
  };
  if (ring) {
    cut(edge, n.edges[S(edge)][0], t);
  } else {
    int done = 0;
    std::set<int> crossed;
    for (int f : n.edgeFaces[S(edge)]) {
      const auto& c = s.f[S(f)];
      if (c.size() != 4) continue;
      size_t k = 0;
      while (n.faceEdges[S(f)][k] != edge) ++k;
      const int e = n.faceEdges[S(f)][(k + 1) % 4];
      if (crossed.count(e)) continue;
      cut(e, c[(k + 1) % 4], t);
      for (int q : edgeRing(s, n, e)) crossed.insert(q);
      if (++done == (both ? 2 : 1)) break;
    }
    if (!done) throw GeometryError("no four-sided face beside that edge to put a row in");
  }
  r.f = withPointsOnSides(s, n, on, {});
  for (auto& [e, l] : on) splitCrease(r, n, e, l);
  // Each crossed face falls apart along the new points; a face may be crossed more than once.
  std::vector<std::vector<int>> whole = std::move(r.f);
  r.f.clear();
  std::map<int, std::vector<std::vector<int>>> pieces;
  for (size_t i = 0; i < whole.size(); ++i) pieces[int(i)] = {whole[i]};
  for (auto& [f, ends] : cuts)
    for (auto& q : pieces[f]) {
      const auto a = std::find(q.begin(), q.end(), ends[0]), b = std::find(q.begin(), q.end(), ends[1]);
      if (a == q.end() || b == q.end()) continue;
      std::vector<int> one, two;
      for (auto i = a;; i = i + 1 == q.end() ? q.begin() : i + 1) {
        one.push_back(*i);
        if (i == b) break;
      }
      for (auto i = b;; i = i + 1 == q.end() ? q.begin() : i + 1) {
        two.push_back(*i);
        if (i == a) break;
      }
      if (one.size() < 3 || two.size() < 3) continue;
      q = one;
      pieces[f].push_back(two);
      break;
    }
  for (auto& [f, l] : pieces) r.f.insert(r.f.end(), l.begin(), l.end());
  return r;
}

SubD withPath(const SubD& start, const std::vector<Vec3>& points) {
  SubD s = start;
  const double size = sizeOf(s);
  auto nearestOn = [](const Vec3& p, const Vec3& a, const Vec3& b, double& t) {
    const Vec3 d = b - a;
    t = std::clamp(d.dot(d) > 0 ? (p - a).dot(d) / d.dot(d) : 0.0, 0.0, 1.0);
    return a + d * t;
  };
  int last = -1;
  std::vector<int> loose;                          // points inside a face since the last one on a side
  for (auto& p : points) {
    const Net n(s);
    // Places are picked on the smooth surface, the cage lies off it: compare with where its points pull to.
    const auto at = onSurface(s);
    double best = 1e300, t = 0;
    int e = -1, v = -1;
    for (size_t i = 0; i < n.edges.size(); ++i) {
      double k = 0;
      const double d = std::min((nearestOn(p, at[S(n.edges[i][0])], at[S(n.edges[i][1])], k) - p).length(), 1e300);
      if (d < best) best = d, t = k, e = int(i);
    }
    if (e < 0) break;
    const double len = (at[S(n.edges[S(e)][0])] - at[S(n.edges[S(e)][1])]).length();
    int here = -1;
    if (best > len * 0.2 && best > size * 1e-6) {
      // Inside a face: the one whose middle is nearest among those round the edge.
      int f = -1;
      double fd = 1e300;
      for (size_t i = 0; i < s.f.size(); ++i) {
        Vec3 c;
        for (int k : s.f[i]) c += at[S(k)];
        if (const double d = (c / double(s.f[i].size()) - p).length(); d < fd) fd = d, f = int(i);
      }
      here = int(s.v.size());
      s.v.push_back(p);
      if (last < 0 && points.size() == 1) {        // one point alone: joined to every corner
        const auto c = s.f[S(f)];
        s.f.erase(s.f.begin() + f);
        for (size_t k = 0; k < c.size(); ++k) s.f.push_back({c[k], c[(k + 1) % c.size()], here});
        return s;
      }
      loose.push_back(here);
      continue;
    }
    if (t < 0.12) v = n.edges[S(e)][0];
    else if (t > 0.88) v = n.edges[S(e)][1];
    if (v >= 0) {
      here = v;
    } else {
      here = int(s.v.size());
      s.v.push_back(s.v[S(n.edges[S(e)][0])] * (1 - t) + s.v[S(n.edges[S(e)][1])] * t);
      const std::map<int, std::vector<int>> on{{e, {here}}};
      auto f = withPointsOnSides(s, n, on, {});
      splitCrease(s, n, e, {here});
      s.f = std::move(f);
    }
    if (last >= 0 && last != here)
      for (size_t i = 0; i < s.f.size(); ++i) {
        const auto q = s.f[i];
        const auto a = std::find(q.begin(), q.end(), last), b = std::find(q.begin(), q.end(), here);
        if (a == q.end() || b == q.end()) continue;
        std::vector<int> one, two;
        for (auto k = a;; k = k + 1 == q.end() ? q.begin() : k + 1) {
          one.push_back(*k);
          if (k == b) break;
        }
        for (auto k = b;; k = k + 1 == q.end() ? q.begin() : k + 1) {
          two.push_back(*k);
          if (k == a) break;
        }
        if (loose.empty() && (one.size() < 3 || two.size() < 3)) break;   // along a side already
        one.insert(one.end(), loose.rbegin(), loose.rend());
        two.insert(two.end(), loose.begin(), loose.end());
        s.f[i] = one, s.f.push_back(two);
        loose.clear();
        break;
      }
    last = here;
  }
  return compact(std::move(s));
}

SubD splitFaces(const SubD& s, const std::set<int>& faces) {
  if (faces.size() == s.f.size()) return refined(s);
  const Net n(s);
  const SubD fine = refined(s);                    // its points: the old ones, one for each edge, one for each face
  SubD r = s;
  std::map<int, std::vector<int>> on;
  for (int f : faces)
    for (int e : n.faceEdges[S(f)])
      if (!on.count(e)) {
        bool inside = n.edgeFaces[S(e)].size() == 2 && faces.count(n.edgeFaces[S(e)][0]) && faces.count(n.edgeFaces[S(e)][1]);
        on[e] = {int(r.v.size())};
        r.v.push_back(inside ? fine.v[s.v.size() + S(e)] : (s.v[S(n.edges[S(e)][0])] + s.v[S(n.edges[S(e)][1])]) * 0.5);
      }
  for (size_t i = 0; i < s.v.size(); ++i)
    if (!n.vertexFaces[i].empty() && std::all_of(n.vertexFaces[i].begin(), n.vertexFaces[i].end(), [&](int f) { return faces.count(f); })) r.v[i] = fine.v[i];
  const auto wide = withPointsOnSides(s, n, on, faces);
  r.f.clear();
  for (size_t i = 0; i < s.f.size(); ++i) {
    if (!faces.count(int(i))) {
      r.f.push_back(wide[i]);
      continue;
    }
    const int c = int(r.v.size());
    r.v.push_back(fine.v[s.v.size() + n.edges.size() + i]);
    const auto& f = s.f[i];
    for (size_t k = 0; k < f.size(); ++k) r.f.push_back({f[k], on[n.faceEdges[i][k]][0], c, on[n.faceEdges[i][(k + f.size() - 1) % f.size()]][0]});
  }
  for (auto& [e, l] : on) splitCrease(r, n, e, l);
  return r;
}

std::vector<std::vector<int>> openLoops(const SubD& s) {
  const Net n(s);
  std::multimap<int, int> next;
  for (size_t i = 0; i < s.f.size(); ++i)
    for (size_t k = 0; k < s.f[i].size(); ++k)
      if (n.open(n.faceEdges[i][k])) next.insert({s.f[i][k], s.f[i][(k + 1) % s.f[i].size()]});
  std::vector<std::vector<int>> r;
  while (!next.empty()) {
    std::vector<int> l{next.begin()->first};
    for (auto it = next.begin(); it != next.end();) {
      const int to = it->second;
      next.erase(it);
      if (to == l.front()) break;
      l.push_back(to);
      it = next.find(to);
    }
    r.push_back(l);
  }
  return r;
}

SubD bridged(const SubD& s, const std::vector<int>& A, const std::vector<int>& B, int segments, bool ring, int seam, double straightness) {
  const size_t ends = ring ? 0 : 1;                // a row has one edge less than points
  if (A.size() != B.size()) throw GeometryError("both sides need the same number of edges; they have " + std::to_string(A.size() - ends) + " and " + std::to_string(B.size() - ends) + ". InsertEdge adds some.");
  const int n = int(A.size());
  if (n < (ring ? 3 : 2)) throw GeometryError(ring ? "pick a ring of edges on each side" : "pick edges on each side");
  segments = std::clamp(segments, 1, 64);
  int best = 0;
  double least = 1e300;
  Vec3 ca, cb;
  for (int i = 0; i < n; ++i) ca += s.v[S(A[S(i)])] / double(n), cb += s.v[S(B[S(i)])] / double(n);
  if (!ring) best = n - 1;                         // against each other, as the borders are gone round
  for (int k = 0; ring && k < n; ++k) {
    double d = 0;
    // As if both lay over one another, so that a ring opposite is not judged by its distance.
    for (int i = 0; i < n; ++i) d += ((s.v[S(A[S(i)])] - ca) - (s.v[S(B[S(((k - i) % n + n) % n)])] - cb)).length();
    if (d < least) least = d, best = k;
  }
  if (ring) best = ((best + seam) % n + n) % n;
  SubD r = s;
  // Which way the surface arrives at each side.
  const Net net(s);
  auto arrives = [&](const std::vector<int>& l) {
    const std::set<int> in(l.begin(), l.end());
    std::vector<Vec3> out;
    for (int v : l) {
      Vec3 d;
      // The ends of a row lie on a border that goes on: only edges from inside say how the surface arrives there.
      const auto& es = net.vertexEdges[S(v)];
      const bool inner = !ring && std::any_of(es.begin(), es.end(), [&](int e) { return !net.open(e); });
      for (int e : es) {
        const int o = net.edges[S(e)][0] == v ? net.edges[S(e)][1] : net.edges[S(e)][0];
        if (!in.count(o) && !(inner && net.open(e))) d += unit(s.v[S(v)] - s.v[S(o)]);
      }
      out.push_back(unit(d));
    }
    return out;
  };
  const auto ta = arrives(A), tb = arrives(B);
  std::vector<int> row = A;
  for (int k = 1; k <= segments; ++k) {
    std::vector<int> next;
    const double t = double(k) / segments;
    for (int i = 0; i < n; ++i) {
      const int j = ((best - i) % n + n) % n;
      if (k == segments) {
        next.push_back(B[S(j)]);
        continue;
      }
      const Vec3 p = s.v[S(A[S(i)])], q = s.v[S(B[S(j)])];
      const double l = (q - p).length();
      const double h1 = (1 + 2 * t) * (1 - t) * (1 - t), h2 = t * (1 - t) * (1 - t), h3 = t * t * (3 - 2 * t), h4 = t * t * (1 - t);
      next.push_back(int(r.v.size()));
      const double bulge = 1 - std::clamp(straightness, 0.0, 1.0);
      const Vec3 bent = p * h1 + ta[S(i)] * (l * h2) + q * h3 + tb[S(j)] * (l * h4);
      r.v.push_back((p + (q - p) * t) * (1 - bulge) + bent * bulge);
    }
    for (int i = 0; i < (ring ? n : n - 1); ++i) r.f.push_back({row[S((i + 1) % n)], row[S(i)], next[S(i)], next[S((i + 1) % n)]});
    row = next;
  }
  return r;
}

SubD filled(const SubD& s, const std::vector<int>& loop) {
  SubD r = s;
  std::vector<int> f(loop.rbegin(), loop.rend());
  r.f.push_back(f);
  for (size_t k = 0; k < f.size(); ++k) r.crease.erase(key(f[k], f[(k + 1) % f.size()])), r.corner.erase(f[k]);
  return r;
}

SubD stitched(const SubD& s, const std::vector<int>& a, const std::vector<int>& b) {
  if (a.size() != b.size()) throw GeometryError("both sides need the same number of points");
  SubD r = s;
  std::vector<int> to(s.v.size());
  std::iota(to.begin(), to.end(), 0);
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i] == b[i]) continue;
    r.v[S(a[i])] = (s.v[S(a[i])] + s.v[S(b[i])]) * 0.5, to[S(b[i])] = a[i];
  }
  r.f.clear();
  for (auto f : s.f) {
    std::vector<int> g;
    for (int k : f)
      if (g.empty() || g.back() != to[S(k)]) g.push_back(to[S(k)]);
    while (g.size() > 1 && g.front() == g.back()) g.pop_back();
    if (g.size() > 2) r.f.push_back(g);
  }
  Creases c;
  for (auto& [k, h] : s.crease)
    if (const auto [x, y] = k; to[S(x)] != to[S(y)]) sharpen(c, key(to[S(x)], to[S(y)]), h);
  r.crease = c;
  for (size_t i = 0; i < a.size(); ++i) r.corner.erase(a[i]), r.corner.erase(b[i]);
  if (const auto t = trouble(r); !t.empty()) throw GeometryError("those cannot be stitched: " + t);
  return compact(std::move(r));
}

SubD slid(const SubD& s, const std::set<int>& edges, double part, double distance) {
  const Net n(s);
  part = std::clamp(part, -0.95, 0.95);
  // Chains of the picked edges, each gone along one way, so that left stays left.
  std::map<int, std::vector<int>> at;
  for (int e : edges)
    for (int v : n.edges[S(e)]) at[v].push_back(e);
  std::set<int> done;
  std::map<int, Vec3> sum;
  std::map<int, int> count;
  auto side = [&](int a, int b) {                  // the face going from a to b, and its neighbours of a and b off the edge
    std::array<int, 2> r{-1, -1};
    const int e = n.edge(a, b);
    for (int f : n.edgeFaces[S(e)]) {
      const auto& c = s.f[S(f)];
      for (size_t k = 0; k < c.size(); ++k)
        if (c[k] == a && c[(k + 1) % c.size()] == b) r = {c[(k + c.size() - 1) % c.size()], c[(k + 2) % c.size()]};
    }
    return r;
  };
  auto along = [&](int a, int b) {
    const auto r = part >= 0 ? side(a, b) : side(b, a);
    const std::array<int, 2> v = part >= 0 ? std::array<int, 2>{a, b} : std::array<int, 2>{b, a};
    for (int k = 0; k < 2; ++k)
      if (r[S(k)] >= 0) {
        // A given distance goes that far along the next edge, never past its far end.
        const Vec3 way = s.v[S(r[S(k)])] - s.v[S(v[S(k)])];
        const double share = distance > 0 ? std::min(0.95, distance / std::max(way.length(), 1e-12)) : std::abs(part);
        sum[v[S(k)]] += way * share, ++count[v[S(k)]];
      }
  };
  for (int e0 : edges) {
    if (done.count(e0)) continue;
    // Back to the start of its chain, then forwards.
    int e = e0, v = n.edges[S(e0)][0];
    std::set<int> seen{e0};
    while (at[v].size() == 2) {
      const int q = at[v][0] == e ? at[v][1] : at[v][0];
      if (!seen.insert(q).second) break;
      v = n.edges[S(q)][0] == v ? n.edges[S(q)][1] : n.edges[S(q)][0], e = q;
    }
    for (;;) {
      if (!done.insert(e).second) break;
      const int w = n.edges[S(e)][0] == v ? n.edges[S(e)][1] : n.edges[S(e)][0];
      along(v, w);
      v = w;
      if (at[v].size() != 2) break;
      e = at[v][0] == e ? at[v][1] : at[v][0];
    }
  }
  SubD r = s;
  for (auto& [v, d] : sum) r.v[S(v)] += d / double(count[v]);
  return r;
}

SubD spun(const SubD& s, int e) {
  const Net n(s);
  if (n.edgeFaces[S(e)].size() != 2) throw GeometryError("pick an edge between two faces");
  const auto [a, b] = n.edges[S(e)];
  int f = n.edgeFaces[S(e)][0], g = n.edgeFaces[S(e)][1];
  auto from = [&](int face, int v) {               // the face's points beginning at v
    std::vector<int> c = s.f[S(face)];
    std::rotate(c.begin(), std::find(c.begin(), c.end(), v), c.end());
    return c;
  };
  if (from(f, a)[1] != b) std::swap(f, g);
  auto x = from(f, b), y = from(g, a);             // b ... a and a ... b
  std::vector<int> ring(x.begin(), x.end() - 1);
  ring.insert(ring.end(), y.begin(), y.end() - 1);  // b ... a ... round both
  const size_t m = ring.size(), k = x.size() - 1;
  std::vector<int> one, two;
  for (size_t i = 1; i <= k + 1; ++i) one.push_back(ring[i % m]);
  for (size_t i = k + 1; i <= m + 1; ++i) two.push_back(ring[i % m]);
  if (n.edge(ring[1], ring[(k + 1) % m]) >= 0) throw GeometryError("that edge cannot be turned: there is an edge there already");
  SubD r = s;
  r.crease.erase({a, b});
  r.f[S(f)] = one, r.f[S(g)] = two;
  return r;
}

SubD offset(const SubD& s, double d, bool solid) {
  const Net n(s);
  std::vector<Vec3> nrm;
  auto at = onSurface(s, &nrm);
  std::vector<Vec3> want = at;
  for (size_t i = 0; i < s.v.size(); ++i) {
    if (n.vertexFaces[i].empty()) continue;
    int sharp = s.corner.count(int(i)) ? 3 : 0;
    for (int e : n.vertexEdges[i]) sharp += sharpness(s.crease, {n.edges[S(e)][0], n.edges[S(e)][1]}) >= kSharp && !n.open(e) ? 1 : 0;
    Vec3 u = nrm[i];
    double k = 1;
    if (sharp > 1) {
      // Sharp places keep the distance from every face that meets there.
      Vec3 sum;
      std::vector<Vec3> all;
      for (int f : n.vertexFaces[i]) all.push_back(unit(normalOf(s, s.f[S(f)]))), sum += all.back();
      u = unit(sum), k = 0;
      for (auto& q : all) k += q.dot(u) / double(all.size());
      k = std::max(k, 0.3);
    }
    want[i] = at[i] + u * (d / k);
  }
  SubD o = through(s, want);
  if (!solid) return o;
  SubD r = s;
  const int m = int(s.v.size());
  r.v.insert(r.v.end(), o.v.begin(), o.v.end());
  r.mirror.reset(), r.around.reset(), r.turns = 0;
  auto turn = [](std::vector<int> f) {
    std::reverse(f.begin(), f.end());
    return f;
  };
  r.f.clear();
  for (auto f : s.f) {
    auto g = f;
    for (int& k : g) k += m;
    r.f.push_back(d > 0 ? g : f), r.f.push_back(turn(d > 0 ? f : g));
  }
  for (auto& [k, h] : s.crease) r.crease[{k.first + m, k.second + m}] = h;
  for (int c : s.corner) r.corner.insert(c + m);
  for (auto& l : openLoops(s))
    for (size_t k = 0; k < l.size(); ++k) {
      const int a = l[k], b = l[(k + 1) % l.size()];
      r.f.push_back(d > 0 ? std::vector<int>{a, b, b + m, a + m} : std::vector<int>{b, a, a + m, b + m});
      r.crease[key(a, b)] = kSharp, r.crease[key(a + m, b + m)] = kSharp;
      if (s.corner.count(a)) r.crease[key(a, a + m)] = kSharp;
    }
  return r;
}

namespace {
// What lies on the side of a plane that its normal points to, cut along it. `d`: how far each point is from the plane.
SubD halfOf(const SubD& s, const Plane& p, std::vector<double>* far = nullptr) {
  const Vec3 z = p.normal();
  const double tol = sizeOf(s) * 1e-6;
  SubD r;
  r.v = s.v, r.flat = s.flat;
  std::vector<double> d;
  for (auto& v : r.v) {
    double k = (v - p.origin).dot(z);
    if (std::abs(k) < tol) v -= z * k, k = 0;
    d.push_back(k);
  }
  // The side the normal points to is kept.
  std::map<Key, int> cut;
  auto between = [&](int a, int b) {
    auto [it, fresh] = cut.try_emplace(key(a, b), int(r.v.size()));
    if (fresh) {
      const double t = d[S(a)] / (d[S(a)] - d[S(b)]);
      r.v.push_back(r.v[S(a)] + (r.v[S(b)] - r.v[S(a)]) * t), d.push_back(0);
    }
    return it->second;
  };
  std::vector<std::vector<int>> half;
  Creases crease;
  for (auto& f : s.f) {
    std::vector<int> g;
    bool any = false;
    for (size_t k = 0; k < f.size(); ++k) {
      const int a = f[k], b = f[(k + 1) % f.size()];
      const double da = d[S(a)], db = d[S(b)];
      any |= da > 0;
      if (da >= 0) g.push_back(a);
      const double sharp = sharpness(s.crease, key(a, b));
      if ((da > 0 && db < 0) || (da < 0 && db > 0)) {
        const int c = between(a, b);
        g.push_back(c);
        if (sharp > 0) crease[key(c, da > 0 ? a : b)] = sharp;
      } else if (sharp > 0 && da >= 0 && db >= 0) {
        crease[key(a, b)] = sharp;
      }
    }
    if (any && g.size() > 2) half.push_back(g);
  }
  if (half.empty()) throw GeometryError("nothing lies on the side to keep; turn the plane round");
  r.f = half, r.crease = crease;
  for (int c : s.corner)
    if (d[S(c)] >= 0) r.corner.insert(c);
  if (far) *far = d;
  return r;
}

}  // namespace

SubD reflected(const SubD& s, const Plane& p, bool keepAlike) {
  const Vec3 z = p.normal();
  std::vector<double> d;
  SubD r = halfOf(s, p, &d);
  const auto half = r.f;
  const auto crease = r.crease;
  const auto corner = r.corner;
  const size_t m = r.v.size();
  std::vector<int> image(m);
  for (size_t i = 0; i < m; ++i) {
    if (d[i] == 0) {
      image[i] = int(i);
      continue;
    }
    image[i] = int(r.v.size());
    r.v.push_back(r.v[i] - z * (2 * d[i]));
  }
  for (auto& f : half) {
    std::vector<int> g;
    for (auto k = f.rbegin(); k != f.rend(); ++k) g.push_back(image[S(*k)]);
    r.f.push_back(g);
  }
  for (auto& [k, h] : crease) r.crease[key(image[S(k.first)], image[S(k.second)])] = h;
  for (int c : corner) r.corner.insert(image[S(c)]);
  if (keepAlike) r.mirror = p;
  return compact(std::move(r));
}

SubD radiated(const SubD& s, const Plane& axis, int turns, bool keepAlike) {
  if (turns < 2 || turns > 1000) throw GeometryError("the number of times must be from 2 to 1000");
  const double step = 2 * kPi / turns, tol = sizeOf(s) * 1e-5;
  auto cutAt = [&](double angle, bool after) {
    const Vec3 way = turnedAbout(axis, axis.origin + axis.xAxis, angle) - axis.origin;
    return after ? Plane{axis.origin, axis.normal(), way} : Plane{axis.origin, way, axis.normal()};   // normals: along the turn, and against it
  };
  SubD w = compact(halfOf(s, cutAt(0, true)));
  if (turns > 2) w = compact(halfOf(w, cutAt(step, false)));
  // One side of the slice has to fit the other.
  {
    const Places where(w.v, tol);
    auto onSide = [&](const Vec3& p, double angle) {
      const Vec3 q = turnedAbout(axis, p, -angle) - axis.origin;
      return std::abs(q.dot(axis.yAxis)) < tol && q.dot(axis.xAxis) > tol;
    };
    for (auto& p : w.v)
      if ((onSide(p, 0) && where.at(turnedAbout(axis, p, step)) < 0) || (onSide(p, step) && where.at(turnedAbout(axis, p, -step)) < 0))
        throw GeometryError("the two sides of that slice don't fit each other; take a number of times that goes evenly into the faces round the axis, or another place to start");
  }
  SubD r;
  r.flat = s.flat;
  const int n = int(w.v.size());
  for (int k = 0; k < turns; ++k) {
    for (auto& p : w.v) r.v.push_back(turnedAbout(axis, p, k * step));
    for (auto f : w.f) {
      for (int& i : f) i += k * n;
      r.f.push_back(f);
    }
    for (auto& [e, h] : w.crease) r.crease[key(e.first + k * n, e.second + k * n)] = h;
    for (int c : w.corner) r.corner.insert(c + k * n);
  }
  r = repaired(r, tol);
  if (keepAlike) r.around = axis, r.turns = turns;
  return r;
}

SubD foundAround(const SubD& s, int from, int to) {
  if (from == to || s.f[S(from)].size() != s.f[S(to)].size()) throw GeometryError("pick two different faces with the same number of sides");
  const Net net(s);
  const size_t sides = s.f[S(from)].size();
  double best = 1e300;
  SubD found;
  // Lay the first face on the other, turned each way it fits, and see whether every face then lands on a face.
  for (size_t shift = 0; shift < sides; ++shift) {
    std::vector<int> v(s.v.size(), -1), f(s.f.size(), -1);
    bool ok = true;
    auto lay = [&](int a, int b, size_t off, std::vector<int>& next) {
      const auto &x = s.f[S(a)], &y = s.f[S(b)];
      if (x.size() != y.size() || (f[S(a)] >= 0 && f[S(a)] != b)) return false;
      const bool fresh = f[S(a)] < 0;
      f[S(a)] = b;
      for (size_t i = 0; i < x.size(); ++i) {
        int& t = v[S(x[i])];
        const int want = y[(i + off) % y.size()];
        if (t >= 0 && t != want) return false;
        t = want;
      }
      if (fresh) next.push_back(a);
      return true;
    };
    std::vector<int> work;
    ok = lay(from, to, shift, work);
    while (ok && !work.empty()) {
      const int a = work.back();
      work.pop_back();
      for (int e : net.faceEdges[S(a)]) {
        const int g = net.edge(v[S(net.edges[S(e)][0])], v[S(net.edges[S(e)][1])]);
        if (g < 0 || net.edgeFaces[S(g)].size() != net.edgeFaces[S(e)].size() || sharpness(s.crease, key(net.edges[S(e)][0], net.edges[S(e)][1])) != sharpness(s.crease, key(net.edges[S(g)][0], net.edges[S(g)][1]))) {
          ok = false;
          break;
        }
        for (int b : net.edgeFaces[S(e)]) {
          if (b == a) continue;
          int other = -1;
          for (int q : net.edgeFaces[S(g)]) if (q != f[S(a)]) other = q;
          if (other < 0) { ok = false; break; }
          const auto &x = s.f[S(b)], &y = s.f[S(other)];
          const auto i = std::find(x.begin(), x.end(), net.edges[S(e)][0]) - x.begin();
          const auto j = std::find(y.begin(), y.end(), v[S(net.edges[S(e)][0])]) - y.begin();
          if (x.size() != y.size() || size_t(j) == y.size()) { ok = false; break; }
          if (!lay(b, other, (size_t(j) + y.size() - size_t(i)) % y.size(), work)) { ok = false; break; }
        }
        if (!ok) break;
      }
    }
    if (!ok || std::count(f.begin(), f.end(), -1) || std::count(v.begin(), v.end(), -1)) continue;
    // How many times until everything is back, and round what line.
    std::vector<std::vector<int>> power{std::vector<int>(s.v.size())};
    std::iota(power[0].begin(), power[0].end(), 0);
    while (power.size() < 1001) {
      std::vector<int> next(s.v.size());
      for (size_t i = 0; i < next.size(); ++i) next[i] = v[S(power.back()[i])];
      if (next == power[0]) break;
      power.push_back(std::move(next));
    }
    const int n = int(power.size());
    if (n < 2 || n > 1000) continue;
    Vec3 z, mid;
    std::vector<Vec3> c(s.v.size());
    for (size_t i = 0; i < s.v.size(); ++i) {
      for (auto& p : power) c[i] += s.v[S(p[i])] / double(n);
      mid += c[i] / double(s.v.size());
    }
    for (size_t i = 0; i < s.v.size(); ++i) z += (s.v[i] - c[i]).cross(s.v[S(v[i])] - c[i]);
    if (n == 2) {
      // Half a turn: the line that all middles lie on.
      z = {};
      for (auto& q : c)
        if (Vec3 w = q - mid; w.length() > z.length()) z = w;
      if (z.length() < 1e-9) {
        std::vector<Vec3> u;
        for (size_t i = 0; i < s.v.size(); ++i)
          if (Vec3 w = s.v[i] - c[i]; w.length() > 1e-9) u.push_back(w);
        for (auto& w : u)
          if (Vec3 q = u[0].cross(w); q.length() > z.length()) z = q;
      }
    }
    if (z.length() < 1e-12) continue;
    Plane axis;
    axis.origin = mid;
    z = z.normalized();
    axis.xAxis = z.cross(std::abs(z.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}).normalized();
    axis.yAxis = z.cross(axis.xAxis);
    double si = 0, co = 0;
    for (size_t i = 0; i < s.v.size(); ++i) {
      const Vec3 a = s.v[i] - mid, b = s.v[S(v[i])] - mid;
      const double ax = a.dot(axis.xAxis), ay = a.dot(axis.yAxis), bx = b.dot(axis.xAxis), by = b.dot(axis.yAxis);
      co += ax * bx + ay * by, si += ax * by - ay * bx;
    }
    const long m = std::lround(std::atan2(si, co) / (2 * kPi / n));
    if (std::gcd(std::abs(m), long(n)) != 1) continue;
    const double turn = double(m) * 2 * kPi / n;
    SubD r = s;
    double off = 0;
    for (size_t i = 0; i < s.v.size(); ++i) {
      Vec3 p;
      for (int k = 0; k < n; ++k) p += turnedAbout(axis, s.v[S(power[S(k)][i])], -turn * k) / double(n);
      off += (p - s.v[i]).length(), r.v[i] = p;
    }
    if (off >= best) continue;
    best = off, r.around = axis, r.turns = n, r.mirror.reset();
    found = std::move(r);
  }
  if (best > 1e299) throw GeometryError("the SubD isn't built the same way round from one of those faces to the other");
  return found;
}

namespace {
// Every face that changed is changed the same way all the way round.
SubD alikeAround(const SubD& now, const SubD& before) {
  const Plane& axis = *before.around;
  const int n = before.turns;
  const double step = 2 * kPi / n, tol = std::max(sizeOf(before), sizeOf(now)) * 1e-5;
  SubD r = now;
  // One list of points for both, each with its images round the axis.
  std::vector<Vec3> all;
  std::map<std::array<long, 3>, std::vector<int>> cells;
  auto cell = [&](const Vec3& p, int x, int y, int z) { return std::array<long, 3>{std::lround(p.x / tol / 2) + x, std::lround(p.y / tol / 2) + y, std::lround(p.z / tol / 2) + z}; };
  auto id = [&](const Vec3& p) {
    for (int x = -1; x <= 1; ++x)
      for (int y = -1; y <= 1; ++y)
        for (int z = -1; z <= 1; ++z)
          if (auto it = cells.find(cell(p, x, y, z)); it != cells.end())
            for (int k : it->second)
              if ((all[S(k)] - p).length() <= tol) return k;
    all.push_back(p);
    cells[cell(p, 0, 0, 0)].push_back(int(all.size()) - 1);
    return int(all.size()) - 1;
  };
  using Face = std::vector<int>;
  auto same = [](Face f) {   // starting at its lowest number
    std::rotate(f.begin(), std::min_element(f.begin(), f.end()), f.end());
    return f;
  };
  auto facesOf = [&](const SubD& s) {
    std::set<Face> out;
    for (auto f : s.f) {
      for (int& k : f) k = id(s.v[S(k)]);
      out.insert(same(f));
    }
    return out;
  };
  auto turned = [&](const Face& f, int k) {
    Face g;
    for (int i : f) g.push_back(id(turnedAbout(axis, Vec3(all[S(i)]), k * step)));
    return same(g);
  };
  const std::set<Face> was = facesOf(before), is = facesOf(now);
  std::set<Face> faces = is;
  std::vector<Face> gone, fresh;
  std::set_difference(was.begin(), was.end(), is.begin(), is.end(), std::back_inserter(gone));
  std::set_difference(is.begin(), is.end(), was.begin(), was.end(), std::back_inserter(fresh));
  for (int k = 1; k < n; ++k)
    for (auto& f : gone) faces.erase(turned(f, k));
  for (int k = 0; k < n; ++k)
    for (auto& f : fresh) faces.insert(turned(f, k));
  auto keysOf = [&](const SubD& s) {
    std::pair<Creases, std::set<int>> out;
    for (auto& [k, h] : s.crease) sharpen(out.first, key(id(s.v[S(k.first)]), id(s.v[S(k.second)])), h);
    for (int c : s.corner) out.second.insert(id(s.v[S(c)]));
    return out;
  };
  const auto k0 = keysOf(before), k1 = keysOf(now);
  auto spread = [&](const Key& e, int k) { return key(id(turnedAbout(axis, Vec3(all[S(e.first)]), k * step)), id(turnedAbout(axis, Vec3(all[S(e.second)]), k * step))); };
  Creases crease = k1.first;
  std::set<int> corner = k1.second;
  for (int k = 1; k < n; ++k) {
    for (auto& [e, h] : k0.first) if (!k1.first.count(e)) crease.erase(spread(e, k));
    for (int c : k0.second) if (!k1.second.count(c)) corner.erase(id(turnedAbout(axis, Vec3(all[S(c)]), k * step)));
  }
  for (int k = 1; k < n; ++k) {
    for (auto& [e, h] : k1.first) if (sharpness(k0.first, e) != h) crease[spread(e, k)] = h;
    for (int c : k1.second) if (!k0.second.count(c)) corner.insert(id(turnedAbout(axis, Vec3(all[S(c)]), k * step)));
  }
  r.f.assign(faces.begin(), faces.end()), r.v = all, r.crease = crease, r.corner = corner;
  r.around.reset(), r.turns = 0;
  r = compact(std::move(r));
  // Changes that run into their own copies can't be told apart: then the change stays as made, by itself.
  const Net net(r);
  const bool fits = oriented(r) && std::all_of(net.edgeFaces.begin(), net.edgeFaces.end(), [](auto& u) { return u.size() < 3; }) &&
                    std::all_of(r.crease.begin(), r.crease.end(), [&](auto& e) { return net.edge(e.first.first, e.first.second) >= 0; });
  if (!fits) {
    r = now, r.around.reset(), r.turns = 0;
    return r;
  }
  r.around = before.around, r.turns = n;
  return r;
}
}  // namespace

SubD alike(const SubD& now, const SubD& before) {
  if (before.around && before.turns > 1) return alikeAround(now, before);
  if (!before.mirror) return now;
  Plane p = *before.mirror;
  const Vec3 z = p.normal();
  const double tol = sizeOf(before) * 1e-7;
  // The side with something new on it is the one to go by.
  auto news = [&](double way) {
    int n = 0;
    for (auto& v : now.v) {
      if ((v - p.origin).dot(z) * way < tol) continue;
      n += std::none_of(before.v.begin(), before.v.end(), [&](const Vec3& q) { return (q - v).length() < tol; });
    }
    int a = 0, b = 0;
    for (auto& v : now.v) a += (v - p.origin).dot(z) * way > tol;
    for (auto& v : before.v) b += (v - p.origin).dot(z) * way > tol;
    return n + std::abs(a - b);
  };
  if (news(-1) > news(1)) p.yAxis = p.yAxis * -1.0;
  SubD r = reflected(now, p, true);
  r.mirror = before.mirror;
  return r;
}

// ---- making -------------------------------------------------------------------------------------------------

SubD joined(const std::vector<const SubD*>& parts, double tol, bool creaseSeams) {
  SubD r;
  for (auto* p : parts) {
    const int m = int(r.v.size());
    r.v.insert(r.v.end(), p->v.begin(), p->v.end());
    for (auto f : p->f) {
      for (int& k : f) k += m;
      r.f.push_back(f);
    }
    for (auto& [k, h] : p->crease) r.crease[{k.first + m, k.second + m}] = h;
    for (int c : p->corner) r.corner.insert(c + m);
    r.flat |= p->flat;
  }
  // Open sides whose ends lie on one another.
  std::vector<int> rim;
  for (auto& l : openLoops(r)) rim.insert(rim.end(), l.begin(), l.end());
  std::vector<int> to(r.v.size());
  std::iota(to.begin(), to.end(), 0);
  const Net before(r);
  for (size_t i = 0; i < rim.size(); ++i)
    for (size_t k = 0; k < i; ++k)
      if (rim[i] != rim[k] && to[S(rim[i])] == rim[i] && (r.v[S(rim[i])] - r.v[S(rim[k])]).length() <= tol && before.edge(rim[i], rim[k]) < 0) {
        to[S(rim[i])] = to[S(rim[k])];
        break;
      }
  std::set<Key> open;
  for (size_t e = 0; e < before.edges.size(); ++e)
    if (before.open(int(e))) open.insert(key(to[S(before.edges[e][0])], to[S(before.edges[e][1])]));
  for (auto& f : r.f)
    for (int& k : f) k = to[S(k)];
  Creases c;
  for (auto& [k, h] : r.crease) sharpen(c, key(to[S(k.first)], to[S(k.second)]), h);
  r.crease = c;
  std::set<int> q;
  const Net after(r);
  for (int k : r.corner)
    if (creaseSeams || to[S(k)] == k) q.insert(to[S(k)]);
  if (!creaseSeams)   // a corner in the middle of a joined seam is one no more
    for (auto it = q.begin(); it != q.end();) {
      const auto& es = after.vertexEdges[S(*it)];
      it = std::none_of(es.begin(), es.end(), [&](int e) { return after.open(e); }) ? q.erase(it) : std::next(it);
    }
  r.corner = q;
  if (creaseSeams)
    for (auto& k : open)
      if (const int e = after.edge(k.first, k.second); e >= 0 && after.edgeFaces[S(e)].size() == 2) r.crease[k] = kSharp;
  // Neighbours go round the same way.
  std::string did;
  return repaired(r, 0, &did);
}

SubD repaired(const SubD& s, double tol, std::string* did) {
  SubD r = s;
  std::string text;
  auto note = [&](int n, const std::string& what) {
    if (n) text += (text.empty() ? "" : ", ") + std::to_string(n) + " " + what;
  };
  if (tol > 0) {
    std::vector<int> to(r.v.size());
    std::iota(to.begin(), to.end(), 0);
    int n = 0;
    std::map<std::array<long, 3>, std::vector<int>> cells;
    auto cell = [&](const Vec3& p, int x, int y, int z) { return std::array<long, 3>{std::lround(p.x / tol / 2) + x, std::lround(p.y / tol / 2) + y, std::lround(p.z / tol / 2) + z}; };
    for (size_t i = 0; i < r.v.size(); ++i) {
      bool found = false;
      for (int x = -1; x <= 1 && !found; ++x)
        for (int y = -1; y <= 1 && !found; ++y)
          for (int z = -1; z <= 1 && !found; ++z)
            if (auto it = cells.find(cell(r.v[i], x, y, z)); it != cells.end())
              for (int k : it->second)
                if ((r.v[S(k)] - r.v[i]).length() <= tol) {
                  to[i] = k, ++n, found = true;
                  break;
                }
      if (!found) cells[cell(r.v[i], 0, 0, 0)].push_back(int(i));
    }
    for (auto& f : r.f)
      for (int& k : f) k = to[S(k)];
    Creases c;
    for (auto& [k, h] : r.crease)
      if (const auto [a, b] = k; to[S(a)] != to[S(b)]) sharpen(c, key(to[S(a)], to[S(b)]), h);
    r.crease = c;
    note(n, "points joined");
  }
  int bad = 0, extra = 0, turned = 0;
  std::vector<std::vector<int>> fs;
  std::set<std::vector<int>> have;
  for (auto f : r.f) {
    f.erase(std::unique(f.begin(), f.end()), f.end());
    while (f.size() > 1 && f.front() == f.back()) f.pop_back();
    auto k = f;
    std::sort(k.begin(), k.end());
    if (f.size() < 3 || std::set<int>(k.begin(), k.end()).size() != f.size()) ++bad;
    else if (!have.insert(k).second) ++extra;
    else fs.push_back(f);
  }
  // No edge with three faces.
  std::map<Key, int> uses;
  r.f.clear();
  for (auto& f : fs) {
    bool ok = true;
    for (size_t k = 0; k < f.size(); ++k) ok &= uses[key(f[k], f[(k + 1) % f.size()])] < 2;
    if (!ok) {
      ++extra;
      continue;
    }
    for (size_t k = 0; k < f.size(); ++k) ++uses[key(f[k], f[(k + 1) % f.size()])];
    r.f.push_back(f);
  }
  const Net n(r);
  std::vector<char> seen(r.f.size(), 0);
  for (size_t i = 0; i < r.f.size(); ++i) {
    if (seen[i]) continue;
    std::vector<int> todo{int(i)};
    seen[i] = 1;
    while (!todo.empty()) {
      const int f = todo.back();
      todo.pop_back();
      const auto c = r.f[S(f)];
      for (size_t k = 0; k < c.size(); ++k) {
        const int a = c[k], b = c[(k + 1) % c.size()], e = n.edge(a, b);
        for (int g : n.edgeFaces[S(e)]) {
          if (g == f || seen[S(g)]) continue;
          seen[S(g)] = 1;
          auto& q = r.f[S(g)];
          for (size_t m = 0; m < q.size(); ++m)
            if (q[m] == a && q[(m + 1) % q.size()] == b) {
              std::reverse(q.begin(), q.end()), ++turned;
              break;
            }
          todo.push_back(g);
        }
      }
    }
  }
  note(bad, "faces without area taken out"), note(extra, "faces too many taken out"), note(turned, "faces turned");
  if (did) *did = text;
  if (r.f.empty()) throw GeometryError("nothing is left of it");
  return compact(std::move(r));
}

SubD fromMesh(const Mesh& m, double creaseAngle, bool corners) {
  const mesh::Topology t(m);
  SubD r;
  for (int k : t.first) r.v.push_back(m.v[S(k)]);
  std::set<int> gone;
  // Faces that read as one flat face with more sides are one here, when a single rim goes round them.
  for (auto& g : m.ngons) {
    std::map<int, int> next;
    std::set<std::pair<int, int>> way;
    for (int f : g)
      for (int k = 0; k < m.f[S(f)].size(); ++k) way.insert({t.at[S(m.f[S(f)][k])], t.at[S(m.f[S(f)][(k + 1) % m.f[S(f)].size()])]});
    for (auto [a, b] : way)
      if (!way.count({b, a})) next[a] = b;
    std::vector<int> f;
    for (int v = next.empty() ? -1 : next.begin()->first; v >= 0 && f.size() <= next.size();) {
      f.push_back(v);
      v = next.count(v) ? next[v] : -1;
      if (v == f.front()) break;
    }
    if (f.size() != next.size() || f.size() < 3) continue;
    r.f.push_back(f);
    gone.insert(g.begin(), g.end());
  }
  for (size_t i = 0; i < m.f.size(); ++i) {
    if (gone.count(int(i))) continue;
    std::vector<int> f;
    for (int k = 0; k < m.f[i].size(); ++k)
      if (const int v = t.at[S(m.f[i][k])]; f.empty() || (f.back() != v && f.front() != v)) f.push_back(v);
    if (f.size() > 2) r.f.push_back(f);
  }
  r = repaired(r, 0);
  if (creaseAngle < 180) {
    const Net n(r);
    const double c = std::cos(creaseAngle * cmdutil::kPi / 180);
    for (size_t e = 0; e < n.edges.size(); ++e)
      if (n.edgeFaces[e].size() == 2 && unit(normalOf(r, r.f[S(n.edgeFaces[e][0])])).dot(unit(normalOf(r, r.f[S(n.edgeFaces[e][1])]))) < c - 1e-9) r.crease[{n.edges[e][0], n.edges[e][1]}] = kSharp;
  }
  if (corners) {
    const Net n(r);
    for (size_t i = 0; i < r.v.size(); ++i)
      if (n.vertexFaces[i].size() == 1) r.corner.insert(int(i));
  }
  return r;
}

Mesh cageMesh(const SubD& s) {
  Mesh m;
  m.v = s.v;
  for (auto& f : s.f) {
    if (f.size() == 3) m.f.push_back({f[0], f[1], f[2]});
    else if (f.size() == 4) m.f.push_back({f[0], f[1], f[2], f[3]});
    else {
      // Cut as seen square on, so that an L or a comb does not fold over itself.
      const int n = int(f.size());
      Vec3 c{}, up{};
      for (int v : f) c += s.v[std::size_t(v)] / double(n);
      for (int k = 0; k < n; ++k) up += (s.v[std::size_t(f[std::size_t(k)])] - c).cross(s.v[std::size_t(f[std::size_t((k + 1) % n)])] - c);
      std::vector<std::array<int, 3>> tris;
      if (up.length() > 1e-12) {
        up = up.normalized();
        const Vec3 x = up.cross(std::abs(up.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}).normalized(), y = up.cross(x);
        std::vector<std::array<double, 2>> flat;
        std::vector<int> ring;
        for (int k = 0; k < n; ++k) {
          const Vec3 d = s.v[std::size_t(f[std::size_t(k)])] - c;
          flat.push_back({d.dot(x), d.dot(y)}), ring.push_back(k);
        }
        tris = mesh::triangulate(flat, {ring});
        for (auto& t : tris) {
          if (t[0] >= n || t[1] >= n || t[2] >= n) {
            tris.clear();
            break;
          }
          const auto &a = flat[std::size_t(t[0])], &b = flat[std::size_t(t[1])], &d = flat[std::size_t(t[2])];
          if ((b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]) < 0) std::swap(t[1], t[2]);
        }
      }
      if (int(tris.size()) != n - 2) {
        tris.clear();
        for (int k = 1; k + 1 < n; ++k) tris.push_back({0, k, k + 1});
      }
      std::vector<int> g;
      for (auto& t : tris) g.push_back(int(m.f.size())), m.f.push_back({f[std::size_t(t[0])], f[std::size_t(t[1])], f[std::size_t(t[2])]});
      m.ngons.push_back(g);
    }
  }
  return m;
}

SubD sweepRings(const std::vector<std::vector<Vec3>>& rings, bool closedRing, bool closedAlong, bool caps) {
  SubD r;
  const int n = int(rings.size()), m = n ? int(rings[0].size()) : 0;
  if (n < 2 || m < 2) throw GeometryError("two rows of points or more are needed");
  for (auto& q : rings) {
    if (int(q.size()) != m) throw GeometryError("each row needs the same number of points");
    r.v.insert(r.v.end(), q.begin(), q.end());
  }
  auto at = [&](int j, int i) { return (j % n) * m + i % m; };
  for (int j = 0; j < (closedAlong ? n : n - 1); ++j)
    for (int i = 0; i < (closedRing ? m : m - 1); ++i) r.f.push_back({at(j, i), at(j, i + 1), at(j + 1, i + 1), at(j + 1, i)});
  if (!closedRing && !closedAlong) r.corner = {at(0, 0), at(0, m - 1), at(n - 1, 0), at(n - 1, m - 1)};
  if (caps && closedRing && !closedAlong) {
    std::vector<int> a, b;
    for (int i = 0; i < m; ++i) a.push_back(at(0, m - 1 - i)), b.push_back(at(n - 1, i));
    r.f.push_back(a), r.f.push_back(b);
    for (int i = 0; i < m; ++i) r.crease[key(at(0, i), at(0, i + 1))] = kSharp, r.crease[key(at(n - 1, i), at(n - 1, i + 1))] = kSharp;
  }
  return through(r, r.v);
}

SubD fromSurface(const TopoDS_Shape& face, int nu, int nv) {
  BRepAdaptor_Surface a(TopoDS::Face(face), true);
  const double u0 = a.FirstUParameter(), u1 = a.LastUParameter(), v0 = a.FirstVParameter(), v1 = a.LastVParameter();
  const bool cu = a.IsUClosed(), cv = a.IsVClosed();
  auto spans = [&](bool u) {
    const int k = u ? a.NbUIntervals(GeomAbs_C2) : a.NbVIntervals(GeomAbs_C2);
    int deg = 3;
    if (a.GetType() == GeomAbs_BSplineSurface || a.GetType() == GeomAbs_BezierSurface) deg = u ? a.UDegree() : a.VDegree();
    else if (a.GetType() == GeomAbs_Plane) deg = 1;
    const int least = (u ? cu : cv) ? 4 : 1;
    return std::clamp(std::max(k * std::max(deg - 1, 1), least), 1, 200);
  };
  if (nu <= 0) nu = spans(true);
  if (nv <= 0) nv = spans(false);
  if (cu) nu = std::max(nu, 3);
  if (cv) nv = std::max(nv, 3);
  SubD r;
  const int cols = cu ? nu : nu + 1, rows = cv ? nv : nv + 1;
  for (int j = 0; j < rows; ++j)
    for (int i = 0; i < cols; ++i) r.v.push_back(occ::toVec(a.Value(u0 + (u1 - u0) * i / nu, v0 + (v1 - v0) * j / nv)));
  auto at = [&](int i, int j) { return (j % rows) * cols + i % cols; };
  const bool turned = face.Orientation() == TopAbs_REVERSED;
  for (int j = 0; j < nv; ++j)
    for (int i = 0; i < nu; ++i) {
      std::vector<int> f{at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
      if (turned) std::reverse(f.begin(), f.end());
      r.f.push_back(f);
    }
  if (!cu && !cv) r.corner = {at(0, 0), at(nu, 0), at(0, nv), at(nu, nv)};
  // Poles, where a whole side is one point.
  r = repaired(r, sizeOf(r) * 1e-7);
  return through(r, r.v);
}

// ---- pipes ----------------------------------------------------------------------------------------------------

namespace {
struct Hull {
  std::vector<std::array<int, 3>> t;
};
// The hull of a few points, faces outwards.
Hull hullOf(const std::vector<Vec3>& p) {
  Hull h;
  const int n = int(p.size());
  double size = 0;
  for (auto& q : p) size = std::max(size, (q - p[0]).length());
  const double eps = size * 1e-7;
  int a = 0, b = -1, c = -1, d = -1;
  double best = 0;
  for (int i = 1; i < n; ++i)
    if (const double l = (p[S(i)] - p[0]).length(); l > best) best = l, b = i;
  best = 0;
  for (int i = 0; b >= 0 && i < n; ++i)
    if (const double l = (p[S(b)] - p[0]).cross(p[S(i)] - p[0]).length(); l > best) best = l, c = i;
  best = 0;
  if (c < 0) return h;
  const Vec3 nn = (p[S(b)] - p[0]).cross(p[S(c)] - p[0]).normalized();
  for (int i = 0; i < n; ++i)
    if (const double l = std::abs(nn.dot(p[S(i)] - p[0])); l > best) best = l, d = i;
  if (d < 0 || best < eps) return h;
  if (nn.dot(p[S(d)] - p[0]) > 0) std::swap(b, c);
  h.t = {{a, b, c}, {a, d, b}, {b, d, c}, {c, d, a}};
  for (int i = 0; i < n; ++i) {
    if (i == a || i == b || i == c || i == d) continue;
    std::set<std::pair<int, int>> rim;
    std::vector<std::array<int, 3>> keep;
    for (auto& q : h.t) {
      const Vec3 m = (p[S(q[1])] - p[S(q[0])]).cross(p[S(q[2])] - p[S(q[0])]);
      if (m.length() > 0 && m.normalized().dot(p[S(i)] - p[S(q[0])]) > eps) {
        for (int k = 0; k < 3; ++k) {
          const std::pair<int, int> e{q[S(k)], q[S((k + 1) % 3)]};
          if (!rim.erase({e.second, e.first})) rim.insert(e);
        }
      } else {
        keep.push_back(q);
      }
    }
    if (rim.empty()) continue;
    for (auto [x, y] : rim) keep.push_back({x, y, i});
    h.t = keep;
  }
  return h;
}
}  // namespace

SubD pipes(const std::vector<std::vector<Vec3>>& lines, double radius, bool caps, double tol) {
  // Places where lines end; those shared by several become joints.
  struct End {
    int line;
    bool last;
    Vec3 away;
  };
  std::vector<std::pair<Vec3, std::vector<End>>> nodes;
  SubD r;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& l = lines[i];
    if (l.size() < 2) continue;
    for (int e = 0; e < 2; ++e) {
      const Vec3 p = e ? l.back() : l.front(), q = e ? l[l.size() - 2] : l[1];
      auto it = std::find_if(nodes.begin(), nodes.end(), [&](auto& n) { return (n.first - p).length() <= tol; });
      if (it == nodes.end()) nodes.push_back({p, {}}), it = nodes.end() - 1;
      it->second.push_back({int(i), e == 1, unit(q - p)});
    }
  }
  // A square ring round a line: its corners lie so far out that the smooth pipe has the radius asked for.
  const double out = radius * 1.5;
  auto ring = [&](const Vec3& c, const Vec3& along, const Vec3& up) {
    const Vec3 x = unit(up - along * up.dot(along)), y = along.cross(x);
    std::array<int, 4> k;
    for (int i = 0; i < 4; ++i) {
      const double a = (i * 90 + 45) * cmdutil::kPi / 180;
      k[S(i)] = int(r.v.size());
      r.v.push_back(c + x * (out * std::cos(a)) + y * (out * std::sin(a)));
    }
    return k;                                      // counter-clockwise seen along `along` coming at you
  };
  std::map<std::pair<int, bool>, std::array<int, 4>> ends;   // rings at joints, by line and end; seen from the line
  for (auto& [p, es] : nodes) {
    if (es.size() < 2) continue;
    // Far enough out that no ring hides behind another's corner.
    double least = cmdutil::kPi;
    for (size_t i = 0; i < es.size(); ++i)
      for (size_t k = 0; k < i; ++k) least = std::min(least, std::acos(std::clamp(es[i].away.dot(es[k].away), -1.0, 1.0)));
    const double reach = es.size() == 2 && least > 3 ? out : out * std::clamp(1.15 / std::tan(std::max(least, 0.2) / 2), 1.05, 6.0);
    std::vector<Vec3> pts;
    std::vector<int> id;
    for (auto& e : es) {
      Vec3 up = std::abs(e.away.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
      for (auto& o : es)                           // squares that line up with a neighbour join better
        if (&o != &e && std::abs(o.away.dot(e.away)) < 0.95) {
          up = o.away;
          break;
        }
      const auto k = ring(p + e.away * reach, e.away, up);
      ends[{e.line, e.last}] = k;
      for (int q : k) pts.push_back(r.v[S(q)]), id.push_back(q);
    }
    if (es.size() == 2 && least > 3) {             // straight on
      auto& a = ends[{es[0].line, es[0].last}];
      auto& b = ends[{es[1].line, es[1].last}];
      int best = 0;
      double d = 1e300;
      for (int k = 0; k < 4; ++k) {
        double s = 0;
        for (int i = 0; i < 4; ++i) s += (r.v[S(a[S(i)])] - r.v[S(b[S((k - i + 8) % 4)])]).length();
        if (s < d) d = s, best = k;
      }
      for (int i = 0; i < 4; ++i) r.f.push_back({a[S((i + 1) % 4)], a[S(i)], b[S((best - i + 8) % 4)], b[S((best - i - 1 + 8) % 4)]});
      continue;
    }
    const Hull h = hullOf(pts);
    // The two triangles over each ring are left out: there the pipe goes on.
    std::vector<std::array<int, 3>> t;
    for (auto& q : h.t)
      if (!(q[0] / 4 == q[1] / 4 && q[1] / 4 == q[2] / 4)) t.push_back(q);
    // Pairs that lie flattest together become four-sided.
    std::map<std::pair<int, int>, int> side;
    for (size_t i = 0; i < t.size(); ++i)
      for (int k = 0; k < 3; ++k) side[{t[i][S(k)], t[i][S((k + 1) % 3)]}] = int(i);
    std::vector<std::tuple<double, int, int, int>> pairs;
    auto nrm = [&](const std::array<int, 3>& q) { return unit((pts[S(q[1])] - pts[S(q[0])]).cross(pts[S(q[2])] - pts[S(q[0])])); };
    for (size_t i = 0; i < t.size(); ++i)
      for (int k = 0; k < 3; ++k) {
        const int a = t[i][S(k)], b = t[i][S((k + 1) % 3)];
        if (a / 4 == b / 4) continue;              // the side of a ring stays
        if (auto it = side.find({b, a}); it != side.end() && it->second > int(i)) {
          // Square ones first, among those that are flat enough.
          int o = 0;
          for (int q : t[S(it->second)])
            if (q != a && q != b) o = q;
          const int c = t[i][S((k + 2) % 3)];
          double worst = 0;
          const std::array<int, 4> f{a, o, b, c};
          for (int q = 0; q < 4; ++q) worst = std::max(worst, std::abs(unit(pts[S(f[S((q + 1) % 4)])] - pts[S(f[S(q)])]).dot(unit(pts[S(f[S((q + 3) % 4)])] - pts[S(f[S(q)])]))));
          pairs.push_back({(1 - nrm(t[i]).dot(nrm(t[S(it->second)]))) * 2 + worst, int(i), it->second, k});
        }
      }
    std::sort(pairs.begin(), pairs.end());
    std::vector<char> used(t.size(), 0);
    for (auto& [w, i, j, k] : pairs) {
      if (used[S(i)] || used[S(j)] || w > 1.6) continue;
      used[S(i)] = used[S(j)] = 1;
      const int a = t[S(i)][S(k)], b = t[S(i)][S((k + 1) % 3)], c = t[S(i)][S((k + 2) % 3)];
      int o = 0;
      for (int q : t[S(j)])
        if (q != a && q != b) o = q;
      r.f.push_back({id[S(a)], id[S(o)], id[S(b)], id[S(c)]});
    }
    for (size_t i = 0; i < t.size(); ++i)
      if (!used[i]) r.f.push_back({id[S(t[i][0])], id[S(t[i][1])], id[S(t[i][2])]});
  }
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& l = lines[i];
    if (l.size() < 2) continue;
    const int n = int(l.size());
    auto way = [&](int k) { return unit(unit(k + 1 < n ? l[S(k + 1)] - l[S(k)] : l[S(k)] - l[S(k - 1)]) + unit(k > 0 ? l[S(k)] - l[S(k - 1)] : l[S(1)] - l[0])); };
    const auto s0 = ends.find({int(i), false}), s1 = ends.find({int(i), true});
    Vec3 up = std::abs(way(0).z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    std::array<int, 4> row;
    double skip0 = 0, skip1 = 0;
    if (s0 != ends.end()) {
      row = s0->second;
      up = r.v[S(row[0])] + r.v[S(row[3])] - r.v[S(row[1])] - r.v[S(row[2])];
      skip0 = ((r.v[S(row[0])] + r.v[S(row[2])]) * 0.5 - l.front()).length();
    } else {
      row = ring(l.front(), way(0), up);
      if (caps) {
        r.f.push_back({row[3], row[2], row[1], row[0]});
        for (int k = 0; k < 4; ++k) r.crease[key(row[S(k)], row[S((k + 1) % 4)])] = kSharp;
      }
    }
    if (s1 != ends.end()) skip1 = ((r.v[S(s1->second[0])] + r.v[S(s1->second[2])]) * 0.5 - l.back()).length();
    double len = 0, gone = 0;
    for (int k = 1; k < n; ++k) len += (l[S(k)] - l[S(k - 1)]).length();
    auto join = [&](const std::array<int, 4>& a, const std::array<int, 4>& b, int turn, bool back) {
      for (int k = 0; k < 4; ++k) {
        const int q = back ? (turn - k + 8) % 4 : (turn + k) % 4, z = back ? (turn - k - 1 + 8) % 4 : (turn + k + 1) % 4;
        r.f.push_back({a[S(k)], a[S((k + 1) % 4)], b[S(z)], b[S(q)]});
      }
    };
    for (int k = 1; k < n; ++k) {
      gone += (l[S(k)] - l[S(k - 1)]).length();
      if (k + 1 < n && (gone < skip0 + radius * 0.8 || len - gone < skip1 + radius * 0.8)) continue;
      const Vec3 d = way(k);
      up = up - d * up.dot(d);
      if (k + 1 == n && s1 != ends.end()) {
        // The joint's ring was made looking the other way; find how it lies on this one.
        int best = 0;
        double w = 1e300;
        for (int t = 0; t < 4; ++t) {
          double s = 0;
          for (int q = 0; q < 4; ++q) s += (r.v[S(row[S(q)])] - r.v[S(s1->second[S((t - q + 8) % 4)])]).length();
          if (s < w) w = s, best = t;
        }
        join(row, s1->second, best, true);
        break;
      }
      const auto next = ring(l[S(k)], d, up);
      join(row, next, 0, false);
      row = next;
      if (k + 1 == n && caps) {
        r.f.push_back({row[0], row[1], row[2], row[3]});
        for (int q = 0; q < 4; ++q) r.crease[key(row[S(q)], row[S((q + 1) % 4)])] = kSharp;
      }
    }
  }
  if (r.f.empty()) throw GeometryError("pick curves to put pipes round");
  return repaired(r, 0);
}

}  // namespace ak::subd
