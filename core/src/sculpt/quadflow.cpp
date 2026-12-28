// ZRemesher: four-sided faces that follow the form.
//
// A direction is found for every place so that it agrees with its neighbours up to quarter turns, runs
// along sharp edges and guides, and leans to the way the form bends. Then a grid with those directions is
// laid at every place and slid until neighbouring grids agree. Points that landed on the same grid corner
// are drawn together, which leaves the new faces. After W. Jakob and others, "Instant Field-Aligned
// Meshes" (2015), written from the paper. Drawing points together on the mesh itself, instead of building
// faces from the grid, keeps closed forms closed.
#include "lines.hpp"
#include "topo.hpp"

#include <cmath>
#include <numeric>

namespace ak::sculpt {
namespace {

V3 across(const V3& v, const V3& n) { return v - n * v.dot(n); }

// The nearest of the four directions of b (turned in its own plane) to one of those of a.
// ra, rb: the pair that agrees best.
void agree(const V3& a, const V3& na, const V3& b, const V3& nb, V3& ra, V3& rb) {
  const V3 A[2] = {a, na.cross(a)}, B[2] = {b, nb.cross(b)};
  float best = -1;
  int bi = 0, bj = 0;
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 2; ++j)
      if (const float d = std::abs(A[i].dot(B[j])); d > best) best = d, bi = i, bj = j;
  ra = A[bi], rb = A[bi].dot(B[bj]) < 0 ? -B[bj] : B[bj];
}

// One level of detail of the surface: places joined to their neighbours.
struct Level {
  std::vector<V3> v, n;
  std::vector<float> area;
  std::vector<int> start, to;        // neighbours of i: to[start[i]] .. to[start[i + 1] - 1]
  std::vector<float> weight;
  std::vector<V3> want;              // a direction asked for ...
  std::vector<float> wanted;         // ... and how strongly; 1 and more: it has to be that
  std::vector<std::uint8_t> kind;    // 0 free, 1 on a line, 2 a corner
  std::vector<int> parent;           // its place in the next coarser level
  std::vector<std::vector<int>> turn;  // places that are not neighbours, to be done side by side
  std::vector<V3> o, p;
  std::size_t size() const { return v.size(); }

  void colour() {
    std::vector<int> c(size(), -1);
    for (std::size_t i = 0; i < size(); ++i) {
      std::uint64_t used = 0;
      for (int k = start[i]; k < start[i + 1]; ++k)
        if (const int x = c[std::size_t(to[std::size_t(k)])]; x >= 0 && x < 64) used |= std::uint64_t(1) << x;
      int x = 0;
      while (x < 63 && ((used >> x) & 1)) ++x;
      c[i] = x;
      if (std::size_t(x) >= turn.size()) turn.resize(std::size_t(x) + 1);
      turn[std::size_t(x)].push_back(int(i));
    }
  }
  template <class F>
  void sweep(F&& f) const {
    for (auto& t : turn)
      parallelFor(t.size(), 500, [&](std::size_t a, std::size_t b) {
        for (std::size_t i = a; i < b; ++i) f(std::size_t(t[i]));
      });
  }
};

// Neighbours that look the same way are put together in pairs.
Level coarser(Level& l) {
  struct Pair {
    float score;
    int a, b;
  };
  std::vector<Pair> pairs;
  for (std::size_t i = 0; i < l.size(); ++i)
    for (int k = l.start[i]; k < l.start[i + 1]; ++k)
      if (const std::size_t j = std::size_t(l.to[std::size_t(k)]); j > i) {
        const float r = l.area[i] > l.area[j] ? l.area[i] / l.area[j] : l.area[j] / l.area[i];
        pairs.push_back({l.n[i].dot(l.n[j]) * r, int(i), int(j)});
      }
  std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.score != y.score ? x.score > y.score : x.a != y.a ? x.a < y.a : x.b < y.b; });
  Level c;
  l.parent.assign(l.size(), -1);
  auto add = [&](int a, int b) {
    const int id = int(c.v.size());
    const std::size_t A = std::size_t(a), B = std::size_t(b < 0 ? a : b);
    const float wa = l.area[A], wb = b < 0 ? 0 : l.area[B];
    // A place on a line speaks for the pair.
    const std::size_t lead = l.wanted[B] > l.wanted[A] ? B : A, other = lead == A ? B : A;
    const bool held = l.wanted[lead] >= 1 || l.kind[lead];
    V3 n = (l.n[A] * wa + l.n[B] * wb).normalized();
    if (n.length2() == 0) n = l.n[A];
    c.n.push_back(n);
    c.v.push_back(l.kind[lead] ? l.v[lead] : l.kind[other] ? l.v[other] : (l.v[A] * wa + l.v[B] * wb) / (wa + wb));
    c.area.push_back(wa + wb);
    V3 w = l.want[lead];
    float s = l.wanted[lead];
    if (!held && b >= 0 && l.wanted[other] > 0) {
      V3 x, y;
      agree(l.want[lead], l.n[lead], l.want[other], l.n[other], x, y);
      w = x * (l.wanted[lead] * l.area[lead]) + y * (l.wanted[other] * l.area[other]);
      s = w.length() / (l.area[lead] + l.area[other]);
    }
    c.want.push_back(across(w, n).normalized()), c.wanted.push_back(s);
    c.kind.push_back(std::max(l.kind[A], l.kind[B]));
    l.parent[A] = id;
    if (b >= 0) l.parent[B] = id;
  };
  for (auto& p : pairs)
    if (l.parent[std::size_t(p.a)] < 0 && l.parent[std::size_t(p.b)] < 0) add(p.a, p.b);
  for (std::size_t i = 0; i < l.size(); ++i)
    if (l.parent[i] < 0) add(int(i), -1);
  // Joins between the pairs, added up.
  std::vector<std::pair<std::uint64_t, float>> joins;
  for (std::size_t i = 0; i < l.size(); ++i)
    for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
      const int a = l.parent[i], b = l.parent[std::size_t(l.to[std::size_t(k)])];
      if (a != b) joins.push_back({(std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b), l.weight[std::size_t(k)]});
    }
  std::sort(joins.begin(), joins.end());
  c.start.assign(c.size() + 1, 0);
  for (std::size_t i = 0; i < joins.size();) {
    std::size_t j = i;
    float w = 0;
    for (; j < joins.size() && joins[j].first == joins[i].first; ++j) w += joins[j].second;
    c.to.push_back(int(joins[i].first & 0xffffffffu)), c.weight.push_back(w);
    ++c.start[std::size_t(joins[i].first >> 32) + 1];
    i = j;
  }
  for (std::size_t i = 0; i < c.size(); ++i) c.start[i + 1] += c.start[i];
  return c;
}

