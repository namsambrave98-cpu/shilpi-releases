// Nesting for two kinds of job the general search is weak at: ribbons (long curved strips) and surface
// development sheets (large plates with curved edges). See docs/NESTING.md for the method.
//
// Two things carry it. A part's best place on a sheet is found by trying every place at many angles on a
// coarse picture of how far each point is from the nearest part, which takes about a millisecond. And a part
// that nearly fits is pressed in: every part on the sheet moves and turns a little until all are clear, a
// least-squares problem solved by conjugate gradients, which takes a few milliseconds. The rest is a search
// that takes a few parts off, puts others on, and keeps what fills the sheets better.
//
// Built with -fno-math-errno, like nesting.cpp. No library, no processor or system header.
#include "nest_threads.hpp"
#include "nesting_curves.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <numeric>
#include <random>
#include <thread>

namespace ak::nest {
namespace {

using Clock = std::chrono::steady_clock;
using Rng = std::mt19937_64;
constexpr double kPi = 3.14159265358979323846;

double uniform(Rng& r, double a, double b) { return a + (b - a) * (static_cast<double>(r() >> 11) * 0x1p-53); }

// Lengths below are for sheets of the usual size, in millimetres; other sheets are scaled to it.
constexpr double kUsualHeight = 1500;
constexpr float kCell = 3;          // of a part's own picture of distances
constexpr float kAround = 42;       // how far around the part, and inside it, that reaches
constexpr float kStep = 1.0f / 256; // its unit
constexpr double kThin = 0.01;      // outlines are thinned by at most this
constexpr float kGrid = 8;          // of the sheet's picture; it holds (distance + 24) * 2 in a byte
constexpr float kFar = 70;          // a neighbour farther than this is no neighbour

struct P2 {
  float x, y;
};

struct Pose {                       // of a part's middle
  double x = 0, y = 0, a = 0;
  float c = 1, s = 0;
  void turn(double to) { a = to, c = static_cast<float>(std::cos(to)), s = static_cast<float>(std::sin(to)); }
};

struct Chunk {                      // a run of points, and the circle around it
  float x, y, r;
  int from, to;
};

// ---- a part made ready ------------------------------------------------------------------------
struct Shape {
  std::vector<V> v;                 // the outline about its middle, counterclockwise
  V mid;                            // the middle, in the part's own coordinates
  double area = 0, hullArea = 0, perimeter = 0, diam = 0;
  double turnRadius = 1;            // turning by a / turnRadius moves the outline by about a
  std::vector<P2> pt;               // points along the outline, for finding overlaps
  std::vector<Chunk> ch, seg;       // of pt; of the segments of v
  std::vector<Chunk> group;         // a few of ch each
  std::vector<P2> hull;
  std::vector<float> square;        // angles worth trying besides an even spread
  int w = 0, h = 0;                 // the picture of distances, less than 0 inside
  float x0 = 0, y0 = 0;
  std::vector<std::int16_t> d;
  struct Disc {                     // inside the material; together they stand for the part when a place is looked for
    float x, y, r;
    int kind;                       // picks the table that says what a distance there costs
    bool middle;                    // feels overlaps only, not neighbours
  };
  std::vector<Disc> disc;
  bool plate = false;               // wide, not a strip
  bool giant = false;               // takes more than half the length of a sheet
  double least = 1e300;             // the least length of sheet it takes

