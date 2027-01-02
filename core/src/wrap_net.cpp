// One control net for all the patches together. What is free are the points of a coarser net (as in Catmull-Clark
// subdivision, so that it runs on smoothly across patch borders, also round corners of three or five), every patch's
// bicubic control points are sums of them, and one least squares solve sets them from all the mesh's points at once.
#include "wrap.hpp"

#include <atomic>

namespace ak::reverse::wrap {
namespace {

// The four cubic basis functions (and two derivatives) that count at t in [0, 1] of a clamped uniform spline of
// `k` spans, and the first of them.
void basis(int k, double t, int& at, double* b, double* d1 = nullptr, double* d2 = nullptr) {
  const double x = t * k;
  const int span = std::clamp(int(x), 0, k - 1);
  at = span;
  auto knot = [&](int i) { return double(std::clamp(i - 3, 0, k)); };
  const int m = span + 3;
  double N[4][4], left[4], right[4];
  N[0][0] = 1;
  for (int j = 1; j <= 3; ++j) {
    left[j] = x - knot(m + 1 - j), right[j] = knot(m + j) - x;
    double saved = 0;
    for (int r = 0; r < j; ++r) {
      N[j][r] = right[r + 1] + left[j - r];
      const double temp = N[r][j - 1] / N[j][r];
      N[r][j] = saved + right[r + 1] * temp;
      saved = left[j - r] * temp;
    }
    N[j][j] = saved;
  }
  for (int j = 0; j < 4; ++j) b[j] = N[j][3];
  if (!d1) return;
  double a[2][4];
  double* D[3] = {nullptr, d1, d2};
  for (int r = 0; r <= 3; ++r) {
    int s1 = 0, s2 = 1;
    a[0][0] = 1;
    for (int q = 1; q <= 2; ++q) {
      double d = 0;
      const int rk = r - q, pk = 3 - q;
      if (r >= q) a[s2][0] = a[s1][0] / N[pk + 1][rk], d = a[s2][0] * N[rk][pk];
      const int j1 = rk >= -1 ? 1 : -rk, j2 = (r - 1 <= pk) ? q - 1 : 3 - r;
      for (int j = j1; j <= j2; ++j) a[s2][j] = (a[s1][j] - a[s1][j - 1]) / N[pk + 1][rk + j], d += a[s2][j] * N[rk + j][pk];
      if (r <= pk) a[s2][q] = -a[s1][q - 1] / N[pk + 1][r], d += a[s2][q] * N[r][pk];
      D[q][r] = d;
      std::swap(s1, s2);
    }
  }
  for (int j = 0; j < 4; ++j) d1[j] *= 3, d2[j] *= 6;
}

// The basis of every span as polynomials of the place in it, to be quick: a sample is a few multiplications.
struct Basis {
  int k;
  std::vector<std::array<std::array<double, 4>, 4>> c;  // span, function, power
  explicit Basis(int spans) : k(spans), c(std::size_t(spans)) {
    for (int s = 0; s < k; ++s) {
      double v[4][4];  // values at four places, then the cubic through them
      for (int i = 0; i < 4; ++i) {
        int at;
        basis(k, (s + (i + 0.5) / 4) / k, at, v[i]);
      }
      const double x[4] = {0.125, 0.375, 0.625, 0.875};
      for (int f = 0; f < 4; ++f) {
        double d[4] = {v[0][f], v[1][f], v[2][f], v[3][f]};  // Newton's divided differences
        for (int order = 1; order < 4; ++order)
          for (int i = 3; i >= order; --i) d[i] = (d[i] - d[i - 1]) / (x[i] - x[i - order]);
        std::array<double, 4> p{d[3], 0, 0, 0};
        for (int i = 2; i >= 0; --i) {
          for (int q = 3; q > 0; --q) p[std::size_t(q)] = p[std::size_t(q - 1)] - x[i] * p[std::size_t(q)];
          p[0] = d[i] - x[i] * p[0];
        }
        c[std::size_t(s)][std::size_t(f)] = p;
      }
    }
  }
  void at(float t, int& first, double* b) const {
    const double x = double(t) * k;
    first = std::clamp(int(x), 0, k - 1);
    const double r = x - first;
    for (std::size_t f = 0; f < 4; ++f) {
      const auto& p = c[std::size_t(first)][f];
      b[f] = p[0] + r * (p[1] + r * (p[2] + r * p[3]));
    }
  }
};

// A place of the mesh on a patch, and what it pulls with. Floats: there are millions of them.
struct Sample {
  int f;
  float u, v, w;
  std::array<float, 3> p, n;  // from the middle of the mesh
  // A point of the mesh's border pulls in every direction, not only across the surface: or the edge of the
  // surface strays in and out of the mesh's own.
  bool whole = false;
  bool crossed = false;  // from where the mesh runs through itself
};

Vec3 vec(const std::array<float, 3>& a) { return {a[0], a[1], a[2]}; }
std::array<float, 3> floats(const Vec3& a) { return {float(a.x), float(a.y), float(a.z)}; }

// Rows of a sparse matrix.
struct Rows {
  std::vector<std::size_t> from{0};
  std::vector<int> id;
  std::vector<double> w;
  void add(std::vector<std::pair<int, double>>& r) {
    std::sort(r.begin(), r.end());
    for (std::size_t i = 0; i < r.size();) {
      double s = 0;
      std::size_t j = i;
      for (; j < r.size() && r[j].first == r[i].first; ++j) s += r[j].second;
      if (s != 0) id.push_back(r[i].first), w.push_back(s);
      i = j;
    }
    from.push_back(id.size());
  }
};

using Row = std::vector<std::pair<int, double>>;

// The free points, and how every control point of every patch is summed from them.
struct Free {
  int count = 0;
  Rows rows;  // one for each control point
};
Free freePoints(const Layout& L, int k) {
  const int F = int(L.p.size()), n = k + 3;
  int U = 0;
  std::vector<int> inner0(std::size_t(F), 0);  // the first of each patch's own
  for (int f = 0; f < F; ++f) inner0[std::size_t(f)] = U, U += (k - 1) * (k - 1);
  // the rows of points along the sides: one patch owns each, the other reads it the other way round
  std::vector<std::array<int, 4>> row(std::size_t(F), {-1, -1, -1, -1}), beside = row;
  std::vector<std::array<char, 4>> back(std::size_t(F), {0, 0, 0, 0});
  for (int f = 0; f < F; ++f)
    for (std::size_t s = 0; s < 4; ++s) {
      const Patch& p = L.p[std::size_t(f)];
      if (row[std::size_t(f)][s] == -1) {
        row[std::size_t(f)][s] = U;
        if (p.nb[s] >= 0) row[std::size_t(p.nb[s])][std::size_t(p.ns[s])] = U, back[std::size_t(p.nb[s])][std::size_t(p.ns[s])] = 1;
        U += k - 1;
      }
      if (p.line[s]) beside[std::size_t(f)][s] = U, U += k - 1;  // its own second row: it may turn there
    }
  std::vector<int> corner(std::size_t(L.corners), 0);
  for (int v = 0; v < L.corners; ++v) corner[std::size_t(v)] = U++;
  // at corners on lines, points of their own: after the corner along each side, and inwards in each patch
  std::vector<std::array<int, 4>> after(std::size_t(F), {-1, -1, -1, -1}), before = after, in = after;
  for (std::size_t v = 0; v < std::size_t(L.corners); ++v) {
    if (!L.creased[v]) continue;
    const auto& fan = L.fan[v];
    const std::size_t m = fan.size();
    std::vector<int> edge(m + 1);
    for (std::size_t i = 0; i < m; ++i) edge[i] = U++;
    edge[m] = L.open[v] ? U++ : edge[0];
    for (std::size_t i = 0; i < m; ++i) {
      const auto [f, c] = fan[i];
      after[std::size_t(f)][std::size_t(c)] = edge[i], before[std::size_t(f)][std::size_t(c)] = edge[i + 1], in[std::size_t(f)][std::size_t(c)] = U++;
    }
  }

  auto rowId = [&](int f, int s, int a) {  // a in 1 .. k-1 along side s from its first corner
    const int r = row[std::size_t(f)][std::size_t(s)];
    return back[std::size_t(f)][std::size_t(s)] ? r + (k - a) - 1 : r + a - 1;
  };
  auto inner = [&](int f, int s, int a, int b) {  // a along side s, b inwards
    int x, y;
    switch (s) {
      case 0: x = a, y = b; break;
      case 1: x = k - b, y = a; break;
      case 2: x = k - a, y = k - b; break;
      default: x = b, y = k - a;
    }
    return inner0[std::size_t(f)] + (y - 1) * (k - 1) + x - 1;
  };
  // q = 0 the row of control points on the border, 1 the next one in
  auto sideRow = [&](int f, int s, int a, int q, Row& r) {
    const Patch& p = L.p[std::size_t(f)];
    if (p.line[std::size_t(s)]) {
      r.push_back({q ? beside[std::size_t(f)][std::size_t(s)] + a - 1 : rowId(f, s, a), 1.0});
      return;
    }
    const int g = p.nb[std::size_t(s)], t = p.ns[std::size_t(s)];
    if (q == 0) r.push_back({rowId(f, s, a), 4 / 6.}), r.push_back({inner(f, s, a, 1), 1 / 6.}), r.push_back({inner(g, t, k - a, 1), 1 / 6.});
    else r.push_back({rowId(f, s, a), 2 / 3.}), r.push_back({inner(f, s, a, 1), 1 / 3.});
  };
  // the control points at a corner: (p, q) = steps along side c and inwards
  auto cornerPoint = [&](int f, int c, int p, int q, Row& r) {
    const std::size_t v = std::size_t(L.p[std::size_t(f)].v[std::size_t(c)]);
    if (L.creased[v]) {
      const std::size_t F_ = std::size_t(f), C = std::size_t(c);
      r.push_back({p == 0 && q == 0 ? corner[v] : p && q ? in[F_][C] : p ? after[F_][C] : before[F_][C], 1.0});
      return;
    }
    const auto& fan = L.fan[v];
    const int m = int(fan.size());
    int i = 0;
    while (i + 1 < m && !(fan[std::size_t(i)].first == f && fan[std::size_t(i)].second == c)) ++i;
    auto E = [&](int j) { j = ((j % m) + m) % m; return rowId(fan[std::size_t(j)].first, fan[std::size_t(j)].second, 1); };
    auto Q = [&](int j) { j = ((j % m) + m) % m; return inner(fan[std::size_t(j)].first, fan[std::size_t(j)].second, 1, 1); };
    if (p && q) {
      r.push_back({corner[v], 4 / 9.}), r.push_back({E(i), 2 / 9.}), r.push_back({E(i + 1), 2 / 9.}), r.push_back({Q(i), 1 / 9.});
      return;
    }
    // the limit point, and for the points next to it the limit tangent
    const double d = m * (m + 5.);
    r.push_back({corner[v], m * m / d});
    for (int j = 0; j < m; ++j) r.push_back({E(j), 4 / d}), r.push_back({Q(j), 1 / d});
    if (p || q) {
      const int z = p ? i : i + 1;
      const double s = 4.0 / m;
      for (int j = 0; j < m; ++j) {
        r.push_back({E(j), s / 9 * std::cos(2 * kPi * (j - z) / m)});
        r.push_back({Q(j), s / 36 * (std::cos(2 * kPi * (j - z) / m) + std::cos(2 * kPi * (j + 1 - z) / m))});
      }
    }
  };

  Free out;
  out.rows.from.reserve(std::size_t(F) * std::size_t(n) * std::size_t(n) + 1);
  Row r;
  for (int f = 0; f < F; ++f)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) {
        r.clear();
        const int zi = i < 2 ? 0 : i > k ? 2 : 1, zj = j < 2 ? 0 : j > k ? 2 : 1;
        const int di = zi == 0 ? i : n - 1 - i, dj = zj == 0 ? j : n - 1 - j;
        if (zi == 1 && zj == 1) r.push_back({inner0[std::size_t(f)] + (j - 2) * (k - 1) + i - 2, 1.0});
        else if (zi == 1) zj == 0 ? sideRow(f, 0, i - 1, dj, r) : sideRow(f, 2, k - (i - 1), dj, r);
        else if (zj == 1) zi == 0 ? sideRow(f, 3, k - (j - 1), di, r) : sideRow(f, 1, j - 1, di, r);
        else if (!zi && !zj) cornerPoint(f, 0, di, dj, r);
        else if (zi && !zj) cornerPoint(f, 1, dj, di, r);
        else if (zi && zj) cornerPoint(f, 2, di, dj, r);
        else cornerPoint(f, 3, dj, di, r);
        out.rows.add(r);
      }
  out.count = U;
  return out;
}

// Every point of the mesh at its place, and more places inside the triangles that are large beside the cells.
std::vector<Sample> samplesOf(const Even& e, const Layout& L, int k, const Vec3& middle, const std::vector<int>* index = nullptr) {
  const std::size_t N = e.p.size(), T = e.t.size();
  std::vector<double> share(N, 0);  // of the surface round each point, in cells
  std::vector<double> big(T, 0);
  std::vector<char> odd(N, 0);  // beside a turned triangle: its place is not to be trusted
  for (std::size_t i = 0; i < T; ++i) {
    const Tri& t = e.t[i];
    bool ok;
    double a = turnOf(L, L.at[std::size_t(t[0])], L.at[std::size_t(t[1])], L.at[std::size_t(t[2])], ok) * .5 * k * k;
    if (!ok || a < -1e-9)
      for (int v : t) odd[std::size_t(v)] = 1;
    a = ok ? std::abs(a) : .01;
    big[i] = a;
    for (int v : t) share[std::size_t(v)] += a / 3;
  }
  const std::vector<char> crossed = crossedPoints(e);
  std::vector<Sample> out;
  out.reserve(N * 2);
  auto put = [&](std::size_t i, const Spot& s) {
    // a patch corner that is on the border is a place the edge must go through
    const double w = std::clamp(share[i], 1e-3, 2.0) * (e.given[i] ? 1 : .5) * (odd[i] ? .02 : 1) * (L.pin[i] == 2 ? 20 : 1);
    const int f = index ? (*index)[std::size_t(s.f)] : s.f;
    if (f < 0) return;
    out.push_back({f, float(s.u), float(s.v), float(w), floats(e.p[i] - middle), floats(e.n[i]), L.pin[i] != 0, crossed[i] != 0});
  };
  for (std::size_t i = 0; i < N; ++i) {
    const Spot& s = L.at[i];
    put(i, s);
    if (!L.pin[i]) continue;
    for (int c = 0; c < 4; ++c) {  // a point on a line speaks for both sides
      double x, y;
      toLocal(c, s.u, s.v, x, y);
      const Patch& p = L.p[std::size_t(s.f)];
      if (std::abs(y) < 1e-9 && p.nb[std::size_t(c)] >= 0) {
        Spot o;
        o.f = p.nb[std::size_t(c)];
        fromLocal(p.ns[std::size_t(c)], 1 - x, 0, o.u, o.v);
        put(i, o);
      }
    }
  }
  // places inside triangles, raised to where the round form runs
  for (std::size_t ti = 0; ti < T; ++ti) {
    const Tri& t = e.t[ti];
    const Spot* s[3] = {&L.at[std::size_t(t[0])], &L.at[std::size_t(t[1])], &L.at[std::size_t(t[2])]};
    if (index && (*index)[std::size_t(s[0]->f)] < 0 && (*index)[std::size_t(s[1]->f)] < 0 && (*index)[std::size_t(s[2]->f)] < 0) continue;
    double ox[3], oy[3];
    const bool same = s[0]->f == s[1]->f && s[1]->f == s[2]->f;
    int chart = -1;
    if (same) {
      for (int z = 0; z < 3; ++z) ox[z] = s[z]->u, oy[z] = s[z]->v;
    } else {
      for (int z = 0; z < 3 && chart < 0; ++z) {
        const int first = nearCorner(*s[z]);
        for (int d = 0; d < 4 && chart < 0; ++d) {
          const int v = L.p[std::size_t(s[z]->f)].v[std::size_t((first + d) % 4)];
          const Chart g(L, v);
          if (g.to(*s[0], ox[0], oy[0]) && g.to(*s[1], ox[1], oy[1]) && g.to(*s[2], ox[2], oy[2])) chart = v;
        }
      }
      if (chart < 0) continue;
    }
    double longest = 0;
    for (int z = 0; z < 3; ++z) longest = std::max(longest, std::hypot(ox[z] - ox[(z + 1) % 3], oy[z] - oy[(z + 1) % 3]) * k);
    const int m = std::min(24, int(std::ceil(longest * 1.4)));
    if (m < 2) continue;
    const double area = big[ti] * 2 / (double(m) * m);
    auto straight = [&](int v) { return e.sharp[std::size_t(v)] || (!e.crease.empty() && e.crease[std::size_t(v)] == 1); };
    const bool sharp = straight(t[0]) || straight(t[1]) || straight(t[2]);
    const bool on = e.onLine[std::size_t(t[0])] || e.onLine[std::size_t(t[1])] || e.onLine[std::size_t(t[2])];
    double doubt = odd[std::size_t(t[0])] || odd[std::size_t(t[1])] || odd[std::size_t(t[2])] ? .02 : 1;
    for (int a = 0; a <= m; ++a)
      for (int b = 0; a + b <= m; ++b) {
        const int c = m - a - b;
        if (a == m || b == m || c == m) continue;
        const double B[3] = {double(a) / m, double(b) / m, double(c) / m};
        const bool rim = !a || !b || !c;
        if (rim && on) continue;
        Vec3 flat{}, round{}, normal{};
        for (std::size_t z = 0; z < 3; ++z) flat += e.p[std::size_t(t[z])] * B[z];
        for (std::size_t z = 0; z < 3; ++z) {
          const Vec3& n = e.n[std::size_t(t[z])];
          const Vec3 d = flat - e.p[std::size_t(t[z])];
          round += (flat - n * d.dot(n)) * B[z];
          normal += n * B[z];
        }
        const double u = ox[0] * B[0] + ox[1] * B[1] + ox[2] * B[2], v = oy[0] * B[0] + oy[1] * B[1] + oy[2] * B[2];
        Spot sp;
        if (same) sp = {s[0]->f, u, v};
        else sp = Chart(L, chart).back(u, v);
        const Vec3 p = sharp ? flat : flat + (round - flat) * .5;
        const Vec3 n = sharp ? (e.p[std::size_t(t[1])] - e.p[std::size_t(t[0])]).cross(e.p[std::size_t(t[2])] - e.p[std::size_t(t[0])]).normalized() : normal.normalized();
        const bool across = crossed[std::size_t(t[0])] || crossed[std::size_t(t[1])] || crossed[std::size_t(t[2])];
        const int f = index ? (*index)[std::size_t(sp.f)] : sp.f;
        if (f < 0) continue;
        out.push_back({f, float(sp.u), float(sp.v), float(area * (rim ? .5 : 1) * .5 * doubt), floats(p - middle), floats(n), false, across});
      }
    if ((ti & 0xffff) == 0) work::check();
  }
  return out;
}

// Samples sorted by patch (keeping their order), and where each patch's begin.
std::vector<std::size_t> byPatch(std::vector<Sample>& q, int F) {
  std::vector<std::size_t> from(std::size_t(F) + 1, 0);
  for (auto& s : q) ++from[std::size_t(s.f) + 1];
  for (int f = 0; f < F; ++f) from[std::size_t(f) + 1] += from[std::size_t(f)];
  std::vector<Sample> sorted(q.size());
  std::vector<std::size_t> at(from.begin(), from.end() - 1);
  for (auto& s : q) sorted[at[std::size_t(s.f)]++] = s;
  q = std::move(sorted);
  return from;
}

using S6 = std::array<double, 6>;  // a symmetric 3 by 3: xx yy zz xy xz yz

}  // namespace

