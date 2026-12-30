// The mesh doctor: what stops a mesh from becoming surfaces, and mending it.
#include "reverse_common.hpp"

#include <akriti/work.hpp>
#include <mutex>
#include <set>
#include <sstream>

namespace ak::reverse {
namespace {

// ---- what is wrong ------------------------------------------------------------------------------

std::vector<char> degenerateFaces(const Soup& s) {
  std::vector<char> bad(s.t.size(), 0);
  for (int f = 0; f < int(s.t.size()); ++f) {
    const Tri& t = s.t[size_t(f)];
    double longest = 0;
    for (int k = 0; k < 3; ++k) longest = std::max(longest, (s.v[size_t(t[size_t(k)])] - s.v[size_t(t[size_t((k + 1) % 3)])]).length());
    // height over the longest side less than a millionth of it
    if (longest <= 0 || rawNormal(s, f).length() < 1e-6 * longest * longest) bad[size_t(f)] = 1;
  }
  return bad;
}

std::vector<char> doubledFaces(const Soup& s) {
  std::vector<std::pair<Tri, int>> all(s.t.size());
  for (int f = 0; f < int(s.t.size()); ++f) {
    Tri t = s.t[size_t(f)];
    std::sort(t.begin(), t.end());
    all[size_t(f)] = {t, f};
  }
  std::sort(all.begin(), all.end());
  std::vector<char> bad(s.t.size(), 0);
  for (std::size_t i = 1; i < all.size(); ++i)
    if (all[i].first == all[i - 1].first) bad[size_t(all[i].second)] = 1;  // the first one stays
  return bad;
}

// The faces round each point, all lists in one array.
struct Around {
  std::vector<int> from, face;
  explicit Around(const Soup& s) : from(s.v.size() + 1, 0), face(s.t.size() * 3) {
    for (auto& t : s.t)
      for (int k : t) ++from[size_t(k) + 1];
    for (std::size_t v = 1; v < from.size(); ++v) from[v] += from[v - 1];
    std::vector<int> next(from.begin(), from.end() - 1);
    for (int f = 0; f < int(s.t.size()); ++f)
      for (int k : s.t[size_t(f)]) face[size_t(next[size_t(k)]++)] = f;
  }
  // The points next to `v`, sorted, each once.
  void ring(const Soup& s, int v, std::vector<int>& out) const {
    out.clear();
    for (int i = from[size_t(v)]; i < from[size_t(v) + 1]; ++i)
      for (int w : s.t[size_t(face[size_t(i)])])
        if (w != v) out.push_back(w);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
  }
};

// Points with more than one separate fan of faces round them (each should have one), with the fans.
std::vector<std::pair<int, std::vector<std::vector<int>>>> pinchedFans(const Soup& s, const Edges& e) {
  const Around at(s);
  std::vector<std::pair<int, std::vector<std::vector<int>>>> out;
  std::vector<int> up;
  for (int v = 0; v < int(s.v.size()); ++v) {
    const int* fs = at.face.data() + at.from[size_t(v)];
    const int n = at.from[size_t(v) + 1] - at.from[size_t(v)];
    if (n < 2) continue;
    up.resize(size_t(n));
    std::iota(up.begin(), up.end(), 0);
    auto find = [&](int a) {
      while (up[size_t(a)] != a) a = up[size_t(a)] = up[size_t(up[size_t(a)])];
      return a;
    };
    // the faces are listed in rising order
    auto local = [&](int f) { return int(std::lower_bound(fs, fs + n, f) - fs); };
    int pieces = n;
    for (int i = 0; i < n; ++i)
      for (int w : s.t[size_t(fs[i])]) {
        if (w == v) continue;
        const auto u = e.of(v, w);
        if (u.size() != 2) continue;
        const int a = find(local(u[0])), b = find(local(u[1]));
        if (a != b) up[size_t(a)] = b, --pieces;
      }
    if (pieces < 2) continue;
    std::map<int, std::vector<int>> g;
    for (int i = 0; i < n; ++i) g[find(i)].push_back(fs[i]);
    out.push_back({v, {}});
    for (auto& [k, list] : g) out.back().second.push_back(list);
  }
  return out;
}

std::vector<int> pieceOfFace(const Soup& s, const Edges& e, int& count) {
  Sets sets(int(s.t.size()));
  for (auto& [k, u] : e.at)
    for (std::size_t i = 1; i < u.size(); ++i) sets.join(u[0], u[i]);
  std::vector<int> id(s.t.size(), -1), name(s.t.size(), -1);
  count = 0;
  for (int f = 0; f < int(s.t.size()); ++f) {
    const int r = sets.find(f);
    if (name[size_t(r)] < 0) name[size_t(r)] = count++;
    id[size_t(f)] = name[size_t(r)];
  }
  return id;
}

// Points whose faces close up into a needle: the corners round them add to far less than flat.
std::vector<int> spikePoints(const Soup& s, const Edges& e) {
  std::vector<double> sum(s.v.size(), 0);
  std::vector<char> border(s.v.size(), 0);
  for (auto& t : s.t)
    for (int k = 0; k < 3; ++k) {
      const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
      sum[size_t(a)] += angleBetween(s.v[size_t(b)] - s.v[size_t(a)], s.v[size_t(c)] - s.v[size_t(a)]);
    }
  for (auto& [key, use] : e.at)
    if (use.size() != 2) border[size_t(key >> 32)] = border[size_t(key & 0xffffffffu)] = 1;
  const Around at(s);
  std::vector<int> ring;
  std::vector<int> out;
  for (int v = 0; v < int(s.v.size()); ++v) {
    if (border[size_t(v)] || sum[size_t(v)] > 150) continue;
    at.ring(s, v, ring);
    if (ring.size() < 3) continue;
    // and it must stick out: farther from the middle of its ring than the ring is wide
    Vec3 mid;
    for (int w : ring) mid += s.v[size_t(w)] / double(ring.size());
    double wide = 0;
    for (int w : ring) wide += (s.v[size_t(w)] - mid).length() / double(ring.size());
    if ((s.v[size_t(v)] - mid).length() > 2 * wide) out.push_back(v);
  }
  return out;
}

bool segmentHits(const Vec3& p, const Vec3& q, const Vec3& a, const Vec3& b, const Vec3& c) {
  const Vec3 d = q - p, e1 = b - a, e2 = c - a, h = d.cross(e2);
  const double det = e1.dot(h);
  if (std::abs(det) < 1e-12 * d.length() * e1.length() * e2.length()) return false;
  const Vec3 r = p - a, k = r.cross(e1);
  const double u = r.dot(h) / det, v = d.dot(k) / det, t = e2.dot(k) / det;
  return u > 1e-9 && v > 1e-9 && u + v < 1 - 1e-9 && t > 1e-9 && t < 1 - 1e-9;
}

}  // namespace

std::vector<char> crossingFaces(const Soup& s) {
  std::vector<char> bad(s.t.size(), 0);
  if (s.t.empty()) return bad;
  const meshtree::Tree tree(s);
  std::vector<BBox> box(s.t.size());
  for (std::size_t f = 0; f < s.t.size(); ++f)
    for (int k : s.t[f]) box[f].add(s.v[size_t(k)]);
  auto apart = [](const BBox& a, const BBox& b) {
    return a.min.x > b.max.x || b.min.x > a.max.x || a.min.y > b.max.y || b.min.y > a.max.y || a.min.z > b.max.z || b.min.z > a.max.z;
  };
  std::mutex lock;
  inParallel(s.t.size(), [&](std::size_t from, std::size_t to) {
    std::vector<int> todo, hits;
    for (int f = int(from); f < int(to); ++f) {
      const Tri& a = s.t[size_t(f)];
      todo.assign(1, 0);
      while (!todo.empty()) {
        const auto& node = tree.n[size_t(todo.back())];
        todo.pop_back();
        if (apart(node.b, box[size_t(f)])) continue;
        if (node.left >= 0) {
          todo.push_back(node.left), todo.push_back(node.right);
          continue;
        }
        for (int i = node.from; i < node.to; ++i) {
          const int g = tree.item[size_t(i)];
          if (g <= f || apart(box[size_t(g)], box[size_t(f)])) continue;
          const Tri& b = s.t[size_t(g)];
          bool shared = false;
          for (int x : a)
            for (int y : b) shared |= x == y;
          if (shared) continue;
          auto p = [&](int i2) { return s.v[size_t(i2)]; };
          bool hit = false;
          for (int k = 0; k < 3 && !hit; ++k) {
            hit = segmentHits(p(a[size_t(k)]), p(a[size_t((k + 1) % 3)]), p(b[0]), p(b[1]), p(b[2])) ||
                  segmentHits(p(b[size_t(k)]), p(b[size_t((k + 1) % 3)]), p(a[0]), p(a[1]), p(a[2]));
          }
          if (hit) hits.push_back(f), hits.push_back(g);
        }
      }
    }
    const std::lock_guard<std::mutex> g(lock);
    for (int f : hits) bad[size_t(f)] = 1;
  });
  return bad;
}

namespace {

std::vector<std::vector<int>> holeLoops(const Mesh& m) {
  const mesh::Topology t(m);
  return mesh::nakedLoops(m, t);
}

void keepFaces(Soup& s, const std::vector<char>& drop) {
  std::vector<Tri> t;
  t.reserve(s.t.size());
  for (std::size_t f = 0; f < s.t.size(); ++f)
    if (!drop[f]) t.push_back(s.t[f]);
  s.t = std::move(t);
}

// ---- mending ------------------------------------------------------------------------------------

// Needle and cap faces: a needle's short side closes to a point, a cap's long side is turned.
int removeDegenerate(Soup& s) {
  int done = 0;
  for (int pass = 0; pass < 4; ++pass) {
    const auto bad = degenerateFaces(s);
    Edges e(s);
    Sets same(int(s.v.size()));
    std::vector<char> drop(s.t.size(), 0), touched(s.t.size(), 0);
    int now = 0;
    for (int f = 0; f < int(s.t.size()); ++f) {
      if (!bad[size_t(f)] || touched[size_t(f)]) continue;
      const Tri t = s.t[size_t(f)];
      int shortest = 0, longest = 0;
      double len[3];
      for (int k = 0; k < 3; ++k) len[k] = (s.v[size_t(t[size_t(k)])] - s.v[size_t(t[size_t((k + 1) % 3)])]).length();
      for (int k = 1; k < 3; ++k) {
        if (len[k] < len[shortest]) shortest = k;
        if (len[k] > len[longest]) longest = k;
      }
      if (len[shortest] < 0.05 * len[longest]) {
        same.join(t[size_t((shortest + 1) % 3)], t[size_t(shortest)]);
        drop[size_t(f)] = 1, ++now;
        continue;
      }
      // a cap: swap the long side with the face across it
      const int a = t[size_t(longest)], b = t[size_t((longest + 1) % 3)], c = t[size_t((longest + 2) % 3)];
      const int g = e.other(a, b, f);
      if (g < 0 || touched[size_t(g)]) continue;
      int d = -1;
      for (int k : s.t[size_t(g)])
        if (k != a && k != b) d = k;
      if (d < 0 || d == c || !e.of(c, d).empty()) continue;
      s.t[size_t(f)] = {a, d, c};
      s.t[size_t(g)] = {d, b, c};
      touched[size_t(f)] = touched[size_t(g)] = 1, ++now;
    }
    std::vector<Tri> out;
    for (std::size_t f = 0; f < s.t.size(); ++f) {
      if (drop[f]) continue;
      Tri t = s.t[f];
      for (int& k : t) k = same.find(k);
      if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2]) out.push_back(t);
    }
    s.t = std::move(out);
    done += now;
    if (!now) break;
  }
  return done;
}

