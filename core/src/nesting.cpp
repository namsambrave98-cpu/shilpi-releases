// See akriti/nesting.hpp. Built with -fno-math-errno so the overlap sums use the processor's vector unit.
// The separation and shrinking follow sparrow (MIT, (c) 2025
// Jeroen Gardeyn, KU Leuven); the collision tests, holes, sheets and threading are our own.
#include <akriti/nesting.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <deque>
#include <mutex>
#include <memory>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <numeric>
#include <queue>
#include <random>
#include <thread>

namespace ak::nest {
namespace {

constexpr double kPi = 3.14159265358979323846;
using Clock = std::chrono::steady_clock;
using Rng = std::mt19937_64;

double uniform(Rng& r, double lo, double hi) { return hi > lo ? lo + (hi - lo) * (double(r() >> 11) * 0x1.0p-53) : lo; }

// ---- plane geometry ----------------------------------------------------------------------
struct Box {
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  void add(V p) { x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y); }
  double w() const { return x1 - x0; }
  double h() const { return y1 - y0; }
  bool meets(const Box& o, double d) const { return x0 - d <= o.x1 && o.x0 - d <= x1 && y0 - d <= o.y1 && o.y0 - d <= y1; }
  bool within(const Box& o) const { return x0 >= o.x0 && y0 >= o.y0 && x1 <= o.x1 && y1 <= o.y1; }
};
struct Circle {
  double x, y, r;
};

double pointSeg2(V p, V a, V b) {
  const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
  double t = l > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l : 0;
  t = std::clamp(t, 0.0, 1.0);
  const double ex = a.x + t * dx - p.x, ey = a.y + t * dy - p.y;
  return ex * ex + ey * ey;
}
double turnOf(V a, V b, V c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
double segSeg2(V a, V b, V c, V d) {
  const double d1 = turnOf(c, d, a), d2 = turnOf(c, d, b), d3 = turnOf(a, b, c), d4 = turnOf(a, b, d);
  if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return 0;
  return std::min({pointSeg2(a, c, d), pointSeg2(b, c, d), pointSeg2(c, a, b), pointSeg2(d, a, b)});
}

// Even-odd over every loop: inside the outline and outside its holes.
bool inMaterial(const std::vector<V>& v, const std::vector<int>& next, V q) {
  bool in = false;
  for (std::size_t i = 0; i < v.size(); ++i) {
    const V a = v[i], b = v[next[i]];
    if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) in = !in;
  }
  return in;
}

Poly simplify(const Poly& in, double tol) {
  if (in.size() < 5 || tol <= 0) return in;
  // Douglas-Peucker on the two halves between far apart points.
  std::size_t far = 0;
  double best = -1;
  for (std::size_t i = 1; i < in.size(); ++i) {
    const double d = std::hypot(in[i].x - in[0].x, in[i].y - in[0].y);
    if (d > best) best = d, far = i;
  }
  std::vector<char> keep(in.size(), 0);
  keep[0] = keep[far] = 1;
  std::vector<std::pair<std::size_t, std::size_t>> todo{{0, far}, {far, in.size()}};
  while (!todo.empty()) {
    auto [a, b] = todo.back();
    todo.pop_back();
    double worst = tol * tol;
    std::size_t at = 0;
    for (std::size_t i = a + 1; i < b; ++i) {
      const double d = pointSeg2(in[i], in[a], in[b % in.size()]);
      if (d > worst) worst = d, at = i;
    }
    if (at) {
      keep[at] = 1;
      todo.push_back({a, at});
      todo.push_back({at, b});
    }
  }
  Poly out;
  for (std::size_t i = 0; i < in.size(); ++i)
    if (keep[i]) out.push_back(in[i]);
  return out.size() >= 3 ? out : in;
}

double hullArea(Poly p) {
  std::sort(p.begin(), p.end(), [](V a, V b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
  if (p.size() < 3) return 0;
  Poly h(2 * p.size());
  std::size_t k = 0;
  for (std::size_t i = 0; i < p.size(); ++i) {
    while (k >= 2 && turnOf(h[k - 2], h[k - 1], p[i]) <= 0) --k;
    h[k++] = p[i];
  }
  for (std::size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
    while (k >= t && turnOf(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
    h[k++] = p[i - 1];
  }
  h.resize(k - 1);
  return area(h);
}

// ---- a part, ready for the optimiser ---------------------------------------------------------
struct Shape {
  std::vector<V> v;                 // outline then holes, about the reference point
  V mid;                            // where that point is in the part's own coordinates
  std::vector<int> next;
  std::vector<Circle> poles;        // circles inside the material, largest first
  double diam = 0, hull = 0, netArea = 0, minDim = 0, penalty = 0;
  std::vector<double> square;       // free parts: the angles at which its bounds are smallest, and quarter turns
  std::vector<double> fits;         // free parts: every angle at which it fits the sheet
};

// The largest circle that lies in the material and clear of the circles found before.
Circle largestCircle(const std::vector<V>& v, const std::vector<int>& next, const std::vector<Circle>& taken, const Box& box, double precision) {
  struct Cell {
    double x, y, h, d, most;
    bool operator<(const Cell& o) const { return most < o.most; }
  };
  auto value = [&](V p) {
    double d = 1e300;
    for (std::size_t i = 0; i < v.size(); ++i) d = std::min(d, pointSeg2(p, v[i], v[next[i]]));
    d = std::sqrt(d);
    if (!inMaterial(v, next, p)) d = -d;
    for (const Circle& c : taken) d = std::min(d, std::hypot(p.x - c.x, p.y - c.y) - c.r);
    return d;
  };
  auto make = [&](double x, double y, double h) {
    const double d = value({x, y});
    return Cell{x, y, h, d, d + h * std::sqrt(2.0)};
  };
  std::priority_queue<Cell> q;
  const double size = std::max(std::min(box.w(), box.h()), std::max(box.w(), box.h()) / 16);
  for (double x = box.x0; x < box.x1; x += size)
    for (double y = box.y0; y < box.y1; y += size) q.push(make(x + size / 2, y + size / 2, size / 2));
  Cell best = make((box.x0 + box.x1) / 2, (box.y0 + box.y1) / 2, 0);
  int looked = 0;
  while (!q.empty() && looked++ < 4000) {
    const Cell c = q.top();
    q.pop();
    if (c.d > best.d) best = c;
    if (c.most - best.d <= precision) break;
    const double h = c.h / 2;
    for (double dx : {-h, h})
      for (double dy : {-h, h}) q.push(make(c.x + dx, c.y + dy, h));
  }
  return {best.x, best.y, std::max(best.d, 0.0)};
}

Shape makeShape(const Part& part, bool keepHoles, double tol) {
  Shape s;
  Poly outline = simplify(part.outline, tol);
  Box box;
  for (V p : outline) box.add(p);
  const V mid{(box.x0 + box.x1) / 2, (box.y0 + box.y1) / 2};
  s.mid = mid;
  auto addLoop = [&](const Poly& loop) {
    const int first = static_cast<int>(s.v.size());
    for (V p : loop) s.v.push_back({p.x - mid.x, p.y - mid.y});
    for (int i = first; i < static_cast<int>(s.v.size()); ++i) s.next.push_back(i + 1 < static_cast<int>(s.v.size()) ? i + 1 : first);
  };
  addLoop(outline);
  s.netArea = area(part.outline);
  for (const Poly& h : part.holes) {
    s.netArea -= area(h);
    if (keepHoles && h.size() >= 3) addLoop(simplify(h, tol));
  }
  Box local{box.x0 - mid.x, box.y0 - mid.y, box.x1 - mid.x, box.y1 - mid.y};
  s.minDim = std::max(std::min(local.w(), local.h()), 1e-6);
  s.diam = std::hypot(local.w(), local.h());
  s.hull = std::max(hullArea(outline), 1e-9);
  s.penalty = std::sqrt(std::sqrt(s.hull));
  const double material = keepHoles ? std::max(s.netArea, 1e-9) : area(part.outline);
  double covered = 0;
  for (int i = 0; i < 48; ++i) {
    const Circle c = largestCircle(s.v, s.next, s.poles, local, std::max(s.minDim * 0.02, s.diam * 0.001));
    if (c.r <= s.diam * 0.002) break;
    s.poles.push_back(c);
    covered += kPi * c.r * c.r;
    if (i >= 8 && covered > material * 0.85) break;
  }
  if (s.poles.empty()) s.poles.push_back({s.v[0].x, s.v[0].y, s.diam * 0.002});
  return s;
}

// ---- a shape somewhere -------------------------------------------------------------------
struct Xf {
  double x = 0, y = 0, a = 0;
  bool m = false;
};
constexpr int kChunk = 8;
constexpr std::size_t kLanes = 8;
struct Geo {
  std::vector<V> v;
  std::vector<Box> chunk;           // bounds of each run of kChunk edges
  std::vector<Circle> poles;
  // The same circles again, about `ref`, for adding up overlaps eight at a time. Padded with empty ones.
  std::vector<float> px, py, pr;
  V ref;
  Box box;
};
void put(const Shape& s, const Xf& t, Geo& g) {
  const double c = std::cos(t.a), sn = std::sin(t.a), fx = t.m ? -1 : 1;
  const std::size_t n = s.v.size();
  g.v.resize(n);
  g.box = {};
  for (std::size_t i = 0; i < n; ++i) {
    const double px = s.v[i].x * fx, py = s.v[i].y;
    g.v[i] = {t.x + c * px - sn * py, t.y + sn * px + c * py};
    g.box.add(g.v[i]);
  }
  g.chunk.assign((n + kChunk - 1) / kChunk, {});
  for (std::size_t i = 0; i < n; ++i) g.chunk[i / kChunk].add(g.v[i]), g.chunk[i / kChunk].add(g.v[s.next[i]]);
  g.poles.resize(s.poles.size());
  const std::size_t padded = (s.poles.size() + kLanes - 1) / kLanes * kLanes;
  g.px.assign(padded, 0), g.py.assign(padded, 0), g.pr.assign(padded, 0);
  g.ref = {t.x, t.y};
  for (std::size_t i = 0; i < s.poles.size(); ++i) {
    const double px = s.poles[i].x * fx, py = s.poles[i].y, rx = c * px - sn * py, ry = sn * px + c * py;
    g.poles[i] = {t.x + rx, t.y + ry, s.poles[i].r};
    g.px[i] = static_cast<float>(rx), g.py[i] = static_cast<float>(ry), g.pr[i] = static_cast<float>(s.poles[i].r);
  }
}

// Nearer than d, or one inside the other's material.
bool collide(const Shape& sa, const Geo& a, const Shape& sb, const Geo& b, double d) {
  if (!a.box.meets(b.box, d)) return false;
  const std::size_t qa = std::min<std::size_t>(a.poles.size(), 6), qb = std::min<std::size_t>(b.poles.size(), 6);
  for (std::size_t i = 0; i < qa; ++i)
    for (std::size_t j = 0; j < qb; ++j) {
      const double dx = a.poles[i].x - b.poles[j].x, dy = a.poles[i].y - b.poles[j].y, r = a.poles[i].r + b.poles[j].r + d;
      if (dx * dx + dy * dy < r * r) return true;
    }
  const double d2 = d * d;
  for (std::size_t ca = 0; ca < a.chunk.size(); ++ca) {
    if (!a.chunk[ca].meets(b.box, d)) continue;
    for (std::size_t cb = 0; cb < b.chunk.size(); ++cb) {
      if (!a.chunk[ca].meets(b.chunk[cb], d)) continue;
      const std::size_t ea = std::min(a.v.size(), (ca + 1) * kChunk), eb = std::min(b.v.size(), (cb + 1) * kChunk);
      for (std::size_t i = ca * kChunk; i < ea; ++i) {
        const V p = a.v[i], q = a.v[sa.next[i]];
        const double x0 = std::min(p.x, q.x) - d, x1 = std::max(p.x, q.x) + d, y0 = std::min(p.y, q.y) - d, y1 = std::max(p.y, q.y) + d;
        const Box& bc = b.chunk[cb];
        if (x0 > bc.x1 || x1 < bc.x0 || y0 > bc.y1 || y1 < bc.y0) continue;
        for (std::size_t j = cb * kChunk; j < eb; ++j) {
          const V r = b.v[j], t = b.v[sb.next[j]];
          if (std::max(r.x, t.x) < x0 || std::min(r.x, t.x) > x1 || std::max(r.y, t.y) < y0 || std::min(r.y, t.y) > y1) continue;
          if (segSeg2(p, q, r, t) < d2) return true;
        }
      }
    }
  }
  if (a.box.within(b.box) && inMaterial(b.v, sb.next, a.v[0])) return true;
  if (b.box.within(a.box) && inMaterial(a.v, sa.next, b.v[0])) return true;
  return false;
}

// How badly two colliding shapes overlap, judged from their circles (sparrow, algorithms 3 and 4).
// Stops counting once the answer is known to reach `cap`.
double overlap(const Shape& sa, const Geo& a, const Shape& sb, const Geo& b, double d, double cap = 1e300) {
  const double eps = std::max(sa.diam, sb.diam) * 0.01, pen = sa.penalty * sb.penalty;
  const double c = cap / pen, stopAt = c < 1e150 ? (c * c - eps * eps) / kPi : 1e300;
  const float ox = static_cast<float>(b.ref.x - a.ref.x), oy = static_cast<float>(b.ref.y - a.ref.y);
  const float e = static_cast<float>(eps), e2 = e * e, gap = static_cast<float>(d);
  float sum[kLanes] = {};
  double total = 0;
  const std::size_t na = a.poles.size(), nb = b.px.size();
  for (std::size_t i = 0; i < na; ++i) {
    const float x = a.px[i] - ox, y = a.py[i] - oy, r = a.pr[i];
    for (std::size_t j = 0; j < nb; j += kLanes)
      for (std::size_t l = 0; l < kLanes; ++l) {
        const float dx = x - b.px[j + l], dy = y - b.py[j + l], q = b.pr[j + l];
        const float pd = r + q + gap - std::sqrt(dx * dx + dy * dy);
        sum[l] += (pd >= e ? pd : e2 / (2 * e - pd)) * (r < q ? r : q);
      }
    if ((i & 3) == 3 || i + 1 == na) {
      for (float& v : sum) total += v, v = 0;
      if (total >= stopAt) break;
    }
  }
  return std::sqrt(total * kPi + eps * eps) * pen;
}

// ---- the sheet as a grid of small squares ------------------------------------------------------
// A first layout is found by sliding each part's picture over the picture of what is already there,
// sixty-four squares at a time, which tries every position instead of random ones. A square is
// filled in a part's picture when the part touches it, and on the sheet when a placed part comes
// within the gap of it, so pictures that do not meet are parts that are far enough apart.
constexpr int kLevels = 12;                     // runs of up to 2^11 squares

// The squares (side c, the first one's corner at `from`) within r of the material: row, first, last + 1.
template <class Span>
void squaresNear(const std::vector<V>& v, const std::vector<int>& next, V from, double c, double r, int w, int h, const Span& span) {
  std::vector<double> xs;
  Box box;
  for (V p : v) box.add(p);
  const int j0 = std::max(0, static_cast<int>(std::floor((box.y0 - r - from.y) / c)));
  const int j1 = std::min(h - 1, static_cast<int>(std::ceil((box.y1 + r - from.y) / c)));
  auto emit = [&](int j, double x0, double x1) {
    const int a = std::max(0, static_cast<int>(std::ceil((x0 - from.x) / c - 0.5))), b = std::min(w, static_cast<int>(std::floor((x1 - from.x) / c - 0.5)) + 1);
    if (b > a) span(j, a, b);
  };
  for (int j = j0; j <= j1; ++j) {              // inside
    const double y = from.y + (j + 0.5) * c;
    xs.clear();
    for (std::size_t i = 0; i < v.size(); ++i) {
      const V a = v[i], b = v[next[i]];
      if ((a.y > y) != (b.y > y)) xs.push_back(a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y));
    }
    std::sort(xs.begin(), xs.end());
    for (std::size_t k = 0; k + 1 < xs.size(); k += 2) emit(j, xs[k], xs[k + 1]);
  }
  for (std::size_t i = 0; i < v.size(); ++i) {  // and about the edges: what lies within r of a segment is convex
    const V a = v[i], b = v[next[i]];
    const double len = std::hypot(b.x - a.x, b.y - a.y);
    const int e0 = std::max(j0, static_cast<int>(std::floor((std::min(a.y, b.y) - r - from.y) / c)));
    const int e1 = std::min(j1, static_cast<int>(std::ceil((std::max(a.y, b.y) + r - from.y) / c)));
    for (int j = e0; j <= e1; ++j) {
      const double y = from.y + (j + 0.5) * c;
      double lo = 1e300, hi = -1e300;
      for (V e : {a, b}) {
        const double d2 = r * r - (y - e.y) * (y - e.y);
        if (d2 >= 0) lo = std::min(lo, e.x - std::sqrt(d2)), hi = std::max(hi, e.x + std::sqrt(d2));
      }
      if (len > 1e-12) {                        // the band along the segment
        const double nx = -(b.y - a.y) / len * r, ny = (b.x - a.x) / len * r;
        const V q[4] = {{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
        for (int k = 0; k < 4; ++k) {
          const V s = q[k], t = q[(k + 1) % 4];
          if ((s.y > y) != (t.y > y)) {
            const double x = s.x + (y - s.y) * (t.x - s.x) / (t.y - s.y);
            lo = std::min(lo, x), hi = std::max(hi, x);
          }
        }
      }
      if (hi >= lo) emit(j, lo, hi);
    }
  }
}

struct Picture {                                // a part at one angle
  int w = 0, h = 0;
  std::vector<int> first;                       // runs of row j: first[j] .. first[j + 1]
  std::vector<std::pair<int, int>> run;         // first square, length
  Box box;                                      // of the part, about its reference point
  double angle = 0;
  bool mirrored = false;
};
Picture picture(const Shape& s, double angle, bool mirrored, double c) {
  Geo g;
  put(s, {0, 0, angle, mirrored}, g);
  Picture out;
  out.box = g.box;
  out.angle = angle;
  out.mirrored = mirrored;
  out.w = std::max(1, static_cast<int>(std::ceil(g.box.w() / c)));
  out.h = std::max(1, static_cast<int>(std::ceil(g.box.h() / c)));
  std::vector<std::vector<std::pair<int, int>>> rows(static_cast<std::size_t>(out.h));
  squaresNear(g.v, s.next, {g.box.x0, g.box.y0}, c, c * 0.7072, out.w, out.h, [&](int j, int a, int b) { rows[static_cast<std::size_t>(j)].push_back({a, b}); });
  for (auto& row : rows) {
    out.first.push_back(static_cast<int>(out.run.size()));
    std::sort(row.begin(), row.end());
    for (std::size_t i = 0; i < row.size();) {
      int a = row[i].first, b = row[i].second;
      for (++i; i < row.size() && row[i].first <= b; ++i) b = std::max(b, row[i].second);
      out.run.push_back({a, b - a});
    }
  }
  out.first.push_back(static_cast<int>(out.run.size()));
  return out;
}

struct Grid {
  int w = 0, h = 0, words = 0;
  // level k, row j: bit x says some square in x .. x + 2^k - 1 is taken.
  std::vector<std::uint64_t> bits[kLevels];
  std::size_t taken = 0;
  void reset(int width, int height) {
    w = width, h = height, words = (width + 63) / 64 + 1;
    for (auto& b : bits) b.assign(static_cast<std::size_t>(words) * static_cast<std::size_t>(h), 0);
    taken = 0;
  }
  std::uint64_t* row(int level, int j) { return bits[level].data() + static_cast<std::size_t>(j) * static_cast<std::size_t>(words); }
  const std::uint64_t* row(int level, int j) const { return bits[level].data() + static_cast<std::size_t>(j) * static_cast<std::size_t>(words); }
  void set(int j, int a, int b) {
    std::uint64_t* r = row(0, j);
    for (int x = a; x < b;) {
      const int n = std::min(b - x, 64 - x % 64);
      const std::uint64_t m = (n == 64 ? ~0ULL : ((1ULL << n) - 1)) << (x % 64);
      taken += static_cast<std::size_t>(std::popcount(m & ~r[x / 64]));
      r[x / 64] |= m;
      x += n;
    }
  }
  void settle(int j) {                          // the longer runs of a row that changed
    for (int k = 1; k < kLevels; ++k) {
      const std::uint64_t* from = row(k - 1, j);
      std::uint64_t* to = row(k, j);
      const int shift = 1 << (k - 1), ws = shift / 64, bs = shift % 64;
      for (int i = 0; i < words; ++i) {
        std::uint64_t v = 0;
        if (i + ws < words) v = from[i + ws] >> bs;
        if (bs && i + ws + 1 < words) v |= from[i + ws + 1] << (64 - bs);
        to[i] = from[i] | v;
      }
    }
  }
  // Every place for the picture in row y whose left square is below `limit`: the first free one, or -1.
  int firstFree(const Picture& p, int y, int limit, std::vector<std::uint64_t>& blocked) const {
    const int n = (limit + 63) / 64;
    blocked.assign(static_cast<std::size_t>(n), 0);
    if (limit % 64) blocked[static_cast<std::size_t>(n - 1)] = ~0ULL << (limit % 64);
    for (int step = 0; step <= p.h; ++step) {
      // Far rows first tell most: the middle, then the ends, then the rest.
      const int j = step == 0 ? p.h / 2 : step == 1 ? 0 : step == 2 ? p.h - 1 : step - 2;
      if (j < 0 || j >= p.h) continue;
      for (int r = p.first[static_cast<std::size_t>(j)]; r < p.first[static_cast<std::size_t>(j) + 1]; ++r) {
        const auto [a, len] = p.run[static_cast<std::size_t>(r)];
        const int k = std::min(kLevels - 1, static_cast<int>(std::bit_width(static_cast<unsigned>(len))) - 1);
        const std::uint64_t* src = row(k, y + j);
        for (int at = a;; at += 1 << k) {
          const int off = std::min(at, a + len - (1 << k)), ws = off / 64, bs = off % 64;
          for (int i = 0; i < n; ++i) {
            std::uint64_t v = i + ws < words ? src[i + ws] >> bs : 0;
            if (bs && i + ws + 1 < words) v |= src[i + ws + 1] << (64 - bs);
            blocked[static_cast<std::size_t>(i)] |= v;
          }
          if (off == a + len - (1 << k)) break;
        }
      }
      bool open = false;
      for (std::uint64_t v : blocked) open = open || v != ~0ULL;
      if (!open) return -1;
    }
    for (int i = 0; i < n; ++i)
      if (blocked[static_cast<std::size_t>(i)] != ~0ULL) return i * 64 + std::countr_one(blocked[static_cast<std::size_t>(i)]);
    return -1;
  }
};

// ---- threads that wait between jobs ----------------------------------------------------------
class Pool {
 public:
  explicit Pool(int n) {
    for (int i = 1; i < n; ++i) threads_.emplace_back([this, i] { work(i); });
  }
  ~Pool() {
    {
      std::lock_guard<std::mutex> l(m_);
      quit_ = true;
    }
    go_.notify_all();
    for (auto& t : threads_) t.join();
  }
  int size() const { return static_cast<int>(threads_.size()) + 1; }
  void run(const std::function<void(int)>& job) {
    {
      std::lock_guard<std::mutex> l(m_);
      job_ = &job;
      left_ = static_cast<int>(threads_.size());
      ++round_;
    }
    go_.notify_all();
    job(0);
    std::unique_lock<std::mutex> l(m_);
    done_.wait(l, [this] { return left_ == 0; });
  }

 private:
  void work(int i) {
    std::uint64_t seen = 0;
    for (;;) {
      const std::function<void(int)>* job;
      {
        std::unique_lock<std::mutex> l(m_);
        go_.wait(l, [&] { return quit_ || round_ != seen; });
        if (quit_) return;
        seen = round_;
        job = job_;
      }
      (*job)(i);
      std::lock_guard<std::mutex> l(m_);
      if (--left_ == 0) done_.notify_one();
    }
  }
  std::vector<std::thread> threads_;
  std::mutex m_;
  std::condition_variable go_, done_;
  const std::function<void(int)>* job_ = nullptr;
  std::uint64_t round_ = 0;
  int left_ = 0;
  bool quit_ = false;
};

// ---- one sheet being worked on ---------------------------------------------------------------
struct Item {
  int part = 0, copy = 0;
  Xf t;
  std::shared_ptr<const Geo> g;
};
struct State {
  std::vector<Item> it;
  double width = 0;                             // the room the parts must keep within
  std::vector<double> loss, weight;             // n x n, the diagonal is the sheet's edge
  std::size_t n() const { return it.size(); }
  double totalLoss() const {
    double s = 0;
    for (std::size_t i = 0; i < n(); ++i)
      for (std::size_t j = i; j < n(); ++j) s += loss[i * n() + j];
    return s;
  }
  double weighted() const {
    double s = 0;
    for (std::size_t i = 0; i < n(); ++i)
      for (std::size_t j = i; j < n(); ++j) s += loss[i * n() + j] * weight[i * n() + j];
    return s;
  }
  double lossOf(std::size_t i) const {
    double s = 0;
    for (std::size_t j = 0; j < n(); ++j) s += loss[i * n() + j];
    return s;
  }
};

struct Effort {
  int anywhere = 50, nearby = 25, descents = 3;
};
struct Found {
  Xf t;
  double value = 1e300;
};

// ---- best fit by matching edges ---------------------------------------------------------------
// Strips, plates and other parts that share a curve nest best edge to edge. Every free part's outline
// is laid against the open edges on the sheet, chord to chord, which gives exact angles straight away.
// Each such place is judged on a picture of distances: a part scores for the share of its outline that
// has a neighbour close by, and loses for slots too narrow to use. The best of all parts goes in.
// Afterwards a neighbourhood at a time is taken out and laid again with parts still waiting.
struct Fitted {                                 // a place: turned by (c, s), then moved
  double x = 0, y = 0, c = 1, s = 0;
  float score = -1e9f;
};
struct Chord {                                  // between two points of an outline, a set way apart along it
  float mx, my, dx, dy, bulge;                  // middle, direction, how far the outline stands out from it
  float px, py;                                 // the outline's own point halfway
  float q1 = 0, q3 = 0;                         // like bulge, a quarter and three quarters of the way
};
constexpr int kChords = 3;
struct Outline {                                // a part (one side up) ready for matching
  std::vector<Chord> chord[kChords];            // of the outline
  std::vector<Chord> inner[kChords];            // of the holes: only others go against these
  std::vector<float> sx, sy;                    // points along the outline, in an order that spreads out early
  std::vector<V> feel;                          // points along the outline, corners too, for pushing apart
  std::vector<Circle> poles;
  Box box;
  double size = 0;
};
struct Patch {                                  // distances around one placed part
  int x0 = 0, y0 = 0, w = 0, h = 0;
  std::vector<std::uint8_t> d;
};
struct Field {                                  // distances around a part in its own frame, less than nought inside
  double x0 = 0, y0 = 0, cell = 1;
  int w = 0, h = 0;
  std::vector<std::int16_t> d;                  // 256 to a cell
  bool near(double x, double y, double far) const {
    const int ix = static_cast<int>((x - x0) / cell), iy = static_cast<int>((y - y0) / cell);
    if (x < x0 || y < y0 || ix >= w - 1 || iy >= h - 1) return false;
    return d[static_cast<std::size_t>(iy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(ix)] * cell / 256 < far + cell;
  }
  double at(double x, double y, double& gx, double& gy) const {
    const double px = (x - x0) / cell, py = (y - y0) / cell;
    if (!(px >= 0 && py >= 0 && px < w - 1 && py < h - 1)) return 1e9;
    const int ix = static_cast<int>(px), iy = static_cast<int>(py);
    const double u = px - ix, v = py - iy;
    const std::int16_t* q = d.data() + static_cast<std::size_t>(iy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(ix);
    const double a = q[0], b = q[1], c = q[w], e = q[w + 1];
    gx = (b - a) * (1 - v) + (e - c) * v, gy = (c - a) * (1 - u) + (e - b) * u;
    const double l = std::hypot(gx, gy);
    if (l < 1) gx = 1, gy = 0;
    else gx /= l, gy /= l;
    return ((a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + e * u) * v) * cell / 256;
  }
};
struct Laid {
  int part = 0, copy = 0;
  bool m = false;
  Fitted at;
  std::shared_ptr<const Geo> g;
  std::shared_ptr<const Patch> patch;
};
struct Table {                                  // a sheet with its picture of distances
  std::vector<Laid> it;
  std::vector<std::uint8_t> d;
  double value = 0;
};
struct Spot {                                   // what was opened up on a sheet
  Box box;
  std::vector<std::uint8_t> was;                // the distances before; empty = every edge in the box counts
};
struct Habits {
  double size = 0.25, curl = 0.25, noise = 0;
};

class Stacker {
 public:
  Stacker(const std::vector<Part>& parts, const std::vector<Shape>& shapes, const Options& o, double gap, double margin)
      : parts_(parts), shapes_(shapes), gap_(gap), in_{margin, margin, o.width - margin, o.height - margin}, stop_(o.stop) {
    cell_ = std::max({in_.w() / 1500, in_.h() / 1500, gap_ / 10});
    w_ = static_cast<int>(std::ceil(in_.w() / cell_)) + 1, h_ = static_cast<int>(std::ceil(in_.h() / cell_)) + 1;
    std::vector<double> round, thick;
    for (const Shape& s : shapes_) {
      if (s.v.empty()) continue;
      double l = 0;
      for (std::size_t i = 0; i < s.v.size(); ++i) {
        l += std::hypot(s.v[s.next[i]].x - s.v[i].x, s.v[s.next[i]].y - s.v[i].y);
        if (s.next[i] < static_cast<int>(i)) break;          // the outline only
      }
      round.push_back(l);
      thick.push_back(2 * s.poles[0].r);
      sizeMax_ = std::max(sizeMax_, std::sqrt(s.netArea));
    }
    if (round.empty()) return;
    std::nth_element(round.begin(), round.begin() + static_cast<std::ptrdiff_t>(round.size() / 2), round.end());
    std::nth_element(thick.begin(), thick.begin() + static_cast<std::ptrdiff_t>(thick.size() / 2), thick.end());
    step_ = std::clamp(round[round.size() / 2] / 90, 3 * cell_, 12 * cell_);
    slot_ = std::clamp(thick[thick.size() / 2], 6 * cell_, 20 * cell_);
    outlines_.resize(shapes_.size() * 2);
    fields_.resize(outlines_.size());
    for (std::size_t i = 0; i < outlines_.size(); ++i) once_.emplace_back();
    for (std::size_t p = 0; p < shapes_.size(); ++p)
      if (!shapes_[p].v.empty())
        for (int m = 0; m <= (parts_[p].mayMirror ? 1 : 0); ++m) outlines_[p * 2 + static_cast<std::size_t>(m)] = outline(shapes_[p], m != 0);
    for (int v = 0; v < 256; ++v) worth_[v] = static_cast<float>(worth((v - kZero) * cell_ / 8 - gap_, 1.25 * cell_));
    border_.assign(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), 0);
    for (int y = 0; y < h_; ++y)
      for (int x = 0; x < w_; ++x) {
        const double d = std::min({x * cell_, y * cell_, in_.w() - x * cell_, in_.h() - y * cell_});
        border_[static_cast<std::size_t>(y) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(x)] = code(d + gap_);
      }
  }

  Table empty() const { return {{}, border_, 0}; }
  double value(int part) const {                // what it is worth to have it on a sheet: awkward parts more
    const Shape& s = shapes_[static_cast<std::size_t>(part)];
    return s.netArea + 0.25 * std::max(0.0, s.hull - s.netArea);
  }

  // Lays parts from `pool` on the sheet until nothing more goes, always the best fit. With `near`,
  // only edges there are looked at. What was laid is taken from the pool.
  void lay(Table& t, std::vector<std::pair<int, int>>& pool, const Habits& how, Rng& r, const Spot* near, Clock::time_point until, Pool* all = nullptr) const {
    if (pool.empty()) return;
    // Copies of a part are alike: look at each part once.
    std::vector<Waiting> wait;
    {
      std::vector<int> at(shapes_.size(), -1);
      for (const auto& [part, copy] : pool) {
        int& k = at[static_cast<std::size_t>(part)];
        if (k < 0) {
          k = static_cast<int>(wait.size());
          Waiting w;
          w.part = part;
          const Shape& s = shapes_[static_cast<std::size_t>(part)];
          w.bias = static_cast<float>(how.size * std::sqrt(s.netArea) / sizeMax_ + how.curl * (1 - std::min(1.0, s.netArea / s.hull)) + how.noise * uniform(r, -1, 1));
          wait.push_back(std::move(w));
        }
        wait[static_cast<std::size_t>(k)].copies.push_back(copy);
      }
    }
    std::vector<Chord> open[kChords];
    std::vector<std::uint8_t> scratch;
    double thin = 1e300;
    for (const Waiting& w : wait) thin = std::min(thin, shapes_[static_cast<std::size_t>(w.part)].poles[0].r);
    auto over = [&] { return (stop_ && stop_->load()) || Clock::now() >= until; };
    // Only the best few of all are ever tried, so what is well below them need not be looked at closely.
    float bar = -1e8f;
    std::vector<float> tops;
    constexpr float margin = 0.15f;
    auto raise = [&](const Waiting& w) {
      for (const Seen& s : w.best) {
        tops.push_back(s.f.score + w.bias);
        std::push_heap(tops.begin(), tops.end(), std::greater<>());
        if (tops.size() > 10) std::pop_heap(tops.begin(), tops.end(), std::greater<>()), tops.pop_back();
      }
      if (tops.size() == 10) bar = std::max(bar, tops.front() - margin);
    };
    auto restart = [&] {
      bar = -1e8f, tops.clear();
      if (near) for (const Waiting& w : wait) raise(w);
    };
    auto scan = [&] {
      restart();
      std::atomic<std::size_t> next{0};
      auto job = [&](int) {
        for (std::size_t i; (i = next++) < wait.size() && !over();)
          if (!wait[i].copies.empty()) {
            look(t, wait[i], open, bar);
            if (near) raise(wait[i]);
          }
      };
      if (all) all->run(job);
      else job(0);
    };
    edges(t, nullptr, thin, near, open);
    for (const Laid& l : t.it) edges(t, &l, thin, near, open);
    scan();
    bool again = false;
    while (!over()) {
      struct Pick {
        float key;
        std::size_t w, k;
      };
      std::vector<Pick> picks;
      for (std::size_t w = 0; w < wait.size(); ++w)
        for (std::size_t k = 0; k < wait[w].best.size(); ++k) picks.push_back({wait[w].best[k].f.score + wait[w].bias, w, k});
      if (picks.empty()) {
        if (again || near) break;
        again = true;                           // once more from the start before giving the sheet up
        for (auto& o : open) o.clear();
        edges(t, nullptr, thin, near, open);
        for (const Laid& l : t.it) edges(t, &l, thin, near, open);
        scan();
        continue;
      }
      const std::size_t top = std::min<std::size_t>(picks.size(), near ? 10 : 24);
      std::partial_sort(picks.begin(), picks.begin() + static_cast<std::ptrdiff_t>(top), picks.end(), [](const Pick& a, const Pick& b) { return a.key > b.key; });
      float best = -1e9f;
      std::size_t chosen = 0;
      bool chosenM = false;
      Fitted place;
      for (std::size_t i = 0; i < top; ++i) {
        Waiting& w = wait[picks[i].w];
        Seen& s = w.best[picks[i].k];
        if (picks[i].key + 0.1f < best) break;  // settling gains a little, not that much
        if (!s.exact) {
          if (!settle(t, w.part, s.m, s.f)) {
            s.f.score = -1e9f;
            continue;
          }
          s.exact = true;
        }
        if (s.f.score + w.bias > best) best = s.f.score + w.bias, chosen = picks[i].w, chosenM = s.m, place = s.f;
      }
      for (std::size_t i = 0; i < top; ++i) {
        auto& b = wait[picks[i].w].best;
        std::erase_if(b, [](const Seen& s) { return s.f.score < -1e8f; });
      }
      if (best < -1e8f) continue;
      again = false;
      Waiting& w = wait[chosen];
      Laid l{w.part, w.copies.back(), chosenM, place, geo(w.part, chosenM, place), nullptr};
      w.copies.pop_back();
      if (w.copies.empty()) w.best.clear();
      std::erase(pool, std::pair<int, int>{l.part, l.copy});
      put(t, std::move(l));
      // Places seen before may be taken now, or closer to a neighbour than they were.
      for (Waiting& o : wait) {
        for (Seen& s : o.best) {
          const float now = judge(t, outline(o.part, s.m), s.f);
          if (now != s.f.score) s.f.score = now, s.exact = false;
        }
        std::erase_if(o.best, [](const Seen& s) { return s.f.score < -1e8f; });
      }
      for (auto& o : open) o.clear();
      edges(t, &t.it.back(), thin, near, open);
      scan();
    }
  }

  // Finds a place for one more part where it nearly goes, then pushes everything on the sheet apart until
  // it does: the little room between many parts adds up. The table is only changed when that works.
  bool press(Table& t, int part, int copy, const std::vector<Chord>* open, Rng& r, double most, int tries) const {
    struct Near {
      Fitted f;
      bool m;
      float cost;
    };
    std::vector<Near> best;
    const float need = static_cast<float>(gap_ / cell_ * 8 + kZero), unit = static_cast<float>(cell_ / 8), k = static_cast<float>(1 / cell_);
    const Part& pt = parts_[static_cast<std::size_t>(part)];
    for (int m = 0; m <= (pt.mayMirror ? 1 : 0); ++m) {
      const Outline& o = outline(part, m != 0);
      const std::size_t n = o.sx.size();
      auto cost = [&](const Fitted& f, float limit) {
        const float c = static_cast<float>(f.c) * k, s = static_cast<float>(f.s) * k, x = static_cast<float>(f.x - in_.x0) * k + 0.5f, y = static_cast<float>(f.y - in_.y0) * k + 0.5f;
        for (const Circle& p : o.poles) {       // lying across something cannot be put right
          const float px = x + c * static_cast<float>(p.x) - s * static_cast<float>(p.y), py = y + s * static_cast<float>(p.x) + c * static_cast<float>(p.y);
          if (!(px >= 0 && py >= 0 && px < static_cast<float>(w_) && py < static_cast<float>(h_))) return 1e9f;
          if (static_cast<float>(t.d[static_cast<std::size_t>(py) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(px)]) < need + std::min(static_cast<float>(0.4 * p.r) / unit, 150.f)) return 1e9f;
        }
        float sum = 0;
        for (std::size_t i = 0; i < n;) {
          const std::size_t e = std::min(n, i + 8);
          for (; i < e; ++i) {
            const float px = x + c * o.sx[i] - s * o.sy[i], py = y + s * o.sx[i] + c * o.sy[i];
            const float qx = std::clamp(px, 0.f, static_cast<float>(w_ - 1)), qy = std::clamp(py, 0.f, static_cast<float>(h_ - 1));
            sum += std::max(0.f, need - static_cast<float>(t.d[static_cast<std::size_t>(qy) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(qx)])) * unit + 2 * (std::abs(px - qx) + std::abs(py - qy)) * static_cast<float>(cell_);
          }
          if (sum > limit * static_cast<float>(n) || sum > limit * (static_cast<float>(i) * 1.5f + 24)) return 1e9f;
        }
        return sum / static_cast<float>(n);
      };
      const float high = static_cast<float>(0.5 * slot_), low = static_cast<float>(-0.4 * slot_);
      for (int q = 1; q < kChords; ++q)
        for (std::size_t ia = r() % 4; ia < open[q].size(); ia += 4) {
          const Chord& a = open[q][ia];
          for (std::size_t ib = static_cast<std::size_t>(std::lower_bound(o.chord[q].begin(), o.chord[q].end(), low - a.bulge, [](const Chord& c, float v) { return c.bulge < v; }) - o.chord[q].begin()); ib < o.chord[q].size(); ++ib) {
            const Chord& b = o.chord[q][ib];
            const float over = a.bulge + b.bulge;
            if (over > high) break;
            Fitted f;
            f.c = -(b.dx * a.dx + b.dy * a.dy), f.s = -(b.dx * a.dy - b.dy * a.dx);
            if (!allowed(pt, f)) continue;
            const float out = static_cast<float>(gap_) + std::max(0.f, 0.5f * over);
            f.x = a.mx + a.dy * out - (f.c * b.mx - f.s * b.my), f.y = a.my - a.dx * out - (f.s * b.mx + f.c * b.my);
            const float v = cost(f, best.size() == 4 ? best.back().cost : static_cast<float>(most));
            if (v > 1e8f) continue;
            bool same = false;
            for (std::size_t i = 0; i < best.size() && !same; ++i)
              if (best[i].m == (m != 0) && std::abs(best[i].f.x - f.x) + std::abs(best[i].f.y - f.y) < 3 * step_ && std::abs(best[i].f.c - f.c) + std::abs(best[i].f.s - f.s) < 0.15) {
                same = true;
                if (v < best[i].cost) best[i] = {f, m != 0, v};
              }
            if (!same) {
              if (best.size() == 4) best.pop_back();
              best.push_back({f, m != 0, v});
            }
            std::sort(best.begin(), best.end(), [](const Near& x, const Near& y) { return x.cost < y.cost; });
          }
        }
    }
    for (std::size_t i = 0; i < best.size() && static_cast<int>(i) < tries; ++i) {
      std::vector<Laid> it = t.it;
      it.push_back({part, copy, best[i].m, best[i].f, nullptr, nullptr});
      if (!relax(it)) continue;
      t.it = std::move(it);
      redraw(t);
      return true;
    }
    return false;
  }
  bool allowed(const Part& pt, Fitted& f) const {
    if (pt.angles.empty()) return true;
    const double want = std::atan2(f.s, f.c);
    double off = 1e9, to = 0;
    for (double q : pt.angles) {
      const double d = std::abs(std::remainder(q - want, 2 * kPi));
      if (d < off) off = d, to = q;
    }
    f.c = std::cos(to), f.s = std::sin(to);
    return off <= 0.2;
  }

  // Pushes parts apart until all are clear. Every point of an outline that is too close to another part
  // asks both to give way; each part then makes the move that answers best to all that is asked of it.
  bool relax(std::vector<Laid>& it) const {
    struct Body {
      const Outline* o;
      const Field* f;
      double cx, cy;                            // the middle, in the part's own frame
      double lever;
      double x, y, c, s;                        // x, y: of the middle
      double vx = 0, vy = 0, vt = 0;
      double a[6], b[3];
      bool turns, moved = false, awake = true;
      double slid = 1e300;                      // since its touches were looked up
      Box box;
    };
    struct Touch {                              // points of one part that are close to another, or to the border (j < 0)
      int j;
      std::vector<int> k;
    };
    const std::size_t n = it.size();
    std::vector<Body> body(n);
    for (std::size_t i = 0; i < n; ++i) {
      Body& b = body[i];
      const Laid& l = it[i];
      b.o = &outline(l.part, l.m), b.f = &field(l.part, l.m);
      b.cx = (b.o->box.x0 + b.o->box.x1) / 2, b.cy = (b.o->box.y0 + b.o->box.y1) / 2;
      b.lever = std::max(1e-9, std::hypot(b.o->box.w(), b.o->box.h()) / 3);
      b.c = l.at.c, b.s = l.at.s;
      b.x = l.at.x + b.c * b.cx - b.s * b.cy, b.y = l.at.y + b.s * b.cx + b.c * b.cy;
      b.turns = parts_[static_cast<std::size_t>(l.part)].angles.empty();
    }
    std::vector<std::vector<Touch>> touch(n);
    const double fc = body[0].f->cell, reach = 3 * fc, far = gap_ + reach;
    double extra = 0.08 * fc;
    std::vector<char> anew(n);
    std::vector<V> at;
    auto gather = [&] {                         // for the parts that have moved far enough to matter
      bool any = false;
      for (std::size_t i = 0; i < n; ++i) {
        Body& b = body[i];
        anew[i] = b.slid > 0.45 * reach;
        if (!anew[i]) continue;
        any = true;
        b.slid = 0;
        b.box = {};
        const double hx = b.o->box.w() / 2 + reach, hy = b.o->box.h() / 2 + reach, ax = std::abs(b.c) * hx + std::abs(b.s) * hy, ay = std::abs(b.s) * hx + std::abs(b.c) * hy;
        b.box.add({b.x - ax, b.y - ay}), b.box.add({b.x + ax, b.y + ay});
      }
      if (!any) return;
      for (std::size_t i = 0; i < n; ++i) {
        const Body& a = body[i];
        if (anew[i]) touch[i].clear();
        else std::erase_if(touch[i], [&](const Touch& w) { return w.j >= 0 && anew[static_cast<std::size_t>(w.j)]; });
        at.clear();
        auto points = [&] {
          if (at.empty())
            for (V q : a.o->feel) at.push_back({a.x + a.c * (q.x - a.cx) - a.s * (q.y - a.cy), a.y + a.s * (q.x - a.cx) + a.c * (q.y - a.cy)});
        };
        if (anew[i] && !(a.box.x0 > in_.x0 && a.box.x1 < in_.x1 && a.box.y0 > in_.y0 && a.box.y1 < in_.y1)) {
          points();
          Touch w{-1, {}};
          for (std::size_t k = 0; k < at.size(); ++k)
            if (at[k].x - in_.x0 < reach || in_.x1 - at[k].x < reach || at[k].y - in_.y0 < reach || in_.y1 - at[k].y < reach) w.k.push_back(static_cast<int>(k));
          if (!w.k.empty()) touch[i].push_back(std::move(w));
        }
        for (std::size_t j = 0; j < n; ++j) {
          const Body& b = body[j];
          if (j == i || !(anew[i] || anew[j]) || a.box.x0 - gap_ > b.box.x1 || b.box.x0 > a.box.x1 + gap_ || a.box.y0 - gap_ > b.box.y1 || b.box.y0 > a.box.y1 + gap_) continue;
          points();
          Touch w{static_cast<int>(j), {}};
          const Box& f = b.o->box;
          const double fx0 = f.x0 - far - b.cx, fx1 = f.x1 + far - b.cx, fy0 = f.y0 - far - b.cy, fy1 = f.y1 + far - b.cy;
          for (std::size_t k = 0; k < at.size(); ++k) {
            const double ux = at[k].x - b.x, uy = at[k].y - b.y, lx = b.c * ux + b.s * uy, ly = b.c * uy - b.s * ux;
            if (lx > fx0 && lx < fx1 && ly > fy0 && ly < fy1 && b.f->near(b.cx + lx, b.cy + ly, far)) w.k.push_back(static_cast<int>(k));
          }
          if (!w.k.empty()) touch[i].push_back(std::move(w));
        }
      }
    };
    double last = 1e300;
    bool everything = true;
    int finals = 0;
    for (int round = 0; round < 300; ++round) {
      gather();
      for (Body& b : body) std::fill(b.a, b.a + 6, 0.0), std::fill(b.b, b.b + 3, 0.0);
      double worst = 0, sum = 0;
      const double target = gap_ + extra;
      auto ask = [&](Body& b, double nx, double ny, double rx, double ry, double depth) {
        const double jt = b.turns ? (rx * ny - ry * nx) / b.lever : 0;
        b.a[0] += nx * nx, b.a[1] += nx * ny, b.a[2] += nx * jt, b.a[3] += ny * ny, b.a[4] += ny * jt, b.a[5] += jt * jt;
        b.b[0] += nx * depth, b.b[1] += ny * depth, b.b[2] += jt * depth;
      };
      for (std::size_t i = 0; i < n; ++i) {
        Body& a = body[i];
        for (const Touch& w : touch[i]) {
          if (!everything && !a.awake && (w.j < 0 || !body[static_cast<std::size_t>(w.j)].awake)) continue;
          for (int k : w.k) {
            const V q = a.o->feel[static_cast<std::size_t>(k)];
            const double rx = a.c * (q.x - a.cx) - a.s * (q.y - a.cy), ry = a.s * (q.x - a.cx) + a.c * (q.y - a.cy), px = a.x + rx, py = a.y + ry;
            if (w.j < 0) {
              const double e = extra * 0.5;
              const double d[4] = {in_.x0 + e - px, px - in_.x1 + e, in_.y0 + e - py, py - in_.y1 + e};
              for (int g = 0; g < 4; ++g)
                if (d[g] > 0) ask(a, g == 0 ? 1 : g == 1 ? -1 : 0, g == 2 ? 1 : g == 3 ? -1 : 0, rx, ry, 2 * d[g]), worst = std::max(worst, d[g]), sum += d[g] * d[g];
              continue;
            }
            Body& b = body[static_cast<std::size_t>(w.j)];
            const double ux = px - b.x, uy = py - b.y;
            double gx = 0, gy = 0;
            const double d = b.f->at(b.cx + b.c * ux + b.s * uy, b.cy - b.s * ux + b.c * uy, gx, gy), depth = target - d;
            if (depth <= 0) continue;
            const double nx = b.c * gx - b.s * gy, ny = b.s * gx + b.c * gy;
            worst = std::max(worst, depth), sum += depth * depth;
            ask(a, nx, ny, rx, ry, depth);
            ask(b, -nx, -ny, ux, uy, depth);
          }
        }
      }
      everything = false;
      if (worst < 0.06 * fc + (extra - 0.08 * fc) * 0.3) {               // looks clear: now exactly
        ++finals;
        std::vector<Laid> now = it;
        std::vector<Geo> g(1);
        bool ok = true;
        for (std::size_t i = 0; i < n && ok; ++i) {
          const Body& b = body[i];
          if (!b.moved && now[i].g) continue;
          Laid& l = now[i];
          l.at.c = b.c, l.at.s = b.s, l.at.x = b.x - (b.c * b.cx - b.s * b.cy), l.at.y = b.y - (b.s * b.cx + b.c * b.cy);
          l.g = geo(l.part, l.m, l.at), l.patch = nullptr;
          ok = l.g->box.within(in_);
        }
        for (std::size_t i = 0; i < n && ok; ++i)
          for (std::size_t j = i + 1; j < n && ok; ++j)
            if (body[i].moved || body[j].moved || j + 1 == n) ok = !collide(shapes_[static_cast<std::size_t>(now[i].part)], *now[i].g, shapes_[static_cast<std::size_t>(now[j].part)], *now[j].g, gap_);
        if (ok) {
          it = std::move(now);
          return true;
        }
        if (finals == 5) return false;
        extra += 0.08 * fc;
        everything = true;
        last = 1e300;
        continue;
      }
      if (round % 12 == 11) {
        if (sum > 0.75 * last) return false;
        last = sum;
      }
      for (Body& b : body) {
        b.awake = false;
        const double tr = b.a[0] + b.a[3] + b.a[5];
        double mx = 0, my = 0, mt = 0;
        if (tr > 0) {
          const double l = 0.02 * tr + 0.5, A = b.a[0] + l, B = b.a[1], C = b.a[2], D = b.a[3] + l, E = b.a[4], F = b.a[5] + l;
          const double c0 = D * F - E * E, c1 = C * E - B * F, c2 = B * E - C * D, det = A * c0 + B * c1 + C * c2;
          mx = (c0 * b.b[0] + c1 * b.b[1] + c2 * b.b[2]) / det;
          my = (c1 * b.b[0] + (A * F - C * C) * b.b[1] + (B * C - A * E) * b.b[2]) / det;
          mt = (c2 * b.b[0] + (B * C - A * E) * b.b[1] + (A * D - B * B) * b.b[2]) / det;
        }
        b.vx = 0.7 * b.vx + 0.4 * mx, b.vy = 0.7 * b.vy + 0.4 * my, b.vt = 0.7 * b.vt + 0.4 * mt;
        double go = std::hypot(b.vx, b.vy) + 1.5 * std::abs(b.vt);
        if (go < 1e-4 * fc) continue;
        if (go > 1.5 * fc) b.vx *= 1.5 * fc / go, b.vy *= 1.5 * fc / go, b.vt *= 1.5 * fc / go, go = 1.5 * fc;
        b.moved = b.awake = true;
        b.slid += go;
        b.x += b.vx, b.y += b.vy;
        if (b.turns) {
          const double q = b.vt / b.lever, l = std::sqrt(1 + q * q), c = (b.c - q * b.s) / l, s = (b.s + q * b.c) / l;
          b.c = c, b.s = s;
        }
      }
    }
    return false;
  }
  const Field& field(int part, bool m) const {
    const std::size_t k = static_cast<std::size_t>(part) * 2 + (m ? 1 : 0);
    std::call_once(once_[k], [&] { fields_[k] = makeField(shapes_[static_cast<std::size_t>(part)], m); });
    return *fields_[k];
  }

  void put(Table& t, Laid l) const {
    if (!l.patch) l.patch = patch(l);
    merge(t.d, *l.patch);
    t.value += value(l.part);
    t.it.push_back(std::move(l));
  }
  void redraw(Table& t) const {
    t.d = border_;
    t.value = 0;
    for (Laid& l : t.it) {
      if (!l.patch) l.patch = patch(l);
      merge(t.d, *l.patch);
      t.value += value(l.part);
    }
  }
  std::shared_ptr<const Geo> geo(int part, bool m, const Fitted& f) const {
    auto g = std::make_shared<Geo>();
    ak::nest::put(shapes_[static_cast<std::size_t>(part)], {f.x, f.y, std::atan2(f.s, f.c), m}, *g);
    return g;
  }
  const Box& room() const { return in_; }
  double thickness() const { return slot_; }
  int freeAt(const Table& t, V p) const {       // how far a point of the room is from what is there, roughly
    const int x = std::clamp(static_cast<int>((p.x - in_.x0) / cell_), 0, w_ - 1), y = std::clamp(static_cast<int>((p.y - in_.y0) / cell_), 0, h_ - 1);
    return t.d[static_cast<std::size_t>(y) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(x)];
  }

 private:
  static constexpr int kZero = 64;              // the code of distance nought; eight to a cell
  struct Seen {
    Fitted f;
    bool m = false, exact = false;
  };
  struct Waiting {
    int part = 0;
    std::vector<int> copies;
    std::vector<Seen> best;
    float bias = 0;
  };
  const std::vector<Part>& parts_;
  const std::vector<Shape>& shapes_;
  double gap_;
  Box in_;
  const std::atomic<bool>* stop_;
  double cell_ = 1, step_ = 1, slot_ = 1, sizeMax_ = 1e-9;
  int w_ = 0, h_ = 0;
  std::vector<Outline> outlines_;
  std::vector<std::uint8_t> border_;
  float worth_[256];

  mutable std::deque<std::once_flag> once_;
  mutable std::vector<std::unique_ptr<const Field>> fields_;

  std::unique_ptr<const Field> makeField(const Shape& s, bool mirrored) const {
    auto f = std::make_unique<Field>();
    f->cell = 1.5 * cell_;
    const double far = std::max(gap_ / f->cell + 5, 0.6 * slot_ / f->cell + 1);
    std::vector<V> q;
    Box b;
    for (V v : s.v) q.push_back({mirrored ? -v.x : v.x, v.y}), b.add(q.back());
    f->x0 = b.x0 - far * f->cell, f->y0 = b.y0 - far * f->cell;
    f->w = static_cast<int>(b.w() / f->cell + 2 * far) + 2, f->h = static_cast<int>(b.h() / f->cell + 2 * far) + 2;
    for (V& v : q) v = {(v.x - f->x0) / f->cell, (v.y - f->y0) / f->cell};
    const std::size_t w = static_cast<std::size_t>(f->w);
    const std::vector<float> d2 = distances(q, s.next, f->w, f->h, far);
    f->d.resize(d2.size());
    for (std::size_t i = 0; i < d2.size(); ++i) f->d[i] = static_cast<std::int16_t>(std::min(32000.f, std::sqrt(d2[i]) * 256));
    inside(q, s.next, f->w, f->h, [&](int x, int y) {
      std::int16_t& c = f->d[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)];
      c = static_cast<std::int16_t>(-c);
    });
    return f;
  }
  // Squared distances to the outlines, up to `far`, all in cells.
  static std::vector<float> distances(const std::vector<V>& q, const std::vector<int>& next, int w, int h, double far) {
    std::vector<float> d2(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), static_cast<float>(far * far));
    for (std::size_t i = 0; i < q.size(); ++i) {
      const V a = q[i], c = q[static_cast<std::size_t>(next[i])];
      const int x0 = std::max(0, static_cast<int>(std::min(a.x, c.x) - far)), x1 = std::min(w - 1, static_cast<int>(std::max(a.x, c.x) + far) + 1);
      const int y0 = std::max(0, static_cast<int>(std::min(a.y, c.y) - far)), y1 = std::min(h - 1, static_cast<int>(std::max(a.y, c.y) + far) + 1);
      const float dx = static_cast<float>(c.x - a.x), dy = static_cast<float>(c.y - a.y), il = 1 / std::max(dx * dx + dy * dy, 1e-12f), ax = static_cast<float>(a.x);
      for (int y = y0; y <= y1; ++y) {
        float* row = d2.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        const float ry = static_cast<float>(y - a.y);
        for (int x = x0; x <= x1; ++x) {
          const float rx = static_cast<float>(x) - ax;
          float u = (rx * dx + ry * dy) * il;
          u = u < 0 ? 0 : u > 1 ? 1 : u;
          const float ex = rx - u * dx, ey = ry - u * dy, e = ex * ex + ey * ey;
          row[x] = e < row[x] ? e : row[x];
        }
      }
    }
    return d2;
  }
  template <class F>
  static void inside(const std::vector<V>& q, const std::vector<int>& next, int w, int h, F&& each) {
    std::vector<double> xs;
    for (int y = 0; y < h; ++y) {
      xs.clear();
      for (std::size_t i = 0; i < q.size(); ++i) {
        const V a = q[i], c = q[static_cast<std::size_t>(next[i])];
        if ((a.y > y) != (c.y > y)) xs.push_back(a.x + (y - a.y) * (c.x - a.x) / (c.y - a.y));
      }
      std::sort(xs.begin(), xs.end());
      for (std::size_t k = 0; k + 1 < xs.size(); k += 2)
        for (int x = std::max(0, static_cast<int>(std::ceil(xs[k]))); x < w && x <= xs[k + 1]; ++x) each(x, y);
    }
  }

  std::uint8_t code(double d) const { return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(d / cell_ * 8)) + kZero, 0, 255)); }
  const Outline& outline(int part, bool m) const { return outlines_[static_cast<std::size_t>(part) * 2 + (m ? 1 : 0)]; }
  // e: how much further than the gap a point is from what is there.
  double worth(double e, double slack) const {
    if (e < -slack) return -40;
    if (e < 0) return 1 + 1.5 * e / slack;
    const double u = e / slot_;
    if (u < 0.35) return 1 - u / 0.35;
    if (u < 0.7) return -0.25 * (u - 0.35) / 0.35;
    return u < 1.05 ? -0.25 * (1.05 - u) / 0.35 : 0;
  }

  Outline outline(const Shape& s, bool mirrored) const {
    Outline o;
    const double fx = mirrored ? -1 : 1;
    // Circles in the material, the next one always the furthest from those before: they tell soonest.
    std::vector<Circle> poles(s.poles.begin(), s.poles.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(s.poles.size(), 16)));
    for (Circle& c : poles) c.x *= fx;
    std::vector<double> apart(poles.size(), 1e300);
    while (o.poles.size() < std::min<std::size_t>(poles.size(), 10)) {
      std::size_t k = 0;
      for (std::size_t i = 0; i < poles.size(); ++i)
        if (apart[i] > apart[k]) k = i;
      o.poles.push_back(poles[k]);
      for (std::size_t i = 0; i < poles.size(); ++i) apart[i] = std::min(apart[i], std::hypot(poles[i].x - poles[k].x, poles[i].y - poles[k].y));
    }
    std::size_t first = 0;
    for (std::size_t loop = 0; first < s.v.size(); ++loop) {
      std::size_t last = first;
      while (s.next[last] != static_cast<int>(first)) ++last;
      Poly p;
      for (std::size_t i = first; i <= last; ++i) p.push_back({s.v[i].x * fx, s.v[i].y});
      first = last + 1;
      double turn = 0;
      for (std::size_t i = 0; i < p.size(); ++i) turn += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
      if ((turn > 0) != (loop == 0)) std::reverse(p.begin(), p.end());      // the material on the left
      std::vector<double> along{0};
      for (std::size_t i = 0; i < p.size(); ++i) along.push_back(along.back() + std::hypot(p[(i + 1) % p.size()].x - p[i].x, p[(i + 1) % p.size()].y - p[i].y));
      const double whole = along.back();
      auto points = [&](int n) {
        std::vector<V> q;
        std::size_t e = 0;
        for (int i = 0; i < n; ++i) {
          const double a = whole * i / n;
          while (e + 1 < p.size() && along[e + 1] <= a) ++e;
          const double u = along[e + 1] > along[e] ? (a - along[e]) / (along[e + 1] - along[e]) : 0;
          const V b = p[(e + 1) % p.size()];
          q.push_back({p[e].x + (b.x - p[e].x) * u, p[e].y + (b.y - p[e].y) * u});
        }
        return q;
      };
      const int n = std::max(8, static_cast<int>(std::lround(whole / step_)));
      const std::vector<V> q = points(n);
      static constexpr int reachOf[kChords] = {2, 8, 20};
      for (int k = 0; k < kChords; ++k) {
        const int m = reachOf[k];
        if (m > n / 2) break;
        for (int i = 0; i < n; ++i) {
          const V a = q[static_cast<std::size_t>(i)], b = q[static_cast<std::size_t>((i + m) % n)], c = q[static_cast<std::size_t>((i + m / 2) % n)];
          const double l = std::hypot(b.x - a.x, b.y - a.y);
          if (l < step_ * m * 0.4) continue;
          const double dx = (b.x - a.x) / l, dy = (b.y - a.y) / l;
          const double bulge = (c.x - a.x) * dy - (c.y - a.y) * dx;         // outwards is to the right
          auto out = [&](int e) {
            const V u = q[static_cast<std::size_t>((i + e) % n)];
            return static_cast<float>((u.x - a.x) * dy - (u.y - a.y) * dx);
          };
          (loop == 0 ? o.chord : o.inner)[k].push_back({static_cast<float>((a.x + b.x) / 2), static_cast<float>((a.y + b.y) / 2), static_cast<float>(dx), static_cast<float>(dy),
                                                        static_cast<float>(bulge), static_cast<float>(c.x), static_cast<float>(c.y), out(m / 4), out(m - m / 4)});
        }
      }
      if (loop == 0) {
        o.size = whole;
        for (V v : p) o.box.add(v);
        std::vector<V> pts = points(std::max(16, static_cast<int>(whole / (4 * cell_))));
        o.feel = points(std::max(12, static_cast<int>(whole / (7 * cell_))));
        // Corners are what run into things first.
        for (std::size_t i = 0; i < p.size(); ++i) {
          const V a = p[(i + p.size() - 1) % p.size()], b = p[i], c = p[(i + 1) % p.size()];
          const double u = std::hypot(b.x - a.x, b.y - a.y) * std::hypot(c.x - b.x, c.y - b.y);
          if (u > 0 && ((b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y)) / u < 0.7) pts.push_back(b), o.feel.push_back(b);
        }
        std::size_t stride = std::max<std::size_t>(1, static_cast<std::size_t>(static_cast<double>(pts.size()) * 0.381966));
        while (std::gcd(stride, pts.size()) != 1) ++stride;
        for (auto& set : o.chord) std::sort(set.begin(), set.end(), [](const Chord& a, const Chord& b) { return a.bulge < b.bulge; });
        for (std::size_t i = 0, k = 0; i < pts.size(); ++i, k = (k + stride) % pts.size()) o.sx.push_back(static_cast<float>(pts[k].x)), o.sy.push_back(static_cast<float>(pts[k].y));
      }
    }
    return o;
  }

  // The share of the outline that is close to something; far below nought when it runs into something.
  float judge(const Table& t, const Outline& o, const Fitted& f, float atLeast = -1e8f, bool hurry = false) const {
    const float k = static_cast<float>(1 / cell_), c = static_cast<float>(f.c) * k, s = static_cast<float>(f.s) * k;
    const float x = static_cast<float>(f.x - in_.x0) * k + 0.5f, y = static_cast<float>(f.y - in_.y0) * k + 0.5f;
    const std::uint8_t* d = t.d.data();
    for (const Circle& p : o.poles) {
      const float px = x + c * static_cast<float>(p.x) - s * static_cast<float>(p.y), py = y + s * static_cast<float>(p.x) + c * static_cast<float>(p.y);
      if (!(px >= 0 && py >= 0 && px < static_cast<float>(w_) && py < static_cast<float>(h_))) return -1e9f;
      if (static_cast<float>(d[static_cast<std::size_t>(py) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(px)] - kZero) < std::min(static_cast<float>((p.r + gap_) * 8 / cell_) - 10.f, 180.f)) return -1e9f;
    }
    float sum = 0;
    const std::size_t n = o.sx.size();
    for (std::size_t i = 0; i < n;) {
      const std::size_t e = std::min(n, i + 12);
      for (; i < e; ++i) {
        const float px = x + c * o.sx[i] - s * o.sy[i], py = y + s * o.sx[i] + c * o.sy[i];
        if (!(px >= 0 && py >= 0 && px < static_cast<float>(w_) && py < static_cast<float>(h_))) return -1e9f;
        sum += worth_[d[static_cast<std::size_t>(py) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(px)]];
      }
      // The points are spread out: a poor share so far is a poor share.
      if (hurry && i >= 24 && sum / static_cast<float>(i) + 1.f / std::sqrt(static_cast<float>(i)) < atLeast) return -1e9f;
      if (sum < -20 || sum + static_cast<float>(n - i) < atLeast * static_cast<float>(n)) return -1e9f;
    }
    return sum / static_cast<float>(n);
  }

  // The same between the points of the picture, for the last steps.
  double judgeFinely(const Table& t, const Outline& o, const Fitted& f, double extra, bool& clear) const {
    const double k = 1 / cell_, c = f.c * k, s = f.s * k, x = (f.x - in_.x0) * k, y = (f.y - in_.y0) * k;
    double sum = 0;
    clear = true;
    for (std::size_t i = 0; i < o.sx.size(); ++i) {
      const double px = x + c * o.sx[i] - s * o.sy[i], py = y + s * o.sx[i] + c * o.sy[i];
      if (!(px >= 0 && py >= 0 && px < w_ - 1 && py < h_ - 1)) return clear = false, -1e9;
      const int ix = static_cast<int>(px), iy = static_cast<int>(py);
      const double u = px - ix, v = py - iy;
      const std::uint8_t* d = t.d.data() + static_cast<std::size_t>(iy) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(ix);
      const double e = (((d[0] * (1 - u) + d[1] * u) * (1 - v) + (d[w_] * (1 - u) + d[w_ + 1] * u) * v) - kZero) * cell_ / 8 - gap_ - extra;
      if (e < -0.05 * cell_) clear = false, sum += 1 + 6 * e / cell_ - 0.5;
      else sum += worth(std::max(e, 0.0), cell_);
    }
    return sum / static_cast<double>(o.sx.size());
  }

  // Slides and turns the part to its best, clear of everything exactly. False when it cannot be.
  bool settle(const Table& t, int part, bool m, Fitted& f) const {
    const Outline& o = outline(part, m);
    const Shape& sh = shapes_[static_cast<std::size_t>(part)];
    const bool turn = parts_[static_cast<std::size_t>(part)].angles.empty();
    const double lever = sh.diam / 2;
    Geo g;
    for (double extra : {0.02, 0.25, 0.7}) {
      Fitted b = f;
      bool clear = false;
      double v = judgeFinely(t, o, b, extra * cell_, clear);
      for (double step = 2 * cell_; step > 0.1 * cell_; step *= 0.5)
        for (int guard = 0; guard < 12; ++guard) {
          bool better = false;
          for (int a = 0; a < (turn ? 6 : 4); ++a) {
            Fitted n = b;
            const double by = a & 1 ? -step : step;
            if (a < 2) n.x += b.c * by, n.y += b.s * by;
            else if (a < 4) n.x -= b.s * by, n.y += b.c * by;
            else {
              const double q = by / lever, l = std::sqrt(1 + q * q);
              n.c = (b.c - q * b.s) / l, n.s = (b.s + q * b.c) / l;
            }
            bool ok = false;
            const double w = judgeFinely(t, o, n, extra * cell_, ok);
            if (w > v + 1e-6) v = w, b = n, clear = ok, better = true;
          }
          if (!better) break;
        }
      ak::nest::put(sh, {b.x, b.y, std::atan2(b.s, b.c), m}, g);
      if (!g.box.within(in_)) continue;
      bool hit = false;
      for (const Laid& l : t.it)
        if (collide(sh, g, shapes_[static_cast<std::size_t>(l.part)], *l.g, gap_)) {
          hit = true;
          break;
        }
      if (hit) continue;
      b.score = judge(t, o, b);
      if (b.score < -1e8f) return false;
      f = b;
      return true;
    }
    return false;
  }

  public:
  // Every edge on the sheet with some room beside it.
  void allEdges(const Table& t, double thin, std::vector<Chord>* open) const {
    edges(t, nullptr, thin, nullptr, open);
    for (const Laid& l : t.it) edges(t, &l, thin, nullptr, open);
  }
  double radius(int p) const { return shapes_[static_cast<std::size_t>(p)].poles[0].r; }
 private:
  // The chords of a placed part (or of the sheet's border) that still have room beside them.
  void edges(const Table& t, const Laid* l, double thin, const Spot* near, std::vector<Chord>* open) const {
    const double probe = gap_ + thin, need = std::min((gap_ + 0.85 * thin) / cell_ * 8, 185.0);
    auto add = [&](int k, const Chord& c) {
      const double x = c.px + c.dy * probe, y = c.py - c.dx * probe;
      if (near && !(x >= near->box.x0 && x <= near->box.x1 && y >= near->box.y0 && y <= near->box.y1)) return;
      const int ix = static_cast<int>((x - in_.x0) / cell_ + 0.5), iy = static_cast<int>((y - in_.y0) / cell_ + 0.5);
      if (ix < 0 || iy < 0 || ix >= w_ || iy >= h_) return;
      if (t.d[static_cast<std::size_t>(iy) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(ix)] - kZero < need) return;
      if (near && !near->was.empty() && near->was[static_cast<std::size_t>(iy) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(ix)] - kZero >= need) return;
      open[k].push_back(c);
    };
    if (l) {
      const Outline& o = outline(l->part, l->m);
      const float c = static_cast<float>(l->at.c), s = static_cast<float>(l->at.s), x = static_cast<float>(l->at.x), y = static_cast<float>(l->at.y);
      for (int k = 0; k < kChords; ++k)
        for (const auto* set : {&o.chord[k], &o.inner[k]})
          for (const Chord& a : *set)
            add(k, {x + c * a.mx - s * a.my, y + s * a.mx + c * a.my, c * a.dx - s * a.dy, s * a.dx + c * a.dy, a.bulge, x + c * a.px - s * a.py, y + s * a.px + c * a.py, a.q1, a.q3});
      return;
    }
    // The border: what is outside it is material, `gap` further out.
    const V corner[4] = {{in_.x0, in_.y0}, {in_.x1, in_.y0}, {in_.x1, in_.y1}, {in_.x0, in_.y1}};
    for (int e = 0; e < 4; ++e) {
      const V a = corner[(e + 1) % 4], b = corner[e];                      // room on the right
      const double len = std::hypot(b.x - a.x, b.y - a.y), dx = (b.x - a.x) / len, dy = (b.y - a.y) / len;
      for (double u = step_; u < len; u += step_) {
        const float x = static_cast<float>(a.x + dx * u - dy * gap_), y = static_cast<float>(a.y + dy * u + dx * gap_);
        add(0, {x, y, static_cast<float>(dx), static_cast<float>(dy), 0, x, y});
        add(1, {x, y, static_cast<float>(dx), static_cast<float>(dy), 0, x, y});
        add(2, {x, y, static_cast<float>(dx), static_cast<float>(dy), 0, x, y});
      }
    }
  }

  // Lays the part against every open chord and keeps the best few places.
  void look(const Table& t, Waiting& w, const std::vector<Chord>* open, float bar) const {
    constexpr std::size_t kKeep = 6;
    const Part& part = parts_[static_cast<std::size_t>(w.part)];
    const float most = static_cast<float>(2.5 * cell_), gap = static_cast<float>(gap_);
    const float loose[kChords] = {static_cast<float>(-0.1 * slot_), static_cast<float>(-0.15 * slot_), static_cast<float>(-0.3 * slot_)};
    auto offer = [&](const Fitted& f, bool m) {
      if (w.best.size() == kKeep && f.score <= w.best.back().f.score) return;
      for (std::size_t i = 0; i < w.best.size(); ++i) {                    // the same place again
        const Fitted& o = w.best[i].f;
        if (w.best[i].m == m && std::abs(o.x - f.x) + std::abs(o.y - f.y) < step_ && std::abs(o.c - f.c) + std::abs(o.s - f.s) < 0.05) {
          if (o.score >= f.score) return;
          w.best.erase(w.best.begin() + static_cast<std::ptrdiff_t>(i));
          break;
        }
      }
      if (w.best.size() == kKeep) w.best.pop_back();
      const auto at = std::find_if(w.best.begin(), w.best.end(), [&](const Seen& s) { return s.f.score < f.score; });
      w.best.insert(at, {f, m, false});
    };
    // A slide along the edge is covered by stepping on one side alone.
    static constexpr std::size_t stride[kChords] = {6, 2, 3};
    for (int m = 0; m <= (part.mayMirror ? 1 : 0); ++m) {
      const Outline& o = outline(w.part, m != 0);
      for (int k = 0; k < kChords; ++k)
        for (std::size_t ia = 0; ia < open[k].size(); ia += stride[k])
          for (std::size_t ib = static_cast<std::size_t>(std::lower_bound(o.chord[k].begin(), o.chord[k].end(), loose[k] - open[k][ia].bulge, [](const Chord& c, float v) { return c.bulge < v; }) - o.chord[k].begin()); ib < o.chord[k].size(); ++ib) {
            const Chord &a = open[k][ia], &b = o.chord[k][ib];
            const float over = a.bulge + b.bulge;
            if (over > most) break;
            if (k) {                            // the quarters have to agree too
              const float u = a.q1 + b.q3, v = a.q3 + b.q1, high = std::max(0.f, over) + most, low = 1.5f * loose[k];
              if (u > high || v > high || u < low || v < low) continue;
            }
            const float out = gap + std::max(0.f, over);
            Fitted f;
            // b's direction turned onto the opposite of a's
            f.c = -(b.dx * a.dx + b.dy * a.dy), f.s = -(b.dx * a.dy - b.dy * a.dx);
            const double x = a.mx + a.dy * out, y = a.my - a.dx * out;
            if (!part.angles.empty()) {
              const double want = std::atan2(f.s, f.c);
              double off = 1e9, to = 0;
              for (double q : part.angles) {
                const double d = std::abs(std::remainder(q - want, 2 * kPi));
                if (d < off) off = d, to = q;
              }
              if (off > 0.2) continue;
              f.c = std::cos(to), f.s = std::sin(to);
            }
            f.x = x - (f.c * b.mx - f.s * b.my), f.y = y - (f.s * b.mx + f.c * b.my);
            f.score = judge(t, o, f, std::max(bar - w.bias, w.best.size() == kKeep ? w.best.back().f.score : -1e8f), true);
            if (f.score > -1e8f) offer(f, m != 0);
          }
    }
  }

  std::shared_ptr<const Patch> patch(const Laid& l) const {
    const Shape& sh = shapes_[static_cast<std::size_t>(l.part)];
    const auto& v = l.g->v;
    const double far = (255 - kZero) / 8.0;     // in cells
    auto out = std::make_shared<Patch>();
    const Box& b = l.g->box;
    out->x0 = std::max(0, static_cast<int>(std::floor((b.x0 - in_.x0) / cell_ - far))), out->y0 = std::max(0, static_cast<int>(std::floor((b.y0 - in_.y0) / cell_ - far)));
    out->w = std::min(w_, static_cast<int>(std::ceil((b.x1 - in_.x0) / cell_ + far)) + 1) - out->x0, out->h = std::min(h_, static_cast<int>(std::ceil((b.y1 - in_.y0) / cell_ + far)) + 1) - out->y0;
    const std::size_t w = static_cast<std::size_t>(out->w);
    std::vector<V> q;
    for (V p : v) q.push_back({(p.x - in_.x0) / cell_ - out->x0, (p.y - in_.y0) / cell_ - out->y0});
    const std::vector<float> d2 = distances(q, sh.next, out->w, out->h, far);
    out->d.resize(d2.size());
    for (std::size_t i = 0; i < d2.size(); ++i) out->d[i] = static_cast<std::uint8_t>(std::min(255.f, std::sqrt(d2[i]) * 8 + kZero + 0.5f));
    inside(q, sh.next, out->w, out->h, [&](int x, int y) {                 // there the distance counts the other way
      std::uint8_t& c = out->d[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)];
      c = static_cast<std::uint8_t>(std::max(0, 2 * kZero - c));
    });
    return out;
  }
  void merge(std::vector<std::uint8_t>& d, const Patch& p) const {
    for (int y = 0; y < p.h; ++y) {
      std::uint8_t* to = d.data() + static_cast<std::size_t>(p.y0 + y) * static_cast<std::size_t>(w_) + p.x0;
      const std::uint8_t* from = p.d.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w);
      for (int x = 0; x < p.w; ++x) to[x] = std::min(to[x], from[x]);
    }
  }
};