  float at(float x, float y, float& gx, float& gy) const {
    float u = (x - x0) * (1 / kCell), t = (y - y0) * (1 / kCell);
    if (!(u >= 0 && t >= 0 && u < static_cast<float>(w - 1) && t < static_cast<float>(h - 1))) {
      gx = gy = 0;
      return 100;
    }
    const int i = static_cast<int>(u), j = static_cast<int>(t);
    u -= static_cast<float>(i), t -= static_cast<float>(j);
    const std::int16_t* p = &d[static_cast<std::size_t>(j) * w + i];
    const float a = p[0], b = p[1], e = p[w], f = p[w + 1], l = a + (b - a) * u, m = e + (f - e) * u;
    gx = ((b - a) * (1 - t) + (f - e) * t) * (kStep / kCell);
    gy = (m - l) * (kStep / kCell);
    return (l + (m - l) * t) * kStep;
  }
  float at(float x, float y) const {            // the same without the slopes
    const float u = (x - x0) * (1 / kCell), t = (y - y0) * (1 / kCell);
    if (!(u >= 0 && t >= 0 && u < static_cast<float>(w - 1) && t < static_cast<float>(h - 1))) return 100;
    const int i = static_cast<int>(u), j = static_cast<int>(t);
    const float fu = u - static_cast<float>(i), ft = t - static_cast<float>(j);
    const std::int16_t* p = &d[static_cast<std::size_t>(j) * w + i];
    const float a = p[0], b = p[1], e = p[w], f = p[w + 1], l = a + (b - a) * fu, m = e + (f - e) * fu;
    return (l + (m - l) * ft) * kStep;
  }
  float atLeast(float x, float y) const {       // the distance is not less than this
    const float u = (x - x0) * (1 / kCell), t = (y - y0) * (1 / kCell);
    if (u >= 0 && t >= 0 && u < static_cast<float>(w - 1) && t < static_cast<float>(h - 1))
      return d[static_cast<std::size_t>(static_cast<int>(t + 0.5f)) * w + static_cast<int>(u + 0.5f)] * kStep - 0.72f * kCell;
    const float dx = std::max({x0 - x, x - (x0 + (w - 1) * kCell), 0.f}), dy = std::max({y0 - y, y - (y0 + (h - 1) * kCell), 0.f});
    return std::sqrt(dx * dx + dy * dy) + kAround - 6;
  }
};

double cross(V a, V b, V c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

double toSegment(V p, V a, V b) {
  const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
  const double t = l > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l, 0.0, 1.0) : 0;
  return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

// Douglas-Peucker on a closed outline, without recursion.
std::vector<V> thinned(const std::vector<V>& v, double tol) {
  const std::size_t n = v.size();
  if (n < 4) return v;
  std::vector<char> keep(n, 0);
  std::size_t far = 0;
  for (std::size_t i = 1; i < n; ++i)
    if (std::hypot(v[i].x - v[0].x, v[i].y - v[0].y) > std::hypot(v[far].x - v[0].x, v[far].y - v[0].y)) far = i;
  keep[0] = keep[far] = 1;
  std::vector<std::pair<std::size_t, std::size_t>> todo{{0, far}, {far, n}};
  while (!todo.empty()) {
    const auto [a, b] = todo.back();
    todo.pop_back();
    double most = tol;
    std::size_t at = 0;
    for (std::size_t i = a + 1; i < b; ++i)
      if (const double q = toSegment(v[i], v[a], v[b % n]); q > most) most = q, at = i;
    if (at) keep[at] = 1, todo.push_back({a, at}), todo.push_back({at, b});
  }
  std::vector<V> out;
  for (std::size_t i = 0; i < n; ++i)
    if (keep[i]) out.push_back(v[i]);
  return out.size() >= 3 ? out : v;
}

// Runs of at most `most` points and about `length` of outline. With `segments`, the end of the last one counts too.
template <class P>
std::vector<Chunk> chunksOf(const std::vector<P>& p, int most, double length, bool segments) {
  std::vector<Chunk> out;
  const int n = static_cast<int>(p.size());
  for (int i = 0; i < n;) {
    int j = i;
    for (double l = 0; j < n && j - i < most && l < length; ++j) l += std::hypot(p[(j + 1) % n].x - p[j].x, p[(j + 1) % n].y - p[j].y);
    const int end = j + (segments ? 1 : 0);
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (int q = i; q < end; ++q) {
      const double x = p[q % n].x, y = p[q % n].y;
      x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    }
    Chunk c{static_cast<float>((x0 + x1) / 2), static_cast<float>((y0 + y1) / 2), 0, i, j};
    for (int q = i; q < end; ++q) c.r = std::max(c.r, static_cast<float>(std::hypot(p[q % n].x - c.x, p[q % n].y - c.y)) + 1e-3f);
    out.push_back(c);
    i = j;
  }
  return out;
}

void measure(Shape& s) {                        // the picture of distances
  const std::vector<V>& v = s.v;
  const std::size_t n = v.size();
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  for (V p : v) x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
  s.x0 = static_cast<float>(x0) - kAround, s.y0 = static_cast<float>(y0) - kAround;
  s.w = static_cast<int>(std::ceil((x1 - x0 + 2 * kAround) / kCell)) + 2;
  s.h = static_cast<int>(std::ceil((y1 - y0 + 2 * kAround) / kCell)) + 2;
  std::vector<float> d2(static_cast<std::size_t>(s.w) * s.h, kAround * kAround);
  auto cells = [](double lo, double hi, double from, int most) {
    return std::pair{std::max(0, static_cast<int>((lo - kAround - from) / kCell)), std::min(most - 1, static_cast<int>((hi + kAround - from) / kCell) + 1)};
  };
  for (std::size_t i = 0; i < n; ++i) {
    const V a = v[i], b = v[(i + 1) % n];
    const auto [i0, i1] = cells(std::min(a.x, b.x), std::max(a.x, b.x), s.x0, s.w);
    const auto [j0, j1] = cells(std::min(a.y, b.y), std::max(a.y, b.y), s.y0, s.h);
    const float ax = static_cast<float>(a.x), ay = static_cast<float>(a.y), dx = static_cast<float>(b.x - a.x), dy = static_cast<float>(b.y - a.y);
    const float len = dx * dx + dy * dy, il = len > 0 ? 1 / len : 0;
    for (int j = j0; j <= j1; ++j) {
      const float y = s.y0 + j * kCell - ay;
      float* row = &d2[static_cast<std::size_t>(j) * s.w];
      for (int k = i0; k <= i1; ++k) {
        const float x = s.x0 + k * kCell - ax;
        float u = (x * dx + y * dy) * il;
        u = u < 0 ? 0 : u > 1 ? 1 : u;
        const float ex = x - u * dx, ey = y - u * dy, e = ex * ex + ey * ey;
        row[k] = e < row[k] ? e : row[k];
      }
    }
  }
  s.d.resize(d2.size());
  std::vector<double> xs;
  for (int j = 0; j < s.h; ++j) {
    const double y = s.y0 + j * kCell;
    xs.clear();
    for (std::size_t i = 0; i < n; ++i) {
      const V a = v[i], b = v[(i + 1) % n];
      if ((a.y > y) != (b.y > y)) xs.push_back(a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x));
    }
    std::sort(xs.begin(), xs.end());
    std::size_t k = 0;
    for (int i = 0; i < s.w; ++i) {
      while (k < xs.size() && xs[k] < s.x0 + i * kCell) ++k;
      const std::size_t at = static_cast<std::size_t>(j) * s.w + i;
      const float e = std::sqrt(d2[at]);
      s.d[at] = static_cast<std::int16_t>(std::lround((k & 1 ? -e : e) / kStep));
    }
  }
}

void cover(Shape& s) {                          // the discs
  struct Cell {
    float r, x, y;
  };
  std::vector<Cell> in;
  for (int j = 0; j < s.h; ++j)
    for (int i = 0; i < s.w; ++i)
      if (const float e = -s.d[static_cast<std::size_t>(j) * s.w + i] * kStep; e > 5) in.push_back({e, s.x0 + i * kCell, s.y0 + j * kCell});
  float deepest = 0;
  for (const Cell& c : in) deepest = std::max(deepest, c.r);
  s.plate = deepest > 38;
  std::vector<Cell> got;
  auto apart = [](const Cell& a, const Cell& b) { return std::hypot(a.x - b.x, a.y - b.y); };
  auto widest = [](const Cell& a, const Cell& b) { return a.r > b.r; };
  std::size_t middles = 0;
  if (!s.plate) {                               // a strip: along its middle line
    std::stable_sort(in.begin(), in.end(), widest);
    for (const Cell& c : in) {
      if (got.size() >= 120) break;
      if (std::all_of(got.begin(), got.end(), [&](const Cell& g) { return apart(g, c) >= 1.045f * std::clamp(g.r, 10.f, 28.f); })) got.push_back(c);
    }
  } else {                                      // a plate: small ones along the edge, wide ones in the middle
    const float rim = 22, spread = static_cast<float>(std::max(36.0, s.perimeter / std::clamp(s.perimeter / 50, 1.0, 70.0)));
    std::vector<Cell> edge, thin, middle;
    for (const Cell& c : in) {
      if (c.r >= 40) middle.push_back(c);
      if (std::abs(c.r - rim) < 1.6f) edge.push_back(c);
      else if (c.r < rim) thin.push_back(c);
    }
    for (const Cell& c : middle) {
      if (got.size() > 110) break;
      if (std::all_of(got.begin(), got.end(), [&](const Cell& g) { return apart(g, c) >= 95; })) got.push_back({38, c.x, c.y});
    }
    middles = got.size();
    const auto first = static_cast<std::ptrdiff_t>(middles);
    std::stable_sort(edge.begin(), edge.end(), [](const Cell& a, const Cell& b) { return std::hypot(a.x, a.y) > std::hypot(b.x, b.y); });      // corners first
    for (const Cell& c : edge)
      if (std::all_of(got.begin() + first, got.end(), [&](const Cell& g) { return apart(g, c) >= spread; })) got.push_back(c);
    std::stable_sort(thin.begin(), thin.end(), widest);
    for (const Cell& c : thin)
      if (std::all_of(got.begin() + first, got.end(), [&](const Cell& g) { return apart(g, c) >= g.r + 6; })) got.push_back(c);
  }
  if (got.empty()) got.push_back({4, 0, 0});
  // In an order in which the first ones are spread over all of it.
  std::vector<float> far(got.size(), 1e9f);
  for (std::size_t at = 0, n = 0; n < got.size(); ++n) {
    const Cell c = got[at];
    const bool middle = at < middles;
    const int third = std::clamp(static_cast<int>(c.r / 3), 0, 31);
    s.disc.push_back({c.x, c.y, c.r, middle ? 32 + third : (s.plate ? 64 : 0) + third, middle});
    far[at] = -1;
    float most = -1;
    for (std::size_t j = 0; j < got.size(); ++j) {
      if (far[j] < 0) continue;
      far[j] = std::min(far[j], apart(got[j], c));
      if (far[j] > most) most = far[j], at = j;
    }
  }
}

Shape shapeOf(const Part& part, double scale) {
  Shape s;
  double twice = 0, cx = 0, cy = 0;
  const std::size_t n = part.outline.size();
  const V o = part.outline[0];                  // about a corner, so that far away parts lose nothing
  for (std::size_t i = 0; i < n; ++i) {
    const V a{part.outline[i].x - o.x, part.outline[i].y - o.y}, b{part.outline[(i + 1) % n].x - o.x, part.outline[(i + 1) % n].y - o.y};
    const double k = a.x * b.y - b.x * a.y;
    twice += k, cx += (a.x + b.x) * k, cy += (a.y + b.y) * k;
  }
  s.mid = {o.x + cx / (3 * twice), o.y + cy / (3 * twice)};
  for (V p : part.outline) s.v.push_back({(p.x - s.mid.x) * scale, (p.y - s.mid.y) * scale});
  if (twice < 0) std::reverse(s.v.begin(), s.v.end());
  s.v = thinned(s.v, kThin);
  s.area = std::abs(twice) / 2 * scale * scale;
  double inertia = 0;
  for (std::size_t i = 0; i < s.v.size(); ++i) {
    const V p = s.v[i], q = s.v[(i + 1) % s.v.size()];
    const double l = std::hypot(q.x - p.x, q.y - p.y);
    s.perimeter += l, inertia += l * (p.x * p.x + p.y * p.y);
  }
  s.turnRadius = std::sqrt(inertia / s.perimeter);
  {
    std::vector<V> p = s.v, k(2 * p.size() + 2);
    std::sort(p.begin(), p.end(), [](V a, V b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::size_t m = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
      while (m >= 2 && cross(k[m - 2], k[m - 1], p[i]) <= 0) --m;
      k[m++] = p[i];
    }
    for (std::size_t i = p.size() - 1, low = m + 1; i-- > 0;) {
      while (m >= low && cross(k[m - 2], k[m - 1], p[i]) <= 0) --m;
      k[m++] = p[i];
    }
    k.resize(std::max<std::size_t>(1, m - 1));
    std::vector<std::pair<double, double>> sides;       // length, direction
    for (std::size_t i = 0; i < k.size(); ++i) {
      const V a = k[i], b = k[(i + 1) % k.size()];
      s.hullArea += (a.x * b.y - b.x * a.y) / 2;
      s.hull.push_back({static_cast<float>(a.x), static_cast<float>(a.y)});
      sides.push_back({std::hypot(b.x - a.x, b.y - a.y), std::atan2(b.y - a.y, b.x - a.x)});
      for (V q : k) s.diam = std::max(s.diam, std::hypot(a.x - q.x, a.y - q.y));
    }
    std::sort(sides.rbegin(), sides.rend());
    for (std::size_t i = 0; i < sides.size() && i < 3 && sides[i].first > 0.2 * s.diam; ++i)
      for (int q = 0; q < 4; ++q) s.square.push_back(static_cast<float>(q * kPi / 2 - sides[i].second));
  }
  const std::vector<V> rough = thinned(s.v, 0.2);
  for (std::size_t i = 0; i < rough.size(); ++i) {
    const V a = rough[i], b = rough[(i + 1) % rough.size()];
    const int m = std::max(1, static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / 18)));
    for (int q = 0; q < m; ++q) s.pt.push_back({static_cast<float>(a.x + (b.x - a.x) * q / m), static_cast<float>(a.y + (b.y - a.y) * q / m)});
  }
  s.ch = chunksOf(s.pt, 8, 70, false);
  s.seg = chunksOf(s.v, 12, 40, true);
  for (int i = 0, all = static_cast<int>(s.ch.size()); i < all; i += 4) {
    Chunk g{0, 0, 0, i, std::min(all, i + 4)};
    for (int q = g.from; q < g.to; ++q) g.x += s.ch[static_cast<std::size_t>(q)].x / static_cast<float>(g.to - g.from), g.y += s.ch[static_cast<std::size_t>(q)].y / static_cast<float>(g.to - g.from);
    for (int q = g.from; q < g.to; ++q) {
      const Chunk& c = s.ch[static_cast<std::size_t>(q)];
      g.r = std::max(g.r, std::hypot(c.x - g.x, c.y - g.y) + c.r + 1e-3f);
    }
    s.group.push_back(g);
  }
  measure(s);
  cover(s);
  return s;
}

// ---- sheets --------------------------------------------------------------------------------------
struct Item {
  int piece = 0, shape = 0;
  Pose p;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
struct Sheet {
  std::vector<Item> it;
  std::vector<std::uint8_t> picture;            // only where it was last drawn
  double w = 0;
  double open = -1;                             // outline without a neighbour; less than 0 = not measured
};
struct Row {                                    // one place where i and j (or the sheet's edge, -1) are close
  int i, j;
  float nx, ny, ai, aj;                         // the way apart, and how turning i and j changes that
  float r;                                      // how much too close; less than 0 = room to spare
  float pull = 0;                               // while there is room: how strongly they draw together
  int chunk = -1;                               // of i
};
struct Place {
  float cost, x, y, a;
};
struct Clip {                                   // cells of the picture
  int i0, j0, i1, j1;
};
struct Near {
  int i, j, from, to;
  float moved;
  int here, there, end;                         // in Work::close: chunks of i near j, then of j near i
  float slack;                                  // the two may still move so far before others can be
};
struct Work {                                   // one thread's memory
  Rng r;
  std::vector<Row> rows, before;
  std::vector<Near> near, nearBefore;
  std::vector<int> close, closeBefore;
  std::vector<std::pair<int, int>> pairs;
  std::vector<int> first;                       // row of each pair
  std::vector<float> moved, diag, off, rhs, x, res, p, ap, z, inv, one;
  double energy = 0;                            // left over by the last try to clear a sheet
  Clip clip{};
  int across = 0;
  std::vector<std::vector<std::uint8_t>> table;
  std::vector<char> made;
  std::vector<std::uint8_t> sum;
  std::vector<Place> found;
  std::vector<int> base;
  std::vector<float> gapTo;
};

// Adds the bytes of l to those of o, no higher than 255. Sixteen at a time, which every processor in use can do.
void addRows(std::uint8_t* o, int width, const std::uint8_t* l, int lWidth, int rows) {
  for (int j = 0; j < rows; ++j, l += lWidth, o += width) {
    for (int b = 0; b < width; b += 16) {
      std::uint8_t t[16], u[16];
      std::memcpy(t, o + b, 16), std::memcpy(u, l + b, 16);
      for (int k = 0; k < 16; ++k) {
        const std::uint8_t q = static_cast<std::uint8_t>(t[k] + u[k]);
        t[k] = static_cast<std::uint8_t>(q | -(q < u[k]));
      }
      std::memcpy(o + b, t, 16);
    }
  }
}

struct Habits {
  double wait;                                  // sheets' worth of parts that wait while the sheets are improved
  int off;                                      // at most so many parts come off at a time
  float liking, coarseLiking;                   // cost of a neighbour being far, exactly and in the first look
  double dearness;                              // how much rather dear parts are laid
  double power;                                 // parts above the usual size count for more
  std::size_t choice;                           // so many of the waiting parts are tried in a spot
};
constexpr Habits kRibbons{1.6, 4, 0.35f, 0.08f, 3, 0, 20}, kSurfaces{0.7, 6, 0.7f, 0.14f, 5, 0.1, 10};

class Bench {                                   // everything done to a single sheet
 public:
  std::vector<Shape> shapes;
  double W = 0, H = 0, gap = 0, margin = 0;
  Habits habit = kRibbons;

  void setUp() {
    target_ = static_cast<float>(gap + 0.08);
    gw_ = static_cast<int>(std::ceil(W / kGrid)) + 1, gh_ = static_cast<int>(std::ceil(H / kGrid)) + 1;
  }

  // The turns at which a part fits the sheet; if they are few, they are looked at one by one.
  void fit(Shape& s) const {
    const double iw = W - 2 * margin + 1e-6, ih = H - 2 * margin + 1e-6;
    std::vector<float> fits;
    for (int d = 0; d < 720; ++d) {
      const double a = d * kPi / 360, c = std::cos(a), z = std::sin(a);
      double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
      for (P2 q : s.hull) {
        const double x = c * q.x - z * q.y, y = z * q.x + c * q.y;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
      }
      if (x1 - x0 <= iw && y1 - y0 <= ih) s.least = std::min(s.least, x1 - x0), fits.push_back(static_cast<float>(a));
    }
    if (fits.size() < 240)
      for (std::size_t i = 0; i < fits.size(); i += 1 + fits.size() / 24) s.square.push_back(fits[i]);
    s.giant = s.least > 0.6 * W;
  }

  void bound(Item& t) const {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (P2 q : shape(t).hull) {
      const float x = t.p.c * q.x - t.p.s * q.y, y = t.p.s * q.x + t.p.c * q.y;
      x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    }
    const float x = static_cast<float>(t.p.x), y = static_cast<float>(t.p.y);
    t.x0 = x0 + x, t.x1 = x1 + x, t.y0 = y0 + y, t.y1 = y1 + y;
  }
  const Shape& shape(const Item& t) const { return shapes[static_cast<std::size_t>(t.shape)]; }
  Item item(int piece, int shape, const Place& q) const {
    Item t;
    t.piece = piece, t.shape = shape;
    t.p.x = q.x, t.p.y = q.y;
    t.p.turn(q.a);
    bound(t);
    return t;
  }
  double reach(const Sheet& s) const {          // how far along the sheet the parts go, border included
    double x = 0;
    for (const Item& t : s.it) {
      const double c = std::cos(t.p.a), n = std::sin(t.p.a);
      for (V q : shape(t).v) x = std::max(x, t.p.x + c * q.x - n * q.y);
    }
    return x + margin;
  }