// Points where two fans of faces only touch are pulled apart by a hair.
int splitPoints(Soup& s) {
  int done = 0;
  const auto f = pinchedFans(s, Edges(s));
  const double hair = std::max(mesh::box(asMesh(s)).diagonal() * 2e-6, 1e-6);
  for (auto& [v, lists] : f) {
    for (std::size_t k = 1; k < lists.size(); ++k) {
      Vec3 mid;
      for (int g : lists[k]) mid += triCentre(s, g) / double(lists[k].size());
      const int copy = int(s.v.size());
      s.v.push_back(s.v[size_t(v)] + (mid - s.v[size_t(v)]).normalized() * hair);
      for (int g : lists[k])
        for (int& w : s.t[size_t(g)])
          if (w == v) w = copy;
      ++done;
    }
  }
  return done;
}

// Neighbours agree on the outside; closed pieces face out.
int orient(Soup& s) {
  const Edges e(s);
  std::vector<int> side(s.t.size(), 0);
  int turned = 0;
  for (int start = 0; start < int(s.t.size()); ++start) {
    if (side[size_t(start)]) continue;
    std::vector<int> shell{start};
    side[size_t(start)] = 1;
    bool shut = true;
    for (std::size_t i = 0; i < shell.size(); ++i) {
      const int f = shell[i];
      for (int k = 0; k < 3; ++k) {
        const int a = s.t[size_t(f)][size_t(k)], b = s.t[size_t(f)][size_t((k + 1) % 3)];
        const int g = e.other(a, b, f);
        if (g < 0) {
          shut = false;
          continue;
        }
        if (side[size_t(g)]) continue;
        bool sameWay = false;
        for (int q = 0; q < 3; ++q) sameWay |= s.t[size_t(g)][size_t(q)] == a && s.t[size_t(g)][size_t((q + 1) % 3)] == b;
        side[size_t(g)] = sameWay ? -side[size_t(f)] : side[size_t(f)];
        shell.push_back(g);
      }
    }
    int against = 0;
    double volume = 0;
    const Vec3 o = s.v[size_t(s.t[size_t(start)][0])];
    for (int f : shell) {
      against += side[size_t(f)] < 0;
      const Tri& t = s.t[size_t(f)];
      volume += side[size_t(f)] * (s.v[size_t(t[0])] - o).dot((s.v[size_t(t[1])] - o).cross(s.v[size_t(t[2])] - o));
    }
    const bool flip = shut ? volume < 0 : against * 2 > int(shell.size());
    for (int f : shell)
      if ((side[size_t(f)] < 0) != flip) std::swap(s.t[size_t(f)][1], s.t[size_t(f)][2]), ++turned;
  }
  return turned;
}

