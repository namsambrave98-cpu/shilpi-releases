// Laying four-sided patches over a mesh.
//
//  1. The folds and open borders are found and joined into lines between corners.
//  2. A copy of the mesh is made of even triangles, a few to a patch; the lines are kept.
//  3. Every point gets a cross (which way patch sides should run) and a place in a square
//     lattice of patch size. Each is made to agree with its neighbours, from a coarse view of the
//     form to the full one; the folds hold theirs. (After "Instant field-aligned meshes",
//     Jakob, Tarini, Panozzo and Sorkine-Hornung 2015; this is our own code.)
//  4. Points that belong to one place of the lattice are folded into one, but only by steps that
//     cannot change what is connected to what, so thin parts and holes always come through.
//  5. The triangles left are paired into four-sided faces, and each face is cut into four-sided
//     patches from its middle.
#include "reverse_quads.hpp"

#include <queue>
#include <functional>
#include <map>
#include <set>
#include <unordered_set>
#include <random>

namespace ak::reverse {

using std::size_t;

Skin::Skin(const Soup& in) : s(in) {
  n.resize(s.t.size());
  inParallel(s.t.size(), [&](size_t from, size_t to) {
    for (size_t f = from; f < to; ++f) n[f] = triNormal(s, int(f));
  });
  tree = std::make_unique<meshtree::Tree>(s);
  BBox b;
  for (auto& p : s.v) b.add(p);
  size = b.diagonal();
  for (size_t f = 0; f < s.t.size(); ++f) area += triArea(s, int(f));
  vn = roundNormals(s);
}

std::array<float, 3> shares(const std::vector<Vec3>& p, const Tri& t, const Vec3& at) {
  const Vec3 a = p[size_t(t[0])], u = p[size_t(t[1])] - a, v = p[size_t(t[2])] - a, x = at - a;
  const double uu = u.dot(u), uv = u.dot(v), vv = v.dot(v), h = uu * vv - uv * uv;
  double b1 = h > 0 ? (vv * x.dot(u) - uv * x.dot(v)) / h : 0, b2 = h > 0 ? (uu * x.dot(v) - uv * x.dot(u)) / h : 0;
  b1 = std::clamp(b1, 0.0, 1.0), b2 = std::clamp(b2, 0.0, 1 - b1);
  return {float(1 - b1 - b2), float(b1), float(b2)};
}

Vec3 raised(const std::vector<Vec3>& p, const std::vector<Vec3>& normal, const Tri& t, const std::array<float, 3>& share, const Vec3& at) {
  const Vec3 up = (p[size_t(t[1])] - p[size_t(t[0])]).cross(p[size_t(t[2])] - p[size_t(t[0])]).normalized();
  Vec3 to = at;
  for (size_t j = 0; j < 3; ++j) {
    const Vec3& n = normal[size_t(t[j])];
    const double round = std::clamp((n.dot(up) - 0.75) * 5, 0.0, 1.0);
    to += n * (0.5 * round * double(share[j]) * n.dot(p[size_t(t[j])] - at));
  }
  return to;
}

Vec3 Skin::raised(int tri, const Vec3& q) const {
  if (tri < 0) return q;
  const Tri& t = s.t[size_t(tri)];
  return reverse::raised(s.v, vn, t, shares(s.v, t, q), q);
}

Vec3 Skin::nearest(const Vec3& p, const Vec3& like, int* face) const {
  int todo[128];
  int depth = 0;
  todo[depth++] = 0;
  double best = 1e300, any = 1e300;
  Vec3 at = p, anyAt = p;
  int bf = -1, af = -1;
  const bool picky = like.dot(like) > 0;
  while (depth) {
    const auto& x = tree->n[size_t(todo[--depth])];
    const double away = meshtree::Tree::away(x.b, p);
    if (away >= best || (!picky && away >= any)) continue;
    if (picky && any < 1e300 && away > 4 * any + size * 0.01) continue;
    if (x.left < 0) {
      for (int i = x.from; i < x.to; ++i) {
        const int f = tree->item[size_t(i)];
        const Tri& t = s.t[size_t(f)];
        const Vec3 q = meshtree::nearestOn(p, s.v[size_t(t[0])], s.v[size_t(t[1])], s.v[size_t(t[2])]);
        const double d = (q - p).length();
        if (d < any) any = d, anyAt = q, af = f;
        if (d < best && (!picky || n[size_t(f)].dot(like) > 0.2)) best = d, at = q, bf = f;
      }
    } else {
      const bool l = meshtree::Tree::away(tree->n[size_t(x.left)].b, p) < meshtree::Tree::away(tree->n[size_t(x.right)].b, p);
      todo[depth++] = l ? x.right : x.left;
      todo[depth++] = l ? x.left : x.right;
    }
  }
  if (bf < 0 || best > 4 * any + size * 0.01) bf = af, at = anyAt;
  if (face) *face = bf;
  return at;
}

// ---- 1. folds and borders -------------------------------------------------------------------------

namespace {

// The largest turn of a symmetric 3 x 3 matrix (xx, xy, xz, yy, yz, zz), whichever way it bends.
double strongest(const std::array<double, 6>& m) {
  const double q = (m[0] + m[3] + m[5]) / 3, off = m[1] * m[1] + m[2] * m[2] + m[4] * m[4];
  const double p2 = (m[0] - q) * (m[0] - q) + (m[3] - q) * (m[3] - q) + (m[5] - q) * (m[5] - q) + 2 * off;
  if (p2 < 1e-300) return std::abs(q);
  const double p = std::sqrt(p2 / 6), a = (m[0] - q) / p, b = (m[3] - q) / p, c = (m[5] - q) / p, d = m[1] / p, e = m[2] / p, f = m[4] / p;
  const double r = std::clamp((a * (b * c - f * f) - d * (d * c - f * e) + e * (d * f - b * e)) / 2, -1.0, 1.0), at = std::acos(r) / 3;
  return std::max(std::abs(q + 2 * p * std::cos(at)), std::abs(q + 2 * p * std::cos(at + 2 * kPi / 3)));
}

// Edges that are a little rounded, as sculpted and scanned ones are, have no side between two
// triangles that turns sharply. What tells them is how far the ground turns within a small circle:
// across an edge it is the same for a circle twice as wide, on a round form it is twice as much.
// The band of such points is worn down from its weakest points, never tearing or closing anything,
// until only a line along its crest is left. Where the
// mesh is coarse, and close to the edges already `taken`, there is nothing to look for.
std::vector<std::pair<int, int>> crests(const Soup& s, const Edges& e, double foldAngle, double side, const std::vector<int>& taken) {
  const size_t count = s.v.size();
  std::vector<int> start(count + 1, 0), next, triAt(count + 1, 0), tris;
  std::vector<float> turn;       // of each entry of `next`: how far the ground turns over that side, + outward
  std::vector<float> h(count, 0), ground(count, 0), long_;  // `long_`: how long that side is
  for (auto& [key, use] : e.at) ++start[size_t(key >> 32) + 1], ++start[size_t(key & 0xffffffffu) + 1];
  for (size_t i = 0; i < count; ++i) start[i + 1] += start[i];
  next.resize(size_t(start[count])), turn.resize(next.size()), long_.resize(next.size());
  {
    std::vector<int> fill(start.begin(), start.end() - 1);
    for (auto& [key, use] : e.at) {
      const int a = int(key >> 32), b = int(key & 0xffffffffu);
      double w = 0;
      if (use.size() == 2) {
        const Vec3 n0 = triNormal(s, use[0]), n1 = triNormal(s, use[1]);
        const Tri& t = s.t[size_t(use[1])];
        const Vec3 m = (s.v[size_t(t[0])] + s.v[size_t(t[1])] + s.v[size_t(t[2])]) / 3 - s.v[size_t(a)];
        w = angleBetween(n0, n1) * (n0.dot(m) > 0 ? -1 : 1);
      }
      next[size_t(fill[size_t(a)])] = b, turn[size_t(fill[size_t(a)]++)] = float(w);
      next[size_t(fill[size_t(b)])] = a, turn[size_t(fill[size_t(b)]++)] = float(w);
    }
    for (auto& t : s.t)
      for (int v : t) ++triAt[size_t(v) + 1];
    for (size_t i = 0; i < count; ++i) triAt[i + 1] += triAt[i];
    tris.resize(size_t(triAt[count]));
    fill.assign(triAt.begin(), triAt.end() - 1);
    for (int i = 0; i < int(s.t.size()); ++i)
      for (int v : s.t[size_t(i)]) tris[size_t(fill[size_t(v)]++)] = i, ground[size_t(v)] += float(triArea(s, i) / 3);
    for (size_t v = 0; v < count; ++v) {
      for (int k = start[v]; k < start[v + 1]; ++k) h[v] += long_[size_t(k)] = float((s.v[size_t(next[size_t(k)])] - s.v[v]).length());
      h[v] /= float(std::max(1, start[v + 1] - start[v]));
    }
  }
  std::vector<char> near(count, 0);
  for (int v : taken) near[size_t(v)] = 1;
  for (int ring = 1; ring <= 4; ++ring) {
    std::vector<char> more = near;
    for (size_t v = 0; v < count; ++v)
      if (near[v])
        for (int k = start[v]; k < start[v + 1]; ++k) more[size_t(next[size_t(k)])] = 1;
    near.swap(more);
  }
  std::vector<float> hard(count, 0);
  std::vector<char> band(count, 0);
  inParallel(count, [&](size_t from, size_t to) {
    std::vector<int> seen(count, 0), todo;
    std::vector<float> far;
    int round = 0;
    for (size_t v = from; v < to; ++v) {
      if (near[v] || h[v] <= 0 || 2.5 * h[v] > 0.3 * side) continue;
      const double r = std::clamp(0.1 * side, 2.5 * double(h[v]), 6 * double(h[v]));
      std::array<double, 6> m[2]{};
      double area[2] = {0, 0};
      // on most of the ground hardly anything turns, and the small circle alone tells as much
      auto turns = [&] {
        double all = 0, wide = 0;
        ++round;
        todo.assign(1, int(v)), seen[v] = round;
        for (size_t i = 0; i < todo.size() && i < 3000; ++i) {
          const int a = todo[i];
          wide += ground[size_t(a)];
          for (int k = start[size_t(a)]; k < start[size_t(a) + 1]; ++k) {
            const int b = next[size_t(k)];
            all += std::abs(double(turn[size_t(k)])) * long_[size_t(k)] / 2;
            if (seen[size_t(b)] == round) continue;
            seen[size_t(b)] = round;
            if ((s.v[size_t(b)] - s.v[v]).length() < r) todo.push_back(b);
          }
        }
        return wide > 0 && all / std::sqrt(wide * 4 / kPi) > 0.6 * foldAngle;
      };
      if (!turns()) continue;
      ++round;
      todo.assign(1, int(v)), far.assign(1, 0.f), seen[v] = round;
      for (size_t i = 0; i < todo.size() && i < 3000; ++i) {
        const int a = todo[i];
        const bool in = far[i] < r;
        area[1] += ground[size_t(a)];
        if (in) area[0] += ground[size_t(a)];
        for (int k = start[size_t(a)]; k < start[size_t(a) + 1]; ++k) {
          const int b = next[size_t(k)];
          const double d = (s.v[size_t(b)] - s.v[v]).length();
          if (seen[size_t(b)] != round) {
            seen[size_t(b)] = round;
            if (d < 2 * r) todo.push_back(b), far.push_back(float(d));
          }
          const Vec3 x = s.v[size_t(b)] - s.v[size_t(a)];
          const double l = x.length();
          if (l <= 0) continue;
          const double w = double(turn[size_t(k)]) / l / 2;  // each side comes twice
          const double c[6] = {x.x * x.x * w, x.x * x.y * w, x.x * x.z * w, x.y * x.y * w, x.y * x.z * w, x.z * x.z * w};
          for (int j = 0; j < 6; ++j) {
            m[1][size_t(j)] += c[j];
            if (in) m[0][size_t(j)] += c[j];
          }
        }
      }
      if (area[0] <= 0 || area[1] <= 0) continue;
      // through the middle of a circle an edge is as long as the circle is wide
      const double t0 = strongest(m[0]) / std::sqrt(area[0] * 4 / kPi), t1 = strongest(m[1]) / std::sqrt(area[1] * 4 / kPi);
      hard[v] = float(t0);
      band[v] = t0 > 0.6 * foldAngle && (t0 > 0.65 * t1 || t0 > 120);  // on the edge of a blade both its sides are in the wider circle
    }
  });
  {  // a weaker stretch counts where it carries on from a strong one
    std::vector<int> todo;
    std::vector<char> keep(count, 0);
    for (size_t v = 0; v < count; ++v)
      if (band[v] && hard[v] > foldAngle) keep[v] = 1, todo.push_back(int(v));
    while (!todo.empty()) {
      const int v = todo.back();
      todo.pop_back();
      for (int k = start[size_t(v)]; k < start[size_t(v) + 1]; ++k)
        if (const int b = next[size_t(k)]; band[size_t(b)] && !keep[size_t(b)]) keep[size_t(b)] = 1, todo.push_back(b);
    }
    band.swap(keep);
  }
  {
    std::set<std::pair<float, int>> order;
    for (size_t v = 0; v < count; ++v)
      if (band[v]) order.insert({hard[v], int(v)});
    while (!order.empty()) {
      const int v = order.begin()->second;
      order.erase(order.begin());
      int round = 0, links = 0;
      for (int k = start[size_t(v)]; k < start[size_t(v) + 1]; ++k) round += band[size_t(next[size_t(k)])];
      for (int k = triAt[size_t(v)]; k < triAt[size_t(v) + 1]; ++k) {
        int in = 0;
        for (int q : s.t[size_t(tris[size_t(k)])]) in += band[size_t(q)];
        links += in == 3;
      }
      if (round < 2 || round - links != 1) continue;  // the end of a line, or something would tear
      band[size_t(v)] = 0;
      for (int k = start[size_t(v)]; k < start[size_t(v) + 1]; ++k)
        if (const int b = next[size_t(k)]; band[size_t(b)]) order.insert({hard[size_t(b)], b});
    }
  }
  std::vector<std::pair<int, int>> out;
  std::unordered_set<std::uint64_t> skip;  // round a triangle that is left, the weakest side goes
  for (auto& t : s.t)
    if (band[size_t(t[0])] && band[size_t(t[1])] && band[size_t(t[2])]) {
      int weak = 0;
      for (int k = 1; k < 3; ++k)
        if (hard[size_t(t[size_t(k)])] + hard[size_t(t[size_t((k + 1) % 3)])] < hard[size_t(t[size_t(weak)])] + hard[size_t(t[size_t((weak + 1) % 3)])]) weak = k;
      skip.insert(edgeKey(t[size_t(weak)], t[size_t((weak + 1) % 3)]));
    }
  for (size_t v = 0; v < count; ++v)
    if (band[v])
      for (int k = start[v]; k < start[v + 1]; ++k)
        if (const int b = next[size_t(k)]; b > int(v) && band[size_t(b)] && !skip.count(edgeKey(int(v), b))) out.push_back({int(v), b});
  return out;
}

}  // namespace

Folds findFolds(const Soup& s, double foldAngle, double shortest) {
  Folds out;
  out.corner.assign(s.v.size(), 0);
  const Edges e(s);
  struct Side {
    int a, b;
    float turn;  // 1000: an open border
    int line = -1;
    bool round = false;
  };
  std::vector<Side> sides;
  for (auto& [key, use] : e.at) {
    const int a = int(key >> 32), b = int(key & 0xffffffffu);
    const double turn = use.size() != 2 ? 1000 : angleBetween(triNormal(s, use[0]), triNormal(s, use[1]));
    if (turn > foldAngle * 0.6) sides.push_back({a, b, float(turn)});
  }
  std::unordered_map<int, std::vector<int>> at;
  auto rebuild = [&] {
    at.clear();
    for (int i = 0; i < int(sides.size()); ++i) at[sides[size_t(i)].a].push_back(i), at[sides[size_t(i)].b].push_back(i);
  };
  rebuild();
  {  // a weaker fold counts where it carries on from a strong one
    std::vector<char> keep(sides.size(), 0);
    std::vector<int> todo;
    for (int i = 0; i < int(sides.size()); ++i)
      if (sides[size_t(i)].turn > foldAngle) keep[size_t(i)] = 1, todo.push_back(i);
    while (!todo.empty()) {
      const int i = todo.back();
      todo.pop_back();
      for (int v : {sides[size_t(i)].a, sides[size_t(i)].b}) {
        const int from = sides[size_t(i)].a == v ? sides[size_t(i)].b : sides[size_t(i)].a;
        int strong = 0, best = -1;
        double straight = 0.7;
        for (int k : at[v]) {
          strong += keep[size_t(k)];
          if (keep[size_t(k)]) continue;
          const int to = sides[size_t(k)].a == v ? sides[size_t(k)].b : sides[size_t(k)].a;
          const double c = (s.v[size_t(v)] - s.v[size_t(from)]).normalized().dot((s.v[size_t(to)] - s.v[size_t(v)]).normalized());
          if (c > straight) straight = c, best = k;
        }
        if (strong == 1 && best >= 0) keep[size_t(best)] = 1, todo.push_back(best);
      }
    }
    std::vector<Side> kept;
    for (size_t i = 0; i < sides.size(); ++i)
      if (keep[i]) kept.push_back(sides[i]);
    sides = std::move(kept);
    rebuild();
  }
  auto len = [&](const Side& x) { return (s.v[size_t(x.a)] - s.v[size_t(x.b)]).length(); };
  // Lines from one meeting point to the next. Short ones that lead nowhere are roughness, not form.
  std::vector<std::vector<int>> chain;
  auto trace = [&] {
    chain.clear();
    for (auto& x : sides) x.line = -1;
    auto walk = [&](int v, int i) {
      std::vector<int> c;
      while (i >= 0 && sides[size_t(i)].line < 0) {
        sides[size_t(i)].line = int(chain.size());
        c.push_back(i);
        v = sides[size_t(i)].a == v ? sides[size_t(i)].b : sides[size_t(i)].a;
        i = -1;
        if (at[v].size() == 2)
          for (int k : at[v])
            if (sides[size_t(k)].line < 0 && (sides[size_t(k)].turn > 999) == (sides[size_t(c.back())].turn > 999) && sides[size_t(k)].round == sides[size_t(c.back())].round) i = k;
      }
      chain.push_back(c);
    };
    for (int i = 0; i < int(sides.size()); ++i)
      for (int v : {sides[size_t(i)].a, sides[size_t(i)].b})
        if (sides[size_t(i)].line < 0 && at[v].size() != 2) walk(v, i);
    for (int i = 0; i < int(sides.size()); ++i)
      if (sides[size_t(i)].line < 0) walk(sides[size_t(i)].a, i);
  };
  // A fold counts when it is still there seen from as far as a patch is wide: the ground on either
  // side of it, taken together, must face different ways, and there must be some ground between it
  // and the next one. So rough or finely chased places are not cut up, and stay detail on a patch.
  auto prove = [&] {
    trace();
    std::unordered_set<std::uint64_t> wall;
    for (auto& x : sides) wall.insert(edgeKey(x.a, x.b));
    std::vector<char> real(chain.size(), 1);
    inParallel(chain.size() + 199, [&](size_t from, size_t to) {
      std::vector<int> todo;
      std::unordered_set<int> seen;
      for (size_t n = from; n < std::min(to, chain.size()); ++n) {
        const auto& c = chain[n];
        if (sides[size_t(c[0])].turn > 999) continue;
        const size_t tests = std::min<size_t>(c.size(), 25);
        int yes = 0, keen = 0;
        // a stretch with an open end is more often a keener part of a rounded edge
        std::unordered_map<int, int> ends;
        for (int i : c) ++ends[sides[size_t(i)].a], ++ends[sides[size_t(i)].b];
        double part = 0.6;
        for (auto& [v, k] : ends)
          if (k == 1 && at.at(v).size() == 1) part = 0.85;
        for (size_t j = 0; j < tests; ++j) {
          const Side& x = sides[size_t(c[(2 * j + 1) * c.size() / (2 * tests)])];
          const Vec3 mid = (s.v[size_t(x.a)] + s.v[size_t(x.b)]) * 0.5;
          const auto two = e.of(x.a, x.b);
          const Vec3 run = (s.v[size_t(x.b)] - s.v[size_t(x.a)]).normalized();
          // over a few triangles at least, or their own unevenness is all there is to see
          const double wide = std::max(0.15 * shortest, 2.5 * len(x));
          bool apart = true, sharp = true;
          for (const bool stop : {false, true}) {  // on over other folds, and only as far as the next one
            Vec3 face[2];
            double ground[2] = {0, 0};
            for (int k = 0; k < 2; ++k) {
              todo.assign(1, two[size_t(k)]), seen.clear(), seen.insert(two[size_t(k)]);
              auto centre = [&](const Tri& t) { return (s.v[size_t(t[0])] + s.v[size_t(t[1])] + s.v[size_t(t[2])]) / 3 - mid; };
              const Vec3 to = centre(s.t[size_t(two[size_t(k)])]);
              const Vec3 away = (to - run * run.dot(to)).normalized();  // from the fold into this side
              for (size_t i = 0; i < todo.size() && i < 4000; ++i) {
                const Tri& t = s.t[size_t(todo[i])];
                const Vec3 m = (s.v[size_t(t[1])] - s.v[size_t(t[0])]).cross(s.v[size_t(t[2])] - s.v[size_t(t[0])]) * 0.5;
                face[k] += m, ground[k] += m.length();
                for (int q = 0; q < 3; ++q) {
                  const int a = t[size_t(q)], b = t[size_t((q + 1) % 3)];
                  if (stop && wall.count(edgeKey(a, b))) continue;
                  for (int g : e.of(a, b)) {
                    const Vec3 z = centre(s.t[size_t(g)]);
                    if (z.length() < wide && (stop || z.dot(away) > 0.35 * z.length()) && seen.insert(g).second) todo.push_back(g);
                  }
                }
              }
            }
            apart = apart && angleBetween(face[0], face[1]) > 0.8 * foldAngle && std::min(ground[0], ground[1]) > 0.01 * shortest * shortest;
            if (!apart) break;
            sharp = x.turn > part * angleBetween(face[0], face[1]);  // the turn is there at once, not little by little
          }
          yes += apart, keen += apart && sharp;
        }
        real[n] = size_t(sides[size_t(c[0])].round ? yes : keen) * 2 >= tests;
      }
    });
    std::vector<Side> kept;
    for (auto& x : sides)
      if (real[size_t(x.line)]) kept.push_back(x);
    sides = std::move(kept);
    rebuild();
  };
  prove();
  {  // and the edges that are a little rounded, away from the sharp ones
    std::vector<int> taken;
    for (auto& x : sides) taken.push_back(x.a), taken.push_back(x.b);
    const auto crest = crests(s, e, foldAngle, shortest / 2, taken);
    for (auto& [a, b] : crest)
      if (e.of(a, b).size() == 2) sides.push_back({a, b, float(foldAngle * 1.5), -1, true});
    rebuild();
    if (!crest.empty()) prove();
  }
  for (int pass = 0; pass < 4; ++pass) {
    trace();
    std::vector<char> drop(sides.size(), 0);
    bool any = false;
    for (auto& c : chain) {
      double l = 0;
      for (int i : c) l += len(sides[size_t(i)]);
      if (const Side& x = sides[size_t(c[0])]; x.turn > 999 || l >= shortest) continue;
      std::unordered_map<int, int> ends;
      for (int i : c) ++ends[sides[size_t(i)].a], ++ends[sides[size_t(i)].b];
      bool loose = false;
      int tips = 0;
      for (auto& [v, k] : ends)
        if (k == 1) ++tips, loose |= at[v].size() == 1;
      if (tips && !loose) continue;  // it joins other lines at both ends
      for (int i : c) drop[size_t(i)] = 1;
      any = true;
    }
    if (!any) break;
    std::vector<Side> kept;
    for (size_t i = 0; i < sides.size(); ++i)
      if (!drop[i]) kept.push_back(sides[i]);
    sides = std::move(kept);
    rebuild();
  }
  // Where a line parts and comes together again within a small way, one of the two goes.
  for (int pass = 0; pass < 20; ++pass) {
    trace();
    std::vector<double> l(chain.size(), 0);
    std::vector<std::array<int, 2>> tip(chain.size(), {-1, -1});
    std::unordered_map<int, std::vector<int>> meet;
    for (size_t k = 0; k < chain.size(); ++k) {
      std::unordered_map<int, int> ends;
      for (int i : chain[k]) l[k] += len(sides[size_t(i)]), ++ends[sides[size_t(i)].a], ++ends[sides[size_t(i)].b];
      int n = 0;
      for (auto& [v, c] : ends)
        if (c == 1 && n < 2) tip[k][size_t(n++)] = v, meet[v].push_back(int(k));
    }
    std::vector<int> order(chain.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return l[size_t(a)] > l[size_t(b)]; });
    int gone = -1;
    for (int k : order) {
      if (l[size_t(k)] > 0.5 * shortest || sides[size_t(chain[size_t(k)][0])].turn > 999) continue;
      if (tip[size_t(k)][0] < 0) {  // a small ring by itself
        gone = k;
        break;
      }
      // from one end to the other without it
      std::unordered_map<int, double> way{{tip[size_t(k)][0], 0}};
      std::set<std::pair<double, int>> todo{{0, tip[size_t(k)][0]}};
      while (!todo.empty()) {
        const auto [d, v] = *todo.begin();
        todo.erase(todo.begin());
        if (v == tip[size_t(k)][1]) break;
        for (int h : meet[v]) {
          if (h == k) continue;
          const int to = tip[size_t(h)][0] == v ? tip[size_t(h)][1] : tip[size_t(h)][0];
          const double w = d + l[size_t(h)];
          if (to < 0 || w > 0.75 * shortest) continue;
          if (auto [it, fresh] = way.try_emplace(to, w); fresh || w < it->second) it->second = w, todo.insert({w, to});
        }
      }
      if (way.count(tip[size_t(k)][1])) {
        gone = k;
        break;
      }
    }
    if (gone < 0) break;
    std::vector<Side> kept;
    for (auto& x : sides)
      if (x.line != gone) kept.push_back(x);
    sides = std::move(kept);
    rebuild();
  }
  for (auto& [v, list] : at) out.corner[size_t(v)] = list.size() != 2 || sides[size_t(list[0])].round != sides[size_t(list[1])].round;
  // A sharp turn along a line is a corner too. It is judged over a little way, so that the small
  // steps of a line that runs across the triangles do not count.
  for (int v0 = 0; v0 < 1; ++v0)
    for (auto& [v, list] : at) {
      if (list.size() != 2) continue;
      Vec3 way[2];
      const double reach = shortest * 0.25;
      for (int k = 0; k < 2; ++k) {
        int i = list[size_t(k)], q = v;
        double gone = 0;
        for (int step = 0; step < 100000; ++step) {
          q = sides[size_t(i)].a == q ? sides[size_t(i)].b : sides[size_t(i)].a;
          gone += len(sides[size_t(i)]);
          if (gone >= reach || q == v || at[q].size() != 2) break;
          i = at[q][0] == i ? at[q][1] : at[q][0];
        }
        way[k] = s.v[size_t(q)] - s.v[size_t(v)];
      }
      const double here = angleBetween(way[0], way[1] * -1);
      if (here > 42) out.corner[size_t(v)] = 2;
    }
  {  // of several such points side by side only the sharpest is the corner
    std::vector<std::pair<double, int>> turn;
    for (auto& [v, list] : at)
      if (out.corner[size_t(v)] == 2) {
        const Side &p = sides[size_t(list[0])], &q = sides[size_t(list[1])];
        const int a = p.a == v ? p.b : p.a, b = q.a == v ? q.b : q.a;
        turn.push_back({-angleBetween(s.v[size_t(v)] - s.v[size_t(a)], s.v[size_t(b)] - s.v[size_t(v)]), v});
      }
    std::sort(turn.begin(), turn.end());
    for (auto& [w, v] : turn) {
      if (out.corner[size_t(v)] != 2) continue;
      out.corner[size_t(v)] = 1;
      for (int k = 0; k < 2; ++k) {
        int i = at[v][size_t(k)], q = v;
        double gone = 0;
        while (true) {
          q = sides[size_t(i)].a == q ? sides[size_t(i)].b : sides[size_t(i)].a;
          gone += len(sides[size_t(i)]);
          if (gone > shortest * 0.3 || q == v || at[q].size() != 2) break;
          if (out.corner[size_t(q)] == 2) out.corner[size_t(q)] = 0;
          i = at[q][0] == i ? at[q][1] : at[q][0];
        }
      }
    }
  }
  trace();
  // lines end at the corners found last
  std::vector<int> number(chain.size(), -1);
  for (auto& c : chain) {
    // order the points along the chain
    int v = sides[size_t(c[0])].a;
    if (c.size() > 1) {
      const Side &p = sides[size_t(c[0])], &q = sides[size_t(c[1])];
      v = (p.a == q.a || p.a == q.b) ? p.b : p.a;
    }
    std::vector<int> run{v};
    for (int i : c) v = sides[size_t(i)].a == v ? sides[size_t(i)].b : sides[size_t(i)].a, run.push_back(v);
    const bool ring = run.front() == run.back();
    size_t first = 0;
    if (ring)
      for (size_t k = 0; k + 1 < run.size(); ++k)
        if (out.corner[size_t(run[k])]) {
          first = k;
          break;
        }
    int line = -1;
    for (size_t k = 0; k < c.size(); ++k) {
      const size_t i = (first + k) % c.size();
      if (line < 0 || out.corner[size_t(run[i])]) line = out.lines(), out.border.push_back(sides[size_t(c[i])].turn > 999), out.round.push_back(sides[size_t(c[i])].round), out.length.push_back(0);
      out.piece.push_back({run[i], run[i + 1], line});
      out.length[size_t(line)] += len(sides[size_t(c[i])]);
    }
  }
  return out;
}