void directions(Level& l, int rounds) {
  for (int r = 0; r < rounds; ++r)
    l.sweep([&](std::size_t i) {
      if (l.wanted[i] >= 1) {
        l.o[i] = l.want[i];
        return;
      }
      const V3 n = l.n[i];
      V3 sum = l.o[i];
      float total = 0;
      for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
        const std::size_t j = std::size_t(l.to[std::size_t(k)]);
        const float w = l.weight[std::size_t(k)];
        if (w == 0) continue;
        V3 a, b;
        agree(sum, n, l.o[j], l.n[j], a, b);
        sum = across(a * total + b * w, n).normalized();
        total += w;
        if (sum.length2() == 0) sum = l.o[i];
      }
      if (l.wanted[i] > 0) {
        V3 a, b;
        agree(sum, n, l.want[i], n, a, b);
        sum = across(a + b * l.wanted[i], n).normalized();
      }
      if (sum.length2() > 0) l.o[i] = sum;
    });
}

V3 nearestCorner(const V3& p, const V3& o, const V3& q, const V3& at, float s) {  // of the grid through p
  const V3 d = at - p;
  return p + o * (std::round(d.dot(o) / s) * s) + q * (std::round(d.dot(q) / s) * s);
}
V3 cornerBelow(const V3& p, const V3& o, const V3& q, const V3& at, float s) {
  const V3 d = at - p;
  return p + o * (std::floor(d.dot(o) / s) * s) + q * (std::floor(d.dot(q) / s) * s);
}

// The corners of two neighbouring grids that lie nearest to each other, looked for between the two places.
void meet(const V3& v0, const V3& n0, const V3& o0, const V3& p0, float s0, const V3& v1, const V3& n1, const V3& o1, const V3& p1, float s1, V3& a, V3& b) {
  const V3 d = v1 - v0, q0 = n0.cross(o0), q1 = n1.cross(o1);
  const float c = n0.dot(n1), x = n0.dot(d) / 2, y = -n1.dot(d) / 2, div = 1 / (1 - c * c + 1e-4f);
  const V3 mid = (v0 + v1) * 0.5f - n0 * ((x - c * y) * div) - n1 * ((y - c * x) * div);
  const V3 b0 = cornerBelow(p0, o0, q0, mid, s0), b1 = cornerBelow(p1, o1, q1, mid, s1);
  float best = 1e30f;
  for (int i = 0; i < 4; ++i) {
    const V3 c0 = b0 + (o0 * float(i & 1) + q0 * float(i >> 1)) * s0;
    for (int j = 0; j < 4; ++j) {
      const V3 c1 = b1 + (o1 * float(j & 1) + q1 * float(j >> 1)) * s1;
      if (const float e = (c0 - c1).length2(); e < best) best = e, a = c0, b = c1;
    }
  }
}

