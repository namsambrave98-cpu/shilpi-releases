// Coarse triangles by local steps (take a point out, turn a side, move a corner, add one), each of which flattens its
// ring and carries every point of the mesh along, so the map from the mesh to the coarse triangles stays one to one.
// The triangles are then paired and each pair or single split at its middle into four-sided patches.
#include "wrap.hpp"

#include <queue>

namespace ak::reverse::wrap {
namespace {

struct P2 {
  double x = 0, y = 0;
  P2 operator+(P2 o) const { return {x + o.x, y + o.y}; }
  P2 operator-(P2 o) const { return {x - o.x, y - o.y}; }
  P2 operator*(double s) const { return {x * s, y * s}; }
};
double cross(P2 a, P2 b) { return a.x * b.y - a.y * b.x; }

class Coarse {
 public:
  explicit Coarse(const Even& e) : e_(e), t(e.t), dead(e.t.size(), 0), vt(e.p.size()), pts(e.t.size()), ptT(e.p.size(), -1), ptB(e.p.size()), line(e.line), fn(e.p.size()) {
    for (int i = 0; i < int(t.size()); ++i)
      for (int v : t[std::size_t(i)]) vt[std::size_t(v)].push_back(i);
    // sorted, so that the same mesh gives the same result however the map is laid out
    std::vector<std::uint64_t> keys;
    keys.reserve(line.size());
    for (auto& [k, kind] : line) keys.push_back(k);
    std::sort(keys.begin(), keys.end());
    for (auto k : keys) {
      const int a = int(k >> 32), b = int(k & 0xffffffffu);
      fn[std::size_t(a)].push_back(b), fn[std::size_t(b)].push_back(a);
    }
    holdCorners();
  }

  // Where a line turns sharply the corner stays. The turn is taken over a run each way, for the points beside a
  // corner lie too close to tell it from the sides next to them.
  std::vector<char> held;
  void holdCorners() {
    held.assign(e_.p.size(), 0);
    auto along = [&](int v, int next) {
      const double run = 0.12 * size(v);
      int last = v;
      double gone = 0;
      for (int step = 0; step < 1000; ++step) {
        gone += (P(next) - P(last)).length();
        const auto& l = fn[std::size_t(next)];
        if (gone >= run || l.size() != 2) break;
        const int on = l[0] == last ? l[1] : l[0];
        last = next, next = on;
      }
      return (P(next) - P(v)).normalized();
    };
    std::vector<double> turn(e_.p.size(), -2);  // the cosine between the two ways: -1 runs straight on
    for (std::size_t v = 0; v < fn.size(); ++v)
      if (fn[v].size() == 2) turn[v] = along(int(v), fn[v][0]).dot(along(int(v), fn[v][1]));
    for (std::size_t v = 0; v < fn.size(); ++v) {
      if (turn[v] <= -0.64) continue;
      // the sharpest point of its stretch
      bool best = true;
      for (int way : fn[v]) {
        int last = int(v), next = way;
        double gone = (P(next) - P(int(v))).length();
        while (best && gone < 0.12 * size(int(v))) {
          const auto& l = fn[std::size_t(next)];
          best = turn[std::size_t(next)] < turn[v] || (turn[std::size_t(next)] == turn[v] && std::size_t(next) > v);
          if (l.size() != 2) break;
          const int on = l[0] == last ? l[1] : l[0];
          gone += (P(on) - P(next)).length();
          last = next, next = on;
        }
        best = best && (turn[std::size_t(way)] < turn[v] || (turn[std::size_t(way)] == turn[v] && std::size_t(way) > v));
      }
      held[v] = best;
    }
  }

  const Even& e_;
  std::vector<Tri> t;
  std::vector<char> dead;
  std::vector<std::vector<int>> vt;               // triangles at each point
  std::vector<std::vector<int>> pts;              // points that lie on each triangle
  std::vector<int> ptT;                           // the triangle a point lies on
  std::vector<std::array<float, 3>> ptB;          // and where
  std::unordered_map<std::uint64_t, char> line;   // sides that are lines
  std::vector<std::vector<int>> fn;               // along which points a line runs on

  const Vec3& P(int v) const { return e_.p[std::size_t(v)]; }
  double size(int v) const { return e_.size[std::size_t(v)]; }
  bool onLine(int v) const { return e_.onLine[std::size_t(v)] != 0; }
  bool isLine(int a, int b) const {
    const auto& l = fn[std::size_t(a)];
    return !l.empty() && std::find(l.begin(), l.end(), b) != l.end();
  }
  double ratio(int a, int b) const { return (P(a) - P(b)).length() / std::min(size(a), size(b)); }
  Vec3 normal(int a, int b, int c) const { return (P(b) - P(a)).cross(P(c) - P(a)); }
  double quality(int a, int b, int c) const {
    const double l = (P(a) - P(b)).dot(P(a) - P(b)) + (P(b) - P(c)).dot(P(b) - P(c)) + (P(c) - P(a)).dot(P(c) - P(a));
    return l > 0 ? 2 * std::sqrt(3.0) * normal(a, b, c).length() / l : 0;
  }
  // the triangle looks the way the mesh does at its corners
  bool faces(int a, int b, int c, double least) const {
    const Vec3 n = normal(a, b, c).normalized();
    return n.dot(e_.n[std::size_t(a)]) > least && n.dot(e_.n[std::size_t(b)]) > least && n.dot(e_.n[std::size_t(c)]) > least;
  }
  bool adjacent(int a, int b) const {
    for (int x : vt[std::size_t(a)])
      for (int y : t[std::size_t(x)])
        if (y == b) return true;
    return false;
  }

