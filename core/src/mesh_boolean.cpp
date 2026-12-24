// Meshes meeting meshes and planes: flat triangulation with fixed edges, sections, cutting one
// mesh with another, union, difference and intersection.
//
// Cutting works on a pool of shared points. Every pair of triangles that meet gives a segment
// (or, lying in one plane, the outline of the overlap) whose ends go into the pool; each triangle
// is then triangulated anew with those segments as edges. What falls inside, outside or onto the
// other mesh is asked once for every patch the segments leave.
#include <akriti/work.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace ak::mesh {

namespace {

using P2 = std::array<double, 2>;

// ---- which side of a line, never wrong -----------------------------------------------------------

double exactTurn(const P2& a, const P2& b, const P2& c) {
  // The six products of the expanded determinant, summed without rounding.
  double e[16];
  int n = 0;
  auto grow = [&](double x) {
    int k = 0;
    for (int i = 0; i < n; ++i) {
      const double s = x + e[i], bb = s - x, err = (x - (s - bb)) + (e[i] - bb);
      x = s;
      if (err != 0) e[k++] = err;
    }
    if (x != 0 || k == 0) e[k++] = x;
    n = k;
  };
  auto product = [&](double x, double y) {
    const double p = x * y;
    grow(std::fma(x, y, -p)), grow(p);
  };
  product(a[0], b[1]), product(-a[0], c[1]), product(-c[0], b[1]);
  product(-a[1], b[0]), product(a[1], c[0]), product(c[1], b[0]);
  return e[n - 1];
}

double turn(const P2& a, const P2& b, const P2& c) {
  const double l = (a[0] - c[0]) * (b[1] - c[1]), r = (a[1] - c[1]) * (b[0] - c[0]), d = l - r;
  if (std::abs(d) > 4e-16 * (std::abs(l) + std::abs(r))) return d;
  return exactTurn(a, b, c);
}

// ---- triangulation ---------------------------------------------------------------------------------

struct Flat {
  std::vector<P2>& p;
  struct Tri {
    int v[3], n[3];       // n[i] faces v[i]
    bool fixed[3] = {false, false, false};
    bool dead = false;
  };
  std::vector<Tri> t;
  int base;               // the first of the three far points
  int hint = 0;
  std::vector<P2> q;      // the points, moved to around zero and scaled
  std::vector<int> of;    // a triangle at each point
  P2 mid{};
  double size = 1;