  // Everything moves and turns a little until all are clear of each other and of the edge. Every close
  // place is a spring that only pushes; each round solves for all moves at once. With `exact` the true
  // outlines are measured, and the answer true means the gap is really kept.
  bool clear(std::vector<Item>& it, double w, Work& k, bool exact, int most) const {
    const int n = static_cast<int>(it.size());
    double last[4] = {1e300, 1e300, 1e300, 1e300};
    k.near.clear();
    for (int round = 0; round < most; ++round) {
      const bool again = !exact && round > 0;
      if (again) k.before.swap(k.rows), k.nearBefore.swap(k.near), k.closeBefore.swap(k.close);
      std::size_t old = 0;
      k.near.clear(), k.rows.clear(), k.pairs.clear(), k.first.clear(), k.close.clear();
      const float reach = exact ? 1.0f : 7.0f, box = target_ + reach;
      double least = 1e300;
      for (int i = 0; i < n; ++i) edges(it[static_cast<std::size_t>(i)], i, w, reach, exact ? 0.0105f : 0.03f, k.rows);
      const std::size_t walls = k.rows.size();
      if (exact)
        for (std::size_t q = 0; q < walls; ++q) {
          least = std::min(least, -static_cast<double>(k.rows[q].r) - 0.0005);
          k.rows[q].r += 0.004f;
        }
      for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
          const Item &a = it[static_cast<std::size_t>(i)], &b = it[static_cast<std::size_t>(j)];
          if (a.x0 > b.x1 + box || b.x0 > a.x1 + box || a.y0 > b.y1 + box || b.y0 > a.y1 + box) continue;
          const std::size_t was = k.rows.size();
          if (exact) {
            closest(a, i, b, j, k, least);
          } else {
            // Rows of two parts that hardly moved are only brought up to date.
            float moved = 0, slack = 0;
            bool kept = false;
            const int here = static_cast<int>(k.close.size());
            int there = here;
            while (again && old < k.nearBefore.size() && (k.nearBefore[old].i < i || (k.nearBefore[old].i == i && k.nearBefore[old].j < j))) ++old;
            if (again && old < k.nearBefore.size() && k.nearBefore[old].i == i && k.nearBefore[old].j == j) {
              const Near& z = k.nearBefore[old];
              const float by = k.moved[static_cast<std::size_t>(4 * i + 3)] + k.moved[static_cast<std::size_t>(4 * j + 3)];
              moved = z.moved + by;
              kept = moved < 0.2f;
              slack = z.slack - 1.3f * by;
              if (slack > 0) {
                k.close.insert(k.close.end(), k.closeBefore.begin() + z.here, k.closeBefore.begin() + z.end);
                there = here + z.there - z.here;
              }
              for (int q = z.from; kept && q < z.to; ++q) {
                Row r = k.before[static_cast<std::size_t>(q)];
                const float *p = &k.moved[static_cast<std::size_t>(4 * r.i)], *o = &k.moved[static_cast<std::size_t>(4 * r.j)];
                r.r -= r.nx * p[0] + r.ny * p[1] + r.ai * p[2] - r.nx * o[0] - r.ny * o[1] - r.aj * o[2];
                k.rows.push_back(r);
              }
            }
            if (!kept) {
              moved = 0;
              if (slack > 0) {
                pointsOf(a, i, b, j, reach, k.close.data() + here, k.close.data() + there, k.rows);
                pointsOf(b, j, a, i, reach, k.close.data() + there, k.close.data() + k.close.size(), k.rows);
              } else {
                slack = kSlack;
                pointsIn(a, i, b, j, reach, k.rows, &k.close, slack);
                there = static_cast<int>(k.close.size());
                pointsIn(b, j, a, i, reach, k.rows, &k.close, slack);
              }
            }
            k.near.push_back({i, j, static_cast<int>(was), static_cast<int>(k.rows.size()), moved, here, there, static_cast<int>(k.close.size()), slack});
          }
          if (k.rows.size() > was) k.pairs.push_back({i, j}), k.first.push_back(static_cast<int>(was));
        }
      k.first.push_back(static_cast<int>(k.rows.size()));
      double e = 0;
      float worst = 0;
      for (const Row& r : k.rows)
        if (r.r > 0) e += static_cast<double>(r.r) * r.r, worst = std::max(worst, r.r);
      k.energy = e;
      if (exact ? least >= 0 : worst < 0.04f) return true;
      if ((round >= 6 && e > 0.8 * last[3]) || round + 1 == most) return false;
      last[3] = last[2], last[2] = last[1], last[1] = last[0], last[0] = e;
      step(it, k, walls);
    }
    return false;
  }

  // Neighbours draw together a little, so that stacks close up and the loose room gathers in few places.
  // Returns how much outline lies open, each bit of it by how far its nearest neighbour is.
  double gather(std::vector<Item>& it, double w, Work& k, int rounds) const {
    constexpr float kReach = 25, kPull = 0.02f;
    const int n = static_cast<int>(it.size());
    double open = 0;
    k.base.assign(static_cast<std::size_t>(n) + 1, 0);
    for (int i = 0; i < n; ++i) k.base[static_cast<std::size_t>(i) + 1] = k.base[static_cast<std::size_t>(i)] + static_cast<int>(shape(it[static_cast<std::size_t>(i)]).ch.size());
    auto gapOf = [&](const Row& r) -> float& { return k.gapTo[static_cast<std::size_t>(k.base[static_cast<std::size_t>(r.i)] + r.chunk)]; };
    for (int round = 0; round <= rounds; ++round) {
      k.rows.clear(), k.pairs.clear(), k.first.clear();
      const float box = target_ + kReach;
      for (int i = 0; i < n; ++i) edges(it[static_cast<std::size_t>(i)], i, w, kReach, 0.03f, k.rows);
      const std::size_t walls = k.rows.size();
      k.gapTo.assign(static_cast<std::size_t>(k.base.back()), kReach);
      for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
          const Item &a = it[static_cast<std::size_t>(i)], &b = it[static_cast<std::size_t>(j)];
          if (a.x0 > b.x1 + box || b.x0 > a.x1 + box || a.y0 > b.y1 + box || b.y0 > a.y1 + box) continue;
          const std::size_t was = k.rows.size();
          pointsIn(a, i, b, j, kReach, k.rows), pointsIn(b, j, a, i, kReach, k.rows);
          if (k.rows.size() > was) k.pairs.push_back({i, j}), k.first.push_back(static_cast<int>(was));
        }
      k.first.push_back(static_cast<int>(k.rows.size()));
      for (std::size_t q = walls; q < k.rows.size(); ++q) {
        float& g = gapOf(k.rows[q]);
        g = std::min(g, std::max(0.f, -k.rows[q].r));
      }
      open = 0;
      const float lo = static_cast<float>(margin + gap);
      for (int i = 0; i < n; ++i) {
        const Item& t = it[static_cast<std::size_t>(i)];
        const Shape& s = shape(t);
        for (std::size_t q = 0; q < s.ch.size(); ++q) {
          const float x = static_cast<float>(t.p.x) + t.p.c * s.ch[q].x - t.p.s * s.ch[q].y, y = static_cast<float>(t.p.y) + t.p.s * s.ch[q].x + t.p.c * s.ch[q].y;
          float& g = k.gapTo[static_cast<std::size_t>(k.base[static_cast<std::size_t>(i)]) + q];
          g = std::min(g, std::max(0.f, std::min({x - lo, y - lo, static_cast<float>(w) - lo - x, static_cast<float>(H) - lo - y})));
          open += s.perimeter / static_cast<double>(s.ch.size()) * g / kReach;
        }
      }
      if (round == rounds) break;
      for (std::size_t q = 0; q < k.rows.size(); ++q) {
        Row& r = k.rows[q];
        r.pull = q < walls || -r.r <= gapOf(r) + 0.5f ? kPull : 0;      // only the nearest neighbour draws
      }
      step(it, k, walls);
    }
    return open;
  }

  // ---- the sheet's picture, and finding places on it
  Clip whole() const { return {0, 0, gw_ - 1, gh_ - 1}; }
  Clip around(const float* box, double far) const {
    const float f = static_cast<float>(far) + 24;
    return {std::clamp(static_cast<int>((box[0] - f) / kGrid), 0, gw_ - 2) & ~1, std::clamp(static_cast<int>((box[1] - f) / kGrid), 0, gh_ - 2) & ~1,
            std::clamp(static_cast<int>((box[2] + f) / kGrid) + 2, 1, gw_ - 1), std::clamp(static_cast<int>((box[3] + f) / kGrid) + 2, 1, gh_ - 1)};
  }
  void draw(Sheet& s, Work& k, const Clip& c) const {
    k.clip = c, k.across = (gw_ + 1) / 2 + 32;
    k.made.assign(96, 0), k.table.resize(96);
    s.picture.resize(static_cast<std::size_t>(gw_) * gh_);
    const float m = static_cast<float>(margin), g = static_cast<float>(gap);
    for (int j = c.j0; j <= c.j1; ++j) {
      const float y = j * kGrid, dy = std::min(y - m, static_cast<float>(H) - m - y), hi = static_cast<float>(s.w) - m;
      std::uint8_t* row = &s.picture[static_cast<std::size_t>(j) * gw_];
      for (int i = c.i0; i <= c.i1; ++i) {
        const float x = i * kGrid;
        float d = std::min(x - m, hi - x);
        d = (std::min(d, dy) + g + 24) * 2;
        row[i] = static_cast<std::uint8_t>(static_cast<int>(d < 0 ? 0 : d > 255 ? 255 : d));
      }
    }
    for (const Item& t : s.it) add(s, t, c);
  }