  // The points round v in turn, the triangles between them, and (after flat) where they come to lie in the plane.
  struct Ring {
    std::vector<int> r, t;
    bool closed = true;
    std::vector<P2> q;
  };
  bool ring(int v, Ring& g) const {
    g.t.clear(), g.r.clear();
    const auto& at = vt[std::size_t(v)];
    const int m = int(at.size());
    if (m > 500 || !m) return false;  // the middle of a modelled disc has hundreds
    int a[500], b[500];
    for (int i = 0; i < m; ++i) {
      const Tri& x = t[std::size_t(at[std::size_t(i)])];
      const std::size_t k = x[0] == v ? 0 : x[1] == v ? 1 : 2;
      a[i] = x[(k + 1) % 3], b[i] = x[(k + 2) % 3];
    }
    int first = 0;
    for (int i = 0; i < m; ++i) {
      bool has = false;
      for (int j = 0; j < m; ++j) has |= b[j] == a[i];
      if (!has) {
        first = i;
        break;
      }
    }
    int c = first;
    for (int q = 0; q < m; ++q) {
      g.r.push_back(a[c]), g.t.push_back(at[std::size_t(c)]);
      int next = -1;
      for (int j = 0; j < m; ++j)
        if (a[j] == b[c]) {
          next = j;
          break;
        }
      if (next < 0) {
        g.r.push_back(b[c]);
        g.closed = false;
        return q == m - 1;
      }
      c = next;
    }
    g.closed = true;
    return c == first;
  }
  // The ring laid flat round v, angles stretched to go round once; a line through v stays straight.
  void flat(int v, Ring& g) const {
    const int m = int(g.t.size()), R = int(g.r.size());
    std::vector<double> angle(std::size_t(m) + 1, 0), to(std::size_t(m) + 1);
    for (int i = 0; i < m; ++i) {
      const Vec3 a = (P(g.r[std::size_t(i)]) - P(v)).normalized(), b = (P(g.r[std::size_t((i + 1) % R)]) - P(v)).normalized();
      angle[std::size_t(i + 1)] = angle[std::size_t(i)] + std::acos(std::clamp(a.dot(b), -1.0, 1.0));
    }
    const double all = std::max(angle[std::size_t(m)], 1e-9);
    if (!g.closed) {
      for (int i = 0; i <= m; ++i) to[std::size_t(i)] = angle[std::size_t(i)] / all * kPi;
    } else {
      std::vector<int> on;
      if (!fn[std::size_t(v)].empty())
        for (int i = 0; i < m; ++i)
          if (isLine(v, g.r[std::size_t(i)])) on.push_back(i);
      if (on.size() == 2) {
        const double A = angle[std::size_t(on[0])], B = angle[std::size_t(on[1])];
        for (int i = 0; i <= m; ++i) {
          const double x = angle[std::size_t(i)];
          if (i >= on[0] && i <= on[1]) to[std::size_t(i)] = (x - A) / std::max(B - A, 1e-9) * kPi;
          else if (i > on[1]) to[std::size_t(i)] = kPi + (x - B) / std::max(all - B + A, 1e-9) * kPi;
          else to[std::size_t(i)] = (x - A) / std::max(all - B + A, 1e-9) * kPi;
        }
      } else {
        for (int i = 0; i <= m; ++i) to[std::size_t(i)] = angle[std::size_t(i)] / all * 2 * kPi;
      }
    }
    g.q.resize(std::size_t(R));
    for (int i = 0; i < R; ++i) {
      const double l = (P(g.r[std::size_t(i)]) - P(v)).length();
      g.q[std::size_t(i)] = {l * std::cos(to[std::size_t(i)]), l * std::sin(to[std::size_t(i)])};
    }
  }

  struct Moved {
    int p;
    P2 q;
  };
  std::vector<Moved> moved;  // the points of a ring, in its plane
  void lift(int v, const Ring& g) {
    moved.clear();
    const std::size_t R = g.r.size();
    for (std::size_t i = 0; i < g.t.size(); ++i) {
      const std::size_t ti = std::size_t(g.t[i]);
      const Tri& x = t[ti];
      const std::size_t k = x[0] == v ? 0 : x[1] == v ? 1 : 2;
      const P2 a = g.q[i], b = g.q[(i + 1) % R];
      for (int p : pts[ti]) {
        const auto& B = ptB[std::size_t(p)];
        moved.push_back({p, a * B[(k + 1) % 3] + b * B[(k + 2) % 3]});
      }
    }
  }
  // Puts the moved points on the new triangles, each on the one it lies in, or nearest to.
  void drop(const std::vector<int>& ts, const std::vector<std::array<P2, 3>>& q) {
    for (int x : ts) pts[std::size_t(x)].clear();
    for (auto& m : moved) {
      double best = -1e300, bw[3] = {1, 0, 0};
      std::size_t bi = 0;
      for (std::size_t i = 0; i < ts.size(); ++i) {
        const P2 a = q[i][0], b = q[i][1], c = q[i][2];
        const double A = cross(b - a, c - a);
        if (A <= 0) continue;
        double w[3];
        w[0] = cross(b - m.q, c - m.q) / A, w[1] = cross(c - m.q, a - m.q) / A, w[2] = 1 - w[0] - w[1];
        const double lowest = std::min({w[0], w[1], w[2]});
        if (lowest > best) {
          best = lowest, bi = i;
          std::copy(w, w + 3, bw);
          if (lowest >= 0) break;
        }
      }
      double sum = 0;
      for (double& x : bw) x = std::max(x, 0.0), sum += x;
      if (sum <= 0) bw[0] = sum = 1;
      ptT[std::size_t(m.p)] = ts[bi];
      ptB[std::size_t(m.p)] = {float(bw[0] / sum), float(bw[1] / sum), float(bw[2] / sum)};
      pts[std::size_t(ts[bi])].push_back(m.p);
    }
  }
  void forget(int tri, int point) {
    auto& at = vt[std::size_t(point)];
    at.erase(std::find(at.begin(), at.end(), tri));
  }