void positions(Level& l, float s, int rounds) {
  for (int r = 0; r < rounds; ++r)
    l.sweep([&](std::size_t i) {
      if (l.kind[i] == 2) {
        l.p[i] = l.v[i];
        return;
      }
      const V3 n = l.n[i], v = l.v[i], o = l.o[i], q = n.cross(o);
      V3 sum = l.p[i];
      float total = 0;
      for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
        const std::size_t j = std::size_t(l.to[std::size_t(k)]);
        float w = l.weight[std::size_t(k)];
        if (l.kind[i] == 1 && !l.kind[j]) w *= 0.05f;  // along a line its own places count
        V3 a, b;
        meet(v, n, o, sum, s, l.v[j], l.n[j], l.o[j], l.p[j], s, a, b);
        sum = (a * total + b * w) / (total + w);
        total += w;
        sum -= n * n.dot(sum - v);
      }
      if (l.kind[i] == 1) sum = v + l.want[i] * (sum - v).dot(l.want[i]);
      l.p[i] = nearestCorner(sum, o, q, v, s);
    });
}

// How the surface bends at each point: the direction along which it bends most evenly, and how much
// more it bends one way than the other, over about `reach`.
void bending(const TriMesh& m, const Level& l, float s, std::vector<V3>& way, std::vector<float>& strength) {
  struct Form {
    float xx = 0, xy = 0, yy = 0;  // in the frame u, w of the point
  };
  const std::size_t n = m.v.size();
  std::vector<V3> u(n), w(n);
  std::vector<Form> f(n), g(n);
  parallelFor(n, 5000, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      const V3 N = l.n[i];
      u[i] = across(std::abs(N.x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0}, N).normalized(), w[i] = N.cross(u[i]);
      // Least squares: the change of the normal along each side.
      float a = 0, b = 0, c = 0, r[4] = {0, 0, 0, 0};
      for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
        const std::size_t j = std::size_t(l.to[std::size_t(k)]);
        const V3 d = l.v[j] - l.v[i], e = l.n[j] - N;
        const float x = d.dot(u[i]), y = d.dot(w[i]), ex = e.dot(u[i]), ey = e.dot(w[i]);
        a += x * x, b += x * y, c += y * y;
        r[0] += ex * x, r[1] += ex * y, r[2] += ey * x, r[3] += ey * y;
      }
      const float det = a * c - b * b;
      if (std::abs(det) < 1e-12f * (a + c) * (a + c) || det == 0) continue;
      const float xx = (r[0] * c - r[1] * b) / det, xy = (r[1] * a - r[0] * b) / det, yx = (r[2] * c - r[3] * b) / det, yy = (r[3] * a - r[2] * b) / det;
      f[i] = {xx, (xy + yx) / 2, yy};
    }
  });
  // Evened out over a few rings, each neighbour's form turned into this point's frame.
  for (int round = 0; round < 6; ++round) {
    parallelFor(n, 5000, [&](std::size_t from, std::size_t to) {
      for (std::size_t i = from; i < to; ++i) {
        Form sum = f[i];
        float total = 1;
        for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
          const std::size_t j = std::size_t(l.to[std::size_t(k)]);
          if (l.n[i].dot(l.n[j]) < 0.7f) continue;
          const V3 a = across(u[i], l.n[j]).normalized(), b = l.n[j].cross(a);
          const float ax = a.dot(u[j]), ay = a.dot(w[j]), bx = b.dot(u[j]), by = b.dot(w[j]);
          sum.xx += ax * ax * f[j].xx + 2 * ax * ay * f[j].xy + ay * ay * f[j].yy;
          sum.xy += ax * bx * f[j].xx + (ax * by + ay * bx) * f[j].xy + ay * by * f[j].yy;
          sum.yy += bx * bx * f[j].xx + 2 * bx * by * f[j].xy + by * by * f[j].yy;
          total += 1;
        }
        g[i] = {sum.xx / total, sum.xy / total, sum.yy / total};
      }
    });
    std::swap(f, g);
  }
  way.assign(n, {}), strength.assign(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    const float d = std::hypot((f[i].xx - f[i].yy) / 2, f[i].xy), t = 0.5f * std::atan2(2 * f[i].xy, f[i].xx - f[i].yy);
    way[i] = u[i] * std::cos(t) + w[i] * std::sin(t);
    strength[i] = std::min(d * s, 0.6f);  // one face long, the two ways bend apart by this much
  }
}

}  // namespace