Folds Folds::sharp() const {
  Folds out = *this;
  out.piece.clear();
  std::fill(out.corner.begin(), out.corner.end(), 0);
  for (auto& p : piece)
    if (!round[size_t(p.line)]) {
      out.piece.push_back(p);
      for (int v : {p.a, p.b}) out.corner[size_t(v)] = corner[size_t(v)];
    }
  return out;
}

namespace {

// A corner of two patches only is straight in both of them, and no surface has a direction across there.
// Where the two could not become one, five take their place: one in the middle and one along each side.
void open(Quads& q) {
  std::vector<std::vector<int>> at(q.v.size());
  for (int f = 0; f < int(q.f.size()); ++f)
    for (int v : q.f[size_t(f)]) at[size_t(v)].push_back(f);
  std::vector<char> onFold(q.corner.begin(), q.corner.end());
  for (auto& [key, line] : q.fold) onFold[size_t(key >> 32)] = onFold[size_t(key & 0xffffffffu)] = 1;
  std::vector<std::pair<int, std::array<int, 4>>> pairs;  // the point, and the corners round it in order
  std::vector<int> of(q.f.size(), -1);
  for (size_t v = 0; v < at.size(); ++v) {
    if (onFold[v] || at[v].size() != 2 || of[size_t(at[v][0])] >= 0 || of[size_t(at[v][1])] >= 0) continue;
    const auto &f = q.f[size_t(at[v][0])], &g = q.f[size_t(at[v][1])];
    const size_t i = size_t(std::find(f.begin(), f.end(), int(v)) - f.begin()), j = size_t(std::find(g.begin(), g.end(), int(v)) - g.begin());
    const std::array<int, 4> ring{f[(i + 1) % 4], f[(i + 2) % 4], f[(i + 3) % 4], g[(j + 2) % 4]};
    if (ring[1] == ring[3] || g[(j + 1) % 4] != ring[2] || g[(j + 3) % 4] != ring[0]) continue;
    of[size_t(at[v][0])] = of[size_t(at[v][1])] = int(pairs.size());
    pairs.push_back({int(v), ring});
  }
  if (pairs.empty()) return;
  // where the points lie in the square that the two make up, and from there in the five
  std::vector<int> more(pairs.size());
  for (size_t i = 0; i < pairs.size(); ++i) more[i] = int(q.f.size() + 3 * i);
  for (auto& s : q.spot) {
    if (s.face < 0 || of[size_t(s.face)] < 0) continue;
    const size_t i = size_t(of[size_t(s.face)]);
    const auto& [v, ring] = pairs[i];
    const double w[4] = {(1.0 - s.u) * (1 - s.v), s.u * (1.0 - s.v), double(s.u) * s.v, (1.0 - s.u) * s.v};
    double x = 0, y = 0;
    for (size_t k = 0; k < 4; ++k) {
      const int c = q.f[size_t(s.face)][k];
      const int z = int(std::find(ring.begin(), ring.end(), c) - ring.begin());
      x += w[k] * (c == v ? 0.5 : z == 1 || z == 2), y += w[k] * (c == v ? 0.5 : z >= 2);
    }
    const double d = std::max(std::abs(x - 0.5), std::abs(y - 0.5));
    const std::array<int, 5> five{at[size_t(v)][0], at[size_t(v)][1], more[i], more[i] + 1, more[i] + 2};
    if (d <= 0.25) {
      s = {five[0], float(2 * x - 0.5), float(2 * y - 0.5)};
      continue;
    }
    const size_t side = 0.5 - y == d ? 0 : x - 0.5 == d ? 1 : y - 0.5 == d ? 2 : 3;
    for (size_t k = 0; k < side; ++k) std::tie(x, y) = std::pair{y, 1 - x};
    s = {five[1 + side], float(std::clamp((x - 0.5 + d) / (2 * d), 0.0, 1.0)), float(std::clamp((0.5 - d) * 4, 0.0, 1.0))};
  }
  for (auto& [v, ring] : pairs) {
    const Vec3 middle = q.v[size_t(v)];
    std::array<int, 4> in{v, 0, 0, 0};
    for (size_t k = 0; k < 4; ++k) {
      const Vec3 where = (middle + q.v[size_t(ring[k])]) * 0.5;
      if (k == 0) q.v[size_t(v)] = where;
      else in[k] = int(q.v.size()), q.v.push_back(where), q.corner.push_back(0);
    }
    q.f[size_t(at[size_t(v)][0])] = in;
    for (size_t k = 0; k < 4; ++k) {
      const std::array<int, 4> side{ring[k], ring[(k + 1) % 4], in[(k + 1) % 4], in[k]};
      if (k == 0) q.f[size_t(at[size_t(v)][1])] = side;
      else q.f.push_back(side);
    }
  }
}

}  // namespace

void Quads::release(const Folds& folds) {
  auto round = [&](int l) { return l >= 0 && l < folds.lines() && folds.round[size_t(l)]; };
  for (auto it = fold.begin(); it != fold.end();) it = round(it->second) ? fold.erase(it) : std::next(it);
  for (auto* of : {&line, &fine.line})
    for (int& l : *of)
      if (round(l)) l = -1;
  std::vector<char> on(v.size(), 0);
  for (auto& [key, l] : fold) on[size_t(key >> 32)] = on[size_t(key & 0xffffffffu)] = 1;
  for (size_t i = 0; i < corner.size(); ++i) corner[i] = corner[i] && on[i];
  open(*this);
}

FoldLines::FoldLines(const Soup& s, const Folds& f) {
  thin.v = s.v;
  for (auto& p : f.piece) thin.t.push_back({p.a, p.b, p.b}), line.push_back(p.line);
  tree = std::make_unique<meshtree::Tree>(thin);
}
double FoldLines::nearest(const Vec3& p, int which, Vec3& at) const {
  if (thin.t.empty()) return 1e300;
  int todo[128];
  int depth = 0;
  todo[depth++] = 0;
  double best = 1e300;
  while (depth) {
    const auto& x = tree->n[size_t(todo[--depth])];
    if (meshtree::Tree::away(x.b, p) >= best) continue;
    if (x.left < 0) {
      for (int i = x.from; i < x.to; ++i) {
        const int k = tree->item[size_t(i)];
        if (which >= 0 && line[size_t(k)] != which) continue;
        const Vec3 &a = thin.v[size_t(thin.t[size_t(k)][0])], &b = thin.v[size_t(thin.t[size_t(k)][1])];
        const Vec3 ab = b - a;
        const double l = ab.dot(ab), t = l > 0 ? std::clamp((p - a).dot(ab) / l, 0.0, 1.0) : 0;
        const Vec3 q = a + ab * t;
        if (const double d = (q - p).length(); d < best) best = d, at = q;
      }
    } else {
      const bool l = meshtree::Tree::away(tree->n[size_t(x.left)].b, p) < meshtree::Tree::away(tree->n[size_t(x.right)].b, p);
      todo[depth++] = l ? x.right : x.left;
      todo[depth++] = l ? x.left : x.right;
    }
  }
  return best;
}