  // The best places for a part: every place on the sheet, or those with its middle in the box, at so many
  // turns, first on every other cell and in whole numbers, then the best of those looked at closely.
  void look(const Sheet& s, Work& k, int shapeAt, int turns, const float* box, std::size_t keep) const {
    const Shape& p = shapes[static_cast<std::size_t>(shapeAt)];
    constexpr float kTwo = 2 * kGrid;
    constexpr std::size_t kMost = 60;
    const int cy = (gh_ + 1) / 2, cx = std::min((gw_ + 1) / 2, static_cast<int>(s.w / kTwo) + 1);
    const std::size_t discs = std::min<std::size_t>(p.disc.size(), p.plate ? 160 : 32);
    std::vector<Place>& top = k.found;
    top.clear();
    float bar = 1e9f;
    int ox[160], oy[160];
    auto cheaper = [](const Place& a, const Place& b) { return a.cost < b.cost; };
    auto cut = [&] { std::nth_element(top.begin(), top.begin() + static_cast<std::ptrdiff_t>(kMost), top.end(), cheaper), top.resize(kMost); };
    const double a0 = uniform(k.r, 0, 2 * kPi);
    for (int a = 0; a < turns + static_cast<int>(p.square.size()); ++a) {
      const double turn = a < turns ? a0 + 2 * kPi * a / turns : p.square[static_cast<std::size_t>(a - turns)];
      const float c = static_cast<float>(std::cos(turn)), z = static_cast<float>(std::sin(turn));
      int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
      for (std::size_t q = 0; q < discs; ++q) {
        ox[q] = static_cast<int>(std::lround((c * p.disc[q].x - z * p.disc[q].y) / kTwo));
        oy[q] = static_cast<int>(std::lround((z * p.disc[q].x + c * p.disc[q].y) / kTwo));
        x0 = std::min(x0, ox[q]), x1 = std::max(x1, ox[q]), y0 = std::min(y0, oy[q]), y1 = std::max(y1, oy[q]);
      }
      int tx0 = -x0, tx1 = cx - 1 - x1, ty0 = -y0, ty1 = cy - 1 - y1;
      if (box) {
        tx0 = std::max(tx0, static_cast<int>(std::floor(box[0] / kTwo))), ty0 = std::max(ty0, static_cast<int>(std::floor(box[1] / kTwo)));
        tx1 = std::min(tx1, static_cast<int>(std::ceil(box[2] / kTwo))), ty1 = std::min(ty1, static_cast<int>(std::ceil(box[3] / kTwo)));
      }
      const int nx = tx1 - tx0 + 1, ny = ty1 - ty0 + 1;
      if (nx <= 0 || ny <= 0) continue;
      const int width = (nx + 15) & ~15;
      const std::size_t cells = static_cast<std::size_t>(width) * ny;
      if (k.sum.size() < cells) k.sum.resize(cells);
      std::memset(k.sum.data(), 0, cells);
      const int limit = static_cast<int>(std::min(bar, 170.f));
      bool hopeless = false;
      for (std::size_t q = 0; q < discs && !hopeless; ++q) {
        addRows(k.sum.data(), width, table(s, k, p.disc[q].kind) + static_cast<std::ptrdiff_t>(ty0 + oy[q]) * k.across + tx0 + ox[q], k.across, ny);
        if (q == 9 || q == 18 || q == 30) {
          std::uint8_t least = 255;
          const std::uint8_t* v = k.sum.data();
          for (std::size_t i = 0; i < cells; ++i) least = v[i] < least ? v[i] : least;
          hopeless = least >= limit;
        }
      }
      if (hopeless) continue;
      constexpr int kBlock = 6;                 // the best of each few cells
      for (int bj = 0; bj < ny; bj += kBlock)
        for (int bi = 0; bi < nx; bi += kBlock) {
          int best = 255, at = 0, row = 0;
          for (int j = bj; j < std::min(ny, bj + kBlock); ++j)
            for (int i = bi; i < std::min(nx, bi + kBlock); ++i)
              if (const int v = k.sum[static_cast<std::size_t>(j) * width + i]; v < best) best = v, at = i, row = j;
          if (best >= limit) continue;
          top.push_back({static_cast<float>(best), (tx0 + at) * kTwo, (ty0 + row) * kTwo, static_cast<float>(turn)});
          if (top.size() >= 2 * kMost) {
            cut();
            bar = 0;
            for (const Place& t : top) bar = std::max(bar, t.cost);
          }
        }
    }
    if (top.size() > kMost) cut();
    for (Place& t : top) settle(s, p, t);
    std::sort(top.begin(), top.end(), cheaper);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < top.size() && kept < keep; ++i) {
      bool same = false;
      for (std::size_t j = 0; j < kept && !same; ++j)
        same = std::hypot(top[j].x - top[i].x, top[j].y - top[i].y) < 12 && std::abs(std::remainder(top[j].a - top[i].a, 2 * kPi)) < 0.08;
      if (!same) top[kept++] = top[i];
    }
    top.resize(kept);
  }

  // Slides and turns a place to where the part overlaps least and lies closest along its neighbours.
  void settle(const Sheet& s, const Shape& p, Place& t) const {
    float g[3], h[6];
    const float n = static_cast<float>(p.disc.size());
    t.cost = judge(s, p, t, g, h);
    float damp = 0.05f * n;
    for (int k = 0; k < 9; ++k) {
      const float a = h[0] + damp, b = h[1], c = h[2], e = h[3] + damp, f = h[4], q = h[5] + damp;
      const float A = e * q - f * f, B = c * f - b * q, C = b * f - c * e, det = 1 / (a * A + b * B + c * C);
      const float dx = -(A * g[0] + B * g[1] + C * g[2]) * det, dy = -(B * g[0] + (a * q - c * c) * g[1] + (b * c - a * f) * g[2]) * det,
                  dt = -(C * g[0] + (b * c - a * f) * g[1] + (a * e - b * b) * g[2]) * det;
      const float big = std::sqrt(dx * dx + dy * dy + dt * dt), part = big > 12 ? 12 / big : 1;
      if (!(big >= 0.1f)) break;
      Place next{0, t.x + part * dx, t.y + part * dy, t.a + part * dt / static_cast<float>(p.turnRadius)};
      float g2[3], h2[6];
      next.cost = judge(s, p, next, g2, h2);
      if (next.cost < t.cost) {
        const bool little = next.cost > 0.98f * t.cost;
        t = next;
        std::copy(g2, g2 + 3, g), std::copy(h2, h2 + 6, h);
        damp *= 0.4f;
        if (little) break;
      } else {
        damp *= 5;
        if (damp > 20 * n) break;
      }
    }
  }
  float freeAt(const Sheet& s, float x, float y) const {
    float gx, gy;
    return readPicture(s, x, y, gx, gy);
  }

 private:
  float target_ = 0;
  int gw_ = 0, gh_ = 0;

  static constexpr float kSlack = 14;           // chunks this much farther than need be are remembered for the next rounds
  struct Between {                              // a in b's own frame
    float c, s, tx, ty, dx, dy;
    Between(const Item& a, const Item& b) {
      dx = static_cast<float>(a.p.x - b.p.x), dy = static_cast<float>(a.p.y - b.p.y);
      c = a.p.c * b.p.c + a.p.s * b.p.s, s = a.p.s * b.p.c - a.p.c * b.p.s, tx = b.p.c * dx + b.p.s * dy, ty = -b.p.s * dx + b.p.c * dy;
    }
  };
  // Where the points of one chunk of a lie closest to b, or in it.
  void pointOf(const Shape& A, const Shape& B, int i, const Item& b, int j, const Between& m, int n, float reach, std::vector<Row>& out) const {
    const Chunk& k = A.ch[static_cast<std::size_t>(n)];
    float best = target_ + reach, bx = 0, by = 0;
    bool any = false;
    for (int q = k.from; q < k.to; ++q) {
      const P2 p = A.pt[static_cast<std::size_t>(q)];
      const float px = m.c * p.x - m.s * p.y + m.tx, py = m.s * p.x + m.c * p.y + m.ty;
      if (const float d = B.at(px, py); d < best) best = d, bx = px, by = py, any = true;
    }
    if (!any) return;
    float gx, gy;
    B.at(bx, by, gx, gy);
    const float l = std::sqrt(gx * gx + gy * gy);
    if (l < 1e-3f) return;
    gx /= l, gy /= l;
    const float nx = b.p.c * gx - b.p.s * gy, ny = b.p.s * gx + b.p.c * gy, wx = b.p.c * bx - b.p.s * by, wy = b.p.s * bx + b.p.c * by;
    out.push_back({i, j, nx, ny, (wx - m.dx) * ny - (wy - m.dy) * nx, wx * ny - wy * nx, target_ - best, 0, n});
  }
  // All chunks. Those that would be close enough after moving by `slack` go to `close`.
  void pointsIn(const Item& a, int i, const Item& b, int j, float reach, std::vector<Row>& out, std::vector<int>* close = nullptr, float slack = 0) const {
    const Shape &A = shape(a), &B = shape(b);
    const Between m(a, b);
    const float far = target_ + reach;
    for (const Chunk& g : A.group) {
      if (B.atLeast(m.c * g.x - m.s * g.y + m.tx, m.s * g.x + m.c * g.y + m.ty) > g.r + far + slack) continue;
      for (int n = g.from; n < g.to; ++n) {
        const Chunk& k = A.ch[static_cast<std::size_t>(n)];
        const float d = B.atLeast(m.c * k.x - m.s * k.y + m.tx, m.s * k.x + m.c * k.y + m.ty) - k.r - far;
        if (d > slack) continue;
        if (close) close->push_back(n);
        if (d <= 0) pointOf(A, B, i, b, j, m, n, reach, out);
      }
    }
  }
  // Only the chunks remembered.
  void pointsOf(const Item& a, int i, const Item& b, int j, float reach, const int* from, const int* to, std::vector<Row>& out) const {
    if (from == to) return;
    const Shape &A = shape(a), &B = shape(b);
    const Between m(a, b);
    const float far = target_ + reach;
    for (; from != to; ++from) {
      const Chunk& k = A.ch[static_cast<std::size_t>(*from)];
      if (B.atLeast(m.c * k.x - m.s * k.y + m.tx, m.s * k.x + m.c * k.y + m.ty) <= k.r + far) pointOf(A, B, i, b, j, m, *from, reach, out);
    }
  }
  // The two points nearest each edge of the sheet, well apart.
  void edges(const Item& a, int i, double w, float reach, float extra, std::vector<Row>& out) const {
    const float lo = static_cast<float>(margin) + extra, hx = static_cast<float>(w) - lo, hy = static_cast<float>(H) - lo;
    if (a.x0 > lo + reach && a.y0 > lo + reach && a.x1 < hx - reach && a.y1 < hy - reach) return;
    const Shape& s = shape(a);
    static constexpr float kWay[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (int k = 0; k < 4; ++k) {
      auto to = [&](P2 q, P2& at) {
        at = {a.p.c * q.x - a.p.s * q.y, a.p.s * q.x + a.p.c * q.y};
        const float x = at.x + static_cast<float>(a.p.x), y = at.y + static_cast<float>(a.p.y);
        return k == 0 ? x - lo : k == 1 ? y - lo : k == 2 ? hx - x : hy - y;
      };
      P2 first{}, second{}, at;
      float d1 = 1e9f, d2 = 1e9f;
      for (P2 q : s.hull)
        if (const float d = to(q, at); d < d1) d1 = d, first = at;
      if (d1 >= reach) continue;
      for (P2 q : s.hull)
        if (const float d = to(q, at); d < d2 && std::hypot(at.x - first.x, at.y - first.y) > 0.2 * s.diam) d2 = d, second = at;
      const float nx = kWay[k][0], ny = kWay[k][1];
      out.push_back({i, -1, nx, ny, first.x * ny - first.y * nx, 0, -d1});
      if (d2 < reach) out.push_back({i, -1, nx, ny, second.x * ny - second.y * nx, 0, -d2});
    }
  }
  static double segments(V a, V b, V c, V d, V& p, V& q) {      // squared distance of two that do not cross, and where
    auto nearest = [](V p, V a, V b, V& o) {
      const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy, t = l > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l, 0.0, 1.0) : 0;
      o = {a.x + t * dx, a.y + t * dy};
      return (p.x - o.x) * (p.x - o.x) + (p.y - o.y) * (p.y - o.y);
    };
    const double c1 = cross(a, b, c), c2 = cross(a, b, d), c3 = cross(c, d, a), c4 = cross(c, d, b);
    if (((c1 > 0) != (c2 > 0)) && ((c3 > 0) != (c4 > 0)) && c1 != 0 && c2 != 0 && c3 != 0 && c4 != 0) return 0;
    V o;
    double best = nearest(a, c, d, o);
    p = a, q = o;
    if (const double e = nearest(b, c, d, o); e < best) best = e, p = b, q = o;
    if (const double e = nearest(c, a, b, o); e < best) best = e, p = o, q = c;
    if (const double e = nearest(d, a, b, o); e < best) best = e, p = o, q = d;
    return best;
  }
  // The true outlines: the closest points of each two chunks. `least` = the least room beyond the gap.
  void closest(const Item& a, int i, const Item& b, int j, Work& k, double& least) const {
    const Shape &A = shape(a), &B = shape(b);
    const double want = gap + 2 * kThin, reach = want + 1;
    const double ca = std::cos(a.p.a), sa = std::sin(a.p.a), cb = std::cos(b.p.a), sb = std::sin(b.p.a), dx = a.p.x - b.p.x, dy = a.p.y - b.p.y;
    std::vector<V> pa, pb;
    for (const Chunk& m : A.seg) {
      const double x = ca * m.x - sa * m.y + dx, y = sa * m.x + ca * m.y + dy;
      if (B.atLeast(static_cast<float>(cb * x + sb * y), static_cast<float>(-sb * x + cb * y)) > m.r + reach + 1) continue;
      pa.clear();
      for (const Chunk& l : B.seg) {
        const double ex = cb * l.x - sb * l.y - x, ey = sb * l.x + cb * l.y - y, R = l.r + m.r + reach;
        if (ex * ex + ey * ey > R * R) continue;
        if (pa.empty())
          for (int q = m.from; q <= m.to; ++q) {
            const V v = A.v[static_cast<std::size_t>(q) % A.v.size()];
            pa.push_back({ca * v.x - sa * v.y + dx, sa * v.x + ca * v.y + dy});
          }
        pb.clear();
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (int q = l.from; q <= l.to; ++q) {
          const V v = B.v[static_cast<std::size_t>(q) % B.v.size()], u{cb * v.x - sb * v.y, sb * v.x + cb * v.y};
          pb.push_back(u);
          x0 = std::min(x0, u.x), y0 = std::min(y0, u.y), x1 = std::max(x1, u.x), y1 = std::max(y1, u.y);
        }
        double best = reach * reach;
        V bp{}, bq{};
        bool any = false;
        for (std::size_t s = 0; s + 1 < pa.size(); ++s) {
          const V u = pa[s], v = pa[s + 1];
          const double ux0 = std::min(u.x, v.x) - reach, ux1 = std::max(u.x, v.x) + reach, uy0 = std::min(u.y, v.y) - reach, uy1 = std::max(u.y, v.y) + reach;
          if (ux1 < x0 || ux0 > x1 || uy1 < y0 || uy0 > y1) continue;
          for (std::size_t t = 0; t + 1 < pb.size(); ++t) {
            if (ux1 < std::min(pb[t].x, pb[t + 1].x) || ux0 > std::max(pb[t].x, pb[t + 1].x)) continue;
            V p{}, q{};
            if (const double e = segments(u, v, pb[t], pb[t + 1], p, q); e < best) best = e, bp = p, bq = q, any = true;
          }
        }
        if (!any) continue;
        const double d = std::sqrt(best);
        least = std::min(least, d - want);
        if (d < 1e-6) continue;                 // across each other: this try has failed
        const double nx = (bp.x - bq.x) / d, ny = (bp.y - bq.y) / d;
        k.rows.push_back({i, j, static_cast<float>(nx), static_cast<float>(ny), static_cast<float>((bp.x - dx) * ny - (bp.y - dy) * nx), static_cast<float>(bq.x * ny - bq.y * nx),
                          static_cast<float>(want + 0.004 - d)});
      }
    }
  }

  // One round of moving: the least squares over all rows that push (or pull), three unknowns a part, by
  // conjugate gradients. Which rows push is settled by solving a few times over.
  void step(std::vector<Item>& it, Work& k, std::size_t walls) const {
    const std::size_t n = it.size(), N = 3 * n, np = k.pairs.size();
    k.x.assign(N, 0), k.res.resize(N), k.z.resize(N), k.ap.resize(N), k.inv.resize(9 * n), k.one.resize(n);
    for (std::size_t i = 0; i < n; ++i) k.one[i] = 1 / static_cast<float>(shape(it[i]).turnRadius);
    auto times = [&](const std::vector<float>& v, std::vector<float>& o) {
      for (std::size_t i = 0; i < n; ++i) {
        const float *d = &k.diag[9 * i], *a = &v[3 * i];
        for (std::size_t r = 0; r < 3; ++r) o[3 * i + r] = d[3 * r] * a[0] + d[3 * r + 1] * a[1] + d[3 * r + 2] * a[2];
      }
      for (std::size_t p = 0; p < np; ++p) {
        const std::size_t i = 3 * static_cast<std::size_t>(k.pairs[p].first), j = 3 * static_cast<std::size_t>(k.pairs[p].second);
        const float *d = &k.off[9 * p], *a = &v[i], *c = &v[j];
        float *b = &o[i], *e = &o[j];
        b[0] += d[0] * c[0] + d[1] * c[1] + d[2] * c[2], b[1] += d[3] * c[0] + d[4] * c[1] + d[5] * c[2], b[2] += d[6] * c[0] + d[7] * c[1] + d[8] * c[2];
        e[0] += d[0] * a[0] + d[3] * a[1] + d[6] * a[2], e[1] += d[1] * a[0] + d[4] * a[1] + d[7] * a[2], e[2] += d[2] * a[0] + d[5] * a[1] + d[8] * a[2];
      }
    };
    for (int inner = 0; inner < 4; ++inner) {
      k.diag.assign(9 * n, 0), k.off.assign(9 * np, 0), k.rhs.assign(N, 0);
      for (std::size_t i = 0; i < n; ++i) k.diag[9 * i] = k.diag[9 * i + 4] = k.diag[9 * i + 8] = 0.02f;
      auto add = [&](const Row& r, float* off, bool swapped) {
        const std::size_t i = static_cast<std::size_t>(r.i), j = static_cast<std::size_t>(std::max(r.j, 0));
        const float ti = r.ai * k.one[i], tj = r.j >= 0 ? r.aj * k.one[j] : 0;
        float now = r.nx * k.x[3 * i] + r.ny * k.x[3 * i + 1] + ti * k.x[3 * i + 2];
        if (r.j >= 0) now -= r.nx * k.x[3 * j] + r.ny * k.x[3 * j + 1] + tj * k.x[3 * j + 2];
        const float weight = r.r > now ? 1 : r.pull;
        if (weight <= 0) return;
        const float a[3] = {r.nx, r.ny, ti}, b[3] = {-r.nx, -r.ny, -tj};
        for (std::size_t p = 0; p < 3; ++p) {
          k.rhs[3 * i + p] += weight * a[p] * r.r;
          for (std::size_t q = 0; q < 3; ++q) k.diag[9 * i + 3 * p + q] += weight * a[p] * a[q];
          if (r.j < 0) continue;
          k.rhs[3 * j + p] += weight * b[p] * r.r;
          for (std::size_t q = 0; q < 3; ++q) k.diag[9 * j + 3 * p + q] += weight * b[p] * b[q], off[swapped ? 3 * q + p : 3 * p + q] += weight * a[p] * b[q];
        }
      };
      float none[9] = {};
      for (std::size_t q = 0; q < walls; ++q) add(k.rows[q], none, false);
      for (std::size_t p = 0; p < np; ++p)
        for (int q = k.first[p]; q < k.first[p + 1]; ++q) add(k.rows[static_cast<std::size_t>(q)], &k.off[9 * p], k.rows[static_cast<std::size_t>(q)].i != k.pairs[p].first);
      for (std::size_t i = 0; i < n; ++i) {     // each part's own block, inverted
        const float *d = &k.diag[9 * i], a = d[0], b = d[1], c = d[2], e = d[4], f = d[5], g = d[8];
        const float A = e * g - f * f, B = c * f - b * g, C = b * f - c * e, det = 1 / (a * A + b * B + c * C);
        float* o = &k.inv[9 * i];
        o[0] = A * det, o[1] = o[3] = B * det, o[2] = o[6] = C * det, o[4] = (a * g - c * c) * det, o[5] = o[7] = (b * c - a * f) * det, o[8] = (a * e - b * b) * det;
      }
      times(k.x, k.ap);
      for (std::size_t a = 0; a < N; ++a) k.res[a] = k.rhs[a] - k.ap[a];
      k.p.assign(N, 0);
      double was = 0, begin = 0;
      for (int cg = 0; cg < 40; ++cg) {
        double now = 0;
        for (std::size_t i = 0; i < n; ++i) {
          const float *d = &k.inv[9 * i], *a = &k.res[3 * i];
          float* b = &k.z[3 * i];
          for (std::size_t r = 0; r < 3; ++r) b[r] = d[3 * r] * a[0] + d[3 * r + 1] * a[1] + d[3 * r + 2] * a[2], now += static_cast<double>(a[r]) * b[r];
        }
        if (cg == 0) begin = std::max(now, 1e-9);
        if (now < 1e-4 * begin || now < 1e-7) break;
        const float be = cg ? static_cast<float>(now / was) : 0;
        was = now;
        for (std::size_t a = 0; a < N; ++a) k.p[a] = k.z[a] + be * k.p[a];
        times(k.p, k.ap);
        double curve = 0;
        for (std::size_t a = 0; a < N; ++a) curve += static_cast<double>(k.p[a]) * k.ap[a];
        if (!(curve > 0)) break;
        const float al = static_cast<float>(was / curve);
        for (std::size_t a = 0; a < N; ++a) k.x[a] += al * k.p[a], k.res[a] -= al * k.ap[a];
      }
    }
    k.moved.assign(4 * n, 0);
    for (std::size_t i = 0; i < n; ++i) {
      Item& t = it[i];
      const Shape& s = shape(t);
      const double dx = k.x[3 * i], dy = k.x[3 * i + 1], da = k.x[3 * i + 2] / s.turnRadius;
      const double big = std::hypot(dx, dy) + std::abs(da) * s.diam / 2, f = big > 12 ? 12 / big : 1;
      if (!(big >= 1e-5)) continue;
      const double m[4] = {f * dx, f * dy, f * da, f * big};
      for (std::size_t q = 0; q < 4; ++q) k.moved[4 * i + q] = static_cast<float>(m[q]);
      t.p.x += m[0], t.p.y += m[1];
      t.p.turn(t.p.a + m[2]);
      bound(t);
    }
  }

  void add(Sheet& s, const Item& t, const Clip& c) const {
    const Shape& p = shape(t);
    const float pad = kAround - 2, x = static_cast<float>(t.p.x), y = static_cast<float>(t.p.y);
    const int i0 = std::max(c.i0, static_cast<int>(std::ceil((t.x0 - pad) / kGrid))), i1 = std::min(c.i1, static_cast<int>((t.x1 + pad) / kGrid));
    const int j0 = std::max(c.j0, static_cast<int>(std::ceil((t.y0 - pad) / kGrid))), j1 = std::min(c.j1, static_cast<int>((t.y1 + pad) / kGrid));
    const float ax = t.p.c * kGrid / kCell, ay = -t.p.s * kGrid / kCell;
    for (int j = j0; j <= j1; ++j) {
      const float ux = i0 * kGrid - x, uy = j * kGrid - y;
      float lx = (t.p.c * ux + t.p.s * uy - p.x0) / kCell + 0.5f, ly = (-t.p.s * ux + t.p.c * uy - p.y0) / kCell + 0.5f;
      std::uint8_t* row = &s.picture[static_cast<std::size_t>(j) * gw_];
      for (int i = i0; i <= i1; ++i, lx += ax, ly += ay) {
        if (!(lx >= 0 && ly >= 0 && lx < static_cast<float>(p.w) && ly < static_cast<float>(p.h))) continue;
        const int d = p.d[static_cast<std::size_t>(static_cast<int>(ly)) * p.w + static_cast<int>(lx)], q = std::clamp((d + 24 * 256) >> 7, 0, 255);
        if (q < row[i]) row[i] = static_cast<std::uint8_t>(q);
      }
    }
  }
  // What it costs a disc of one kind to lie at each other cell.
  const std::uint8_t* table(const Sheet& s, Work& k, int kind) const {
    std::vector<std::uint8_t>& l = k.table[static_cast<std::size_t>(kind)];
    if (k.made[static_cast<std::size_t>(kind)]) return l.data();
    k.made[static_cast<std::size_t>(kind)] = 1;
    const bool middle = kind >= 32 && kind < 64;
    const float slope = kind >= 64 ? 1.6f / kFar : habit.coarseLiking, r = (kind % 32) * 3 + 1.5f + static_cast<float>(gap);
    std::uint8_t cost[256];
    for (int q = 0; q < 256; ++q) {
      const float room = q * 0.5f - 24 - r;
      cost[q] = static_cast<std::uint8_t>((room < 0 ? std::min(60.f, room * room * 0.09f) : middle ? 0 : std::min(kFar, room) * slope) + 0.5f);
    }
    const int i0 = k.clip.i0 / 2, i1 = std::min((gw_ + 1) / 2 - 1, k.clip.i1 / 2), j0 = k.clip.j0 / 2, j1 = std::min((gh_ + 1) / 2 - 1, k.clip.j1 / 2);
    l.resize(static_cast<std::size_t>(k.across) * ((gh_ + 1) / 2) + 32);
    for (int j = j0; j <= j1; ++j) {
      std::uint8_t* o = &l[static_cast<std::size_t>(j) * k.across];
      const std::uint8_t* a = &s.picture[static_cast<std::size_t>(2 * j) * gw_];
      if (i0) o[i0 - 1] = 255;
      for (int i = i0; i <= i1; ++i) o[i] = cost[a[2 * i]];
      std::memset(o + i1 + 1, 255, 16);
    }
    return l.data();
  }
  float readPicture(const Sheet& s, float x, float y, float& gx, float& gy) const {
    const float u0 = std::clamp(x / kGrid, 0.f, static_cast<float>(gw_) - 1.001f), t0 = std::clamp(y / kGrid, 0.f, static_cast<float>(gh_) - 1.001f);
    const int i = static_cast<int>(u0), j = static_cast<int>(t0);
    const float u = u0 - static_cast<float>(i), t = t0 - static_cast<float>(j);
    const std::uint8_t* p = &s.picture[static_cast<std::size_t>(j) * gw_ + i];
    const float a = p[0], b = p[1], e = p[gw_], f = p[gw_ + 1], l = a + (b - a) * u, m = e + (f - e) * u;
    gx = ((b - a) * (1 - t) + (f - e) * t) * (0.5f / kGrid), gy = (m - l) * (0.5f / kGrid);
    return (l + (m - l) * t) * 0.5f - 24;
  }
  // Mean over the discs of: overlap squared, or a little for each mm to the nearest neighbour. And its slopes.
  float judge(const Sheet& s, const Shape& p, const Place& at, float* g, float* h) const {
    const float c = std::cos(at.a), z = std::sin(at.a), one = 1 / static_cast<float>(p.turnRadius), like = habit.liking;
    float sum = 0;
    std::fill(g, g + 3, 0.f), std::fill(h, h + 6, 0.f);
    for (const Shape::Disc& q : p.disc) {
      const float ux = c * q.x - z * q.y, uy = z * q.x + c * q.y;
      float gx, gy;
      const float room = readPicture(s, at.x + ux, at.y + uy, gx, gy) - q.r - static_cast<float>(gap);
      if (q.middle && room > 0) continue;
      if (room > kFar) {
        sum += like * kFar;
        continue;
      }
      float w = 1;
      if (room < 0) sum += room * room;
      else sum += like * room, w = like / (2 * room + 4);
      const float gt = (ux * gy - uy * gx) * one;
      g[0] += w * room * gx, g[1] += w * room * gy, g[2] += w * room * gt;
      h[0] += w * gx * gx, h[1] += w * gx * gy, h[2] += w * gx * gt, h[3] += w * gy * gy, h[4] += w * gy * gt, h[5] += w * gt * gt;
    }
    return sum / static_cast<float>(p.disc.size());
  }
};