namespace {

// A mesh of faces with three or four corners.
struct Polys {
  std::vector<V3> v;
  std::vector<std::array<int, 4>> f;    // the last is -1 on a triangle
  std::vector<std::uint16_t> group;
  std::vector<std::uint8_t> line;       // per face, a bit for each side on a kept line
};

// Points on the same grid corner drawn together; then triangles joined in pairs across the grid's diagonals.
Polys drawTogether(const TriMesh& m, const Level& l, float s) {
  Topo tp;
  tp.load(m);
  tp.v = l.p;
  std::vector<V3> o = l.o, n = l.n;
  std::vector<std::uint8_t> kind = l.kind;
  std::vector<float> many(m.v.size(), 1);
  auto steps = [&](int a, int b, int& x, int& y) {
    V3 r, t;
    agree(o[std::size_t(a)], n[std::size_t(a)], o[std::size_t(b)], n[std::size_t(b)], r, t);
    const V3 N = (n[std::size_t(a)] + n[std::size_t(b)]).normalized(), X = across(r + t, N).normalized(), Y = N.cross(X), d = tp.v[std::size_t(b)] - tp.v[std::size_t(a)];
    x = int(std::abs(std::round(d.dot(X) / s))), y = int(std::abs(std::round(d.dot(Y) / s)));
    return std::max(std::abs(d.dot(X)), std::abs(d.dot(Y))) / s;
  };
  auto onLine = [&](int a, int b) {
    int on[2];
    return tp.creasedEdge(a, b) || tp.facesOn(a, b, on) == 1;
  };
  struct Cand {
    float d;
    int a, b;
  };
  for (int pass = 0; pass < 12; ++pass) {
    std::vector<Cand> close;
    for (std::size_t f = 0; f < tp.t.size(); ++f) {
      if (!tp.alive(int(f))) continue;
      for (int k = 0; k < 3; ++k) {
        const int a = tp.t[f][k], b = tp.t[f][(k + 1) % 3];
        int x, y, on[2];
        if (a > b && tp.facesOn(a, b, on) == 2) continue;
        steps(a, b, x, y);
        if (x == 0 && y == 0) close.push_back({(tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length(), a, b});
      }
    }
    std::sort(close.begin(), close.end(), [](const Cand& x, const Cand& y) { return x.d != y.d ? x.d < y.d : x.a != y.a ? x.a < y.a : x.b < y.b; });
    std::size_t did = 0;
    for (auto [d, a, b] : close) {
      int on[2], x, y;
      if (!tp.fan(a).size() || !tp.fan(b).size() || !tp.facesOn(a, b, on)) continue;
      steps(a, b, x, y);
      if (x || y) continue;
      if (kind[std::size_t(b)] > kind[std::size_t(a)]) std::swap(a, b);
      if (kind[std::size_t(b)] == 2) continue;                                  // two corners stay two
      if (kind[std::size_t(b)] == 1 && !onLine(a, b)) continue;                 // two lines stay apart
      if (!tp.linked(a, b)) continue;
      const float wa = many[std::size_t(a)], wb = many[std::size_t(b)];
      const V3 at = kind[std::size_t(a)] > kind[std::size_t(b)] ? tp.v[std::size_t(a)] : (tp.v[std::size_t(a)] * wa + tp.v[std::size_t(b)] * wb) / (wa + wb);
      V3 r, t;
      agree(o[std::size_t(a)], n[std::size_t(a)], o[std::size_t(b)], n[std::size_t(b)], r, t);
      const V3 N = (n[std::size_t(a)] * wa + n[std::size_t(b)] * wb).normalized();
      if (N.length2() > 0) n[std::size_t(a)] = N;
      if (kind[std::size_t(a)] == kind[std::size_t(b)]) {
        const V3 O = across(r * wa + t * wb, n[std::size_t(a)]).normalized();
        if (O.length2() > 0) o[std::size_t(a)] = O;
      }
      many[std::size_t(a)] += wb;
      tp.collapse(a, b, at);
      ++did;
    }
    if (!did) break;
  }
  // Sides turned where that takes away a longer step than it makes.
  for (int pass = 0; pass < 6; ++pass) {
    std::size_t did = 0;
    for (std::size_t f = 0; f < tp.t.size(); ++f) {
      if (!tp.alive(int(f))) continue;
      for (int k = 0; k < 3; ++k) {
        const int a = tp.t[f][k], b = tp.t[f][(k + 1) % 3];
        int on[2];
        if (tp.facesOn(a, b, on) != 2 || onLine(a, b) || tp.group[std::size_t(on[0])] != tp.group[std::size_t(on[1])]) continue;
        const int c = third(tp.t[std::size_t(on[0])], a, b), d = third(tp.t[std::size_t(on[1])], a, b);
        int x, y, z, w;
        steps(a, b, x, y), steps(c, d, z, w);
        if (x * x + y * y <= z * z + w * w || z + w == 0) continue;
        if (tp.flip(a, b)) {
          ++did;
          break;
        }
      }
    }
    if (!did) break;
  }

  // Which sides are diagonals of the grid: those go, best squares first.
  struct Join {
    float cost;
    int f, g;
  };
  std::vector<Join> joins;
  auto cost = [&](int a, int d, int b, int c) {
    const V3 q[4] = {tp.v[std::size_t(a)], tp.v[std::size_t(d)], tp.v[std::size_t(b)], tp.v[std::size_t(c)]};
    float worst = 0;
    for (int k = 0; k < 4; ++k) {
      const V3 e = (q[(k + 1) % 4] - q[k]).normalized(), g = (q[(k + 3) % 4] - q[k]).normalized();
      worst = std::max(worst, std::abs(e.dot(g)));
      if (e.length2() == 0 || g.length2() == 0) worst = 1;
    }
    return worst;
  };
  for (std::size_t f = 0; f < tp.t.size(); ++f) {
    if (!tp.alive(int(f))) continue;
    for (int k = 0; k < 3; ++k) {
      const int a = tp.t[f][k], b = tp.t[f][(k + 1) % 3];
      int on[2], x, y;
      if (tp.facesOn(a, b, on) != 2) continue;
      const int g = on[0] == int(f) ? on[1] : on[0];
      if (std::size_t(g) < f || onLine(a, b) || tp.group[f] != tp.group[std::size_t(g)]) continue;
      const int c = third(tp.t[f], a, b), d = third(tp.t[std::size_t(g)], a, b);
      if (c == d) continue;
      steps(a, b, x, y);
      const float q = cost(a, d, b, c) + (x == 1 && y == 1 ? 0.0f : 1.0f) + std::max(0.0f, 0.7f - tp.normal(int(f)).normalized().dot(tp.normal(g).normalized()));
      if (q < 1.8f) joins.push_back({q, int(f), g});
    }
  }
  std::sort(joins.begin(), joins.end(), [](const Join& x, const Join& y) { return x.cost != y.cost ? x.cost < y.cost : x.f < y.f; });
  std::vector<int> mate(tp.t.size(), -1);
  for (auto& j : joins)
    if (mate[std::size_t(j.f)] < 0 && mate[std::size_t(j.g)] < 0) mate[std::size_t(j.f)] = j.g, mate[std::size_t(j.g)] = j.f;

  Polys out;
  std::vector<int> now(tp.v.size(), -1);
  auto id = [&](int p) {
    if (now[std::size_t(p)] < 0) now[std::size_t(p)] = int(out.v.size()), out.v.push_back(tp.v[std::size_t(p)]);
    return now[std::size_t(p)];
  };
  for (std::size_t f = 0; f < tp.t.size(); ++f) {
    if (!tp.alive(int(f)) || (mate[f] >= 0 && std::size_t(mate[f]) < f)) continue;
    const Tri t = tp.t[f];
    std::array<int, 4> c{t[0], t[1], t[2], -1};
    if (mate[f] >= 0)
      for (int k = 0; k < 3; ++k)
        if (runs(tp.t[std::size_t(mate[f])], t[(k + 1) % 3], t[k])) c = {t[k], third(tp.t[std::size_t(mate[f])], t[k], t[(k + 1) % 3]), t[(k + 1) % 3], t[(k + 2) % 3]};
    const int sides = c[3] < 0 ? 3 : 4;
    int bits = 0;
    for (int k = 0; k < sides; ++k)
      if (onLine(c[std::size_t(k)], c[std::size_t((k + 1) % sides)])) bits |= 1 << k;
    for (int k = 0; k < sides; ++k) c[std::size_t(k)] = id(c[std::size_t(k)]);
    out.f.push_back(c), out.group.push_back(tp.group[f]), out.line.push_back(std::uint8_t(bits));
  }
  return out;
}

// Every face into as many four-sided ones as it has corners.
Polys allQuads(const Polys& m) {
  Polys out;
  out.v = m.v;
  IntMap mids(m.f.size() * 2);
  auto mid = [&](int a, int b) {
    int& k = mids.at(edgeKey(a, b), -1);
    if (k < 0) k = int(out.v.size()), out.v.push_back((m.v[std::size_t(a)] + m.v[std::size_t(b)]) * 0.5f);
    return k;
  };
  for (std::size_t i = 0; i < m.f.size(); ++i) {
    const auto& c = m.f[i];
    const int sides = c[3] < 0 ? 3 : 4;
    V3 centre;
    for (int k = 0; k < sides; ++k) centre += m.v[std::size_t(c[std::size_t(k)])];
    const int o = int(out.v.size());
    out.v.push_back(centre / float(sides));
    for (int k = 0; k < sides; ++k) {
      const int a = c[std::size_t(k)], b = c[std::size_t((k + 1) % sides)], z = c[std::size_t((k + sides - 1) % sides)];
      out.f.push_back({a, mid(a, b), o, mid(z, a)});
      out.group.push_back(m.group[i]);
      out.line.push_back(std::uint8_t(((m.line[i] >> k) & 1) | (((m.line[i] >> ((k + sides - 1) % sides)) & 1) << 3)));
    }
  }
  return out;
}

// Points slide to even the faces out and go back onto the form; those on lines stay on their line.
void settle(Polys& m, const Surface& form, const KeptLines& lines, float s, int rounds) {
  const std::size_t n = m.v.size();
  std::vector<std::vector<int>> next(n), along(n);
  for (std::size_t i = 0; i < m.f.size(); ++i)
    for (int k = 0; k < 4; ++k) {
      const int a = m.f[i][std::size_t(k)], b = m.f[i][std::size_t((k + 1) % 4)];
      auto put = [](std::vector<int>& l, int x) {
        if (std::find(l.begin(), l.end(), x) == l.end()) l.push_back(x);
      };
      put(next[std::size_t(a)], b), put(next[std::size_t(b)], a);
      if ((m.line[i] >> k) & 1) put(along[std::size_t(a)], b), put(along[std::size_t(b)], a);
    }
  std::vector<std::uint8_t> kind(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    if (along[i].empty()) continue;
    kind[i] = 1;
    if (along[i].size() != 2) kind[i] = 2;
    else if ((m.v[std::size_t(along[i][0])] - m.v[i]).normalized().dot((m.v[std::size_t(along[i][1])] - m.v[i]).normalized()) > -0.76f) kind[i] = 2;
  }
  for (int r = 0; r < rounds; ++r) {
    std::vector<V3> normal(n);
    for (auto& f : m.f) {
      const V3 c = (m.v[std::size_t(f[2])] - m.v[std::size_t(f[0])]).cross(m.v[std::size_t(f[3])] - m.v[std::size_t(f[1])]);
      for (int k : f) normal[std::size_t(k)] += c;
    }
    std::vector<V3> to = m.v;
    parallelFor(n, 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        V3 q = m.v[i];
        if (kind[i] == 2) {
          const auto l = lines.nearest(q);
          if (l.seg >= 0) q = l.point;
        } else if (kind[i] == 1) {
          q = q * 0.5f + (m.v[std::size_t(along[i][0])] + m.v[std::size_t(along[i][1])]) * 0.25f;
          const auto l = lines.nearest(q);
          if (l.seg >= 0) q = l.point;
        } else {
          V3 sum;
          for (int k : next[i]) sum += m.v[std::size_t(k)];
          const V3 N = normal[i].normalized();
          q += across(sum / float(next[i].size()) - q, N) * 0.6f;
          const auto at = N.length2() > 0 ? form.nearestFacing(q, N, 0.1f, s * s * 4) : form.nearest(q);
          if (at.tri >= 0) q = at.point;
        }
        to[i] = q;
      }
    });
    m.v = std::move(to);
  }
}

}  // namespace