  Ring g_;
  // v goes into w
  bool collapse(int v, int w, double maxRatio, double minQuality) {
    const std::size_t V = std::size_t(v);
    if (onLine(v)) {
      if (held[V] || fn[V].size() != 2 || !isLine(v, w)) return false;
      const Vec3 a = (P(fn[V][0]) - P(v)).normalized(), b = (P(fn[V][1]) - P(v)).normalized();
      const double la = (P(fn[V][0]) - P(v)).length(), lb = (P(fn[V][1]) - P(v)).length();
      if (a.dot(b) > -0.64 && std::min(la, lb) > 0.12 * size(v)) return false;
      if (isLine(fn[V][0], fn[V][1])) return false;
    }
    Ring& g = g_;
    if (!ring(v, g)) return false;
    const int R = int(g.r.size());
    int s = -1;
    for (int i = 0; i < R; ++i)
      if (g.r[std::size_t(i)] == w) s = i;
    if (s < 0 || (!g.closed && s != 0 && s != R - 1)) return false;
    // the link condition: nothing else is joined to both
    int common = 0;
    for (int x : g.r) {
      if (x == w) continue;
      common += adjacent(w, x);
    }
    if (common != (g.closed ? 2 : 1) || (g.closed && R <= 3)) return false;
    const bool tiny = ratio(v, w) < 0.3;  // specks may go whatever their shape
    flat(v, g);
    double q0 = 1;
    for (std::size_t i = 0; i < g.t.size(); ++i) q0 = std::min(q0, quality(v, g.r[i], g.r[(i + 1) % std::size_t(R)]));
    std::vector<int> ts;
    std::vector<std::array<P2, 3>> qs;
    for (std::size_t i = 0; i < g.t.size(); ++i) {
      const int a = g.r[i], b = g.r[(i + 1) % std::size_t(R)];
      if (a == w || b == w) continue;
      const P2 A = g.q[i], B = g.q[(i + 1) % std::size_t(R)], W = g.q[std::size_t(s)];
      const double area = cross(A - W, B - W);
      const double l = std::max((A.x - W.x) * (A.x - W.x) + (A.y - W.y) * (A.y - W.y), (B.x - W.x) * (B.x - W.x) + (B.y - W.y) * (B.y - W.y));
      if (area < (tiny ? 1e-4 : 0.05) * l) return false;
      const double q = quality(w, a, b);
      if (q < (tiny ? 1e-3 : minQuality) && q < q0) return false;
      if (!tiny && !faces(w, a, b, 0.35) && faces(v, a, b, 0.35)) return false;
      if (ratio(w, a) > maxRatio || ratio(w, b) > maxRatio) return false;
      const Tri& x = t[std::size_t(g.t[i])];
      std::array<P2, 3> c;
      for (std::size_t k = 0; k < 3; ++k) c[k] = x[k] == v ? W : x[k] == a ? A : B;
      ts.push_back(g.t[i]), qs.push_back(c);
    }
    if (ts.empty()) return false;
    lift(v, g);
    moved.push_back({v, {0, 0}});
    for (int x : g.t) {
      Tri& y = t[std::size_t(x)];
      if (y[0] == w || y[1] == w || y[2] == w) {
        dead[std::size_t(x)] = 1;
        pts[std::size_t(x)].clear(), pts[std::size_t(x)].shrink_to_fit();
        for (int u : y)
          if (u != v) forget(x, u);
      } else {
        for (int& u : y)
          if (u == v) u = w;
        vt[std::size_t(w)].push_back(x);
      }
    }
    vt[V].clear(), vt[V].shrink_to_fit();
    drop(ts, qs);
    if (!fn[V].empty()) {
      const int o = fn[V][0] == w ? fn[V][1] : fn[V][0];
      const char kind = line[edgeKey(v, w)];
      line.erase(edgeKey(v, w)), line.erase(edgeKey(v, o)), line[edgeKey(w, o)] = kind;
      for (int& x : fn[std::size_t(w)])
        if (x == v) x = o;
      for (int& x : fn[std::size_t(o)])
        if (x == v) x = w;
      fn[V].clear();
    }
    return true;
  }