// Where a patch turns back on itself: its own normal swings far within a step, or, turning gently over several, ends up
// facing away from the mesh. A fold can be very narrow, so every cell is looked at: its derivatives lie within what the
// differences of its control points span, and only where those leave room for a swing is the cell walked over closely.
bool foldedCells(const Nets& N, int patch, const Vec3* faces, std::vector<int>& cells) {
  const int k = N.along(patch), n = k + 3;
  constexpr int kFine = 12;
  std::array<Vec3, (kFine + 1) * (kFine + 1)> nn;
  std::array<Vec3, 144> across;
  const Vec3* c = N.of(patch);
  bool plain = false;
  cells.clear();
  for (int cell = 0; cell < k * k; ++cell) {
    const int iu = cell % k, iv = cell / k;
    auto at = [&](int x, int y) { return c[std::size_t((iv + y) * n + iu + x)]; };
    Vec3 du[12], dv[12], mean{};
    for (int y = 0; y < 4; ++y)
      for (int x2 = 0; x2 < 3; ++x2) du[y * 3 + x2] = at(x2 + 1, y) - at(x2, y);
    for (int y = 0; y < 3; ++y)
      for (int x2 = 0; x2 < 4; ++x2) dv[y * 4 + x2] = at(x2, y + 1) - at(x2, y);
    for (std::size_t i = 0; i < 12; ++i)
      for (std::size_t j = 0; j < 12; ++j) mean += across[i * 12 + j] = du[i].cross(dv[j]).normalized();
    mean = mean.normalized();
    bool near = true;  // all within 39 degrees of their middle: no two more than 78 apart
    for (const Vec3& a : across) near = near && a.dot(mean) > 0.777;
    const Vec3 way = faces ? faces[cell] : Vec3{};
    const bool known = way.length() > .5;
    auto away = [&](const Vec3& a) { return known && a.dot(way) < .25; };  // over 75 degrees from the mesh
    if (near) {
      if (away(mean)) cells.push_back(cell);
      continue;
    }
    for (int b = 0; b <= kFine; ++b)
      for (int a = 0; a <= kFine; ++a) {
        Vec3 tu, tv;  // a hair in from the sides, where a corner of a patch may have no normal of its own
        onNet(N, patch, std::clamp((iu + double(a) / kFine) / k, 1e-3, 1 - 1e-3), std::clamp((iv + double(b) / kFine) / k, 1e-3, 1 - 1e-3), &tu, &tv);
        nn[std::size_t(b * (kFine + 1) + a)] = tu.cross(tv).normalized();
      }
    bool swings = false, off = false;
    for (int b = 0; b <= kFine && !swings; ++b)
      for (int a = 0; a <= kFine && !swings; ++a) {
        const Vec3& h = nn[std::size_t(b * (kFine + 1) + a)];
        swings = (a < kFine && h.dot(nn[std::size_t(b * (kFine + 1) + a + 1)]) < 0.2) || (b < kFine && h.dot(nn[std::size_t((b + 1) * (kFine + 1) + a)]) < 0.2);
        off = off || away(h);
      }
    if (swings || off) cells.push_back(cell);
    plain = plain || swings;
  }
  return plain;
}