  explicit Flat(std::vector<P2>& points) : p(points), base(int(points.size())) {
    P2 lo{1e300, 1e300}, hi{-1e300, -1e300};
    for (auto& x : p)
      for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], x[k]), hi[k] = std::max(hi[k], x[k]);
    mid = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2};
    size = std::max({hi[0] - lo[0], hi[1] - lo[1], 1e-12});
    for (auto& x : p) q.push_back({(x[0] - mid[0]) / size, (x[1] - mid[1]) / size});
    far = {P2{-60, -40}, P2{60, -40}, P2{0, 80}};
    t.push_back({{-1, -2, -3}, {-1, -1, -1}});
    of.assign(q.size(), 0);
  }
  std::array<P2, 3> far;
  const P2& at(int v) const { return v < 0 ? far[std::size_t(-v - 1)] : q[std::size_t(v)]; }
  double side(int a, int b, int c) const { return turn(at(a), at(b), at(c)); }
  int slot(int tri, int v) const {
    for (int i = 0; i < 3; ++i)
      if (t[tri].v[i] == v) return i;
    return -1;
  }
  void note(int tri) {
    for (int v : t[tri].v)
      if (v >= 0) of[v] = tri;
  }
  void relink(int tri, int was, int now) {
    if (tri >= 0)
      for (int& n : t[tri].n)
        if (n == was) {
          n = now;
          return;
        }
  }

  bool inCircle(int a, int b, int c, int d) const {
    const P2 &A = at(a), &B = at(b), &C = at(c), &D = at(d);
    const double ax = A[0] - D[0], ay = A[1] - D[1], bx = B[0] - D[0], by = B[1] - D[1], cx = C[0] - D[0], cy = C[1] - D[1];
    const double a2 = ax * ax + ay * ay, b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
    const double m = std::abs(a2 * (bx * cy)) + std::abs(a2 * (cx * by)) + std::abs(b2 * (ax * cy)) + std::abs(b2 * (cx * ay)) +
                     std::abs(c2 * (ax * by)) + std::abs(c2 * (bx * ay));
    return a2 * (bx * cy - cx * by) - b2 * (ax * cy - cx * ay) + c2 * (ax * by - bx * ay) > 1e-14 * m;
  }

  // Turns the shared edge of `x` (facing corner i) around. The caller has checked that it may.
  void flip(int x, int i) {
    const int y = t[x].n[i], j = [&] {
      for (int k = 0; k < 3; ++k)
        if (t[y].n[k] == x && t[y].v[(k + 1) % 3] == t[x].v[(i + 2) % 3]) return k;
      return 0;
    }();
    Tri X = t[x], Y = t[y];
    const int a = X.v[i], b = X.v[(i + 1) % 3], c = X.v[(i + 2) % 3], d = Y.v[j];
    // x = (a, b, d), y = (a, d, c)
    const int nab = X.n[(i + 2) % 3], nca = X.n[(i + 1) % 3], nbd = Y.n[(j + 1) % 3], ndc = Y.n[(j + 2) % 3];
    const bool fab = X.fixed[(i + 2) % 3], fca = X.fixed[(i + 1) % 3], fbd = Y.fixed[(j + 1) % 3], fdc = Y.fixed[(j + 2) % 3];
    t[x] = {{a, b, d}, {nbd, y, nab}, {fbd, false, fab}};
    t[y] = {{a, d, c}, {ndc, nca, x}, {fdc, fca, false}};
    relink(nbd, y, x), relink(nca, x, y);
    note(x), note(y);
  }
  void legal(int tri, int v) {
    std::vector<int> todo{tri};
    while (!todo.empty()) {
      const int x = todo.back();
      todo.pop_back();
      const int i = slot(x, v);
      if (i < 0 || t[x].dead) continue;
      const int y = t[x].n[i];
      if (y < 0 || t[x].fixed[i]) continue;
      const int b = t[x].v[(i + 1) % 3], c = t[x].v[(i + 2) % 3];
      int d = -9;
      for (int k = 0; k < 3; ++k)
        if (t[y].v[k] != b && t[y].v[k] != c) d = t[y].v[k];
      if (d == -9) continue;
      if (!inCircle(v, b, c, d) || side(v, b, d) <= 0 || side(v, d, c) <= 0) continue;
      flip(x, i);
      todo.push_back(x), todo.push_back(y);
    }
  }

  // Returns the vertex now at that place: v itself, or one that was there before.
  int insert(int v) {
    int x = hint;
    if (x >= int(t.size()) || t[x].dead) x = int(t.size()) - 1;
    int on = -1;
    for (std::size_t steps = 0; steps < 4 * t.size() + 16; ++steps) {
      bool moved = false;
      on = -1;
      const int s = int(steps % 3);
      for (int k = 0; k < 3 && !moved; ++k) {
        const int i = (k + s) % 3;
        const double o = side(t[x].v[(i + 1) % 3], t[x].v[(i + 2) % 3], v);
        if (o < 0 && t[x].n[i] >= 0) x = t[x].n[i], moved = true;
        else if (o == 0) on = i;
      }
      if (!moved) break;
    }
    hint = x;
    for (int w : t[x].v)
      if (w >= 0 && at(w) == at(v)) return w;
    const Tri X = t[x];
    if (on < 0) {
      const int y = int(t.size()), z = y + 1;
      t[x] = {{v, X.v[1], X.v[2]}, {X.n[0], y, z}, {X.fixed[0], false, false}};
      t.push_back({{v, X.v[2], X.v[0]}, {X.n[1], z, x}, {X.fixed[1], false, false}});
      t.push_back({{v, X.v[0], X.v[1]}, {X.n[2], x, y}, {X.fixed[2], false, false}});
      relink(X.n[1], x, y), relink(X.n[2], x, z);
      for (int k : {x, y, z}) note(k);
      for (int k : {x, y, z}) legal(k, v);
      return v;
    }
    // On the side facing corner `on`: both triangles there are halved.
    const int a = X.v[on], b = X.v[(on + 1) % 3], c = X.v[(on + 2) % 3], y = X.n[on];
    const bool fx = X.fixed[on];
    const int nca = X.n[(on + 1) % 3], nab = X.n[(on + 2) % 3];
    const bool fca = X.fixed[(on + 1) % 3], fab = X.fixed[(on + 2) % 3];
    const int x2 = int(t.size());
    if (y < 0) {
      t[x] = {{v, a, b}, {nab, -1, x2}, {fab, fx, false}};
      t.push_back({{v, c, a}, {nca, x, -1}, {fca, false, fx}});
      relink(nca, x, x2);
      for (int k : {x, x2}) note(k);
      for (int k : {x, x2}) legal(k, v);
      return v;
    }
    const Tri Y = t[y];
    int j = 0;
    for (int k = 0; k < 3; ++k)
      if (Y.v[k] != b && Y.v[k] != c) j = k;
    const int d = Y.v[j];  // Y = (d, c, b)
    const int nbd = Y.n[(j + 1) % 3], ndc = Y.n[(j + 2) % 3];
    const bool fbd = Y.fixed[(j + 1) % 3], fdc = Y.fixed[(j + 2) % 3];
    const int y2 = x2 + 1;
    t[x] = {{v, a, b}, {nab, y, x2}, {fab, fx, false}};
    t.push_back({{v, c, a}, {nca, x, y2}, {fca, false, fx}});
    t[y] = {{v, b, d}, {nbd, y2, x}, {fbd, false, fx}};
    t.push_back({{v, d, c}, {ndc, x2, y}, {fdc, fx, false}});
    relink(nca, x, x2), relink(ndc, y, y2);
    for (int k : {x, x2, y, y2}) note(k);
    for (int k : {x, x2, y, y2}) legal(k, v);
    return v;
  }

  // Calls f(triangle) for each triangle round v until it returns true.
  template <class F>
  bool around(int v, F f) {
    const int s = of[v];
    int x = s;
    std::size_t guard = 0;
    do {
      if (f(x)) return true;
      x = t[x].n[(slot(x, v) + 1) % 3];
    } while (x >= 0 && x != s && ++guard < t.size() + 3);
    if (x == s) return false;
    x = s;
    guard = 0;
    while ((x = t[x].n[(slot(x, v) + 2) % 3]) >= 0 && x != s && ++guard < t.size() + 3)
      if (f(x)) return true;
    return false;
  }
  void fix(int x, int i) {
    t[x].fixed[i] = true;
    if (const int y = t[x].n[i]; y >= 0)
      for (int k = 0; k < 3; ++k)
        if (t[y].n[k] == x) t[y].fixed[k] = true;
  }

  void line(int a, int b, int depth = 0) {
    if (a == b || depth > 200) return;
    // There already?
    if (around(a, [&](int x) {
          const int i = slot(x, a);
          for (int k : {1, 2})
            if (t[x].v[(i + k) % 3] == b) {
              fix(x, (i + 3 - k) % 3);
              return true;
            }
          return false;
        }))
      return;
    // The triangle at a that the line leaves through.
    int x = -1, i = 0, via = -1;
    around(a, [&](int y) {
      const int s = slot(y, a), p1 = t[y].v[(s + 1) % 3], p2 = t[y].v[(s + 2) % 3];
      const double o1 = side(a, b, p1), o2 = side(a, b, p2);
      auto ahead = [&](int v) {
        const P2 &A = at(a), &B = at(b), &V = at(v);
        return (B[0] - A[0]) * (V[0] - A[0]) + (B[1] - A[1]) * (V[1] - A[1]) > 0;
      };
      if (o1 == 0 && p1 >= 0 && ahead(p1)) return via = p1, true;
      if (o2 == 0 && p2 >= 0 && ahead(p2)) return via = p2, true;
      if (o1 < 0 && o2 > 0) return x = y, i = s, true;
      return false;
    });
    if (via >= 0) {
      line(a, via, depth + 1);
      line(via, b, depth + 1);
      return;
    }
    if (x < 0) return;
    // Collect the edges in the way, then turn them until none crosses.
    std::vector<std::array<int, 2>> cross;
    int r = t[x].v[(i + 1) % 3], l = t[x].v[(i + 2) % 3], y = x, e = i;
    for (std::size_t guard = 0; guard < t.size() + 3; ++guard) {
      if (t[y].fixed[e]) {
        // Two lines cross: a point goes there and both run through it.
        const P2 &A = at(a), &B = at(b), &R = at(r), &L = at(l);
        const double d = (B[0] - A[0]) * (L[1] - R[1]) - (B[1] - A[1]) * (L[0] - R[0]);
        const double s = ((R[0] - A[0]) * (L[1] - R[1]) - (R[1] - A[1]) * (L[0] - R[0])) / d;
        const P2 X{A[0] + (B[0] - A[0]) * s, A[1] + (B[1] - A[1]) * s};
        const int v = int(q.size());
        q.push_back(X);
        p.push_back({X[0] * size + mid[0], X[1] * size + mid[1]});
        of.push_back(y);
        // Straight into the edge, wherever rounding would have put it.
        const int at2 = split(y, e, v);
        line(a, at2, depth + 1);
        line(at2, b, depth + 1);
        return;
      }
      cross.push_back({r, l});
      const int z = t[y].n[e];
      if (z < 0) return;
      int k = 0;
      for (int j = 0; j < 3; ++j)
        if (t[z].v[j] != r && t[z].v[j] != l) k = j;
      const int o = t[z].v[k];
      if (o == b) break;
      const double s = side(a, b, o);
      if (s == 0 && o >= 0) {
        line(a, o, depth + 1);
        line(o, b, depth + 1);
        return;
      }
      // The line goes on through the side that has o and the corner on the other side of it.
      if (s > 0) e = slot(z, l), l = o;
      else e = slot(z, r), r = o;
      y = z;
    }
    // First come, first served: an edge that cannot turn yet, or still crosses afterwards, waits at the
    // back. (Turning the newest one first could go to and fro for ever.)
    std::deque<std::array<int, 2>> wait(cross.begin(), cross.end());
    const std::size_t most = 64 + cross.size() * cross.size() * 4;
    for (std::size_t tries = 0; !wait.empty() && tries < most; ++tries) {
      const auto [u, w] = wait.front();
      wait.pop_front();
      int f = -1, g = 0;
      around(u >= 0 ? u : w, [&](int z) {
        const int su = slot(z, u), sw = slot(z, w);
        if (su >= 0 && sw >= 0) return f = z, g = 3 - su - sw, true;
        return false;
      });
      if (f < 0 || t[f].n[g] < 0) continue;
      const int z = t[f].n[g], c0 = t[f].v[g], c1 = t[f].v[(g + 1) % 3], c2 = t[f].v[(g + 2) % 3];
      int d = 0;
      for (int j = 0; j < 3; ++j)
        if (t[z].v[j] != c1 && t[z].v[j] != c2) d = t[z].v[j];
      if (side(c0, c1, d) <= 0 || side(c0, d, c2) <= 0) {
        wait.push_back({u, w});
        continue;
      }
      flip(f, g);
      const bool ends = c0 == a || c0 == b || d == a || d == b;
      if (!ends && (side(a, b, c0) > 0) != (side(a, b, d) > 0)) wait.push_back({c0, d});
    }
    around(a, [&](int z) {
      const int s = slot(z, a);
      for (int k : {1, 2})
        if (t[z].v[(s + k) % 3] == b) return fix(z, (s + 3 - k) % 3), true;
      return false;
    });
  }

  // Puts v into the side of x that faces corner i, keeping both halves fixed.
  int split(int x, int i, int v) {
    const Tri X = t[x];
    for (int k : {1, 2})
      if (at(X.v[(i + k) % 3]) == at(v)) return X.v[(i + k) % 3];
    const int a = X.v[i], b = X.v[(i + 1) % 3], c = X.v[(i + 2) % 3], y = X.n[i];
    const Tri Y = t[y];
    int j = 0;
    for (int k = 0; k < 3; ++k)
      if (Y.v[k] != b && Y.v[k] != c) j = k;
    const int d = Y.v[j], x2 = int(t.size()), y2 = x2 + 1;
    const int nca = X.n[(i + 1) % 3], nab = X.n[(i + 2) % 3], nbd = Y.n[(j + 1) % 3], ndc = Y.n[(j + 2) % 3];
    const bool fx = X.fixed[i], fca = X.fixed[(i + 1) % 3], fab = X.fixed[(i + 2) % 3], fbd = Y.fixed[(j + 1) % 3], fdc = Y.fixed[(j + 2) % 3];
    t[x] = {{v, a, b}, {nab, y, x2}, {fab, fx, false}};
    t.push_back({{v, c, a}, {nca, x, y2}, {fca, false, fx}});
    t[y] = {{v, b, d}, {nbd, y2, x}, {fbd, false, fx}};
    t.push_back({{v, d, c}, {ndc, x2, y}, {fdc, fx, false}});
    relink(nca, x, x2), relink(ndc, y, y2);
    for (int k : {x, x2, y, y2}) note(k);
    return v;
  }
};

