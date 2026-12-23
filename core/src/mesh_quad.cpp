// QuadRemesh: a mesh of even four-sided faces over a given one.
//
// First even triangles: long edges are split, short ones taken out, others turned until most
// points have six neighbours, and the points slide along the form (Botsch and Kobbelt's
// remeshing). Then the triangles are paired where that gives the squarest faces, every face is
// split into four-sided ones from its middle, and the points settle once more.
#include "mesh_tree.hpp"

#include <akriti/geometry.hpp>

#include <map>
#include <queue>
#include <set>

namespace ak::mesh {

namespace {
using std::size_t;
using Key = std::pair<int, int>;
Key key(int a, int b) { return a < b ? Key{a, b} : Key{b, a}; }

struct Work {
  std::vector<Vec3> v;
  std::vector<std::array<int, 3>> t;
  std::vector<std::set<int>> at;           // triangles round each point
  std::set<Key> sharp;                     // folded and open edges
  std::vector<int> count;                  // sharp edges at each point
  const meshtree::Tree& form;
  const meshtree::Tris& lines;             // sharp edges as they were, as thin triangles
  const meshtree::Tree* line = nullptr;

  explicit Work(const meshtree::Tree& f, const meshtree::Tris& l) : form(f), lines(l) {}

  bool dead(int k) const { return t[size_t(k)][0] < 0; }
  void put(int k, std::array<int, 3> f) {
    t[size_t(k)] = f;
    for (int q : f) at[size_t(q)].insert(k);
  }
  void drop(int k) {
    for (int q : t[size_t(k)]) at[size_t(q)].erase(k);
    t[size_t(k)] = {-1, -1, -1};
  }
  std::vector<int> both(int a, int b) const {
    std::vector<int> r;
    for (int k : at[size_t(a)])
      if (at[size_t(b)].count(k)) r.push_back(k);
    return r;
  }
  std::set<int> round(int a) const {
    std::set<int> r;
    for (int k : at[size_t(a)])
      for (int q : t[size_t(k)])
        if (q != a) r.insert(q);
    return r;
  }
  Vec3 normal(int k) const {
    const auto& f = t[size_t(k)];
    return (v[size_t(f[1])] - v[size_t(f[0])]).cross(v[size_t(f[2])] - v[size_t(f[0])]);
  }
  bool fixed(int a) const { return count[size_t(a)] > 0 && count[size_t(a)] != 2; }
  void mark(int a, int b) {
    if (sharp.insert(key(a, b)).second) ++count[size_t(a)], ++count[size_t(b)];
  }
  void unmark(int a, int b) {
    if (sharp.erase(key(a, b))) --count[size_t(a)], --count[size_t(b)];
  }
  std::vector<Key> edges() const {
    std::set<Key> r;
    for (auto& f : t)
      if (f[0] >= 0)
        for (int k = 0; k < 3; ++k) r.insert(key(f[size_t(k)], f[size_t((k + 1) % 3)]));
    return {r.begin(), r.end()};
  }
  double length(Key e) const { return (v[size_t(e.first)] - v[size_t(e.second)]).length(); }