Nets solve(const Even& e, const Layout& L, int k, double fair, const Progress& progress, const Last& last, const Part* part) {
  const int F = int(L.p.size()), n = k + 3;
  const std::size_t M = std::size_t(n) * std::size_t(n), points = std::size_t(F) * M;
  BBox box;
  for (auto& p : e.p) box.add(p);
  const Vec3 middle = box.center();
  auto tell = [&] {
    if (progress) progress("");
  };

  Free free = freePoints(L, k);
  if (part) {  // what is held does not move: the change is nought there
    Rows kept;
    kept.from.reserve(free.rows.from.size());
    for (std::size_t i = 0; i < points; ++i) {
      if (!part->held[i])
        for (std::size_t z = free.rows.from[i]; z < free.rows.from[i + 1]; ++z) kept.id.push_back(free.rows.id[z]), kept.w.push_back(free.rows.w[z]);
      kept.from.push_back(kept.id.size());
    }
    free.rows = std::move(kept);
  }
  const Rows& S = free.rows;
  const std::size_t U = std::size_t(free.count);
  tell();
  std::vector<Sample> q = samplesOf(e, part ? *part->full : L, k, middle, part ? &part->index : nullptr);
  std::vector<std::size_t> qf = byPatch(q, F);
  {  // a cell that got nothing is held to the nearest that is known in its patch
    std::vector<Sample> more;
    std::vector<char> has;
    for (int f = 0; f < F; ++f) {
      has.assign(std::size_t(k) * std::size_t(k), 0);
      auto cell = [&](float t) { return std::clamp(int(t * float(k)), 0, k - 1); };
      for (std::size_t z = qf[std::size_t(f)]; z < qf[std::size_t(f) + 1]; ++z) has[std::size_t(cell(q[z].v) * k + cell(q[z].u))] = 1;
      for (int b = 0; b < k; ++b)
        for (int a = 0; a < k; ++a) {
          if (has[std::size_t(b * k + a)]) continue;
          double best = 1e300;
          std::size_t at = q.size();
          for (std::size_t z = qf[std::size_t(f)]; z < qf[std::size_t(f) + 1]; ++z) {
            const double du = cell(q[z].u) - a, dv = cell(q[z].v) - b;
            if (du * du + dv * dv < best) best = du * du + dv * dv, at = z;
          }
          if (at == q.size()) continue;
          Sample x = q[at];
          x.u = float((a + .5) / k), x.v = float((b + .5) / k), x.w = .1f;
          more.push_back(x);
        }
    }
    if (!more.empty()) {
      q.insert(q.end(), more.begin(), more.end());
      qf = byPatch(q, F);
    }
  }
  tell();

  const Basis B(k);
  constexpr double tang = .05;  // how much sliding along the surface counts beside standing off it
  // the fairness: second derivatives at two places across each cell
  const int G = 2 * k;
  const double gauss[2] = {.2113248654, .7886751346};
  std::vector<std::array<double, 12>> gb(std::size_t(G), std::array<double, 12>{});
  std::vector<int> gi(std::size_t(G), 0);
  for (int c = 0; c < G; ++c) {
    auto& g = gb[std::size_t(c)];
    basis(k, (c / 2 + gauss[c % 2]) / k, gi[std::size_t(c)], g.data(), g.data() + 4, g.data() + 8);
  }
  const double weight = fair * .25 / (double(k) * k * k * k);
  // soft: patches round corners on lines still meet smoothly over the sides that are no lines
  std::vector<std::array<std::size_t, 3>> soft;
  for (int f = 0; f < F; ++f)
    for (int s = 0; s < 4; ++s) {
      const Patch& p = L.p[std::size_t(f)];
      const int g = p.nb[std::size_t(s)];
      if (g < 0 || p.line[std::size_t(s)] || g < f || (g == f && p.ns[std::size_t(s)] < s)) continue;
      const int t = p.ns[std::size_t(s)];
      auto net = [&](int patch, int c, int along, int in) {
        int x, y;
        switch (c) {
          case 0: x = along, y = in; break;
          case 1: x = n - 1 - in, y = along; break;
          case 2: x = n - 1 - along, y = n - 1 - in; break;
          default: x = in, y = n - 1 - along;
        }
        return std::size_t(patch) * M + std::size_t(y * n + x);
      };
      for (int end = 0; end < 2; ++end) {
        if (!L.creased[std::size_t(p.v[std::size_t((s + end) % 4)])]) continue;
        const int a = end ? n - 2 : 1;
        soft.push_back({net(f, s, a, 1), net(f, s, a, 0), net(g, t, n - 1 - a, 1)});
      }
    }
  const std::size_t across = soft.size();  // those before are as stiff as can be, those after gentle
  // and where patches meet on the mesh's border, two or more at a corner, the edge runs on through without a bend:
  // left to itself it can dip there and fold a flap out below the edge
  for (std::size_t v = 0; v < std::size_t(L.corners); ++v) {
    if (!L.open[v] || L.fan[v].size() < 2) continue;
    const auto [f0, c0] = L.fan[v].front();
    const auto [f1, c1] = L.fan[v].back();
    const int s1 = (c1 + 3) % 4;
    if (L.p[std::size_t(f0)].nb[std::size_t(c0)] >= 0 || L.p[std::size_t(f1)].nb[std::size_t(s1)] >= 0) continue;
    auto on = [&](int patch, int side, int along) {  // the control point `along` steps down a side
      const int x = side == 0 ? along : side == 1 ? n - 1 : side == 2 ? n - 1 - along : 0;
      const int y = side == 0 ? 0 : side == 1 ? along : side == 2 ? n - 1 : n - 1 - along;
      return std::size_t(patch) * M + std::size_t(y * n + x);
    };
    soft.push_back({on(f0, c0, 1), on(f0, c0, 0), on(f1, s1, n - 2)});
  }
  constexpr double softness = 4;
  // a gentle one along a border: the patches either side of the corner need not be equally wide
  auto stiff = [&](std::size_t i) { return i < across ? softness : 0.05; };

  // S takes free points to control points; St back.
  Rows St;
  {
    std::vector<std::size_t> count(U + 1, 0);
    for (int i : S.id) ++count[std::size_t(i) + 1];
    for (std::size_t i = 0; i < U; ++i) count[i + 1] += count[i];
    St.from = count;
    St.id.resize(S.id.size()), St.w.resize(S.id.size());
    auto at = count;
    for (std::size_t i = 0; i < points; ++i)
      for (std::size_t z = S.from[i]; z < S.from[i + 1]; ++z) {
        const std::size_t u = std::size_t(S.id[z]);
        St.id[at[u]] = int(i), St.w[at[u]++] = S.w[z];
      }
  }
  auto sum = [](const Rows& R, const std::vector<Vec3>& x, std::vector<Vec3>& out) {
    pieces(out.size(), 8192, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t i = lo; i < hi; ++i) {
        Vec3 s{};
        for (std::size_t z = R.from[i]; z < R.from[i + 1]; ++z) s += x[std::size_t(R.id[z])] * R.w[z];
        out[i] = s;
      }
    });
  };
  // the control points at a sample: where it puts the surface
  auto at = [&](const Vec3* c, const Sample& s, int& iu, int& iv, double* bu, double* bv) {
    B.at(s.u, iu, bu), B.at(s.v, iv, bv);
    Vec3 r{};
    for (int b = 0; b < 4; ++b) {
      Vec3 t{};
      const Vec3* l = c + (iv + b) * n + iu;
      for (int a = 0; a < 4; ++a) t += l[a] * bu[a];
      r += t * bv[b];
    }
    return r;
  };
  const std::size_t cellsEach = std::size_t(k) * std::size_t(k);
  std::vector<float> firm(std::size_t(F) * cellsEach, 1.f);  // how many times the fairness, in each cell
  std::vector<char> live(std::size_t(F), 1);                  // the patches that are reckoned with
  std::vector<float> lean(std::size_t(F), 1.f);               // how much a patch's points count
  // J'J on the control points; with `rhs`, J' of where the samples are
  auto normal = [&](const std::vector<Vec3>& net, std::vector<Vec3>& out, bool rhs) {
    pieces(std::size_t(F), 16, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t f = lo; f < hi; ++f) {
        Vec3* o = &out[f * M];
        const Vec3* c = &net[f * M];
        std::fill(o, o + M, Vec3{});
        if (!live[f]) continue;
        for (std::size_t z = qf[f]; z < qf[f + 1]; ++z) {
          const Sample& s = q[z];
          int iu, iv;
          double bu[4], bv[4];
          Vec3 r = at(c, s, iu, iv, bu, bv);
          if (rhs) r = vec(s.p);
          const Vec3 nn = vec(s.n);
          const double sideways = s.whole ? 1 : tang;
          r = (r * sideways + nn * ((1 - sideways) * nn.dot(r))) * (double(s.w) * lean[f]);
          for (int b = 0; b < 4; ++b) {
            const Vec3 t = r * bv[b];
            Vec3* l = o + (iv + b) * n + iu;
            for (int a = 0; a < 4; ++a) l[a] += t * bu[a];
          }
        }
        if (rhs) continue;
        for (int y = 0; y < G; ++y)
          for (int x = 0; x < G; ++x) {
            const auto &X = gb[std::size_t(x)], &Y = gb[std::size_t(y)];
            const int ix = gi[std::size_t(x)], iy = gi[std::size_t(y)];
            Vec3 uu{}, uv{}, vv{};
            for (int b = 0; b < 4; ++b) {
              Vec3 t0{}, t1{}, t2{};
              const Vec3* l = c + (iy + b) * n + ix;
              for (int a = 0; a < 4; ++a) t0 += l[a] * X[std::size_t(a)], t1 += l[a] * X[std::size_t(4 + a)], t2 += l[a] * X[std::size_t(8 + a)];
              uu += t2 * Y[std::size_t(b)], uv += t1 * Y[std::size_t(4 + b)], vv += t0 * Y[std::size_t(8 + b)];
            }
            const double here = weight * firm[f * cellsEach + std::size_t((y / 2) * k + x / 2)];
            uu = uu * here, uv = uv * (2 * here), vv = vv * here;
            for (int b = 0; b < 4; ++b) {
              Vec3* l = o + (iy + b) * n + ix;
              for (int a = 0; a < 4; ++a)
                l[a] += uu * (X[std::size_t(8 + a)] * Y[std::size_t(b)]) + uv * (X[std::size_t(4 + a)] * Y[std::size_t(4 + b)]) + vv * (X[std::size_t(a)] * Y[std::size_t(8 + b)]);
            }
          }
      }
    });
    if (!rhs)
      for (std::size_t i = 0; i < soft.size(); ++i) {
        const auto& t = soft[i];
        const Vec3 r = (net[t[0]] + net[t[2]] - net[t[1]] * 2) * stiff(i);
        out[t[0]] += r, out[t[2]] += r, out[t[1]] += r * -2;
      }
  };
  std::vector<Vec3> net(points), acc(points), x(U), r(U), z(U), p(U), Ap(U);
  // the net that the free points give; of a part, what they change is put on the net it has
  std::vector<Vec3> base;
  if (part) {  // only what is held is taken from the net it has: the rest is set anew, in the finer cells' own terms
    base.assign(points, Vec3{});
    for (std::size_t i = 0; i < points; ++i)
      if (part->held[i]) base[i] = part->base[i] - middle;
  }
  auto surface = [&] {
    sum(S, x, net);
    if (part)
      for (std::size_t i = 0; i < points; ++i) net[i] += base[i];
  };

  // the preconditioner: the 3 by 3 block of each free point
  std::vector<S6> inverse(U);
  auto prepare = [&] {
    std::vector<double> dn(points, 0);  // the fairness, the same in all directions
    std::vector<S6> bn(points, S6{});
    pieces(std::size_t(F), 16, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t f = lo; f < hi; ++f) {
        if (!live[f]) continue;
        for (std::size_t s = qf[f]; s < qf[f + 1]; ++s) {
          const Sample& sm = q[s];
          int iu, iv;
          double bu[4], bv[4];
          B.at(sm.u, iu, bu), B.at(sm.v, iv, bv);
          const Vec3 nn = vec(sm.n);
          for (int b = 0; b < 4; ++b)
            for (int a = 0; a < 4; ++a) {
              const double h = bu[a] * bv[b], w = h * h * double(sm.w) * lean[f], sideways = sm.whole ? 1 : tang, t = w * sideways, o = w * (1 - sideways);
              S6& m = bn[f * M + std::size_t((iv + b) * n + iu + a)];
              m[0] += t + o * nn.x * nn.x, m[1] += t + o * nn.y * nn.y, m[2] += t + o * nn.z * nn.z;
              m[3] += o * nn.x * nn.y, m[4] += o * nn.x * nn.z, m[5] += o * nn.y * nn.z;
            }
        }
        double* o = &dn[f * M];
        for (int y = 0; y < G; ++y)
          for (int x2 = 0; x2 < G; ++x2) {
            const auto &X = gb[std::size_t(x2)], &Y = gb[std::size_t(y)];
            for (int b = 0; b < 4; ++b)
              for (int a = 0; a < 4; ++a) {
                const double c0 = X[std::size_t(8 + a)] * Y[std::size_t(b)], c1 = X[std::size_t(4 + a)] * Y[std::size_t(4 + b)], c2 = X[std::size_t(a)] * Y[std::size_t(8 + b)];
                o[(gi[std::size_t(y)] + b) * n + gi[std::size_t(x2)] + a] += weight * firm[f * cellsEach + std::size_t((y / 2) * k + x2 / 2)] * (c0 * c0 + 2 * c1 * c1 + c2 * c2);
              }
          }
      }
    });
    for (std::size_t i = 0; i < soft.size(); ++i) {  // in, or it hardly converges
      const auto& t = soft[i];
      dn[t[0]] += stiff(i) * 2, dn[t[2]] += stiff(i) * 2, dn[t[1]] += stiff(i) * 8;
    }
    pieces(U, 4096, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t i = lo; i < hi; ++i) {
        double d = 1e-9;
        S6 A{};
        for (std::size_t s = St.from[i]; s < St.from[i + 1]; ++s) {
          const std::size_t at_ = std::size_t(St.id[s]);
          const double w = St.w[s] * St.w[s];
          d += dn[at_] * w;
          for (std::size_t k6 = 0; k6 < 6; ++k6) A[k6] += bn[at_][k6] * w;
        }
        const double a = A[0] + d, b = A[1] + d, c = A[2] + d, xy = A[3], xz = A[4], yz = A[5];
        const double D = a * (b * c - yz * yz) - xy * (xy * c - yz * xz) + xz * (xy * yz - b * xz);
        inverse[i] = {(b * c - yz * yz) / D, (a * c - xz * xz) / D, (a * b - xy * xy) / D, (xz * yz - xy * c) / D, (xy * yz - b * xz) / D, (xy * xz - a * yz) / D};
      }
    });
  };
  prepare();
  auto pre = [&](std::size_t i, const Vec3& v) {
    const S6& m = inverse[i];
    return Vec3{m[0] * v.x + m[3] * v.y + m[4] * v.z, m[3] * v.x + m[1] * v.y + m[5] * v.z, m[4] * v.x + m[5] * v.y + m[2] * v.z};
  };
  tell();

  if (part) {  // start: each free point where the net it has puts it, near enough
    std::vector<double> count(U, 0);
    for (std::size_t i = 0; i < points; ++i)
      for (std::size_t z = S.from[i]; z < S.from[i + 1]; ++z)
        if (S.w[z] > 0) {
          const double w = S.w[z] * S.w[z];
          x[std::size_t(S.id[z])] += (part->base[i] - middle) * w, count[std::size_t(S.id[z])] += w;
        }
    for (std::size_t i = 0; i < U; ++i)
      if (count[i] > 0) x[i] = x[i] / count[i];
  } else {  // start: each free point at the middle of the samples it speaks for, and what none speaks for from around it
    std::vector<Vec3> m(points);
    std::vector<double> c(points, 0), count(U, 0);
    for (auto& s : q) {
      int iu, iv;
      double bu[4], bv[4];
      B.at(s.u, iu, bu), B.at(s.v, iv, bv);
      for (int b = 0; b < 4; ++b)
        for (int a = 0; a < 4; ++a) {
          double w = bu[a] * bv[b];
          w *= w * w;
          const std::size_t i = std::size_t(s.f) * M + std::size_t((iv + b) * n + iu + a);
          m[i] += vec(s.p) * w, c[i] += w;
        }
    }
    for (std::size_t i = 0; i < points; ++i) {
      if (!(c[i] > 0)) continue;
      for (std::size_t s = S.from[i]; s < S.from[i + 1]; ++s)
        if (S.w[s] > 0) {
          const double w = c[i] * S.w[s] * S.w[s];
          x[std::size_t(S.id[s])] += m[i] * (w / c[i]), count[std::size_t(S.id[s])] += w;
        }
    }
    std::vector<char> have(U, 0);
    std::size_t miss = 0;
    for (std::size_t i = 0; i < U; ++i)
      if (count[i] > 1e-4) x[i] = x[i] / count[i], have[i] = 1;
      else x[i] = {}, ++miss;
    std::vector<int> lead(points, -1);  // the free point that counts most for each control point
    for (std::size_t i = 0; i < points; ++i) {
      double most = 0;
      for (std::size_t s = S.from[i]; s < S.from[i + 1]; ++s)
        if (S.w[s] > most) most = S.w[s], lead[i] = S.id[s];
    }
    std::vector<Vec3> add(U);
    std::vector<int> of(U, 0);
    for (int ring = 0; ring < 400 && miss; ++ring) {
      std::vector<int> touched;
      for (std::size_t i = 0; i < points; ++i) {
        const int a = lead[i];
        if (a < 0 || have[std::size_t(a)]) continue;
        const int px = int((i % M) % std::size_t(n)), py = int((i % M) / std::size_t(n));
        const std::size_t base = i - i % M;
        for (auto [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
          const int bx = px + dx, by = py + dy;
          if (bx < 0 || by < 0 || bx >= n || by >= n) continue;
          const int b = lead[base + std::size_t(by * n + bx)];
          if (b < 0 || !have[std::size_t(b)]) continue;
          if (!of[std::size_t(a)]++) touched.push_back(a);
          add[std::size_t(a)] += x[std::size_t(b)];
        }
      }
      if (touched.empty()) break;
      for (int a : touched) x[std::size_t(a)] = add[std::size_t(a)] / of[std::size_t(a)], have[std::size_t(a)] = 1, add[std::size_t(a)] = {}, of[std::size_t(a)] = 0;
      miss -= touched.size();
    }
  }

  // conjugate gradients, moving the points let go (all of them when `loose` is empty)
  std::vector<char> loose;
  auto still = [&](std::size_t i) { return !loose.empty() && !loose[i]; };
  auto descend = [&](int rounds) {
    normal(net, acc, true);
    sum(St, acc, r);
    surface();
    normal(net, acc, false);
    sum(St, acc, Ap);
    for (std::size_t i = 0; i < U; ++i) r[i] = still(i) ? Vec3{} : r[i] + Ap[i] * -1.0;
    for (std::size_t i = 0; i < U; ++i) z[i] = pre(i, r[i]);
    p = z;
    double rz = summed(U, [&](std::size_t i) { return z[i].dot(r[i]); });
    const double r0 = rz;
    for (int it = 0; it < rounds && rz > 1e-16 * r0; ++it) {
      tell();
      sum(S, p, net);
      normal(net, acc, false);
      sum(St, acc, Ap);
      if (!loose.empty())
        for (std::size_t i = 0; i < U; ++i)
          if (!loose[i]) Ap[i] = {};
      const double pa = summed(U, [&](std::size_t i) { return p[i].dot(Ap[i]); });
      if (!(pa > 0)) break;
      const double al = rz / pa;
      pieces(U, 8192, [&](std::size_t lo, std::size_t hi) {
        for (std::size_t i = lo; i < hi; ++i) x[i] += p[i] * al, r[i] += Ap[i] * -al, z[i] = pre(i, r[i]);
      });
      const double rn = summed(U, [&](std::size_t i) { return z[i].dot(r[i]); });
      const double be = rn / rz;
      rz = rn;
      pieces(U, 8192, [&](std::size_t lo, std::size_t hi) {
        for (std::size_t i = lo; i < hi; ++i) p[i] = z[i] + p[i] * be;
      });
    }
    surface();
  };
  descend(part ? 16 : 25);

  // A part starts from a surface close by: each sample is given its closest spot on it, and fitted again.
  if (part) {
    for (int round = 0; round < 2; ++round) {
      Nets so;
      so.cells = k, so.c = net;
      pieces(q.size(), 4096, [&](std::size_t lo, std::size_t hi) {
        for (std::size_t z = lo; z < hi; ++z) {
          Sample& sm = q[z];
          if (sm.whole) continue;
          const Spot to = closest(L, so, vec(sm.p), {sm.f, sm.u, sm.v});
          sm.f = to.f, sm.u = float(to.u), sm.v = float(to.v);
        }
      });
      qf = byPatch(q, F);
      prepare();
      descend(12);
    }
  }

  // The cells of each patch where it folds (foldedCells).
  Nets seen;
  seen.cells = k;
  std::vector<std::vector<int>> where(static_cast<std::size_t>(F));
  std::vector<char> plain(static_cast<std::size_t>(F), 0);  // patches that fold beyond doubt: those are told of
  // which way the mesh faces over each cell, where its points agree and it does not run through itself
  std::vector<Vec3> faces(std::size_t(F) * std::size_t(k) * std::size_t(k));
  {
    std::vector<float> count(faces.size(), 0.f);
    auto part = [&](float t) { return std::clamp(int(t * float(k)), 0, k - 1); };
    for (const Sample& sm : q) {
      if (sm.crossed) continue;
      const std::size_t c = std::size_t(sm.f) * std::size_t(k * k) + std::size_t(part(sm.v) * k + part(sm.u));
      faces[c] += Vec3{sm.n[0], sm.n[1], sm.n[2]}, ++count[c];
    }
    for (std::size_t c = 0; c < faces.size(); ++c) {
      const double l = faces[c].length();
      faces[c] = count[c] > 0 && l > .85 * count[c] ? faces[c] * (1 / l) : Vec3{};
    }
  }
  auto folds = [&](bool all) {  // not `all`: only the patches that may have moved
    seen.c = net;
    pieces(std::size_t(F), 16, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t f = lo; f < hi; ++f)
        if (all || live[f]) plain[f] = foldedCells(seen, int(f), &faces[f * std::size_t(k * k)], where[f]);
    });
    int many = 0;
    for (auto& w : where) many += !w.empty();
    return many;
  };

  // three patches out from those marked are let go; the rest stay where they are
  auto loosen = [&](std::vector<char> region) {
    for (int ring = 0; ring < 3; ++ring) {
      std::vector<char> was = region;
      for (int f = 0; f < F; ++f)
        if (was[std::size_t(f)])
          for (int v : L.p[std::size_t(f)].v)
            for (auto& [g, c] : L.fan[std::size_t(v)]) region[std::size_t(g)] = 1;
    }
    loose.assign(U, 0);
    for (std::size_t f = 0; f < std::size_t(F); ++f)
      if (region[f])
        for (std::size_t i = S.from[f * M]; i < S.from[(f + 1) * M]; ++i) loose[std::size_t(S.id[i])] = 1;
    for (std::size_t f = 0; f < std::size_t(F); ++f) {
      live[f] = 0;
      for (std::size_t i = S.from[f * M]; i < S.from[(f + 1) * M] && !live[f]; ++i) live[f] = loose[std::size_t(S.id[i])];
    }
  };
  auto asNets = [&] {
    Nets so;
    so.cells = k, so.c = net;
    for (auto& c : so.c) c += middle;
    so.turned = plain;
    return so;
  };

  // Those places are made stiffer, cell by cell and more each time, and only the patches round about are solved again.
  int many = folds(true);
  if (many) {
    std::vector<Vec3> best = x;
    int fewest = many, idle = 0;
    bool deaf = false;  // has the fit stopped listening to crossing points anywhere
    for (int round = 0; round < 24 && many && idle < 5; ++round) {
      std::vector<std::pair<std::size_t, float>> up;  // a cell, and how much stiffer it may grow
      auto cellOf = [&](int f, int a, int b) { return std::size_t(f) * cellsEach + std::size_t(b * k + a); };
      // one that holds out even so is pulled two ways by its points: they count for less there
      if (round >= 9)
        for (int f = 0; f < F; ++f)
          if (!where[std::size_t(f)].empty())
            for (int v : L.p[std::size_t(f)].v)
              for (auto& [g, c] : L.fan[std::size_t(v)]) lean[std::size_t(g)] = std::max(lean[std::size_t(g)] * (g == f ? .2f : .6f), .02f);
      // Where it still folds and the mesh runs through itself, the fit stops listening to that part of the mesh. Only
      // there: elsewhere such points are followed, or the surface would float into bumps over every small crossing.
      if (round >= 4 || deaf) {
        if (!deaf) deaf = true, idle = 0;  // a new thing to try: give it its rounds
        std::vector<char> here(static_cast<std::size_t>(F), 0);
        for (int f = 0; f < F; ++f)
          if (!where[std::size_t(f)].empty())
            for (int v : L.p[std::size_t(f)].v)
              for (auto& [g, corner] : L.fan[std::size_t(v)]) here[std::size_t(g)] = 1;
        for (auto& sm : q)
          if (sm.crossed && here[std::size_t(sm.f)]) sm.w = 0;
      }
      // one that has held out this long is stiffened all over
      if (round >= 6)
        for (int f = 0; f < F; ++f)
          if (!where[std::size_t(f)].empty())
            for (int c = 0; c < int(cellsEach); ++c) up.push_back({std::size_t(f) * cellsEach + std::size_t(c), 1e5f});
      for (int f = 0; f < F; ++f)
        for (int cell : where[std::size_t(f)]) {
          const int a = cell % k, b = cell / k;
          up.push_back({cellOf(f, a, b), 1e6f});
          for (int db = -1; db <= 1; ++db)
            for (int da = -1; da <= 1; ++da) {
              if (!da && !db) continue;
              int x2 = a + da, y2 = b + db, g = f;
              const int side = y2 < 0 ? 0 : x2 >= k ? 1 : y2 >= k ? 2 : x2 < 0 ? 3 : -1;
              if (side >= 0) {  // over into the patch across that side
                const Patch& pa = L.p[std::size_t(f)];
                if (pa.nb[std::size_t(side)] < 0) continue;
                double along, in, u, v;
                toLocal(side, std::clamp((x2 + .5) / k, 0.0, 1.0), std::clamp((y2 + .5) / k, 0.0, 1.0), along, in);
                fromLocal(pa.ns[std::size_t(side)], 1 - std::clamp(along, 0.0, 1.0), .5 / k, u, v);
                g = pa.nb[std::size_t(side)], x2 = std::clamp(int(u * k), 0, k - 1), y2 = std::clamp(int(v * k), 0, k - 1);
              }
              up.push_back({cellOf(g, x2, y2), 1000.f});
            }
          if ((a == 0 || a == k - 1) && (b == 0 || b == k - 1)) {  // at a corner: every patch round it
            const int c = a == 0 ? (b == 0 ? 0 : 3) : (b == 0 ? 1 : 2);
            for (auto& [g, c2] : L.fan[std::size_t(L.p[std::size_t(f)].v[std::size_t(c)])])
              up.push_back({cellOf(g, c2 == 1 || c2 == 2 ? k - 1 : 0, c2 >= 2 ? k - 1 : 0), 1000.f});
          }
        }
      std::sort(up.begin(), up.end(), [](const auto& l, const auto& m) { return l.first != m.first ? l.first < m.first : l.second > m.second; });
      for (std::size_t i = 0; i < up.size(); ++i)
        if (!i || up[i].first != up[i - 1].first) {
          float& w = firm[up[i].first];
          w = std::max(w, std::min(w * 10, up[i].second));
        }
      std::vector<char> region(std::size_t(F), 0);
      for (int f = 0; f < F; ++f) region[std::size_t(f)] = !where[std::size_t(f)].empty();
      loosen(std::move(region));
      prepare();
      descend(15);
      many = folds(false);
      if (many < fewest) fewest = many, best = x, idle = 0;
      else ++idle;
    }
    if (many > fewest) x = best, surface(), folds(true);
  }

  // The last look, on the net that stays. Where it has clearly left the mesh over more than a few points, it is mended
  // in place: laying the patches again moves such faults about. The points left off are given to the fit again, where
  // the surface is now closest to them, and it is made less stiff there; each sample there goes to its closest spot
  // too at first, and later the mesh there counts for more. What turns out best is kept, and what is left is told of.
  std::vector<Vec3> stray;
  if (last.tolerance > 0 && (!last.stays || last.stays(asNets()))) {
    Nets now = asNets();
    Spoiled bad = spoiled(e, L, now, last.tolerance);
    auto folded = [&] { return std::count(plain.begin(), plain.end(), char(1)); };
    std::vector<Vec3> best = x;
    std::size_t fewest = bad.points;
    auto bestFolded = folded();
    stray = bad.places;
    for (int round = 0; round < 4 && bad.points; ++round) {
      std::vector<char> here(static_cast<std::size_t>(F), 0);
      // the fit is told again of the points left off, where the surface is now closest to them, and where an edge
      // strays, where on the border those places of it belong
      for (const Spoiled::Hold& h : bad.edges) {
        here[std::size_t(h.f)] = 1;
        q.push_back({h.f, float(h.u), float(h.v), 2.f, floats(h.to - middle), floats(h.n), true, false});
      }
      for (std::size_t i = 0; i < e.p.size(); ++i)
        if (bad.around[i]) {
          const Spot at = closest(L, now, e.p[i], L.at[i]);
          q.push_back({at.f, float(at.u), float(at.v), 1.f, floats(e.p[i] - middle), floats(e.n[i]), false, false});
        }
      qf = byPatch(q, F);
      for (std::size_t i = 0; i < e.p.size(); ++i)
        if (bad.around[i]) here[std::size_t(L.at[i].f)] = 1, here[std::size_t(closest(L, now, e.p[i], L.at[i]).f)] = 1;
      loosen(here);
      for (std::size_t f = 0; f < std::size_t(F); ++f) {
        if (!here[f]) continue;
        if (round < 2)
          for (std::size_t c = 0; c < cellsEach; ++c) firm[f * cellsEach + c] *= .1f;
        else
          lean[f] = std::min(lean[f] * 6.f, 36.f);
      }
      if (round < 2)
        for (Sample& sm : q) {
          if (!here[std::size_t(sm.f)] || sm.whole) continue;
          Spot at;
          at.f = sm.f, at.u = sm.u, at.v = sm.v;
          const Spot to = closest(L, now, vec(sm.p) + middle, at);
          if (to.f == sm.f) sm.u = float(to.u), sm.v = float(to.v);
        }
      prepare();
      descend(25);
      folds(false);
      // what folds for being let go so much is stiffened again, cell by cell
      for (int again = 0; again < 3 && folded() > bestFolded; ++again) {
        for (std::size_t f = 0; f < std::size_t(F); ++f)
          for (int cell : where[f]) firm[f * cellsEach + std::size_t(cell)] *= 10;
        prepare();
        descend(15);
        folds(false);
      }
      now = asNets();
      bad = spoiled(e, L, now, last.tolerance);
      if (bad.points < fewest && folded() <= bestFolded) best = x, fewest = bad.points, bestFolded = folded(), stray = bad.places;
    }
    if (x.size() == best.size()) x = best, surface(), folds(true);
  }

  Nets out;
  out.stray = std::move(stray);
  out.cells = k;
  out.c = std::move(net);
  for (auto& c : out.c) c += middle;
  out.turned.assign(std::size_t(F), 0);
  for (std::size_t f = 0; f < std::size_t(F); ++f) out.turned[f] = plain[f];
  return out;
}