// ---- many sheets ---------------------------------------------------------------------------------
struct Layout {
  std::vector<Sheet> sheets;
  double score = 1e300;                         // full sheets, plus how much of the last one is used
};

// What all searches of a job share: the shapes, what each piece is worth, the clock, and who is told what.
struct Shared {
  Bench bench;
  std::vector<int> shapeOf;                     // of each piece
  std::vector<double> worth;
  double usual = 1;                             // mean worth
  const std::atomic<bool>* stop = nullptr;
  Clock::time_point begin = Clock::now();
  double now() const { return std::chrono::duration<double>(Clock::now() - begin).count(); }
  mutable std::atomic<bool> failed{false};      // an error on one of the threads: the others leave off
  bool over(double until) const { return failed || (stop && stop->load()) || now() >= until; }
  double score(const std::vector<Sheet>& v) const {
    double least = 1e300, n = 0;
    for (const Sheet& s : v)
      if (!s.it.empty()) ++n, least = std::min(least, bench.reach(s));
    return n > 0 ? n - 1 + least / bench.W : 0;
  }
};

class Search {
 public:
  // `heard` is called by thread 0 with each better whole layout, `idle` by it now and then.
  Search(const Shared& shared, int threads, std::uint64_t seed, double from, double until)
      : all_(shared), bench_(shared.bench), works_(static_cast<std::size_t>(threads)), from_(from), until_(until) {
    for (std::size_t i = 0; i < works_.size(); ++i) works_[i].r.seed(seed * 7919 + i);
  }
  std::function<void(const Layout&)> heard;
  std::function<void()> idle;