namespace {

// ---- a triangle mesh that can be changed ------------------------------------------------------------

// The mesh itself, as it was before anything was folded: its points are what the triangles hold.
struct Based {
  std::vector<Vec3> p, normal;
  std::vector<Tri> t;
  std::vector<int> line;                           // of each point: the fold it is on, or -1
};

struct Work {
  std::shared_ptr<const Based> base;
  std::vector<Vec3> p;
  std::vector<Tri> t;                              // t[0] < 0: gone
  std::vector<std::vector<int>> at;                // triangles round each point
  std::vector<char> corner;
  std::vector<std::vector<std::pair<int, int>>> along;  // folds at each point: other end, line
  std::vector<int> into;                           // of a point folded away: the one it went into
  std::vector<float> h;                            // of each point: the patch side wanted there
  struct Held {
    int point;
    float b[3];                                    // where in the triangle, by its corners
  };
  std::vector<std::vector<Held>> held;             // points that keep their place while triangles come and go

  std::vector<char> round_;                        // of each line of Folds
  mutable std::vector<int> mark;  // for mayFold, which one thread asks at a time
  mutable int stamp = 0;
  Work(const Soup& s, const Folds& f) : p(s.v), t(s.t), at(s.v.size()), corner(f.corner), along(s.v.size()), into(s.v.size(), -1), h(s.v.size(), 1), round_(f.round), mark(s.v.size(), 0) {
    for (int k = 0; k < int(t.size()); ++k)
      for (int v : t[size_t(k)]) at[size_t(v)].push_back(k);
    for (auto& x : f.piece) along[size_t(x.a)].push_back({x.b, x.line}), along[size_t(x.b)].push_back({x.a, x.line});
  }
  bool gone(int v) const { return at[size_t(v)].empty(); }
  bool onFold(int v) const { return !along[size_t(v)].empty(); }
  int foldAt(int a, int b) const {
    for (auto& [o, l] : along[size_t(a)])
      if (o == b) return l;
    return -1;
  }
  bool has(int k, int v) const { return t[size_t(k)][0] == v || t[size_t(k)][1] == v || t[size_t(k)][2] == v; }
  int third(int k, int a, int b) const {
    for (int v : t[size_t(k)])
      if (v != a && v != b) return v;
    return -1;
  }
  void both(int a, int b, int out[2], int& n) const {
    n = 0;
    for (int k : at[size_t(a)])
      if (has(k, b)) {
        if (n < 2) out[n] = k;
        ++n;
      }
  }
  template <class F>
  void round(int v, F f) const {
    // no scratch space of its own in the mesh: this is asked for by several threads at once
    std::array<int, 24> few;
    std::vector<int> more;
    size_t n = 0;
    for (int k : at[size_t(v)])
      for (int q : t[size_t(k)]) {
        if (q == v || std::find(few.begin(), few.begin() + std::ptrdiff_t(std::min(n, few.size())), q) != few.begin() + std::ptrdiff_t(std::min(n, few.size()))) continue;
        if (n >= few.size() && std::find(more.begin(), more.end(), q) != more.end()) continue;
        n < few.size() ? void(few[n] = q) : more.push_back(q);
        ++n;
        f(q);
      }
  }
  Vec3 raw(int k) const {
    const Tri& f = t[size_t(k)];
    return (p[size_t(f[1])] - p[size_t(f[0])]).cross(p[size_t(f[2])] - p[size_t(f[0])]);
  }
  Vec3 normalAt(int v) const {
    Vec3 n;
    for (int k : at[size_t(v)]) n += raw(k);
    return n.normalized();
  }
  void drop(int k) {
    for (int v : t[size_t(k)]) std::erase(at[size_t(v)], k);
    t[size_t(k)] = {-1, -1, -1};
  }
  // Where rounded lines meet or turn, and nothing else: such a corner may go into one close by.
  bool loose(int v) const {
    if (!corner[size_t(v)] || !onFold(v)) return false;
    for (auto& [o, l] : along[size_t(v)])
      if (!round_[size_t(l)]) return false;
    return true;
  }
  // May v be folded into w without changing what is connected to what?
  bool mayFold(int v, int w) const {
    const bool two = corner[size_t(v)];
    if (two && !(loose(v) && loose(w) && foldAt(v, w) >= 0)) return false;
    int k[2], n;
    both(v, w, k, n);
    if (n < 1 || n > 2) return false;
    if (two) {
    } else if (onFold(v)) {
      if (foldAt(v, w) < 0 || along[size_t(v)].size() != 2) return false;
      const auto& l = along[size_t(v)];
      const int x = l[0].first == w ? l[1].first : l[0].first;
      if (x == w || foldAt(w, x) >= 0) return false;
      // the ring of a hole keeps at least three sides
    } else if (n != 2) {
      return false;
    }
    int common = 0;
    ++stamp;
    round(w, [&](int q) { mark[size_t(q)] = stamp; });
    const int ofW = stamp;
    for (int f : at[size_t(v)])
      for (int q : t[size_t(f)])
        if (q != v && q != w && mark[size_t(q)] == ofW) mark[size_t(q)] = ofW - (1 << 30), ++common;
    if (common != n) return false;
    for (int i = 0; i < n; ++i)
      if (const int o = third(k[i], v, w); at[size_t(o)].size() <= (onFold(o) ? 1u : 3u)) return false;
    if (at[size_t(v)].size() + at[size_t(w)].size() <= size_t(2 * n) + 2 && !onFold(v)) return false;
    return true;
  }
  // Every point holds its place on the triangles from now on.
  void follow() {
    held.assign(t.size(), {});
    for (int v = 0; v < int(p.size()); ++v) {
      if (gone(v)) continue;
      const int k = at[size_t(v)][0];
      Held h{v, {0, 0, 0}};
      for (int i = 0; i < 3; ++i) h.b[i] = t[size_t(k)][size_t(i)] == v;
      held[size_t(k)].push_back(h);
    }
  }
  struct Flat {
    double x = 0, y = 0;
  };
  static double cross(const Flat& a, const Flat& b, const Flat& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
  // Puts a point that lies flat at `x` into the one of some flat triangles that holds it.
  void put(int point, const Flat& x, const std::vector<std::pair<int, std::array<Flat, 3>>>& to) {
    double best = -1e300;
    int k = -1;
    double b[3] = {1, 0, 0};
    for (auto& [f, c] : to) {
      const double whole = cross(c[0], c[1], c[2]);
      if (std::abs(whole) < 1e-300) continue;
      const double b0 = cross(x, c[1], c[2]) / whole, b1 = cross(c[0], x, c[2]) / whole, b2 = 1 - b0 - b1;
      if (const double least = std::min({b0, b1, b2}); least > best) best = least, k = f, b[0] = b0, b[1] = b1, b[2] = b2;
    }
    if (k < 0) k = to[0].first;
    double sum = 0;
    for (double& q : b) q = std::max(q, 0.0), sum += q;
    held[size_t(k)].push_back({point, {float(b[0] / sum), float(b[1] / sum), float(b[2] / sum)}});
  }
  // Before v goes into w: the triangles round v are laid flat, and what they hold is carried to
  // the triangles that take their place. This never turns anything over, so the places on the
  // patches stay one for one however far it goes.
  // With `ask`, only says whether that can be done without pulling things out of shape.
  bool carry(int v, int w, bool ask = false) {
    // the neighbours in order, starting at w
    std::unordered_map<int, std::pair<int, int>> next;
    std::unordered_map<int, int> into_;
    for (int k : at[size_t(v)]) {
      const Tri& u = t[size_t(k)];
      const int i = u[0] == v ? 0 : u[1] == v ? 1 : 2;
      next[u[size_t((i + 1) % 3)]] = {u[size_t((i + 2) % 3)], k}, into_[u[size_t((i + 2) % 3)]] = u[size_t((i + 1) % 3)];
    }
    int first = w;
    const bool open = next.size() == into_.size() ? !next.count(w) || !into_.count(w) : true;
    if (open) {
      for (size_t i = 0; i < next.size() && into_.count(first); ++i) first = into_[first];
    }
    std::vector<int> ring{first}, tri;
    for (int x = first; next.count(x) && tri.size() < next.size();) {
      tri.push_back(next[x].second);
      x = next[x].first;
      ring.push_back(x);
    }
    const size_t m = tri.size();
    // angles at v; beside a fold each side of it takes half the turn, so the fold stays a line
    std::vector<double> angle(m);
    int other = -1;
    if (onFold(v))
      for (auto& q : along[size_t(v)])
        if (q.first != w) other = q.first;
    std::vector<int> part(m, 0);
    int now = 0;
    for (size_t i = 0; i < m; ++i) {
      if (i && (ring[i] == w || ring[i] == other)) ++now;
      part[i] = now;
      angle[i] = std::max(angleBetween(p[size_t(ring[i])] - p[size_t(v)], p[size_t(ring[i + 1])] - p[size_t(v)]) * kPi / 180, 0.05);
    }
    const double turn = other >= 0 || open ? kPi : 2 * kPi;
    std::vector<double> sum(size_t(now) + 1, 0);
    for (size_t i = 0; i < m; ++i) sum[size_t(part[i])] += angle[i];
    std::vector<Flat> flat(m + 1);
    for (int way = 0; way < 2; ++way) {
      double phi = 0;
      for (size_t i = 0; i <= m; ++i) {
        const double r = way ? 1 : (p[size_t(ring[i])] - p[size_t(v)]).length();
        flat[i] = {r * std::cos(phi), r * std::sin(phi)};
        if (i < m) phi += std::min(angle[i] * turn / sum[size_t(part[i])], 0.95 * kPi);
      }
      Flat at_w;
      for (size_t i = 0; i <= m; ++i)
        if (ring[i] == w) at_w = flat[i];
      bool fine = true;
      for (size_t i = 0; i < m && fine; ++i)
        if (ring[i] != w && ring[i + 1] != w) fine = cross(at_w, flat[i], flat[i + 1]) > 1e-3 * (std::abs(cross({}, flat[i], flat[i + 1])) + 1e-300);
      if (ask) return fine;
      if (fine || way) {
        std::vector<std::pair<int, std::array<Flat, 3>>> to;
        for (size_t i = 0; i < m; ++i)
          if (ring[i] != w && ring[i + 1] != w) {
            // the triangle keeps its number and the order of its corners, with w where v was
            const Tri& u = t[size_t(tri[i])];
            std::array<Flat, 3> c;
            for (int j = 0; j < 3; ++j) c[size_t(j)] = u[size_t(j)] == v ? at_w : u[size_t(j)] == ring[i] ? flat[i] : flat[i + 1];
            to.push_back({tri[i], c});
          }
        if (to.empty()) return true;
        std::vector<std::pair<int, Flat>> moving;
        for (size_t i = 0; i < m; ++i) {
          const Tri& u = t[size_t(tri[i])];
          for (auto& h : held[size_t(tri[i])]) {
            Flat x;
            for (int j = 0; j < 3; ++j) {
              const Flat c = u[size_t(j)] == v ? Flat{} : u[size_t(j)] == ring[i] ? flat[i] : flat[i + 1];
              x.x += h.b[j] * c.x, x.y += h.b[j] * c.y;
            }
            moving.push_back({h.point, x});
          }
          held[size_t(tri[i])].clear();
        }
        for (auto& [point, x] : moving) put(point, x, to);
        return true;
      }
    }
    return true;
  }
  void fold(int v, int w) {
    if (!held.empty()) carry(v, w);
    int k[2], n;
    both(v, w, k, n);
    for (int i = 0; i < std::min(n, 2); ++i) drop(k[i]);
    for (int f : at[size_t(v)]) {
      for (int& q : t[size_t(f)])
        if (q == v) q = w;
      at[size_t(w)].push_back(f);
    }
    at[size_t(v)].clear();
    if (corner[size_t(v)]) {
      std::erase_if(along[size_t(w)], [&](auto& q) { return q.first == v; });
      for (auto& [x, line] : along[size_t(v)]) {
        if (x == w) continue;
        std::erase_if(along[size_t(x)], [&](auto& q) { return q.first == v; });
        if (foldAt(w, x) >= 0) continue;
        along[size_t(w)].push_back({x, line}), along[size_t(x)].push_back({w, line});
      }
      along[size_t(v)].clear();
    } else if (onFold(v)) {
      const auto l = along[size_t(v)];
      const auto [x, line] = l[0].first == w ? l[1] : l[0];
      for (auto& q : along[size_t(w)])
        if (q.first == v) q = {x, line};
      for (auto& q : along[size_t(x)])
        if (q.first == v) q.first = w;
      along[size_t(v)].clear();
    }
    into[size_t(v)] = w;
  }
  int kept(int v) const {
    while (into[size_t(v)] >= 0) v = into[size_t(v)];
    return v;
  }
  // The two triangles on side a-b get the other diagonal.
  bool mayTurn(int a, int b, int& c, int& d, int& f, int& g) const {
    int k[2], n;
    both(a, b, k, n);
    if (n != 2 || foldAt(a, b) >= 0) return false;
    f = k[0], g = k[1];
    bool forward = false;
    const Tri& u = t[size_t(f)];
    for (int i = 0; i < 3; ++i) forward |= u[size_t(i)] == a && u[size_t((i + 1) % 3)] == b;
    if (!forward) std::swap(f, g);
    c = third(f, a, b), d = third(g, a, b);
    if (c == d) return false;
    for (int q : at[size_t(c)])
      if (has(q, d)) return false;
    return at[size_t(a)].size() > (onFold(a) ? 1u : 3u) && at[size_t(b)].size() > (onFold(b) ? 1u : 3u);
  }
  void turn(int a, int b, int c, int d, int f, int g) {
    std::vector<std::pair<int, Flat>> moving;
    std::array<Flat, 4> flat{Flat{0, 0}, Flat{1, 1}, Flat{0, 1}, Flat{1, 0}};  // a, b, c, d
    auto placeOf = [&](int v) { return v == a ? flat[0] : v == b ? flat[1] : v == c ? flat[2] : flat[3]; };
    if (!held.empty()) {
      // laid flat about the side they share, or as a square where that would not do
      const double l = (p[size_t(b)] - p[size_t(a)]).length();
      auto hinge = [&](int v, double s) {
        const Vec3 r = p[size_t(v)] - p[size_t(a)], dir = (p[size_t(b)] - p[size_t(a)]) / l;
        const double x = r.dot(dir);
        return Flat{x, s * (r - dir * x).length()};
      };
      if (l > 0) {
        const std::array<Flat, 4> h{Flat{0, 0}, Flat{l, 0}, hinge(c, 1), hinge(d, -1)};
        const double all = std::abs(cross(h[0], h[1], h[2])) + std::abs(cross(h[0], h[1], h[3]));
        if (cross(h[2], h[0], h[3]) > 0.02 * all && cross(h[3], h[1], h[2]) > 0.02 * all) flat = h;
      }
      for (int k : {f, g}) {
        for (auto& h : held[size_t(k)]) {
          Flat x;
          for (int j = 0; j < 3; ++j) x.x += h.b[j] * placeOf(t[size_t(k)][size_t(j)]).x, x.y += h.b[j] * placeOf(t[size_t(k)][size_t(j)]).y;
          moving.push_back({h.point, x});
        }
        held[size_t(k)].clear();
      }
    }
    std::erase(at[size_t(b)], f), std::erase(at[size_t(a)], g);
    t[size_t(f)] = {c, a, d}, t[size_t(g)] = {d, b, c};
    at[size_t(d)].push_back(f), at[size_t(c)].push_back(g);
    if (!moving.empty()) {
      const std::vector<std::pair<int, std::array<Flat, 3>>> to{{f, {flat[2], flat[0], flat[3]}}, {g, {flat[3], flat[1], flat[2]}}};
      for (auto& [point, x] : moving) put(point, x, to);
    }
  }
  int split(int a, int b, const Vec3& where) {
    int k[2], n;
    both(a, b, k, n);
    const int m = int(p.size()), line = foldAt(a, b);
    const double la = (where - p[size_t(a)]).length(), lb = (where - p[size_t(b)]).length(), cut = la + lb > 0 ? la / (la + lb) : 0.5;  // from a
    p.push_back(where), at.push_back({}), corner.push_back(0), along.push_back({}), into.push_back(-1), mark.push_back(0), h.push_back((h[size_t(a)] + h[size_t(b)]) / 2);
    for (int i = 0; i < std::min(n, 2); ++i) {
      const int f = k[i], g = int(t.size());
      Tri half = t[size_t(f)];
      for (int& q : t[size_t(f)])
        if (q == b) q = m;
      for (int& q : half)
        if (q == a) q = m;
      t.push_back(half);
      if (!held.empty()) {
        held.push_back({});
        std::vector<Held> stay;
        for (Held& x : held[size_t(f)]) {
          int ia = 0, ib = 0;
          for (int j = 0; j < 3; ++j) ia = half[size_t(j)] == m ? j : ia, ib = t[size_t(f)][size_t(j)] == m ? j : ib;
          // ia: where a was, ib: where b was
          const double wa = x.b[ia], wb = x.b[ib], sum = wa + wb;
          if (wb <= cut * sum) {  // on a's side
            x.b[ib] = float(cut > 0 ? wb / cut : 0), x.b[ia] = float(std::max(0.0, sum - double(x.b[ib])));
            stay.push_back(x);
          } else {
            x.b[ia] = float(cut < 1 ? wa / (1 - cut) : 0), x.b[ib] = float(std::max(0.0, sum - double(x.b[ia])));
            held[size_t(g)].push_back(x);
          }
        }
        held[size_t(f)].swap(stay);
      }
      std::erase(at[size_t(b)], f);
      for (int q : half) at[size_t(q)].push_back(g);
      at[size_t(m)].push_back(f);
    }
    if (line >= 0) {
      for (auto& q : along[size_t(a)])
        if (q.first == b) q.first = m;
      for (auto& q : along[size_t(b)])
        if (q.first == a) q.first = m;
      along[size_t(m)] = {{a, line}, {b, line}};
    }
    return m;
  }
  // Only what is left, numbered afresh; `now` tells where each old point went.
  void pack(std::vector<int>* now = nullptr) {
    std::vector<int> to(p.size(), -1);
    Work w;
    w.round_ = round_, w.base = base;
    for (size_t v = 0; v < p.size(); ++v)
      if (!at[v].empty()) to[v] = int(w.p.size()), w.p.push_back(p[v]), w.corner.push_back(corner[v]), w.h.push_back(h[v]);
    for (auto& f : t)
      if (f[0] >= 0) {
        w.t.push_back({to[size_t(f[0])], to[size_t(f[1])], to[size_t(f[2])]});
        if (!held.empty()) w.held.push_back(std::move(held[size_t(&f - t.data())]));
      }
    w.at.resize(w.p.size()), w.along.resize(w.p.size()), w.into.assign(w.p.size(), -1), w.mark.assign(w.p.size(), 0);
    for (int k = 0; k < int(w.t.size()); ++k)
      for (int v : w.t[size_t(k)]) w.at[size_t(v)].push_back(k);
    for (size_t v = 0; v < p.size(); ++v)
      if (to[v] >= 0)
        for (auto& [o, l] : along[v]) w.along[size_t(to[v])].push_back({to[size_t(o)], l});
    if (now) {
      now->resize(p.size());
      for (size_t v = 0; v < p.size(); ++v) (*now)[v] = to[size_t(kept(int(v)))];
    }
    *this = std::move(w);
  }

 private:
  Work() = default;
};

// ---- 2. even triangles ------------------------------------------------------------------------------

// Which fold each point is on, or -1.
std::vector<int> linesOf(const Work& w) {
  std::vector<int> line(w.p.size(), -1);
  for (size_t v = 0; v < w.p.size(); ++v)
    if (w.onFold(int(v))) line[v] = w.along[v][0].second;
  return line;
}

// From here on the triangles of `w`, which are still those of the mesh, carry the points of `cut` along: the
// same mesh with its long sides cut.
void carryAll(Work& w, const Work& cut, const Skin& on) {
  auto base = std::make_shared<Based>(Based{cut.p, std::vector<Vec3>(cut.p.size()), cut.t, linesOf(cut)});
  inParallel(cut.p.size(), [&](size_t from, size_t to) {
    for (size_t v = from; v < to; ++v) base->normal[v] = cut.normalAt(int(v));
  });
  w.base = base;
  w.follow();
  const size_t had = w.p.size();
  std::vector<std::pair<int, std::array<float, 3>>> in(cut.p.size() - had, {-1, {1, 0, 0}});
  inParallel(in.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      int k = -1;
      const Vec3 q = on.nearest(cut.p[had + i], base->normal[had + i], &k);
      if (k < 0) continue;
      in[i] = {k, shares(w.p, w.t[size_t(k)], q)};
      if (base->line[had + i] < 0) base->p[had + i] = on.raised(k, q);
    }
  });
  for (size_t i = 0; i < in.size(); ++i)
    if (in[i].first >= 0) w.held[size_t(in[i].first)].push_back({int(had + i), {in[i].second[0], in[i].second[1], in[i].second[2]}});
}