TriMesh quadFlow(const TriMesh& source, const RemeshOptions& opt, const Progress& progress) {
  auto step = [&](float f) { return !progress || progress(f); };
  TriMesh src = source;
  src.mate.clear();
  cleanUp(src);
  if (src.t.empty()) return source;
  const double whole = area(src);
  // Solved with faces of twice the size, each of which is then made into four.
  const float s = opt.edge > 0 ? opt.edge * 2 : float(std::sqrt(whole / double(std::max<std::size_t>(opt.target, 8)) * 2)) * 2;
  if (!(s > 0)) return source;
  const Surface form(src);
  EdgeRules rules;
  rules.angle = opt.sharpAngle;
  const KeptLines lines(src, form, rules, s * 0.5f);
  // The lines are marked on the mesh, so that they are carried through what follows.
  TriMesh marked = src;
  marked.crease.assign(src.t.size(), 0);
  {
    IntMap on(lines.seg.size() * 2 + 16);
    for (auto& g : lines.seg)
      if (!g.rim) on.at(edgeKey(g.va, g.vb), 1);
    for (std::size_t i = 0; i < src.t.size(); ++i)
      for (int k = 0; k < 3; ++k)
        if (on.find(edgeKey(src.t[i][k], src.t[i][(k + 1) % 3]))) marked.crease[i] |= std::uint8_t(1 << k);
  }
  if (!step(0.05f)) return source;
  RemeshOptions even;
  even.edge = s / 3.2f, even.rounds = 4, even.quads = false, even.sharpAngle = 180;
  TriMesh m = remesh(marked, even);
  if (!step(0.45f)) return source;
  if (m.crease.empty()) m.crease.assign(m.t.size(), 0);

  std::vector<Level> levels(1);
  {
    Level& l = levels[0];
    const std::size_t n = m.v.size();
    const Adjacency at(m);
    l.v = m.v, l.n = vertexNormals(m), l.area.assign(n, 0);
    for (std::size_t i = 0; i < m.t.size(); ++i)
      for (int k : m.t[i]) l.area[std::size_t(k)] += faceVector(m, int(i)).length() / 6;
    for (float& a : l.area) a = std::max(a, 1e-12f * s * s);
    l.start.assign(n + 1, 0);
    l.want.assign(n, {}), l.wanted.assign(n, 0), l.kind.assign(n, 0);
    std::vector<int> ring;
    std::vector<std::vector<int>> along(n);
    for (std::size_t i = 0; i < n; ++i) {
      ring.clear();
      for (const int* f = at.begin(int(i)); f != at.end(int(i)); ++f)
        for (int k : m.t[std::size_t(*f)])
          if (k != int(i)) ring.push_back(k);
      std::sort(ring.begin(), ring.end());
      for (std::size_t k = 0; k < ring.size();) {
        std::size_t j = k;
        while (j < ring.size() && ring[j] == ring[k]) ++j;
        bool line = j - k == 1;  // an open side
        for (const int* f = at.begin(int(i)); f != at.end(int(i)) && !line; ++f)
          for (int c = 0; c < 3; ++c)
            if (m.creased(std::size_t(*f), c) && (runs(m.t[std::size_t(*f)], int(i), ring[k]) || runs(m.t[std::size_t(*f)], ring[k], int(i)))) {
              const Tri& t = m.t[std::size_t(*f)];
              line = line || (t[c] == int(i) && t[(c + 1) % 3] == ring[k]) || (t[c] == ring[k] && t[(c + 1) % 3] == int(i));
            }
        if (!line) {  // between two groups
          int g = -1;
          for (const int* f = at.begin(int(i)); f != at.end(int(i)); ++f)
            if (holds(m.t[std::size_t(*f)], ring[k])) {
              line = line || (g >= 0 && g != m.groupAt(std::size_t(*f)));
              g = m.groupAt(std::size_t(*f));
            }
        }
        if (line) along[i].push_back(ring[k]);
        l.to.push_back(ring[k]), l.weight.push_back(1);
        k = j;
      }
      l.start[i + 1] = int(l.to.size());
    }
    // Lines between two groups are lines like the creased ones from here on.
    for (std::size_t i = 0; i < m.t.size(); ++i)
      for (int k = 0; k < 3; ++k) {
        const auto& a = along[std::size_t(m.t[i][k])];
        if (std::find(a.begin(), a.end(), m.t[i][(k + 1) % 3]) != a.end()) m.crease[i] |= std::uint8_t(1 << k);
      }
    // Which way a line runs is judged over about a third of a face, so that roughness is no corner.
    auto reach = [&](std::size_t i, int first) {
      int from = int(i), at2 = first;
      float gone = (m.v[std::size_t(first)] - m.v[i]).length();
      while (gone < s * 0.6f && along[std::size_t(at2)].size() == 2) {
        const int on = along[std::size_t(at2)][0] == from ? along[std::size_t(at2)][1] : along[std::size_t(at2)][0];
        if (on == int(i)) break;
        gone += (m.v[std::size_t(on)] - m.v[std::size_t(at2)]).length();
        from = at2, at2 = on;
      }
      return (m.v[std::size_t(at2)] - m.v[i]).normalized();
    };
    std::vector<float> bend(n, -1);
    for (std::size_t i = 0; i < n; ++i) {
      if (along[i].empty()) continue;
      l.kind[i] = 2;
      if (along[i].size() != 2) continue;
      const V3 a = reach(i, along[i][0]), b = reach(i, along[i][1]);
      bend[i] = a.dot(b);
      l.kind[i] = 1, l.want[i] = across(a - b, l.n[i]).normalized(), l.wanted[i] = 1;
    }
    for (std::size_t i = 0; i < n; ++i) {  // the sharpest place of a bend is its corner
      if (along[i].size() != 2 || bend[i] < -0.7f) continue;
      bool most = true;
      int from[2] = {int(i), int(i)}, at2[2] = {along[i][0], along[i][1]};
      for (int step2 = 0; step2 < 2; ++step2)
        for (int e = 0; e < 2; ++e) {
          const auto& a = along[std::size_t(at2[e])];
          if (a.size() != 2) continue;
          const float x = bend[std::size_t(at2[e])];
          most = most && (x < bend[i] || (x == bend[i] && std::size_t(at2[e]) > i));
          const int on = a[0] == from[e] ? a[1] : a[0];
          from[e] = at2[e], at2[e] = on;
        }
      if (most) l.kind[i] = 2, l.wanted[i] = 0;
    }
    std::vector<V3> way;
    std::vector<float> strength;
    bending(m, l, s, way, strength);
    for (std::size_t i = 0; i < n; ++i)
      if (!l.kind[i]) l.want[i] = way[i], l.wanted[i] = strength[i] * opt.followForm;
    // Guides: the places near a drawn line take its direction.
    for (auto& g : opt.guides)
      for (std::size_t k = 0; k + 1 < g.size(); ++k) {
        const V3 a = g[k], d = g[k + 1] - a;
        if (d.length2() == 0) continue;
        for (std::size_t i = 0; i < n; ++i) {
          if (l.kind[i]) continue;
          const float t = std::clamp((l.v[i] - a).dot(d) / d.length2(), 0.0f, 1.0f);
          if ((l.v[i] - a - d * t).length2() > s * s * 0.25f) continue;
          const V3 w = across(d, l.n[i]).normalized();
          if (w.length2() > 0) l.want[i] = w, l.wanted[i] = 1;
        }
      }
  }
  // Coarse to fine, first the directions and then the grids.
  while (levels.back().size() > 60 && levels.size() < 30) {
    Level c = coarser(levels.back());
    if (c.size() > levels.back().size() * 95 / 100) break;
    levels.push_back(std::move(c));
  }
  parallelFor(levels.size(), 1, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) levels[i].colour();
  });
  for (int part = 0; part < 2; ++part)
    for (std::size_t k = levels.size(); k-- > 0;) {
      Level& l = levels[k];
      auto& mine = part ? l.p : l.o;
      mine.resize(l.size());
      for (std::size_t i = 0; i < l.size(); ++i) {
        if (k + 1 == levels.size()) mine[i] = part ? l.v[i] : l.wanted[i] > 0 ? l.want[i] : across(std::abs(l.n[i].x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0}, l.n[i]).normalized();
        else mine[i] = (part ? levels[k + 1].p : levels[k + 1].o)[std::size_t(l.parent[i])];
        if (part) {
          mine[i] -= l.n[i] * l.n[i].dot(mine[i] - l.v[i]);
        } else {
          const V3 o = across(mine[i], l.n[i]).normalized();
          mine[i] = o.length2() > 0 ? o : across(std::abs(l.n[i].x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0}, l.n[i]).normalized();
        }
      }
      if (part) positions(l, s, 8);
      else directions(l, 8);
    }
  if (!step(0.7f)) return source;

  Polys big = drawTogether(m, levels[0], s);
  Polys small = allQuads(big);
  if (!step(0.8f)) return source;
  settle(small, form, lines, s, 12);
  if (!step(0.95f)) return source;

  TriMesh out;
  out.v = std::move(small.v);
  out.t.reserve(small.f.size() * 2), out.mate.reserve(small.f.size() * 2);
  for (std::size_t i = 0; i < small.f.size(); ++i) {
    const auto& q = small.f[i];
    const int at = int(out.t.size());
    const bool one = (out.v[std::size_t(q[0])] - out.v[std::size_t(q[2])]).length2() <= (out.v[std::size_t(q[1])] - out.v[std::size_t(q[3])]).length2();
    if (one) out.t.push_back({q[0], q[1], q[2]}), out.t.push_back({q[0], q[2], q[3]});
    else out.t.push_back({q[1], q[2], q[3]}), out.t.push_back({q[1], q[3], q[0]});
    out.mate.push_back(at + 1), out.mate.push_back(at);
    if (!src.group.empty()) out.group.push_back(small.group[i]), out.group.push_back(small.group[i]);
  }
  step(1);
  return out;
}

}  // namespace ak::sculpt
