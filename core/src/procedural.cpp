#include <akriti/procedural.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <sstream>
#include <thread>

namespace ak {

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---- seamless noise: every lattice wraps, so the image repeats without a line -----------------
std::uint32_t hash(std::uint32_t x, std::uint32_t y, std::uint32_t s) {
  std::uint32_t h = x * 374761393u + y * 668265263u + s * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  h *= 2654435761u;
  return h ^ (h >> 15);
}
double rnd(int x, int y, int seed) { return hash(std::uint32_t(x), std::uint32_t(y), std::uint32_t(seed)) / 4294967295.0; }
int wrap(int i, int n) {
  i %= n;
  return i < 0 ? i + n : i;
}
double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }
double lerp(double a, double b, double t) { return a + (b - a) * t; }

// 256 directions, looked up instead of worked out: the images are made while someone waits.
const std::array<float, 512>& directions() {
  static const std::array<float, 512> t = [] {
    std::array<float, 512> a{};
    for (int i = 0; i < 256; ++i) a[i * 2] = float(std::cos(i * kPi / 128)), a[i * 2 + 1] = float(std::sin(i * kPi / 128));
    return a;
  }();
  return t;
}
const std::array<float, 512>& kDirections = directions();

// Gradient noise, about -1..1. x and y in lattice steps, repeating every px, py steps.
double gnoise(double x, double y, int px, int py, int seed) {
  const int xi = int(std::floor(x)), yi = int(std::floor(y));
  const double xf = x - xi, yf = y - yi;
  const float* d = kDirections.data();
  const int x0 = wrap(xi, px), x1 = x0 + 1 == px ? 0 : x0 + 1, y0 = wrap(yi, py), y1 = y0 + 1 == py ? 0 : y0 + 1;
  auto g = [&](int ix, int iy, double dx, double dy) {
    const float* e = d + ((hash(std::uint32_t(ix), std::uint32_t(iy), std::uint32_t(seed)) >> 24) << 1);
    return e[0] * dx + e[1] * dy;
  };
  double u = fade(xf), v = fade(yf);
  return 1.5 * lerp(lerp(g(x0, y0, xf, yf), g(x1, y0, xf - 1, yf), u),
                    lerp(g(x0, y1, xf, yf - 1), g(x1, y1, xf - 1, yf - 1), u), v);
}
// Layers of noise, about -1..1. u, v in 0..1; fx, fy lattice steps across the image.
double fbm(double u, double v, int fx, int fy, int octaves, int seed, double gain = 0.5) {
  double s = 0, a = 1, n = 0;
  for (int i = 0; i < octaves; ++i) {
    s += a * gnoise(u * fx, v * fy, fx, fy, seed + i * 17);
    n += a;
    a *= gain;
    fx *= 2, fy *= 2;
  }
  return s / n;
}
double turbulence(double u, double v, int fx, int fy, int octaves, int seed) {
  double s = 0, a = 1, n = 0;
  for (int i = 0; i < octaves; ++i) {
    s += a * std::abs(gnoise(u * fx, v * fy, fx, fy, seed + i * 17));
    n += a;
    a *= 0.5;
    fx *= 2, fy *= 2;
  }
  return s / n;
}
// Cells around scattered points: distance to the nearest and second nearest, and the nearest one's number.
struct Cell {
  double d1 = 9, d2 = 9;
  int id = 0;
};
Cell cells(double u, double v, int nx, int ny, int seed, double jitter = 1.0) {
  Cell c;
  double x = u * nx, y = v * ny;
  int xi = int(std::floor(x)), yi = int(std::floor(y));
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      int cx = xi + dx, cy = yi + dy, wx = wrap(cx, nx), wy = wrap(cy, ny);
      double ox = cx + 0.5 + (rnd(wx, wy, seed) - 0.5) * jitter, oy = cy + 0.5 + (rnd(wx, wy, seed + 1) - 0.5) * jitter;
      double d = std::hypot(x - ox, y - oy);
      if (d < c.d1) c.d2 = c.d1, c.d1 = d, c.id = wy * nx + wx;
      else if (d < c.d2) c.d2 = d;
    }
  return c;
}
double sat(double x) { return std::clamp(x, 0.0, 1.0); }
double smooth(double a, double b, double x) {
  double t = sat((x - a) / (b - a));
  return t * t * (3 - 2 * t);
}