struct FlatResult {
  std::vector<std::array<int, 3>> tris;
  std::vector<std::array<int, 2>> fixed;  // the edges the lines ended up as
};

FlatResult flat(std::vector<P2>& pts, const std::vector<std::vector<int>>& borders, const std::vector<std::array<int, 2>>& lines) {
  FlatResult out;
  if (pts.size() < 3) return out;
  Flat f(pts);
  const int n = int(pts.size());
  std::vector<int> same(std::size_t(n), 0);
  // In an even scatter, so that no long thin triangles build up on the way.
  std::vector<int> order(static_cast<std::size_t>(n));
  std::iota(order.begin(), order.end(), 0);
  if (n > 32) {
    std::uint32_t s = 12345;
    for (int i = n - 1; i > 0; --i) s = s * 1664525u + 1013904223u, std::swap(order[std::size_t(i)], order[s % std::uint32_t(i + 1)]);
    const int cells = std::max(1, int(std::sqrt(n / 8.0)));
    // Then sorted into strips, back and forth: neighbours in the list are neighbours in the plane.
    auto key = [&](int v) {
      const int r = std::clamp(int((f.q[std::size_t(v)][1] + 0.5) * cells), 0, cells - 1);
      const double x = f.q[std::size_t(v)][0];
      return std::pair{r, r % 2 ? -x : x};
    };
    const int first = std::min(n, 64);
    std::sort(order.begin() + first, order.end(), [&](int a, int b) { return key(a) < key(b); });
  }
  for (int v : order) same[std::size_t(v)] = f.insert(v);
  std::map<std::pair<int, int>, int> parity;
  auto run = [&](int a, int b) { f.line(same[std::size_t(a)], same[std::size_t(b)]); };
  for (auto& b : borders)
    for (std::size_t i = 0; i < b.size(); ++i) run(b[i], b[(i + 1) % b.size()]);
  // Inside is an odd number of borders away from the outside.
  std::vector<int> depth(f.t.size(), -1);
  auto flood = [&](std::vector<int>& d) {
    d.assign(f.t.size(), -1);
    std::vector<int> now;
    for (std::size_t i = 0; i < f.t.size(); ++i)
      for (int v : f.t[i].v)
        if (v < 0 && d[i] < 0) d[i] = 0, now.push_back(int(i));
    std::vector<int> next;
    int level = 0;
    while (!now.empty()) {
      for (std::size_t k = 0; k < now.size(); ++k)
        for (int e = 0; e < 3; ++e) {
          const int y = f.t[now[k]].n[e];
          if (y < 0 || d[y] >= 0) continue;
          if (f.t[now[k]].fixed[e]) next.push_back(y);
          else d[y] = level, now.push_back(y);
        }
      ++level;
      now.clear();
      for (int y : next)
        if (d[y] < 0) d[y] = level, now.push_back(y);
      next.clear();
    }
  };
  if (!borders.empty()) flood(depth);
  std::vector<P2> marks;
  if (!borders.empty() && !lines.empty()) {
    // Lines add edges, not borders: remember what is inside by the triangles before they go in.
    std::vector<std::array<P2, 3>> in;
    std::vector<int> cls;
    Flat before = f;
    auto old = depth;
    for (auto& l : lines) run(l[0], l[1]);
    // Every triangle now lies within regions bounded by the same borders; seed by walking from the middle.
    std::vector<int> d(f.t.size(), 0);
    int hint = 0;
    for (std::size_t i = 0; i < f.t.size(); ++i) {
      const auto& T = f.t[i];
      if (T.v[0] < 0 || T.v[1] < 0 || T.v[2] < 0) continue;
      const P2 c{(f.at(T.v[0])[0] + f.at(T.v[1])[0] + f.at(T.v[2])[0]) / 3, (f.at(T.v[0])[1] + f.at(T.v[1])[1] + f.at(T.v[2])[1]) / 3};
      int x = hint;
      for (std::size_t s = 0; s < 4 * before.t.size() + 16; ++s) {
        bool moved = false;
        for (int k = 0; k < 3 && !moved; ++k) {
          const int e = int((k + s) % 3);
          if (turn(before.at(before.t[x].v[(e + 1) % 3]), before.at(before.t[x].v[(e + 2) % 3]), c) < 0 && before.t[x].n[e] >= 0)
            x = before.t[x].n[e], moved = true;
        }
        if (!moved) break;
      }
      hint = x;
      d[i] = old[x];
    }
    depth = std::move(d);
  } else {
    for (auto& l : lines) run(l[0], l[1]);
    if (borders.empty()) depth.assign(f.t.size(), 1);
  }
  for (std::size_t i = 0; i < f.t.size(); ++i) {
    const auto& T = f.t[i];
    if (T.v[0] < 0 || T.v[1] < 0 || T.v[2] < 0 || depth[i] % 2 != 1) continue;
    out.tris.push_back({T.v[0], T.v[1], T.v[2]});
    for (int e = 0; e < 3; ++e)
      if (T.fixed[e]) out.fixed.push_back({T.v[(e + 1) % 3], T.v[(e + 2) % 3]});
  }
  return out;
}