class Solver {
 public:
  Solver(const std::vector<Part>& parts, const Options& o) : parts_(parts), opt_(o) {
    double tol = o.tolerance >= 0 ? o.tolerance : std::min(0.15, o.gap * 0.1);
    gap_ = std::max(o.gap + 2 * tol, 1e-7);
    margin_ = std::max(o.margin, 0.0) + tol;
    strip_ = o.width <= 0;
    start_ = Clock::now();
    pool_ = std::make_unique<Pool>(std::clamp(o.threads > 0 ? o.threads : static_cast<int>(std::thread::hardware_concurrency()), 1, 16));
    shapes_.resize(parts_.size());
    std::atomic<std::size_t> next{0};
    pool_->run([&](int) {
      for (std::size_t i; (i = next++) < parts_.size();)
        if (parts_[i].outline.size() >= 3) {
          shapes_[i] = makeShape(parts_[i], o.partInPart, tol);
          if (parts_[i].angles.empty()) findAngles(static_cast<int>(i));
        }
    });
    stopAt_ = start_ + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(std::max(o.seconds, 0.0)));
    rng_.seed(o.seed);
  }

  Result run();

 private:
  const std::vector<Part>& parts_;
  const Options& opt_;
  std::vector<Shape> shapes_;
  double gap_ = 0, margin_ = 0;
  bool strip_ = false;
  Clock::time_point start_, stopAt_;
  Rng rng_;
  std::unique_ptr<Pool> pool_;

  bool stopped() const { return opt_.stop && opt_.stop->load(); }
  bool over(Clock::time_point t) const { return stopped() || Clock::now() >= t; }
  void tellProgress() const {
    if (!opt_.progress) return;
    const double all = std::chrono::duration<double>(stopAt_ - start_).count();
    opt_.progress(all > 0 ? std::min(1.0, std::chrono::duration<double>(Clock::now() - start_).count() / all) : 1.0);
  }

  // ---- angles and room
  // Square to the sheet often, since that is where flat edges meet; otherwise any angle.
  double anyAngle(int part, Rng& r) const {
    const auto& a = parts_[part].angles;
    if (!a.empty()) return a[r() % a.size()];
    const auto& sq = shapes_[part].square;
    return (r() & 3) == 0 && !sq.empty() ? sq[r() % sq.size()] : uniform(r, 0, 2 * kPi);
  }
  void findAngles(int part) {
    Shape& sh = shapes_[part];
    const Box in = room(strip_ ? 1e12 : opt_.width);
    double least = 1e300, at = 0;
    for (int d = 0; d < 360; ++d) {
      const double a = d * kPi / 180;
      const Box b = boundsAt(part, a, false);
      if (d < 90 && b.w() * b.h() < least - 1e-9) least = b.w() * b.h(), at = a;
      if (b.w() <= in.w() && b.h() <= in.h()) sh.fits.push_back(a);
    }
    for (int q = 0; q < 4; ++q) {
      sh.square.push_back(q * kPi / 2);
      if (at > 0) sh.square.push_back(at + q * kPi / 2);
    }
  }
  // Width and height of the part's bounds at an angle.
  Box boundsAt(int part, double a, bool m) const {
    Geo g;
    put(shapes_[part], {0, 0, a, m}, g);
    return g.box;
  }
  // A random place for the part with its bounds inside `room`; false when it cannot be.
  bool placeIn(int part, const Box& room, Rng& r, Xf& t) const {
    const auto& fits = shapes_[part].fits;
    for (int k = 0; k < 6; ++k) {
      // A part that only just fits has few angles to choose from: the last tries take one of those.
      t.a = k >= 4 && parts_[part].angles.empty() && !fits.empty() ? fits[r() % fits.size()] : anyAngle(part, r);
      t.m = parts_[part].mayMirror && (r() & 1);
      const Box b = boundsAt(part, t.a, t.m);
      if (b.w() > room.w() || b.h() > room.h()) continue;
      t.x = uniform(r, room.x0 - b.x0, room.x1 - b.x1);
      t.y = uniform(r, room.y0 - b.y0, room.y1 - b.y1);
      return true;
    }
    return false;
  }
  Box room(double width) const { return {margin_, margin_, width - margin_, opt_.height - margin_}; }
  bool fitsAtAll(int part) const {
    const Box in = room(strip_ ? 1e12 : opt_.width);
    if (parts_[part].angles.empty()) return !shapes_[part].fits.empty();
    for (double a : parts_[part].angles) {
      const Box b = boundsAt(part, a, false);
      if (b.w() <= in.w() && b.h() <= in.h()) return true;
    }
    return false;
  }

  double edgeLoss(int part, const Geo& g, const Box& in) const {
    if (g.box.within(in)) return 0;
    const Box& b = g.box;
    const double all = b.w() * b.h();
    const double iw = std::min(b.x1, in.x1) - std::max(b.x0, in.x0), ih = std::min(b.y1, in.y1) - std::max(b.y0, in.y0);
    double out;
    if (iw > 0 && ih > 0) out = (all - iw * ih) + 0.0001 * all;
    else out = all + std::hypot((b.x0 + b.x1 - in.x0 - in.x1) / 2, (b.y0 + b.y1 - in.y0 - in.y1) / 2);
    return 2 * std::sqrt(out) * shapes_[part].penalty * shapes_[part].penalty;
  }

  // ---- the state
  void setItem(State& s, std::size_t i, const Xf& t) const {
    auto g = std::make_shared<Geo>();
    put(shapes_[s.it[i].part], t, *g);
    s.it[i].t = t;
    s.it[i].g = std::move(g);
  }
  void judge(State& s, std::size_t i) const {
    const std::size_t n = s.n();
    const Item& a = s.it[i];
    const Shape& sa = shapes_[a.part];
    s.loss[i * n + i] = edgeLoss(a.part, *a.g, room(s.width));
    for (std::size_t j = 0; j < n; ++j) {
      if (j == i) continue;
      const Item& b = s.it[j];
      const Shape& sb = shapes_[b.part];
      const double l = collide(sa, *a.g, sb, *b.g, gap_) ? overlap(sa, *a.g, sb, *b.g, gap_) : 0;
      s.loss[i * n + j] = s.loss[j * n + i] = l;
    }
  }
  void judgeAll(State& s) const {
    const std::size_t n = s.n();
    s.loss.assign(n * n, 0);
    if (s.weight.size() != n * n) s.weight.assign(n * n, 1);
    for (std::size_t i = 0; i < n; ++i) {
      const Item& a = s.it[i];
      s.loss[i * n + i] = edgeLoss(a.part, *a.g, room(s.width));
      for (std::size_t j = i + 1; j < n; ++j) {
        const Item& b = s.it[j];
        if (collide(shapes_[a.part], *a.g, shapes_[b.part], *b.g, gap_))
          s.loss[i * n + j] = s.loss[j * n + i] = overlap(shapes_[a.part], *a.g, shapes_[b.part], *b.g, gap_);
      }
    }
  }

  // ---- looking for a better place
  // Weighted overlap of item i put at t; gives up once it reaches `bound`.
  double cost(const State& s, std::size_t i, const Xf& t, double bound, Geo& g) const {
    const int part = s.it[i].part;
    const Shape& sa = shapes_[part];
    put(sa, t, g);
    const std::size_t n = s.n();
    double sum = edgeLoss(part, g, room(s.width)) * s.weight[i * n + i];
    for (std::size_t j = 0; j < n && sum < bound; ++j) {
      if (j == i) continue;
      const Item& b = s.it[j];
      if (!collide(sa, g, shapes_[b.part], *b.g, gap_)) continue;
      const double w = s.weight[i * n + j];
      sum += overlap(sa, g, shapes_[b.part], *b.g, gap_, (bound - sum) / w) * w;
    }
    return sum;
  }

  // Coordinate descent over position and, for free angles, the angle (sparrow, algorithm 7).
  template <class Eval>
  Found descend(Found f, const Eval& eval, double step, double limit, double rstep, double rlimit, bool turn, Rng& r) const {
    double sx = step, sy = step, sr = rstep;
    int axis = static_cast<int>(r() % (turn ? 6 : 4));
    for (int guard = 0; guard < 300 && !(sx < limit && sy < limit && (!turn || sr < rlimit)); ++guard) {
      Xf c[2] = {f.t, f.t};
      if (axis == 0) c[0].x += sx, c[1].x -= sx;
      else if (axis == 1) c[0].y += sy, c[1].y -= sy;
      else if (axis == 2) c[0].x += sx, c[0].y += sy, c[1].x -= sx, c[1].y -= sy;
      else if (axis == 3) c[0].x -= sx, c[0].y += sy, c[1].x += sx, c[1].y -= sy;
      else c[0].a += sr, c[1].a -= sr;
      const double v0 = eval(c[0], f.value), v1 = eval(c[1], std::min(v0, f.value));
      const int k = v1 < v0 ? 1 : 0;
      const double v = k ? v1 : v0;
      const bool better = v < f.value;
      if (v <= f.value) f = {c[k], v};
      const double m = better ? 1.1 : 0.5;
      if (axis == 0) sx *= m;
      else if (axis == 1) sy *= m;
      else if (axis < 4) sx *= std::sqrt(m), sy *= std::sqrt(m);
      else sr *= m;
      if (!better) axis = static_cast<int>(r() % (turn ? 6 : 4));
    }
    return f;
  }

  template <class Eval>
  Found search(const State& s, std::size_t i, bool fromWhereItIs, const Eval& eval, const Effort& e, Rng& r) const {
    const Item& me = s.it[i];
    const Shape& sh = shapes_[me.part];
    const bool turn = parts_[me.part].angles.empty();
    const Box in = room(s.width);
    std::vector<Found> best;                    // the few best samples, far enough apart to differ
    const double apart = sh.minDim * 0.05;
    auto worst = [&] { return static_cast<int>(best.size()) < e.descents ? 1e300 : best.back().value; };
    auto report = [&](const Xf& t, double v) {
      if (v >= worst()) return;
      for (auto& b : best)
        if (std::hypot(b.t.x - t.x, b.t.y - t.y) < apart && std::abs(b.t.a - t.a) < 0.05 && b.t.m == t.m) {
          if (v < b.value) b = {t, v};
          return;
        }
      best.insert(std::upper_bound(best.begin(), best.end(), v, [](double x, const Found& f) { return x < f.value; }), {t, v});
      if (static_cast<int>(best.size()) > e.descents) best.pop_back();
    };
    Xf t;
    if (fromWhereItIs) {
      report(me.t, eval(me.t, 1e300));
      const Box& b = me.g->box;
      Box near{std::max(in.x0, b.x0 - b.w() / 2), std::max(in.y0, b.y0 - b.h() / 2), std::min(in.x1, b.x1 + b.w() / 2), std::min(in.y1, b.y1 + b.h() / 2)};
      for (int k = 0; k < e.nearby; ++k)
        if (placeIn(me.part, near, r, t)) report(t, eval(t, worst()));
    }
    for (int k = 0; k < e.anywhere; ++k)
      if (placeIn(me.part, in, r, t)) report(t, eval(t, worst()));
    // Holes in other parts that this one might go in.
    if (opt_.partInPart) {
      std::vector<Box> holes;
      for (std::size_t j = 0; j < s.n(); ++j) {
        if (j == i) continue;
        const Item& o = s.it[j];
        const Part& p = parts_[o.part];
        for (const Poly& h : p.holes) {
          if (area(h) < sh.netArea) continue;
          Box hb;
          const Placement pl = placement(o);
          for (V q : h) hb.add(pl.apply(q));
          holes.push_back(hb);
        }
      }
      for (int k = 0; k < 16 && !holes.empty(); ++k)
        if (placeIn(me.part, holes[r() % holes.size()], r, t)) report(t, eval(t, worst()));
    }
    Found out{me.t, 1e300};
    if (best.empty()) return out;
    for (const Found& start : std::vector<Found>(best)) {
      const Found f = descend(start, eval, sh.minDim * 0.25, sh.minDim * 0.02, 5 * kPi / 180, kPi / 180, turn, r);
      report(f.t, f.value);
    }
    return descend(best.front(), eval, sh.minDim * 0.01, sh.minDim * 0.001, 0.5 * kPi / 180, 0.05 * kPi / 180, turn, r);
  }

  void moveColliding(State& s, Rng& r) const {
    std::vector<std::size_t> todo;
    for (std::size_t i = 0; i < s.n(); ++i)
      if (s.lossOf(i) > 0) todo.push_back(i);
    std::shuffle(todo.begin(), todo.end(), r);
    Geo scratch;
    for (std::size_t i : todo) {
      if (s.lossOf(i) == 0) continue;
      const auto eval = [&](const Xf& t, double bound) { return cost(s, i, t, bound, scratch); };
      const Found f = search(s, i, true, eval, Effort{}, r);
      if (f.value >= 1e300) continue;
      setItem(s, i, f.t);
      judge(s, i);
    }
  }

  // Works the overlaps out of `s`. True when none are left (sparrow, algorithms 8 and 9).
  bool separate(State& s, Clock::time_point until, int strikes, int patience) {
    if (s.totalLoss() == 0) return true;
    State best = s;
    double least = s.totalLoss();
    std::vector<State> work(pool_->size());
    std::vector<Rng> rngs;
    for (int i = 0; i < pool_->size(); ++i) rngs.emplace_back(rng_());
    for (int strike = 0; strike < strikes && !over(until);) {
      const double atStart = s.totalLoss();
      for (int idle = 0; idle < patience && !over(until);) {
        pool_->run([&](int w) {
          work[w] = s;
          moveColliding(work[w], rngs[w]);
        });
        int pick = 0;
        for (int w = 1; w < pool_->size(); ++w)
          if (work[w].weighted() < work[pick].weighted()) pick = w;
        s = work[pick];
        const double loss = s.totalLoss();
        if (loss == 0) return true;
        if (loss < least) {
          if (loss < least * 0.98) idle = 0;
          best = s;
          least = loss;
        } else {
          ++idle;
        }
        // Pairs that keep overlapping weigh more.
        double most = 0;
        for (double l : s.loss) most = std::max(most, l);
        for (std::size_t k = 0; k < s.loss.size(); ++k) {
          const double m = s.loss[k] == 0 ? 0.95 : 1.2 + 0.8 * (s.loss[k] / most);
          s.weight[k] = std::clamp(s.weight[k] * m, 1.0, 1e10);
        }
      }
      strike = atStart * 0.98 <= least ? strike + 1 : 0;
      best.weight = s.weight;                   // go back to the best, remembering what was hard
      s = best;
      tellProgress();
    }
    return s.totalLoss() == 0;
  }

  // ---- places
  Placement placement(const Item& it) const {
    const V mid = shapes_[it.part].mid;
    const double fx = it.t.m ? -1 : 1, c = std::cos(it.t.a), sn = std::sin(it.t.a);
    return {it.part, it.copy, 0, it.t.x - (c * mid.x * fx - sn * mid.y), it.t.y - (sn * mid.x * fx + c * mid.y), it.t.a, it.t.m};
  }

  double reach(const State& s) const {          // how far along the parts go, border included
    double x = 0;
    for (const Item& i : s.it) x = std::max(x, i.g->box.x1);
    return s.it.empty() ? 0 : x + margin_;
  }

  void fill(std::vector<State>& sheets, std::size_t k, double width, Clock::duration total, Clock::time_point until);
  std::vector<State> arrange(const std::vector<std::pair<int, int>>& todo, int how, double cell, std::vector<std::pair<int, int>>& left) const;
  std::vector<State> bestArrangement(const std::vector<std::pair<int, int>>& todo, std::vector<std::pair<int, int>>& left, Clock::time_point until);
  void fillHoles(std::vector<State>& sheets);
  std::vector<State> stacked(const std::vector<std::pair<int, int>>& todo, std::vector<std::pair<int, int>>& left, Clock::time_point until);
  double reachOf(const Table& t) const {
    double x = 0;
    for (const Laid& l : t.it) x = std::max(x, l.g->box.x1);
    return x + margin_;
  }

  // Puts one more item where it touches nothing, as far to the left and then down as it can;
  // only inside `within` when that is given.
  bool insert(State& s, int part, int copy, int samples, const Box* within = nullptr) {
    const std::size_t n = s.n();
    s.it.push_back({part, copy, {}, {}});
    Xf any;
    if (!placeIn(part, within ? *within : room(s.width), rng_, any)) {
      s.it.pop_back();
      return false;
    }
    setItem(s, n, any);
    // Grow the tables.
    std::vector<double> loss((n + 1) * (n + 1), 0), weight((n + 1) * (n + 1), 1);
    for (std::size_t i = 0; i < n; ++i)
      for (std::size_t j = 0; j < n; ++j) loss[i * (n + 1) + j] = s.loss[i * n + j], weight[i * (n + 1) + j] = s.weight[i * n + j];
    s.loss.swap(loss);
    s.weight.swap(weight);

    std::vector<Found> found(pool_->size());
    std::vector<Rng> rngs;
    for (int i = 0; i < pool_->size(); ++i) rngs.emplace_back(rng_());
    const Shape& sa = shapes_[part];
    pool_->run([&](int w) {
      Geo g;
      const auto eval = [&](const Xf& t, double bound) {
        put(sa, t, g);
        if (!g.box.within(room(s.width))) return 1e300;
        const double v = g.box.x1 * 10 + g.box.y0;
        if (v >= bound) return 1e300;
        for (std::size_t j = 0; j < n; ++j)
          if (collide(sa, g, shapes_[s.it[j].part], *s.it[j].g, gap_)) return 1e300;
        return v;
      };
      if (!within) {
        found[w] = search(s, n, false, eval, Effort{samples / pool_->size() + 1, 0, 3}, rngs[w]);
        return;
      }
      Xf t;
      for (int i = 0; i < samples / pool_->size() + 1; ++i)
        if (placeIn(part, *within, rngs[w], t)) {
          const double v = eval(t, found[w].value);
          if (v < found[w].value) found[w] = {t, v};
        }
      if (found[w].value < 1e300)
        found[w] = descend(found[w], eval, sa.minDim * 0.25, sa.minDim * 0.001, 5 * kPi / 180, 0.05 * kPi / 180, parts_[part].angles.empty(), rngs[w]);
    });
    Found best = found[0];
    for (const Found& f : found)
      if (f.value < best.value) best = f;
    if (best.value >= 1e300) {
      remove(s, n);
      return false;
    }
    setItem(s, n, best.t);
    judge(s, n);
    return true;
  }

  void remove(State& s, std::size_t k) const {
    const std::size_t n = s.n();
    std::vector<double> loss((n - 1) * (n - 1), 0), weight((n - 1) * (n - 1), 1);
    for (std::size_t i = 0, a = 0; i < n; ++i) {
      if (i == k) continue;
      for (std::size_t j = 0, b = 0; j < n; ++j) {
        if (j == k) continue;
        loss[a * (n - 1) + b] = s.loss[i * n + j];
        weight[a * (n - 1) + b] = s.weight[i * n + j];
        ++b;
      }
      ++a;
    }
    s.it.erase(s.it.begin() + static_cast<std::ptrdiff_t>(k));
    s.loss.swap(loss);
    s.weight.swap(weight);
  }

  // Takes `by` out of the room at `at`: what lies beyond moves back.
  State squeeze(const State& s, double width, double at) const {
    State out = s;
    const double by = s.width - width;
    out.width = width;
    for (std::size_t i = 0; i < out.n(); ++i) {
      const Box& b = out.it[i].g->box;
      Xf t = out.it[i].t;
      if ((b.x0 + b.x1) / 2 > at) t.x -= by;
      else if (b.x1 > width - margin_) t.x -= b.x1 - (width - margin_);
      else continue;
      setItem(out, i, t);
    }
    judgeAll(out);
    return out;
  }

  // Two large parts change places, to try something else.
  void shake(State& s) {
    if (s.n() < 2) return;
    std::vector<std::size_t> order(s.n());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return shapes_[s.it[a].part].hull > shapes_[s.it[b].part].hull; });
    const std::size_t top = std::max<std::size_t>(2, s.n() / 4);
    const std::size_t a = order[rng_() % top];
    std::size_t b = order[rng_() % s.n()];
    for (int k = 0; k < 16 && (b == a || s.it[b].part == s.it[a].part); ++k) b = order[rng_() % s.n()];
    if (a == b) return;
    Xf ta = s.it[a].t, tb = s.it[b].t;
    std::swap(ta.x, tb.x);
    std::swap(ta.y, tb.y);
    setItem(s, a, ta);
    setItem(s, b, tb);
    judge(s, a);
    judge(s, b);
  }

  // Makes a feasible sheet as short as time allows.
  void shorten(State& s, Clock::time_point until) {
    if (s.n() == 0) return;
    State best = s;
    best.width = reach(best);
    judgeAll(best);
    double lower = 0, total = 0;
    for (const Item& i : s.it) total += shapes_[i.part].netArea;
    lower = total / opt_.height;
    const auto begin = Clock::now();
    const auto explore = begin + (until > begin ? (until - begin) * 8 / 10 : Clock::duration::zero());
    double step = 0.02;
    std::vector<std::pair<State, double>> pool;
    State cur;
    bool fresh = true;
    while (!over(explore)) {
      if (fresh) {
        const double w = best.width * (1 - step);
        if (w < lower) step /= 2;
        cur = squeeze(best, std::max(w, lower), best.width / 2);
        pool.clear();
        fresh = false;
      }
      if (separate(cur, explore, 3, 100)) {
        cur.width = reach(cur);
        if (cur.width < best.width - 1e-9) best = cur;
        step = std::min(step * 1.5, 0.02);
        fresh = true;
      } else {
        const double l = cur.totalLoss();
        auto at = std::find_if(pool.begin(), pool.end(), [&](const auto& p) { return p.second > l; });
        pool.insert(at, {cur, l});
        if (pool.size() >= 4) {                 // too hard at this width: ask for less
          step = std::max(step / 2, 0.001);
          fresh = true;
          continue;
        }
        const double pick = std::abs(std::normal_distribution<double>(0, 0.25)(rng_));
        cur = pool[std::min(pool.size() - 1, static_cast<std::size_t>(pick * pool.size()))].first;
        shake(cur);
      }
    }
    // Then little by little, taking the room out at a different place each time.
    const auto from = Clock::now();
    while (!over(until)) {
      const double part = std::chrono::duration<double>(Clock::now() - from).count() / std::max(1e-9, std::chrono::duration<double>(until - from).count());
      const double ratio = 0.005 + (0.0001 - 0.005) * std::min(part, 1.0);
      State c = squeeze(best, std::max(best.width * (1 - ratio), lower), uniform(rng_, 0, best.width));
      if (separate(c, until, 5, 50)) {
        c.width = reach(c);
        if (c.width < best.width - 1e-9) best = c;
      }
    }
    s = best;
  }
};