  Layout run(const Layout& first, bool anySheet) {
    best_ = first;
    if (first.sheets.empty()) return best_;
    for (Sheet s : first.sheets)
      if (!s.it.empty()) s.w = bench_.W, s.open = -1, add(std::move(s));
    improve(anySheet);
    finish();
    return best_;
  }

 private:
  const Shared& all_;
  const Bench& bench_;
  std::vector<Work> works_;
  double from_, until_;
  Layout best_;
  std::mutex m_;                                // for all below
  std::vector<Sheet> sheets_;
  std::vector<long> version_, name_;
  std::vector<int> busy_;
  long stamp_ = 0;
  int held_ = 0;                                // threads that have taken parts out of the pool for a while
  std::vector<int> pool_;                       // pieces that wait
  double heat_ = 0;

  double worth(int piece) const { return all_.worth[static_cast<std::size_t>(piece)]; }
  double worth(const std::vector<int>& v) const {
    double a = 0;
    for (int i : v) a += worth(i);
    return a;
  }
  double worth(const Sheet& s) const {
    double a = 0;
    for (const Item& t : s.it) a += worth(t.piece);
    return a;
  }
  bool giantOn(const Sheet& s) const {
    return std::any_of(s.it.begin(), s.it.end(), [&](const Item& t) { return bench_.shape(t).giant; });
  }
  void add(Sheet s) { sheets_.push_back(std::move(s)), version_.push_back(++stamp_), name_.push_back(++stamp_), busy_.push_back(0); }
  void drop(std::size_t k) {
    const auto at = static_cast<std::ptrdiff_t>(k);
    sheets_.erase(sheets_.begin() + at), version_.erase(version_.begin() + at), name_.erase(name_.begin() + at), busy_.erase(busy_.begin() + at);
  }
  void blank() {
    Sheet s;
    s.w = bench_.W;
    add(std::move(s));
  }
  void together(const std::function<void(std::size_t)>& f) { onThreads(works_.size(), f, &all_.failed); }
  int shapeOf(int piece) const { return all_.shapeOf[static_cast<std::size_t>(piece)]; }
  static bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

  // Up to n of them, dear ones more often.
  std::vector<int> some(const std::vector<int>& from, std::size_t n, Rng& r) const {
    std::vector<std::pair<double, int>> k;
    for (int id : from) k.push_back({-std::log(std::max(1e-12, uniform(r, 0, 1))) * all_.usual / worth(id), id});
    if (k.size() > n) std::nth_element(k.begin(), k.begin() + static_cast<std::ptrdiff_t>(n), k.end()), k.resize(n);
    std::vector<int> out;
    for (const auto& p : k) out.push_back(p.second);
    return out;
  }

  struct Chance {
    double key;
    Place at;
    int piece;
  };
  static constexpr float kHopeful = 22;         // a place that costs more is not tried

  // Lays parts of the list on the sheet, each time the one that fits best for what it is worth, as long as
  // they can be pressed in.
  void fill(Sheet& s, std::vector<int> list, Work& w, const float* box, int fails, double dearness, std::vector<int>& laid) const {
    std::vector<Chance> chances;
    double far = 0;
    for (int id : list) far = std::max(far, bench_.shapes[static_cast<std::size_t>(shapeOf(id))].diam);
    const Clip clip = box ? bench_.around(box, far) : bench_.whole();
    bench_.draw(s, w, clip);
    auto key = [&](const Place& p, int id) { return p.cost - dearness * worth(id) / all_.usual; };
    auto look = [&](int id) {
      bench_.look(s, w, shapeOf(id), 80, box, 2);
      for (const Place& p : w.found)
        if (p.cost < 2 * kHopeful) chances.push_back({key(p, id), p, id});
    };
    for (int id : list) look(id);
    for (int bad = 0; !list.empty() && !chances.empty() && bad < fails && !all_.over(until_);) {
      const auto at = std::min_element(chances.begin(), chances.end(), [](const Chance& a, const Chance& b) { return a.key < b.key; });
      const Chance c = *at;
      chances.erase(at);
      const Shape& shape = bench_.shapes[static_cast<std::size_t>(shapeOf(c.piece))];
      Place p = c.at;
      bench_.settle(s, shape, p);
      if (p.cost > c.at.cost + 1) {             // the sheet has changed since
        if (p.cost < 2 * kHopeful) chances.push_back({key(p, c.piece), p, c.piece});
        continue;
      }
      std::vector<Item> it = s.it;
      it.push_back(bench_.item(c.piece, shapeOf(c.piece), p));
      if (!bench_.clear(it, s.w, w, false, 30)) {
        ++bad;
        continue;
      }
      bad = 0;
      s.it.swap(it);
      laid.push_back(c.piece);
      std::erase(list, c.piece);
      std::erase_if(chances, [&](const Chance& q) { return q.piece == c.piece; });
      bench_.draw(s, w, clip);
      std::vector<int> again;                   // those that lost their places
      for (int id : list) {
        bool good = false;
        for (Chance& q : chances) {
          if (q.piece != id) continue;
          bench_.settle(s, bench_.shapes[static_cast<std::size_t>(shapeOf(id))], q.at);
          q.key = key(q.at, id);
          good = good || q.at.cost < kHopeful;
        }
        if (!good) again.push_back(id);
      }
      std::erase_if(chances, [&](const Chance& q) { return q.at.cost >= 2 * kHopeful; });
      std::shuffle(again.begin(), again.end(), w.r);
      if (again.size() > 6) again.resize(6);
      for (int id : again) {
        std::erase_if(chances, [&](const Chance& q) { return q.piece == id; });
        look(id);
      }
    }
  }

  // Presses one part in where it does not fit, then takes parts that are in the way out and puts them back
  // elsewhere on the sheet, as long as what overlaps gets less.
  bool press(Sheet& s, int piece, Work& w) const {
    bench_.draw(s, w, bench_.whole());
    bench_.look(s, w, shapeOf(piece), 160, nullptr, 4);
    if (w.found.empty()) return false;
    const Place first = w.found[w.r() % std::min<std::size_t>(w.found.size(), 1 + w.r() % 3)];
    if (first.cost > 60) return false;
    std::vector<Item> now = s.it;
    now.push_back(bench_.item(piece, shapeOf(piece), first));
    if (bench_.clear(now, s.w, w, false, 30)) {
      s.it.swap(now);
      return true;
    }
    double left = w.energy;
    std::vector<double> blame;
    auto sayWho = [&] {
      blame.assign(now.size(), 0.01);
      for (const Row& r : w.rows) {
        if (r.r <= 0) continue;
        blame[static_cast<std::size_t>(r.i)] += r.r * r.r;
        if (r.j >= 0) blame[static_cast<std::size_t>(r.j)] += r.r * r.r;
      }
    };
    sayWho();
    for (int tries = 0; tries < 40 && !all_.over(until_); ++tries) {
      std::size_t k = w.r() % now.size();
      if (w.r() % 4) {
        double pick = uniform(w.r, 0, std::accumulate(blame.begin(), blame.end(), 0.0));
        for (k = 0; k + 1 < now.size() && (pick -= blame[k]) > 0;) ++k;
      }
      const Item out = now[k];
      Sheet t;
      t.w = s.w, t.it = now;
      t.it.erase(t.it.begin() + static_cast<std::ptrdiff_t>(k));
      bench_.clear(t.it, s.w, w, false, 6);     // the others ease first
      bench_.draw(t, w, bench_.whole());
      const float x = static_cast<float>(out.p.x), y = static_cast<float>(out.p.y), box[4] = {x - 250, y - 250, x + 250, y + 250};
      bench_.look(t, w, out.shape, 160, w.r() % 3 ? box : nullptr, 3);
      if (w.found.empty()) continue;
      const Place p = w.found[w.found.size() > 1 && w.r() % 3 == 0 ? 1 : 0];
      std::vector<Item> next = std::move(t.it);
      next.push_back(bench_.item(out.piece, out.shape, p));
      if (bench_.clear(next, s.w, w, false, 30)) {
        s.it.swap(next);
        return true;
      }
      if (w.energy >= left * 1.02) continue;
      if (w.energy < left * 0.98) tries = -1;
      left = w.energy;
      now.swap(next);
      sayWho();
    }
    return false;
  }