// ---- boxes in a tree -------------------------------------------------------------------------------

struct Tree {
  struct Node {
    BBox b;
    int left = -1, right = -1, from = 0, to = 0;
  };
  std::vector<Node> n;
  std::vector<int> item;
  std::vector<BBox> box;
  explicit Tree(std::vector<BBox> b) : box(std::move(b)) {
    item.resize(box.size());
    std::iota(item.begin(), item.end(), 0);
    if (!item.empty()) build(0, int(item.size()));
  }
  int build(int from, int to) {
    const int id = int(n.size());
    n.push_back({});
    BBox b;
    for (int i = from; i < to; ++i) b.add(box[item[i]]);
    n[id].b = b, n[id].from = from, n[id].to = to;
    if (to - from > 4) {
      const Vec3 s = b.size();
      const int axis = s.x >= s.y && s.x >= s.z ? 0 : s.y >= s.z ? 1 : 2;
      auto c = [&](int i) {
        const Vec3 m = box[i].center();
        return axis == 0 ? m.x : axis == 1 ? m.y : m.z;
      };
      const int mid = (from + to) / 2;
      std::nth_element(item.begin() + from, item.begin() + mid, item.begin() + to, [&](int a, int d) { return c(a) < c(d); });
      const int l = build(from, mid), r = build(mid, to);
      n[id].left = l, n[id].right = r;
    }
    return id;
  }
  static bool meets(const BBox& a, const BBox& b, double t) {
    return a.min.x <= b.max.x + t && b.min.x <= a.max.x + t && a.min.y <= b.max.y + t && b.min.y <= a.max.y + t && a.min.z <= b.max.z + t &&
           b.min.z <= a.max.z + t;
  }
  template <class F>
  void each(const BBox& q, double t, F f) const {
    if (n.empty()) return;
    std::vector<int> todo{0};
    while (!todo.empty()) {
      const Node& x = n[todo.back()];
      todo.pop_back();
      if (!meets(x.b, q, t)) continue;
      if (x.left < 0) {
        for (int i = x.from; i < x.to; ++i)
          if (meets(box[item[i]], q, t)) f(item[i]);
      } else {
        todo.push_back(x.left), todo.push_back(x.right);
      }
    }
  }
};

std::vector<BBox> triangleBoxes(const std::vector<Vec3>& v, const std::vector<std::array<int, 3>>& t) {
  std::vector<BBox> b(t.size());
  for (std::size_t i = 0; i < t.size(); ++i)
    for (int k : t[i]) b[i].add(v[k]);
  return b;
}

// ---- a pool of points -----------------------------------------------------------------------------

struct Pool {
  double tol;
  std::vector<Vec3> p;
  std::unordered_map<std::uint64_t, std::vector<int>> cell;
  explicit Pool(double t) : tol(t) {}
  std::uint64_t key(std::int64_t x, std::int64_t y, std::int64_t z) const {
    return std::uint64_t(x) * 73856093ull ^ std::uint64_t(y) * 19349663ull ^ std::uint64_t(z) * 83492791ull;
  }
  int add(const Vec3& q) {
    const double s = 4 * tol;
    const std::int64_t x = std::int64_t(std::floor(q.x / s)), y = std::int64_t(std::floor(q.y / s)), z = std::int64_t(std::floor(q.z / s));
    int best = -1;
    double d = tol;
    for (int i = -1; i <= 1; ++i)
      for (int j = -1; j <= 1; ++j)
        for (int k = -1; k <= 1; ++k)
          if (auto it = cell.find(key(x + i, y + j, z + k)); it != cell.end())
            for (int c : it->second)
              if (double e = (p[c] - q).length(); e <= d) d = e, best = c;
    if (best >= 0) return best;
    p.push_back(q);
    cell[key(x, y, z)].push_back(int(p.size()) - 1);
    return int(p.size()) - 1;
  }
};