struct Px {
  double mix = 0;     // 0 colour a .. 1 colour b
  double height = 1;  // 0 low .. 1 high
  double rough = 0;   // -1 .. 1
  double tint = 0;    // -1 .. 1
};

// How many cells (or 1 for free patterns) one image holds.
void cellCount(TexturePattern p, int& nx, int& ny) {
  switch (p) {
    case TexturePattern::Brick: nx = 4, ny = 8; break;
    case TexturePattern::Tiles: nx = 4, ny = 4; break;
    case TexturePattern::Checker: nx = 2, ny = 2; break;
    case TexturePattern::Grid: nx = 4, ny = 4; break;
    case TexturePattern::Dots: nx = 4, ny = 4; break;
    default: nx = ny = 1;
  }
}
// Height of a free pattern's image for a width of 1.
double naturalAspect(TexturePattern p) {
  switch (p) {
    case TexturePattern::Wood: return 0.25;
    case TexturePattern::Brushed: return 0.5;
    case TexturePattern::Brick: return 75.0 / 230.0;
    default: return 1;
  }
}

Px wood(double u, double v) {
  // A plain-sawn board: the rings are cut at a slant, so they run as long arches (cathedrals)
  // near the middle and as straight lines toward the edges.
  double wander = 0.05 * fbm(u, v, 2, 2, 2, 11);
  double c = v - 0.5 + wander;
  double depth = 0.16 + 0.13 * gnoise(u * 2, 0.3, 2, 1, 21) + 0.03 * gnoise(u * 7, 0.7, 7, 1, 22);
  double r = std::sqrt(c * c + depth * depth) * 21 + 0.35 * fbm(u, v, 3, 12, 3, 31);
  // Seamless across v: the edges of the board meet their mirror image.
  double t = r - std::floor(r);
  int ring = int(std::floor(r));
  double late = std::pow(t, 2.4) * (1 - smooth(0.93, 1.0, t));  // slow darkening, sudden end
  double strength = 0.6 + 0.4 * rnd(ring, 3, 5);
  double fibre = 0.5 + 0.5 * fbm(u, v, 6, 220, 3, 41);
  double pores = smooth(0.42, 0.62, gnoise(u * 90, v * 420, 90, 420, 51)) * (0.35 + 0.65 * (1 - t));
  Px p;
  p.mix = sat(0.62 * late * strength + 0.30 * (fibre - 0.35) + 0.45 * pores);
  p.height = sat(1 - 0.75 * pores - 0.12 * late);
  p.rough = 0.35 * pores - 0.15 * late;
  p.tint = 0.5 * fbm(u, v, 2, 3, 3, 61);
  return p;
}
Px woodEnd(double u, double v) {
  double x = (u - 0.5) * 4, y = v + 0.6;   // the image is four times as wide as it is high
  double r = std::hypot(x, y) * 13 + 0.5 * fbm(u, v, 4, 2, 3, 71);
  double t = r - std::floor(r);
  double late = std::pow(t, 2.0) * (1 - smooth(0.92, 1.0, t));
  double ray = smooth(0.45, 0.7, gnoise(std::atan2(y, x) * 60, 0.5, 4096, 1, 81));
  double pores = smooth(0.4, 0.6, gnoise(u * 700, v * 175, 700, 175, 91));
  Px p;
  p.mix = sat(0.2 + 0.6 * late + 0.35 * pores - 0.15 * ray);
  p.height = sat(1 - 0.6 * pores);
  p.rough = 0.4;
  p.tint = -0.35;
  return p;
}
Px marble(double u, double v) {
  double wx = 0.10 * fbm(u, v, 3, 3, 4, 101), wy = 0.10 * fbm(u, v, 3, 3, 4, 131);
  double a = std::abs(fbm(u + wx, v + wy, 2, 2, 4, 151, 0.55)), b = std::abs(fbm(u - wy, v + wx, 4, 4, 4, 181, 0.55));
  double fade1 = smooth(-0.3, 0.35, fbm(u, v, 2, 2, 2, 201)), fade2 = smooth(-0.2, 0.4, fbm(u, v, 3, 3, 2, 211));
  double veins = std::exp(-a * 42) * fade1 + 0.5 * std::exp(-b * 60) * fade2;
  double cloud = 0.5 + 0.5 * fbm(u, v, 2, 2, 5, 221);
  Px p;
  p.mix = sat(veins * 0.9 + 0.22 * smooth(0.45, 0.8, cloud));
  p.height = 1 - 0.05 * veins;
  p.tint = 0.15 * fbm(u, v, 3, 3, 3, 231);
  return p;
}
Px brick(double u, double v, const TextureMap2D& t, double pu, double pv) {
  double x = u * 4, y = v * 8;
  int row = int(std::floor(y));
  if (row & 1) x += 0.5;
  int col = int(std::floor(x));
  double w = (x - col) * pu, h = (y - row) * pv, j = t.joint;  // mm inside the cell; joint on the left and at the bottom
  double edge = 1.2 * fbm(u, v, 40, 40, 3, 301);
  double d = std::min({w - j / 2, pu - j / 2 - w, h - j / 2, pv - j / 2 - h}) + edge;  // mm from the brick's edge
  double soft = std::max(0.8, pu * 4 / 1024);
  double in = smooth(-soft, soft, d);
  int id = wrap(col, 4) + 4 * row;
  double grit = fbm(u, v, 64, 64, 4, 311);
  Px p;
  p.mix = 1 - in;
  p.height = sat(lerp(0.25 + 0.1 * grit, 0.92 + 0.12 * grit, smooth(-soft, 3 + soft, d)));
  p.tint = in * (1.1 * (rnd(id, 0, 7) - 0.5) + 0.5 * grit) + (1 - in) * 0.3 * grit;
  p.rough = 0.1 * grit;
  return p;
}
Px concrete(double u, double v) {
  double cloud = fbm(u, v, 3, 3, 5, 401), fine = fbm(u, v, 40, 40, 4, 411);
  Cell c = cells(u, v, 22, 22, 421);
  double big = rnd(c.id, 1, 431) > 0.72 ? 1 - smooth(0.05, 0.05 + 0.10 * rnd(c.id, 2, 433), c.d1) : 0;
  Cell s = cells(u, v, 90, 90, 441);
  double little = rnd(s.id, 1, 443) > 0.7 ? 1 - smooth(0.1, 0.24, s.d1) : 0;
  double pore = std::max(big, 0.7 * little);
  Px p;
  p.mix = sat(0.42 + 0.55 * cloud + 0.18 * fine + 0.6 * pore);
  p.height = sat(0.85 + 0.12 * fine - 0.85 * pore);
  p.rough = 0.15 * cloud;
  p.tint = 0.15 * fine;
  return p;
}
Px tiles(double u, double v, const TextureMap2D& t, double pu, double pv) {
  double x = u * 4, y = v * 4;
  int ix = int(std::floor(x)), iy = int(std::floor(y));
  double w = (x - ix) * pu, h = (y - iy) * pv, j = t.joint / 2;
  double d = std::min({w - j, pu - j - w, h - j, pv - j - h});
  double px = pu * 4 / 1024;
  double in = t.joint > 0 ? smooth(-px * 0.6, px * 0.6, d) : 1;
  Px p;
  p.mix = 1 - in;
  p.height = lerp(0.3, 1, smooth(-px, 1.5 + px, d));
  p.rough = (1 - in) * 0.7;
  p.tint = in * 0.25 * (rnd(ix, iy, 501) - 0.5) + 0.04 * fbm(u, v, 8, 8, 3, 511);
  return p;
}
Px checker(double u, double v) {
  Px p;
  p.mix = ((u < 0.5) == (v < 0.5)) ? 0 : 1;
  return p;
}
Px brushed(double u, double v) {
  double s = 0.55 * fbm(u, v, 3, 340, 2, 601) + 0.45 * fbm(u, v, 9, 512, 1, 611);
  Px p;
  p.mix = sat(0.5 + 0.75 * s);
  p.height = sat(0.5 + 0.7 * s);
  p.rough = 0.45 * s;
  return p;
}
Px stone(double u, double v) {
  double big = fbm(u, v, 4, 4, 5, 701), fine = fbm(u, v, 60, 60, 4, 711);
  double streak = fbm(u, v, 3, 14, 4, 721);
  Px p;
  p.mix = sat(0.45 + 0.6 * big + 0.35 * streak + 0.25 * fine);
  p.height = sat(0.8 + 0.25 * fine + 0.1 * big);
  p.rough = 0.15 * fine;
  p.tint = 0.3 * big;
  return p;
}
Px fabric(double u, double v) {
  // Plain weave, 64 threads each way.
  const int n = 64;
  double x = u * n, y = v * n;
  int ix = int(std::floor(x)), iy = int(std::floor(y));
  double fx = x - ix - 0.5, fy = y - iy - 0.5;
  bool over = ((ix + iy) & 1) == 0;  // the thread along u is on top here
  double across = over ? fy : fx, along = over ? fx : fy;
  double round = std::sqrt(std::max(0.0, 1 - 4 * across * across * 0.95)), dip = std::cos(along * kPi);
  double yarn = over ? rnd(iy, 1, 801) : rnd(ix, 2, 802);
  double fluff = fbm(u, v, 256, 256, 2, 811);
  Px p;
  p.height = sat(round * (0.55 + 0.45 * dip) + 0.08 * fluff);
  p.mix = sat(1 - p.height * 0.85 + (over ? 0 : 0.12));
  p.tint = 0.5 * (yarn - 0.5) + 0.25 * fluff;
  return p;
}
Px granite(double u, double v) {
  Cell a = cells(u, v, 70, 70, 901), b = cells(u, v, 120, 120, 911);
  double ra = rnd(a.id, 1, 921), rb = rnd(b.id, 1, 931);
  double dark = ra > 0.62 ? 1 - smooth(0.25, 0.55, a.d1) : 0, light = rb > 0.8 ? 1 - smooth(0.2, 0.45, b.d1) : 0;
  Px p;
  p.mix = sat(0.25 + 0.75 * dark - 0.3 * light + 0.35 * fbm(u, v, 24, 24, 4, 941));
  p.height = 1;
  p.tint = 0.5 * light + 0.25 * fbm(u, v, 40, 40, 3, 951);
  return p;
}
Px noise(double u, double v) {
  Px p;
  p.mix = sat(0.5 + 0.8 * fbm(u, v, 4, 4, 6, 1001));
  p.height = p.mix;
  return p;
}
Px grid(double u, double v, const TextureMap2D& t, double pu, double pv) {
  double x = u * 4, y = v * 4;
  double w = (x - std::floor(x)) * pu, h = (y - std::floor(y)) * pv, j = t.joint / 2, px = pu * 4 / 1024;
  double d = std::min({w, pu - w, h, pv - h}) - j;
  Px p;
  p.mix = 1 - smooth(-px * 0.6, px * 0.6, d);
  p.height = 1 - p.mix;
  return p;
}
Px dots(double u, double v, const TextureMap2D& t, double pu, double pv) {
  // `joint` is the space between dots.
  double x = u * 4, y = v * 4;
  double w = (x - std::floor(x) - 0.5) * pu, h = (y - std::floor(y) - 0.5) * pv;
  double r = std::max(0.1, (std::min(pu, pv) - t.joint) / 2), px = pu * 4 / 1024, d = r - std::hypot(w, h);
  Px p;
  p.mix = smooth(-px * 0.7, px * 0.7, d);
  p.height = sat(d / r);
  return p;
}
Px gradient(double u, double) {
  Px p;
  p.mix = 1 - std::abs(2 * u - 1);  // there and back, so it repeats without a line
  p.height = p.mix;
  return p;
}
Px hatch(double u, double v, bool cross) {
  auto line = [](double t) { return 0.5 + 0.5 * std::cos(2 * kPi * t); };
  double a = line((u + v) * 16), b = cross ? line((u - v) * 16) : 0;
  Px p;
  p.mix = smooth(0.55, 0.8, std::max(a, b));
  p.height = 1 - std::max(a, b);
  return p;
}
Px leather(double u, double v) {
  double wx = 0.01 * fbm(u, v, 12, 12, 3, 1101), wy = 0.01 * fbm(u, v, 12, 12, 3, 1111);
  Cell c = cells(u + wx, v + wy, 48, 48, 1121);
  double crease = 1 - smooth(0.02, 0.28, c.d2 - c.d1);
  Px p;
  p.height = sat(0.95 - 0.8 * crease + 0.1 * fbm(u, v, 96, 96, 2, 1131));
  p.mix = sat(0.75 * crease + 0.15 * fbm(u, v, 5, 5, 4, 1141));
  p.rough = 0.4 * crease;
  p.tint = 0.3 * (rnd(c.id, 1, 1151) - 0.5);
  return p;
}
Px speckle(double u, double v) {
  Cell c = cells(u, v, 80, 80, 1201);
  double s = rnd(c.id, 1, 1211) > 0.45 ? 1 - smooth(0.12, 0.35, c.d1) : 0;
  Px p;
  p.mix = s;
  p.height = 0.3 + 0.7 * s;
  return p;
}
Px terrazzo(double u, double v) {
  double wx = 0.012 * fbm(u, v, 20, 20, 2, 1301), wy = 0.012 * fbm(u, v, 20, 20, 2, 1311);
  Cell big = cells(u + wx, v + wy, 14, 14, 1321), little = cells(u - wy, v + wx, 44, 44, 1331);
  double chipBig = rnd(big.id, 1, 1341) > 0.35 ? smooth(0.10, 0.13, big.d2 - big.d1) * (1 - smooth(0.42, 0.46, big.d1)) : 0;
  double chipSmall = rnd(little.id, 1, 1351) > 0.4 ? 1 - smooth(0.28, 0.34, little.d1) : 0;
  Px p;
  p.mix = std::max(chipBig * (0.45 + 0.55 * rnd(big.id, 2, 1361)), (1 - chipBig) * chipSmall * (0.4 + 0.6 * rnd(little.id, 2, 1371)));
  p.tint = 0.9 * (chipBig * (rnd(big.id, 3, 1381) - 0.5) + (1 - chipBig) * chipSmall * (rnd(little.id, 3, 1391) - 0.5));
  return p;
}
Px waves(double u, double v) {
  Px p;
  p.height = 0.5 + 0.5 * std::sin(2 * kPi * 8 * v);
  p.mix = 1 - p.height;
  (void)u;
  return p;
}
Px stucco(double u, double v) {
  double a = 1 - 2 * turbulence(u, v, 24, 24, 4, 1401), b = fbm(u, v, 6, 6, 3, 1411);
  Px p;
  p.height = sat(0.55 + 0.7 * (a - 0.45) + 0.2 * b);
  p.mix = sat(1 - p.height) * 0.8;
  p.rough = 0.1 * a;
  return p;
}

}  // namespace