// Brings parts from the sheets further on to sheet k. When none will go, the parts there are
// pushed together so that the free room is in one piece, and it tries again.
void Solver::fill(std::vector<State>& sheets, std::size_t k, double width, Clock::duration total, Clock::time_point until) {
  std::vector<char> failed(parts_.size(), 0);
  bool moved = true;                            // since the last time the sheet was pushed together
  while (!over(until) && k + 1 < sheets.size()) {
    double have = 0;
    for (const Item& i : sheets[k].it) have += shapes_[i.part].netArea;
    const double free = (width - 2 * margin_) * (opt_.height - 2 * margin_) - have;
    // The largest part further on that could still go by area.
    std::size_t from = 0, at = 0;
    double best = -1;
    for (std::size_t t = k + 1; t < sheets.size(); ++t)
      for (std::size_t i = 0; i < sheets[t].n(); ++i) {
        const Shape& sh = shapes_[sheets[t].it[i].part];
        if (!failed[sheets[t].it[i].part] && sh.netArea < free * 0.9 && sh.netArea > best) best = sh.netArea, from = t, at = i;
      }
    if (best < 0) {
      const double before = reach(sheets[k]);
      State packed = sheets[k];
      shorten(packed, std::min(until, Clock::now() + (until - Clock::now()) / 3));
      const double after = reach(packed);
      packed.width = width;
      judgeAll(packed);
      sheets[k] = std::move(packed);
      if (!moved && after > before * 0.995) break;
      moved = false;
      std::fill(failed.begin(), failed.end(), 0);
      continue;
    }
    const Item move = sheets[from].it[at];
    State trial = sheets[k];
    bool ok = insert(trial, move.part, move.copy, 1000);
    if (!ok) {
      // Put it at the far end, over whatever is there, and work the overlap out.
      const std::size_t n = trial.n();
      Xf t;
      Box end = room(width);
      end.x0 = std::max(end.x0, end.x1 - 2 * shapes_[move.part].diam);
      if (placeIn(move.part, end, rng_, t) || placeIn(move.part, room(width), rng_, t)) {
        trial.it.push_back({move.part, move.copy, {}, {}});
        setItem(trial, n, t);
        trial.weight.clear();
        judgeAll(trial);
        const auto tryUntil = std::min(until, Clock::now() + std::max<Clock::duration>(total / 20, std::chrono::milliseconds(300)));
        ok = separate(trial, tryUntil, 3, 100);
      }
    }
    if (ok) {
      moved = true;
      sheets[k] = std::move(trial);
      remove(sheets[from], at);
      if (sheets[from].n() == 0) sheets.erase(sheets.begin() + static_cast<std::ptrdiff_t>(from));
    } else {
      failed[move.part] = 1;
    }
    tellProgress();
  }
}