double toLine(const Vec3& p, const Vec3& a, const Vec3& b, double* where = nullptr) {
  const Vec3 d = b - a;
  const double L = d.dot(d), s = L > 0 ? (p - a).dot(d) / L : 0;
  if (where) *where = s;
  return (p - (a + d * s)).length();
}

struct Tri3 {
  Vec3 p[3], n;
  double d;
  Tri3(const Vec3& a, const Vec3& b, const Vec3& c) : p{a, b, c}, n((b - a).cross(c - a).normalized()), d(n.dot(a)) {}
  double off(const Vec3& x) const { return n.dot(x) - d; }
};

struct Meeting {
  bool coplanar = false;
  std::vector<Vec3> line;  // one point or two
};

// Where two triangles meet: a segment, a point, or "in one plane".
Meeting meeting(const Tri3& a, const Tri3& b, double tol) {
  Meeting out;
  if (a.n.length() < 0.5 || b.n.length() < 0.5) return out;
  double da[3], db[3];
  int pa = 0, na = 0, pb = 0, nb = 0;
  for (int i = 0; i < 3; ++i) {
    da[i] = b.off(a.p[i]), db[i] = a.off(b.p[i]);
    if (std::abs(da[i]) <= tol) da[i] = 0;
    if (std::abs(db[i]) <= tol) db[i] = 0;
    pa += da[i] > 0, na += da[i] < 0, pb += db[i] > 0, nb += db[i] < 0;
  }
  if (pa == 3 || na == 3 || pb == 3 || nb == 3) return out;
  if ((pa == 0 && na == 0) || (pb == 0 && nb == 0)) {
    out.coplanar = true;
    return out;
  }
  auto cut = [](const Tri3& t, const double* d) {
    std::vector<Vec3> q;
    for (int i = 0; i < 3; ++i) {
      if (d[i] == 0) q.push_back(t.p[i]);
      const int j = (i + 1) % 3;
      if (d[i] * d[j] < 0) q.push_back(t.p[i] + (t.p[j] - t.p[i]) * (d[i] / (d[i] - d[j])));
    }
    return q;
  };
  auto qa = cut(a, da), qb = cut(b, db);
  if (qa.empty() || qb.empty()) return out;
  const Vec3 dir = a.n.cross(b.n).normalized();
  auto ends = [&](std::vector<Vec3>& q) {
    std::sort(q.begin(), q.end(), [&](auto& x, auto& y) { return x.dot(dir) < y.dot(dir); });
  };
  ends(qa), ends(qb);
  const Vec3 lo = qa.front().dot(dir) > qb.front().dot(dir) ? qa.front() : qb.front();
  const Vec3 hi = qa.back().dot(dir) < qb.back().dot(dir) ? qa.back() : qb.back();
  const double len = (hi - lo).dot(dir);
  if (len < -tol) return out;
  out.line.push_back(lo);
  if (len > tol) out.line.push_back(hi);
  return out;
}

// The part of the segment p-q inside a triangle in the same plane.
bool clip(const Tri3& t, Vec3& p, Vec3& q, double tol) {
  double lo = 0, hi = 1;
  const Vec3 d = q - p;
  for (int i = 0; i < 3; ++i) {
    const Vec3 in = t.n.cross(t.p[(i + 1) % 3] - t.p[i]).normalized();
    const double a = (p - t.p[i]).dot(in) + tol, b = d.dot(in);
    if (std::abs(b) < 1e-300) {
      if (a < 0) return false;
      continue;
    }
    const double s = -a / b;
    if (b > 0) lo = std::max(lo, s);
    else hi = std::min(hi, s);
  }
  if (hi < lo) return false;
  const Vec3 o = p;
  // The slack moves the ends out by up to tol; back onto the side where that happened.
  p = o + d * lo, q = o + d * hi;
  for (Vec3* x : {&p, &q})
    for (int i = 0; i < 3; ++i) {
      const Vec3 in = t.n.cross(t.p[(i + 1) % 3] - t.p[i]).normalized();
      const double a = (*x - t.p[i]).dot(in), b = d.dot(in);
      if (a < 0 && a > -2 * tol && std::abs(b) > 1e-6 * d.length()) *x = *x - d * (a / b);
    }
  return true;
}

double solidAngle(const Vec3& a, const Vec3& b, const Vec3& c) {
  const double A = a.length(), B = b.length(), C = c.length();
  return 2 * std::atan2(a.dot(b.cross(c)), A * B * C + a.dot(b) * C + b.dot(c) * A + c.dot(a) * B);
}

// A mesh as triangles over pooled points, cut by the other one.
struct Cut {
  const Mesh& m;
  std::vector<int> id;                      // pool point of each vertex
  std::vector<std::array<int, 3>> tri;      // pool points
  std::vector<int> face;                    // which face each came from
  std::vector<std::set<int>> points;        // met on each triangle
  std::vector<std::vector<std::array<int, 2>>> lines;
  std::vector<std::array<int, 3>> out;      // the new triangles
  std::vector<int> from;                    // which old triangle
  std::vector<int> patch;
  int patches = 0;

  Cut(const Mesh& mesh, Pool& pool) : m(mesh) {
    for (auto& p : m.v) id.push_back(pool.add(p));
    std::vector<int> f;
    for (auto& t : triangles(m, &f)) tri.push_back({id[t[0]], id[t[1]], id[t[2]]});
    face = std::move(f);
    points.resize(tri.size()), lines.resize(tri.size());
  }
  static bool degenerate(const std::array<int, 3>& t) { return t[0] == t[1] || t[1] == t[2] || t[0] == t[2]; }