bool patternHasCells(TexturePattern p) {
  int nx, ny;
  cellCount(p, nx, ny);
  return nx > 1;
}
bool patternHasGrain(TexturePattern p) { return p == TexturePattern::Wood || p == TexturePattern::Brushed; }

void repeatSize(const TextureMap2D& t, int pw, int ph, double& w, double& h) {
  double cw = t.width > 0 ? t.width : 100, ch = t.height;
  if (t.pattern == TexturePattern::Image) {
    if (ch <= 0) ch = pw > 0 ? cw * ph / pw : cw;
    w = cw, h = ch;
    return;
  }
  if (ch <= 0) ch = cw * naturalAspect(t.pattern);
  int nx, ny;
  cellCount(t.pattern, nx, ny);
  // Bricks and tiles: the size is the piece, and the joint comes on top. Lines and dots: centre to centre.
  double j = (t.pattern == TexturePattern::Brick || t.pattern == TexturePattern::Tiles) ? t.joint : 0;
  w = nx * (cw + j);
  h = ny * (ch + j);
}

void textureMatrix(const TextureMap2D& t, double rw, double rh, double m[6], double mmPerUnit) {
  // Turned about the corner, then moved: the picture's corner sits at (offsetU, offsetV).
  const double q = t.rotation * kPi / 180, c = std::cos(q), s = std::sin(q);
  const bool real = atRealSize(t);
  const double ku = t.repeatU / (real ? std::max(rw, 1e-6) : 1), kv = t.repeatV / (real ? std::max(rh, 1e-6) : 1);
  m[0] = c * ku, m[1] = s * ku, m[3] = -s * kv, m[4] = c * kv;
  m[2] = -(m[0] * t.offsetU + m[1] * t.offsetV);
  m[5] = -(m[3] * t.offsetU + m[4] * t.offsetV);
  if (real)
    for (int i : {0, 1, 3, 4}) m[i] *= mmPerUnit;
}