  // An empty sheet, from a wide choice. The parts are taken out of the pool while this goes on.
  void fillEmpty(Sheet& s, std::vector<int>& list, Work& w, std::vector<int>& laid) const {
    const double dearness = uniform(w.r, 1, 4);
    for (int dry = 0; dry < 3 && !list.empty() && !all_.over(until_);) {
      bench_.draw(s, w, bench_.whole());
      std::vector<Chance> chances;
      for (int id : some(list, 14, w.r)) {
        bench_.look(s, w, shapeOf(id), 120, nullptr, 2);
        for (const Place& p : w.found)
          if (p.cost < kHopeful) chances.push_back({p.cost - dearness * worth(id) / all_.usual, p, id});
      }
      std::sort(chances.begin(), chances.end(), [](const Chance& a, const Chance& b) { return a.key < b.key; });
      int bad = 0;
      std::size_t got = 0;
      for (const Chance& c : chances) {
        if (got >= 4 || bad >= 4) break;
        if (!has(list, c.piece)) continue;
        Place p = c.at;
        if (got) bench_.settle(s, bench_.shapes[static_cast<std::size_t>(shapeOf(c.piece))], p);
        if (p.cost > c.at.cost + 1) continue;
        std::vector<Item> it = s.it;
        it.push_back(bench_.item(c.piece, shapeOf(c.piece), p));
        if (!bench_.clear(it, s.w, w, false, 30) || !bench_.clear(it, s.w, w, true, 10)) {
          ++bad;
          continue;
        }
        s.it.swap(it);
        std::erase(list, c.piece);
        laid.push_back(c.piece);
        ++got;
        bench_.draw(s, w, bench_.whole());
      }
      dry = got ? 0 : dry + 1;
    }
  }

  // One try to better one sheet. With `late`, the last sheet has every other turn.
  void move(Work& w, bool late) {
    Sheet s;
    std::size_t at = 0;
    long version = 0, name = 0;
    double heat = 0;
    std::vector<int> mine;                      // parts that wait and may go on
    bool empty = false;
    {
      std::lock_guard<std::mutex> l(m_);
      if (sheets_.empty()) return;
      at = w.r() % sheets_.size();
      if (late && w.r() % 2) at = sheets_.size() - 1;
      for (int q = 0; q < 8 && busy_[at] && !(late && at + 1 == sheets_.size()); ++q) at = w.r() % sheets_.size();
      s = sheets_[at], version = version_[at], name = name_[at], heat = heat_;
      ++busy_[at];
      empty = s.it.empty() && busy_[at] == 1 && pool_.size() > 8;
      mine = some(pool_, empty ? 40 : bench_.habit.choice, w.r);
      if (empty) {
        for (int id : mine) std::erase(pool_, id);
        ++held_;
      }
    }
    auto find = [&] {                           // with the lock held: the sheet again, or false when it is no more
      at = static_cast<std::size_t>(std::find(name_.begin(), name_.end(), name) - name_.begin());
      if (at == name_.size()) return false;
      --busy_[at];
      return version_[at] == version;
    };
    if (empty) {
      std::vector<int> laid;
      fillEmpty(s, mine, w, laid);
      std::lock_guard<std::mutex> l(m_);
      --held_;
      if (find()) s.open = -1, sheets_[at] = std::move(s), version_[at] = ++stamp_;
      else mine.insert(mine.end(), laid.begin(), laid.end());
      pool_.insert(pool_.end(), mine.begin(), mine.end());
      return;
    }
    std::vector<int> off, laid;
    std::vector<Item> before;
    if (s.open < 0) before = s.it;
    if (const double what = uniform(w.r, 0, 1); !mine.empty() && what < 0.15) {
      const int id = mine[w.r() % mine.size()];
      if (press(s, id, w)) laid.push_back(id);
    } else if ((!mine.empty() && what < 0.18) || s.it.empty()) {
      fill(s, mine, w, nullptr, 3, uniform(w.r, 0, bench_.habit.dearness), laid);
    } else {
      // A spot, rather a loose one, and the parts nearest to it.
      bench_.draw(s, w, bench_.whole());
      float x = 0, y = 0, room = -1e9f;
      const float lo = static_cast<float>(bench_.margin);
      for (std::size_t q = 1 + w.r() % 6; q-- > 0;) {
        const float u = static_cast<float>(uniform(w.r, lo, s.w - lo)), v = static_cast<float>(uniform(w.r, lo, bench_.H - lo));
        if (const float d = bench_.freeAt(s, u, v); d > room) room = d, x = u, y = v;
      }
      std::vector<std::pair<double, std::size_t>> by;
      for (std::size_t i = 0; i < s.it.size(); ++i) {
        const Item& t = s.it[i];
        double d = 1e300;
        for (const Shape::Disc& q : bench_.shape(t).disc) d = std::min(d, std::hypot(t.p.x + t.p.c * q.x - t.p.s * q.y - x, t.p.y + t.p.s * q.x + t.p.c * q.y - y) - q.r);
        by.push_back({d, i});
      }
      std::sort(by.begin(), by.end());
      by.resize(std::min<std::size_t>(by.size(), 1 + w.r() % static_cast<std::size_t>(bench_.habit.off)));
      float box[4] = {1e9f, 1e9f, -1e9f, -1e9f};
      std::vector<char> gone(s.it.size(), 0);
      for (const auto& [d, i] : by) {
        const float u = static_cast<float>(s.it[i].p.x), v = static_cast<float>(s.it[i].p.y);
        gone[i] = 1;
        off.push_back(s.it[i].piece);
        box[0] = std::min(box[0], u - 120), box[1] = std::min(box[1], v - 120), box[2] = std::max(box[2], u + 120), box[3] = std::max(box[3], v + 120);
      }
      std::vector<Item> rest;
      for (std::size_t i = 0; i < s.it.size(); ++i)
        if (!gone[i]) rest.push_back(s.it[i]);
      s.it.swap(rest);
      std::vector<int> list = off;
      list.insert(list.end(), mine.begin(), mine.end());
      fill(s, list, w, box, 4, uniform(w.r, 0, bench_.habit.dearness), laid);
    }
    double gain = worth(laid) - worth(off), open = -1;
    bool good = !(laid.empty() && off.empty());
    if (good && gain >= -3 * std::max(heat, 0.1) * all_.usual) {
      // Besides more on the sheet, less outline without a neighbour counts.
      if (s.open < 0) s.open = bench_.gather(before, s.w, w, 0);
      std::vector<Item> it = s.it;
      bench_.gather(it, s.w, w, 2);
      if (bench_.clear(it, s.w, w, false, 30)) s.it.swap(it);
      open = bench_.gather(s.it, s.w, w, 0);
      gain += 5 * (s.open - open);
    }
    good = good && (gain >= 0 || gain >= heat * all_.usual * std::log(std::max(1e-12, uniform(w.r, 0, 1)))) && bench_.clear(s.it, s.w, w, true, 10);
    std::lock_guard<std::mutex> l(m_);
    if (!find() || !good) return;
    // Another thread may have used a part that waited.
    for (int id : laid)
      if (!has(off, id) && !has(pool_, id)) return;
    for (int id : laid)
      if (!has(off, id)) std::erase(pool_, id);
    for (int id : off)
      if (!has(laid, id)) pool_.push_back(id);
    s.open = open;
    sheets_[at] = std::move(s), version_[at] = ++stamp_;
  }

  void keep() {
    if (const double v = all_.score(sheets_); v < best_.score - 1e-9) {
      best_.sheets = sheets_, best_.score = v;
      if (heard) heard(best_);
    }
  }
  void takeApart(std::size_t k) {
    for (const Item& t : sheets_[k].it) pool_.push_back(t.piece);
    drop(k);
  }
  // The one with least on it, but rather none with a part that needs most of a sheet anyway.
  std::size_t poorest(bool narrowFirst) const {
    auto rank = [&](const Sheet& s) { return narrowFirst && s.w < bench_.W - 1 ? -1.0 : worth(s) + (giantOn(s) ? 1e300 : 0); };
    std::size_t k = 0;
    for (std::size_t i = 1; i < sheets_.size(); ++i)
      if (rank(sheets_[i]) < rank(sheets_[k])) k = i;
    return k;
  }

  // Many parts wait, so that every spot has a wide choice, and the sheets get as much on them as they can.
  // In good time the sheets for the rest are opened again, one by one.
  void improve(bool anySheet) {
    const double span = until_ - from_, openFrom = from_ + 0.4 * span, openTo = from_ + 0.6 * span;
    auto onOne = [&] {
      double a = 0, n = 0;
      for (const Sheet& s : sheets_)
        if (!s.it.empty()) a += worth(s), ++n;
      return a / std::max(1.0, n);
    };
    auto apart = [&](Rng& r) { takeApart(anySheet && r() % 3 ? r() % sheets_.size() : poorest(false)); };
    const double usual = onOne() * static_cast<double>(sheets_.size()) / std::max(1.0, static_cast<double>(sheets_.size()) - 1.5), wait = bench_.habit.wait;
    while (sheets_.size() > 1 && worth(pool_) < wait * usual) apart(works_[0].r);
    int wanted = -1, opened = 0;
    heat_ = 0.05;
    together([&](std::size_t me) {
      while (!all_.over(openTo)) {
        move(works_[me], false);
        if (me) continue;
        if (idle) idle();
        std::lock_guard<std::mutex> l(m_);
        const double t = all_.now(), waits = worth(pool_) / std::max(onOne(), 1e-9);
        heat_ = 0.05 * std::max(0.02, 1 - (t - from_) / (openTo - from_));
        if (t < openFrom && sheets_.size() > 1 && waits < wait - 0.6) apart(works_[0].r);
        if (t < openFrom) continue;
        if (wanted < 0) wanted = std::max(1, static_cast<int>(std::ceil(waits - 0.02)));
        if (opened < wanted && t >= openFrom + (openTo - openFrom) * opened / wanted) ++opened, blank();
      }
    });
  }