namespace {

void spread(const Even& e, std::vector<char>& mark, int rings) {
  for (int ring = 0; ring < rings; ++ring) {
    const std::vector<char> was = mark;
    for (const Tri& t : e.t)
      if (was[std::size_t(t[0])] || was[std::size_t(t[1])] || was[std::size_t(t[2])])
        for (int v : t) mark[std::size_t(v)] = 1;
  }
}

// Where the mesh itself is rough (it turns by 14 degrees or more from one point to the next), and three rings round:
// a smooth surface is not to be judged there, and smaller patches would only follow the roughness more closely.
std::vector<char> roughMesh(const Even& e) {
  std::vector<char> mark(e.p.size(), 0);
  for (const Tri& t : e.t)
    for (std::size_t k = 0; k < 3; ++k) {
      const std::size_t a = std::size_t(t[k]), b = std::size_t(t[(k + 1) % 3]);
      if ((e.n[a] - e.n[b]).length() >= 0.25) mark[a] = mark[b] = 1;
    }
  spread(e, mark, 3);
  return mark;
}

// One marked point here and there is noise: a fault leaves several close together. Those with six or more within
// about three of the mesh's sides stay marked; the number left.
std::size_t bunched(const Even& e, std::vector<char>& mark) {
  const double cube = 3 * e.spacing;
  auto key = [&](const Vec3& p, int dx, int dy, int dz) {
    auto part = [&](double v, int d) { return std::uint64_t(std::int64_t(std::floor(v / cube)) + d + (1 << 20)) & 0x1fffff; };
    return part(p.x, dx) << 42 | part(p.y, dy) << 21 | part(p.z, dz);
  };
  std::unordered_map<std::uint64_t, int> many;
  for (std::size_t i = 0; i < e.p.size(); ++i)
    if (mark[i]) ++many[key(e.p[i], 0, 0, 0)];
  std::vector<char> kept(e.p.size(), 0);
  std::size_t count = 0;
  for (std::size_t i = 0; i < e.p.size(); ++i) {
    if (!mark[i]) continue;
    int near = 0;
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz) {
          const auto it = many.find(key(e.p[i], dx, dy, dz));
          if (it != many.end()) near += it->second;
        }
    if (near >= 6) kept[i] = 1, ++count;
  }
  mark.swap(kept);
  return count;
}

}  // namespace