  // The two triangles on side a-b, laid out in one plane: q = a, b, c (left of a to b), d.
  bool hinge(int a, int b, int& t0, int& t1, int& c, int& d, P2* q) const {
    t0 = t1 = -1;
    for (int x : vt[std::size_t(a)])
      for (std::size_t k = 0; k < 3; ++k) {
        const Tri& y = t[std::size_t(x)];
        if (y[k] == a && y[(k + 1) % 3] == b) t0 = x, c = y[(k + 2) % 3];
        if (y[k] == b && y[(k + 1) % 3] == a) t1 = x, d = y[(k + 2) % 3];
      }
    if (t0 < 0 || t1 < 0 || c == d) return false;
    const double l = (P(b) - P(a)).length();
    if (!(l > 0)) return false;
    const Vec3 along = (P(b) - P(a)) / l;
    auto lay = [&](int v, double side) {
      const Vec3 r = P(v) - P(a);
      const double u = r.dot(along);
      return P2{u, side * std::sqrt(std::max(r.dot(r) - u * u, 1e-20))};
    };
    q[0] = {0, 0}, q[1] = {l, 0}, q[2] = lay(c, 1), q[3] = lay(d, -1);
    return true;
  }
  // Turns the side a-b to c-d: where it makes better triangles, or evens out how many meet at the points.
  bool flip(int a, int b, bool force) {
    if (isLine(a, b)) return false;
    int t0, t1, c, d;
    P2 q[4];
    if (!hinge(a, b, t0, t1, c, d, q) || adjacent(c, d)) return false;
    const double A1 = cross(q[3] - q[0], q[2] - q[0]), A2 = cross(q[2] - q[1], q[3] - q[1]);
    const double l = (P(a) - P(b)).length();
    if (A1 < 0.05 * l * l * .25 || A2 < 0.05 * l * l * .25) return false;
    if (!force) {
      auto angle = [](P2 p, P2 x, P2 y) {
        x = x - p, y = y - p;
        return std::atan2(std::abs(cross(x, y)), x.x * y.x + x.y * y.y);
      };
      const double delaunay = angle(q[2], q[0], q[1]) + angle(q[3], q[0], q[1]) - kPi;
      auto uneven = [&](int v, int change) {
        const int i = int(vt[std::size_t(v)].size()) + change, ideal = onLine(v) ? 4 : 6;
        return (i - ideal) * (i - ideal);
      };
      const int worse = uneven(a, -1) + uneven(b, -1) + uneven(c, 1) + uneven(d, 1) - uneven(a, 0) - uneven(b, 0) - uneven(c, 0) - uneven(d, 0);
      if (!(delaunay > 0.02 && worse <= 2) && !(worse < 0 && delaunay > -0.5)) return false;
      if (vt[std::size_t(a)].size() <= 3 || vt[std::size_t(b)].size() <= 3) return false;
    }
    if (!faces(a, d, c, 0.3) || !faces(b, c, d, 0.3)) return false;
    moved.clear();
    for (int side = 0; side < 2; ++side) {
      const std::size_t ti = std::size_t(side ? t1 : t0);
      const Tri& x = t[ti];
      for (int p : pts[ti]) {
        P2 s;
        for (std::size_t k = 0; k < 3; ++k) s = s + (x[k] == a ? q[0] : x[k] == b ? q[1] : x[k] == c ? q[2] : q[3]) * ptB[std::size_t(p)][k];
        moved.push_back({p, s});
      }
    }
    t[std::size_t(t0)] = {a, d, c}, t[std::size_t(t1)] = {b, c, d};
    forget(t1, a), forget(t0, b);
    vt[std::size_t(c)].push_back(t1), vt[std::size_t(d)].push_back(t0);
    drop({t0, t1}, {{q[0], q[3], q[2]}, {q[1], q[2], q[3]}});
    return true;
  }

  // Moves a corner to the point of the mesh nearest the middle of its ring.
  bool place(int v) {
    Ring& g = g_;
    if (onLine(v) || !ring(v, g) || !g.closed) return false;
    flat(v, g);
    lift(v, g);
    const std::size_t R = g.r.size();
    P2 middle;
    double all = 0;
    for (std::size_t i = 0; i < R; ++i) {
      const P2 a = g.q[i], b = g.q[(i + 1) % R];
      double w = std::abs(cross(a, b));
      const double l = std::min(size(g.r[i]), size(g.r[(i + 1) % R]));
      w /= l * l;
      middle = middle + (a + b) * (w / 3);
      all += w;
    }
    if (!(all > 0)) return false;
    middle = middle * (1 / all);
    int best = -1;
    double bd = (middle.x * middle.x + middle.y * middle.y) * 0.8;
    P2 bq;
    for (auto& m : moved) {
      if (onLine(m.p)) continue;
      const double d = (m.q.x - middle.x) * (m.q.x - middle.x) + (m.q.y - middle.y) * (m.q.y - middle.y);
      if (d < bd) bd = d, best = m.p, bq = m.q;
    }
    if (best < 0) return false;
    double q0 = 1, q1 = 1;
    for (std::size_t i = 0; i < R; ++i) {
      const int a = g.r[i], b = g.r[(i + 1) % R];
      if (cross(g.q[i] - bq, g.q[(i + 1) % R] - bq) <= 1e-9 * size(v) * size(v)) return false;
      q0 = std::min(q0, quality(v, a, b)), q1 = std::min(q1, quality(best, a, b));
      if (!faces(best, a, b, 0.3) && faces(v, a, b, 0.3)) return false;
    }
    if (q1 < q0 && q1 < 0.5) return false;
    for (std::size_t i = 0; i < moved.size(); ++i)
      if (moved[i].p == best) {
        moved[i] = moved.back();
        moved.pop_back();
        break;
      }
    moved.push_back({v, {0, 0}});
    std::vector<std::array<P2, 3>> qs;
    for (std::size_t i = 0; i < R; ++i) {
      Tri& x = t[std::size_t(g.t[i])];
      std::array<P2, 3> c;
      for (std::size_t k = 0; k < 3; ++k) {
        if (x[k] == v) x[k] = best, c[k] = bq;
        else c[k] = x[k] == g.r[i] ? g.q[i] : g.q[(i + 1) % R];
      }
      qs.push_back(c);
    }
    vt[std::size_t(best)] = vt[std::size_t(v)];
    vt[std::size_t(v)].clear();
    ptT[std::size_t(best)] = -1;
    drop(g.t, qs);
    return true;
  }
  // A point inside a triangle becomes a corner.
  bool insert(int p) {
    const int x = ptT[std::size_t(p)];
    if (x < 0 || onLine(p)) return false;
    const Tri T = t[std::size_t(x)];
    const auto B = ptB[std::size_t(p)];
    if (std::min({B[0], B[1], B[2]}) < 0.02f) return false;
    const double l = (P(T[1]) - P(T[0])).length();
    if (!(l > 0)) return false;
    const Vec3 along = (P(T[1]) - P(T[0])) / l, r = P(T[2]) - P(T[0]);
    const double u = r.dot(along);
    const P2 q[3] = {{0, 0}, {l, 0}, {u, std::sqrt(std::max(r.dot(r) - u * u, 1e-20))}};
    const P2 c = q[0] * B[0] + q[1] * B[1] + q[2] * B[2];
    moved.clear();
    for (int y : pts[std::size_t(x)])
      if (y != p) {
        const auto& b = ptB[std::size_t(y)];
        moved.push_back({y, q[0] * b[0] + q[1] * b[1] + q[2] * b[2]});
      }
    const int y = int(t.size());
    t.push_back({p, T[1], T[2]}), t.push_back({p, T[2], T[0]});
    dead.push_back(0), dead.push_back(0);
    pts.emplace_back(), pts.emplace_back();
    t[std::size_t(x)] = {p, T[0], T[1]};
    forget(x, T[2]);
    vt[std::size_t(T[2])].push_back(y), vt[std::size_t(T[2])].push_back(y + 1);
    vt[std::size_t(T[1])].push_back(y), vt[std::size_t(T[0])].push_back(y + 1);
    vt[std::size_t(p)] = {x, y, y + 1};
    ptT[std::size_t(p)] = -1;
    drop({x, y, y + 1}, {{c, q[0], q[1]}, {c, q[1], q[2]}, {c, q[2], q[0]}});
    return true;
  }