// Holes in large parts are material that is paid for already: parts that fit them move in,
// those from the last sheet first.
void Solver::fillHoles(std::vector<State>& sheets) {
  if (!opt_.partInPart || sheets.empty()) return;
  for (std::size_t k = 0; k < sheets.size() && !over(stopAt_); ++k) {
    for (std::size_t h = 0; h < sheets[k].n(); ++h) {
      const Item host = sheets[k].it[h];
      const Placement pl = placement(host);
      for (const Poly& hole : parts_[host.part].holes) {
        Box hb;
        Poly world;
        for (V q : hole) world.push_back(pl.apply(q)), hb.add(world.back());
        const double holeArea = area(hole);
        std::vector<char> failed(parts_.size(), 0);
        while (!over(stopAt_)) {
          // What is in the hole already takes its share.
          double inside = 0;
          for (const Item& i : sheets[k].it)
            if (i.g->box.within(hb) && contains(world, i.g->v[0])) inside += shapes_[i.part].netArea;
          std::size_t from = 0, at = 0;
          double best = -1;
          for (std::size_t t = sheets.size(); t-- > k && best < 0;)
            for (std::size_t i = 0; i < sheets[t].n(); ++i) {
              const Item& it = sheets[t].it[i];
              const Shape& sh = shapes_[it.part];
              if (failed[it.part] || sh.netArea > (holeArea - inside) * 0.9 || sh.netArea <= best) continue;
              if (t == k && (i == h || (it.g->box.within(hb) && contains(world, it.g->v[0])))) continue;
              best = sh.netArea, from = t, at = i;
            }
          if (best < 0) break;
          const Item move = sheets[from].it[at];
          State trial = sheets[k];
          if (!insert(trial, move.part, move.copy, 600, &hb)) {
            failed[move.part] = 1;
            continue;
          }
          // Only counts when it really is in the hole and not beside it.
          if (!contains(world, trial.it.back().g->v[0])) {
            failed[move.part] = 1;
            continue;
          }
          sheets[k] = std::move(trial);
          if (from == k) remove(sheets[k], at);
          else {
            remove(sheets[from], at);
            if (sheets[from].n() == 0) sheets.erase(sheets.begin() + static_cast<std::ptrdiff_t>(from));
          }
          if (from == k && at < h) --h;          // the host moved up one place
        }
      }
    }
  }
}