std::vector<char> ripples(const Even& e, const Layout& L, const Nets& N, bool creases, int rings) {
  const std::size_t n = e.p.size();
  std::vector<Vec3> lean(n);  // the surface's normal less the mesh's, at each point
  pieces(n, 4096, [&](std::size_t lo, std::size_t hi) {
    for (std::size_t i = lo; i < hi; ++i) {
      const Spot& at = L.at[i];
      Vec3 du, dv;
      onNet(N, at.f, std::clamp(at.u, 1e-3, 1 - 1e-3), std::clamp(at.v, 1e-3, 1 - 1e-3), &du, &dv);
      lean[i] = du.cross(dv).normalized() - e.n[i];
    }
  });
  // not to be judged: where the mesh runs through itself or is rough, or by an edge
  std::vector<char> apart = crossedPoints(e);
  {
    std::vector<char> edge = e.onLine;
    spread(e, edge, 6);
    const std::vector<char> coarse = roughMesh(e);
    for (std::size_t i = 0; i < n; ++i) apart[i] = apart[i] || edge[i] || coarse[i];
    if (creases && !e.crease.empty()) {
      std::vector<char> by = e.crease;
      spread(e, by, 3);
      for (std::size_t i = 0; i < n; ++i) apart[i] = apart[i] || by[i];
    }
  }
  std::vector<char> rough(n, 0);
  for (const Tri& t : e.t)
    for (std::size_t k = 0; k < 3; ++k) {
      const std::size_t a = std::size_t(t[k]), b = std::size_t(t[(k + 1) % 3]);
      if (apart[a] || apart[b]) continue;
      // over 4 degrees of change in the lean along one side
      if ((lean[a] - lean[b]).length() > 0.075) rough[a] = rough[b] = 1;
    }
  if (!bunched(e, rough)) return {};
  spread(e, rough, rings);
  return rough;
}