  void retriangulate(Pool& pool) {
    // Points on an edge belong to every triangle there.
    std::map<std::array<int, 2>, std::set<int>> onEdge;
    auto key = [](int a, int b) { return std::array<int, 2>{std::min(a, b), std::max(a, b)}; };
    for (std::size_t i = 0; i < tri.size(); ++i) {
      if (degenerate(tri[i])) continue;
      if (!points[i].empty()) work::check();
      for (int p : points[i])
        for (int e = 0; e < 3; ++e) {
          const int a = tri[i][e], b = tri[i][(e + 1) % 3];
          if (p == a || p == b) continue;
          double s;
          if (toLine(pool.p[p], pool.p[a], pool.p[b], &s) <= pool.tol && s > 0 && s < 1) onEdge[key(a, b)].insert(p);
        }
    }
    std::set<std::array<int, 2>> wall;
    for (std::size_t i = 0; i < tri.size(); ++i) {
      if (i % 256 == 0) work::check();
      if (degenerate(tri[i])) continue;
      std::vector<int> ring;
      std::set<int> border[3];
      for (int e = 0; e < 3; ++e) {
        const int a = tri[i][e], b = tri[i][(e + 1) % 3];
        ring.push_back(a);
        border[e] = {a, b};
        if (auto it = onEdge.find(key(a, b)); it != onEdge.end()) {
          std::vector<int> k(it->second.begin(), it->second.end());
          const Vec3 o = pool.p[a], d = pool.p[b] - o;
          std::sort(k.begin(), k.end(), [&](int x, int y) { return (pool.p[x] - o).dot(d) < (pool.p[y] - o).dot(d); });
          for (int p : k)
            if (p != tri[i][(e + 2) % 3]) ring.push_back(p), border[e].insert(p);
        }
      }
      const std::set<int> onRing(ring.begin(), ring.end());
      auto walls = [&](int a, int b) { wall.insert(key(a, b)); };
      std::vector<std::array<int, 2>> inner;
      for (auto& l : lines[i]) {
        bool along = false;
        for (int e = 0; e < 3 && !along; ++e) {
          if (!border[e].count(l[0]) || !border[e].count(l[1])) continue;
          along = true;
          std::vector<int> k(border[e].begin(), border[e].end());
          const Vec3 o = pool.p[tri[i][e]], d = pool.p[tri[i][(e + 1) % 3]] - o;
          std::sort(k.begin(), k.end(), [&](int x, int y) { return (pool.p[x] - o).dot(d) < (pool.p[y] - o).dot(d); });
          auto a = std::find(k.begin(), k.end(), l[0]), b = std::find(k.begin(), k.end(), l[1]);
          if (a > b) std::swap(a, b);
          for (; a != b; ++a) walls(*a, *(a + 1));
        }
        if (!along) inner.push_back(l);
      }
      std::vector<int> free;
      for (int p : points[i])
        if (!onRing.count(p)) free.push_back(p);
      if (ring.size() == 3 && inner.empty() && free.empty()) {
        out.push_back(tri[i]), from.push_back(int(i));
        continue;
      }
      // Flat in the triangle's own plane.
      std::vector<int> ids = ring;
      ids.insert(ids.end(), free.begin(), free.end());
      std::unordered_map<int, int> local;
      for (std::size_t k = 0; k < ids.size(); ++k) local[ids[k]] = int(k);
      const Vec3 o = pool.p[tri[i][0]], x = (pool.p[tri[i][1]] - o).normalized();
      const Vec3 n = x.cross(pool.p[tri[i][2]] - o).normalized(), y = n.cross(x);
      std::vector<P2> p;
      for (int k : ids) p.push_back({(pool.p[k] - o).dot(x), (pool.p[k] - o).dot(y)});
      std::vector<int> loop(ring.size());
      std::iota(loop.begin(), loop.end(), 0);
      std::vector<std::array<int, 2>> ll;
      for (auto& l : inner) ll.push_back({local.at(l[0]), local.at(l[1])});
      const std::size_t had = p.size();
      auto r = flat(p, {loop}, ll);
      for (std::size_t k = had; k < p.size(); ++k) ids.push_back(pool.add(o + x * p[k][0] + y * p[k][1]));
      for (auto& t : r.tris) {
        std::array<int, 3> g{ids[t[0]], ids[t[1]], ids[t[2]]};
        if (!degenerate(g)) out.push_back(g), from.push_back(int(i));
      }
      std::set<std::array<int, 2>> rim;
      for (std::size_t k = 0; k < ring.size(); ++k) rim.insert(key(ring[k], ring[(k + 1) % ring.size()]));
      for (auto& e : r.fixed)
        if (auto k = key(ids[e[0]], ids[e[1]]); !rim.count(k)) walls(k[0], k[1]);
    }
    // Patches: across every edge that no line runs along.
    std::map<std::array<int, 2>, std::vector<int>> use;
    for (std::size_t i = 0; i < out.size(); ++i)
      for (int e = 0; e < 3; ++e) use[key(out[i][e], out[i][(e + 1) % 3])].push_back(int(i));
    patch.assign(out.size(), -1);
    for (std::size_t s = 0; s < out.size(); ++s) {
      if (patch[s] >= 0) continue;
      std::vector<int> g{int(s)};
      patch[s] = patches;
      for (std::size_t k = 0; k < g.size(); ++k)
        for (int e = 0; e < 3; ++e) {
          const auto q = key(out[g[k]][e], out[g[k]][(e + 1) % 3]);
          const auto& u = use[q];
          if (u.size() != 2 || wall.count(q)) continue;
          for (int z : u)
            if (patch[z] < 0) patch[z] = patches, g.push_back(z);
        }
      ++patches;
    }
  }

  // The chosen patches as a mesh over the pool, faces that stayed whole as they were.
  void take(Mesh& to, const Pool& pool, const std::vector<char>& keep, bool turned) const {
    std::vector<int> kept(tri.size(), 0), made(tri.size(), 0);
    for (std::size_t i = 0; i < out.size(); ++i) ++made[from[i]], kept[from[i]] += keep[patch[i]];
    std::unordered_map<int, int> now;
    auto v = [&](int p) {
      auto [it, fresh] = now.emplace(p, int(to.v.size()));
      if (fresh) to.v.push_back(pool.p[p]);
      return it->second;
    };
    auto put = [&](Mesh::Face f) {
      if (turned) f = f.quad() ? Mesh::Face{f.a, f.d, f.c, f.b} : Mesh::Face{f.a, f.c, f.b};
      to.f.push_back(f);
    };
    std::vector<char> done(tri.size(), 0);
    for (std::size_t i = 0; i < out.size(); ++i) {
      const int o = from[i];
      if (!keep[patch[i]] || done[o]) continue;
      // A quad whose two halves both came through whole.
      int mate = -1;
      for (int k : {o - 1, o + 1})
        if (k >= 0 && k < int(tri.size()) && face[k] == face[o]) mate = k;
      if (mate >= 0 && made[o] == 1 && made[mate] == 1 && kept[o] == 1 && kept[mate] == 1) {
        const auto& f = m.f[face[o]];
        put({v(id[f.a]), v(id[f.b]), v(id[f.c]), v(id[f.d])});
        done[o] = done[mate] = 1;
        continue;
      }
      put({v(out[i][0]), v(out[i][1]), v(out[i][2])});
    }
  }
};

double tolerance(const Mesh& a, const Mesh& b) {
  BBox x = box(a);
  x.add(box(b));
  return std::max(1e-6, x.diagonal() * 2e-9);
}