// Where they have come to by now; the triangles carry nothing any more.
Quads::Fine carried(Work& w) {
  const std::vector<Vec3>& normal = w.base->normal;
  Quads::Fine f{w.base->p, w.base->t, w.base->line, std::vector<int>(w.base->p.size(), 0), std::vector<std::array<float, 3>>(w.base->p.size(), {1, 0, 0})};
  for (int k = 0; k < int(w.held.size()); ++k)
    for (auto& h : w.held[size_t(k)]) f.in[size_t(h.point)] = k, f.at[size_t(h.point)] = {h.b[0], h.b[1], h.b[2]};
  // where long thin triangles went, points can have come to lie far from where they are: those start afresh
  Soup now;
  now.v = w.p, now.t = w.t;
  const Skin even(now);
  inParallel(f.p.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      auto lies = [&](const Tri& t, const std::array<float, 3>& b) { return w.p[size_t(t[0])] * double(b[0]) + w.p[size_t(t[1])] * double(b[1]) + w.p[size_t(t[2])] * double(b[2]); };
      const Tri& t = w.t[size_t(f.in[i])];
      const double side = std::max((w.p[size_t(t[1])] - w.p[size_t(t[0])]).length(), (w.p[size_t(t[2])] - w.p[size_t(t[0])]).length()), off = (lies(t, f.at[i]) - f.p[i]).length();
      if (off < side) continue;
      int k = -1;
      const Vec3 q = even.nearest(f.p[i], normal[i], &k);
      if (k >= 0 && (q - f.p[i]).length() < 0.5 * off) f.in[i] = k, f.at[i] = shares(w.p, w.t[size_t(k)], q);
    }
  });
  w.held.clear(), w.base.reset();
  return f;
}

// Sides longer than `part` of the patch side wanted there are cut in two; the form stays as it is.
void cutLong(Work& w, double part) {
  for (int k = 0; k < int(w.t.size()); ++k) {
    const Tri f = w.t[size_t(k)];
    double most = 1;
    int s = -1;
    for (int i = 0; i < 3; ++i) {
      const size_t a = size_t(f[size_t(i)]), b = size_t(f[size_t((i + 1) % 3)]);
      if (const double l = (w.p[a] - w.p[b]).length() / (part * std::min(w.h[a], w.h[b])); l > most) most = l, s = i;
    }
    if (s < 0) continue;
    const int a = f[size_t(s)], b = f[size_t((s + 1) % 3)];
    w.split(a, b, (w.p[size_t(a)] + w.p[size_t(b)]) * 0.5);
    --k;
  }
  w.pack();
}

// The patch side wanted at each point, from another mesh of the same form that knows it.
void sized(Work& w, const Skin& map, const std::vector<float>& sizes) {
  inParallel(w.p.size(), [&](size_t from, size_t to) {
    for (size_t v = from; v < to; ++v) {
      if (w.at[v].empty()) continue;
      int k = -1;
      const Vec3 q = map.nearest(w.p[v], w.normalAt(int(v)), &k);
      if (k < 0) continue;
      double all = 0, sum = 0;
      for (int i : map.s.t[size_t(k)]) {
        const double x = 1 / ((map.s.v[size_t(i)] - q).length() + 1e-9 * map.size);
        all += x, sum += x * sizes[size_t(i)];
      }
      w.h[v] = float(sum / all);
    }
  });
}

// Triangles whose sides are `part` of the patch side wanted where they are.
// `sizes`: a mesh with the side wanted at each of its points. The points slide while the triangles are
// evened out, and must not carry their own sizes along with them.
void even(Work& w, const Skin& on, const FoldLines& lines, double part, int passes, const Progress& progress, const Skin* map = nullptr, const std::vector<float>* sizes = nullptr) {
  auto want = [&](int a, int b) { return part * 0.5 * double(w.h[size_t(a)] + w.h[size_t(b)]); };
  const double lo = 0.75, hi = 1.38;
  auto okay = [&](int v, int to, const Vec3& where) {
    for (int k : w.at[size_t(v)]) {
      if (w.has(k, to)) continue;
      const Tri& f = w.t[size_t(k)];
      Vec3 q[3];
      for (int i = 0; i < 3; ++i) q[i] = f[size_t(i)] == v ? where : w.p[size_t(f[size_t(i)])];
      const Vec3 now = (q[1] - q[0]).cross(q[2] - q[0]), was = w.raw(k);
      const double a = now.length(), b = was.length();
      if (b < 1e-9 * want(v, v) * want(v, v)) continue;
      if (now.dot(was) < 0.35 * a * b) return false;
    }
    return true;
  };
  for (int pass = 0; pass < passes; ++pass) {
    if (progress) progress("evening out the triangles, pass " + std::to_string(pass + 1) + " of " + std::to_string(passes));
    // short sides go
    // On a mesh much finer than what is wanted each point takes in one other a sweep: were a few to take
    // in all there is round them at once, what they carry along would be moved over and over.
    double small = 0, count = 0;
    if (pass == 0)
      for (size_t k = 0; k < w.t.size(); ++k)
        if (const Tri& f = w.t[k]; f[0] >= 0) small += w.raw(int(k)).length() / 2 / (0.433 * want(f[0], f[0]) * want(f[0], f[0])), ++count;
    const bool dense = small < 0.1 * count;
    std::vector<int> took(dense ? w.p.size() : 0, -1);
    for (int sweep = 0; sweep < (dense ? 24 : pass == 0 ? 12 : 2); ++sweep) {
      int done = 0;
      for (int v = 0; v < int(w.p.size()); ++v) {
        if (w.gone(v) || (w.corner[size_t(v)] && !w.loose(v)) || (dense && took[size_t(v)] == sweep)) continue;
        std::pair<double, int> near[24];
        int n = 0;
        w.round(v, [&](int q) {
          const double l = (w.p[size_t(q)] - w.p[size_t(v)]).length() / want(v, q);
          if (l < lo && n < 24 && (!w.onFold(v) || w.foldAt(v, q) >= 0)) near[n++] = {l, q};
        });
        std::sort(near, near + n);
        for (int i = 0; i < n; ++i) {
          const int q = near[i].second;
          if ((dense && took[size_t(q)] == sweep) || !w.mayFold(v, q)) continue;
          const bool stay = w.corner[size_t(q)] || (w.onFold(q) && !w.onFold(v));
          const Vec3 where = stay ? w.p[size_t(q)] : (w.p[size_t(q)] + w.p[size_t(v)]) * 0.5;
          if (!okay(v, q, where) || (!stay && !okay(q, v, where))) continue;
          // not so that long sides come of it
          bool far = false;
          w.round(v, [&](int x) { far |= (w.p[size_t(x)] - where).length() > hi * want(x, q); });
          if (far) continue;
          w.fold(v, q);
          w.p[size_t(q)] = where;
          if (dense) took[size_t(q)] = sweep;
          ++done;
          break;
        }
      }
      work::check();
      if (done * 200 < int(w.p.size())) break;
    }
    // long sides are cut
    for (int k = 0; k < int(w.t.size()); ++k) {
      if (w.t[size_t(k)][0] < 0) continue;
      const Tri f = w.t[size_t(k)];
      double most = hi;
      int s = -1;
      for (int i = 0; i < 3; ++i)
        if (const double l = (w.p[size_t(f[size_t(i)])] - w.p[size_t(f[size_t((i + 1) % 3)])]).length() / want(f[size_t(i)], f[size_t((i + 1) % 3)]); l > most) most = l, s = i;
      if (s < 0) continue;
      const int a = f[size_t(s)], b = f[size_t((s + 1) % 3)];
      w.split(a, b, (w.p[size_t(a)] + w.p[size_t(b)]) * 0.5);
      --k;
    }
    // six triangles round a point
    for (int k = 0; k < int(w.t.size()); ++k)
      for (int i = 0; i < 3; ++i) {
        if (w.t[size_t(k)][0] < 0) break;
        const int a = w.t[size_t(k)][size_t(i)], b = w.t[size_t(k)][size_t((i + 1) % 3)];
        int c, d, f, g;
        if (a > b || !w.mayTurn(a, b, c, d, f, g)) continue;
        auto off = [&](int v, int more) {
          const int want = w.onFold(v) ? (w.along[size_t(v)].size() == 2 ? int(w.at[size_t(v)].size() > 4 ? 6 : 3) : int(w.at[size_t(v)].size())) : 6;
          return std::abs(int(w.at[size_t(v)].size()) + more - want);
        };
        if (off(a, -1) + off(b, -1) + off(c, 1) + off(d, 1) >= off(a, 0) + off(b, 0) + off(c, 0) + off(d, 0)) continue;
        const Vec3 &A = w.p[size_t(a)], &B = w.p[size_t(b)], &C = w.p[size_t(c)], &D = w.p[size_t(d)];
        const Vec3 n = (w.raw(f) + w.raw(g)).normalized();
        const Vec3 m1 = (A - C).cross(D - C), m2 = (B - D).cross(C - D);
        const double least = 0.1 * want(a, b) * want(a, b);
        if (m1.dot(n) < least || m2.dot(n) < least || m1.dot(n) < 0.7 * m1.length() || m2.dot(n) < 0.7 * m2.length()) continue;
        w.turn(a, b, c, d, f, g);
      }
    // points slide along the form
    std::vector<Vec3> next = w.p;
    inParallel(w.p.size(), [&](size_t from, size_t to) {
      for (size_t v = from; v < to; ++v) {
        if (w.at[v].empty() || w.corner[v]) continue;
        const Vec3 here = w.p[v];
        if (!w.along[v].empty()) {
          const auto& l = w.along[v];
          lines.nearest((w.p[size_t(l[0].first)] + w.p[size_t(l[1].first)]) * 0.35 + here * 0.3, l[0].second, next[v]);
          continue;
        }
        Vec3 sum;
        double all = 0;
        for (int k : w.at[v]) {
          const Tri& f = w.t[size_t(k)];
          const double size = w.h[size_t(f[0])] + w.h[size_t(f[1])] + w.h[size_t(f[2])];
          const double area = w.raw(k).length() / (size * size);
          sum += (w.p[size_t(f[0])] + w.p[size_t(f[1])] + w.p[size_t(f[2])]) * (area / 3), all += area;
        }
        if (all <= 0) continue;
        const Vec3 n = w.normalAt(int(v));
        const Vec3 q = sum / all;
        const Vec3 to = on.nearest(q - n * n.dot(q - here), n);
        // never over to another part of the form, and never so that a triangle turns over
        if ((to - here).length() > 0.7 * want(int(v), int(v)) || !okay(int(v), -1, to)) continue;
        next[v] = to;
      }
    });
    w.p.swap(next);
    if (map) sized(w, *map, *sizes);
  }
  w.pack();
}

// ---- 3. crosses and lattice ---------------------------------------------------------------------------

Vec3 sideways(const Vec3& n) {
  const Vec3 a = std::abs(n.x) < 0.6 ? Vec3{1, 0, 0} : std::abs(n.y) < 0.6 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
  return a.cross(n).normalized();
}
// The arms of two crosses that lie closest.
inline std::pair<Vec3, Vec3> alike(const Vec3& q0, const Vec3& n0, const Vec3& q1, const Vec3& n1) {
  const Vec3 a[2] = {q0, n0.cross(q0)}, b[2] = {q1, n1.cross(q1)};
  double best = -1;
  int i0 = 0, i1 = 0;
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 2; ++j)
      if (const double d = std::abs(a[i].dot(b[j])); d > best) best = d, i0 = i, i1 = j;
  return {a[i0], a[i0].dot(b[i1]) >= 0 ? b[i1] : -b[i1]};
}
inline Vec3 rounded(const Vec3& o, const Vec3& q, const Vec3& n, const Vec3& p, double s) {
  const Vec3 t = n.cross(q), d = p - o;
  return o + q * (std::round(q.dot(d) / s) * s) + t * (std::round(t.dot(d) / s) * s);
}
inline Vec3 middleOf(const Vec3& p0, const Vec3& n0, const Vec3& p1, const Vec3& n1) {
  const double a = n0.dot(p0), b = n0.dot(p1), c = n1.dot(p0), d = n1.dot(p1), k = n0.dot(n1), den = 1 / (1 - k * k + 1e-4);
  const double l0 = 2 * (b - a - k * (c - d)) * den, l1 = 2 * (c - d - k * (b - a)) * den;
  return (p0 + p1) * 0.5 - (n0 * l0 + n1 * l1) * 0.25;
}
struct Cell {
  Vec3 o;
  int i, j;
};
inline Cell floored(const Vec3& o, const Vec3& q, const Vec3& n, const Vec3& p, double s) {
  const Vec3 t = n.cross(q), d = p - o;
  const int i = int(std::floor(q.dot(d) / s)), j = int(std::floor(t.dot(d) / s));
  return {o + q * (i * s) + t * (j * s), i, j};
}
// The places of two lattices that lie closest, near the middle between two points.
inline void closest(const Vec3& p0, const Vec3& n0, const Vec3& q0, const Vec3& o0, const Vec3& p1, const Vec3& n1, const Vec3& q1, const Vec3& o1, double s,
                    Vec3& a, Vec3& b, int* step = nullptr) {
  const Vec3 t0 = n0.cross(q0), t1 = n1.cross(q1), mid = middleOf(p0, n0, p1, n1);
  const Cell c0 = floored(o0, q0, n0, mid, s), c1 = floored(o1, q1, n1, mid, s);
  double best = 1e300;
  int b0 = 0, b1 = 0;
  for (int i = 0; i < 4; ++i) {
    const Vec3 x = c0.o + q0 * ((i & 1) * s) + t0 * ((i >> 1) * s);
    for (int j = 0; j < 4; ++j) {
      const Vec3 y = c1.o + q1 * ((j & 1) * s) + t1 * ((j >> 1) * s);
      if (const double d = (x - y).dot(x - y); d < best) best = d, b0 = i, b1 = j, a = x, b = y;
    }
  }
  if (step) step[0] = (c0.i + (b0 & 1)) - (c1.i + (b1 & 1)), step[1] = (c0.j + (b0 >> 1)) - (c1.j + (b1 >> 1));
}

struct Level {
  std::vector<Vec3> p, n, q, o, hold;  // hold: the way a fold runs (zero: free)
  std::vector<Vec3> lean;              // the way the form runs where it bends one way only, as long as that counts
  std::vector<char> pinned;            // a corner: the lattice has a place right there
  std::vector<double> area, s;         // s: the lattice's step
  std::vector<int> from, near;         // neighbours, one list after another
  std::vector<float> weight;
  std::vector<int> up;                 // the point of the next coarser level
};

// Which way the form runs at a point, where it bends round one line much more than along it: along the rim
// of a cup, a crease or an arm. As long as that is plain, up to 1; folds have their own say.
Vec3 leaning(const Work& w, int v, const Vec3& n) {
  const Vec3 x = sideways(n), y = n.cross(x);
  double xx = 0, xy = 0, yy = 0, wide = 0;
  int count = 0;
  for (int k : w.at[size_t(v)])
    for (int i = 0; i < 3; ++i) {
      const int a = w.t[size_t(k)][size_t(i)], b = w.t[size_t(k)][size_t((i + 1) % 3)];
      if (w.foldAt(a, b) >= 0) return {};
      int two[2], c;
      w.both(a, b, two, c);
      if (c != 2) return {};
      const bool own = a == v || b == v;  // these come twice
      const Vec3 e = w.p[size_t(b)] - w.p[size_t(a)];
      const double l = e.length();
      if (l <= 0) continue;
      const Vec3 third = w.p[size_t(w.third(two[1], a, b))] - w.p[size_t(a)];
      const double t = angleBetween(w.raw(two[0]), w.raw(two[1])) * (w.raw(two[0]).dot(third) > 0 ? -1 : 1) * (own ? 0.5 : 0.7);
      const double ex = e.dot(x), ey = e.dot(y);
      xx += t * ex * ex / l, xy += t * ex * ey / l, yy += t * ey * ey / l;
      wide += l, ++count;
    }
  if (!count) return {};
  wide /= count;
  const double mid = (xx + yy) / 2, d = std::sqrt((xx - yy) * (xx - yy) / 4 + xy * xy);
  const double most = std::max(std::abs(mid + d), std::abs(mid - d)), least = std::min(std::abs(mid + d), std::abs(mid - d));
  const double turn = most / (2 * wide);  // degrees, over about two sides of a triangle
  const double plain = std::clamp((turn - 15) / 45, 0.0, 1.0) * std::clamp(1 - 2 * least / std::max(most, 1e-30), 0.0, 1.0);
  if (plain <= 0) return {};
  // the way of the larger one
  const double value = std::abs(mid + d) >= std::abs(mid - d) ? mid + d : mid - d;
  Vec3 way = std::abs(xy) > 1e-12 ? x * (value - yy) + y * xy : (std::abs(xx) >= std::abs(yy) ? x : y);
  return way.normalized() * plain;
}

