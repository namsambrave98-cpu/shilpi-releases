// The patch network and, with it, where on the network every point of the mesh belongs.
//
// The mesh is thinned by folding one point into a neighbour at a time, those that change its form
// least first. Each time, the points that lay on the triangles that changed are carried over to the
// new ones (by laying the old triangles flat), so that at the end every point of the fine mesh
// still knows its triangle of the coarse one and its place in it. The coarse triangles are then
// paired into quads and each face split into four-sided ones: those are the patches, and each point
// of the mesh has a patch and a (u, v) on it. Nothing has to be guessed by looking for the nearest
// place, which on thin lips or between strands of hair is as often as not the wrong side.
#include "reverse_layout.hpp"

#include <queue>
#include <set>

namespace ak::reverse {
namespace {

struct Quadric {
  double a = 0, b = 0, c = 0, d = 0, e = 0, f = 0, g = 0, h = 0, i = 0, j = 0;
  void plane(const Vec3& n, double k, double w) {  // n.x + k = 0
    a += w * n.x * n.x, b += w * n.x * n.y, c += w * n.x * n.z, d += w * n.x * k;
    e += w * n.y * n.y, f += w * n.y * n.z, g += w * n.y * k;
    h += w * n.z * n.z, i += w * n.z * k, j += w * k * k;
  }
  Quadric operator+(const Quadric& o) const {
    return {a + o.a, b + o.b, c + o.c, d + o.d, e + o.e, f + o.f, g + o.g, h + o.h, i + o.i, j + o.j};
  }
  double at(const Vec3& p) const {
    return p.x * (a * p.x + 2 * b * p.y + 2 * c * p.z + 2 * d) + p.y * (e * p.y + 2 * f * p.z + 2 * g) + p.z * (h * p.z + 2 * i) + j;
  }
};

struct Tracked {
  int point;          // into Layout::points
  float b0, b1, b2;   // barycentric in the triangle's own order
};

struct Flat {
  double x = 0, y = 0;
};
double area2(const Flat& a, const Flat& b, const Flat& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

double quality(const Vec3& a, const Vec3& b, const Vec3& c) {  // 1 for an equal-sided triangle, 0 for a sliver
  const double s = (b - a).dot(b - a) + (c - b).dot(c - b) + (a - c).dot(a - c);
  return s > 0 ? 3.4641016 * (b - a).cross(c - a).length() / s : 0;
}

class Thinner {
 public:
  std::vector<Vec3> p;
  std::vector<Tri> t;
  std::vector<char> dead;
  std::vector<std::vector<int>> at;            // triangles round each point
  std::vector<std::vector<Tracked>> held;      // points of the fine mesh on each triangle
  int left = 0;

  Thinner(const Soup& s) : p(s.v), t(s.t), dead(s.t.size(), 0), at(s.v.size()), held(s.t.size()), left(int(s.t.size())), q(s.v.size()), border(s.v.size(), 0), stamp(s.v.size(), 0) {
    for (int f = 0; f < int(t.size()); ++f)
      for (int k : t[size_t(f)]) at[size_t(k)].push_back(f);
    const Edges e(s);
    for (int f = 0; f < int(t.size()); ++f) {
      const Vec3 r = rawNormal(s, f);
      const Vec3 n = r.normalized();
      const double w = r.length() / 2;
      for (int k : t[size_t(f)]) q[size_t(k)].plane(n, -n.dot(p[size_t(k)]), w);
      for (int k = 0; k < 3; ++k) {
        const int a = t[size_t(f)][size_t(k)], b = t[size_t(f)][size_t((k + 1) % 3)];
        if (e.of(a, b).size() == 2) continue;
        // an open border is held by a plane standing on it
        const Vec3 along = p[size_t(b)] - p[size_t(a)];
        const Vec3 side = along.cross(n).normalized();
        const double weight = 100 * along.dot(along);
        border[size_t(a)] = border[size_t(b)] = 1;
        q[size_t(a)].plane(side, -side.dot(p[size_t(a)]), weight);
        q[size_t(b)].plane(side, -side.dot(p[size_t(b)]), weight);
      }
    }
    for (int v = 0; v < int(p.size()); ++v) offer(v);
  }

  // Edges are turned where the two triangles then have better corners; their points go with them.
  void turn() {
    for (int pass = 0; pass < 6; ++pass) {
      std::unordered_map<std::uint64_t, std::vector<int>> edges;
      std::vector<int> valence(p.size(), 0);
      for (int f = 0; f < int(t.size()); ++f)
        if (!dead[size_t(f)])
          for (int k = 0; k < 3; ++k) edges[edgeKey(t[size_t(f)][size_t(k)], t[size_t(f)][size_t((k + 1) % 3)])].push_back(f);
      for (auto& [key, use] : edges)
        ++valence[size_t(key >> 32)], ++valence[size_t(key & 0xffffffffu)];
      std::vector<std::uint64_t> order;
      for (auto& [key, use] : edges)
        if (use.size() == 2) order.push_back(key);
      std::sort(order.begin(), order.end());
      std::vector<char> used(t.size(), 0);
      std::set<std::uint64_t> made;
      int done = 0;
      for (auto key : order) {
        const auto& use = edges[key];
        int f = use[0], g = use[1];
        if (used[size_t(f)] || used[size_t(g)]) continue;
        const int a = int(key >> 32), b = int(key & 0xffffffffu);
        bool forward = false;
        for (int k = 0; k < 3; ++k) forward |= t[size_t(f)][size_t(k)] == a && t[size_t(f)][size_t((k + 1) % 3)] == b;
        if (!forward) std::swap(f, g);
        int c = -1, d = -1;
        for (int k : t[size_t(f)])
          if (k != a && k != b) c = k;
        for (int k : t[size_t(g)])
          if (k != a && k != b) d = k;
        if (c < 0 || d < 0 || c == d || edges.count(edgeKey(c, d)) || made.count(edgeKey(c, d))) continue;
        if (valence[size_t(a)] <= 3 || valence[size_t(b)] <= 3) continue;
        const Vec3 &A = p[size_t(a)], &B = p[size_t(b)], &C = p[size_t(c)], &D = p[size_t(d)];
        const Vec3 n1 = (B - A).cross(C - A).normalized(), n2 = (A - B).cross(D - B).normalized();
        if (n1.dot(n2) < 0.75) continue;
        const Vec3 m1 = (A - C).cross(D - C).normalized(), m2 = (B - D).cross(C - D).normalized();
        const Vec3 n = (n1 + n2).normalized();
        if (m1.dot(n) < 0.7 || m2.dot(n) < 0.7) continue;
        const double before = std::min(quality(A, B, C), quality(B, A, D)), after = std::min(quality(C, A, D), quality(D, B, C));
        const int off = std::abs(valence[size_t(a)] - 6) + std::abs(valence[size_t(b)] - 6) + std::abs(valence[size_t(c)] - 6) + std::abs(valence[size_t(d)] - 6);
        const int then = std::abs(valence[size_t(a)] - 7) + std::abs(valence[size_t(b)] - 7) + std::abs(valence[size_t(c)] - 5) + std::abs(valence[size_t(d)] - 5);
        if (!(after > before * 1.1 && then <= off + 1) && !(then < off && after > before * 0.8)) continue;
        // lay the two flat about their shared edge
        const double l = (B - A).length();
        auto flat = [&](const Vec3& x, double side) {
          const double along = (x - A).dot((B - A) / l);
          return Flat{along, side * ((x - A) - (B - A) * (along / l)).length()};
        };
        const Flat fa{0, 0}, fb{l, 0}, fc = flat(C, 1), fd = flat(D, -1);
        if (area2(fc, fa, fd) <= 0 || area2(fd, fb, fc) <= 0) continue;
        auto whereIs = [&](int v) { return v == a ? fa : v == b ? fb : v == c ? fc : fd; };
        std::vector<std::pair<int, Flat>> moving;
        for (int h : {f, g}) {
          for (auto& k : held[size_t(h)]) {
            const float bary[3] = {k.b0, k.b1, k.b2};
            Flat x;
            for (int i = 0; i < 3; ++i) {
              const Flat at_ = whereIs(t[size_t(h)][size_t(i)]);
              x.x += bary[i] * at_.x, x.y += bary[i] * at_.y;
            }
            moving.push_back({k.point, x});
          }
          held[size_t(h)].clear();
        }
        for (int k : t[size_t(f)]) std::erase(at[size_t(k)], f);
        for (int k : t[size_t(g)]) std::erase(at[size_t(k)], g);
        t[size_t(f)] = {c, a, d}, t[size_t(g)] = {d, b, c};
        for (int k : t[size_t(f)]) at[size_t(k)].push_back(f);
        for (int k : t[size_t(g)]) at[size_t(k)].push_back(g);
        for (auto& [point, x] : moving) {
          double best = -1e300, bary[3] = {1, 0, 0};
          int to = f;
          for (int h : {f, g}) {
            const Flat u = whereIs(t[size_t(h)][0]), v = whereIs(t[size_t(h)][1]), w = whereIs(t[size_t(h)][2]);
            const double whole = area2(u, v, w);
            if (std::abs(whole) < 1e-300) continue;
            const double w0 = area2(x, v, w) / whole, w1 = area2(u, x, w) / whole, w2 = 1 - w0 - w1;
            const double least = std::min({w0, w1, w2});
            if (least > best) best = least, to = h, bary[0] = w0, bary[1] = w1, bary[2] = w2;
          }
          double sum = 0;
          for (double& k : bary) k = std::max(k, 0.0), sum += k;
          held[size_t(to)].push_back({point, float(bary[0] / sum), float(bary[1] / sum), float(bary[2] / sum)});
        }
        --valence[size_t(a)], --valence[size_t(b)], ++valence[size_t(c)], ++valence[size_t(d)];
        used[size_t(f)] = used[size_t(g)] = 1;
        made.insert(edgeKey(c, d));
        ++done;
      }
      if (!done) break;
    }
  }

  void run(int target) {
    while (left > target && !queue.empty()) {
      const Item item = queue.top();
      queue.pop();
      if (item.stamp != stamp[size_t(item.from)]) continue;
      collapse(item.from, item.to);
    }
  }

 private:
  struct Item {
    double cost;
    int from, to, stamp;
    bool operator<(const Item& o) const { return cost > o.cost; }
  };
  std::vector<Quadric> q;
  std::vector<char> border;
  std::vector<int> stamp;
  std::priority_queue<Item> queue;
  std::vector<int> banned;

  // The link of a point: the neighbours in order round it, with the triangle after each.
  bool link(int v, std::vector<int>& ring, std::vector<int>& tris, bool& open) const {
    std::map<int, std::pair<int, int>> next;  // x -> (y, triangle)
    std::set<int> into;
    for (int f : at[size_t(v)]) {
      const Tri& u = t[size_t(f)];
      int k = 0;
      while (k < 3 && u[size_t(k)] != v) ++k;
      if (k == 3) return false;
      const int x = u[size_t((k + 1) % 3)], y = u[size_t((k + 2) % 3)];
      if (!next.emplace(x, std::pair{y, f}).second) return false;
      if (!into.insert(y).second) return false;
    }
    if (next.empty()) return false;
    int start = next.begin()->first;
    open = false;
    for (auto& [x, y] : next)
      if (!into.count(x)) start = x, open = true;
    ring.clear(), tris.clear();
    int x = start;
    for (std::size_t i = 0; i < next.size(); ++i) {
      auto it = next.find(x);
      if (it == next.end()) return false;
      ring.push_back(x), tris.push_back(it->second.second);
      x = it->second.first;
    }
    if (open) ring.push_back(x);
    else if (x != start) return false;
    return true;
  }

  void offer(int v) {
    ++stamp[size_t(v)];
    if (at[size_t(v)].empty()) return;
    double best = 1e300;
    int to = -1;
    std::set<int> near;
    for (int f : at[size_t(v)])
      for (int k : t[size_t(f)])
        if (k != v) near.insert(k);
    for (int w : near) {
      const double len2 = (p[size_t(w)] - p[size_t(v)]).dot(p[size_t(w)] - p[size_t(v)]);
      // the change of form, and a little for length so that flat parts stay evenly cut
      const double cost = (q[size_t(v)] + q[size_t(w)]).at(p[size_t(w)]) + 0.004 * len2 * len2;
      if (cost >= best) continue;
      if (allowed(v, w)) best = cost, to = w;
    }
    if (to >= 0) queue.push({best, v, to, stamp[size_t(v)]});
  }

  // v folded into w: may it be, and if so how the triangles round v lie flat
  bool allowed(int v, int w, std::vector<int>* ringOut = nullptr, std::vector<int>* trisOut = nullptr, std::vector<Flat>* flatOut = nullptr) const {
    std::vector<int> ring, tris;
    bool open = false;
    if (!link(v, ring, tris, open)) return false;
    int shared = 0;
    for (int f : tris) shared += t[size_t(f)][0] == w || t[size_t(f)][1] == w || t[size_t(f)][2] == w;
    if (border[size_t(v)] && (!border[size_t(w)] || shared != 1 || !open)) return false;
    if (!border[size_t(v)] && (open || shared != 2)) return false;
    // no edge may come to lie twice
    std::set<int> ofW;
    for (int f : at[size_t(w)])
      for (int k : t[size_t(f)])
        if (k != w) ofW.insert(k);
    int common = 0;
    for (int x : ring) common += ofW.count(x);
    if (common != shared) return false;
    if (left <= 4 || at[size_t(w)].size() + at[size_t(v)].size() > 16u + 4u) return false;
    const std::size_t m = ring.size();
    std::vector<double> angle(tris.size());
    double total = 0;
    for (std::size_t i = 0; i < tris.size(); ++i) {
      angle[i] = angleBetween(p[size_t(ring[i])] - p[size_t(v)], p[size_t(ring[(i + 1) % m])] - p[size_t(v)]) * kPi / 180;
      total += angle[i];
    }
    if (total <= 0) return false;
    const double scale = (open ? kPi : 2 * kPi) / total;
    std::vector<Flat> flat(m);
    double phi = 0;
    int iw = -1;
    for (std::size_t i = 0; i < m; ++i) {
      const double r = (p[size_t(ring[i])] - p[size_t(v)]).length();
      flat[i] = {r * std::cos(phi), r * std::sin(phi)};
      if (i < angle.size()) phi += angle[i] * scale;
      if (ring[i] == w) iw = int(i);
    }
    if (iw < 0) return false;
    for (std::size_t i = 0; i < tris.size(); ++i) {
      const std::size_t j = (i + 1) % m;
      if (ring[i] == w || ring[j] == w) continue;
      const Vec3 &a = p[size_t(w)], &b = p[size_t(ring[i])], &c = p[size_t(ring[j])];
      const Vec3 now = (b - a).cross(c - a);
      const Vec3 was = (b - p[size_t(v)]).cross(c - p[size_t(v)]);
      if (now.dot(was) <= 0.1 * now.length() * was.length()) return false;
      const double shape = quality(a, b, c);
      if (shape < 0.35 && shape < 0.95 * quality(p[size_t(v)], b, c)) return false;
      const double len = (flat[i].x - flat[j].x) * (flat[i].x - flat[j].x) + (flat[i].y - flat[j].y) * (flat[i].y - flat[j].y);
      if (area2(flat[size_t(iw)], flat[i], flat[j]) <= 1e-9 * len) return false;
    }
    if (ringOut) *ringOut = std::move(ring), *trisOut = std::move(tris), *flatOut = std::move(flat);
    return true;
  }

  void collapse(int v, int w) {
    std::vector<int> ring, tris;
    std::vector<Flat> flat;
    if (!allowed(v, w, &ring, &tris, &flat)) {
      offer(v);
      return;
    }
    const std::size_t m = ring.size();
    int iw = 0;
    for (std::size_t i = 0; i < m; ++i)
      if (ring[i] == w) iw = int(i);
    // where the points on the old triangles lie, flat
    std::vector<std::pair<int, Flat>> moving;
    for (std::size_t i = 0; i < tris.size(); ++i) {
      const int f = tris[i];
      const std::size_t j = (i + 1) % m;
      for (auto& h : held[size_t(f)]) {
        const float b[3] = {h.b0, h.b1, h.b2};
        Flat x;
        for (int k = 0; k < 3; ++k) {
          const int u = t[size_t(f)][size_t(k)];
          if (u == ring[i]) x.x += b[k] * flat[i].x, x.y += b[k] * flat[i].y;
          else if (u == ring[j]) x.x += b[k] * flat[j].x, x.y += b[k] * flat[j].y;
        }
        moving.push_back({h.point, x});
      }
      held[size_t(f)].clear();
    }
    std::vector<std::pair<int, std::size_t>> fresh;  // triangle and ring place
    for (std::size_t i = 0; i < tris.size(); ++i) {
      const int f = tris[i];
      const std::size_t j = (i + 1) % m;
      if (ring[i] == w || ring[j] == w) {
        dead[size_t(f)] = 1, --left;
        for (int k : t[size_t(f)]) std::erase(at[size_t(k)], f);
        continue;
      }
      t[size_t(f)] = {w, ring[i], ring[j]};
      at[size_t(w)].push_back(f);
      fresh.push_back({f, i});
    }
    for (auto& [point, x] : moving) {
      double best = -1e300, b[3] = {1, 0, 0};
      int to = -1;
      for (auto [f, i] : fresh) {
        const std::size_t j = (i + 1) % m;
        const Flat &a = flat[size_t(iw)], &c = flat[i], &d = flat[j];
        const double whole = area2(a, c, d);
        if (std::abs(whole) < 1e-300) continue;
        const double w0 = area2(x, c, d) / whole, w1 = area2(a, x, d) / whole, w2 = 1 - w0 - w1;
        const double least = std::min({w0, w1, w2});
        if (least > best) best = least, to = f, b[0] = w0, b[1] = w1, b[2] = w2;
      }
      if (to < 0) continue;
      double sum = 0;
      for (double& k : b) k = std::max(k, 0.0), sum += k;
      held[size_t(to)].push_back({point, float(b[0] / sum), float(b[1] / sum), float(b[2] / sum)});
    }
    at[size_t(v)].clear();
    ++stamp[size_t(v)];
    q[size_t(w)] = q[size_t(w)] + q[size_t(v)];
    std::set<int> again{w};
    for (int x : ring) again.insert(x);
    for (int x : again) offer(x);
  }
};

// (u, v) of a point in a flat four-sided region, by Newton steps.
std::array<double, 2> within(const Flat& x, const std::array<Flat, 4>& c) {
  double u = 0.5, v = 0.5;
  for (int it = 0; it < 12; ++it) {
    const double px = (1 - u) * (1 - v) * c[0].x + u * (1 - v) * c[1].x + u * v * c[2].x + (1 - u) * v * c[3].x - x.x;
    const double py = (1 - u) * (1 - v) * c[0].y + u * (1 - v) * c[1].y + u * v * c[2].y + (1 - u) * v * c[3].y - x.y;
    const double ux = (1 - v) * (c[1].x - c[0].x) + v * (c[2].x - c[3].x), uy = (1 - v) * (c[1].y - c[0].y) + v * (c[2].y - c[3].y);
    const double vx = (1 - u) * (c[3].x - c[0].x) + u * (c[2].x - c[1].x), vy = (1 - u) * (c[3].y - c[0].y) + u * (c[2].y - c[1].y);
    const double det = ux * vy - uy * vx;
    if (std::abs(det) < 1e-14) break;
    u -= (px * vy - py * vx) / det, v -= (ux * py - uy * px) / det;
    u = std::clamp(u, -0.5, 1.5), v = std::clamp(v, -0.5, 1.5);
  }
  return {std::clamp(u, 0.0, 1.0), std::clamp(v, 0.0, 1.0)};
}

}  // namespace

Estimate estimate(const Mesh& m, double tolerance, double foldAngle) {
  const Soup s = welded(m);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  Estimate out;
  BBox box;
  for (auto& p : s.v) box.add(p);
  out.size = box.diagonal();
  out.triangles = s.t.size();
  out.tolerance = tolerance > 0 ? tolerance : niceTolerance(out.size);
  // how sharply the mesh bends at each triangle: the turn to each neighbour over the way to it
  std::vector<double> bend(s.t.size(), 0), across(s.t.size(), 0);
  const Edges e(s);
  for (auto& [key, use] : e.at) {
    if (use.size() != 2) continue;
    const int f = use[0], g = use[1];
    const double turn = angleBetween(triNormal(s, f), triNormal(s, g));
    if (turn >= foldAngle) continue;  // a sharp edge is a patch border, not something to follow
    const double d = (triCentre(s, f) - triCentre(s, g)).length();
    for (int t : {f, g}) bend[size_t(t)] += turn * kPi / 180, across[size_t(t)] += d;
  }
  std::vector<double> k(s.t.size(), 0);
  for (std::size_t f = 0; f < s.t.size(); ++f) k[f] = across[f] > 0 ? bend[f] / across[f] : 0;
  // evened out a little, so that the roughness of a scan does not count as form
  for (int pass = 0; pass < 2; ++pass) {
    std::vector<double> next = k;
    for (auto& [key, use] : e.at)
      if (use.size() == 2) next[size_t(use[0])] += k[size_t(use[1])], next[size_t(use[1])] += k[size_t(use[0])];
    std::vector<int> n(s.t.size(), 1);
    for (auto& [key, use] : e.at)
      if (use.size() == 2) ++n[size_t(use[0])], ++n[size_t(use[1])];
    for (std::size_t f = 0; f < k.size(); ++f) k[f] = next[f] / n[f];
  }
  double area = 0;
  for (int f = 0; f < int(s.t.size()); ++f) area += triArea(s, f);
  const double edge = std::sqrt(area / double(s.t.size()) * 2.31);  // of an equal-sided triangle of the average area
  double want = 0;
  for (int f = 0; f < int(s.t.size()); ++f) {
    // The patch side that suits the bend here: the tighter the bend or the tolerance, the shorter.
    // The factor is measured on a sculpted head (features matter more there than smooth curvature).
    double h = out.size / 6;
    if (k[size_t(f)] > 1e-12) h = std::min(h, 3.3 * std::sqrt(out.tolerance / k[size_t(f)]));
    h = std::max(h, 2 * edge);
    want += triArea(s, f) / (h * h);
  }
  out.mostPatches = int(std::max<std::size_t>(24, s.t.size() / 8));
  out.patches = int(std::clamp(want, 24.0, double(out.mostPatches)));
  out.control = 6;
  out.resolution = std::clamp(int(std::lround(std::sqrt(1.5 * double(s.t.size()) / out.patches))), 8, 20);
  return out;
}

Layout makeLayout(const Mesh& m, const LayoutOptions& how, const Progress& progress) {
  if (progress) progress("laying out patches");
  Soup fine = welded(m);
  if (fine.t.size() < 4) throw GeometryError("the mesh has too few faces");
  Layout out;
  Thinner thin(fine);
  // the points to be placed: every corner and the middle of every triangle
  out.points = fine.v;
  {
    std::vector<char> done(fine.v.size(), 0);
    for (int f = 0; f < int(fine.t.size()); ++f) {
      const Tri& u = fine.t[size_t(f)];
      for (int k = 0; k < 3; ++k)
        if (!done[size_t(u[size_t(k)])])
          done[size_t(u[size_t(k)])] = 1, thin.held[size_t(f)].push_back({u[size_t(k)], k == 0 ? 1.f : 0.f, k == 1 ? 1.f : 0.f, k == 2 ? 1.f : 0.f});
      thin.held[size_t(f)].push_back({int(out.points.size()), 1.f / 3, 1.f / 3, 1.f / 3});
      out.points.push_back(triCentre(fine, f));
    }
  }
  const int patches = how.patches > 0 ? how.patches : estimate(m, how.tolerance, how.foldAngle).patches;
  thin.run(std::clamp(patches / 2, 12, 2000000));
  thin.turn();

  // ---- pairs of coarse triangles into four-sided faces, the squarest first
  Soup s;
  s.v = thin.p;
  std::vector<int> from;
  for (int f = 0; f < int(thin.t.size()); ++f)
    if (!thin.dead[size_t(f)]) s.t.push_back(thin.t[size_t(f)]), from.push_back(f);
  const Edges e(s);
  struct Pair {
    double worst;
    int f, g;
    std::array<int, 4> q;
  };
  std::vector<Pair> pairs;
  for (auto& [key, use] : e.at) {
    if (use.size() != 2) continue;
    const int a = int(key >> 32), b = int(key & 0xffffffffu);
    const int f = use[0], g = use[1];
    const Tri& t = s.t[size_t(f)];
    int k = 0;
    while (k < 3 && (t[size_t(k)] == a || t[size_t(k)] == b)) ++k;
    int d = -1;
    for (int v : s.t[size_t(g)])
      if (v != a && v != b) d = v;
    if (k == 3 || d < 0 || d == t[size_t(k)]) continue;
    const std::array<int, 4> q{t[size_t(k)], t[size_t((k + 1) % 3)], d, t[size_t((k + 2) % 3)]};
    double worst = 0;
    for (int i = 0; i < 4; ++i) {
      const Vec3 o = s.v[size_t(q[size_t(i)])];
      worst = std::max(worst, std::abs(angleBetween(s.v[size_t(q[size_t((i + 1) % 4)])] - o, s.v[size_t(q[size_t((i + 3) % 4)])] - o) - 90));
    }
    const double fold = angleBetween(triNormal(s, f), triNormal(s, g));
    if (worst < 60 && fold < 45) pairs.push_back({worst + fold * 0.5, f, g, q});
  }
  std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.worst != b.worst ? a.worst < b.worst : a.f < b.f; });
  struct Domain {
    std::vector<int> corner;
    std::vector<int> tris;  // coarse triangles, in s
  };
  std::vector<Domain> domains;
  std::vector<char> used(s.t.size(), 0);
  for (auto& p : pairs) {
    if (used[size_t(p.f)] || used[size_t(p.g)]) continue;
    used[size_t(p.f)] = used[size_t(p.g)] = 1;
    domains.push_back({{p.q.begin(), p.q.end()}, {p.f, p.g}});
  }
  for (int f = 0; f < int(s.t.size()); ++f)
    if (!used[size_t(f)]) domains.push_back({{s.t[size_t(f)].begin(), s.t[size_t(f)].end()}, {f}});