void cutBoth(Cut& a, Cut& b, Pool& pool, bool coplanar) {
  const Tree tree(triangleBoxes(pool.p, b.tri));
  const auto boxes = triangleBoxes(pool.p, a.tri);
  const double tol = pool.tol;
  std::vector<std::array<int, 2>> pairs;
  for (std::size_t i = 0; i < a.tri.size(); ++i, work::check())
    if (!Cut::degenerate(a.tri[i])) tree.each(boxes[i], tol, [&](int j) {
      if (!Cut::degenerate(b.tri[j])) pairs.push_back({int(i), j});
    });
  auto make = [&](const std::array<int, 3>& t) { return Tri3(pool.p[t[0]], pool.p[t[1]], pool.p[t[2]]); };
  auto point = [&](Cut& c, int t, int p) {
    if (p != c.tri[t][0] && p != c.tri[t][1] && p != c.tri[t][2]) c.points[t].insert(p);
  };
  auto segment = [&](Cut& c, int t, int p, int q) {
    point(c, t, p), point(c, t, q);
    if (p != q) c.lines[t].push_back({p, q});
  };
  for (auto [i, j] : pairs) {
    work::check();
    const Tri3 A = make(a.tri[i]), B = make(b.tri[j]);
    auto r = meeting(A, B, tol);
    if (r.coplanar) {
      if (!coplanar) continue;
      for (int e = 0; e < 3; ++e) {
        Vec3 p = B.p[e], q = B.p[(e + 1) % 3];
        if (clip(A, p, q, tol)) segment(a, i, pool.add(p), pool.add(q));
        p = A.p[e], q = A.p[(e + 1) % 3];
        if (clip(B, p, q, tol)) segment(b, j, pool.add(p), pool.add(q));
      }
    } else if (r.line.size() == 2) {
      const int p = pool.add(r.line[0]), q = pool.add(r.line[1]);
      segment(a, i, p, q), segment(b, j, p, q);
    } else if (r.line.size() == 1) {
      const int p = pool.add(r.line[0]);
      point(a, i, p), point(b, j, p);
    }
  }
  a.retriangulate(pool), b.retriangulate(pool);
}

enum class Where { Outside, Inside, Same, Opposite };

// Where each patch of `a` lies as seen from the mesh `other` (its triangles, facing out).
std::vector<Where> places(const Cut& a, const Cut& other, const Pool& pool) {
  std::vector<double> size(std::size_t(a.patches), -1);
  std::vector<int> best(std::size_t(a.patches), -1);
  for (std::size_t i = 0; i < a.out.size(); ++i) {
    const auto& t = a.out[i];
    const Vec3 u = pool.p[t[1]] - pool.p[t[0]], w = pool.p[t[2]] - pool.p[t[0]];
    // The widest triangle, judged by its area over its longest side.
    const double s = u.cross(w).length() / std::max({u.length(), w.length(), (u - w).length(), 1e-300});
    if (s > size[a.patch[i]]) size[a.patch[i]] = s, best[a.patch[i]] = int(i);
  }
  const Tree tree(triangleBoxes(pool.p, other.tri));
  std::vector<Where> out(std::size_t(a.patches), Where::Outside);
  for (int k = 0; k < a.patches; ++k) {
    work::check();
    const auto& t = a.out[best[k]];
    const Vec3 c = (pool.p[t[0]] + pool.p[t[1]] + pool.p[t[2]]) / 3;
    const Vec3 n = (pool.p[t[1]] - pool.p[t[0]]).cross(pool.p[t[2]] - pool.p[t[0]]).normalized();
    BBox q;
    q.add(c);
    int on = 0;
    tree.each(q, 4 * pool.tol, [&](int j) {
      if (on || Cut::degenerate(other.tri[j])) return;
      const Tri3 T(pool.p[other.tri[j][0]], pool.p[other.tri[j][1]], pool.p[other.tri[j][2]]);
      if (std::abs(T.off(c)) > 2 * pool.tol || std::abs(T.n.dot(n)) < 0.999) return;
      for (int e = 0; e < 3; ++e)
        if (T.n.cross(T.p[(e + 1) % 3] - T.p[e]).normalized().dot(c - T.p[e]) < -pool.tol) return;
      on = T.n.dot(n) > 0 ? 1 : -1;
    });
    if (on) {
      out[k] = on > 0 ? Where::Same : Where::Opposite;
      continue;
    }
    double w = 0;
    for (auto& s : other.tri) w += solidAngle(pool.p[s[0]] - c, pool.p[s[1]] - c, pool.p[s[2]] - c);
    out[k] = std::abs(w) / (4 * 3.14159265358979323846) > 0.5 ? Where::Inside : Where::Outside;
  }
  return out;
}

}  // namespace

std::vector<std::array<int, 3>> triangulate(std::vector<P2>& points, const std::vector<std::vector<int>>& borders,
                                            const std::vector<std::array<int, 2>>& lines) {
  if (!borders.empty()) return flat(points, borders, lines).tris;
  // The hull as the border, so that no flat triangle along it gets lost.
  std::vector<int> o(points.size());
  std::iota(o.begin(), o.end(), 0);
  std::sort(o.begin(), o.end(), [&](int a, int b) { return points[a] < points[b]; });
  o.erase(std::unique(o.begin(), o.end(), [&](int a, int b) { return points[a] == points[b]; }), o.end());
  if (o.size() < 3) return {};
  std::vector<int> hull;
  for (int pass = 0; pass < 2; ++pass) {
    const std::size_t start = hull.size();
    for (int i : o) {
      while (hull.size() >= start + 2 && turn(points[hull[hull.size() - 2]], points[hull.back()], points[i]) <= 0) hull.pop_back();
      hull.push_back(i);
    }
    hull.pop_back();
    std::reverse(o.begin(), o.end());
  }
  if (hull.size() < 3) return {};
  return flat(points, {hull}, lines).tris;
}