// Where the open borders are now, sorted, so that they can be told apart from openings cut later.
std::vector<std::array<double, 3>> borderPlaces(const Soup& s) {
  std::vector<std::array<double, 3>> out;
  const Edges e(s);
  for (auto& [key, use] : e.at)
    if (use.size() == 1)
      for (const int v : {int(key >> 32), int(key & 0xffffffffu)}) out.push_back({s.v[size_t(v)].x, s.v[size_t(v)].y, s.v[size_t(v)].z});
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

// Fills holes, then cuts the new faces down to the size of those around and smooths them into the
// surface, so that a filled hole does not stand out as a flat plate.
// `leave`: borders through these places are not holes to fill here.
int fillHoles(Soup& s, int largest, const std::vector<std::array<double, 3>>* leave = nullptr) {
  Mesh m = asMesh(s);
  auto loops = holeLoops(m);
  if (largest > 0) std::erase_if(loops, [&](const auto& l) { return int(l.size()) > largest; });
  if (leave && !loops.empty()) {
    const mesh::Topology t(m);
    std::erase_if(loops, [&](const auto& l) {
      for (int k : l) {
        const Vec3& p = m.v[size_t(t.first[size_t(k)])];
        if (std::binary_search(leave->begin(), leave->end(), std::array<double, 3>{p.x, p.y, p.z})) return true;
      }
      return false;
    });
  }
  if (loops.empty()) return 0;
  // the usual edge length round each hole decides how fine its filling is
  const mesh::Topology topo(m);
  double h = 0;
  int n = 0;
  for (auto& l : loops)
    for (std::size_t i = 0; i < l.size(); ++i)
      h += (m.v[size_t(topo.first[size_t(l[i])])] - m.v[size_t(topo.first[size_t(l[(i + 1) % l.size()])])]).length(), ++n;
  h /= std::max(n, 1);
  const std::size_t before = m.f.size();
  Mesh full = mesh::filled(m, loops);
  Soup out;
  out.v = full.v;
  for (auto& f : full.f) out.t.push_back({f.a, f.b, f.c});
  std::vector<char> added(out.t.size(), 0);
  for (std::size_t f = before; f < out.t.size(); ++f) added[f] = 1;
  const std::size_t oldPoints = out.v.size();
  // The faces that hold two or more of the filling's points: every edge between two such points is
  // among their edges, which is all that the refining below asks about.
  std::vector<char> near_;
  auto byFilling = [&]() {
    near_.assign(out.v.size(), 0);
    for (std::size_t f = 0; f < out.t.size(); ++f)
      if (added[f])
        for (int k : out.t[f]) near_[size_t(k)] = 1;
    std::vector<int> list;
    for (std::size_t f = 0; f < out.t.size(); ++f) {
      const Tri& t = out.t[f];
      if (near_[size_t(t[0])] + near_[size_t(t[1])] + near_[size_t(t[2])] >= 2) list.push_back(int(f));
    }
    return list;
  };
  for (int pass = 0; pass < 10; ++pass) {
    Edges e(out, byFilling());
    std::vector<std::pair<double, std::pair<int, int>>> long_;
    for (auto& [key, use] : e.at) {
      if (use.size() != 2 || !added[size_t(use[0])] || !added[size_t(use[1])]) continue;
      const int a = int(key >> 32), b = int(key & 0xffffffffu);
      const double len = (out.v[size_t(a)] - out.v[size_t(b)]).length();
      if (len > 1.35 * h) long_.push_back({len, {a, b}});
    }
    if (long_.empty() || out.t.size() > before + 400000) break;
    std::sort(long_.rbegin(), long_.rend());
    std::vector<char> busy(out.t.size(), 0);
    for (auto& [len, ab] : long_) {
      const auto [a, b] = ab;
      const auto use = e.of(a, b);
      if (use.size() != 2 || busy[size_t(use[0])] || busy[size_t(use[1])]) continue;
      const int mid = int(out.v.size());
      out.v.push_back((out.v[size_t(a)] + out.v[size_t(b)]) * 0.5);
      for (int f : use) {
        Tri t = out.t[size_t(f)];
        int k = 0;
        while (k < 3 && !((t[size_t(k)] == a && t[size_t((k + 1) % 3)] == b) || (t[size_t(k)] == b && t[size_t((k + 1) % 3)] == a))) ++k;
        if (k == 3) continue;
        const int p = t[size_t(k)], q = t[size_t((k + 1) % 3)], r = t[size_t((k + 2) % 3)];
        out.t[size_t(f)] = {p, mid, r};
        out.t.push_back({mid, q, r});
        added.push_back(1), busy.push_back(1);
        busy[size_t(f)] = 1;
      }
    }
    // turn edges inside the filling towards equal corners (Delaunay)
    for (int again = 0; again < 3; ++again) {
      Edges now(out, byFilling());
      std::vector<char> used(out.t.size(), 0);
      for (auto& [key, use] : now.at) {
        if (use.size() != 2 || !added[size_t(use[0])] || !added[size_t(use[1])] || used[size_t(use[0])] || used[size_t(use[1])]) continue;
        const int a = int(key >> 32), b = int(key & 0xffffffffu);
        int f = use[0], g = use[1];
        const Tri t = out.t[size_t(f)];
        bool forward = false;
        for (int k = 0; k < 3; ++k) forward |= t[size_t(k)] == a && t[size_t((k + 1) % 3)] == b;
        if (!forward) std::swap(f, g);
        int c = -1, d = -1;
        for (int k : out.t[size_t(f)])
          if (k != a && k != b) c = k;
        for (int k : out.t[size_t(g)])
          if (k != a && k != b) d = k;
        if (c < 0 || d < 0 || c == d || !now.of(c, d).empty()) continue;
        const double opposite = angleBetween(out.v[size_t(a)] - out.v[size_t(c)], out.v[size_t(b)] - out.v[size_t(c)]) +
                                angleBetween(out.v[size_t(a)] - out.v[size_t(d)], out.v[size_t(b)] - out.v[size_t(d)]);
        if (opposite <= 180.5) continue;
        out.t[size_t(f)] = {c, a, d};
        out.t[size_t(g)] = {d, b, c};
        used[size_t(f)] = used[size_t(g)] = 1;
      }
    }
  }
  // Fairing: the new points (and those the filling added) move until the surface bends evenly.
  std::vector<int> free_;
  for (std::size_t v = oldPoints; v < out.v.size(); ++v) free_.push_back(int(v));
  if (!free_.empty()) {
    const Around around(out);
    std::vector<std::vector<int>> next(out.v.size());
    for (int v : free_) around.ring(out, v, next[size_t(v)]);
    for (int v : free_)
      for (int w : next[size_t(v)])
        if (next[size_t(w)].empty()) around.ring(out, w, next[size_t(w)]);
    auto lap = [&](int v) {
      Vec3 c;
      for (int w : next[size_t(v)]) c += out.v[size_t(w)];
      return next[size_t(v)].empty() ? Vec3{} : c / double(next[size_t(v)].size()) - out.v[size_t(v)];
    };
    std::vector<Vec3> l(out.v.size());
    std::vector<char> need(out.v.size(), 0);
    for (int v : free_) {
      need[size_t(v)] = 1;
      for (int w : next[size_t(v)]) need[size_t(w)] = 1;
    }
    std::vector<int> list;
    for (std::size_t v = 0; v < need.size(); ++v)
      if (need[v]) list.push_back(int(v));
    for (int it = 0; it < 200; ++it) {  // membrane first: fast
      for (int v : free_) out.v[size_t(v)] += lap(v) * 0.8;
    }
    for (int it = 0; it < 600; ++it) {  // then bending
      for (int v : list) l[size_t(v)] = lap(v);
      for (int v : free_) {
        Vec3 c;
        for (int w : next[size_t(v)]) c += l[size_t(w)];
        if (next[size_t(v)].empty()) continue;
        out.v[size_t(v)] += (l[size_t(v)] - c / double(next[size_t(v)].size())) * 0.3;
      }
    }
  }
  s = std::move(out);
  return int(loops.size());
}

// Where two surfaces touch along an edge or at a point, which face belongs to which cannot be
// told from the edge itself. The faces round it are cut out and the openings filled afresh, a
// ring wider each time the same place comes up again.
int cutPinches(Soup& s, int largestHole, bool fill, const std::vector<std::array<double, 3>>* leave = nullptr) {
  int cleared = 0;
  for (int pass = 0; pass < 6; ++pass) {
    keepFaces(s, doubledFaces(s));
    // loose fins go first: a face on a pinched edge with a side that meets nothing
    for (int again = 0; again < 4; ++again) {
      const Edges e(s);
      std::vector<char> fin(s.t.size(), 0);
      bool any = false;
      for (std::size_t f = 0; f < s.t.size(); ++f) {
        int lone = 0, many = 0;
        for (int k = 0; k < 3; ++k) {
          const auto n = e.of(s.t[f][size_t(k)], s.t[f][size_t((k + 1) % 3)]).size();
          lone += n == 1, many += n > 2;
        }
        if (lone && many) fin[f] = 1, any = true;
      }
      if (!any) break;
      keepFaces(s, fin);
    }
    const Edges e(s);
    std::vector<char> point(s.v.size(), 0);
    int n = 0;
    for (auto& [key, use] : e.at)
      if (use.size() > 2) point[size_t(key >> 32)] = point[size_t(key & 0xffffffffu)] = 1, ++n;
    if (!n) break;
    cleared += n;
    for (int ring = 0; ring < pass; ++ring) {
      std::vector<char> more = point;
      for (auto& t : s.t)
        if (point[size_t(t[0])] || point[size_t(t[1])] || point[size_t(t[2])])
          for (int k : t) more[size_t(k)] = 1;
      point = std::move(more);
    }
    std::vector<char> drop(s.t.size(), 0);
    for (std::size_t k = 0; k < s.t.size(); ++k) drop[k] = point[size_t(s.t[k][0])] || point[size_t(s.t[k][1])] || point[size_t(s.t[k][2])];
    keepFaces(s, drop);
    splitPoints(s);
    if (fill) fillHoles(s, largestHole, leave);
  }
  cleared += splitPoints(s);
  return cleared;
}

}  // namespace