  // ---- every face into four-sided ones from its middle, and every point onto one of them
  std::map<int, int> corner;
  std::map<std::uint64_t, int> mids;
  std::vector<int> netFine;  // network vertex -> fine point where it is one, else -1
  auto cornerOf = [&](int v) {
    auto [it, fresh] = corner.try_emplace(v, int(out.network.v.size()));
    if (fresh) out.network.v.push_back(s.v[size_t(v)]), netFine.push_back(v);
    return it->second;
  };
  auto middle = [&](int a, int b) {
    auto [it, fresh] = mids.try_emplace(edgeKey(a, b), int(out.network.v.size()));
    if (fresh) out.network.v.push_back((s.v[size_t(a)] + s.v[size_t(b)]) * 0.5), netFine.push_back(-1);
    return it->second;
  };
  for (auto& d : domains) {
    const int n = int(d.corner.size());
    // the face laid flat: a square, or a triangle with equal sides
    std::array<Flat, 4> ref = {Flat{0, 0}, Flat{1, 0}, Flat{1, 1}, Flat{0, 1}};
    if (n == 3) ref = {Flat{0, 0}, Flat{1, 0}, Flat{0.5, 0.8660254}, Flat{}};
    Flat centre;
    for (int k = 0; k < n; ++k) centre.x += ref[size_t(k)].x / n, centre.y += ref[size_t(k)].y / n;
    const int mid = int(out.network.v.size());
    Vec3 c;
    for (int v : d.corner) c += s.v[size_t(v)] / double(n);
    out.network.v.push_back(c), netFine.push_back(-1);
    const int first = int(out.network.f.size());
    std::vector<std::array<Flat, 4>> sub;
    for (int k = 0; k < n; ++k) {
      const int a = d.corner[size_t(k)], b = d.corner[size_t((k + 1) % n)], z = d.corner[size_t((k + n - 1) % n)];
      const int i0 = cornerOf(a), i1 = middle(a, b), i3 = middle(z, a);
      out.network.f.push_back({i0, i1, mid, i3});
      const Flat &p0 = ref[size_t(k)], &p1 = ref[size_t((k + 1) % n)], &pz = ref[size_t((k + n - 1) % n)];
      sub.push_back({p0, Flat{(p0.x + p1.x) / 2, (p0.y + p1.y) / 2}, centre, Flat{(p0.x + pz.x) / 2, (p0.y + pz.y) / 2}});
    }
    for (int f : d.tris) {
      const Tri& t = s.t[size_t(f)];
      Flat at[3];
      for (int k = 0; k < 3; ++k)
        for (int i = 0; i < n; ++i)
          if (d.corner[size_t(i)] == t[size_t(k)]) at[k] = ref[size_t(i)];
      for (auto& h : thin.held[size_t(from[size_t(f)])]) {
        const Flat x{h.b0 * at[0].x + h.b1 * at[1].x + h.b2 * at[2].x, h.b0 * at[0].y + h.b1 * at[1].y + h.b2 * at[2].y};
        // the part that holds the point: the one of its nearest corner
        int k = 0;
        if (n == 4) {
          k = x.y < 0.5 ? (x.x < 0.5 ? 0 : 1) : (x.x < 0.5 ? 3 : 2);
        } else {
          const double w2 = x.y / 0.8660254, w1 = x.x - 0.5 * w2, w0 = 1 - w1 - w2;
          k = w0 >= w1 && w0 >= w2 ? 0 : w1 >= w2 ? 1 : 2;
        }
        const auto uv = within(x, sub[size_t(k)]);
        out.data.push_back({first + k, uv[0], uv[1], h.point});
      }
    }
  }
  // ---- the points of the network between the corners: where the mesh is at that place
  std::vector<double> weight(out.network.v.size(), 0);
  std::vector<Vec3> sum(out.network.v.size());
  for (auto& d : out.data) {
    const auto& f = out.network.f[size_t(d.face)];
    const int k = d.v < 0.5 ? (d.u < 0.5 ? 0 : 1) : (d.u < 0.5 ? 3 : 2);
    const double du = d.u - (k == 1 || k == 2 ? 1 : 0), dv = d.v - (k >= 2 ? 1 : 0);
    const double w = 1 / std::pow(du * du + dv * dv + 1e-3, 2);
    sum[size_t(f[k])] += out.points[size_t(d.point)] * w, weight[size_t(f[k])] += w;
  }
  const meshtree::Tree tree(fine);
  for (std::size_t v = 0; v < out.network.v.size(); ++v) {
    if (netFine[v] >= 0 || weight[v] <= 0) continue;
    Vec3 q = sum[v] / weight[v];
    tree.nearest(q, 1e300, q);
    out.network.v[v] = q;
  }
  return out;
}

Mesh layout(const Mesh& m, const LayoutOptions& how, const Progress& progress) { return makeLayout(m, how, progress).network; }

}  // namespace ak::reverse
