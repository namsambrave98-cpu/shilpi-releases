// See akriti/nesting.hpp. Built with -fno-math-errno so the overlap sums use the processor's vector unit.
// The separation and shrinking follow sparrow (MIT, (c) 2025
// Jeroen Gardeyn, KU Leuven); the collision tests, holes, sheets and threading are our own.
#include <akriti/nesting.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstdlib>
static double E(const char* n, double d) { const char* v = std::getenv(n); return v ? std::atof(v) : d; }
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

// The turn that lays a shape's long axis along the sheet, the same way round for shapes alike.
static double canonical(const Shape& s, std::vector<double>* desc) {
  double A=0,cx=0,cy=0;
  std::size_t n=0; while (n < s.v.size()) { if (s.next[n] == 0) break; ++n; } ++n;
  for (std::size_t i=0;i<n;++i){V a=s.v[i],b=s.v[s.next[i]];double c=a.x*b.y-b.x*a.y;A+=c;cx+=(a.x+b.x)*c;cy+=(a.y+b.y)*c;}
  A/=2; cx/=6*A; cy/=6*A;
  double xx=0,yy=0,xy=0;
  for (std::size_t i=0;i<n;++i){V a{s.v[i].x-cx,s.v[i].y-cy},b{s.v[s.next[i]].x-cx,s.v[s.next[i]].y-cy};double c=a.x*b.y-b.x*a.y;
    xx+=(a.x*a.x+a.x*b.x+b.x*b.x)*c; yy+=(a.y*a.y+a.y*b.y+b.y*b.y)*c; xy+=(a.x*b.y+2*a.x*a.y+2*b.x*b.y+b.x*a.y)*c;}
  xx/=12; yy/=12; xy/=24;
  double th = 0.5*std::atan2(2*xy, xx-yy);
  // rotate by -th, then pick the half turn
  auto box=[&](double r){ Box b; for (std::size_t i=0;i<n;++i){V p=s.v[i]; b.add({std::cos(r)*p.x-std::sin(r)*p.y, std::sin(r)*p.x+std::cos(r)*p.y});} return b; };
  double turn=-th; Box b=box(turn);
  double mx=std::cos(turn)*cx-std::sin(turn)*cy, my=std::sin(turn)*cx+std::cos(turn)*cy;
  double offy = my-(b.y0+b.y1)/2, offx = mx-(b.x0+b.x1)/2;
  bool flip = std::abs(offy) > 0.02*(b.y1-b.y0) ? offy < 0 : offx < 0;
  if (flip) turn += kPi;
  if (desc) { b=box(turn); Box bb=b; 
    desc->clear(); desc->push_back(bb.w()); desc->push_back(bb.h()*2); 
    // how the strip bends: mean height of the outline in eight slices along it
    double sum[8]={0}; int cnt[8]={0};
    for (std::size_t i=0;i<n;++i){V a=s.v[i],q=s.v[s.next[i]]; for(int k=0;k<8;++k){ V p{a.x+(q.x-a.x)*(k+0.5)/8, a.y+(q.y-a.y)*(k+0.5)/8}; V r{std::cos(turn)*p.x-std::sin(turn)*p.y, std::sin(turn)*p.x+std::cos(turn)*p.y}; int sl=std::min(7,std::max(0,int((r.x-bb.x0)/std::max(1e-9,bb.w())*8))); sum[sl]+=r.y-(bb.y0+bb.y1)/2; cnt[sl]++; }}
    for(int k=0;k<8;++k) desc->push_back(cnt[k]? 1.5*sum[k]/cnt[k] : 0);
  }
  return turn;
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
  double cx = 0;                                // where its weight is, from the left of its bounds
  std::vector<std::pair<int, std::pair<int, int>>> ring;   // row, first, length: the squares just round it
  int ringSize = 0;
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
  double sum=0,n=0;
  for (int j = 0; j < out.h; ++j) for (int r=out.first[j]; r<out.first[j+1]; ++r) { auto [a,len]=out.run[r]; sum += len*(a+len/2.0); n+=len; }
  out.cx = n>0 ? sum/n*c : 0;
  const int R = static_cast<int>(E("RING",1));
  for (int j = -R; j < out.h+R; ++j) {
    std::vector<std::pair<int,int>> grown, own;
    for (int q=j-R;q<=j+R;++q) if(q>=0&&q<out.h) for (int r=out.first[q]; r<out.first[q+1]; ++r) { auto [a,len]=out.run[r]; grown.push_back({a-R,a+len+R}); }
    if (j>=0&&j<out.h) for (int r=out.first[j]; r<out.first[j+1]; ++r) { auto [a,len]=out.run[r]; own.push_back({a,a+len}); }
    std::sort(grown.begin(),grown.end());
    for (std::size_t i=0;i<grown.size();) { int a=grown[i].first,b=grown[i].second; for(++i;i<grown.size()&&grown[i].first<=b;++i) b=std::max(b,grown[i].second);
      int at=a; for (auto& o:own) { if (o.second<=at||o.first>=b) continue; if (o.first>at) out.ring.push_back({j,{at,o.first-at}}), out.ringSize+=o.first-at; at=o.second; }
      if (b>at) out.ring.push_back({j,{at,b-at}}), out.ringSize+=b-at; }
  }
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
  double contact(const Picture& p, int x, int y) const {
    long hit = 0;
    for (const auto& [j, span] : p.ring) {
      const int row_ = y + j; int a = x + span.first, len = span.second;
      if (row_ < 0 || row_ >= h) { hit += static_cast<long>(len*E("WALL",1.0)); continue; }
      if (a < 0) { int out = std::min(len, -a); hit += static_cast<long>(out*E("WALL",1.0)); a += out; len -= out; }
      if (a + len > w) { int out = std::min(len, a + len - w); hit += static_cast<long>(out*E("WALL",1.0)); len -= out; }
      const std::uint64_t* r = row(0, row_);
      while (len > 0) { const int n = std::min(len, 64 - a % 64); const std::uint64_t m = (n == 64 ? ~0ULL : ((1ULL << n) - 1)) << (a % 64); hit += std::popcount(r[a / 64] & m); a += n; len -= n; }
    }
    return p.ringSize ? static_cast<double>(hit) / p.ringSize : 0;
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

class Solver {
 public:
  Solver(const std::vector<Part>& parts, const Options& o) : parts_(parts), opt_(o) {
    double tol = o.tolerance >= 0 ? o.tolerance : std::min(0.15, o.gap * 0.1);
    gap_ = std::max(o.gap + 2 * tol, 1e-7);
    margin_ = std::max(o.margin, 0.0) + tol;
    for (const Part& p : parts_) shapes_.push_back(p.outline.size() >= 3 ? makeShape(p, o.partInPart, tol) : Shape{});
    strip_ = o.width <= 0;
    start_ = Clock::now();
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
      const int na = static_cast<int>(E("ANG",24)); for (int k = 0; k < na; ++k) as.push_back(k * 2 * kPi / na);
      for (double a : sh.square) as.push_back(a);
      if (E("CANON",0) > 0) { as.clear(); const double t = canonical(sh, nullptr); const double d = E("DELTA",2.5)*kPi/180; const int nd = static_cast<int>(E("ND",2));
        for (int q = 0; q < static_cast<int>(E("QUARTERS",4)); ++q) for (int k=-nd;k<=nd;++k) as.push_back(t + q*(E("QUARTERS",4)==2?kPi:kPi/2) + k*d);
        const int extra = static_cast<int>(E("EXTRA",0)); for (int k=0;k<extra;++k) as.push_back(t + k*2*kPi/extra); }
    }
    for (int m = 0; m <= (parts_[part].mayMirror ? 1 : 0); ++m)
      for (double a : as) {
        Picture p = picture(sh, a, m != 0, cell);
        if (p.box.w() <= in.w() && p.box.h() <= in.h()) out.push_back(std::move(p));
      }
    return out;
  };
  std::vector<double> turnOf_(parts_.size(), 1e9);
  auto turnFor = [&](int p) { if (turnOf_[p] > 1e8) turnOf_[p] = canonical(shapes_[p], nullptr); return turnOf_[p]; };
  std::vector<Picture> extra;
  auto tryOn = [&](Sheet& s, int part, int copy) {
    const auto& base = picturesOf(part);
    std::vector<const Picture*> pics;
    for (const auto& p : base) pics.push_back(&p);
    extra.clear();
    const int follow = static_cast<int>(E("FOLLOW",0));
    for (int k = 0; k < follow && k < static_cast<int>(s.state.n()); ++k) {
      const Item& o = s.state.it[s.state.n() - 1 - k];
      const double a = o.t.a - turnFor(o.part) + turnFor(part);
      for (double d : {0.0, -2.0, 2.0}) {
        Picture p = picture(shapes_[part], a + d * kPi / 180, false, cell);
        if (p.box.w() <= in.w() && p.box.h() <= in.h()) extra.push_back(std::move(p));
      }
    }
    for (const auto& p : extra) pics.push_back(&p);
    double best = 1e300;
    const Picture* chosen = nullptr;
    int bx = 0, by = 0;
    const double lambda = E("LAMBDA",0);
    const int ystep = static_cast<int>(E("YSTEP",1)), cm = static_cast<int>(E("CENTROID",0));
    for (const Picture* pp : pics) {
      const Picture& p = *pp;
      const int mx = static_cast<int>(std::floor((in.w() - p.box.w()) / cell)), my = static_cast<int>(std::floor((in.h() - p.box.h()) / cell));
      if (mx < 0 || my < 0) continue;
      const double off = cm ? p.cx : p.box.w();
      for (int yy = 0; yy <= my + ystep - 1; yy += ystep) {
        const int y = std::min(yy, my);
        const double up = y * cell + p.box.h() / 2;
        int limit = mx + 1;
        if (chosen) limit = std::min(limit, static_cast<int>(std::ceil((best + lambda - up * 0.1 - off) / cell)));
        if (limit <= 0) continue;
        const int x = s.grid.firstFree(p, y, limit, scratch);
        if (x < 0) continue;
        double v = x * cell + off + up * 0.1;
        if (lambda > 0 && v - lambda < best) v -= lambda * s.grid.contact(p, x, y);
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
static std::vector<double> g_boost;
std::vector<State> Solver::bestArrangement(const std::vector<std::pair<int, int>>& todo, std::vector<std::pair<int, int>>& left, Clock::time_point until) {
  const double cell = E("CELL",4);
  std::vector<State> best;
  double bestScore = 1e300;
  std::mutex m;
  std::atomic<int> nextTry{0};
  const std::uint64_t seed = rng_();
  pool_->run([&](int w) {
    for (;;) {
      const int k = nextTry++;
      // The first ones always run through; further ones only while there is time.
      if (k >= static_cast<int>(E("WHEEL",1))) return;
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
      if (E("CHAIN",0) > 1) {
        const int N = 32;
        struct D { double w; std::vector<double> y, t; };
        std::vector<D> ds(parts_.size());
        for (std::size_t p=0;p<parts_.size();++p) {
          const Shape& sh = shapes_[p]; const double turn = canonical(sh, nullptr);
          Geo g; put(sh, {0,0,turn,false}, g);
          D& d = ds[p]; d.w = g.box.w(); d.y.assign(N,0); d.t.assign(N,0); double mean=0;
          for (int k=0;k<N;++k) { const double x = g.box.x0 + (k+0.5)*g.box.w()/N; std::vector<double> ys;
            for (std::size_t i=0;i<g.v.size();++i){V a=g.v[i],b=g.v[sh.next[i]]; if((a.x>x)!=(b.x>x)) ys.push_back(a.y+(x-a.x)*(b.y-a.y)/(b.x-a.x));}
            std::sort(ys.begin(),ys.end()); double tot=0,sum=0; for(std::size_t i=0;i+1<ys.size();i+=2){const double l=ys[i+1]-ys[i]; tot+=l; sum+=l*(ys[i]+ys[i+1])/2;}
            d.y[k]=tot>0?sum/tot:(k?d.y[k-1]:0); d.t[k]=tot; mean+=d.y[k]; }
          for (double& v : d.y) v -= mean/N;
        }
        auto dist = [&](int a, int b) { const D& A=ds[a]; const D& B=ds[b]; double best=1e300;
          for (int f=0; f<2; ++f) { double sy=0, st=0; for(int k=0;k<N;++k){ const double by = f? -B.y[N-1-k] : B.y[k], bt = f? B.t[N-1-k] : B.t[k]; sy+=(A.y[k]-by)*(A.y[k]-by); st+=(A.t[k]-bt)*(A.t[k]-bt);} best=std::min(best, std::sqrt(sy/N) + E("WT",0.3)*std::sqrt(st/N)); }
          return best + E("WL",0.15)*std::abs(A.w-B.w); };
        std::vector<std::pair<int,int>> rest = order, chain;
        while (!rest.empty()) {
          std::size_t at = 0;
          if (!chain.empty()) { double bd=1e300;
            for (std::size_t i=0;i<rest.size();++i){ const double d = dist(chain.back().first, rest[i].first) - E("BIG",0)*std::sqrt(shapes_[rest[i].first].netArea); if(d<bd) bd=d, at=i; } }
          chain.push_back(rest[at]); rest.erase(rest.begin()+static_cast<std::ptrdiff_t>(at));
        }
        order = chain;
        if (!g_boost.empty()) {   // chain position, pulled forward by the boost
          std::vector<std::pair<double,std::pair<int,int>>> keyed; for (std::size_t i=0;i<order.size();++i) keyed.push_back({i - g_boost[order[i].first]*E("PULL",200), order[i]});
          std::stable_sort(keyed.begin(),keyed.end(),[](auto&a,auto&b){return a.first<b.first;});
          for (std::size_t i=0;i<order.size();++i) order[i]=keyed[i].second;
        }
      } else if (E("CHAIN",0) > 0) {
        std::vector<std::vector<double>> ds(parts_.size());
        for (std::size_t p=0;p<parts_.size();++p) canonical(shapes_[p], &ds[p]);
        std::vector<std::pair<int,int>> rest = order, chain;
        while (!rest.empty()) {
          std::size_t at = 0;
          if (!chain.empty()) { double bd=1e300; const auto& a=ds[chain.back().first];
            for (std::size_t i=0;i<rest.size();++i){ const auto& b=ds[rest[i].first]; double d=0; for(std::size_t q=0;q<a.size();++q) d+=(a[q]-b[q])*(a[q]-b[q]); d=std::sqrt(d); d -= E("BIG",0)*std::sqrt(shapes_[rest[i].first].netArea); if(d<bd) bd=d, at=i; } }
          chain.push_back(rest[at]); rest.erase(rest.begin()+static_cast<std::ptrdiff_t>(at));
        }
        order = chain;
      }
      if (const char* f = std::getenv("ORDER")) {
        std::ifstream in(f); int i; std::vector<std::pair<int,int>> named; while (in >> i) named.push_back({i, 0}); order = named;
      }
      std::vector<std::pair<int, int>> out;
      auto sheets = arrange(order, how, cell, out);
      // Fewest parts left out, then fewest sheets, then the shortest last one.
      const double score = out.size() * 1e12 + sheets.size() * 1e7 + (sheets.empty() ? 0 : reach(sheets.back()));
      std::lock_guard<std::mutex> l(m);
      if (E("WHEEL",1) > 1) {
        // parts that ended on poorly filled sheets go earlier next time
        if (g_boost.size() != parts_.size()) g_boost.assign(parts_.size(), 0);
        double mean = 0; std::vector<double> fill(sheets.size(), 0);
        for (std::size_t i = 0; i < sheets.size(); ++i) { for (const Item& it : sheets[i].it) fill[i] += shapes_[it.part].netArea; fill[i] /= opt_.width * opt_.height; mean += fill[i] / sheets.size(); }
        for (std::size_t i = 0; i < sheets.size(); ++i) if (fill[i] < mean) for (const Item& it : sheets[i].it) g_boost[it.part] += E("STEPB",0.3);
      }
      if (std::getenv("NDEBUGNEST")) std::fprintf(stderr, "try %d how %d by %d: %zu sheets, last %.0f, at %.1fs\n", k, how, by, sheets.size(), sheets.empty() ? 0 : reach(sheets.back()),
                                                   std::chrono::duration<double>(Clock::now() - start_).count());
      if (score < bestScore) bestScore = score, best = std::move(sheets), left = out;
      if (w == 0) tellProgress();
    }
  });
  return best;
}

Result Solver::run() {
  Result out;
  out.unplaced.assign(parts_.size(), 0);
  int threads = opt_.threads > 0 ? opt_.threads : static_cast<int>(std::thread::hardware_concurrency());
  pool_ = std::make_unique<Pool>(std::clamp(threads, 1, 16));

  // Largest first.
  std::vector<std::pair<int, int>> todo;        // part, copy
  double sumLong = 0;
  for (std::size_t p = 0; p < parts_.size(); ++p) {
    if (parts_[p].outline.size() >= 3 && parts_[p].angles.empty()) findAngles(static_cast<int>(p));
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
    sheets = bestArrangement(todo, left, start_ + (stopAt_ - start_) * 4 / 10);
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
