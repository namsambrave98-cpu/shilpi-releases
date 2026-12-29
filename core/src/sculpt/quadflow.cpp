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
  std::vector<float> size;           // of the faces here
  std::vector<V3> want;              // a direction asked for ...
  std::vector<float> wanted;         // ... and how strongly; 1 and more: it has to be that
  std::vector<std::uint8_t> kind;    // 0 free, 1 on a line, 2 a corner
  std::vector<int> parent;           // its place in the next coarser level
  std::vector<std::vector<int>> turn;  // places that are not neighbours, to be done side by side
  std::vector<V3> o, p;
  std::size_t count() const { return v.size(); }

  void colour() {
    std::vector<int> c(count(), -1);
    for (std::size_t i = 0; i < count(); ++i) {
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
  for (std::size_t i = 0; i < l.count(); ++i)
    for (int k = l.start[i]; k < l.start[i + 1]; ++k)
      if (const std::size_t j = std::size_t(l.to[std::size_t(k)]); j > i) {
        const float r = l.area[i] > l.area[j] ? l.area[i] / l.area[j] : l.area[j] / l.area[i];
        pairs.push_back({l.n[i].dot(l.n[j]) * r, int(i), int(j)});
      }
  std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.score != y.score ? x.score > y.score : x.a != y.a ? x.a < y.a : x.b < y.b; });
  Level c;
  l.parent.assign(l.count(), -1);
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
    c.size.push_back((l.size[A] * wa + l.size[B] * wb) / (wa + wb));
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
  for (std::size_t i = 0; i < l.count(); ++i)
    if (l.parent[i] < 0) add(int(i), -1);
  // Joins between the pairs, added up.
  std::vector<std::pair<std::uint64_t, float>> joins;
  for (std::size_t i = 0; i < l.count(); ++i)
    for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
      const int a = l.parent[i], b = l.parent[std::size_t(l.to[std::size_t(k)])];
      if (a != b) joins.push_back({(std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b), l.weight[std::size_t(k)]});
    }
  std::sort(joins.begin(), joins.end());
  c.start.assign(c.count() + 1, 0);
  for (std::size_t i = 0; i < joins.size();) {
    std::size_t j = i;
    float w = 0;
    for (; j < joins.size() && joins[j].first == joins[i].first; ++j) w += joins[j].second;
    c.to.push_back(int(joins[i].first & 0xffffffffu)), c.weight.push_back(w);
    ++c.start[std::size_t(joins[i].first >> 32) + 1];
    i = j;
  }
  for (std::size_t i = 0; i < c.count(); ++i) c.start[i + 1] += c.start[i];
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