struct Field {
  std::vector<Level> l;

  explicit Field(const Work& w) {
    Level a;
    const size_t n = w.p.size();
    a.p = w.p, a.n.resize(n), a.hold.resize(n), a.pinned.assign(n, 0), a.area.assign(n, 0), a.s.assign(w.h.begin(), w.h.end());
    a.from.push_back(0);
    for (size_t v = 0; v < n; ++v) {
      a.n[v] = w.normalAt(int(v));
      for (int k : w.at[v]) a.area[v] += w.raw(k).length() / 6;
      if (w.corner[v]) a.pinned[v] = 1;
      else if (!w.along[v].empty()) a.hold[v] = (w.p[size_t(w.along[v][1].first)] - w.p[size_t(w.along[v][0].first)]).normalized();
      if (a.hold[v].dot(a.hold[v]) > 0) a.hold[v] = (a.hold[v] - a.n[v] * a.n[v].dot(a.hold[v])).normalized();
      a.lean.push_back(leaning(w, int(v), a.n[v]));
      w.round(int(v), [&](int q) { a.near.push_back(q), a.weight.push_back(1); });
      a.from.push_back(int(a.near.size()));
    }
    l.push_back(std::move(a));
    while (l.back().p.size() > 24 && l.size() < 24) {
      Level& c = l.back();
      Level d;
      const size_t m = c.p.size();
      c.up.assign(m, -1);
      struct Pair {
        double score;
        int a, b;
      };
      std::vector<Pair> order;
      for (size_t v = 0; v < m; ++v)
        for (int k = c.from[v]; k < c.from[v + 1]; ++k)
          if (const int q = c.near[size_t(k)]; size_t(q) > v) {
            const double r = c.area[v] > c.area[size_t(q)] ? c.area[v] / std::max(c.area[size_t(q)], 1e-30) : c.area[size_t(q)] / std::max(c.area[v], 1e-30);
            order.push_back({c.n[v].dot(c.n[size_t(q)]) / r, int(v), q});
          }
      std::sort(order.begin(), order.end(), [](const Pair& x, const Pair& y) { return x.score != y.score ? x.score > y.score : x.a != y.a ? x.a < y.a : x.b < y.b; });
      auto put = [&](int v, int q) {
        const int at = int(d.p.size());
        const size_t i = size_t(v), j = size_t(q < 0 ? v : q);
        const double ai = c.area[i], aj = q < 0 ? 0 : c.area[j], sum = std::max(ai + aj, 1e-30);
        c.up[i] = c.up[j] = at;
        Vec3 nn = (c.n[i] * ai + c.n[j] * aj).normalized();
        if (nn.dot(nn) == 0) nn = c.n[i];
        d.p.push_back((c.p[i] * ai + c.p[j] * aj) / sum), d.n.push_back(nn), d.area.push_back(ai + aj), d.s.push_back((c.s[i] * ai + c.s[j] * aj) / sum);
        Vec3 h;
        const bool hi = c.hold[i].dot(c.hold[i]) > 0, hj = q >= 0 && c.hold[j].dot(c.hold[j]) > 0;
        if (hi && hj) {
          const auto [x, y] = alike(c.hold[i], c.n[i], c.hold[j], c.n[j]);
          h = x * ai + y * aj;
        } else {
          h = hi ? c.hold[i] : hj ? c.hold[j] : Vec3{};
        }
        h = h - nn * nn.dot(h);
        d.hold.push_back(h.length() > 1e-6 ? h.normalized() : Vec3{});
        {
          const double li = c.lean[i].length(), lj = q >= 0 ? c.lean[j].length() : 0;
          Vec3 m = c.lean[i] * ai;
          if (li > 0 && lj > 0) {
            const auto [x, y] = alike(c.lean[i] / li, c.n[i], c.lean[j] / lj, c.n[j]);
            m = x * (li * ai) + y * (lj * aj);
          } else if (lj > 0) {
            m = c.lean[j] * aj;
          }
          d.lean.push_back((m - nn * nn.dot(m)) / sum);
        }
        const char pin = c.pinned[i] ? c.pinned[i] : q >= 0 ? c.pinned[j] : char(0);
        if (pin) d.p.back() = c.pinned[i] ? c.p[i] : c.p[j];
        else if (hi != hj) d.p.back() = hi ? c.p[i] : c.p[j];
        d.pinned.push_back(pin);
      };
      for (auto& x : order)
        if (c.up[size_t(x.a)] < 0 && c.up[size_t(x.b)] < 0) put(x.a, x.b);
      for (size_t v = 0; v < m; ++v)
        if (c.up[v] < 0) put(int(v), -1);
      if (d.p.size() > m * 9 / 10) break;
      std::vector<std::vector<int>> of(d.p.size());
      for (size_t v = 0; v < m; ++v) of[size_t(c.up[v])].push_back(int(v));
      d.from.push_back(0);
      std::vector<std::pair<int, float>> g;
      for (size_t v = 0; v < d.p.size(); ++v) {
        g.clear();
        for (int x : of[v])
          for (int k = c.from[size_t(x)]; k < c.from[size_t(x) + 1]; ++k)
            if (const int q = c.up[size_t(c.near[size_t(k)])]; q != int(v)) g.push_back({q, c.weight[size_t(k)]});
        std::sort(g.begin(), g.end());
        for (size_t i = 0; i < g.size(); ++i) {
          if (i && g[i].first == g[i - 1].first) d.weight.back() += g[i].second;
          else d.near.push_back(g[i].first), d.weight.push_back(g[i].second);
        }
        d.from.push_back(int(d.near.size()));
      }
      l.push_back(std::move(d));
    }
  }

  void crosses() {
    std::mt19937 dice(7);
    std::uniform_real_distribution<double> any(0, 2 * kPi);
    for (int k = int(l.size()) - 1; k >= 0; --k) {
      Level& a = l[size_t(k)];
      const size_t n = a.p.size();
      a.q.resize(n);
      for (size_t v = 0; v < n; ++v) {
        if (k + 1 < int(l.size())) {
          a.q[v] = l[size_t(k) + 1].q[size_t(a.up[v])];
        } else {
          const Vec3 x = sideways(a.n[v]);
          const double t = any(dice);
          a.q[v] = x * std::cos(t) + a.n[v].cross(x) * std::sin(t);
        }
        a.q[v] = (a.q[v] - a.n[v] * a.n[v].dot(a.q[v])).normalized();
        if (a.q[v].dot(a.q[v]) == 0) a.q[v] = sideways(a.n[v]);
        if (a.hold[v].dot(a.hold[v]) > 0) a.q[v] = a.hold[v];
      }
      for (int it = 0; it < 12; ++it)
        for (size_t v = 0; v < n; ++v) {
          if (a.hold[v].dot(a.hold[v]) > 0) continue;
          Vec3 sum = a.q[v];
          double all = 0;
          for (int i = a.from[v]; i < a.from[v + 1]; ++i) {
            const size_t j = size_t(a.near[size_t(i)]);
            const double w = a.weight[size_t(i)];
            if (a.pinned[j]) continue;  // a corner has no way of its own
            const auto [x, y] = alike(sum, a.n[v], a.q[j], a.n[j]);
            sum = x * all + y * w;
            sum = sum - a.n[v] * a.n[v].dot(sum);
            all += w;
            if (const double len = sum.length(); len > 1e-12) sum = sum / len;
          }
          if (const double strong = a.lean[v].length(); strong > 1e-6 && all > 0) {
            const auto [x, y] = alike(sum, a.n[v], a.lean[v] / strong, a.n[v]);
            sum = (x + y * strong).normalized();
          }
          if (all > 0) a.q[v] = sum;
        }
    }
  }

  // The lattice point's own frame seen from a neighbour across a fold: along the fold the same,
  // square to it in the neighbour's plane.
  void lattice() {
    for (int k = int(l.size()) - 1; k >= 0; --k) {
      Level& a = l[size_t(k)];
      const size_t n = a.p.size();
      a.o.resize(n);
      for (size_t v = 0; v < n; ++v) {
        Vec3 o = k + 1 < int(l.size()) ? l[size_t(k) + 1].o[size_t(a.up[v])] : a.p[v];
        o = o - a.n[v] * a.n[v].dot(o - a.p[v]);
        if (a.pinned[v]) o = a.p[v];
        a.o[v] = o;
        hold(a, v);
        if (!a.pinned[v]) a.o[v] = rounded(a.o[v], a.q[v], a.n[v], a.p[v], a.s[v]);
      }
      for (int it = 0; it < 12; ++it)
        for (size_t v = 0; v < n; ++v) {
          if (a.pinned[v]) continue;
          Vec3 sum = a.o[v];
          double all = 0;
          for (int i = a.from[v]; i < a.from[v + 1]; ++i) {
            const size_t j = size_t(a.near[size_t(i)]);
            const double w = a.weight[size_t(i)] * (a.pinned[j] ? 4 : a.hold[j].dot(a.hold[j]) > 0 ? 2 : 1);
            Vec3 x, y;
            closest(a.p[v], a.n[v], a.q[v], sum, a.p[j], a.n[j], a.q[j], a.o[j], (a.s[v] + a.s[j]) / 2, x, y);
            sum = (x * all + y * w) / (all + w);
            sum = sum - a.n[v] * a.n[v].dot(sum - a.p[v]);
            all += w;
          }
          a.o[v] = sum;
          hold(a, v);
          a.o[v] = rounded(a.o[v], a.q[v], a.n[v], a.p[v], a.s[v]);
        }
    }
  }
  static void hold(Level& a, size_t v) {
    if (a.hold[v].dot(a.hold[v]) == 0 || a.pinned[v]) return;
    const Vec3 d = a.p[v] - a.o[v];
    a.o[v] += d - a.hold[v] * a.hold[v].dot(d);
  }
};

double cornerOff(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {  // worst corner, degrees off square
  const Vec3 q[4] = {a, b, c, d};
  double worst = 0;
  for (int i = 0; i < 4; ++i) worst = std::max(worst, std::abs(angleBetween(q[(i + 1) % 4] - q[i], q[(i + 3) % 4] - q[i]) - 90));
  return worst;
}

}  // namespace