  // Takes out the shortest sides (for their size) first, while they are shorter than `stop`.
  void shrink(double stop, double maxRatio, double minQuality) {
    struct Q {
      float r;
      int a, b;
      bool operator<(const Q& o) const { return r != o.r ? r > o.r : a != o.a ? a > o.a : b > o.b; }
    };
    std::priority_queue<Q> q;
    for (std::size_t i = 0; i < t.size(); ++i) {
      if (dead[i]) continue;
      for (std::size_t k = 0; k < 3; ++k) {
        const int a = t[i][k], b = t[i][(k + 1) % 3];
        const double r = ratio(a, b);
        if ((a < b || isLine(a, b)) && r < stop) q.push({float(r), a, b});
      }
    }
    std::size_t done = 0;
    while (!q.empty()) {
      const auto [r, a, b] = q.top();
      q.pop();
      if (vt[std::size_t(a)].empty() || vt[std::size_t(b)].empty() || std::abs(ratio(a, b) - r) > 1e-5 * r || !adjacent(a, b)) continue;
      if ((++done & 0x3ffff) == 0) work::check();
      int v = a, w = b;
      if (size(a) < size(b)) std::swap(v, w);
      if (onLine(v) && !onLine(w)) std::swap(v, w);
      int kept;
      if (collapse(v, w, maxRatio, minQuality)) kept = w;
      else if (collapse(w, v, maxRatio, minQuality)) kept = v;
      else continue;
      for (int x : vt[std::size_t(kept)])
        for (int y : t[std::size_t(x)])
          if (y != kept) {
            const double z = ratio(kept, y);
            if (z < stop) q.push({float(z), kept, y});
          }
    }
  }
  void flipAll() {
    for (std::size_t i = 0; i < t.size(); ++i)
      if (!dead[i])
        for (std::size_t q = 0; q < 3; ++q)
          if (t[i][q] < t[i][(q + 1) % 3]) flip(t[i][q], t[i][(q + 1) % 3], false);
  }
  void placeAll() {
    for (std::size_t v = 0; v < vt.size(); ++v)
      if (!vt[v].empty()) place(int(v));
  }
};

}  // namespace

Layout coarsen(const Even& e, const Progress& progress) {
  Coarse c(e);
  const std::size_t N = e.p.size();
  auto tell = [&] {
    if (progress) progress("");
  };
  c.shrink(0.25, 0.8, 0.15);
  tell();
  for (const double stop : {0.5, 0.7}) {
    c.flipAll(), c.flipAll();
    c.placeAll();
    c.shrink(stop, 1.5, 0.2);
    tell();
  }
  for (int round = 0; round < 8; ++round) {
    // long sides get a corner in the middle
    std::vector<std::array<int, 2>> longer;
    for (std::size_t i = 0; i < c.t.size(); ++i)
      if (!c.dead[i])
        for (std::size_t q = 0; q < 3; ++q) {
          const int a = c.t[i][q], b = c.t[i][(q + 1) % 3];
          if (a < b && c.ratio(a, b) > 1.45) longer.push_back({a, b});
        }
    for (const auto& [a, b] : longer) {
      int t0, t1, x, y;
      P2 q[4];
      if (c.isLine(a, b) || !c.hinge(a, b, t0, t1, x, y, q)) continue;
      const double l = q[1].x;
      double best = 0.04 * l * l;
      int at = -1;
      for (int side = 0; side < 2; ++side) {
        const std::size_t ti = std::size_t(side ? t1 : t0);
        for (int p : c.pts[ti]) {
          P2 s;
          for (std::size_t k = 0; k < 3; ++k) {
            const int v = c.t[ti][k];
            s = s + (v == a ? q[0] : v == b ? q[1] : v == x ? q[2] : q[3]) * c.ptB[std::size_t(p)][k];
          }
          const auto& B = c.ptB[std::size_t(p)];
          const double d = (s.x - l / 2) * (s.x - l / 2) + s.y * s.y;
          if (d < best && !c.onLine(p) && std::min({B[0], B[1], B[2]}) >= 0.02f) best = d, at = p;
        }
      }
      if (at >= 0 && c.insert(at)) c.flip(a, b, true);
    }
    for (int z = 0; z < 3; ++z) c.flipAll();
    c.placeAll(), c.placeAll();
    c.shrink(round < 6 ? 0.68 : 0.5, 1.45, 0.3);
    tell();
  }

  // ---- pairs of triangles become quads
  std::vector<int> live;
  for (std::size_t i = 0; i < c.t.size(); ++i)
    if (!c.dead[i]) live.push_back(int(i));
  std::vector<int> mate(c.t.size(), -1);
  std::vector<std::vector<std::pair<int, double>>> can(c.t.size());  // who each could pair with, and how badly
  {
    std::vector<std::pair<std::uint64_t, int>> sides;
    sides.reserve(live.size() * 3);
    for (int i : live)
      for (std::size_t q = 0; q < 3; ++q) sides.push_back({edgeKey(c.t[std::size_t(i)][q], c.t[std::size_t(i)][(q + 1) % 3]), i});
    std::sort(sides.begin(), sides.end());
    struct Pair {
      double s;
      int a, b;
    };
    std::vector<Pair> pairs;
    for (std::size_t i = 0; i + 1 < sides.size(); ++i) {
      if (sides[i].first != sides[i + 1].first) continue;
      const int a = int(sides[i].first >> 32), b = int(sides[i].first & 0xffffffffu);
      if (c.isLine(a, b)) continue;
      int t0, t1, m, n;
      P2 q[4];
      if (!c.hinge(a, b, t0, t1, m, n, q)) continue;
      const P2 o[4] = {q[0], q[3], q[1], q[2]};
      double off = 0;  // how far from square the worst corner is
      for (int z = 0; z < 4; ++z) {
        const P2 u = o[(z + 1) % 4] - o[z], w = o[(z + 3) % 4] - o[z];
        double angle = std::atan2(cross(u, w), u.x * w.x + u.y * w.y) * 180 / kPi;
        if (angle < 0) angle += 360;
        off = std::max(off, std::abs(angle - 90));
      }
      if (off > 72) continue;
      const Tri &x = c.t[std::size_t(t0)], &y = c.t[std::size_t(t1)];
      const double bend = angleBetween(c.normal(x[0], x[1], x[2]), c.normal(y[0], y[1], y[2]));
      const double s = off + 0.3 * bend;
      pairs.push_back({s, t0, t1});
      can[std::size_t(t0)].push_back({t1, s}), can[std::size_t(t1)].push_back({t0, s});
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.s < b.s; });
    for (const Pair& p : pairs)
      if (mate[std::size_t(p.a)] < 0 && mate[std::size_t(p.b)] < 0) mate[std::size_t(p.a)] = p.b, mate[std::size_t(p.b)] = p.a;
  }
  {  // longer and longer chains of changes until few are left alone
    std::vector<int> seen(c.t.size(), 0);
    int stamp = 0;
    auto augment = [&](auto&& self, int x, int depth) -> bool {
      seen[std::size_t(x)] = stamp;
      for (const auto& [y, s] : can[std::size_t(x)]) {
        if (mate[std::size_t(x)] == y || seen[std::size_t(y)] == stamp) continue;
        if (mate[std::size_t(y)] < 0) {
          mate[std::size_t(x)] = y, mate[std::size_t(y)] = x;
          return true;
        }
        const int z = mate[std::size_t(y)];
        if (depth <= 0 || seen[std::size_t(z)] == stamp) continue;
        seen[std::size_t(y)] = stamp;
        mate[std::size_t(z)] = -1;
        if (self(self, z, depth - 1)) {
          mate[std::size_t(x)] = y, mate[std::size_t(y)] = x;
          return true;
        }
        mate[std::size_t(z)] = y;
      }
      return false;
    };
    for (int depth : {1, 3, 8, 20})
      for (int i : live)
        if (mate[std::size_t(i)] < 0) ++stamp, augment(augment, i, depth);
  }
  // How many polygons meet at a point, as the pairs stand.
  std::vector<int> polygons;
  auto meets = [&](int v) {
    polygons.clear();
    for (int x : c.vt[std::size_t(v)]) {
      const int r = mate[std::size_t(x)] < 0 ? x : std::min(x, mate[std::size_t(x)]);
      if (std::find(polygons.begin(), polygons.end(), r) == polygons.end()) polygons.push_back(r);
    }
    return int(polygons.size());
  };
  // No corner may end up with two patches only. Parting a pair that meets there on both sides gives it more; parting
  // one whose other half lies elsewhere would not. Parting changes the count at other corners, so until none is left.
  auto noTwos = [&] {
    for (bool again = true; again;) {
      again = false;
      for (std::size_t v = 0; v < N; ++v) {
        if (c.vt[v].empty() || c.onLine(int(v)) || meets(int(v)) > 2) continue;
        for (int x : c.vt[v]) {
          const int y = mate[std::size_t(x)];
          if (y < 0 || std::find(c.vt[v].begin(), c.vt[v].end(), y) == c.vt[v].end()) continue;
          mate[std::size_t(x)] = mate[std::size_t(y)] = -1;
          again = true;
          break;
        }
      }
    }
  };
  noTwos();
  // Nor may seven or more meet at one: drawn out into thin wedges there, the patches ripple. Two triangles side by side
  // at such a point become a pair (their partners, if any, lie elsewhere and are left alone), the squarest that leaves
  // every other point round them with no fewer than three and no more than six.
  for (int pass = 0; pass < 3; ++pass)
    for (std::size_t v = 0; v < N; ++v) {
      if (c.vt[v].size() < 7 || c.onLine(int(v)) || meets(int(v)) < 7) continue;
      const auto& here = c.vt[v];
      auto at = [&](int t) { return std::find(here.begin(), here.end(), t) != here.end(); };
      double least = 1e30;
      int first = -1, second = -1;
      for (int x : here)
        for (const auto& [y, cost] : can[std::size_t(x)]) {
          if (mate[std::size_t(x)] == y || !at(y)) continue;
          double all = cost;
          bool fits = true;
          for (int z : {x, y}) {
            const int w = mate[std::size_t(z)];
            if (w < 0) continue;
            fits = fits && !at(w);
            all += 30;
            for (int q : c.t[std::size_t(w)]) fits = fits && (q == int(v) || c.onLine(q) || meets(q) < 6);
          }
          for (int q : c.t[std::size_t(x)])  // the ends of the side taken out lose one
            if (q != int(v) && !c.onLine(q) && std::find(c.t[std::size_t(y)].begin(), c.t[std::size_t(y)].end(), q) != c.t[std::size_t(y)].end())
              fits = fits && meets(q) > 3;
          if (fits && all < least) least = all, first = x, second = y;
        }
      if (first < 0) continue;
      for (int z : {first, second})
        if (mate[std::size_t(z)] >= 0) mate[std::size_t(mate[std::size_t(z)])] = -1;
      mate[std::size_t(first)] = second, mate[std::size_t(second)] = first;
    }
  noTwos();