int Health::problems() const {
  return holes + pinchedEdges + pinchedPoints + degenerate + doubled + turned + spikes + crossing + smallShells;
}

std::string Health::describe() const {
  std::ostringstream o;
  o << faces << " triangles, " << vertices << " points, " << shells << (shells == 1 ? " piece" : " pieces") << (closed ? ", closed" : ", open");
  auto line = [&](int n, const char* what) {
    if (n) o << "\n  " << n << ' ' << what;
  };
  line(holes, "holes (open borders)");
  line(pinchedEdges, "edges shared by three or more faces");
  line(pinchedPoints, "points where separate surfaces only touch");
  line(degenerate, "faces with no area");
  line(doubled, "faces doubled");
  line(turned, "faces turned the wrong way");
  line(spikes, "spikes");
  line(crossing, "faces passing through each other");
  line(smallShells, "small loose pieces");
  if (!problems()) o << "\n  nothing wrong";
  return o.str();
}

Health examine(const Mesh& m) {
  Health h;
  Soup s = welded(m);
  h.faces = int(s.t.size()), h.vertices = int(s.v.size());
  if (s.t.empty()) return h;
  const Edges e(s);
  for (auto& [k, u] : e.at) h.openEdges += u.size() == 1, h.pinchedEdges += u.size() > 2;
  h.pinchedPoints = int(pinchedFans(s, e).size());
  for (char c : degenerateFaces(s)) h.degenerate += c;
  for (char c : doubledFaces(s)) h.doubled += c;
  h.holes = int(holeLoops(asMesh(s)).size());
  int count = 0;
  const auto piece = pieceOfFace(s, e, count);
  h.shells = count;
  std::vector<double> area(size_t(std::max(count, 1)), 0);
  double total = 0;
  for (int f = 0; f < int(s.t.size()); ++f) area[size_t(piece[size_t(f)])] += triArea(s, f), total += triArea(s, f);
  for (double a : area) h.smallShells += count > 1 && a < 0.01 * total;
  h.spikes = int(spikePoints(s, e).size());
  for (char c : crossingFaces(s)) h.crossing += c;
  Soup o = s;
  h.turned = orient(o);
  h.closed = h.openEdges == 0 && h.pinchedEdges == 0;
  return h;
}