// A first layout on the grid: parts in the given order, each on the first sheet with room, at the
// position and angle that reaches least far along the sheet.
std::vector<State> Solver::arrange(const std::vector<std::pair<int, int>>& todo, int how, double cell, std::vector<std::pair<int, int>>& left) const {
  const Box in = room(opt_.width);
  const int gw = static_cast<int>(std::floor(in.w() / cell)) + 1, gh = static_cast<int>(std::floor(in.h() / cell)) + 1;
  struct Sheet {
    Grid grid;
    State state;
    std::vector<char> refused;
  };
  std::vector<std::unique_ptr<Sheet>> sheets;
  std::vector<std::vector<Picture>> pictures(parts_.size());
  std::vector<std::uint64_t> scratch;
  auto picturesOf = [&](int part) -> const std::vector<Picture>& {
    auto& out = pictures[static_cast<std::size_t>(part)];
    if (!out.empty()) return out;
    const Shape& sh = shapes_[part];
    std::vector<double> as = parts_[part].angles;
    if (as.empty()) {
      for (int k = 0; k < 24; ++k) as.push_back(k * kPi / 12);
      for (double a : sh.square) as.push_back(a);
    }
    for (int m = 0; m <= (parts_[part].mayMirror ? 1 : 0); ++m)
      for (double a : as) {
        Picture p = picture(sh, a, m != 0, cell);
        if (p.box.w() <= in.w() && p.box.h() <= in.h()) out.push_back(std::move(p));
      }
    return out;
  };
  auto tryOn = [&](Sheet& s, int part, int copy) {
    const auto& pics = picturesOf(part);
    double best = 1e300;
    const Picture* chosen = nullptr;
    int bx = 0, by = 0;
    for (const Picture& p : pics) {
      const int mx = static_cast<int>(std::floor((in.w() - p.box.w()) / cell)), my = static_cast<int>(std::floor((in.h() - p.box.h()) / cell));
      for (int y = 0; y <= my; ++y) {
        // Only places that would beat the best so far.
        const double up = y * cell + p.box.h() / 2;
        int limit = mx + 1;
        if (chosen) {
          const double spare = how == 1 ? best - up * 0.1 - p.box.w() / 2 : how == 2 ? best - up * 0.02 : best - up * 0.1 - p.box.w();
          limit = std::min(limit, static_cast<int>(std::ceil(spare / cell)));
        }
        if (limit <= 0) continue;
        const int x = s.grid.firstFree(p, y, limit, scratch);
        if (x < 0) continue;
        // how: 0 least far right, 1 the middle furthest left, 2 the left side furthest left.
        const double v = how == 1 ? x * cell + p.box.w() / 2 + up * 0.1 : how == 2 ? x * cell + up * 0.02 : x * cell + p.box.w() + up * 0.1;
        if (v < best) best = v, chosen = &p, bx = x, by = y;
      }
    }
    if (!chosen) return false;
    Xf t{in.x0 + bx * cell - chosen->box.x0, in.y0 + by * cell - chosen->box.y0, chosen->angle, chosen->mirrored};
    // The grid keeps a little more than the gap: slide up to what is really there.
    const Shape& sa = shapes_[part];
    Geo g;
    auto clear = [&](const Xf& at) {
      put(sa, at, g);
      if (!g.box.within(in)) return false;
      for (const Item& o : s.state.it)
        if (collide(sa, g, shapes_[o.part], *o.g, gap_)) return false;
      return true;
    };
    for (double step = cell; step > cell / 8; step /= 2)
      for (bool moved = true; moved;) {
        moved = false;
        for (int axis = 0; axis < 2; ++axis) {
          Xf u = t;
          (axis ? u.y : u.x) -= step;
          if (clear(u)) t = u, moved = true;
        }
      }
    s.state.it.push_back({part, copy, {}, {}});
    setItem(s.state, s.state.n() - 1, t);
    const Geo& placed = *s.state.it.back().g;
    int low = gh, high = -1;
    squaresNear(placed.v, sa.next, {in.x0, in.y0}, cell, gap_ + cell * 0.7072, gw, gh, [&](int j, int a, int b) {
      s.grid.set(j, a, b);
      low = std::min(low, j), high = std::max(high, j);
    });
    for (int j = low; j <= high; ++j) s.grid.settle(j);
    return true;
  };
  for (const auto& [part, copy] : todo) {
    if (stopped()) {
      left.push_back({part, copy});
      continue;
    }
    bool done = false;
    const double squares = shapes_[part].netArea / (cell * cell);
    for (auto& s : sheets) {
      if (s->refused[static_cast<std::size_t>(part)] || static_cast<double>(s->grid.w) * s->grid.h - static_cast<double>(s->grid.taken) < squares) continue;
      done = tryOn(*s, part, copy);
      if (done) break;
      s->refused[static_cast<std::size_t>(part)] = 1;
    }
    if (done) continue;
    auto s = std::make_unique<Sheet>();
    s->grid.reset(gw, gh);
    s->state.width = opt_.width;
    s->refused.assign(parts_.size(), 0);
    if (tryOn(*s, part, copy)) sheets.push_back(std::move(s));
    else left.push_back({part, copy});
  }
  std::vector<State> out;
  for (auto& s : sheets) {
    judgeAll(s->state);
    out.push_back(std::move(s->state));
  }
  return out;
}