  // ---- each split at its middle: patches
  Layout L;
  std::vector<int> corner(N, -1);
  auto cornerAt = [&](int v) {
    if (corner[std::size_t(v)] < 0) corner[std::size_t(v)] = L.corners++;
    return corner[std::size_t(v)];
  };
  std::unordered_map<std::uint64_t, int> middle;
  auto middleOf = [&](int a, int b) {
    const auto [it, fresh] = middle.try_emplace(edgeKey(a, b), L.corners);
    if (fresh) ++L.corners;
    return it->second;
  };
  struct Poly {
    std::vector<int> v;
    std::vector<P2> q;
    int tri[2] = {-1, -1};
    std::array<P2, 3> tq[2];
    int first = 0;
  };
  std::vector<Poly> polys;
  std::vector<int> polyOf(c.t.size(), -1);
  for (int i : live) {
    if (polyOf[std::size_t(i)] >= 0) continue;
    Poly p;
    const int j = mate[std::size_t(i)];
    if (j < 0) {
      const Tri T = c.t[std::size_t(i)];
      const double l = (c.P(T[1]) - c.P(T[0])).length();
      const Vec3 along = (c.P(T[1]) - c.P(T[0])) / std::max(l, 1e-300), r = c.P(T[2]) - c.P(T[0]);
      const double u = r.dot(along);
      p.v = {T[0], T[1], T[2]};
      p.q = {{0, 0}, {l, 0}, {u, std::sqrt(std::max(r.dot(r) - u * u, 1e-20))}};
      p.tri[0] = i;
      p.tq[0] = {p.q[0], p.q[1], p.q[2]};
    } else {
      int a = -1, b = -1;
      for (std::size_t q = 0; q < 3; ++q) {
        const int x = c.t[std::size_t(i)][q], y = c.t[std::size_t(i)][(q + 1) % 3];
        const Tri& o = c.t[std::size_t(j)];
        if (std::find(o.begin(), o.end(), x) != o.end() && std::find(o.begin(), o.end(), y) != o.end()) a = x, b = y;
      }
      int t0, t1, m, n;
      P2 q[4];
      c.hinge(a, b, t0, t1, m, n, q);
      p.v = {a, n, b, m};
      p.q = {q[0], q[3], q[1], q[2]};
      p.tri[0] = t0, p.tri[1] = t1;
      for (int side = 0; side < 2; ++side)
        for (std::size_t k = 0; k < 3; ++k) {
          const int v = c.t[std::size_t(side ? t1 : t0)][k];
          p.tq[side][k] = v == a ? q[0] : v == b ? q[1] : v == m ? q[2] : q[3];
        }
      polyOf[std::size_t(j)] = int(polys.size());
    }
    polyOf[std::size_t(i)] = int(polys.size());
    polys.push_back(std::move(p));
  }
  for (auto& p : polys) {
    const int n = int(p.v.size()), centre = L.corners++;
    p.first = int(L.p.size());
    for (int z = 0; z < n; ++z) {
      Patch x;
      const int a = p.v[std::size_t(z)], b = p.v[std::size_t((z + 1) % n)], d = p.v[std::size_t((z + n - 1) % n)];
      x.v = {cornerAt(a), middleOf(a, b), centre, middleOf(d, a)};
      x.line[0] = c.isLine(a, b), x.line[3] = c.isLine(d, a);
      L.p.push_back(x);
    }
  }
  {  // who lies across each side
    std::vector<std::pair<std::uint64_t, int>> sides;
    sides.reserve(L.p.size() * 4);
    for (int f = 0; f < int(L.p.size()); ++f)
      for (int s = 0; s < 4; ++s) sides.push_back({edgeKey(L.p[std::size_t(f)].v[std::size_t(s)], L.p[std::size_t(f)].v[std::size_t((s + 1) % 4)]), f * 4 + s});
    std::sort(sides.begin(), sides.end());
    for (std::size_t i = 0; i + 1 < sides.size(); ++i) {
      if (sides[i].first != sides[i + 1].first) continue;
      const int a = sides[i].second, b = sides[i + 1].second;
      L.p[std::size_t(a / 4)].nb[std::size_t(a % 4)] = b / 4, L.p[std::size_t(a / 4)].ns[std::size_t(a % 4)] = b % 4;
      L.p[std::size_t(b / 4)].nb[std::size_t(b % 4)] = a / 4, L.p[std::size_t(b / 4)].ns[std::size_t(b % 4)] = a % 4;
    }
    for (auto& p : L.p)
      for (std::size_t s = 0; s < 4; ++s)
        if (p.nb[s] < 0) p.line[s] = 1;
  }
  // round each corner: its patches in turn
  {
    const std::size_t V = std::size_t(L.corners);
    L.fan.resize(V), L.open.assign(V, 0), L.creased.assign(V, 0);
    std::vector<std::pair<int, int>> start(V, {-1, -1});
    for (int f = 0; f < int(L.p.size()); ++f)
      for (int s = 0; s < 4; ++s) {
        const std::size_t F = std::size_t(f), S = std::size_t(s);
        const std::size_t v = std::size_t(L.p[F].v[S]);
        if (start[v].first < 0 || L.p[F].nb[S] < 0) start[v] = {f, s};
        if (L.p[F].line[S]) L.creased[v] = L.creased[std::size_t(L.p[F].v[(S + 1) % 4])] = 1;
      }
    for (std::size_t v = 0; v < V; ++v) {
      auto [f, s] = start[v];
      const int f0 = f, s0 = s;
      do {
        L.fan[v].push_back({f, s});
        const std::size_t before = std::size_t((s + 3) % 4);
        const int g = L.p[std::size_t(f)].nb[before];
        if (g < 0) {
          L.open[v] = 1;
          break;
        }
        s = L.p[std::size_t(f)].ns[before];
        f = g;
      } while ((f != f0 || s != s0) && L.fan[v].size() < L.p.size());
    }
  }