  int split(Key e) {
    const int m = int(v.size());
    v.push_back((v[size_t(e.first)] + v[size_t(e.second)]) * 0.5);
    at.emplace_back(), count.push_back(0);
    for (int k : both(e.first, e.second)) {
      auto f = t[size_t(k)], g = f;
      for (int& q : f)
        if (q == e.second) q = m;
      for (int& q : g)
        if (q == e.first) q = m;
      drop(k);
      put(k, f);
      t.push_back({}), put(int(t.size()) - 1, g);
    }
    if (sharp.count(e)) unmark(e.first, e.second), mark(e.first, m), mark(m, e.second);
    return m;
  }
  bool collapse(Key e, double longest) {
    int a = e.first, b = e.second;
    if (at[size_t(a)].empty() || at[size_t(b)].empty()) return false;
    const auto between = both(a, b);
    if (between.empty()) return false;
    const bool on = sharp.count(e) != 0;
    // A point goes into one that is held at least as firmly, along the line it lies on.
    auto rank = [&](int q) { return fixed(q) ? 2 : count[size_t(q)] == 2 ? 1 : 0; };
    if (rank(b) > rank(a)) std::swap(a, b);
    if (rank(b) == 2 || (rank(b) == 1 && !on)) return false;
    const auto ra = round(a), rb = round(b);
    int common = 0;
    for (int q : ra) common += rb.count(q);
    if (common != int(between.size())) return false;
    const Vec3 to = rank(a) == rank(b) ? (v[size_t(a)] + v[size_t(b)]) * 0.5 : v[size_t(a)];
    for (int q : rb)
      if (q != a && (v[size_t(q)] - to).length() > longest) return false;
    for (int end : {a, b})
      for (int k : at[size_t(end)]) {
        const auto f = t[size_t(k)];
        if (std::find(between.begin(), between.end(), k) != between.end()) continue;
        Vec3 p[3];
        for (int q = 0; q < 3; ++q) p[q] = f[size_t(q)] == end ? to : v[size_t(f[size_t(q)])];
        const Vec3 n0 = normal(k), n1 = (p[1] - p[0]).cross(p[2] - p[0]);
        if (n1.length() < 1e-300 || n0.dot(n1) < 0.2 * n0.length() * n1.length()) return false;
      }
    // The sharp edge beyond b goes on from a.
    std::vector<int> beyond;
    for (int q : rb)
      if (q != a && sharp.count(key(b, q))) beyond.push_back(q);
    unmark(a, b);
    for (int q : beyond) unmark(b, q);
    for (int k : between) drop(k);
    const std::vector<int> rest(at[size_t(b)].begin(), at[size_t(b)].end());
    for (int k : rest) {
      auto f = t[size_t(k)];
      drop(k);
      for (int& q : f)
        if (q == b) q = a;
      put(k, f);
    }
    for (int q : beyond) mark(a, q);
    v[size_t(a)] = to;
    return true;
  }
  void turn(Key e) {
    if (sharp.count(e)) return;
    const auto f = both(e.first, e.second);
    if (f.size() != 2) return;
    int c = -1, d = -1;
    for (int q : t[size_t(f[0])])
      if (q != e.first && q != e.second) c = q;
    for (int q : t[size_t(f[1])])
      if (q != e.first && q != e.second) d = q;
    if (c == d || !both(c, d).empty()) return;
    auto want = [&](int q) { return count[size_t(q)] ? 4 : 6; };
    auto off = [&](int q, int more) { return std::abs(int(round(q).size()) + more - want(q)); };
    const int now = off(e.first, 0) + off(e.second, 0) + off(c, 0) + off(d, 0), then = off(e.first, -1) + off(e.second, -1) + off(c, 1) + off(d, 1);
    if (then >= now) return;
    // e.first -> e.second in the first triangle?
    const auto& g = t[size_t(f[0])];
    bool along = false;
    for (int k = 0; k < 3; ++k) along |= g[size_t(k)] == e.first && g[size_t((k + 1) % 3)] == e.second;
    const int a = along ? e.first : e.second, b = along ? e.second : e.first;
    const std::array<int, 3> x{a, d, c}, y{d, b, c};
    auto nrm = [&](const std::array<int, 3>& q) { return (v[size_t(q[1])] - v[size_t(q[0])]).cross(v[size_t(q[2])] - v[size_t(q[0])]); };
    const Vec3 n = normal(f[0]) + normal(f[1]);
    if (nrm(x).dot(n) <= 0.3 * nrm(x).length() * n.length() || nrm(y).dot(n) <= 0.3 * nrm(y).length() * n.length()) return;
    drop(f[0]), drop(f[1]), put(f[0], x), put(f[1], y);
  }
  void settle(double reach) {
    std::vector<Vec3> to = v;
    for (size_t i = 0; i < v.size(); ++i) {
      if (at[i].empty() || fixed(int(i))) continue;
      Vec3 c, n;
      int m = 0;
      for (int q : round(int(i))) {
        if (count[i] == 2 && !sharp.count(key(int(i), q))) continue;
        c += v[size_t(q)], ++m;
      }
      if (!m) continue;
      c = c / m;
      if (count[i] == 0) {
        for (int k : at[i]) n += normal(k);
        n = n.length() > 0 ? n.normalized() : n;
        c = c - n * (c - v[i]).dot(n);
      }
      Vec3 p = v[i] + (c - v[i]) * 0.7;
      (count[i] == 2 && line ? *line : form).nearest(p, reach, p);
      to[i] = p;
    }
    v = to;
  }
};
}  // namespace

Mesh quads(const Mesh& given, const QuadOptions& how) {
  Mesh m = welded(triangulated(withoutDegenerate(given, 1e-9)), 180);
  if (m.f.empty()) throw GeometryError("the mesh has no faces");
  const double total = area(m);
  const int want = std::clamp(how.faces, 6, 2000000);
  // Paired triangles give four faces, lone ones three: about 2.1 for each triangle.
  const double L = std::sqrt(total / (want / 2.1 * 0.433));
  meshtree::Tris tris, thin;
  meshtree::gather(tris, m);
  const meshtree::Tree form(tris);
  Work w(form, thin);
  const Topology t(m);
  for (int k : t.first) w.v.push_back(m.v[size_t(k)]);
  w.at.resize(w.v.size()), w.count.assign(w.v.size(), 0);
  for (auto& f : m.f) {
    const std::array<int, 3> q{t.at[size_t(f.a)], t.at[size_t(f.b)], t.at[size_t(f.c)]};
    if (q[0] == q[1] || q[1] == q[2] || q[0] == q[2]) continue;
    w.t.push_back({}), w.put(int(w.t.size()) - 1, q);
  }
  auto thinLine = [&](const Vec3& a, const Vec3& b) {
    const int k = int(thin.v.size());
    thin.v.insert(thin.v.end(), {a, b, b}), thin.t.push_back({k, k + 1, k + 2});
  };
  const double c = std::cos(how.keepAngle * 3.14159265358979 / 180);
  for (auto& e : t.edges) {
    bool keep = e.uses.size() != 2 && how.keepBorder;
    if (e.uses.size() == 2) keep = faceNormal(m, e.uses[0][0]).normalized().dot(faceNormal(m, e.uses[1][0]).normalized()) < c;
    if (keep || e.uses.size() != 2) w.mark(e.a, e.b), thinLine(w.v[size_t(e.a)], w.v[size_t(e.b)]);
  }
  // Sharp lines that turn a corner keep it.
  std::vector<Vec3> dir(w.v.size());
  for (auto [a, b] : w.sharp) {
    const Vec3 d = (w.v[size_t(b)] - w.v[size_t(a)]).normalized();
    dir[size_t(a)] += d, dir[size_t(b)] = dir[size_t(b)] - d;
  }
  for (size_t i = 0; i < w.v.size(); ++i)
    if (w.count[i] == 2 && dir[i].length() > 0.7) w.count[i] += 100;   // held: never 2 again
  std::optional<meshtree::Tree> line;
  if (!thin.t.empty()) line.emplace(thin), w.line = &*line;

  for (int pass = 0; pass < 7; ++pass) {
    const double longest = L * 4 / 3, shortest = L * 0.8;
    for (int again = 0; again < 12; ++again) {
      auto es = w.edges();
      std::erase_if(es, [&](Key e) { return w.length(e) <= longest; });
      if (es.empty()) break;
      std::sort(es.begin(), es.end(), [&](Key a, Key b) { return w.length(a) > w.length(b); });
      for (auto e : es)
        if (!w.both(e.first, e.second).empty()) w.split(e);
      if (w.t.size() > 6000000) throw GeometryError("that would make too many faces");
    }
    auto es = w.edges();
    std::erase_if(es, [&](Key e) { return w.length(e) >= shortest; });
    std::sort(es.begin(), es.end(), [&](Key a, Key b) { return w.length(a) < w.length(b); });
    for (auto e : es)
      if (w.length(e) < shortest) w.collapse(e, longest);
    for (auto e : w.edges()) w.turn(e);
    w.settle(L * 3);
  }

  // Pairs of triangles, the squarest first.
  struct Pair {
    double worst;
    int a, b;
    std::array<int, 4> f;
  };
  std::vector<Pair> pairs;
  for (auto e : w.edges()) {
    if (w.sharp.count(e)) continue;
    const auto f = w.both(e.first, e.second);
    if (f.size() != 2) continue;
    auto far = [&](int k) {
      for (int q : w.t[size_t(k)])
        if (q != e.first && q != e.second) return q;
      return -1;
    };
    const auto& g = w.t[size_t(f[0])];
    int p = 0;
    while (g[size_t(p)] != far(f[0])) ++p;
    const std::array<int, 4> q{g[size_t(p)], g[size_t((p + 1) % 3)], far(f[1]), g[size_t((p + 2) % 3)]};
    double worst = 0;
    for (int k = 0; k < 4; ++k) {
      const Vec3 o = w.v[size_t(q[size_t(k)])], x = (w.v[size_t(q[size_t((k + 1) % 4)])] - o).normalized(), y = (w.v[size_t(q[size_t((k + 3) % 4)])] - o).normalized();
      worst = std::max(worst, std::abs(x.dot(y)));
    }
    if (worst < 0.95) pairs.push_back({worst, f[0], f[1], q});
  }
  std::sort(pairs.begin(), pairs.end(), [](auto& a, auto& b) { return a.worst < b.worst; });
  std::vector<std::vector<int>> faces;
  std::vector<char> used(w.t.size(), 0);
  for (auto& p : pairs) {
    if (used[size_t(p.a)] || used[size_t(p.b)]) continue;
    used[size_t(p.a)] = used[size_t(p.b)] = 1;
    faces.push_back({p.f.begin(), p.f.end()});
  }
  for (size_t i = 0; i < w.t.size(); ++i)
    if (!used[i] && w.t[i][0] >= 0) faces.push_back({w.t[i].begin(), w.t[i].end()});

  // Every face into four-sided ones.
  Mesh out;
  out.v = w.v;
  std::map<Key, int> mid;
  std::vector<int> held = w.count;
  std::vector<std::set<int>> next(out.v.size());
  auto middle = [&](int a, int b) {
    auto [it, fresh] = mid.try_emplace(key(a, b), int(out.v.size()));
    if (fresh) {
      Vec3 p = (out.v[size_t(a)] + out.v[size_t(b)]) * 0.5;
      const bool on = w.sharp.count(key(a, b)) != 0;
      (on && line ? *line : form).nearest(p, L * 3, p);
      out.v.push_back(p), held.push_back(on ? 2 : 0), next.emplace_back();
      if (on) {
        // Along a sharp line only its own neighbours pull.
        next[size_t(it->second)].insert({a, b});
        next[size_t(a)].insert(it->second), next[size_t(b)].insert(it->second);
      }
    }
    return it->second;
  };
  for (auto& f : faces) {
    Vec3 p;
    for (int q : f) p += out.v[size_t(q)] / double(f.size());
    std::vector<int> ms;
    for (size_t k = 0; k < f.size(); ++k) ms.push_back(middle(f[k], f[(k + 1) % f.size()]));
    form.nearest(p, L * 3, p);
    const int o = int(out.v.size());
    out.v.push_back(p), held.push_back(0), next.emplace_back();
    for (size_t k = 0; k < f.size(); ++k) out.f.push_back({f[k], ms[k], o, ms[(k + f.size() - 1) % f.size()]});
  }
  for (auto& f : out.f)
    for (int k = 0; k < 4; ++k)
      for (int q : {f[(k + 1) % 4], f[(k + 3) % 4]})
        if (held[size_t(f[k])] == 0) next[size_t(f[k])].insert(q);
  for (int pass = 0; pass < 12; ++pass) {
    std::vector<Vec3> to = out.v;
    for (size_t i = 0; i < out.v.size(); ++i) {
      if (next[i].empty() || (held[i] != 0 && held[i] != 2) || (held[i] == 2 && next[i].size() != 2)) continue;
      Vec3 p;
      for (int q : next[i]) p += out.v[size_t(q)] / double(next[i].size());
      p = out.v[i] * 0.4 + p * 0.6;
      (held[i] == 2 && line ? *line : form).nearest(p, L * 3, p);
      to[i] = p;
    }
    out.v = to;
  }
  return compact(out);
}

}  // namespace ak::mesh