Spot closest(const Layout& L, const Nets& N, const Vec3& p, Spot at, double* away) {
  Spot best = at;
  double least = 1e300;
  for (int step = 0; step < 8; ++step) {
    Vec3 du, dv;
    const Vec3 d = p - onNet(N, at.f, at.u, at.v, &du, &dv);
    if (d.length() < least) least = d.length(), best = at;
    const double a = du.dot(du), b = du.dot(dv), c = dv.dot(dv), x = d.dot(du), y = d.dot(dv), det = a * c - b * b;
    if (!(det > 1e-12 * a * c)) break;
    const double u = at.u + (c * x - b * y) / det, v = at.v + (a * y - b * x) / det;
    // the side it would leave by, if any
    const double out[4] = {-v, u - 1, v - 1, -u};
    const int side = int(std::max_element(out, out + 4) - out);
    const Patch& patch = L.p[std::size_t(at.f)];
    const double cu = std::clamp(u, 0.0, 1.0), cv = std::clamp(v, 0.0, 1.0);
    if (step < 6 && out[side] > 0 && patch.nb[std::size_t(side)] >= 0) {
      double along, in;
      toLocal(side, cu, cv, along, in);
      at.f = patch.nb[std::size_t(side)];
      fromLocal(patch.ns[std::size_t(side)], 1 - along, std::min(out[side], 0.5), at.u, at.v);
      continue;
    }
    at.u = cu, at.v = cv;
  }
  const double last = (p - onNet(N, at.f, at.u, at.v)).length();
  if (last < least) least = last, best = at;
  if (away) *away = least;
  return best;
}