Mesh repair(const Mesh& m, const Repairs& how, std::string* report) {
  Soup s = welded(m, how.closeGaps);
  if (s.t.empty()) throw GeometryError("the mesh has no faces");
  std::ostringstream done;
  auto say = [&](int n, const char* what) {
    if (n > 0) done << (done.tellp() > 0 ? ", " : "") << n << ' ' << what;
  };
  work::check();
  if (how.degenerate) {
    auto d = doubledFaces(s);
    say(int(std::count(d.begin(), d.end(), 1)), "doubled faces removed");
    keepFaces(s, d);
    say(removeDegenerate(s), "flat faces removed");
  }
  work::check();
  if (how.pinched) say(cutPinches(s, how.largestHole, how.holes), "pinched edges and points cleared");
  work::check();
  // Loose pieces with next to no area. Cutting out crossing faces can leave crumbs of its own, so this runs again
  // at the end: a surface laid over a crumb of a few millimetres has nothing to hold it and can fly far off.
  auto dropCrumbs = [&](const char* what, int fewer) {  // `fewer`: only pieces of fewer triangles than this; 0 = any
    const Edges e(s);
    int count = 0;
    const auto piece = pieceOfFace(s, e, count);
    std::vector<double> area(size_t(std::max(count, 1)), 0);
    double total = 0;
    std::vector<int> size(area.size(), 0);
    for (int f = 0; f < int(s.t.size()); ++f) area[size_t(piece[size_t(f)])] += triArea(s, f), total += triArea(s, f), ++size[size_t(piece[size_t(f)])];
    auto loose = [&](size_t p) { return count > 1 && area[p] < 0.01 * total && (!fewer || size[p] < fewer); };
    std::vector<char> drop(s.t.size(), 0);
    int gone = 0;
    for (size_t p = 0; p < area.size(); ++p) gone += loose(p);
    if (gone)
      for (int f = 0; f < int(s.t.size()); ++f) drop[size_t(f)] = loose(size_t(piece[size_t(f)]));
    keepFaces(s, drop);
    say(gone, what);
  };
  if (how.smallShells) dropCrumbs("small loose pieces removed", 0);
  work::check();
  if (how.orientation) say(orient(s), "faces turned");
  work::check();
  if (how.spikes) {
    int count = 0;
    for (int pass = 0; pass < 3; ++pass) {
      work::check();
      const Edges e(s);
      const auto sp = spikePoints(s, e);
      if (sp.empty()) break;
      const Around at(s);
      std::vector<int> ring;
      for (int v : sp) {
        at.ring(s, v, ring);
        Vec3 c;
        for (int w : ring) c += s.v[size_t(w)] / double(ring.size());
        s.v[size_t(v)] = c;
      }
      count += int(sp.size());
    }
    say(count, "spikes flattened");
  }
  work::check();
  if (how.crossing) {
    int count = 0;
    for (int pass = 0; pass < 3; ++pass) {
      work::check();
      auto bad = crossingFaces(s);
      const int n = int(std::count(bad.begin(), bad.end(), 1));
      if (!n) break;
      // a ring more round each, so the filling has room
      std::vector<char> point(s.v.size(), 0);
      for (std::size_t f = 0; f < s.t.size(); ++f)
        if (bad[f])
          for (int k : s.t[f]) point[size_t(k)] = 1;
      for (std::size_t f = 0; f < s.t.size(); ++f)
        for (int k : s.t[f]) bad[f] = bad[f] || point[size_t(k)];
      // only the openings cut here are filled: the mesh's own borders are not crossing faces
      const auto own = borderPlaces(s);
      keepFaces(s, bad);
      splitPoints(s);
      fillHoles(s, 2000, &own);
      cutPinches(s, 2000, true, &own);
      orient(s);
      count += n;
    }
    say(count, "crossing faces cut out and filled");
  }
  work::check();
  if (how.holes) say(fillHoles(s, how.largestHole), "holes filled");
  work::check();
  if (how.orientation) orient(s);
  // filling can itself leave a pinch
  work::check();
  if (how.pinched) say(cutPinches(s, how.largestHole, how.holes), "more pinches cleared");
  work::check();
  if (how.smallShells) dropCrumbs("crumbs left by the mending removed", 100);
  work::check();
  if (how.orientation) orient(s);
  if (report) *report = done.str().empty() ? "nothing needed mending" : done.str();
  return asMesh(s);
}

}  // namespace ak::reverse