// Several first layouts side by side, in different orders and with different habits; the best is kept.
std::vector<State> Solver::bestArrangement(const std::vector<std::pair<int, int>>& todo, std::vector<std::pair<int, int>>& left, Clock::time_point until) {
  const double cell = std::max({opt_.width, opt_.height}) / (todo.size() > 300 ? 750.0 : 1000.0);
  std::vector<State> best;
  double bestScore = 1e300;
  std::mutex m;
  std::atomic<int> nextTry{0};
  const std::uint64_t seed = rng_();
  pool_->run([&](int w) {
    for (;;) {
      const int k = nextTry++;
      // The first ones always run through; further ones only while there is time.
      if (k > 0 && (k >= 64 || over(until))) return;
      auto order = todo;
      const int how = k % 3, by = (k / 3) % 3;
      Rng r(seed + static_cast<std::uint64_t>(k) * 7919);
      std::vector<double> key(parts_.size());
      for (std::size_t p = 0; p < parts_.size(); ++p) {
        const Shape& sh = shapes_[p];
        key[p] = by == 0 ? sh.hull : by == 1 ? sh.diam : sh.netArea;
        if (k >= 9) key[p] *= uniform(r, 0.7, 1.3);
      }
      std::stable_sort(order.begin(), order.end(), [&](const auto& a, const auto& b) { return key[static_cast<std::size_t>(a.first)] > key[static_cast<std::size_t>(b.first)]; });
      std::vector<std::pair<int, int>> out;
      auto sheets = arrange(order, how, cell, out);
      // Fewest parts left out, then fewest sheets, then the shortest last one.
      const double score = out.size() * 1e12 + sheets.size() * 1e7 + (sheets.empty() ? 0 : reach(sheets.back()));
      std::lock_guard<std::mutex> l(m);
      if (score < bestScore) bestScore = score, best = std::move(sheets), left = out;
      if (w == 0) tellProgress();
    }
  });
  return best;
}