namespace {

// Where a patch's own edge along an open border has left the mesh's border by more than a quarter of the mesh's usual
// side: a flap hanging past it, or a bite out of it. A corner with no point of the border to hold it does that.
std::vector<Spoiled::Hold> strayEdges(const Even& e, const Layout& L, const Nets& N) {
  std::vector<Spoiled::Hold> out;
  std::vector<std::uint64_t> border;
  double longest = 0;
  for (const auto& [key, kind] : e.line)
    if (kind == 2) {
      border.push_back(key);
      longest = std::max(longest, (e.p[std::size_t(key >> 32)] - e.p[std::size_t(key & 0xffffffffu)]).length());
    }
  if (border.empty()) return out;
  std::sort(border.begin(), border.end());
  const double reach = .25 * e.spacing, cube = std::max(longest, e.spacing) + reach;
  auto key = [&](const Vec3& p, int dx, int dy, int dz) {
    auto part = [&](double v, int d) { return std::uint64_t(std::int64_t(std::floor(v / cube)) + d + (1 << 20)) & 0x1fffff; };
    return part(p.x, dx) << 42 | part(p.y, dy) << 21 | part(p.z, dz);
  };
  std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> near;  // by the box the middle of a side lies in
  for (std::uint64_t k : border) near[key((e.p[std::size_t(k >> 32)] + e.p[std::size_t(k & 0xffffffffu)]) * .5, 0, 0, 0)].push_back(k);
  constexpr int kAlong = 24;
  for (std::size_t f = 0; f < L.p.size(); ++f)
    for (int side = 0; side < 4; ++side) {
      if (L.p[f].nb[std::size_t(side)] >= 0) continue;
      for (int t = 0; t <= kAlong; ++t) {
        double u, v;
        fromLocal(side, double(t) / kAlong, 0, u, v);
        const Vec3 p = onNet(N, int(f), u, v);
        double least = 1e300;
        Spoiled::Hold hold{int(f), u, v, {}, {}};
        for (int dx = -1; dx <= 1; ++dx)
          for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz) {
              const auto it = near.find(key(p, dx, dy, dz));
              if (it == near.end()) continue;
              for (std::uint64_t k : it->second) {
                const std::size_t i = std::size_t(k >> 32), j = std::size_t(k & 0xffffffffu);
                const Vec3 along = e.p[j] - e.p[i];
                const double w = std::clamp((p - e.p[i]).dot(along) / std::max(along.dot(along), 1e-300), 0.0, 1.0);
                const double d = (p - e.p[i] - along * w).length();
                if (d < least) least = d, hold.to = e.p[i] + along * w, hold.n = e.n[w < .5 ? i : j];
              }
            }
        if (least > reach && least < 1e299) out.push_back(hold);
      }
    }
  return out;
}

}  // namespace

Spoiled spoiled(const Even& e, const Layout& L, const Nets& N, double tolerance) {
  const std::size_t n = e.p.size();
  std::vector<char> apart = crossedPoints(e), bad(n, 0);
  {
    std::vector<char> edge(n, 0);
    for (std::size_t i = 0; i < n; ++i) edge[i] = e.onLine[i] || e.sharp[i] || (!e.crease.empty() && e.crease[i] == 1);
    spread(e, edge, 2);
    const std::vector<char> coarse = roughMesh(e);
    for (std::size_t i = 0; i < n; ++i) apart[i] = apart[i] || edge[i] || coarse[i];
  }
  pieces(n, 4096, [&](std::size_t lo, std::size_t hi) {
    for (std::size_t i = lo; i < hi; ++i) {
      if (apart[i]) continue;
      // judged where the surface comes closest: a point's own spot may lie well along the surface from there
      double away = 0;
      const Spot at = closest(L, N, e.p[i], L.at[i], &away);
      Vec3 du, dv;
      onNet(N, at.f, std::clamp(at.u, 1e-3, 1 - 1e-3), std::clamp(at.v, 1e-3, 1 - 1e-3), &du, &dv);
      // over 8 degrees of lean, or ten times the tolerance off
      bad[i] = du.cross(dv).normalized().dot(e.n[i]) < .99027 || away > 10 * tolerance;
    }
  });
  Spoiled out;
  out.points = bunched(e, bad);
  out.edges = strayEdges(e, L, N);
  // the places, the worst (most points) first
  std::vector<std::pair<std::size_t, Vec3>> places;  // points, their sum
  for (std::size_t i = 0; i < n; ++i) {
    if (!bad[i]) continue;
    auto near = std::find_if(places.begin(), places.end(), [&](const auto& p) { return (p.second / double(p.first) - e.p[i]).length() < 15 * e.spacing; });
    if (near == places.end())
      places.push_back({1, e.p[i]});
    else
      ++near->first, near->second += e.p[i];
  }
  for (const Spoiled::Hold& h : out.edges) {
    ++out.points;
    auto near = std::find_if(places.begin(), places.end(), [&](const auto& p) { return (p.second / double(p.first) - h.to).length() < 15 * e.spacing; });
    if (near == places.end())
      places.push_back({1, h.to});
    else
      ++near->first, near->second += h.to;
  }
  std::stable_sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  for (const auto& p : places) out.places.push_back(p.second / double(p.first));
  if (!out.points) return out;
  spread(e, bad, 3);
  out.around = std::move(bad);
  return out;
}

namespace {

// The net with some patches in twice the cells: `fine` holds theirs, one after another in the order of `of`.
Nets mixed(const Nets& N, const std::vector<int>& of, const std::vector<Vec3>& fine, const std::vector<char>& take) {
  const std::size_t F = N.turned.size(), n = std::size_t(N.cells) + 3, m = 2 * std::size_t(N.cells) + 3;
  std::vector<int> from(F, -1);
  for (std::size_t z = 0; z < of.size(); ++z)
    if (take[z]) from[std::size_t(of[z])] = int(z);
  Nets out;
  out.cells = N.cells, out.turned = N.turned, out.stray = N.stray;
  out.each.assign(F, N.cells);
  out.start.assign(F, 0);
  for (std::size_t f = 0; f < F; ++f) {
    out.start[f] = out.c.size();
    if (from[f] < 0) {
      out.c.insert(out.c.end(), N.of(int(f)), N.of(int(f)) + n * n);
    } else {
      out.each[f] = 2 * N.cells;
      const auto first = fine.begin() + std::ptrdiff_t(std::size_t(from[f]) * m * m);
      out.c.insert(out.c.end(), first, first + std::ptrdiff_t(m * m));
    }
  }
  return out;
}

}  // namespace

// A cubic on k cells as the very same cubic on twice as many: each of its new control points as a sum of the old.
std::vector<std::vector<double>> halved(int k) {
  std::vector<double> knot(3, 0.0);
  for (int i = 0; i <= k; ++i) knot.push_back(double(i) / k);
  knot.insert(knot.end(), 3, 1.0);
  const std::size_t n = std::size_t(k) + 3;
  std::vector<std::vector<double>> P(n, std::vector<double>(n, 0.0));
  for (std::size_t i = 0; i < n; ++i) P[i][i] = 1;
  for (int s = 0; s < k; ++s) {  // a knot put in the middle of each cell (Boehm)
    const double t = (s + .5) / k;
    std::size_t m = 3;
    while (knot[m + 1] <= t) ++m;
    std::vector<std::vector<double>> Q;
    for (std::size_t i = 0; i <= P.size(); ++i) {
      if (i + 3 <= m) Q.push_back(P[i]);
      else if (i > m) Q.push_back(P[i - 1]);
      else {
        const double a = (t - knot[i]) / (knot[i + 3] - knot[i]);
        std::vector<double> row(n);
        for (std::size_t j = 0; j < n; ++j) row[j] = P[i - 1][j] * (1 - a) + P[i][j] * a;
        Q.push_back(std::move(row));
      }
    }
    P = std::move(Q);
    knot.insert(knot.begin() + std::ptrdiff_t(m) + 1, t);
  }
  return P;
}