namespace {

// How sharply the form bends round each point of an even mesh, folds left out: 1 / radius.
std::vector<double> bends(const Work& w) {
  const size_t n = w.p.size();
  std::vector<double> bend(n, 0);
  for (size_t v = 0; v < n; ++v) {
    double most = 0;
    for (int k : w.at[v])
      for (int i = 0; i < 3; ++i) {
        const int a = w.t[size_t(k)][size_t(i)], b = w.t[size_t(k)][size_t((i + 1) % 3)];
        int two[2], c;
        if (a > b || w.foldAt(a, b) >= 0) continue;
        w.both(a, b, two, c);
        if (c != 2) continue;
        const double far = (w.p[size_t(w.third(two[0], a, b))] - w.p[size_t(w.third(two[1], a, b))]).length() * 0.6;
        if (far > 0) most = std::max(most, angleBetween(w.raw(two[0]), w.raw(two[1])) * kPi / 180 / far);
      }
    bend[v] = most;
  }
  for (int pass = 0; pass < 2; ++pass) {
    std::vector<double> next = bend;
    for (size_t v = 0; v < n; ++v) {
      double sum = bend[v] * 2;
      int c = 2;
      w.round(int(v), [&](int q) { sum += bend[size_t(q)], ++c; });
      next[v] = sum / c;
    }
    bend.swap(next);
  }
  return bend;
}

// The patch side wanted at every point, twice over (each face is cut in four at the end): shorter
// where the form bends, longer where it is flat, changing slowly, and such that about `patches` come of it.
void sizes(Work& w, double patches, double follow, const std::vector<std::vector<std::pair<Vec3, double>>>& tight) {
  const size_t n = w.p.size();
  std::vector<double> area(n, 0), bend;
  std::vector<Vec3> normal(n);
  double all = 0;
  for (size_t v = 0; v < n; ++v) {
    normal[v] = w.normalAt(int(v));
    for (int k : w.at[v]) area[v] += w.raw(k).length() / 6;
    all += area[v];
  }
  const double even = std::sqrt(all / patches) * 2;
  bend = bends(w);
  // h = scale * (bend)^-follow within bounds; the scale by halving
  std::vector<double> form(n);
  for (size_t v = 0; v < n; ++v) form[v] = std::pow(std::max(bend[v] * even, 1e-3), -follow);
  const double least = even / (1 + 3 * follow), most = even * (1 + 1.5 * follow);
  auto count = [&](double scale) {
    double c = 0;
    for (size_t v = 0; v < n; ++v) {
      const double h = std::clamp(scale * form[v] * even, least, most);
      c += 4 * area[v] / (h * h);
    }
    return c;
  };
  double lo = 1e-4, hi = 1e4;
  for (int i = 0; i < 60; ++i) {
    const double mid = std::sqrt(lo * hi);
    (count(mid) > patches ? lo : hi) = mid;
  }
  std::vector<double> h(n);
  for (size_t v = 0; v < n; ++v) h[v] = std::clamp(lo * form[v] * even, least, most);
  auto gentle = [&] {  // no faster change than this along the form
    using Item = std::pair<double, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> todo;
    for (size_t v = 0; v < n; ++v) todo.push({h[v], int(v)});
    while (!todo.empty()) {
      const auto [d, v] = todo.top();
      todo.pop();
      if (d > h[size_t(v)]) continue;
      w.round(v, [&](int q) {
        const double far = d + 0.35 * (w.p[size_t(q)] - w.p[size_t(v)]).length();
        if (far < h[size_t(q)] * 0.999) h[size_t(q)] = far, todo.push({far, q});
      });
    }
  };
  gentle();
  double now = 0;
  for (size_t v = 0; v < n; ++v) now += 4 * area[v] / (h[v] * h[v]);
  const double again = std::sqrt(now / patches);
  for (size_t v = 0; v < n; ++v) h[v] *= again;
  // Round a finger or the tip of a claw there must be room for a few patches, whatever the number
  // asked for. There the ground within two patch sides is less than it would be on the flat,
  // because it closes on itself.
  std::vector<char> rim(n, 0);
  for (size_t v = 0; v < n; ++v)
    for (int k : w.at[v])
      for (int i = 0; i < 3; ++i) {
        int two[2], c;
        const int a = w.t[size_t(k)][size_t(i)], b = w.t[size_t(k)][size_t((i + 1) % 3)];
        w.both(a, b, two, c);
        if (c != 2) rim[size_t(a)] = rim[size_t(b)] = 1;
      }
  std::vector<double> share(n, 1);
  inParallel(n, [&](size_t from, size_t to) {
    std::unordered_map<int, double> far;
    using Item = std::pair<double, int>;
    for (size_t v = from; v < to; ++v) {
      far.clear();
      std::priority_queue<Item, std::vector<Item>, std::greater<Item>> todo;
      todo.push({0, int(v)}), far[int(v)] = 0;
      double ground = 0;
      bool open = false;
      while (!todo.empty() && !open) {
        const auto [d, q] = todo.top();
        todo.pop();
        if (d > far[q]) continue;
        open = rim[size_t(q)], ground += area[size_t(q)];
        w.round(q, [&, d = d, q = q](int x) {
          const double z = d + (w.p[size_t(x)] - w.p[size_t(q)]).length();
          if (z > h[v]) return;
          auto [it, fresh] = far.try_emplace(x, z);
          if (!fresh && it->second <= z) return;
          it->second = z, todo.push({z, x});
        });
      }
      if (!open) share[v] = ground / (kPi * h[v] * h[v]);
    }
  });
  for (size_t v = 0; v < n; ++v)
    if (share[v] < 0.7) h[v] = std::max(h[v] * share[v] / 0.7, even / 8);
  // And no patch may take in so much of a turn that it no longer lies over a plane, or it could only
  // fold: round a thick rim or an arm they are as small as that asks for. Folds do not count,
  // as patches end on them.
  std::vector<double> fits(h);
  inParallel(n, [&](size_t from, size_t to) {
    std::unordered_map<int, double> far;
    using Item = std::pair<double, int>;
    std::vector<std::pair<double, int>> list;
    for (size_t v = from; v < to; ++v) {
      if (w.onFold(int(v))) continue;
      far.clear(), list.clear();
      std::priority_queue<Item, std::vector<Item>, std::greater<Item>> todo;
      const double reach = 0.6;
      todo.push({0, int(v)}), far[int(v)] = 0;
      while (!todo.empty()) {
        const auto [d, q] = todo.top();
        todo.pop();
        if (d > far[q]) continue;
        if (w.onFold(q)) continue;
        list.push_back({d, q});
        w.round(q, [&, d = d, q = q](int x) {
          const double z = d + (w.p[size_t(x)] - w.p[size_t(q)]).length();
          if (z > reach * h[v]) return;
          auto [it, fresh] = far.try_emplace(x, z);
          if (!fresh && it->second <= z) return;
          it->second = z, todo.push({z, x});
        });
      }
      double size = h[v];
      for (; size > even / 8; size *= 0.85) {
        Vec3 mean;
        double all = 0, over = 0;
        for (auto& [d, q] : list) {
          if (d > reach * size) break;
          mean += normal[size_t(q)] * area[size_t(q)], all += area[size_t(q)];
        }
        for (auto& [d, q] : list) {
          if (d > reach * size) break;
          if (normal[size_t(q)].dot(mean) < 0.26 * mean.length()) over += area[size_t(q)];
        }
        if (over <= 0.05 * all) break;
      }
      fits[v] = std::max(size, std::min(h[v], even / 8));
    }
  });
  h.swap(fits);
  for (auto& round : tight)
    inParallel(n, [&](size_t from, size_t to) {
      for (size_t v = from; v < to; ++v)
        if (std::any_of(round.begin(), round.end(), [&](auto& x) { return (w.p[v] - x.first).length() < x.second; })) h[v] = std::max(h[v] * 0.6, std::min(h[v], even / 8));
    });
  gentle();
  for (size_t v = 0; v < n; ++v) w.h[v] = float(h[v]);
}

// From this angle on a line runs straight on at a corner of it; where it has no corner it always does.
constexpr double kFlat = 130;

// Takes out patches that only make corners uneven: the two opposite corners of a patch become one
// where more corners then have four patches, and a corner of two patches goes altogether.
void tidy(Quads& q, std::vector<Vec3>& facing) {
  const size_t n = q.v.size();
  std::vector<std::vector<int>> at(n);
  std::vector<std::vector<std::pair<int, int>>> along(n);
  for (int f = 0; f < int(q.f.size()); ++f)
    for (int v : q.f[size_t(f)]) at[size_t(v)].push_back(f);
  for (auto& [key, line] : q.fold) {
    const int x = int(key >> 32), y = int(key & 0xffffffffu);
    along[size_t(x)].push_back({y, line}), along[size_t(y)].push_back({x, line});
  }
  std::vector<char> gone(q.f.size(), 0);
  std::vector<std::vector<int>> lies(q.f.size());  // the points on each patch
  for (int i = 0; i < int(q.spot.size()); ++i)
    if (q.spot[size_t(i)].face >= 0) lies[size_t(q.spot[size_t(i)].face)].push_back(i);
  auto onFold = [&](int v) { return !along[size_t(v)].empty() || q.corner[size_t(v)]; };
  auto off = [&](int v, int more) {  // how far a corner is from four patches; beside a fold any number will do, if not many
    const int c = int(at[size_t(v)].size()) + more;
    if (!onFold(v)) return c < 3 ? 6 : std::abs(c - 4) + (c > 5 ? c - 5 : 0);
    return c < 1 ? 20 : c > 4 ? 2 * (c - 4) : 0;
  };
  // Where a line runs straight on, one patch alone on a side of it would have two of its own sides in
  // one line there and no direction across: it could only fold. So two at least must stay.
  auto needs = [&](int v, int f) {
    const auto& l = along[size_t(v)];
    if (l.size() != 2 || (q.corner[size_t(v)] && angleBetween(q.v[size_t(l[0].first)] - q.v[size_t(v)], q.v[size_t(l[1].first)] - q.v[size_t(v)]) < kFlat)) return false;
    int count = 0;
    std::vector<int> todo{f}, seen{f};
    while (!todo.empty()) {
      const int g = todo.back();
      todo.pop_back(), ++count;
      const auto& p = q.f[size_t(g)];
      int k = 0;
      while (k < 3 && p[size_t(k)] != v) ++k;
      for (int x : {p[size_t((k + 1) % 4)], p[size_t((k + 3) % 4)]}) {
        if (q.fold.count(edgeKey(v, x))) continue;
        for (int h : at[size_t(v)])
          if (std::find(seen.begin(), seen.end(), h) == seen.end() && std::find(q.f[size_t(h)].begin(), q.f[size_t(h)].end(), x) != q.f[size_t(h)].end()) seen.push_back(h), todo.push_back(h);
      }
    }
    return count < 3;
  };
  std::vector<int> mark(n, -1);
  int stamp = 0;
  auto drop = [&](int f) {
    gone[size_t(f)] = 1;
    for (int v : q.f[size_t(f)]) std::erase(at[size_t(v)], f);
  };
  for (int pass = 0; pass < 12; ++pass) {
    int done = 0;
    for (int f = 0; f < int(q.f.size()); ++f) {
      if (gone[size_t(f)]) continue;
      const auto p = q.f[size_t(f)];
      // a corner between two patches only
      for (int k = 0; k < 4 && !gone[size_t(f)]; ++k) {
        const int v = p[size_t(k)];
        if (onFold(v) || at[size_t(v)].size() != 2) continue;
        const int g = at[size_t(v)][0] == f ? at[size_t(v)][1] : at[size_t(v)][0];
        int j = 0;
        while (q.f[size_t(g)][size_t(j)] != v) ++j;
        const int far = q.f[size_t(g)][size_t((j + 2) % 4)];
        if (far == p[size_t((k + 2) % 4)]) continue;
        if (needs(p[size_t((k + 1) % 4)], f) || needs(p[size_t((k + 3) % 4)], f)) continue;
        // both halves of the new patch: each old one with its corner v drawn to the middle
        lies[size_t(f)].insert(lies[size_t(f)].end(), lies[size_t(g)].begin(), lies[size_t(g)].end());
        lies[size_t(g)].clear();
        for (int point : lies[size_t(f)]) {
          Quads::Spot& s = q.spot[size_t(point)];
          const int c = s.face == f ? k : j;     // where v is in the old patch
          // from the corner opposite v: that corner stays, v goes to the middle
          double a = s.u, b = s.v;
          for (int i = 0; i < (c + 2) % 4; ++i) std::tie(a, b) = std::pair{b, 1 - a};
          // now the opposite corner is at 0,0 and v at 1,1
          const double shrink = std::max(1.0, a + b);  // beyond the diagonal: onto it
          a /= shrink, b /= shrink;
          const int own = s.face == f ? (k + 2) % 4 : k;  // the corner's place in the new patch
          for (int i = 0; i < own; ++i) std::tie(a, b) = std::pair{1 - b, a};
          s = {f, float(a), float(b)};
        }
        drop(g);
        std::erase(at[size_t(v)], f);
        q.f[size_t(f)][size_t(k)] = far;
        at[size_t(far)].push_back(f);
        ++done;
        break;
      }
      if (gone[size_t(f)] || q.f[size_t(f)] != p) continue;
      for (int k = 0; k < 2; ++k) {
        int a = p[size_t(k)], c = p[size_t(k + 2)];
        const int b = p[size_t(k + 1)], d = p[size_t((k + 3) % 4)];
        if (onFold(a) && onFold(c)) continue;
        if (onFold(a)) std::swap(a, c);  // a goes into c
        if (q.fold.count(edgeKey(a, b)) || q.fold.count(edgeKey(a, d))) continue;
        const int joined = int(at[size_t(a)].size() + at[size_t(c)].size()) - 2;
        const int now = off(a, 0) + off(b, 0) + off(c, 0) + off(d, 0);
        const int then = off(c, joined - int(at[size_t(c)].size())) + off(b, -1) + off(d, -1);
        if (then >= now) continue;
        if ((!onFold(b) && at[size_t(b)].size() < 4) || (!onFold(d) && at[size_t(d)].size() < 4)) continue;
        if (needs(b, f) || needs(d, f)) continue;
        // a and c must have nothing in common but this patch and its other corners
        ++stamp;
        for (int g : at[size_t(a)])
          for (int v : q.f[size_t(g)]) mark[size_t(v)] = stamp;
        bool clash = false;
        for (int g : at[size_t(c)])
          if (g != f)
            for (int v : q.f[size_t(g)]) clash |= v != c && v != b && v != d && mark[size_t(v)] == stamp;
        if (clash) continue;
        const Vec3 where = onFold(c) ? q.v[size_t(c)] : (q.v[size_t(a)] + q.v[size_t(c)]) * 0.5;
        // no patch may turn over
        auto turns = [&](int v) {
          for (int g : at[size_t(v)]) {
            if (g == f) continue;
            const auto& r = q.f[size_t(g)];
            Vec3 x[4];
            for (int i = 0; i < 4; ++i) x[i] = r[size_t(i)] == v ? where : q.v[size_t(r[size_t(i)])];
            const Vec3 nn = (x[2] - x[0]).cross(x[3] - x[1]);
            const Vec3 was = (q.v[size_t(r[2])] - q.v[size_t(r[0])]).cross(q.v[size_t(r[3])] - q.v[size_t(r[1])]);
            if (nn.dot(was) < 0.3 * nn.length() * was.length()) return true;
          }
          return false;
        };
        if (turns(a) || turns(c)) continue;
        // what lay on the patch goes to the side of a neighbour
        const std::vector<int> mine = std::move(lies[size_t(f)]);
        for (int point : mine) {
          Quads::Spot& s = q.spot[size_t(point)];
          const double away[4] = {s.v, 1 - s.u, 1 - s.v, s.u};
          int order[4] = {0, 1, 2, 3};
          std::sort(order, order + 4, [&](int x, int y) { return away[x] < away[y]; });
          for (int side : order) {
            const int x = p[size_t(side)], y = p[size_t((side + 1) % 4)];
            int g = -1, j = 0;
            for (int h : at[size_t(x)])
              if (h != f)
                for (int i = 0; i < 4; ++i)
                  if (q.f[size_t(h)][size_t(i)] == y && q.f[size_t(h)][size_t((i + 1) % 4)] == x) g = h, j = i;
            if (g < 0 || q.fold.count(edgeKey(x, y))) continue;
            const double t = 1 - (side == 0 ? s.u : side == 1 ? s.v : side == 2 ? 1 - s.u : 1 - s.v);
            s = {g, float(j == 0 ? t : j == 1 ? 1 : j == 2 ? 1 - t : 0), float(j == 0 ? 0 : j == 1 ? t : j == 2 ? 1 : 1 - t)};
            lies[size_t(g)].push_back(point);
            break;
          }
        }
        drop(f);
        for (int g : at[size_t(a)]) {
          for (int& v : q.f[size_t(g)])
            if (v == a) v = c;
          at[size_t(c)].push_back(g);
        }
        at[size_t(a)].clear();
        q.v[size_t(c)] = where;
        ++done;
        break;
      }
    }
    if (!done) break;
  }
  std::vector<int> to(n, -1);
  Quads r;
  std::vector<Vec3> face;
  std::vector<int> number(q.f.size(), -1);
  for (size_t f = 0; f < q.f.size(); ++f) {
    if (gone[f]) continue;
    number[f] = int(r.f.size());
    std::array<int, 4> p{};
    for (int k = 0; k < 4; ++k) {
      int& t = to[size_t(q.f[f][size_t(k)])];
      if (t < 0) t = int(r.v.size()), r.v.push_back(q.v[size_t(q.f[f][size_t(k)])]), r.corner.push_back(q.corner[size_t(q.f[f][size_t(k)])]), face.push_back(facing[size_t(q.f[f][size_t(k)])]);
      p[size_t(k)] = t;
    }
    r.f.push_back(p);
  }
  for (auto& [key, line] : q.fold) r.fold[edgeKey(to[size_t(key >> 32)], to[size_t(key & 0xffffffffu)])] = line;
  q.v.swap(r.v), q.f.swap(r.f), q.corner.swap(r.corner), q.fold.swap(r.fold);
  facing.swap(face);
  for (auto& s : q.spot)
    if (s.face >= 0) s.face = number[size_t(s.face)];
}

// The wall of a plate needs one row of patches, not two: where a whole row between a fold and a line
// of ordinary points is much narrower than its patches are long, that line goes onto the fold.
void thin(Quads& q, std::vector<Vec3>& facing) {
  std::vector<char> onFold(q.v.size(), 0);
  for (auto& [key, line] : q.fold) onFold[size_t(key >> 32)] = onFold[size_t(key & 0xffffffffu)] = 1;
  std::vector<char> gone(q.f.size(), 0);
  std::vector<int> into(q.v.size());
  std::iota(into.begin(), into.end(), 0);
  std::unordered_map<std::uint64_t, std::array<int, 2>> at;  // the patches at a side
  std::vector<int> round(q.v.size(), 0);
  for (int f = 0; f < int(q.f.size()); ++f)
    for (int k = 0; k < 4; ++k) {
      ++round[size_t(q.f[size_t(f)][size_t(k)])];
      auto [it, fresh] = at.try_emplace(edgeKey(q.f[size_t(f)][size_t(k)], q.f[size_t(f)][size_t((k + 1) % 4)]), std::array<int, 2>{-1, -1});
      it->second[it->second[0] < 0 ? 0 : 1] = f;
    }
  auto len = [&](int a, int b) { return (q.v[size_t(a)] - q.v[size_t(b)]).length(); };
  // the row through side k of patch f: the patches in turn, each with the side they are entered by
  auto row = [&](int f0, int k0, std::vector<std::pair<int, int>>& out) {
    out.clear();
    std::unordered_set<int> seen;
    int f = f0, k = k0;
    while (f >= 0) {
      if (!seen.insert(f).second) return f == f0 && k == k0;
      out.push_back({f, k});
      const int x = q.f[size_t(f)][size_t((k + 2) % 4)], y = q.f[size_t(f)][size_t((k + 3) % 4)];
      const auto& two = at[edgeKey(x, y)];
      const int g = two[0] == f ? two[1] : two[0];
      if (g < 0 || q.fold.count(edgeKey(x, y))) return false;  // rows that go all the way round only
      k = 0;
      while (!((q.f[size_t(g)][size_t(k)] == x && q.f[size_t(g)][size_t((k + 1) % 4)] == y) || (q.f[size_t(g)][size_t(k)] == y && q.f[size_t(g)][size_t((k + 1) % 4)] == x))) ++k;
      f = g;
    }
    return false;
  };
  std::vector<std::pair<int, int>> line;
  std::vector<char> tried(q.f.size() * 2, 0);
  for (int f0 = 0; f0 < int(q.f.size()); ++f0)
    for (int k0 = 0; k0 < 2; ++k0) {
      if (tried[size_t(f0 * 2 + k0)] || gone[size_t(f0)]) continue;
      if (!row(f0, k0, line)) continue;
      double across = 0, along = 0;
      bool fine = true;
      for (auto [f, k] : line) {
        const auto& p = q.f[size_t(f)];
        tried[size_t(f * 2 + k % 2)] = 1;
        const int a = p[size_t(k)], b = p[size_t((k + 1) % 4)];
        fine &= !gone[size_t(f)] && onFold[size_t(a)] != onFold[size_t(b)];
        const int m = onFold[size_t(a)] ? b : a;
        fine &= round[size_t(m)] == 4 && !q.corner[size_t(m)] && into[size_t(m)] == m;
        across += len(a, b), along += len(b, p[size_t((k + 2) % 4)]);
      }
      if (!fine || across > 0.5 * along) continue;
      for (auto [f, k] : line) {
        const auto& p = q.f[size_t(f)];
        const int a = p[size_t(k)], b = p[size_t((k + 1) % 4)];
        gone[size_t(f)] = 1, into[size_t(onFold[size_t(a)] ? b : a)] = onFold[size_t(a)] ? a : b;
      }
    }
  if (std::find(gone.begin(), gone.end(), 1) == gone.end()) return;
  // what lay on a row goes to the patch beyond the line
  for (auto& s : q.spot) {
    if (s.face < 0 || !gone[size_t(s.face)]) continue;
    const auto p = q.f[size_t(s.face)];
    int face = -1;
    for (int k = 0; k < 4 && face < 0; ++k) {
      const int x = p[size_t(k)], y = p[size_t((k + 1) % 4)];
      if (into[size_t(x)] == x || into[size_t(y)] == y) continue;  // the side that is the line
      const auto& two = at[edgeKey(x, y)];
      const int g = two[0] == s.face ? two[1] : two[0];
      if (g < 0 || gone[size_t(g)]) continue;
      const double t = k == 0 ? s.u : k == 1 ? s.v : k == 2 ? 1 - s.u : 1 - s.v;  // from x to y
      int j = 0;
      while (q.f[size_t(g)][size_t(j)] != x && j < 3) ++j;
      const bool same = q.f[size_t(g)][size_t((j + 1) % 4)] == y;
      const int side = same ? j : (j + 3) % 4;
      const double z = same ? t : 1 - t;
      s.u = float(side == 0 ? z : side == 1 ? 1 : side == 2 ? 1 - z : 0), s.v = float(side == 0 ? 0 : side == 1 ? z : side == 2 ? 1 : 1 - z);
      face = g;
    }
    s.face = face;
  }
  std::vector<int> number(q.f.size(), -1), to(q.v.size(), -1);
  Quads r;
  std::vector<Vec3> up;
  auto point = [&](int v) {
    v = into[size_t(v)];
    if (to[size_t(v)] < 0) to[size_t(v)] = int(r.v.size()), r.v.push_back(q.v[size_t(v)]), r.corner.push_back(q.corner[size_t(v)]), up.push_back(facing[size_t(v)]);
    return to[size_t(v)];
  };
  for (size_t f = 0; f < q.f.size(); ++f) {
    if (gone[f]) continue;
    number[f] = int(r.f.size());
    std::array<int, 4> p{};
    for (int k = 0; k < 4; ++k) p[size_t(k)] = point(q.f[f][size_t(k)]);
    r.f.push_back(p);
  }
  for (auto& [key, l] : q.fold) r.fold[edgeKey(point(int(key >> 32)), point(int(key & 0xffffffffu)))] = l;
  q.v.swap(r.v), q.f.swap(r.f), q.corner.swap(r.corner), q.fold.swap(r.fold), facing.swap(up);
  for (auto& s : q.spot)
    if (s.face >= 0) s.face = number[size_t(s.face)];
}

// Where folds part the form, a point and its patch must be on the same side of them. While patches on a
// narrow wall are made fewer, points beside it can end up on the wall: those lose their patch again.
// `folds`: the sides of the even mesh that are on folds.
void keepSides(Quads& q, const std::unordered_set<std::uint64_t>& folds) {
  if (folds.empty()) return;
  Sets sides(int(q.even.size())), parts(int(q.f.size()));
  auto join = [](Sets& to, const auto& faces, auto&& fold) {
    std::unordered_map<std::uint64_t, int> seen;
    for (size_t i = 0; i < faces.size(); ++i)
      for (size_t k = 0; k < faces[i].size(); ++k) {
        const auto key = edgeKey(faces[i][k], faces[i][(k + 1) % faces[i].size()]);
        if (fold(key)) continue;
        if (const auto [it, fresh] = seen.try_emplace(key, int(i)); !fresh) to.join(it->second, int(i));
      }
  };
  join(sides, q.even, [&](std::uint64_t k) { return folds.count(k) > 0; });
  join(parts, q.f, [&](std::uint64_t k) { return q.fold.count(k) > 0; });
  std::vector<int> side(q.place.size(), -1);
  for (size_t t = 0; t < q.even.size(); ++t)
    for (int v : q.even[t])
      if (q.line[size_t(v)] < 0) side[size_t(v)] = sides.find(int(t));
  std::map<std::pair<int, int>, int> votes;
  for (size_t v = 0; v < side.size(); ++v)
    if (side[v] >= 0 && q.spot[v].face >= 0) ++votes[{side[v], parts.find(q.spot[v].face)}];
  // where a side has more than one part, for two ends of a fold came to meet, each has its fair share of points
  std::unordered_map<int, int> faces;
  for (size_t f = 0; f < q.f.size(); ++f) ++faces[parts.find(int(f))];
  std::unordered_map<int, double> most;  // points for each patch
  std::unordered_map<int, int> of;
  for (auto& [k, n] : votes) of[k.first] = std::max(of[k.first], n);
  for (auto& [k, n] : votes)
    if (n == of[k.first]) most[k.first] = double(n) / faces[k.second];
  for (size_t v = 0; v < side.size(); ++v) {
    if (side[v] < 0 || q.spot[v].face < 0) continue;
    const int part = parts.find(q.spot[v].face), n = votes[{side[v], part}];
    if (n < of[side[v]] && n < 0.25 * most[side[v]] * faces[part]) q.spot[v].face = -1;
  }
}

// Points of the even mesh that have no patch yet take the nearest place on one that faces their way.
void seat(Quads& q, const std::vector<Vec3>& normal) {
  size_t left = 0;
  for (auto& s : q.spot) left += s.face < 0;
  if (!left) return;
  // Their neighbours on the even mesh know where they belong; that keeps the order of things, which
  // the nearest place on a net this coarse would not.
  if (left < q.spot.size() / 2) {
    std::vector<std::vector<int>> beside(q.spot.size());
    for (auto& t : q.even)
      for (int i = 0; i < 3; ++i)
        for (int j = 1; j < 3; ++j)
          if (const int o = t[size_t((i + j) % 3)]; q.spot[size_t(t[size_t(i)])].face < 0 && q.line[size_t(o)] < 0) beside[size_t(t[size_t(i)])].push_back(o);
    while (left) {
      std::vector<std::pair<int, Quads::Spot>> found;
      for (size_t v = 0; v < q.spot.size(); ++v) {
        if (q.spot[v].face >= 0) continue;
        double best = 1e300;
        int from = -1;
        for (int o : beside[v])
          if (const double d = (q.place[size_t(o)] - q.place[v]).length(); q.spot[size_t(o)].face >= 0 && d < best) best = d, from = o;
        if (from >= 0) found.push_back({int(v), q.spot[size_t(from)]});
      }
      if (found.empty()) break;
      for (auto& [v, s] : found) q.spot[size_t(v)] = s;
      left -= found.size();
    }
    if (!left) return;
  }
  Soup flat;
  flat.v = q.v;
  for (auto& f : q.f) flat.t.push_back({f[0], f[1], f[2]}), flat.t.push_back({f[0], f[2], f[3]});
  const Skin near(flat);
  inParallel(q.spot.size(), [&](size_t from, size_t to) {
    for (size_t v = from; v < to; ++v) {
      if (q.spot[v].face >= 0) continue;
      int k = -1;
      const Vec3 h = near.nearest(q.place[v], normal[v], &k);
      k = std::max(k, 0);
      const auto& f = q.f[size_t(k / 2)];
      const Vec3 a = q.v[size_t(f[0])], e1 = q.v[size_t(f[k % 2 ? 2 : 1])] - a, e2 = q.v[size_t(f[k % 2 ? 3 : 2])] - a, r = h - a;
      const double g11 = e1.dot(e1), g12 = e1.dot(e2), g22 = e2.dot(e2), det = g11 * g22 - g12 * g12;
      const double x = det > 0 ? (g22 * r.dot(e1) - g12 * r.dot(e2)) / det : 0, y = det > 0 ? (g11 * r.dot(e2) - g12 * r.dot(e1)) / det : 0;
      q.spot[v] = {k / 2, float(std::clamp(k % 2 ? x : x + y, 0.0, 1.0)), float(std::clamp(k % 2 ? x + y : y, 0.0, 1.0))};
    }
  });
}

}  // namespace