// Sheets filled one after another with the best fitting part each time, then improved: a few parts
// that lie together are taken off a sheet and the spot is laid again from them and the parts that
// wait. What is worth more stays. Whenever all that waits fits one sheet that is a whole layout, and
// the sheet with the least on it is broken up to go for one sheet fewer.
std::vector<State> Solver::stacked(const std::vector<std::pair<int, int>>& todo, std::vector<std::pair<int, int>>& left, Clock::time_point until) {
  const Stacker st(parts_, shapes_, opt_, gap_, margin_);
  using Pairs = std::vector<std::pair<int, int>>;
  std::vector<Table> tables;
  Pairs pool = todo;
  const bool slim = todo.size() > 2000;         // pictures of single parts take room: draw them when needed
  const Habits first{0.1, 0.5, 0};
  while (!pool.empty()) {
    Table t = st.empty();
    st.lay(t, pool, first, rng_, nullptr, Clock::time_point::max(), pool_.get());
    if (t.it.empty()) break;
    if (slim)
      for (Laid& l : t.it) l.patch.reset();
    tables.push_back(std::move(t));
    tellProgress();
  }
  left = pool;                                  // only when stopped, or it cannot be placed at all
  pool.clear();
  std::vector<Table> best = tables;
  double sheetValue = 1e-9;                     // for a whole layout, less on the last sheet is better
  for (const auto& [p, c] : todo) sheetValue += st.value(p);
  auto rate = [&](const std::vector<Table>& ts) {
    std::size_t n = 0;
    for (const Table& t : ts) n += t.it.size();
    if (n != todo.size() - left.size()) return 1e300;                       // never one with parts lost
    return static_cast<double>(ts.size()) * 1e7 + (ts.empty() ? 0 : ts.back().value / sheetValue);
  };
  double bestRate = rate(best);

  std::mutex m;
  std::vector<char> busy(tables.size(), 0);
  auto breakUp = [&] {                          // with the lock held: the free sheet with the least on it
    std::size_t k = tables.size();
    for (std::size_t i = 0; i < tables.size(); ++i)
      if (!busy[i] && (k == tables.size() || tables[i].value < tables[k].value)) k = i;
    if (k == tables.size()) return;
    for (const Laid& l : tables[k].it) pool.push_back({l.part, l.copy});
    tables[k] = {};
    busy[k] = 2;
  };
  auto live = [&] { return static_cast<std::size_t>(std::count_if(busy.begin(), busy.end(), [](char c) { return c != 2; })); };
  auto waiting = [&] { double a = 0; for (const auto& [p, c] : pool) a += shapes_[static_cast<std::size_t>(p)].netArea; return a; };
  double all = 0;
  for (const auto& [p, c] : todo) all += shapes_[static_cast<std::size_t>(p)].netArea;
  bool opening = false;                         // one thread is starting another sheet
  bool closing = false;                         // one thread is putting a whole layout together
  double tried = 1e300;
  const double span = std::max(1e-9, std::chrono::duration<double>(until - Clock::now()).count());
  const auto t0 = Clock::now();
  const std::uint64_t seed = rng_();
  // What goes without again and again gets dearer, until it is worth making room for.
  std::vector<double> price(parts_.size()), plain(parts_.size());
  std::size_t turns = 0;
  for (const auto& [p, c] : todo) price[static_cast<std::size_t>(p)] = plain[static_cast<std::size_t>(p)] = st.value(p);
  // Much waiting at first, so that every spot has a wide choice; less and less as time goes.
  auto onOne = [&] { return std::max((all - waiting()) / static_cast<double>(std::max<std::size_t>(live(), 1)), 1e-9); };
  const double most = std::min(1.0, 0.25 * static_cast<double>(tables.size()));
  while (live() > 1 && waiting() < most * onOne()) breakUp();
  // The largest first, as long as each goes.
  auto pressAll = [&](Table& t, Pairs& from, Rng& r) {
    std::stable_sort(from.begin(), from.end(), [&](const auto& a, const auto& b) { return st.value(a.first) > st.value(b.first); });
    while (!from.empty() && !over(until)) {
      std::vector<Chord> open[kChords];
      st.allEdges(t, 0.5 * st.radius(from.back().first), open);
      if (!st.press(t, from[0].first, from[0].second, open, r, 0.3 * st.thickness(), 4)) return;
      from.erase(from.begin());
    }
  };
  if (tables.size() > 1 && !over(until)) pool_->run([&](int w) {
    Rng r(seed + static_cast<std::uint64_t>(w) * 7919);
    double told = 0;
    while (!over(until)) {
      const double done = std::chrono::duration<double>(Clock::now() - t0).count() / span;
      if (w == 0 && done - told > 0.01) {
        tellProgress();
        told = done;
      }
      std::size_t k = 0;
      Table t;
      Pairs some;
      bool close = false, fresh = false, idle = false;
      std::vector<Table> kept;
      std::vector<double> prices;
      {
        std::lock_guard<std::mutex> l(m);
        const double now = waiting();
        // Towards the end what still waits gets its sheet, if that saves one.
        const bool late = done > 0.88 && !pool.empty() && live() + 1 < best.size();
        if (!opening && !closing && now > (late ? 0 : 1.6 + most * std::max(0.0, 1 - done / 0.3)) * onOne()) {
          fresh = opening = true;
          some.swap(pool);                      // nobody else can use them meanwhile
        } else if (!opening && !closing && (now < 0.9 * onOne() && (now < tried * 0.93 || pool.empty()))) {
          close = closing = true;
          tried = now;
          some = pool;
          for (std::size_t i = 0; i < tables.size(); ++i)
            if (busy[i] != 2) kept.push_back(tables[i]);
        } else {
          std::vector<std::size_t> free;
          for (std::size_t i = 0; i < tables.size(); ++i)
            if (!busy[i]) free.push_back(i);
          if (free.empty()) idle = true;        // more threads than sheets
          else {
            k = free[r() % free.size()];
            busy[k] = 1;
            t = tables[k];
            prices = price;
            some = pool;
            std::shuffle(some.begin(), some.end(), r);
            const std::size_t cap = 60;
            if (some.size() > cap) some.resize(cap);
          }
        }
      }
      if (idle) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }
      if (fresh) {
        t = st.empty();
        st.lay(t, some, {uniform(r, 0, 0.3), uniform(r, 0, 0.6), 0.05}, r, nullptr, until);
        std::lock_guard<std::mutex> l(m);
        pool.insert(pool.end(), some.begin(), some.end());
        if (!t.it.empty()) tables.push_back(std::move(t)), busy.push_back(0);
        opening = false;
        continue;
      }
      if (close) {
        bool whole = some.empty();
        if (!whole) {
          Table last = st.empty();
          st.lay(last, some, {uniform(r, 0, 0.5), uniform(r, 0, 0.5), 0.05}, r, nullptr, until);
          pressAll(last, some, r);
          whole = some.empty();
          if (whole) kept.push_back(std::move(last));
        }
        std::lock_guard<std::mutex> l(m);
        closing = false;
        if (whole) {
          const double v = rate(kept);
          if (v < bestRate) bestRate = v, best = kept;
          if (live() >= best.size() - 1 && live() > 2 && done < 0.85) breakUp(), tried = 1e300;
        }
        continue;
      }
      // A spot, and what lies nearest to it.
      const Box& in = st.room();
      V spot{uniform(r, in.x0, in.x1), uniform(r, in.y0, in.y1)};
      for (int i = 1; i < 6; ++i) {                           // rather where there is room
        const V other{uniform(r, in.x0, in.x1), uniform(r, in.y0, in.y1)};
        if (st.freeAt(t, other) > st.freeAt(t, spot)) spot = other;
      }
      std::vector<std::pair<double, std::size_t>> by;
      for (std::size_t i = 0; i < t.it.size(); ++i) {
        double d = 1e300;
        for (const Circle& c : t.it[i].g->poles) d = std::min(d, std::hypot(c.x - spot.x, c.y - spot.y) - c.r);
        by.push_back({d, i});
      }
      std::sort(by.begin(), by.end());
      // Often only a little is taken off, or nothing, and what waits is pressed in among the rest.
      const bool pure = uniform(r, 0, 1) < 0.7;
      const std::size_t take = std::min(by.size(), static_cast<std::size_t>(pure ? r() % 3 : 2 + r() % 9));
      std::vector<char> off(t.it.size(), 0);
      Spot opened;
      if (uniform(r, 0, 1) < 0.85) opened.was = t.d;
      Pairs mine;
      const double before = t.value;
      for (std::size_t i = 0; i < take; ++i) {
        const Laid& l = t.it[by[i].second];
        off[by[i].second] = 1;
        mine.push_back({l.part, l.copy});
        opened.box.add({l.g->box.x0, l.g->box.y0}), opened.box.add({l.g->box.x1, l.g->box.y1});
      }
      std::vector<Laid> stay;
      for (std::size_t i = 0; i < t.it.size(); ++i)
        if (!off[i]) stay.push_back(t.it[i]);
      t.it = std::move(stay);
      st.redraw(t);
      const std::size_t base = t.it.size();
      Pairs from = mine;
      from.insert(from.end(), some.begin(), some.end());
      if (!pure) st.lay(t, from, {uniform(r, 0, 0.4), uniform(r, 0, 0.8), 0.15}, r, &opened, until);
      if (!from.empty()) {
        // The dearest that went without, and some others.
        std::vector<std::pair<double, std::pair<int, int>>> list;
        for (const auto& p : from) list.push_back({prices[static_cast<std::size_t>(p.first)] * uniform(r, 0.5, 1) * (std::find(mine.begin(), mine.end(), p) != mine.end() ? 2 : 1), p});
        std::sort(list.rbegin(), list.rend());
        if (list.size() > 6) list.resize(6);
        std::vector<Chord> open[kChords];
        double thin = 1e300;
        for (const auto& [v, p] : list) thin = std::min(thin, st.radius(p.first));
        st.allEdges(t, 0.5 * thin, open);
        for (const auto& [v, p] : list) {
          if (over(until)) break;
          if (!st.press(t, p.first, p.second, open, r, 0.15 * st.thickness(), 2)) continue;
          for (auto& o : open) o.clear();
          st.allEdges(t, 0.5 * thin, open);
        }
      }
      std::lock_guard<std::mutex> l(m);
      busy[k] = 0;
      double gain = 0;
      for (const auto& p : mine) gain -= price[static_cast<std::size_t>(p.first)];
      for (std::size_t i = base; i < t.it.size(); ++i) gain += price[static_cast<std::size_t>(t.it[i].part)];
      if (!closing && !opening && ++turns % live() == 0)
        for (const auto& [p, c] : pool) {
          double& v = price[static_cast<std::size_t>(p)];
          v = std::min(v * 1.002, 4 * plain[static_cast<std::size_t>(p)]);
        }
      const double heat = 0.001 * (1 - done) * before;
      if (!(gain >= 0 || gain > heat * std::log(uniform(r, 1e-6, 1)))) continue;
      // Another thread may have used a part that waited.
      std::sort(mine.begin(), mine.end());
      Pairs used, back = mine;
      for (std::size_t i = base; i < t.it.size(); ++i) {
        const std::pair<int, int> p{t.it[i].part, t.it[i].copy};
        const auto at = std::find(back.begin(), back.end(), p);
        if (at != back.end()) back.erase(at);
        else used.push_back(p);
      }
      const bool mineStill = std::all_of(used.begin(), used.end(), [&](const auto& p) { return std::find(pool.begin(), pool.end(), p) != pool.end(); });
      if (!mineStill) continue;
      for (const auto& p : used) std::erase(pool, p);
      pool.insert(pool.end(), back.begin(), back.end());
      if (slim)
        for (Laid& l : t.it) l.patch.reset();
      tables[k] = std::move(t);
    }
  });
  // What still waits, on sheets of its own; the whole layout found before may be better.
  if (!pool.empty()) {
    std::vector<Table> kept;
    for (std::size_t i = 0; i < tables.size(); ++i)
      if (busy[i] != 2) kept.push_back(std::move(tables[i]));
    std::vector<std::vector<Table>> ends(static_cast<std::size_t>(pool_->size()));
    std::vector<Pairs> rest(ends.size(), pool);
    pool_->run([&](int w) {
      Rng r(seed ^ static_cast<std::uint64_t>(w + 1));
      while (!rest[static_cast<std::size_t>(w)].empty() && kept.size() + ends[static_cast<std::size_t>(w)].size() < best.size()) {
        Table t = st.empty();
        st.lay(t, rest[static_cast<std::size_t>(w)], {0.1, w * 0.25, w ? 0.05 : 0}, r, nullptr, Clock::time_point::max());
        if (t.it.empty()) break;
        ends[static_cast<std::size_t>(w)].push_back(std::move(t));
      }
    });
    for (std::size_t w = 0; w < ends.size(); ++w) {
      if (!rest[w].empty()) continue;
      std::vector<Table> whole = kept;
      for (Table& t : ends[w]) whole.push_back(std::move(t));
      const double v = rate(whole);
      if (v < bestRate) bestRate = v, best = std::move(whole);
    }
  }
  // The emptiest last: that one is shortened, and the offcut is worth most there.
  std::stable_sort(best.begin(), best.end(), [](const Table& a, const Table& b) { return a.value > b.value; });
  std::vector<State> out;
  for (const Table& t : best) {
    State s;
    s.width = opt_.width;
    for (const Laid& l : t.it) s.it.push_back({l.part, l.copy, {l.at.x, l.at.y, std::atan2(l.at.s, l.at.c), l.m}, l.g});
    judgeAll(s);
    out.push_back(std::move(s));
  }
  return out;
}