int finer(const Even& e, const Layout& L, Nets& N, double fair, double tolerance, const Progress& progress) {
  const std::size_t F = L.p.size(), points = e.p.size();
  const int k = N.cells;
  const std::size_t n = std::size_t(k) + 3, m = 2 * std::size_t(k) + 3;
  // Which patches: those that ripple and the ones beside them, those along a ridge that stands off the mesh, and those
  // round where the surfaces leave the mesh.
  std::vector<char> take(F, 0);
  auto widen = [&](std::vector<char>& mark, int rings) {
    for (int r = 0; r < rings; ++r) {
      const std::vector<char> was = mark;
      for (std::size_t f = 0; f < F; ++f)
        if (was[f])
          for (int v : L.p[f].v)
            for (const auto& [g, c] : L.fan[std::size_t(v)]) mark[std::size_t(g)] = 1;
    }
  };
  auto beside = [&](std::vector<char>& mark) {  // and the patches across their sides
    const std::vector<char> was = mark;
    for (std::size_t f = 0; f < F; ++f)
      if (was[f])
        for (int g : L.p[f].nb)
          if (g >= 0) mark[std::size_t(g)] = 1;
  };
  {
    const std::vector<char> rough = ripples(e, L, N, true, 0);
    for (std::size_t i = 0; i < rough.size(); ++i)
      if (rough[i]) take[std::size_t(L.at[i].f)] = 1;
    beside(take);
    // A narrow ridge too fine for its cells: its patch stands off the mesh, and so do the next ones along it.
    std::vector<double> off(F, 0), on(F, 0);
    std::vector<float> away(points, 0);
    pieces(points, 4096, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t i = lo; i < hi; ++i) {
        double d = 0;
        closest(L, N, e.p[i], L.at[i], &d);
        away[i] = float(d);
      }
    });
    for (std::size_t i = 0; i < points; ++i) off[std::size_t(L.at[i].f)] += away[i], ++on[std::size_t(L.at[i].f)];
    std::vector<char> ridge(F, 0);
    std::vector<int> todo;
    for (std::size_t f = 0; f < F; ++f)
      if (on[f] > 0 && off[f] > on[f] * .4 * tolerance) ridge[f] = 1, todo.push_back(int(f));
    while (!todo.empty()) {
      const int f = todo.back();
      todo.pop_back();
      for (int g : L.p[std::size_t(f)].nb)
        if (g >= 0 && !ridge[std::size_t(g)] && on[std::size_t(g)] > 0 && off[std::size_t(g)] > on[std::size_t(g)] * .3 * tolerance) ridge[std::size_t(g)] = 1, todo.push_back(g);
    }
    const Spoiled bad = spoiled(e, L, N, tolerance);
    std::vector<char> lost(F, 0);
    for (std::size_t i = 0; i < bad.around.size(); ++i)
      if (bad.around[i]) lost[std::size_t(L.at[i].f)] = 1;
    widen(lost, 2);
    for (std::size_t f = 0; f < F; ++f) take[f] = (take[f] || ridge[f] || lost[f]) && !N.turned[f];
  }
  std::vector<int> index(F, -1), of;
  for (std::size_t f = 0; f < F; ++f)
    if (take[f]) index[f] = int(of.size()), of.push_back(int(f));
  if (of.empty()) return 0;

  // The layout of those patches alone. Where they meet the rest is cut like a line.
  Layout sub;
  sub.corners = L.corners, sub.open = L.open, sub.creased = L.creased;
  sub.fan.resize(std::size_t(L.corners));
  std::vector<char> cut(std::size_t(L.corners), 0);
  for (std::size_t v = 0; v < std::size_t(L.corners); ++v) {
    for (const auto& [g, c] : L.fan[v])
      if (index[std::size_t(g)] >= 0) sub.fan[v].push_back({index[std::size_t(g)], c});
      else cut[v] = 1;
    if (sub.fan[v].empty()) sub.creased[v] = 0, sub.open[v] = 0;
    else if (cut[v]) sub.creased[v] = 1, sub.open[v] = 1;
  }
  for (int f : of) {
    Patch p = L.p[std::size_t(f)];
    for (std::size_t s = 0; s < 4; ++s)
      if (p.nb[s] >= 0 && index[std::size_t(p.nb[s])] >= 0) p.nb[s] = index[std::size_t(p.nb[s])];
      else p.nb[s] = -1, p.ns[s] = -1, p.line[s] = 1;
    sub.p.push_back(p);
  }

  // Their net as it is, in the finer cells, and what may not move: two rows along every side to a patch outside (or
  // the mesh's border), which keeps both the edge and the way the surface leaves it.
  Part part{&L, index, std::vector<Vec3>(of.size() * m * m), std::vector<char>(of.size() * m * m, 0)};
  const auto R = halved(k);
  std::vector<Vec3> half(n * m);
  for (std::size_t z = 0; z < of.size(); ++z) {
    const std::size_t f = std::size_t(of[z]);
    const Vec3* c = N.of(of[z]);
    for (std::size_t j = 0; j < n; ++j)
      for (std::size_t i = 0; i < m; ++i) {
        Vec3 s{};
        for (std::size_t a = 0; a < n; ++a)
          if (R[i][a] != 0) s += c[j * n + a] * R[i][a];
        half[j * m + i] = s;
      }
    for (std::size_t j = 0; j < m; ++j)
      for (std::size_t i = 0; i < m; ++i) {
        Vec3 s{};
        for (std::size_t b = 0; b < n; ++b)
          if (R[j][b] != 0) s += half[b * m + i] * R[j][b];
        part.base[z * m * m + j * m + i] = s;
      }
    auto hold = [&](std::size_t x, std::size_t y) { part.held[z * m * m + y * m + x] = 1; };
    for (int side = 0; side < 4; ++side) {
      const int g = L.p[f].nb[std::size_t(side)];
      if (g >= 0 && index[std::size_t(g)] >= 0) continue;
      for (std::size_t a = 0; a < m; ++a)
        for (std::size_t q = 0; q < 2; ++q) {
          if (side == 0) hold(a, q);
          else if (side == 1) hold(m - 1 - q, a);
          else if (side == 2) hold(m - 1 - a, m - 1 - q);
          else hold(q, m - 1 - a);
        }
    }
    for (int c2 = 0; c2 < 4; ++c2) {
      const std::size_t v = std::size_t(L.p[f].v[std::size_t(c2)]);
      if (!cut[v] && !L.open[v]) continue;
      const std::size_t x0 = c2 == 1 || c2 == 2 ? m - 2 : 0, y0 = c2 >= 2 ? m - 2 : 0;
      for (std::size_t y = y0; y < y0 + 2; ++y)
        for (std::size_t x = x0; x < x0 + 2; ++x) hold(x, y);
    }
  }
  const Nets fine = solve(e, sub, 2 * k, fair, progress, {}, &part);

  // Each group of patches that hang together is kept only if it is the better for it.
  std::vector<int> group(of.size(), -1);
  int groups = 0;
  for (std::size_t z = 0; z < of.size(); ++z) {
    if (group[z] >= 0) continue;
    std::vector<int> todo{int(z)};
    group[z] = groups;
    while (!todo.empty()) {
      const int a = todo.back();
      todo.pop_back();
      for (int b : sub.p[std::size_t(a)].nb)
        if (b >= 0 && group[std::size_t(b)] < 0) group[std::size_t(b)] = groups, todo.push_back(b);
    }
    ++groups;
  }
  const Nets all = mixed(N, of, fine.c, std::vector<char>(of.size(), 1));
  auto groupOf = [&](std::size_t i) {
    const int z = index[std::size_t(L.at[i].f)];
    return z < 0 ? -1 : group[std::size_t(z)];
  };
  std::vector<char> judged(points, 0), apart = crossedPoints(e);
  for (const Tri& t : e.t)
    if (groupOf(std::size_t(t[0])) >= 0 || groupOf(std::size_t(t[1])) >= 0 || groupOf(std::size_t(t[2])) >= 0)
      for (int v : t) judged[std::size_t(v)] = 1;
  {
    std::vector<char> edge = e.onLine;
    spread(e, edge, 6);
    const std::vector<char> coarse = roughMesh(e);
    std::vector<char> by = e.crease;
    by.resize(points, 0);
    spread(e, by, 3);
    for (std::size_t i = 0; i < points; ++i) apart[i] = apart[i] || edge[i] || coarse[i] || by[i];
  }
  struct Look {
    std::vector<std::size_t> rough, lost;  // by group: sides over which the lean jumps, points clearly off
    std::vector<double> far, sum;          // the farthest, and how far all of them lie together
  };
  auto look = [&](const Nets& T) {
    std::vector<Vec3> lean(points);
    std::vector<double> away(points, 0);
    std::vector<char> off(points, 0);
    pieces(points, 4096, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t i = lo; i < hi; ++i) {
        if (!judged[i]) continue;
        const Spot at = closest(L, T, e.p[i], L.at[i], &away[i]);
        Vec3 du, dv;
        onNet(T, at.f, std::clamp(at.u, 1e-3, 1 - 1e-3), std::clamp(at.v, 1e-3, 1 - 1e-3), &du, &dv);
        const Vec3 normal = du.cross(dv).normalized();
        lean[i] = normal - e.n[i];
        off[i] = normal.dot(e.n[i]) < .99027 || away[i] > 10 * tolerance;
      }
    });
    Look l{std::vector<std::size_t>(std::size_t(groups), 0), std::vector<std::size_t>(std::size_t(groups), 0), std::vector<double>(std::size_t(groups), 0.0),
           std::vector<double>(std::size_t(groups), 0.0)};
    for (const Tri& t : e.t)
      for (std::size_t s = 0; s < 3; ++s) {
        const std::size_t a = std::size_t(t[s]), b = std::size_t(t[(s + 1) % 3]);
        const int g = std::max(groupOf(a), groupOf(b));
        if (g >= 0 && !apart[a] && !apart[b] && (lean[a] - lean[b]).length() > 0.075) ++l.rough[std::size_t(g)];
      }
    for (std::size_t i = 0; i < points; ++i) {
      const int g = groupOf(i);
      if (g < 0) continue;
      l.far[std::size_t(g)] = std::max(l.far[std::size_t(g)], away[i]), l.sum[std::size_t(g)] += away[i];
      if (!apart[i] && off[i]) ++l.lost[std::size_t(g)];
    }
    return l;
  };
  const Look before = look(N), after = look(all);
  std::vector<char> better(std::size_t(groups), 0), keep(of.size(), 0);
  for (std::size_t g = 0; g < std::size_t(groups); ++g)
    better[g] = (after.rough[g] < before.rough[g] || after.lost[g] < before.lost[g] || after.sum[g] < .6 * before.sum[g]) &&
                after.rough[g] <= before.rough[g] && after.lost[g] <= before.lost[g] && after.far[g] <= before.far[g] + tolerance;
  // Nor one where the finer surface swings far more sharply than the one it had: fine enough to go in and out of
  // every facet of a crumb of rough mesh.
  auto swing = [&](const Nets& T, int f) {  // the most its normal turns from one place to the next, in degrees
    constexpr int q = 32;
    std::array<Vec3, q> last{};
    double most = 1;  // the cosine
    for (int y = 0; y < q; ++y) {
      Vec3 left{};
      for (int x = 0; x < q; ++x) {
        Vec3 du, dv;
        onNet(T, f, (x + .5) / q, (y + .5) / q, &du, &dv);
        const Vec3 here = du.cross(dv).normalized();
        if (x) most = std::min(most, here.dot(left));
        if (y) most = std::min(most, here.dot(last[std::size_t(x)]));
        left = last[std::size_t(x)] = here;
      }
    }
    return std::acos(std::clamp(most, -1.0, 1.0)) * 180 / kPi;
  };
  for (std::size_t z = 0; z < of.size(); ++z) {
    const std::size_t g = std::size_t(group[z]);
    if (fine.turned[z] || (better[g] && swing(all, of[z]) > swing(N, of[z]) + 25)) better[g] = 0;
  }
  int kept = 0;
  for (std::size_t z = 0; z < of.size(); ++z) keep[z] = better[std::size_t(group[z])], kept += keep[z];
  if (!kept) return 0;
  const bool told = !N.stray.empty();
  N = mixed(N, of, fine.c, keep);
  if (told) N.stray = spoiled(e, L, N, tolerance).places;
  return kept;
}

Vec3 onNet(const Nets& N, int patch, double u, double v, Vec3* du, Vec3* dv) {
  const int k = N.along(patch), n = k + 3;
  int iu, iv;
  double a[4], a1[4], a2[4], b[4], b1[4], b2[4];
  basis(k, u, iu, a, a1, a2);
  basis(k, v, iv, b, b1, b2);
  Vec3 p{}, x{}, y{};
  const Vec3* c = N.of(patch);
  for (int j = 0; j < 4; ++j)
    for (int i = 0; i < 4; ++i) {
      const Vec3& q = c[(iv + j) * n + iu + i];
      p += q * (a[i] * b[j]);
      x += q * (a1[i] * b[j]);
      y += q * (a[i] * b1[j]);
    }
  if (du) *du = x * double(k);
  if (dv) *dv = y * double(k);
  return p;
}

}  // namespace ak::reverse::wrap