std::string patternKey(const TextureMap2D& t, int resolution) {
  std::ostringstream os;
  os << int(t.pattern) << ':' << resolution;
  if (patternHasCells(t.pattern) && t.pattern != TexturePattern::Checker) {
    double w, h;
    repeatSize(t, 0, 0, w, h);
    os << ':' << std::round(w * 100) << ':' << std::round(h * 100) << ':' << std::round(t.joint * 100);
  }
  return os.str();
}

PatternImage makePattern(const TextureMap2D& t, int res) {
  PatternImage im;
  res = std::clamp(res, 32, 4096);
  im.width = im.height = res;
  if (t.pattern == TexturePattern::Checker) im.width = im.height = std::min(res, 64);
  im.layers = t.pattern == TexturePattern::Wood ? 2 : 1;
  const int W = im.width, H = im.height;
  im.rgba.resize(std::size_t(W) * H * 4 * im.layers);
  double rw, rh;
  repeatSize(t, 0, 0, rw, rh);
  int nx, ny;
  cellCount(t.pattern, nx, ny);
  const double pu = rw / nx, pv = rh / ny;
  auto at = [&](double u, double v, int layer) -> Px {
    switch (t.pattern) {
      case TexturePattern::Wood: return layer ? woodEnd(u, v) : wood(u, v);
      case TexturePattern::Marble: return marble(u, v);
      case TexturePattern::Brick: return brick(u, v, t, pu, pv);
      case TexturePattern::Concrete: return concrete(u, v);
      case TexturePattern::Tiles: return tiles(u, v, t, pu, pv);
      case TexturePattern::Checker: return checker(u, v);
      case TexturePattern::Brushed: return brushed(u, v);
      case TexturePattern::Stone: return stone(u, v);
      case TexturePattern::Fabric: return fabric(u, v);
      case TexturePattern::Granite: return granite(u, v);
      case TexturePattern::Noise: return noise(u, v);
      case TexturePattern::Grid: return grid(u, v, t, pu, pv);
      case TexturePattern::Dots: return dots(u, v, t, pu, pv);
      case TexturePattern::Gradient: return gradient(u, v);
      case TexturePattern::Hatch: return hatch(u, v, false);
      case TexturePattern::CrossHatch: return hatch(u, v, true);
      case TexturePattern::Leather: return leather(u, v);
      case TexturePattern::Speckle: return speckle(u, v);
      case TexturePattern::Terrazzo: return terrazzo(u, v);
      case TexturePattern::Waves: return waves(u, v);
      case TexturePattern::Stucco: return stucco(u, v);
      default: return {};
    }
  };
  auto byte = [](double x) { return std::uint8_t(std::lround(sat(x) * 255)); };
  auto rows = [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      int layer = y / H, yy = y % H;
      std::uint8_t* o = &im.rgba[std::size_t(y) * W * 4];
      // The image's first row is the top, v = 1.
      double v = 1 - (yy + 0.5) / H;
      for (int x = 0; x < W; ++x, o += 4) {
        Px p = at((x + 0.5) / W, v, layer);
        o[0] = byte(p.mix), o[1] = byte(p.height), o[2] = byte(0.5 + 0.5 * p.rough), o[3] = byte(0.5 + 0.5 * p.tint);
      }
    }
  };
  const int total = H * im.layers;
  const int n = std::clamp(int(std::thread::hardware_concurrency()), 1, 12);
  if (n == 1 || total < 64) {
    rows(0, total);
  } else {
    std::vector<std::thread> pool;
    for (int i = 0; i < n; ++i) pool.emplace_back(rows, total * i / n, total * (i + 1) / n);
    for (auto& th : pool) th.join();
  }
  return im;
}

std::vector<std::uint8_t> colourPattern(const TextureMap2D& t, const PatternImage& p) {
  std::vector<std::uint8_t> out(std::size_t(p.width) * p.height * 3);
  const double ca[3] = {t.a.r / 255.0, t.a.g / 255.0, t.a.b / 255.0}, cb[3] = {t.b.r / 255.0, t.b.g / 255.0, t.b.b / 255.0};
  for (std::size_t i = 0, n = std::size_t(p.width) * p.height; i < n; ++i) {
    double m = p.rgba[i * 4] / 255.0, tint = 1 + 0.35 * (p.rgba[i * 4 + 3] / 127.5 - 1);
    if (t.invert) m = 1 - m;
    for (int c = 0; c < 3; ++c) {
      // Mixed in linear light, as the shader does.
      double x = lerp(std::pow(ca[c], 2.2), std::pow(cb[c], 2.2), m) * tint;
      out[i * 3 + c] = std::uint8_t(std::lround(std::pow(sat(x), 1 / 2.2) * 255));
    }
  }
  return out;
}

}  // namespace ak