Result Solver::run() {
  Result out;
  out.unplaced.assign(parts_.size(), 0);

  // Largest first.
  std::vector<std::pair<int, int>> todo;        // part, copy
  double sumLong = 0;
  for (std::size_t p = 0; p < parts_.size(); ++p) {
    if (parts_[p].outline.size() < 3 || !fitsAtAll(static_cast<int>(p))) {
      out.unplaced[p] = std::max(parts_[p].quantity, 0);
      continue;
    }
    for (int c = 0; c < parts_[p].quantity; ++c) todo.push_back({static_cast<int>(p), c}), sumLong += shapes_[p].diam + gap_;
  }
  std::stable_sort(todo.begin(), todo.end(), [&](const auto& a, const auto& b) { return shapes_[a.first].hull > shapes_[b.first].hull; });

  std::vector<State> sheets;
  const double width = strip_ ? sumLong + 2 * margin_ : opt_.width;
  if (!strip_) {
    std::vector<std::pair<int, int>> left;
    // Large jobs gain most from choosing among many parts; for a few parts both ways are tried.
    if (todo.size() > 40) {
      sheets = stacked(todo, left, start_ + (stopAt_ - start_) * 95 / 100);
    } else {
      sheets = bestArrangement(todo, left, start_ + (stopAt_ - start_) * 25 / 100);
      std::vector<std::pair<int, int>> out2;
      auto other = stacked(todo, out2, start_ + (stopAt_ - start_) * 45 / 100);
      auto rate = [&](const std::vector<State>& s, std::size_t missing) { return static_cast<double>(missing) * 1e12 + static_cast<double>(s.size()) * 1e7 + (s.empty() ? 0 : reach(s.back())); };
      if (rate(other, out2.size()) < rate(sheets, left.size())) sheets = std::move(other), left = std::move(out2);
    }
    for (const auto& [part, copy] : left) ++out.unplaced[static_cast<std::size_t>(part)];
  } else {
    sheets.push_back({});
    sheets.back().width = width;
    for (auto [part, copy] : todo)
      if (!insert(sheets.back(), part, copy, stopped() ? 100 : 1600)) ++out.unplaced[static_cast<std::size_t>(part)];
    if (sheets.back().n() == 0) sheets.clear();
  }
  tellProgress();

  // Fill each sheet but the last with parts from the sheets after it.
  const auto begin = Clock::now();
  const auto total = stopAt_ > begin ? stopAt_ - begin : Clock::duration::zero();
  if (sheets.size() > 1) {
    const auto fillUntil = begin + total * 7 / 10;
    for (std::size_t k = 0; k + 1 < sheets.size() && !over(fillUntil); ++k) {
      const auto until = Clock::now() + (fillUntil - Clock::now()) / static_cast<long>(sheets.size() - 1 - k);
      fill(sheets, k, width, total, until);
    }
  }
  fillHoles(sheets);
  // The last sheet (or the only one, or the strip) as short as it will go, which leaves the largest offcut.
  if (!sheets.empty()) shorten(sheets.back(), stopAt_);

  double partArea = 0, sheetArea = 0;
  for (std::size_t s = 0; s < sheets.size(); ++s) {
    SheetUse u;
    u.parts = static_cast<int>(sheets[s].n());
    for (const Item& i : sheets[s].it) {
      u.partArea += shapes_[i.part].netArea;
      Placement p = placement(i);
      p.sheet = static_cast<int>(s);
      out.placements.push_back(p);
    }
    u.length = reach(sheets[s]);
    u.usage = u.partArea / ((strip_ ? u.length : opt_.width) * opt_.height);
    partArea += u.partArea;
    sheetArea += (s + 1 == sheets.size() ? u.length : opt_.width) * opt_.height;
    out.sheets.push_back(u);
  }
  out.usage = sheetArea > 0 ? partArea / sheetArea : 0;
  std::sort(out.placements.begin(), out.placements.end(), [](const Placement& a, const Placement& b) {
    return a.sheet != b.sheet ? a.sheet < b.sheet : a.part != b.part ? a.part < b.part : a.copy < b.copy;
  });
  if (opt_.progress) opt_.progress(1.0);
  return out;
}

}  // namespace

V Placement::apply(V p) const {
  const double c = std::cos(angle), s = std::sin(angle), px = mirrored ? -p.x : p.x;
  return {x + c * px - s * p.y, y + s * px + c * p.y};
}

V labelPoint(const Part& p, double* radius) {
  std::vector<V> v;
  std::vector<int> next;
  Box box;
  auto add = [&](const Poly& loop) {
    const int first = static_cast<int>(v.size());
    for (V q : loop) v.push_back(q), box.add(q);
    for (int i = first; i < static_cast<int>(v.size()); ++i) next.push_back(i + 1 < static_cast<int>(v.size()) ? i + 1 : first);
  };
  add(p.outline);
  for (const Poly& h : p.holes) add(h);
  if (v.empty()) return {};
  const Circle c = largestCircle(v, next, {}, box, std::max(box.w(), box.h()) * 0.002);
  if (radius) *radius = c.r;
  return {c.x, c.y};
}

double area(const Poly& p) {
  double a = 0;
  for (std::size_t i = 0, n = p.size(); i < n; ++i) a += p[i].x * p[(i + 1) % n].y - p[(i + 1) % n].x * p[i].y;
  return std::abs(a) / 2;
}
double netArea(const Part& p) {
  double a = area(p.outline);
  for (const Poly& h : p.holes) a -= area(h);
  return a;
}
bool contains(const Poly& p, V q) {
  bool in = false;
  for (std::size_t i = 0, n = p.size(); i < n; ++i) {
    const V a = p[i], b = p[(i + 1) % n];
    if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) in = !in;
  }
  return in;
}

Result nest(const std::vector<Part>& parts, const Options& options) {
  if (options.height <= 0) {
    Result r;
    for (const Part& p : parts) r.unplaced.push_back(p.quantity);
    return r;
  }
  return Solver(parts, options).run();
}

std::vector<Clash> check(const std::vector<Part>& parts, const std::vector<Placement>& placements, const Options& o) {
  struct Placed {
    std::vector<V> v;
    std::vector<int> next;
    Box box;
    int sheet = 0;
  };
  std::vector<Placed> all;
  for (const Placement& pl : placements) {
    Placed q;
    q.sheet = pl.sheet;
    const Part& p = parts.at(static_cast<std::size_t>(pl.part));
    auto add = [&](const Poly& loop) {
      const int first = static_cast<int>(q.v.size());
      for (V v : loop) q.v.push_back(pl.apply(v)), q.box.add(q.v.back());
      for (int i = first; i < static_cast<int>(q.v.size()); ++i) q.next.push_back(i + 1 < static_cast<int>(q.v.size()) ? i + 1 : first);
    };
    add(p.outline);
    for (const Poly& h : p.holes) add(h);
    all.push_back(std::move(q));
  }
  const double slack = 1e-6 * std::max(1.0, o.height);
  std::vector<Clash> out;
  for (std::size_t i = 0; i < all.size(); ++i) {
    const Placed& a = all[i];
    const double edge = std::min({a.box.x0, a.box.y0, o.height - a.box.y1, o.width > 0 ? o.width - a.box.x1 : 1e300});
    if (edge < o.margin - slack) out.push_back({static_cast<int>(i), -1, std::max(edge, 0.0)});
    for (std::size_t j = i + 1; j < all.size(); ++j) {
      const Placed& b = all[j];
      if (a.sheet != b.sheet || !a.box.meets(b.box, o.gap)) continue;
      double d2 = 1e300;
      for (std::size_t p = 0; p < a.v.size() && d2 > 0; ++p)
        for (std::size_t q = 0; q < b.v.size() && d2 > 0; ++q) d2 = std::min(d2, segSeg2(a.v[p], a.v[a.next[p]], b.v[q], b.v[b.next[q]]));
      if (inMaterial(b.v, b.next, a.v[0]) || inMaterial(a.v, a.next, b.v[0])) d2 = 0;
      const double d = std::sqrt(d2);
      if (d < o.gap - slack || (d2 == 0)) out.push_back({static_cast<int>(i), static_cast<int>(j), d});
    }
  }
  return out;
}

}  // namespace ak::nest