int patchesFor(const Skin& on, const Folds& folds, double tolerance) {
  const FoldLines lines(on.s, folds);
  Work w(on.s, folds);
  double all = 0;
  for (size_t k = 0; k < w.t.size(); ++k) all += w.raw(int(k)).length() / 2;
  // seen from a little way off: roughness is not form
  w.h.assign(w.p.size(), float(std::sqrt(all / 2500)));
  even(w, on, lines, 1, 3, {});
  const std::vector<double> bend = bends(w);
  double want = 0;
  for (size_t v = 0; v < w.p.size(); ++v) {
    double area = 0;
    for (int k : w.at[v]) area += w.raw(k).length() / 6;
    const double side = 1 / std::max(bend[v], 1e-12);  // a patch turns about one radian from side to side
    const double close = 9 * std::sqrt(tolerance / std::max(bend[v], 1e-12));
    const double h = std::clamp(std::max(side, close), std::sqrt(all / 6000), std::sqrt(all / 24));
    want += area / (h * h);
  }
  double run = 0;
  for (double l : folds.length) run += l;
  // beside folds the patches must not be much longer than the parts between the folds are wide
  want += run > 0 ? 0.3 * run * run / all : 0;
  return int(std::clamp(want, 24.0, 20000.0));
}

Quads quadsFrom(const Skin& on, const Folds& folds, const Mesh& network, const Progress& progress) {
  if (progress) progress("reading the patch network");
  Quads out;
  const mesh::Topology t(network);
  for (int i : t.first) out.v.push_back(network.v[size_t(i)]);
  for (auto& f : network.f) {
    if (!f.quad()) throw GeometryError("every patch of the network must have four sides");
    std::array<int, 4> q{};
    for (int k = 0; k < 4; ++k) q[size_t(k)] = t.at[size_t(f[k])];
    for (int k = 0; k < 4; ++k)
      if (q[size_t(k)] == q[size_t((k + 1) % 4)] || q[size_t(k)] == q[size_t((k + 2) % 4)]) throw GeometryError("a patch of the network has a side without length");
    out.f.push_back(q);
  }
  const FoldLines lines(on.s, folds);
  double mean = 0;
  for (auto& e : t.edges) mean += (out.v[size_t(e.a)] - out.v[size_t(e.b)]).length() / double(t.edges.size());
  // sides that lie on a fold from end to end
  std::vector<std::vector<int>> at(out.v.size());
  auto lineAt = [&](const Vec3& a, const Vec3& b) {
    for (int l = 0; l < folds.lines(); ++l) {
      Vec3 q;
      const double far = 0.05 * (b - a).length();
      if (lines.nearest(a, l, q) < far && lines.nearest(b, l, q) < far && lines.nearest((a + b) * 0.5, l, q) < 5 * far) return l;
    }
    return -1;
  };
  out.corner.assign(out.v.size(), 0);
  std::vector<int> count(out.v.size(), 0);
  std::vector<Vec3> way(out.v.size());
  for (auto& e : t.edges) {
    const Vec3 &a = out.v[size_t(e.a)], &b = out.v[size_t(e.b)];
    Vec3 q;
    if (folds.lines() == 0 || lines.nearest(a, -1, q) > 0.05 * (b - a).length()) continue;
    const int l = lineAt(a, b);
    if (l < 0) continue;
    out.fold[edgeKey(e.a, e.b)] = l;
    for (int v : {e.a, e.b}) {
      const Vec3 d = (out.v[size_t(v == e.a ? e.b : e.a)] - out.v[size_t(v)]).normalized();
      if (++count[size_t(v)] == 2 && angleBetween(way[size_t(v)], d * -1) > 42) out.corner[size_t(v)] = 1;
      way[size_t(v)] = d;
    }
  }
  for (size_t v = 0; v < out.v.size(); ++v) out.corner[v] |= count[v] == 1 || count[v] > 2;
  // the even mesh, and the nearest patch to each of its points
  Work w(on.s, folds);
  w.h.assign(w.p.size(), float(mean * 2));
  {
    Work cut = w;
    cutLong(cut, 0.12);
    carryAll(w, cut, on);
  }
  even(w, on, lines, 1 / 5., 6, progress);
  out.fine = carried(w);
  out.place = w.p, out.even = w.t;
  out.line.assign(w.p.size(), -1), out.spot.resize(w.p.size());
  std::vector<Vec3> normal(w.p.size());
  for (size_t v = 0; v < w.p.size(); ++v) {
    if (w.onFold(int(v))) out.line[v] = w.along[v][0].second;
    normal[v] = w.normalAt(int(v));
  }
  seat(out, normal);
  return out;
}

// Where a first mesh of triangles `side` across steps over a part of the form that is narrower than they are
// (a thin tongue, a lip, the tip of a claw), nothing done later brings it back, and no patch is laid on it: the
// patches round it then reach for it and swing off into the air. Gives the size to take at each point of the form,
// smaller where the form was left behind; nothing if it nowhere was.
std::vector<float> steppedOver(const Skin& on, const Work& w, double side) {
  Soup now;
  now.v = w.p;
  for (auto& t : w.t)
    if (t[0] >= 0) now.t.push_back(t);
  const meshtree::Tree tree(now);
  std::vector<char> left(on.s.v.size(), 0);
  inParallel(on.s.v.size(), [&](size_t from, size_t to) {
    Vec3 q;
    for (size_t v = from; v < to; ++v) left[v] = tree.nearest(on.s.v[v], 1e300, q) > 0.035 * side;
  });
  // by cells of space, so that what is beside such a place is taken finely too
  const double cell = side / 24;
  auto key = [&](const Vec3& p, int i, int j, int k) {
    auto at = [&](double x, int d) { return std::uint64_t(static_cast<long long>(std::floor(x / cell)) + d) & 0x1fffff; };
    return (at(p.x, i) << 42) | (at(p.y, j) << 21) | at(p.z, k);
  };
  std::unordered_set<std::uint64_t> near;
  for (size_t v = 0; v < on.s.v.size(); ++v)
    if (left[v])
      for (int i = -1; i <= 1; ++i)
        for (int j = -1; j <= 1; ++j)
          for (int k = -1; k <= 1; ++k) near.insert(key(on.s.v[v], i, j, k));
  if (near.empty()) return {};
  std::vector<float> size(on.s.v.size(), float(side));
  for (size_t v = 0; v < on.s.v.size(); ++v)
    if (near.count(key(on.s.v[v], 0, 0, 0))) size[v] = float(side / 6);
  return size;
}