  // ---- where each point lies on the patches
  L.at.resize(N), L.pin.assign(N, 0);
  auto locate = [&](int ti, std::array<float, 3> B) {
    const Poly& p = polys[std::size_t(polyOf[std::size_t(ti)])];
    const int side = p.tri[0] == ti ? 0 : 1;
    const P2 q = p.tq[side][0] * B[0] + p.tq[side][1] * B[1] + p.tq[side][2] * B[2];
    const int n = int(p.v.size());
    P2 centre;
    for (auto& z : p.q) centre = centre + z * (1.0 / n);
    Spot best;
    double out = 1e300;
    for (int z = 0; z < n; ++z) {  // which quarter holds it, and where in it (Newton on the bilinear map)
      const P2 a = p.q[std::size_t(z)], b = (a + p.q[std::size_t((z + 1) % n)]) * .5, d = (a + p.q[std::size_t((z + n - 1) % n)]) * .5;
      double u = .5, v = .5;
      for (int k = 0; k < 12; ++k) {
        const P2 r = a * ((1 - u) * (1 - v)) + b * (u * (1 - v)) + centre * (u * v) + d * ((1 - u) * v) - q;
        const P2 du = (b - a) * (1 - v) + (centre - d) * v, dv = (d - a) * (1 - u) + (centre - b) * u;
        const double D = cross(du, dv);
        if (std::abs(D) < 1e-300) break;
        u = std::clamp(u - cross(r, dv) / D, -.5, 1.5), v = std::clamp(v - cross(du, r) / D, -.5, 1.5);
      }
      const double o = std::max({-u, u - 1, -v, v - 1});
      if (o < out) out = o, best = {p.first + z, std::clamp(u, 0.0, 1.0), std::clamp(v, 0.0, 1.0)};
    }
    return best;
  };
  // A point of a line lies on a side of a triangle: its place on that side is told straight off. Looked for among
  // the quarters, one that does not touch the side can claim it, and the point then comes loose from the line.
  auto onSide = [&](std::size_t i, Spot& out) {
    const int ti = c.ptT[i];
    const Tri& x = c.t[std::size_t(ti)];
    const auto& B = c.ptB[i];
    const Poly& p = polys[std::size_t(polyOf[std::size_t(ti)])];
    const int n = int(p.v.size());
    for (std::size_t k = 0; k < 3; ++k) {
      const int a = x[(k + 1) % 3], b = x[(k + 2) % 3];
      if (B[k] > 1e-3f || !c.isLine(a, b)) continue;
      const double wa = B[(k + 1) % 3], wb = B[(k + 2) % 3];
      const double along = wb / std::max(wa + wb, 1e-300);
      for (int z = 0; z < n; ++z) {
        const int here = p.v[std::size_t(z)], next = p.v[std::size_t((z + 1) % n)];
        if (!((here == a && next == b) || (here == b && next == a))) continue;
        const double t = here == a ? along : 1 - along;  // from the side's first corner
        if (t <= .5) out = {p.first + z, std::min(2 * t, 1.0), 0};
        else out = {p.first + (z + 1) % n, 0, std::min(2 * (1 - t), 1.0)};
        return true;
      }
    }
    return false;
  };
  pieces(N, 2000, [&](std::size_t lo, std::size_t hi) {
    for (std::size_t i = lo; i < hi; ++i) {
      if (!c.vt[i].empty()) {
        const int ti = c.vt[i][0];
        std::array<float, 3> B{0, 0, 0};
        for (std::size_t q = 0; q < 3; ++q)
          if (c.t[std::size_t(ti)][q] == int(i)) B[q] = 1;
        L.at[i] = locate(ti, B);
        if (e.onLine[i]) L.pin[i] = 2;
      } else {
        if (!e.onLine[i] || !onSide(i, L.at[i])) L.at[i] = locate(c.ptT[i], c.ptB[i]);
        if (e.onLine[i]) L.pin[i] = 1;
      }
    }
  });
  // points of lines go right onto a side with a line
  for (std::size_t i = 0; i < N; ++i) {
    if (L.pin[i] != 1) continue;
    Spot& s = L.at[i];
    const double d[4] = {s.v, 1 - s.u, 1 - s.v, s.u};
    int best = -1;
    for (int q = 0; q < 4; ++q)
      if (L.p[std::size_t(s.f)].line[std::size_t(q)] && (best < 0 || d[q] < d[best])) best = q;
    if (best < 0 || d[best] > 1e-3) {
      L.pin[i] = 0;
      continue;
    }
    if (best == 0) s.v = 0;
    else if (best == 1) s.u = 1;
    else if (best == 2) s.v = 1;
    else s.u = 0;
  }
  tell();
  return L;
}

}  // namespace ak::reverse::wrap