  // Everything finds its place; then the last sheet is made shorter and shorter, or done without.
  void finish() {
    const double span = until_ - from_;
    double step = 0.04;
    bool whole = false, without = false, triedWithout = false;
    std::vector<Sheet> good;
    heat_ = 0.03;
    while (!all_.over(until_)) {
      if (whole) {
        if (sheets_.empty()) break;
        lastToEnd();
        Sheet& s = sheets_.back();
        const double to = bench_.reach(s) - step * bench_.W;
        without = to < 0.3 * bench_.W && !triedWithout;
        if (without || to < 0.1 * bench_.W) {
          triedWithout = true;
          takeApart(sheets_.size() - 1);
          if (sheets_.empty()) break;
        } else {
          narrow(s, to);
          version_.back() = ++stamp_;
        }
      } else if (!pool_.empty() && all_.now() > from_ + 0.63 * span) {
        blank();
      }
      const double at = all_.now(), allow = whole ? std::max(0.02 * span, 0.05 * span * (without ? 5 : 1)) : 0.05 * span, end = std::min(until_, at + allow);
      together([&](std::size_t me) {
        while (!all_.over(end)) {
          {
            std::lock_guard<std::mutex> l(m_);
            if (pool_.empty() && !held_) return;
          }
          move(works_[me], true);
          if (!me && idle) idle();
        }
      });
      if (pool_.empty()) {
        keep();
        good = sheets_;
        if (whole && all_.now() - at < 0.25 * allow) step = std::min(0.08, step * 1.5);
        whole = true;
      } else if (whole) {
        sheets_ = good;
        pool_.clear(), version_.clear(), name_.clear();
        busy_.assign(sheets_.size(), 0);
        for (std::size_t i = 0; i < sheets_.size(); ++i) version_.push_back(++stamp_), name_.push_back(++stamp_);
        if (!without) step = std::max(0.0015, step * 0.4);
      }
    }
  }
  void lastToEnd() {
    const std::size_t k = poorest(true);
    std::swap(sheets_[k], sheets_.back()), std::swap(version_[k], version_.back()), std::swap(name_[k], name_.back());
  }
  // Pushes what is on it together on a shorter sheet; what cannot be cleared goes back to the pool.
  void narrow(Sheet& s, double to) {
    s.w = to, s.open = -1;
    const double edge = to - bench_.margin;
    while (!s.it.empty()) {
      std::vector<Item> it = s.it;
      for (Item& t : it)
        if (t.x1 > edge) t.p.x -= t.x1 - edge, bench_.bound(t);
      if (bench_.clear(it, to, works_[0], false, 40) && bench_.clear(it, to, works_[0], true, 10)) {
        s.it.swap(it);
        return;
      }
      const auto far = std::max_element(s.it.begin(), s.it.end(), [](const Item& a, const Item& b) { return a.x1 < b.x1; });
      pool_.push_back(far->piece);
      s.it.erase(far);
    }
  }
};

double netOf(const Poly& p) {
  double a = 0;
  for (std::size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
  return std::abs(a) / 2;
}
Stock sheetOf(const Options& o) { return o.stock.empty() ? Stock{o.width, o.height, 0, 0} : o.stock[0]; }

}  // namespace

bool curvesTake(const std::vector<Part>& parts, const Options& o) {
  if (o.stock.size() > 1) return false;
  const Stock sheet = sheetOf(o);
  const double w = sheet.width - 2 * std::max(0.0, o.margin), h = sheet.height - 2 * std::max(0.0, o.margin);
  if (w <= 0 || h <= 0 || o.gap < 0) return false;
  double least = 1e300, hole = 0;
  int pieces = 0;
  for (const Part& p : parts) {
    if (p.quantity <= 0) continue;
    if (p.outline.size() < 3 || !p.angles.empty() || p.mayMirror || p.priority != parts[0].priority) return false;
    const double a = netOf(p.outline);
    if (a < 1e-6 * w * h) return false;
    least = std::min(least, a);
    for (const Poly& q : p.holes) hole = std::max(hole, netOf(q));
    pieces += p.quantity;
  }
  return pieces >= 2 && !(o.partInPart && hole > least);
}

Mode curvesKind(const std::vector<Part>& parts) {
  double strips = 0, all = 0;
  for (const Part& p : parts) {
    if (p.quantity <= 0 || p.outline.size() < 3) continue;
    double around = 0, far = 0;
    for (std::size_t i = 0; i < p.outline.size(); ++i) {
      const V a = p.outline[i], b = p.outline[(i + 1) % p.outline.size()];
      around += std::hypot(b.x - a.x, b.y - a.y);
      far = std::max(far, std::hypot(a.x - p.outline[0].x, a.y - p.outline[0].y));
    }
    const double a = netOf(p.outline) * p.quantity;
    all += a;
    // A strip is at least seven times as long as it is wide, measured along it.
    if (const double wide = 2 * a / p.quantity / std::max(around, 1e-300); around / 2 > 7 * wide) strips += a;
  }
  return strips > 0.6 * all ? Mode::Ribbons : Mode::Surfaces;
}

Result nestCurves(const std::vector<Part>& parts, const Options& o, Mode mode, Result (*general)(const std::vector<Part>&, const Options&)) {
  Shared all;
  all.stop = o.stop;
  const int threads = std::clamp(o.threads > 0 ? o.threads : static_cast<int>(std::thread::hardware_concurrency()), 1, 32);
  const Stock sheet = sheetOf(o);
  const double scale = sheet.height >= 900 && sheet.height <= 3000 ? 1 : kUsualHeight / sheet.height;
  Bench& bench = all.bench;
  bench.W = sheet.width * scale, bench.H = sheet.height * scale, bench.gap = o.gap * scale, bench.margin = std::max(0.0, o.margin) * scale;
  bench.habit = mode == Mode::Ribbons ? kRibbons : kSurfaces;
  bench.setUp();
  auto tellProgress = [&] {
    if (o.progress) o.progress(o.seconds > 0 ? std::min(1.0, all.now() / o.seconds) : 1.0);
  };

  // A whole layout to begin from.
  Options q = o;
  q.mode = Mode::General;
  q.seconds = std::max(0.1 * o.seconds, std::min(o.seconds, 5.0));
  if (o.progress) q.progress = [&](double done) { o.progress(done * q.seconds / std::max(o.seconds, 1e-9)); };
  Result begin = general(parts, q);
  if (all.over(o.seconds) || begin.sheets.empty()) return begin;
  // What has no place although there are sheets left fits none. With too few sheets there is nothing to gain
  // here, as this search only takes a sheet less when everything lies.
  const bool full = sheet.quantity > 0 && static_cast<int>(begin.sheets.size()) >= sheet.quantity;
  if (begin.placements.size() < 2 || (begin.missing() && full)) {
    q = o;
    q.mode = Mode::General;
    q.seconds = std::max(0.1, o.seconds - all.now());
    Result r = general(parts, q);
    return r.missing() <= begin.missing() ? r : begin;
  }

  bench.shapes.resize(parts.size());
  std::vector<std::vector<int>> pieces(parts.size());
  std::vector<int> count(parts.size(), 0);
  for (const Placement& p : begin.placements) ++count[static_cast<std::size_t>(p.part)];
  for (std::size_t p = 0; p < parts.size(); ++p)
    for (int i = 0; i < count[p]; ++i) pieces[p].push_back(static_cast<int>(all.shapeOf.size())), all.shapeOf.push_back(static_cast<int>(p));
  {
    std::atomic<std::size_t> next{0};
    auto make = [&](std::size_t) {
      for (std::size_t i; (i = next++) < parts.size();)
        if (count[i] > 0) bench.shapes[i] = shapeOf(parts[i], scale), bench.fit(bench.shapes[i]);
    };
    onThreads(static_cast<std::size_t>(threads), make);
  }
  for (int p : all.shapeOf) {
    const Shape& s = bench.shapes[static_cast<std::size_t>(p)];
    all.worth.push_back(s.area + 0.24 * (s.hullArea - s.area));
  }
  auto mean = [&] { return std::accumulate(all.worth.begin(), all.worth.end(), 0.0) / static_cast<double>(all.worth.size()); };
  all.usual = mean();
  if (bench.habit.power != 0)
    for (double& v : all.worth) v *= std::pow(v / all.usual, bench.habit.power);
  all.usual = mean();

  // Places are kept for the part's middle here, and for its own zero in a Result.
  Layout best;
  best.sheets.resize(begin.sheets.size());
  for (Sheet& s : best.sheets) s.w = bench.W;
  std::vector<std::vector<int>> left = pieces;
  for (const Placement& p : begin.placements) {
    const std::size_t at = static_cast<std::size_t>(p.part);
    if (p.mirrored || p.sheet < 0 || static_cast<std::size_t>(p.sheet) >= best.sheets.size() || left[at].empty()) return begin;
    const V m = p.apply(bench.shapes[at].mid);
    Item t;
    t.piece = left[at].back(), t.shape = p.part;
    left[at].pop_back();
    t.p.x = m.x * scale, t.p.y = m.y * scale;
    t.p.turn(p.angle);
    bench.bound(t);
    best.sheets[static_cast<std::size_t>(p.sheet)].it.push_back(t);
  }
  {
    Work w;
    for (Sheet& s : best.sheets)                // the general search keeps other small margins
      if (std::vector<Item> it = s.it; bench.clear(it, s.w, w, false, 60) && bench.clear(it, s.w, w, true, 20)) s.it.swap(it);
  }
  best.score = all.score(best.sheets);

  auto resultOf = [&](const Layout& l) {
    Result r;
    std::vector<const Sheet*> order;
    for (const Sheet& s : l.sheets)
      if (!s.it.empty()) order.push_back(&s);
    std::stable_sort(order.begin(), order.end(), [&](const Sheet* a, const Sheet* b) { return bench.reach(*a) > bench.reach(*b); });
    std::vector<int> copies(parts.size(), 0);
    double area = 0, used = 0;
    for (std::size_t i = 0; i < order.size(); ++i) {
      SheetUse u;
      u.width = sheet.width, u.height = sheet.height, u.length = bench.reach(*order[i]) / scale;
      for (const Item& t : order[i]->it) {
        Placement p;
        p.part = t.shape, p.copy = copies[static_cast<std::size_t>(t.shape)]++, p.sheet = static_cast<int>(i), p.angle = t.p.a;
        const V m = bench.shape(t).mid;
        const double c = std::cos(t.p.a), s = std::sin(t.p.a);
        p.x = t.p.x / scale - (c * m.x - s * m.y), p.y = t.p.y / scale - (s * m.x + c * m.y);
        r.placements.push_back(p);
        ++u.parts, u.partArea += netArea(parts[static_cast<std::size_t>(t.shape)]);
      }
      u.usage = u.partArea / (u.width * u.height);
      area += u.partArea, used += (i + 1 < order.size() ? u.width : u.length) * u.height;
      r.sheets.push_back(u);
    }
    for (std::size_t p = 0; p < parts.size(); ++p) r.unplaced.push_back(std::max(0, parts[p].quantity) - copies[p]);
    r.usage = used > 0 ? area / used : 0;
    return r;
  };

  // Each search goes on from the best so far, with other sheets taken apart. On few sheets the threads
  // would be in each other's way, so there every thread searches by itself.
  std::mutex m;
  double told = best.score;
  auto tellBetter = [&](const Layout& l) {      // on the calling thread
    if (!o.better || l.score >= told - 1e-9) return;
    told = l.score;
    o.better(resultOf(l));
  };
  const bool alone = threads > 1 && best.score < 1.5 * threads;
  const int searches = alone ? threads : 1;
  const double each = o.seconds * (alone ? 1 : threads) / std::max(1.0, best.score);        // seconds of work for a sheet
  const int rounds = mode == Mode::Ribbons ? std::clamp(static_cast<int>(each / 200), 1, 4) : std::clamp(static_cast<int>(each / (alone ? 15 : 60)), 1, 8);
  auto work = [&](std::size_t who) {
    for (int round = 0; round < rounds && !all.over(o.seconds); ++round) {
      const double from = all.now(), until = from + (o.seconds - from) / (rounds - round);
      Search s(all, alone ? 1 : threads, o.seed * 1000 + static_cast<std::uint64_t>(round) * 64 + static_cast<std::uint64_t>(who), from, until);
      Layout first;
      {
        std::lock_guard<std::mutex> l(m);
        first = best;
      }
      if (!who) {
        tellBetter(first);
        s.idle = tellProgress;
        s.heard = tellBetter;
      }
      Layout got = s.run(first, round > 0);
      std::lock_guard<std::mutex> l(m);
      if (got.score < best.score - 1e-9) best = std::move(got);
    }
  };
  onThreads(static_cast<std::size_t>(searches), work, &all.failed);
  tellBetter(best);
  return resultOf(best);
}

}  // namespace ak::nest