void positions(Level& l, int rounds) {
  for (int r = 0; r < rounds; ++r)
    l.sweep([&](std::size_t i) {
      if (l.kind[i] == 2) {
        l.p[i] = l.v[i];
        return;
      }
      const V3 n = l.n[i], v = l.v[i], o = l.o[i], q = n.cross(o);
      const float s = l.size[i];
      V3 sum = l.p[i];
      float total = 0;
      for (int k = l.start[i]; k < l.start[i + 1]; ++k) {
        const std::size_t j = std::size_t(l.to[std::size_t(k)]);
        float w = l.weight[std::size_t(k)];
        if (l.kind[i] == 1 && !l.kind[j]) w *= 0.05f;  // along a line its own places count
        V3 a, b;
        meet(v, n, o, sum, s, l.v[j], l.n[j], l.o[j], l.p[j], l.size[j], a, b);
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
// `most`: how strongly it bends the way it bends most, as 1 over the radius.
void bending(const TriMesh& m, const Level& l, float s, std::vector<V3>& way, std::vector<float>& strength, std::vector<float>& most) {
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
  way.assign(n, {}), strength.assign(n, 0), most.assign(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    const float d = std::hypot((f[i].xx - f[i].yy) / 2, f[i].xy), t = 0.5f * std::atan2(2 * f[i].xy, f[i].xx - f[i].yy);
    way[i] = u[i] * std::cos(t) + w[i] * std::sin(t);
    strength[i] = std::min(d * s, 0.6f);  // one face long, the two ways bend apart by this much
    most[i] = std::abs((f[i].xx + f[i].yy) / 2) + d;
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
Polys drawTogether(const TriMesh& m, const Level& l) {
  Topo tp;
  std::vector<float> size = l.size;
  tp.load(m);
  tp.v = l.p;
  std::vector<V3> o = l.o, n = l.n;
  std::vector<std::uint8_t> kind = l.kind;
  std::vector<float> many(m.v.size(), 1);
  auto steps = [&](int a, int b, int& x, int& y) {
    V3 r, t;
    agree(o[std::size_t(a)], n[std::size_t(a)], o[std::size_t(b)], n[std::size_t(b)], r, t);
    const float s = (size[std::size_t(a)] + size[std::size_t(b)]) / 2;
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
        if (x == 0 && y == 0) close.push_back({(tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length() / size[std::size_t(a)], a, b});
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
      size[std::size_t(a)] = (size[std::size_t(a)] * wa + size[std::size_t(b)] * wb) / (wa + wb);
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

// Odd points (not four sides) that stand close together take each other away: a face is closed by drawing
// two opposite corners together, or a side is turned, wherever that leaves fewer of them.
class Tidy {
 public:
  explicit Tidy(Polys& m) : m_(m), at_(m.v.size()), want_(m.v.size(), 4), held_(m.v.size(), 0) {
    std::vector<int> open(m.v.size(), 0), lines(m.v.size(), 0);
    for (std::size_t i = 0; i < m.f.size(); ++i)
      for (int k : m.f[i]) at_[std::size_t(k)].push_back(int(i));
    for (std::size_t i = 0; i < m.f.size(); ++i)
      for (int k = 0; k < 4; ++k) {
        const int a = m.f[i][std::size_t(k)], b = m.f[i][std::size_t((k + 1) % 4)];
        if ((m.line[i] >> k) & 1) held_[std::size_t(a)] = held_[std::size_t(b)] = 1, ++lines[std::size_t(a)];
        if (other(int(i), a, b) < 0) ++open[std::size_t(a)], ++open[std::size_t(b)];
      }
    for (std::size_t i = 0; i < m.v.size(); ++i)
      if (open[i]) want_[i] = 3, rim_.push_back(1);
      else rim_.push_back(0);
  }

  void run() {
    twins();
    for (int pass = 0; pass < 12; ++pass) {
      std::size_t did = 0;
      for (std::size_t f = 0; f < m_.f.size(); ++f) {
        if (m_.f[f][0] < 0) continue;
        if (close(int(f), 0) || close(int(f), 1)) {
          ++did;
          continue;
        }
        for (int k = 0; k < 4; ++k)
          if (turnSide(int(f), k)) {
            ++did;
            break;
          }
      }
      did += twins();
      if (!did) break;
    }
    // The gaps go.
    Polys out;
    std::vector<int> now(m_.v.size(), -1);
    for (std::size_t f = 0; f < m_.f.size(); ++f) {
      if (m_.f[f][0] < 0) continue;
      auto q = m_.f[f];
      for (int& k : q) {
        if (now[std::size_t(k)] < 0) now[std::size_t(k)] = int(out.v.size()), out.v.push_back(m_.v[std::size_t(k)]);
        k = now[std::size_t(k)];
      }
      out.f.push_back(q), out.group.push_back(m_.group[f]), out.line.push_back(m_.line[f]);
    }
    m_ = std::move(out);
  }

 private:
  bool has(int f, int p) const { return std::find(m_.f[std::size_t(f)].begin(), m_.f[std::size_t(f)].end(), p) != m_.f[std::size_t(f)].end(); }
  int other(int f, int a, int b) const {  // the face across side ab
    for (int g : at_[std::size_t(a)])
      if (g != f && has(g, b))
        for (int k = 0; k < 4; ++k) {
          const int x = m_.f[std::size_t(g)][std::size_t(k)], y = m_.f[std::size_t(g)][std::size_t((k + 1) % 4)];
          if ((x == a && y == b) || (x == b && y == a)) return g;
        }
    return -1;
  }
  int sides(int p) const { return int(at_[std::size_t(p)].size()) + (rim_[std::size_t(p)] ? 1 : 0); }
  int odd(int p, int change) const {
    const int d = sides(p) + change - want_[std::size_t(p)];
    return d * d;
  }
  void take(int p, int f) {
    auto& l = at_[std::size_t(p)];
    l.erase(std::find(l.begin(), l.end(), f));
  }
  // Points that share a face with p, sorted.
  void about(int p, std::vector<int>& out) const {
    out.clear();
    for (int f : at_[std::size_t(p)])
      for (int k : m_.f[std::size_t(f)]) out.push_back(k);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
  }

  bool close(int f, int k) {
    const auto q = m_.f[std::size_t(f)];
    int a = q[std::size_t(k)], c = q[std::size_t(k + 2)];
    const int b = q[std::size_t(k + 1)], d = q[std::size_t((k + 3) % 4)];
    if (held_[std::size_t(a)]) std::swap(a, c);
    if (held_[std::size_t(a)] || m_.line[std::size_t(f)]) return false;  // a goes, and it is free
    const int joined = sides(a) + sides(c) - 2, w = want_[std::size_t(c)];
    if (sides(b) < 4 || sides(d) < 4 || joined < 3) return false;
    const int before = odd(a, 0) + odd(b, 0) + odd(c, 0) + odd(d, 0), after = (joined - w) * (joined - w) + odd(b, -1) + odd(d, -1);
    if (after >= before) return false;
    about(a, one_), about(c, two_);
    std::size_t shared = 0;
    for (std::size_t i = 0, j = 0; i < one_.size() && j < two_.size();) {
      if (one_[i] < two_[j]) ++i;
      else if (two_[j] < one_[i]) ++j;
      else ++shared, ++i, ++j;
    }
    if (shared != 4) return false;
    if (!held_[std::size_t(c)]) m_.v[std::size_t(c)] = (m_.v[std::size_t(a)] + m_.v[std::size_t(c)]) * 0.5f;
    for (int p : q) take(p, f);
    m_.f[std::size_t(f)][0] = -1;
    for (int g : at_[std::size_t(a)]) {
      for (int& p : m_.f[std::size_t(g)])
        if (p == a) p = c;
      at_[std::size_t(c)].push_back(g);
    }
    at_[std::size_t(a)].clear();
    return true;
  }

  bool turnSide(int f, int k) {
    if ((m_.line[std::size_t(f)] >> k) & 1) return false;
    const auto q = m_.f[std::size_t(f)];
    const int a = q[std::size_t(k)], b = q[std::size_t((k + 1) % 4)], c = q[std::size_t((k + 2) % 4)], d = q[std::size_t((k + 3) % 4)];
    const int g = other(f, a, b);
    if (g < 0 || m_.group[std::size_t(f)] != m_.group[std::size_t(g)] || m_.line[std::size_t(f)] || m_.line[std::size_t(g)]) return false;
    int at = 0;
    const auto r = m_.f[std::size_t(g)];
    while (at < 4 && !(r[std::size_t(at)] == b && r[std::size_t((at + 1) % 4)] == a)) ++at;
    if (at == 4) return false;
    const int e = r[std::size_t((at + 2) % 4)], h = r[std::size_t((at + 3) % 4)];
    if (sides(a) < 4 || sides(b) < 4) return false;
    if (c == e || c == h || d == e || d == h) return false;
    const int fixed = odd(a, 0) + odd(b, 0) - odd(a, -1) - odd(b, -1);
    const int ce = fixed + odd(c, 0) + odd(e, 0) - odd(c, 1) - odd(e, 1), dh = fixed + odd(d, 0) + odd(h, 0) - odd(d, 1) - odd(h, 1);
    if (std::max(ce, dh) <= 0) return false;
    const bool first = ce >= dh;
    const int x = first ? c : d, y = first ? e : h;
    for (int l : at_[std::size_t(x)])
      if (has(l, y)) return false;
    const std::array<int, 4> one = first ? std::array<int, 4>{c, d, a, e} : std::array<int, 4>{d, a, e, h};
    const std::array<int, 4> two = first ? std::array<int, 4>{e, h, b, c} : std::array<int, 4>{h, b, c, d};
    for (int p : q) take(p, f);
    for (int p : r) take(p, g);
    m_.f[std::size_t(f)] = one, m_.f[std::size_t(g)] = two;
    for (int p : one) at_[std::size_t(p)].push_back(f);
    for (int p : two) at_[std::size_t(p)].push_back(g);
    return true;
  }

  // A point inside with two faces only: the two are really one.
  std::size_t twins() {
    std::size_t did = 0;
    for (std::size_t p = 0; p < at_.size(); ++p) {
      if (at_[p].size() != 2 || rim_[p] || held_[p]) continue;
      const int f = at_[p][0], g = at_[p][1];
      auto across = [&](int x) {
        const auto& q = m_.f[std::size_t(x)];
        const std::size_t k = std::size_t(std::find(q.begin(), q.end(), int(p)) - q.begin());
        return std::array<int, 3>{q[(k + 1) % 4], q[(k + 2) % 4], q[(k + 3) % 4]};
      };
      const auto u = across(f), w = across(g);
      if (u[0] != w[2] || u[2] != w[0] || u[1] == w[1]) continue;
      if (m_.line[std::size_t(f)] || m_.line[std::size_t(g)]) continue;
      for (int k : m_.f[std::size_t(f)]) take(k, f);
      for (int k : m_.f[std::size_t(g)]) take(k, g);
      m_.f[std::size_t(g)][0] = -1;
      m_.f[std::size_t(f)] = {u[0], u[1], u[2], w[1]};
      for (int k : m_.f[std::size_t(f)]) at_[std::size_t(k)].push_back(f);
      ++did;
    }
    return did;
  }

  Polys& m_;
  std::vector<std::vector<int>> at_;
  std::vector<int> want_;
  std::vector<std::uint8_t> held_, rim_;
  std::vector<int> one_, two_;
};

TriMesh asTriangles(const Polys& m) {
  TriMesh out;
  out.v = m.v;
  out.t.reserve(m.f.size() * 2), out.mate.reserve(m.f.size() * 2);
  IntMap used(m.f.size() * 4);
  for (auto& q : m.f)
    for (int k = 0; k < 4; ++k) used.at(edgeKey(q[std::size_t(k)], q[std::size_t((k + 1) % 4)]), 1);
  for (auto& q : m.f) {
    const int at = int(out.t.size());
    // The shorter way across, unless that leaves a triangle with no height.
    auto height = [&](int a, int b, int c) {
      const V3 A = out.v[std::size_t(a)], B = out.v[std::size_t(b)], C = out.v[std::size_t(c)];
      return (B - A).cross(C - A).length() / std::max({(B - A).length2(), (C - B).length2(), (A - C).length2(), 1e-30f});
    };
    bool one = (out.v[std::size_t(q[0])] - out.v[std::size_t(q[2])]).length2() <= (out.v[std::size_t(q[1])] - out.v[std::size_t(q[3])]).length2();
    const float first = std::min(height(q[0], q[1], q[2]), height(q[0], q[2], q[3])), second = std::min(height(q[1], q[2], q[3]), height(q[1], q[3], q[0]));
    if ((one ? first : second) < 0.08f) one = first >= second;
    if (used.find(one ? edgeKey(q[0], q[2]) : edgeKey(q[1], q[3]))) one = !one;  // no side twice
    used.at(one ? edgeKey(q[0], q[2]) : edgeKey(q[1], q[3]), 1);
    if (one) out.t.push_back({q[0], q[1], q[2]}), out.t.push_back({q[0], q[2], q[3]});
    else out.t.push_back({q[1], q[2], q[3]}), out.t.push_back({q[1], q[3], q[0]});
    out.mate.push_back(at + 1), out.mate.push_back(at);
  }
  return out;
}

// Points slide to even the faces out and go back onto the form; those on lines stay on their line. Where
// the form reaches out beyond the new faces (a tip, a thin rim), the nearest point goes out to it and stays.
void settle(Polys& m, const TriMesh& src, const Surface& form, const KeptLines& lines, float s, int rounds) {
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
  auto slide = [&](int times) {
    for (int r = 0; r < times; ++r) {
      std::vector<V3> normal(n);
      for (auto& f : m.f) {
        const V3 c = (m.v[std::size_t(f[2])] - m.v[std::size_t(f[0])]).cross(m.v[std::size_t(f[3])] - m.v[std::size_t(f[1])]);
        for (int k : f) normal[std::size_t(k)] += c;
      }
      std::vector<V3> to = m.v;
      parallelFor(n, 1000, [&](std::size_t a, std::size_t b) {
        for (std::size_t i = a; i < b; ++i) {
          V3 q = m.v[i];
          if (kind[i] == 3) continue;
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
          bool room = true;  // never onto a neighbour
          for (int k : next[i]) {
            const float now = (m.v[std::size_t(k)] - q).length2();
            room = room && (now > s * s * 0.0025f || now >= (m.v[std::size_t(k)] - m.v[i]).length2());
          }
          if (room) to[i] = q;
        }
      });
      m.v = std::move(to);
    }
  };
  slide(rounds);
  for (int time = 0; time < 5; ++time) {
    const TriMesh now = asTriangles(m);
    const Surface mine(now);
    const std::size_t stride = std::max<std::size_t>(1, src.v.size() / 200000);
    std::vector<Surface::Near> found(src.v.size() / stride + 1);
    parallelFor(src.v.size() / stride, 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) found[i] = mine.nearest(src.v[i * stride]);
    });
    std::vector<float> far(n, s * s * 0.03f);
    std::vector<int> tip(n, -1);
    for (std::size_t i = 0; i < src.v.size() / stride; ++i) {
      if (found[i].tri < 0) continue;
      const Tri& t = now.t[std::size_t(found[i].tri)];
      const int k = found[i].u >= found[i].v && found[i].u >= found[i].w ? t[0] : found[i].v >= found[i].w ? t[1] : t[2];
      if (kind[std::size_t(k)] == 0 && found[i].dist2 > far[std::size_t(k)]) far[std::size_t(k)] = found[i].dist2, tip[std::size_t(k)] = int(i * stride);
    }
    bool any = false;
    for (std::size_t i = 0; i < n; ++i) {
      if (tip[i] < 0) continue;
      bool most = true;  // one point goes for each tip, not the whole ring round it
      const V3 to = src.v[std::size_t(tip[i])];
      for (int k : next[i])
        most = most && (kind[std::size_t(k)] == 3 ? (m.v[std::size_t(k)] - to).length2() > s * s * 0.1f : far[std::size_t(k)] <= far[i]);
      if (most) m.v[i] = to, kind[i] = 3, any = true;
    }
    if (!any) break;
    slide(3);
  }
}

// A quick even thinning: short sides are taken out, the shortest first, until none is much under `edge`.
// The new points lie only near the surface, which is all that is asked of them here.
TriMesh thin(const TriMesh& m, float edge) {
  Topo tp;
  tp.load(m);
  const std::size_t n = tp.v.size();
  std::vector<std::uint8_t> kind(n, 0);
  auto onLine = [&](int a, int b) {
    int on[2];
    const int c = tp.facesOn(a, b, on);
    return c != 2 || tp.group[std::size_t(on[0])] != tp.group[std::size_t(on[1])] || tp.creasedEdge(a, b);
  };
  parallelFor(n, 5000, [&](std::size_t from, std::size_t to) {
    std::vector<int> r;
    for (std::size_t i = from; i < to; ++i) {
      if (!tp.fan(int(i)).size()) continue;
      tp.ring(int(i), r);
      V3 way[2];
      int lines = 0;
      for (int q : r)
        if (onLine(int(i), q)) {
          if (lines < 2) way[lines] = (tp.v[std::size_t(q)] - tp.v[i]).normalized();
          ++lines;
        }
      if (lines) kind[i] = lines == 2 && way[0].dot(way[1]) < -0.7f ? 1 : 2;
    }
  });
  float mean = float(std::sqrt(area(m) / double(std::max<std::size_t>(m.t.size(), 1)) * 2.3094));
  const float last = edge * 0.75f;
  for (float limit = std::min(mean * 0.9f, last);; limit = std::min(limit * 1.35f, last)) {
    const float l2 = limit * limit, most = std::max(limit * 2.2f, mean * 2);
    for (std::size_t f = 0; f < tp.t.size(); ++f) {
      for (int k = 0; k < 3 && tp.alive(int(f)); ++k) {
        int a = tp.t[f][k], b = tp.t[f][(k + 1) % 3];
        if ((tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2() >= l2) continue;
        if (kind[std::size_t(b)] > kind[std::size_t(a)]) std::swap(a, b);
        if (kind[std::size_t(b)] == 2 || (kind[std::size_t(b)] == 1 && !onLine(a, b))) continue;
        const V3 to = kind[std::size_t(a)] > kind[std::size_t(b)] ? tp.v[std::size_t(a)] : (tp.v[std::size_t(a)] + tp.v[std::size_t(b)]) * 0.5f;
        if (tp.mayCollapse(a, b, to, most * most)) tp.collapse(a, b, to);
      }
    }
    if (limit >= last) break;
  }
  return tp.store();
}

}  // namespace

static TriMesh flowOnce(const TriMesh& source, const RemeshOptions& opt, float times, const Progress& progress) {
  auto step = [&](float f) { return !progress || progress(f); };
  TriMesh src = source;
  src.mate.clear();
  cleanUp(src);
  if (src.t.empty()) return source;
  const double whole = area(src);
  const TriMesh& marks = src;                        // whose groups, creases and mask the result takes
  std::vector<std::uint16_t> groups;                 // put aside when their borders are not to be kept
  if (!opt.keepGroups) std::swap(groups, src.group);
  // Solved with faces of twice the size, each of which is then made into four.
  float s = opt.edge > 0 ? opt.edge * 2 : float(std::sqrt(whole / double(std::max<std::size_t>(opt.target, 8)) * 2)) * 2 * times;
  if (!(s > 0)) return source;
  const Surface form(src);
  EdgeRules rules;
  rules.angle = opt.sharpAngle;
  rules.groups = opt.keepGroups;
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
  const bool byMask = opt.maskDensity > 0 && std::abs(opt.maskDensity - 1) > 0.01f && !src.mask.empty();
  const float adapt = std::clamp(opt.adapt, 0.0f, 1.0f), dense = byMask ? 1 / std::sqrt(std::clamp(opt.maskDensity, 0.25f, 4.0f)) : 1.0f;
  RemeshOptions even;
  even.edge = s / 3.2f * std::max(0.55f, (1 - adapt * 0.4f) * std::min(dense, 1.0f)), even.rounds = 4, even.quads = false, even.sharpAngle = 180;
  TriMesh m = std::move(marked);
  if (double(m.t.size()) > 4 * whole / (std::sqrt(3.0) * double(even.edge) * double(even.edge)) * 3) m = thin(m, even.edge);
  if (!step(0.3f)) return source;
  m = remesh(m, even);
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
    std::vector<float> strength, most;
    bending(m, l, s, way, strength, most);
    // The size of the faces: smaller where the form bends more, and by the mask; then evened out, as the
    // rows can only widen slowly, and scaled so that the number of faces comes out as asked.
    l.size.assign(n, s);
    if (adapt > 0 || byMask) {
      std::vector<float> z(n), y(n);
      for (std::size_t i = 0; i < n; ++i) {
        const float bent = std::log(std::clamp(0.45f / std::max(most[i] * s, 1e-6f), 0.5f, 1.6f));
        z[i] = bent * adapt + (byMask ? std::log(dense) * m.maskAt(i) : 0.0f);
      }
      for (int round = 0; round < 24; ++round) {
        parallelFor(n, 5000, [&](std::size_t a, std::size_t b) {
          for (std::size_t i = a; i < b; ++i) {
            float sum = z[i];
            for (int k = l.start[i]; k < l.start[i + 1]; ++k) sum += z[std::size_t(l.to[std::size_t(k)])];
            y[i] = sum / float(l.start[i + 1] - l.start[i] + 1);
          }
        });
        std::swap(z, y);
      }
      double all = 0, asked = 0;
      for (std::size_t i = 0; i < n; ++i) l.size[i] = std::exp(z[i]), all += l.area[i], asked += double(l.area[i]) / (double(l.size[i]) * l.size[i]);
      const float scale = float(std::sqrt(asked / std::max(all, 1e-30))) * s;
      for (float& x : l.size) x *= scale;
    }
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
  while (levels.back().count() > 60 && levels.size() < 30) {
    Level c = coarser(levels.back());
    if (c.count() > levels.back().count() * 95 / 100) break;
    levels.push_back(std::move(c));
  }
  parallelFor(levels.size(), 1, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) levels[i].colour();
  });
  for (int part = 0; part < 2; ++part)
    for (std::size_t k = levels.size(); k-- > 0;) {
      Level& l = levels[k];
      auto& mine = part ? l.p : l.o;
      mine.resize(l.count());
      for (std::size_t i = 0; i < l.count(); ++i) {
        if (k + 1 == levels.size()) mine[i] = part ? l.v[i] : l.wanted[i] > 0 ? l.want[i] : across(std::abs(l.n[i].x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0}, l.n[i]).normalized();
        else mine[i] = (part ? levels[k + 1].p : levels[k + 1].o)[std::size_t(l.parent[i])];
        if (part) {
          mine[i] -= l.n[i] * l.n[i].dot(mine[i] - l.v[i]);
        } else {
          const V3 o = across(mine[i], l.n[i]).normalized();
          mine[i] = o.length2() > 0 ? o : across(std::abs(l.n[i].x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0}, l.n[i]).normalized();
        }
      }
      if (part) positions(l, 8);
      else directions(l, 8);
    }
  if (!step(0.7f)) return source;

  Polys faces = allQuads(drawTogether(m, levels[0]));
  Tidy(faces).run();
  if (!step(0.8f)) return source;
  settle(faces, src, form, lines, s, 12);
  if (!step(0.95f)) return source;

  TriMesh out = asTriangles(faces);
  // Marks: groups come with the faces, or from what lies under them; creases and the mask from the source.
  if (!opt.keepGroups) std::swap(groups, src.group);
  auto under = [&](std::size_t face) {
    const auto& q = faces.f[face];
    return form.nearest((out.v[std::size_t(q[0])] + out.v[std::size_t(q[1])] + out.v[std::size_t(q[2])] + out.v[std::size_t(q[3])]) * 0.25f).tri;
  };
  if (!marks.group.empty()) {
    out.group.resize(out.t.size());
    for (std::size_t i = 0; i < faces.f.size(); ++i) {
      const int t = opt.keepGroups ? -1 : under(i);
      out.group[i * 2] = out.group[i * 2 + 1] = t >= 0 ? std::uint16_t(marks.groupAt(std::size_t(t))) : faces.group[i];
    }
  }
  if (!marks.crease.empty()) {
    out.crease.assign(out.t.size(), 0);
    IntMap on(1024);
    for (std::size_t i = 0; i < faces.f.size(); ++i)
      for (int k = 0; k < 4; ++k) {
        if (!((faces.line[i] >> k) & 1)) continue;
        const int a = faces.f[i][std::size_t(k)], b = faces.f[i][std::size_t((k + 1) % 4)];
        const auto near = lines.nearest((out.v[std::size_t(a)] + out.v[std::size_t(b)]) * 0.5f);
        if (near.seg >= 0 && lines.seg[std::size_t(near.seg)].crease) on.at(edgeKey(a, b), 1);
      }
    for (std::size_t i = 0; i < out.t.size(); ++i)
      for (int k = 0; k < 3; ++k)
        if (on.find(edgeKey(out.t[i][k], out.t[i][(k + 1) % 3]))) out.crease[i] |= std::uint8_t(1 << k);
  }
  if (!marks.mask.empty()) {
    out.mask.resize(out.v.size());
    parallelFor(out.v.size(), 1000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        const auto at = form.nearest(out.v[i]);
        if (at.tri < 0) continue;
        const Tri& f = marks.t[std::size_t(at.tri)];
        out.mask[i] = at.u * marks.maskAt(std::size_t(f[0])) + at.v * marks.maskAt(std::size_t(f[1])) + at.w * marks.maskAt(std::size_t(f[2]));
      }
    });
  }
  step(1);
  return out;
}

// The form is its own mirror image to within `near`.
static bool alike(const TriMesh& m, const Surface& form, int axis, float at, float near) {
  const std::size_t stride = std::max<std::size_t>(1, m.v.size() / 20000), n = m.v.size() / stride;
  std::vector<std::uint8_t> off(n, 0);
  parallelFor(n, 500, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i) {
      V3 p = m.v[i * stride];
      p[axis] = 2 * at - p[axis];
      off[i] = form.nearest(p, near * near).tri < 0;
    }
  });
  return std::find(off.begin(), off.end(), 1) == off.end();
}

TriMesh quadFlow(const TriMesh& source, const RemeshOptions& opt, const Progress& progress) {
  if (opt.mirror && !source.t.empty()) {
    RemeshOptions one = opt;
    one.mirror = 0;
    const float face = opt.edge > 0 ? opt.edge : float(std::sqrt(area(source) / double(std::max<std::size_t>(opt.target, 8)) * 2));
    TriMesh half = source;
    std::vector<int> axes;
    {
      TriMesh clean = source;
      cleanUp(clean);
      if (!clean.t.empty()) {
        const Surface form(clean);
        for (int a = 0; a < 3; ++a)
          if (((opt.mirror >> a) & 1) && alike(clean, form, a, opt.mirrorAt[a], face * 0.25f)) axes.push_back(a);
      }
    }
    for (int a : axes) {
      half = planeCut(half, a, opt.mirrorAt[a], true, false);
      one.target /= 2;
      const std::size_t n = one.guides.size();
      for (std::size_t i = 0; i < n; ++i) {
        one.guides.push_back(one.guides[i]);
        for (V3& p : one.guides.back()) p[a] = 2 * opt.mirrorAt[a] - p[a];
      }
    }
    if (!axes.empty() && !half.t.empty()) {
      TriMesh out = quadFlow(half, one, progress);
      for (std::size_t i = axes.size(); i-- > 0;) out = mirrorWeld(out, axes[i], opt.mirrorAt[axes[i]]);
      return out;
    }
    return quadFlow(source, one, progress);
  }
  // Thin walls and short lines take more faces than their area says: then once more, with the size put right.
  auto part = [&](float from, float to) {
    return [&, from, to](float f) { return !progress || progress(from + (to - from) * f); };
  };
  bool stopped = false;
  auto watch = [&](float f) { return !(stopped = !part(0, 0.55f)(f)); };
  TriMesh first = flowOnce(source, opt, 1, watch);
  if (stopped || opt.edge > 0 || first.t.empty() || opt.target < 8) return first;
  auto off = [&](const TriMesh& m) { return std::abs(std::log(double(m.t.size()) / double(opt.target))); };
  if (off(first) > 0.07) {
    auto again = [&](float f) { return !(stopped = !part(0.55f, 1)(f)); };
    TriMesh second = flowOnce(source, opt, float(std::sqrt(double(first.t.size()) / double(opt.target))), again);
    if (stopped) return second;
    if (!second.t.empty() && off(second) < off(first)) first = std::move(second);
  }
  if (progress) progress(1);
  return first;
}

}  // namespace ak::sculpt