std::vector<std::vector<Vec3>> chained(std::vector<std::array<Vec3, 2>> segments, double tol) {
  Pool pool(tol);
  std::set<std::array<int, 2>> edges;
  for (auto& s : segments) {
    int a = pool.add(s[0]), b = pool.add(s[1]);
    if (a != b) edges.insert({std::min(a, b), std::max(a, b)});
  }
  std::map<int, std::set<int>> next;
  for (auto& e : edges) next[e[0]].insert(e[1]), next[e[1]].insert(e[0]);
  std::vector<std::vector<Vec3>> out;
  auto walk = [&](int start) {
    std::vector<int> c{start};
    for (;;) {
      auto& n = next[c.back()];
      if (n.empty()) break;
      // Straight on where several lines meet.
      int to = *n.begin();
      if (n.size() > 1 && c.size() > 1) {
        const Vec3 d = (pool.p[c.back()] - pool.p[c[c.size() - 2]]).normalized();
        double best = -2;
        for (int k : n)
          if (double s = (pool.p[k] - pool.p[c.back()]).normalized().dot(d); s > best) best = s, to = k;
      }
      n.erase(to), next[to].erase(c.back());
      c.push_back(to);
      if (to == start || next[to].size() > 1) break;
    }
    std::vector<Vec3> p;
    for (int k : c) p.push_back(pool.p[k]);
    if (p.size() > 1) out.push_back(p);
  };
  // Open ends and junctions first, then what is left are rings.
  for (int round = 0; round < 2; ++round)
    for (auto& [v, n] : next)
      while (!n.empty() && (round == 1 || n.size() != 2)) walk(v);
  // Points along a straight run say nothing.
  for (auto& c : out) {
    std::vector<Vec3> k;
    for (std::size_t i = 0; i < c.size(); ++i) {
      while (k.size() >= 2 && toLine(k.back(), k[k.size() - 2], c[i]) <= tol * 0.5) k.pop_back();
      k.push_back(c[i]);
    }
    c = std::move(k);
  }
  return out;
}

std::vector<std::vector<Vec3>> section(const Mesh& m, const Plane& p) {
  const Vec3 n = p.normal();
  const double tol = std::max(1e-7, box(m).diagonal() * 1e-10);
  std::vector<double> d(m.v.size());
  for (std::size_t i = 0; i < d.size(); ++i) {
    d[i] = (m.v[i] - p.origin).dot(n);
    if (std::abs(d[i]) < tol) d[i] = 0;
  }
  // A vertex on the plane counts as above it: every closed mesh gives closed lines this way.
  std::vector<std::array<Vec3, 2>> seg;
  for (auto& t : triangles(m)) {
    std::vector<Vec3> q;
    for (int i = 0; i < 3; ++i) {
      int a = t[i], b = t[(i + 1) % 3];
      if ((d[a] >= 0) == (d[b] >= 0)) continue;
      if (a > b) std::swap(a, b);  // the same rounding from both sides
      q.push_back(d[a] == 0 ? m.v[a] : d[b] == 0 ? m.v[b] : m.v[a] + (m.v[b] - m.v[a]) * (d[a] / (d[a] - d[b])));
    }
    if (q.size() == 2 && (q[0] - q[1]).length() > tol) seg.push_back({q[0], q[1]});
  }
  return chained(std::move(seg), std::max(1e-6, tol * 10));
}

namespace {
std::vector<std::vector<Vec3>> meetLines(const Mesh& a, const Mesh* b) {
  const Mesh& c = b ? *b : a;
  const double tol = tolerance(a, c);
  const auto ta = triangles(a), tb = triangles(c);
  const Tree tree(triangleBoxes(c.v, tb));
  const auto boxes = triangleBoxes(a.v, ta);
  std::vector<std::array<Vec3, 2>> seg;
  std::optional<Topology> topo;
  if (!b) topo.emplace(a);
  for (std::size_t i = 0; i < ta.size(); ++i, work::check())
    tree.each(boxes[i], tol, [&](int j) {
      if (!b) {
        if (j <= int(i)) return;
        // Neighbours touch, they don't cross: only count what is off their common corner.
        int common = 0;
        for (int x : ta[i])
          for (int y : tb[j]) common += topo->at[x] == topo->at[y];
        if (common >= 2) return;
        if (common == 1) {
          auto r = meeting(Tri3(a.v[ta[i][0]], a.v[ta[i][1]], a.v[ta[i][2]]), Tri3(c.v[tb[j][0]], c.v[tb[j][1]], c.v[tb[j][2]]), tol);
          if (r.line.size() == 2 && (r.line[0] - r.line[1]).length() > 100 * tol) seg.push_back({r.line[0], r.line[1]});
          return;
        }
      }
      auto r = meeting(Tri3(a.v[ta[i][0]], a.v[ta[i][1]], a.v[ta[i][2]]), Tri3(c.v[tb[j][0]], c.v[tb[j][1]], c.v[tb[j][2]]), tol);
      if (r.line.size() == 2) seg.push_back({r.line[0], r.line[1]});
    });
  return chained(std::move(seg), tol * 4);
}
}  // namespace

std::vector<std::vector<Vec3>> meet(const Mesh& a, const Mesh& b) { return meetLines(a, &b); }
std::vector<std::vector<Vec3>> selfMeet(const Mesh& m) { return meetLines(m, nullptr); }

Mesh boolean(const Mesh& a0, const Mesh& b0, Bool op) {
  const Mesh a = unified(a0), b = unified(b0);
  Pool pool(tolerance(a, b));
  Cut A(a, pool), B(b, pool);
  cutBoth(A, B, pool, true);
  const auto pa = places(A, B, pool), pb = places(B, A, pool);
  std::vector<char> ka, kb;
  for (auto w : pa)
    ka.push_back(op == Bool::Union ? w == Where::Outside || w == Where::Same
                 : op == Bool::Difference ? w == Where::Outside || w == Where::Opposite : w == Where::Inside || w == Where::Same);
  for (auto w : pb) kb.push_back(op == Bool::Union ? w == Where::Outside : w == Where::Inside);
  Mesh out;
  A.take(out, pool, ka, false);
  B.take(out, pool, kb, op == Bool::Difference);
  if (out.f.empty()) throw GeometryError(op == Bool::Intersection ? "the meshes do not overlap" : "nothing would be left of the mesh");
  return unwelded(welded(out, 180), 30);
}

std::vector<Mesh> split(const Mesh& a, const Mesh& b, int* outside) {
  Pool pool(tolerance(a, b));
  Cut A(a, pool), B(b, pool);
  cutBoth(A, B, pool, false);
  std::vector<Mesh> out, in;
  std::vector<Where> w;
  if (outside && closed(b)) w = places(A, B, pool);
  for (int k = 0; k < A.patches; ++k) {
    std::vector<char> keep(std::size_t(A.patches), 0);
    keep[k] = 1;
    Mesh m;
    A.take(m, pool, keep, false);
    if (m.f.empty()) continue;
    m = unwelded(m, 30);
    (!w.empty() && w[k] == Where::Inside ? in : out).push_back(std::move(m));
  }
  if (outside) *outside = int(out.size());
  for (auto& m : in) out.push_back(std::move(m));
  return out;
}

}  // namespace ak::mesh