Quads quadLayout(const Skin& on, const Folds& folds, const QuadOptions& how, const Progress& progress) {
  const FoldLines lines(on.s, folds);
  // the start of every layout; `light` carries no points along, else they are the same
  struct Start {
    std::shared_ptr<Work> full, light;
  };
  std::shared_ptr<Start> start;
  if (how.ready) start = std::static_pointer_cast<Start>(*how.ready);
  if (!start) {
    const float same = float(2 * std::sqrt(on.area / how.patches));
    // how large the patches will be, so that no triangle is larger than a good part of one
    Work rough(on.s, folds);
    rough.h.assign(rough.p.size(), same);
    even(rough, on, lines, 1 / 7., 3, progress);
    sizes(rough, how.patches, std::clamp(how.follow, 0.0, 1.0), how.tight);
    Work cut(on.s, folds);
    {
      Soup now;
      now.v = rough.p, now.t = rough.t;
      const Skin map(now);
      sized(cut, map, rough.h);
    }
    cutLong(cut, 0.12);
    start = std::make_shared<Start>();
    start->full = std::make_shared<Work>(on.s, folds), start->light = std::make_shared<Work>(on.s, folds);
    carryAll(*start->full, cut, on);
    for (Work* w : {start->full.get(), start->light.get()}) {
      w->h.assign(w->p.size(), same);
      even(*w, on, lines, 1 / 7., 3, progress);
    }
    if (const std::vector<float> finer = steppedOver(on, *start->full, same); !finer.empty()) {
      // once more, with small triangles where the form was left behind
      start->full = std::make_shared<Work>(on.s, folds), start->light = std::make_shared<Work>(on.s, folds);
      carryAll(*start->full, cut, on);
      for (Work* w : {start->full.get(), start->light.get()}) {
        w->h.assign(w->p.size(), same);
        sized(*w, on, finer);
        even(*w, on, lines, 1 / 7., 3, progress, &on, &finer);
      }
    }
    if (how.ready) *how.ready = start;
  }
  Work w = how.light ? *start->light : *start->full;
  sizes(w, how.patches, std::clamp(how.follow, 0.0, 1.0), how.tight);
  {
    Soup now;
    now.v = w.p, now.t = w.t;
    const std::vector<float> h = w.h;
    const Skin map(now);
    even(w, on, lines, 1 / 5., 5, progress, &map, &h);
  }

  if (progress) progress("finding which way the patches run");
  Field field(w);
  field.crosses();
  field.lattice();
  const Level& a = field.l[0];
  const size_t n = w.p.size();
  const std::vector<float> wanted = w.h;
  Quads out;
  if (!how.light) out.fine = carried(w);
  const std::vector<Vec3> place = w.p;  // where the points of the even mesh lie
  out.even = w.t, out.line = linesOf(w);
  std::unordered_set<std::uint64_t> evenFolds;
  for (size_t v = 0; v < n; ++v)
    for (auto& [o, l] : w.along[v]) evenFolds.insert(edgeKey(int(v), o));
  w.follow();

  // ---- 4. points of one lattice place become one
  if (progress) progress("laying the patches");
  std::vector<double> many(n, 1);
  std::vector<Vec3> o = a.o;
  struct Join {
    double apart;
    int a, b;
  };
  std::vector<Join> join;
  for (size_t v = 0; v < n; ++v)
    for (int i = a.from[v]; i < a.from[v + 1]; ++i) {
      const size_t j = size_t(a.near[size_t(i)]);
      if (j < v) continue;
      const auto [q0, q1] = alike(a.q[v], a.n[v], a.q[j], a.n[j]);
      Vec3 x, y;
      int step[2];
      closest(a.p[v], a.n[v], q0, a.o[v], a.p[j], a.n[j], q1, a.o[j], (a.s[v] + a.s[j]) / 2, x, y, step);
      if (step[0] == 0 && step[1] == 0) join.push_back({(a.o[v] - a.o[j]).length(), int(v), int(j)});
    }
  std::sort(join.begin(), join.end(), [](const Join& x, const Join& y) { return x.apart != y.apart ? x.apart < y.apart : x.a != y.a ? x.a < y.a : x.b < y.b; });
  auto rank = [&](int v) { return w.corner[size_t(v)] ? 2 : w.onFold(v) ? 1 : 0; };
  bool force = false;
  auto may = [&](int v, int q) { return w.mayFold(v, q) && (force || w.carry(v, q, true)); };
  auto joinTo = [&](int v, int q) {
    if (rank(v) > rank(q)) std::swap(v, q);
    if (!may(v, q)) {
      std::swap(v, q);
      if (rank(v) > rank(q) || !may(v, q)) return false;
    }
    if (rank(q) == rank(v)) o[size_t(q)] = (o[size_t(q)] * many[size_t(q)] + o[size_t(v)] * many[size_t(v)]) / (many[size_t(q)] + many[size_t(v)]), many[size_t(q)] += many[size_t(v)];
    w.fold(v, q);
    return true;
  };
  for (int pass = 0; pass < 20; ++pass) {
    int done = 0;
    std::vector<Join> again;
    for (auto& x : join) {
      const int v = w.kept(x.a), q = w.kept(x.b);
      if (v == q) continue;
      if (joinTo(v, q)) ++done;
      else again.push_back(x);
    }
    join.swap(again);
    if (!done) {
      if (force) break;
      force = true;  // what is left goes the hard way
    }
  }
  force = false;
  auto settle = [&](int v, const Vec3& to) {
    if (w.corner[size_t(v)]) return;
    if (w.onFold(v)) lines.nearest(to, w.along[size_t(v)][0].second, w.p[size_t(v)]);
    else w.p[size_t(v)] = on.nearest(to, a.n[size_t(v)]);
  };
  for (size_t v = 0; v < n; ++v)
    if (!w.gone(int(v))) settle(int(v), o[v]);
  // what the lattice left too close together
  auto shorten = [&](double least) {
    for (int pass = 0; pass < 4; ++pass) {
      std::vector<Join> close;
      for (size_t v = 0; v < n; ++v)
        if (!w.gone(int(v))) w.round(int(v), [&](int q) {
          if (const double d = (w.p[v] - w.p[size_t(q)]).length() * 2 / double(w.h[v] + w.h[size_t(q)]); size_t(q) > v && d < least) close.push_back({d, int(v), q});
        });
      std::sort(close.begin(), close.end(), [](const Join& x, const Join& y) { return x.apart != y.apart ? x.apart < y.apart : x.a != y.a ? x.a < y.a : x.b < y.b; });
      int done = 0;
      for (auto& x : close) {
        const int v = w.kept(x.a), q = w.kept(x.b);
        if (v == q || (w.p[size_t(v)] - w.p[size_t(q)]).length() * 2 / double(w.h[size_t(v)] + w.h[size_t(q)]) >= least) continue;
        const Vec3 mid = (w.p[size_t(v)] + w.p[size_t(q)]) * 0.5;
        const int rv = rank(v), rq = rank(q);
        if (!joinTo(v, q)) continue;
        const int k = w.kept(v);
        if (rv == rq) settle(k, mid);
        ++done;
      }
      if (!done) break;
    }
  };
  shorten(0.5);
  force = true;
  shorten(0.35);
  // On a strip that is narrower than its patches are long, such as the wall of a plate, the points
  // of its two folds are made to stand opposite each other, so that patches go straight across.
  {
    auto strip = [&](int k) {  // a triangle from fold to fold, with one side along a fold
      const Tri& t = w.t[size_t(k)];
      if (t[0] < 0 || !w.onFold(t[0]) || !w.onFold(t[1]) || !w.onFold(t[2])) return false;
      int c = 0;
      for (int i = 0; i < 3; ++i) c += w.foldAt(t[size_t(i)], t[size_t((i + 1) % 3)]) >= 0;
      return c == 1;
    };
    auto cross = [&](int v, int q) {  // from one side of a strip to the other
      if (w.foldAt(v, q) >= 0) return false;
      int k[2], c;
      w.both(v, q, k, c);
      return c == 2 && strip(k[0]) && strip(k[1]);
    };
    auto dist = [&](int v, int q) { return (w.p[size_t(v)] - w.p[size_t(q)]).length(); };
    auto space = [&](int v) {
      double least = 1e300;
      for (auto& [q, line] : w.along[size_t(v)]) least = std::min(least, dist(v, q));
      return least;
    };
    auto across = [&](int v) {  // the nearest on the other side
      int best = -1;
      w.round(v, [&](int q) {
        if (cross(v, q) && (best < 0 || dist(v, q) < dist(v, best))) best = q;
      });
      return best;
    };
    auto shorter = [&] {
      for (int pass = 0; pass < 10; ++pass) {
        int done = 0;
        for (int k = 0; k < int(w.t.size()); ++k)
          for (int i = 0; i < 3; ++i) {
            if (!strip(k)) break;
            const int x = w.t[size_t(k)][size_t(i)], y = w.t[size_t(k)][size_t((i + 1) % 3)];
            int c, d, f, g;
            if (x > y || !cross(x, y) || !w.mayTurn(x, y, c, d, f, g)) continue;
            if (w.foldAt(x, c) >= 0 ? w.foldAt(y, d) < 0 : w.foldAt(x, d) < 0) continue;  // a fan keeps its middle
            if (dist(c, d) > 0.98 * dist(x, y)) continue;
            w.turn(x, y, c, d, f, g), ++done;
          }
        if (!done) break;
      }
    };
    std::vector<char> met(n, 0);
    for (int pass = 0; pass < 8; ++pass) {
      shorter();
      std::fill(met.begin(), met.end(), 0);
      int done = 0;
      std::vector<Join> alone;
      for (int v = 0; v < int(n); ++v) {
        if (w.gone(v) || w.along[size_t(v)].size() != 2) continue;
        const int q = across(v);
        if (q < 0) continue;
        if (across(q) == v && dist(v, q) < 0.6 * std::min(space(v), space(q)) + 0.4 * std::min(double(w.h[size_t(v)]), double(w.h[size_t(q)])) * 0.5) {
          met[size_t(v)] = 1;
          if (v > q) continue;
          const Vec3 mid = w.corner[size_t(v)] ? w.p[size_t(v)] : w.corner[size_t(q)] ? w.p[size_t(q)] : (w.p[size_t(v)] + w.p[size_t(q)]) * 0.5;
          settle(v, mid), settle(q, mid);
        } else if (!w.corner[size_t(v)] && dist(v, q) < double(w.h[size_t(v)])) {
          alone.push_back({-dist(v, q), v, q});
        }
      }
      std::sort(alone.begin(), alone.end(), [](const Join& x, const Join& y) { return x.apart != y.apart ? x.apart < y.apart : x.a < y.a; });
      std::vector<char> moved(n, 0);
      for (auto& x : alone) {
        if (moved[size_t(x.a)] || w.gone(x.a)) continue;
        // onto the nearer neighbour along the fold
        int to = -1;
        for (auto& [q, line] : w.along[size_t(x.a)])
          if (to < 0 || dist(x.a, q) < dist(x.a, to)) to = q;
        if (to < 0 || w.gone(to) || !w.mayFold(x.a, to)) continue;
        // one after the other they could all end up in one point, and leave a long bare stretch behind
        if (w.at[size_t(x.a)].size() + w.at[size_t(to)].size() > 13) continue;
        bool wide = false;
        for (auto& [q, line] : w.along[size_t(x.a)]) wide |= q != to && dist(q, to) > 1.8 * double(w.h[size_t(x.a)]);
        if (wide) continue;
        for (auto& [q, line] : w.along[size_t(x.a)]) moved[size_t(q)] = 1;
        w.round(x.a, [&](int q) { moved[size_t(q)] = 1; });
        w.fold(x.a, to), ++done;
      }
      if (!done) break;
    }
    shorter();
  }
  // sides turned where the triangles then make squarer faces
  auto shape = [&](int x, int y, int z) {
    const Vec3 &A = w.p[size_t(x)], &B = w.p[size_t(y)], &C = w.p[size_t(z)];
    // best is a square's half: angles 90, 45, 45
    double c[3] = {angleBetween(B - A, C - A), angleBetween(A - B, C - B), angleBetween(A - C, B - C)};
    std::sort(c, c + 3);
    return std::abs(c[2] - 90) + 0.5 * std::abs(c[0] - 45);
  };
  // one triangle alone beside a line that runs straight on, with the sides v-a and v-b along it
  auto alone = [&](int v, int a, int b) { return w.foldAt(v, a) >= 0 && w.foldAt(v, b) >= 0 && (!w.corner[size_t(v)] || angleBetween(w.p[size_t(a)] - w.p[size_t(v)], w.p[size_t(b)] - w.p[size_t(v)]) > kFlat); };
  // a point where very many meet, as the tips of fingers and claws like to have, is as bad: patches
  // that are thin wedges there do not come round it without folding
  auto crowd = [&](int v, int more) { return 30.0 * std::max(0, int(w.at[size_t(v)].size()) + more - 7); };
  for (int pass = 0; pass < 8; ++pass) {
    int done = 0;
    for (int k = 0; k < int(w.t.size()); ++k)
      for (int i = 0; i < 3; ++i) {
        if (w.t[size_t(k)][0] < 0) break;
        const int x = w.t[size_t(k)][size_t(i)], y = w.t[size_t(k)][size_t((i + 1) % 3)];
        int c, d, f, g;
        if (x > y || !w.mayTurn(x, y, c, d, f, g)) continue;
        const double before = shape(x, y, c) + shape(y, x, d) + crowd(x, 0) + crowd(y, 0) + crowd(c, 0) + crowd(d, 0);
        const double after = shape(c, x, d) + shape(d, y, c) + crowd(x, -1) + crowd(y, -1) + crowd(c, 1) + crowd(d, 1);
        if (alone(x, c, d) || alone(y, c, d)) continue;
        if (after > before - 12 && !alone(c, x, y) && !alone(d, x, y)) continue;
        const Vec3 nn = (w.raw(f) + w.raw(g)).normalized();
        const Vec3 m1 = (w.p[size_t(x)] - w.p[size_t(c)]).cross(w.p[size_t(d)] - w.p[size_t(c)]), m2 = (w.p[size_t(y)] - w.p[size_t(d)]).cross(w.p[size_t(c)] - w.p[size_t(d)]);
        if (m1.dot(nn) < 0.5 * m1.length() || m2.dot(nn) < 0.5 * m2.length()) continue;
        w.turn(x, y, c, d, f, g);
        ++done;
      }
    if (!done) break;
  }

  // ---- 5. pairs of triangles
  std::vector<int> now;
  std::vector<Vec3> crossOf = a.q, normalOf = a.n;
  w.pack(&now);
  {
    std::vector<Vec3> q(w.p.size()), m(w.p.size());
    for (size_t v = 0; v < n; ++v) q[size_t(now[v])] = a.q[v], m[size_t(now[v])] += a.n[v];
    for (auto& x : m) x = x.normalized();
    crossOf.swap(q), normalOf.swap(m);
  }
  const int nt = int(w.t.size());
  struct Pair {
    double off;
    int f, g;
    std::array<int, 4> q;
  };
  std::vector<Pair> pairs;
  std::vector<std::vector<int>> of(size_t(nt), std::vector<int>{});
  for (int f = 0; f < nt; ++f)
    for (int i = 0; i < 3; ++i) {
      const int x = w.t[size_t(f)][size_t(i)], y = w.t[size_t(f)][size_t((i + 1) % 3)], z = w.t[size_t(f)][size_t((i + 2) % 3)];
      int k[2], c;
      w.both(x, y, k, c);
      if (c != 2 || w.foldAt(x, y) >= 0) continue;
      const int g = k[0] == f ? k[1] : k[0];
      if (g < f) continue;
      const int d = w.third(g, x, y);
      if (d == z) continue;
      const double off = cornerOff(w.p[size_t(z)], w.p[size_t(x)], w.p[size_t(d)], w.p[size_t(y)]);
      const double bend = angleBetween(w.raw(f), w.raw(g));
      if (off > 78 || bend > 70 || alone(x, z, d) || alone(y, z, d)) continue;
      of[size_t(f)].push_back(int(pairs.size())), of[size_t(g)].push_back(int(pairs.size()));
      pairs.push_back({off + bend * 0.3, f, g, {z, x, d, y}});
    }
  std::vector<int> order(pairs.size()), mate(size_t(nt), -1);  // mate: the pair a triangle is in
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(), [&](int x, int y) { return pairs[size_t(x)].off != pairs[size_t(y)].off ? pairs[size_t(x)].off < pairs[size_t(y)].off : x < y; });
  for (int i : order) {
    const Pair& p = pairs[size_t(i)];
    if (mate[size_t(p.f)] < 0 && mate[size_t(p.g)] < 0 && p.off < 60) mate[size_t(p.f)] = mate[size_t(p.g)] = i;
  }
  // Triangles left over find each other by changing partners along a path.
  for (int reach : {4, 10, 24}) {
    for (int f0 = 0; f0 < nt; ++f0) {
      if (mate[size_t(f0)] >= 0) continue;
      std::unordered_map<int, int> came;  // triangle -> the pair that led to it (from outside)
      std::queue<std::pair<int, int>> todo;
      todo.push({f0, 0});
      came[f0] = -1;
      int found = -1;
      while (!todo.empty() && found < 0) {
        const auto [f, far] = todo.front();
        todo.pop();
        for (int i : of[size_t(f)]) {
          if (i == mate[size_t(f)]) continue;
          const int g = pairs[size_t(i)].f == f ? pairs[size_t(i)].g : pairs[size_t(i)].f;
          if (came.count(g)) continue;
          if (mate[size_t(g)] < 0) {
            came[g] = i, found = g;
            break;
          }
          const Pair& m = pairs[size_t(mate[size_t(g)])];
          const int h = m.f == g ? m.g : m.f;
          if (came.count(h) || far + 1 > reach) continue;
          came[g] = i, came[h] = mate[size_t(g)];
          todo.push({h, far + 1});
        }
      }
      if (found < 0) continue;
      // back along the path, partners change
      int g = found;
      while (true) {
        const int i = came[g];
        const Pair& p = pairs[size_t(i)];
        const int f = p.f == g ? p.g : p.f;
        const int before = mate[size_t(f)];
        mate[size_t(f)] = mate[size_t(g)] = i;
        if (f == f0) break;
        const Pair& b = pairs[size_t(before)];
        g = b.f == f ? b.g : b.f;
      }
    }
  }
  std::vector<std::vector<int>> faces;
  std::vector<std::vector<int>> trisOf;
  std::vector<char> done(size_t(nt), 0);
  int odd = 0;
  for (int f = 0; f < nt; ++f) {
    if (done[size_t(f)]) continue;
    done[size_t(f)] = 1;
    if (mate[size_t(f)] < 0) {
      faces.push_back({w.t[size_t(f)].begin(), w.t[size_t(f)].end()}), trisOf.push_back({f}), ++odd;
      continue;
    }
    const Pair& p = pairs[size_t(mate[size_t(f)])];
    done[size_t(p.f)] = done[size_t(p.g)] = 1;
    faces.push_back({p.q.begin(), p.q.end()}), trisOf.push_back({p.f, p.g});
  }

  // ---- every face into four-sided patches from its middle
  out.v = w.p, out.corner = w.corner;
  std::vector<Vec3> facing = normalOf;
  std::unordered_map<std::uint64_t, int> mids;
  auto middle = [&](int x, int y) {
    auto [it, fresh] = mids.try_emplace(edgeKey(x, y), int(out.v.size()));
    if (fresh) {
      const Vec3 m = (w.p[size_t(x)] + w.p[size_t(y)]) * 0.5, nn = (normalOf[size_t(x)] + normalOf[size_t(y)]).normalized();
      const int line = w.foldAt(x, y);
      Vec3 at = m;
      if (line >= 0) lines.nearest(m, line, at), out.fold[edgeKey(x, it->second)] = line, out.fold[edgeKey(it->second, y)] = line;
      else at = on.nearest(m, nn);
      out.v.push_back(at), out.corner.push_back(0), facing.push_back(nn);
    }
    return it->second;
  };
  out.place = place, out.spot.resize(n);
  for (size_t face = 0; face < faces.size(); ++face) {
    const auto& f = faces[face];
    Vec3 c, nn;
    for (int v : f) c += w.p[size_t(v)] / double(f.size()), nn += normalOf[size_t(v)];
    const size_t m = f.size();
    std::vector<int> side_;
    for (size_t k = 0; k < m; ++k) side_.push_back(middle(f[k], f[(k + 1) % m]));
    const int mid = int(out.v.size());
    out.v.push_back(on.nearest(c, nn.normalized())), out.corner.push_back(0), facing.push_back(nn.normalized());
    const int first = int(out.f.size());
    for (size_t k = 0; k < m; ++k) out.f.push_back({f[k], side_[k], mid, side_[(k + m - 1) % m]});
    // what its triangles hold: the face laid out as a square, or as a triangle of equal sides
    for (int k : trisOf[face])
      for (auto& h : w.held[size_t(k)]) {
        double x = 0, y = 0;
        for (int j = 0; j < 3; ++j)
          for (size_t i = 0; i < m; ++i)
            if (f[i] == w.t[size_t(k)][size_t(j)]) {
              if (m == 4) x += h.b[j] * (i == 1 || i == 2), y += h.b[j] * (i >= 2);
              else x += h.b[j] * (i == 0 ? 0 : i == 1 ? 1 : 0.5), y += h.b[j] * (i == 2 ? 0.8660254 : 0);
            }
        Quads::Spot& s = out.spot[size_t(h.point)];
        if (m == 4) {
          // the quarter it is in, seen from that quarter's own corner
          const int q = y < 0.5 ? (x < 0.5 ? 0 : 1) : (x < 0.5 ? 3 : 2);
          const double a = q == 0 ? x : q == 1 ? y : q == 2 ? 1 - x : 1 - y, b = q == 0 ? y : q == 1 ? 1 - x : q == 2 ? 1 - y : x;
          s = {first + q, float(std::clamp(2 * a, 0.0, 1.0)), float(std::clamp(2 * b, 0.0, 1.0))};
        } else {
          double b[3];
          b[2] = y / 0.8660254, b[1] = x - 0.5 * b[2], b[0] = 1 - b[1] - b[2];
          const int q = b[0] >= b[1] && b[0] >= b[2] ? 0 : b[1] >= b[2] ? 1 : 2;
          // in the quarter of corner q: how far towards the next corner and the one before
          const double next = std::max(b[(q + 1) % 3], 0.0), prev = std::max(b[(q + 2) % 3], 0.0), own = std::max(b[q], 1e-9);
          s = {first + q, float(std::clamp(next / own, 0.0, 1.0)), float(std::clamp(prev / own, 0.0, 1.0))};
        }
      }
  }
  if (progress) progress(std::to_string(out.f.size()) + " patches, " + std::to_string(odd) + " three-sided places");

  tidy(out, facing);
  thin(out, facing);

  // ---- the points slide until the patches are even
  std::vector<std::vector<int>> facesAt(out.v.size());
  for (int f = 0; f < int(out.f.size()); ++f)
    for (int v : out.f[size_t(f)]) facesAt[size_t(v)].push_back(f);
  std::vector<std::vector<std::pair<int, int>>> along(out.v.size());
  for (auto& [key, line] : out.fold) {
    const int x = int(key >> 32), y = int(key & 0xffffffffu);
    along[size_t(x)].push_back({y, line}), along[size_t(y)].push_back({x, line});
  }
  std::vector<std::vector<int>> beside(out.v.size());  // over sides that are no folds
  for (auto& q : out.f)
    for (int k = 0; k < 4; ++k) {
      const int x = q[size_t(k)], y = q[size_t((k + 1) % 4)];
      if (out.fold.count(edgeKey(x, y))) continue;
      if (std::find(beside[size_t(x)].begin(), beside[size_t(x)].end(), y) == beside[size_t(x)].end()) beside[size_t(x)].push_back(y), beside[size_t(y)].push_back(x);
    }
  for (int pass = 0; pass < 30; ++pass) {
    std::vector<Vec3> next = out.v;
    inParallel(out.v.size(), [&](size_t from, size_t to) {
      for (size_t v = from; v < to; ++v) {
        if (out.corner[v]) continue;
        const Vec3 here = out.v[v];
        if (along[v].size() == 2) {
          // to the middle between its neighbours on the line, and straight across from the point on
          // the other side where that is near, as on the wall of a plate
          const Vec3 &x = out.v[size_t(along[v][0].first)], &y = out.v[size_t(along[v][1].first)];
          Vec3 sum = (x + y) * 0.5;
          double all = 1;
          const double wide = (x - y).length() / 2;
          for (int q : beside[v]) {
            const double l = std::max((out.v[size_t(q)] - here).length(), 0.02 * wide);
            if (l > wide) continue;
            const double z = std::min((wide * wide) / (l * l) - 1, 20.0);
            sum += out.v[size_t(q)] * z, all += z;
          }
          lines.nearest(sum / all * 0.5 + here * 0.5, along[v][0].second, next[v]);
          continue;
        }
        if (!along[v].empty()) continue;
        Vec3 sum, nn;
        for (int f : facesAt[v]) {
          const auto& q = out.f[size_t(f)];
          sum += (out.v[size_t(q[0])] + out.v[size_t(q[1])] + out.v[size_t(q[2])] + out.v[size_t(q[3])]) * 0.25;
          nn += (out.v[size_t(q[2])] - out.v[size_t(q[0])]).cross(out.v[size_t(q[3])] - out.v[size_t(q[1])]);
        }
        nn = nn.normalized();
        if (nn.dot(facing[v]) < 0) nn = facing[v];
        Vec3 q = sum / double(facesAt[v].size());
        if (beside[v].size() == 4) {
          // the middle of a narrow strip: halfway between its two sides
          std::array<std::pair<double, int>, 4> l;
          for (size_t k = 0; k < 4; ++k) l[k] = {(out.v[size_t(beside[v][k])] - here).length(), beside[v][k]};
          std::sort(l.begin(), l.end());
          if (!along[size_t(l[0].second)].empty() && !along[size_t(l[1].second)].empty() && l[1].first < 0.5 * l[2].first) q = (out.v[size_t(l[0].second)] + out.v[size_t(l[1].second)]) * 0.5;
        }
        next[v] = on.nearest(here * 0.4 + (q - nn * nn.dot(q - here)) * 0.6, nn);
      }
    });
    out.v.swap(next);
  }
  keepSides(out, evenFolds);
  seat(out, a.n);
  return out;
}

}  // namespace ak::reverse
