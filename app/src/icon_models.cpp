// The models behind the "Shaded shapes" icons. x runs to the lower right, y away to the upper right, z up; about -1..1.
#include "icon_art.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ak::app::art {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr Tone Old = Tone::Old, New = Tone::New, Cut = Tone::Cut;
double s(double a) { return std::sin(a); }
double c(double a) { return std::cos(a); }
V3 move(V3 p, double x, double y = 0, double z = 0) { return {p.x + x, p.y + y, p.z + z}; }

SurfaceLook look(Tone t, int nu = 10, int nv = 6, const char* edges = "0123", int iu = 0, int iv = 0) {
  SurfaceLook k;
  k.t = t, k.nu = nu, k.nv = nv, k.edges = edges, k.iu = iu, k.iv = iv;
  return k;
}
SurfaceLook dashed(Tone t, const char* edges = "0123") { SurfaceLook k = look(t, 10, 6, edges); k.dash = true; return k; }
Surface flat(double x0, double x1, double y0, double y1, double z = 0) { return [=](double u, double v) { return V3{x0 + (x1 - x0) * u, y0 + (y1 - y0) * v, z}; }; }
Curve at(Surface f, double v) { return [=](double t) { return f(t, v); }; }          // along the first direction
Curve over(Surface f, double u) { return [=](double t) { return f(u, t); }; }        // along the second
Surface shifted(Surface f, double x, double y = 0, double z = 0) { return [=](double u, double v) { return move(f(u, v), x, y, z); }; }

// Sheets that many tools work on.
V3 arch(double u, double v) { return {2 * u - 1, 1.3 * v - 0.65, 0.55 * s(kPi * (0.12 + 0.76 * u)) - 0.2}; }
V3 sheet(double u, double v) { return {2 * u - 1, 1.4 * v - 0.7, 0.42 * s(kPi * u)}; }
Surface hump(double z, double h) { return [=](double u, double v) { return V3{2 * u - 1, 1.3 * v - 0.65, z + h * s(kPi * u)}; }; }
double cutAt(double v) { return 0.52 + 0.10 * s(2 * kPi * v); }
V3 leftOf(double u, double v) { return sheet(cutAt(v) * u, v); }
V3 rightOf(double u, double v) { return sheet(cutAt(v) + (1 - cutAt(v)) * u, v); }
Curve cutLine(double x = 0) { return [=](double t) { return move(sheet(cutAt(t), t), x); }; }

// ---- solids ----

Model& box(Model& g, double x0, double x1, double y0, double y1, double z0, double z1, Tone t = Old, int cells = 0) {
  const SurfaceLook k = look(t, std::max(1, cells), std::max(1, cells), "0123", cells, cells);
  g.surf(flat(x0, x1, y0, y1, z1), k);
  g.surf([=](double u, double v) { return V3{x0 + (x1 - x0) * u, y0, z0 + (z1 - z0) * v}; }, k);
  return g.surf([=](double u, double v) { return V3{x1, y0 + (y1 - y0) * u, z0 + (z1 - z0) * v}; }, k);
}

// Between two circles on one axis: a cylinder, a cone, a piece of one.
Model& drum(Model& g, double r0, double r1, double z0, double z1, Tone t = Old, bool top = true, V3 m = {}, int cells = 0) {
  const double a0 = kAz + kPi;
  g.surf([=](double u, double v) { const double r = r0 + (r1 - r0) * v; return V3{m.x + r * c(a0 + kPi * u), m.y + r * s(a0 + kPi * u), m.z + z0 + (z1 - z0) * v}; }, look(t, cells ? cells : 14, cells ? 3 : 1, "013", cells, cells ? 3 : 0));
  if (top && r1 > 0.02) g.surf([=](double u, double v) { return V3{m.x + r1 * v * c(2 * kPi * u), m.y + r1 * v * s(2 * kPi * u), m.z + z1}; }, look(t, cells ? 2 * cells : 18, 1, "2", cells ? 2 * cells : 0, 0));
  return g;
}
Model& hollow(Model& g, double r, double r1, double z0, double z1, Tone t) {      // a tube, seen from above
  g.surf([=](double u, double v) { return V3{r1 * c(kAz + kPi * u), r1 * s(kAz + kPi * u), z1 - 0.5 * (z1 - z0) * v}; }, look(Old, 14, 1, ""));
  drum(g, r, r, z0, z1, t, false);
  g.surf([=](double u, double v) { const double q = r1 + (r - r1) * v; return V3{q * c(2 * kPi * u), q * s(2 * kPi * u), z1}; }, look(t, 24, 1, "02"));
  return g;
}

// The ball: a place of the disc that shows, across and up, -1..1.
V3 ballAt(double a, double b, double r = 0.9, V3 m = {}, double wide = 1, double tall = 1) {
  const double d = std::sqrt(std::max(0.0, 1 - a * a - b * b)), x = a * r * wide, u = b * r * tall, w = d * r;
  return {m.x + x * c(kAz) - u * s(kEl) * s(kAz) + w * c(kEl) * s(kAz), m.y + (x * s(kAz) + u * s(kEl) * c(kAz) - w * c(kEl) * c(kAz)) / 1.18, m.z + (u * c(kEl) + w * s(kEl)) / 1.12};
}
using Side = std::function<double(double)>;
Surface across(Side lo, Side hi) {
  return [=](double u, double v) { const double b = -1 + 2 * v, a0 = lo(b), a1 = hi(b), q = a0 + (a1 - a0) * u; return ballAt(q * std::sqrt(std::max(0.0, 1 - b * b)), b); };
}
Surface upward(Side lo, Side hi) {
  return [=](double u, double v) { const double a = -1 + 2 * u, b0 = lo(a), b1 = hi(a), q = b0 + (b1 - b0) * v; return ballAt(a, q * std::sqrt(std::max(0.0, 1 - a * a))); };
}
Model& rim(Model& g, double r = 0.9, V3 m = {}, double wide = 1, double tall = 1, Line k = Line::Edge) {
  return g.curve([=](double t) { return ballAt(0.9999 * c(2 * kPi * t), 0.9999 * s(2 * kPi * t), r, m, wide, tall); }, k, 0.75, false, 48);
}
// Real shading on a ball needs its true normals, so it is a surface of its own.
Model& ball(Model& g, Tone t = Old, double r = 0.9, V3 m = {}, double wide = 1, double tall = 1, int cells = 0) {
  SurfaceLook k = look(t, 18, 18, "");
  k.band = [=](double u, double v, double, const Palette& p) {
    const double b = -1 + 2 * v, a = (-1 + 2 * u) * std::sqrt(std::max(0.0, 1 - b * b));
    const V3 n = ballAt(a, b, 1);
    const double q = std::max(0.0, (n.x * -0.436 + n.y * 1.18 * -0.491 + n.z * 1.12 * 0.753));
    return p.shade(t, 0.08 + 0.9 * std::pow(q, 1.1));
  };
  g.surf([=](double u, double v) { const double b = -1 + 2 * v; return ballAt((-1 + 2 * u) * std::sqrt(std::max(0.0, 1 - b * b)), b, r, m, wide, tall); }, k);
  if (cells) {
    // Meridians and parallels on the side that faces the viewer.
    auto on = [=](double lon, double lat) { return V3{m.x + r * wide * c(lat) * c(lon), m.y + r * wide * c(lat) * s(lon) / 1.18, m.z + r * tall * s(lat) / 1.12}; };
    for (int i = 0; i < cells; ++i) { const double lon = kAz - kPi + kPi * (i + 0.5) / cells; g.curve([=](double q) { return on(lon, -0.95 + 2.5 * q); }, t == New ? Line::NewEdge : Line::Edge, 0.45); }
    for (double lat : {-0.45, 0.15, 0.75}) g.curve([=](double q) { return on(kAz - kPi + kPi * q, lat); }, t == New ? Line::NewEdge : Line::Edge, 0.45);
  }
  return rim(g, r, m, wide, tall, t == New ? Line::NewEdge : Line::Edge);
}
Model& ringShape(Model& g, double R, double r, Tone t, int cells = 0) {            // a torus
  Surface f = [=](double u, double v) { const double a = 2 * kPi * u, b = 2 * kPi * v; return V3{(R + r * c(b)) * c(a), (R + r * c(b)) * s(a) / 1.05, r * s(b)}; };
  g.surf(f, look(t, cells ? 14 : 36, cells ? 7 : 14, "", cells ? 14 : 0, cells ? 7 : 0));
  const Line k = t == New ? Line::NewEdge : Line::Edge;
  auto outline = [=](double sign) { return [=](double q) {
    const double a = 2 * kPi * q, nx = c(a), ny = s(a);
    // Where the surface turns away: its normal is square to the line of sight.
    const double h = nx * std::sin(kAz) * std::cos(kEl) - ny * std::cos(kAz) * std::cos(kEl), b = std::atan2(-h, std::sin(kEl)) + (sign > 0 ? 0 : kPi);
    const double e = std::fabs(c(b)) < 1e-9 ? 1e-9 : c(b);
    const double w = sign > 0 ? (e > 0 ? b : b + kPi) : (e < 0 ? b : b + kPi);
    return V3{(R + r * c(w)) * nx, (R + r * c(w)) * ny / 1.05, r * s(w)};
  }; };
  return g.curve(outline(1), k, 0.75, false, 48).curve([=](double q) { const double a = 2 * kPi * q; return V3{(R - r * 0.8) * c(a), (R - r * 0.8) * s(a) / 1.05, r * 0.6}; }, k, 0.6, false, 36);
}
Model& pyramid(Model& g, double top, Tone t, int cells = 0) {
  const double w = 0.85, h = 0.8;
  auto side = [=](V3 a, V3 b, V3 p, V3 q) { return [=](double u, double v) { const V3 l{a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z}, m{p.x + (q.x - p.x) * u, p.y + (q.y - p.y) * u, p.z}; return V3{l.x + (m.x - l.x) * v, l.y + (m.y - l.y) * v, l.z + (m.z - l.z) * v}; }; };
  const double k = w * top;
  const SurfaceLook l = look(t, std::max(1, cells), std::max(1, cells), "0123", cells, cells);
  g.surf(side({w, -w, -h}, {w, w, -h}, {k, -k, h}, {k, k, h}), l).surf(side({-w, -w, -h}, {w, -w, -h}, {-k, -k, h}, {k, -k, h}), l);
  if (top > 0.02) g.surf(flat(-k, k, -k, k, h), l);
  return g;
}
V3 pillow(double u, double v) {                                                    // a SubD box
  const double a = 2 * kPi * u - kPi, b = kPi * (v - 0.5), e = 0.36;
  auto q = [=](double w) { return std::copysign(std::pow(std::fabs(w), e), w); };
  return {0.8 * q(c(b)) * q(c(a)), 0.8 * q(c(b)) * q(s(a)), 0.66 * q(s(b))};
}

// ---- pieces of drawings ----

Model onBall(Tone t) { Model g; ball(g, t); return g; }

Model booleans(char what) {
  Model g;
  const double a[6] = {-0.95, 0.25, -0.5, 0.5, -0.55, 0.3}, b[6] = {-0.2, 0.95, -0.95, 0.05, -0.25, 0.75};
  if (what == '+') box(g, a[0], a[1], a[2], a[3], a[4], a[5], New), box(g, b[0], b[1], b[2], b[3], b[4], b[5], New);
  else if (what == '-') {
    box(g, a[0], a[1], a[2], a[3], a[4], a[5], Old);
    g.surf([=](double u, double v) { return V3{-0.2, -0.5 + 0.55 * u, -0.25 + 0.55 * v}; }, look(New, 1, 1)).surf(flat(-0.2, 0.25, -0.5, 0.05, -0.25), look(New, 1, 1));
    g.path({{-0.2, -0.95, 0.75}, {0.95, -0.95, 0.75}, {0.95, 0.05, 0.75}, {-0.2, 0.05, 0.75}, {-0.2, -0.95, 0.75}, {-0.2, -0.95, -0.25}, {0.95, -0.95, -0.25}, {0.95, 0.05, -0.25}, {0.95, 0.05, 0.75}}, Line::Cut, 0.6, true).path({{0.95, -0.95, 0.75}, {0.95, -0.95, -0.25}}, Line::Cut, 0.6, true);
  } else if (what == '&') {
    box(g, -0.2, 0.25, -0.5, 0.05, -0.25, 0.3, New);
    g.path({{-0.95, -0.5, 0.3}, {0.25, -0.5, 0.3}, {0.25, 0.5, 0.3}, {-0.95, 0.5, 0.3}, {-0.95, -0.5, 0.3}, {-0.95, -0.5, -0.55}, {0.25, -0.5, -0.55}, {0.25, 0.5, -0.55}}, Line::Edge, 0.5, true);
    g.path({{-0.2, -0.95, 0.75}, {0.95, -0.95, 0.75}, {0.95, 0.05, 0.75}, {-0.2, 0.05, 0.75}, {-0.2, -0.95, 0.75}, {-0.2, -0.95, -0.25}, {0.95, -0.95, -0.25}, {0.95, 0.05, -0.25}, {0.95, 0.05, 0.75}}, Line::Edge, 0.5, true);
  } else box(g, a[0], a[1], a[2], a[3], a[4], a[5], Old), box(g, b[0], b[1], b[2], b[3], b[4], b[5], New);
  return g;
}
// A block whose near upper edge is worked on.
Model edgeBlock(int kind) {
  Model g;
  const double x0 = -0.85, x1 = 0.85, y0 = -0.65, y1 = 0.65, z0 = -0.55, z1 = 0.5, r = 0.55;
  g.surf(flat(x0, x1, y0 + r, y1, z1), look(Old, 1, 1));
  g.surf([=](double u, double v) { return V3{x0 + (x1 - x0) * u, y0, z0 + (z1 - r - z0) * v}; }, look(Old, 1, 1));
  auto line = [=](double t) { return kind == 0 ? V3{0, y0 + r - r * c(kPi / 2 * t), z1 - r + r * s(kPi / 2 * t)} : kind == 1 ? V3{0, y0 + r * t, z1 - r + r * t} : V3{0, y0 + r * t * t * (3 - 2 * t) * 0.8 + 0.2 * r * t, z1 - r + r * std::pow(t, 0.55)}; };
  // The end: the outline of the side, as a fan from its far lower corner.
  g.surf([=](double u, double v) { V3 p = u < 0.25 ? V3{x1, y0 + 0, z0 + (z1 - r - z0) * u * 4} : u < 0.75 ? line((u - 0.25) * 2) : V3{x1, y0 + r + (y1 - y0 - r) * (u - 0.75) * 4, z1}; p.x = x1; return V3{x1, y1 + (p.y - y1) * v, z0 + (p.z - z0) * v}; }, look(Old, 24, 1, "2"));
  g.path({{x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}, Line::Edge, 0.7);
  g.surf([=](double u, double v) { V3 p = line(v); p.x = x0 + (x1 - x0) * u; return p; }, look(New, 1, kind == 1 ? 1 : 8));
  return g;
}
// The upper side of a block with holes in it.
Model holes(std::vector<std::pair<double, double>> at, double r = 0.3, std::vector<bool> fresh = {}) {
  Model g;
  box(g, -0.95, 0.95, -0.75, 0.75, -0.3, 0.2, Old);
  for (std::size_t i = 0; i < at.size(); ++i) {
    const double x = at[i].first, y = at[i].second;
    const Tone t = i < fresh.size() && !fresh[i] ? Old : New;
    SurfaceLook k = look(t, 22, 1, "2");
    k.band = [=](double, double, double, const Palette& p) { return p.shade(t, 0.12); };
    g.surf([=](double u, double v) { return V3{x + r * v * c(2 * kPi * u), y + r * v * s(2 * kPi * u), 0.2}; }, k);
    k.edges = "";
    k.band = [=](double, double, double, const Palette& p) { return p.shade(t, 0.62); };
    g.surf([=](double u, double v) { const double a = kAz + kPi * u; return V3{x + r * c(a), y + r * s(a), 0.2 - 0.28 * v * s(kPi * u)}; }, k);
    g.curve([=](double t2) { return V3{x + r * c(2 * kPi * t2), y + r * s(2 * kPi * t2), 0.2}; }, t == New ? Line::NewEdge : Line::Edge, 0.75, false, 30);
  }
  return g;
}

using Make = std::function<Model()>;
#define ICON(name, ...) {name, [] { Model g; __VA_ARGS__; return g; }}

const std::unordered_map<std::string, Make>& table() {
  static const std::unordered_map<std::string, Make> t = {
      // ---- surfaces: making them
      ICON("SrfPt", g.surf([](double u, double v) { return V3{2 * u - 1, 1.4 * v - 0.7, 0.35 * u * v - 0.1 * (1 - u) * v + 0.25 * (1 - v) * (1 - u)}; }, look(New, 10, 6, "0123", 2, 2)).points({{-1, -0.7, 0.25}, {1, -0.7, 0}, {1, 0.7, 0.35}, {-1, 0.7, -0.1}})),
      ICON("EdgeSrf", Surface f = [](double u, double v) { return V3{2 * u - 1 - 0.10 * s(kPi * v) * (1 - 2 * u), 1.5 * v - 0.75, 0.30 * s(kPi * u) * (1 - v) - 0.22 * s(2 * kPi * u) * v + 0.1 * s(kPi * v)}; };
           g.surf(f, look(New, 10, 6, "", 3, 3)).curve(at(f, 0)).curve(over(f, 1)).curve(at(f, 1)).curve(over(f, 0))),
      ICON("PlanarSrf", Curve o = [](double t) { const double a = 2 * kPi * t; return V3{std::copysign(std::pow(std::fabs(c(a)), 0.45), c(a)), 0.72 * std::copysign(std::pow(std::fabs(s(a)), 0.45), s(a)), 0}; };
           Curve h = [](double t) { return V3{0.36 * c(2 * kPi * t), 0.36 * s(2 * kPi * t), 0}; };
           g.surf([=](double u, double v) { const V3 p = h(u), q = o(u); return V3{p.x + (q.x - p.x) * v, p.y + (q.y - p.y) * v, 0}; }, look(New, 32, 1, "")).curve(o, Line::Pick, 1, false, 64).curve(h, Line::Pick, 1, false, 32)),
      ICON("Plane", g.surf(flat(-1, 1, -0.75, 0.75), look(New, 1, 1, "0123", 3, 3)).points({{-1, -0.75, 0}, {1, 0.75, 0}})),
      ICON("ExtrudeCrv", Curve f = [](double t) { return V3{2 * t - 1, 0.32 * s(2 * kPi * t), 0}; };
           g.surf([=](double u, double v) { return move(f(u), 0, 0, 0.95 * v); }, look(New, 14, 1)).curve(f, Line::Pick, 1.1).arrow({1.28, 0, 0.05}, {1.28, 0, 1})),
      ICON("Loft", Surface f = [](double u, double v) { return V3{2 * u - 1, 1.7 * v - 0.85, (0.15 + 0.75 * (v - 0.35) * (v - 0.35) * 2.2) * s(kPi * u) * 1.5}; };
           g.surf(f, look(New, 12, 8, "13")).curve(at(f, 1), Line::Pick, 0.9).curve(at(f, 0.5), Line::Pick, 0.9).curve(at(f, 0), Line::Pick, 1.05)),
      ICON("NetworkSrf", Surface f = [](double u, double v) { return V3{2 * u - 1, 1.6 * v - 0.8, 0.42 * s(kPi * u) * (0.4 + 0.6 * v) - 0.25 * v * u}; };
           g.surf(f, look(New, 10, 6, "")); for (double k : {1.0, 0.5, 0.0}) g.curve(at(f, k), Line::Pick, 0.85); for (double k : {0.0, 0.5, 1.0}) g.curve(over(f, k), Line::Pick, 0.85)),
      ICON("Sweep1", Surface f = [](double u, double v) { const double a = kPi / 2 * u * 1.05, r = 1.25 - 0.62 * (1 - c(kPi * v)) / 2; return V3{-r * c(a) + 0.2, r * s(a) - 0.3, 0.46 * s(kPi * v)}; };
           g.surf(f, look(New, 12, 8, "12")).curve(at(f, 0), Line::Pick, 1.1).curve(over(f, 0), Line::Accent, 1.05)),
      ICON("Sweep2", Surface f = [](double u, double v) { const double a = kPi / 2 * u * 1.05, r = 1.25 - (0.35 + 0.6 * u) * (1 - c(kPi * v)) / 2; return V3{-r * c(a) + 0.2, r * s(a) - 0.3, (0.26 + 0.34 * u) * s(kPi * v)}; };
           g.surf(f, look(New, 12, 8, "1")).curve(at(f, 1), Line::Pick, 1.1).curve(at(f, 0), Line::Pick, 1.1).curve(over(f, 0), Line::Accent, 1.05)),
      ICON("Revolve", auto r = [](double t) { return 0.42 + 0.30 * s(kPi * (1.55 * t + 0.12)) - 0.05 * t; };
           g.surf([=](double u, double v) { return V3{r(v) * c(2 * kPi * u), r(v) * s(2 * kPi * u), 1.7 * v - 0.85}; }, look(New, 22, 10, "2"));
           for (double a : {0.0, kPi}) g.curve([=](double t) { return V3{r(t) * c(kAz + a), r(t) * s(kAz + a), 1.7 * t - 0.85}; }, a == 0 ? Line::Pick : Line::NewEdge, a == 0 ? 1.1 : 0.7);
           g.curve([=](double t) { return V3{r(0) * c(kPi + kAz + kPi * t), r(0) * s(kPi + kAz + kPi * t), -0.85}; }, Line::NewEdge, 0.7).path({{0, 0, 1.15}, {0, 0, -1.05}}, Line::Edge, 0.5, true)),
      ICON("Patch", Surface f = [](double u, double v) { const double a = 2 * kPi * u, e = 0.55; return V3{v * std::copysign(std::pow(std::fabs(c(a)), e), c(a)), 0.78 * v * std::copysign(std::pow(std::fabs(s(a)), e), s(a)), 0.62 * (1 - v * v) + 0.13 * v * c(2 * a)}; };
           g.surf(f, look(New, 28, 5, "")).curve(at(f, 1), Line::Pick, 1, false, 40).points({f(0.1, 0), f(0.64, 0.55), f(0.9, 0.55)})),
      ICON("Drape", g.surf([](double u, double v) { const double x = 2.2 * u - 1.1, y = 1.9 * v - 0.95; return V3{x, y, 0.95 / (1 + std::pow(std::pow(x / 0.56, 4) + std::pow(y / 0.5, 4), 1.5))}; }, look(New, 22, 18))),
      ICON("Heightfield", g.surf([](double u, double v) { auto p = [](double a) { return a * a; }; return V3{2 * u - 1, 1.7 * v - 0.85, 0.75 * std::exp(-(p(u - 0.34) / 0.022 + p(v - 0.6) / 0.04)) + 0.5 * std::exp(-(p(u - 0.74) / 0.02 + p(v - 0.36) / 0.04))}; }, look(New, 18, 14, "0123", 6, 5))),
      ICON("Ribbon", Curve f = [](double t) { return V3{2 * t - 1, 0.36 * s(2 * kPi * t), 0}; };
           g.surf([=](double u, double v) { const V3 a = f(std::max(0.0, u - 0.01)), b = f(std::min(1.0, u + 0.01)); const double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy); return move(f(u), -dy / l * 0.55 * v, dx / l * 0.55 * v); }, look(New, 14, 1)).curve(f, Line::Pick, 1.1)),
      ICON("Fin", Surface f = [](double u, double v) { return V3{2 * u - 1, 1.6 * v - 0.8, 0.28 * s(kPi * u)}; }; Curve k = [=](double t) { return f(t, 0.5 + 0.12 * s(2 * kPi * t)); };
           g.surf(f, look(Old, 10, 2)).surf([=](double u, double v) { return move(k(u), 0, 0, 0.7 * v); }, look(New, 10, 1)).curve(k, Line::Pick, 1.05)),
      ICON("TweenSurfaces", auto f = [](double z, double h) { return [=](double u, double v) { return V3{2 * u - 1, 1.2 * v - 0.6, z + h * s(kPi * u)}; }; };
           g.surf(f(-0.6, 0), look(Old, 10, 1)).surf(f(0, 0.2), look(New, 10, 2)).surf(f(0.6, 0.42), look(Old, 10, 2))),
      // ---- surfaces: changing them
      ICON("FilletSrf", const double R = 0.72; g.surf([=](double u, double v) { return V3{-1, 1.5 * v - 0.75, R + 0.62 * u}; }, look(Old, 1, 1)).surf([=](double u, double v) { return V3{-1 + R - R * s(kPi / 2 * u), 1.5 * v - 0.75, R - R * c(kPi / 2 * u)}; }, look(New, 8, 1)).surf(flat(-1 + R, -0.05 + R, -0.75, 0.75), look(Old, 1, 1))),
      ICON("ChamferSrf", const double R = 0.72; g.surf([=](double u, double v) { return V3{-1, 1.5 * v - 0.75, R + 0.62 * u}; }, look(Old, 1, 1)).surf([=](double u, double v) { return V3{-1 + R - R * u, 1.5 * v - 0.75, R * u}; }, look(New, 1, 1)).surf(flat(-1 + R, -0.05 + R, -0.75, 0.75), look(Old, 1, 1))),
      ICON("BlendSrf", g.surf(flat(0.42, 1.05, -0.75, 0.75, 0.62), look(Old, 1, 1)).surf([](double u, double v) { return V3{-0.42 + 0.84 * u, 1.5 * v - 0.75, 0.62 * u * u * (3 - 2 * u)}; }, look(New, 9, 1)).surf(flat(-1.05, -0.42, -0.75, 0.75), look(Old, 1, 1))),
      ICON("OffsetSrf", g.surf(hump(-0.42, 0.34), look(Old)).surf(hump(0.32, 0.34), look(New)).arrow({-1, -0.65, -0.42}, {-1, -0.65, 0.28})),
      ICON("MatchSrf", Surface f = [](double u, double v) { return V3{2.1 * u - 1.05, 1.3 * v - 0.65, 0.8 * (3 * u * u - 2 * u * u * u)}; };
           g.surf([=](double u, double v) { return f(0.42 + 0.58 * u, v); }, look(New)).surf([=](double u, double v) { return f(0.42 * u, v); }, look(Old)).curve(over(f, 0.42), Line::Pick, 1.25)),
      ICON("MergeSrf", Surface f = [](double u, double v) { return V3{2 * u - 1, 1.4 * v - 0.7, 0.5 * s(kPi * u)}; }; g.surf(f, look(New)).curve(over(f, 0.5), Line::Pick, 0.75, true)),
      ICON("ConnectSrf", g.surf([](double u, double v) { return V3{-1, 1.4 * v - 0.7, 0.5 + 0.6 * u}; }, look(Old, 1, 1)).surf([](double u, double v) { return V3{-1, 1.4 * v - 0.7, 0.5 * u}; }, look(New, 1, 1)).surf(flat(-1, -0.25, -0.7, 0.7), look(New, 1, 1)).surf(flat(-0.25, 0.9, -0.7, 0.7), look(Old, 1, 1))),
      ICON("Trim3", g.surf(rightOf, dashed(Cut, "012")).surf(leftOf, look(Old)).curve(cutLine(), Line::Pick, 1.2)),
      ICON("Split3", g.surf(shifted(rightOf, 0.17), look(Old)).surf(shifted(leftOf, -0.17), look(Old)).curve([](double t) { return sheet(cutAt(t), t * 1.24 - 0.12); }, Line::Accent, 1.05)),
      ICON("Untrim", g.surf(sheet, look(Old)).surf([](double u, double v) { return sheet(0.52 + 0.2 * v * c(2 * kPi * u), 0.5 + 0.29 * v * s(2 * kPi * u)); }, look(New, 16, 2, "2"))),
      ICON("ShrinkTrimmedSrf", g.surf(sheet, dashed(Cut)).surf([](double u, double v) { return sheet(0.27 + 0.46 * u, 0.24 + 0.52 * v); }, look(New)).arrow(sheet(0, 0), sheet(0.2, 0.17), Line::Cut, 0.9).arrow(sheet(1, 1), sheet(0.8, 0.83), Line::Cut, 0.9)),
      ICON("ExtendSrf", g.surf([](double u, double v) { return sheet(0.52 + 0.48 * u, v); }, look(New)).surf([](double u, double v) { return sheet(0.52 * u, v); }, look(Old)).arrow({0.95, -0.25, 0.12}, {1.5, -0.25, -0.28})),
      ICON("SplitFace", box(g, -0.8, 0.8, -0.55, 0.55, -0.6, 0.4).curve([](double t) { return V3{-0.1 + 0.3 * t * t * (3 - 2 * t), -0.55 + 1.1 * t, 0.4}; }, Line::Accent, 1.2)),
      ICON("SplitEdge", box(g, -0.8, 0.8, -0.55, 0.55, -0.6, 0.4).path({{-0.8, -0.55, 0.4}, {0.8, -0.55, 0.4}}, Line::Accent, 1.25).points({{0, -0.55, 0.4}}, Line::Accent)),
      ICON("MergeEdge", box(g, -0.8, 0.8, -0.55, 0.55, -0.6, 0.4).path({{-0.8, -0.55, 0.4}, {0.8, -0.55, 0.4}}, Line::Accent, 1.5).points({{0, -0.55, 0.4}}, Line::Cut)),
      ICON("JoinEdge", g.surf([](double u, double v) { return move(sheet(0.5 + 0.5 * u, v), 0.2); }, look(Old)).surf([](double u, double v) { return move(sheet(0.5 * u, v), -0.2); }, look(Old)).curve([](double t) { return move(sheet(0.5, t), 0.2); }, Line::Accent, 1.2).curve([](double t) { return move(sheet(0.5, t), -0.2); }, Line::Accent, 1.2)),
      ICON("SrfSeam", drum(g, 0.72, 0.72, -0.8, 0.7).path({{0.72 * c(kAz - kPi / 2 - 0.35), 0.72 * s(kAz - kPi / 2 - 0.35), -0.8}, {0.72 * c(kAz - kPi / 2 - 0.35), 0.72 * s(kAz - kPi / 2 - 0.35), 0.7}}, Line::Accent, 1.5)),
      ICON("Rebuild", g.surf(arch, look(New, 10, 6, "0123", 5, 4))),
      ICON("RebuildUV", g.surf(arch, look(New, 10, 6, "0123", 6, 0))),
      ICON("RebuildEdges", g.surf(arch, look(Old, 10, 6, "")).curve(at(arch, 1), Line::Accent).curve(over(arch, 0), Line::Accent).curve(over(arch, 1), Line::Accent).curve(at(arch, 0), Line::Accent, 1.2)),
      ICON("InsertKnot", g.surf(arch, look(Old, 10, 6, "0123", 3, 0)).curve(over(arch, 0.62), Line::Accent, 1.3).mark('+')),
      ICON("PointsOn", g.surf([](double u, double v) { return V3{2 * u - 1, 1.3 * v - 0.65, 1.9 * u * (1 - u) - 0.2}; }, look(Old));
           for (double y : {0.65, -0.65}) g.path({{-1, y, -0.2}, {0, y, 0.75}, {1, y, -0.2}}, Line::Edge, 0.5, true); g.points({{-1, 0.65, -0.2}, {0, 0.65, 0.75}, {1, 0.65, -0.2}, {-1, -0.65, -0.2}, {0, -0.65, 0.75}, {1, -0.65, -0.2}}, Line::Accent)),
      ICON("InsertControlPoint", g.surf([](double u, double v) { return V3{2 * u - 1, 1.3 * v - 0.65, 1.9 * u * (1 - u) - 0.2}; }, look(Old)).path({{-1, -0.65, -0.2}, {0, -0.65, 0.75}, {1, -0.65, -0.2}}, Line::Edge, 0.55, true).points({{-1, -0.65, -0.2}, {1, -0.65, -0.2}}).points({{0, -0.65, 0.75}}, Line::Accent).mark('+')),
      ICON("MoveUVN", g.surf([](double u, double v) { return V3{2 * u - 1, 1.5 * v - 0.75, 0.5 * std::exp(-((u - 0.5) * (u - 0.5) / 0.03 + (v - 0.5) * (v - 0.5) / 0.05))}; }, look(Old, 16, 12)).arrow({0, 0, 0.5}, {0, 0, 1.25}).points({{0, 0, 0.5}}, Line::Accent)),
      ICON("UnrollSrf", g.surf(flat(-0.35, 1.1, -0.65, 0.65), look(New, 1, 1)).surf([](double u, double v) { const double a = 1.55 * kPi * (1 - u), r = 0.42; return V3{-0.35 - r * s(a), 1.3 * v - 0.65, r - r * c(a)}; }, look(Old, 14, 1))),
      ICON("Squish", g.surf([](double u, double v) { return V3{1.05 * v * c(2 * kPi * u), 1.05 * v * s(2 * kPi * u), -0.75}; }, look(New, 16, 1, "2")).surf([](double u, double v) { const double a = 2 * kPi * u, b = kPi / 2 * v; return V3{0.8 * c(a) * s(b), 0.8 * s(a) * s(b), 0.35 + 0.6 * c(b)}; }, look(Old, 20, 6, "2")).arrow({1.12, -0.2, 0.4}, {1.12, -0.2, -0.5})),
      ICON("Smash", g.surf(flat(-1.1, 1.1, -0.6, 0.6, -0.62), look(New, 1, 1)).surf([](double u, double v) { return V3{-0.8 * c(kPi * u), 1.2 * v - 0.6, 0.1 + 0.62 * s(kPi * u)}; }, look(Old, 12, 1)).arrow({1.12, -0.3, 0.35}, {1.12, -0.3, -0.4})),
      ICON("Flip", g.path({{0, 0, 0}, {0, 0, -0.85}}, Line::Cut, 0.8, true).surf(hump(-0.05, 0.12), look(Old)).arrow({0, 0, 0.1}, {0, 0, 1})),
      ICON("Join3", g.surf([](double u, double v) { return sheet(0.5 + 0.5 * u, v); }, look(Old)).surf([](double u, double v) { return sheet(0.5 * u, v); }, look(Old)).curve(over(sheet, 0.5), Line::Accent, 1.6)),
      ICON("Explode3", const double x = 0.62, d = 0.3; const SurfaceLook k = look(Old, 1, 1); g.surf(flat(-x, x, -x, x, x + d), k).surf([=](double u, double v) { return V3{x + d, -x + 2 * x * u, -x + 2 * x * v}; }, k).surf([=](double u, double v) { return V3{-x + 2 * x * u, -x - d, -x + 2 * x * v}; }, k)),
      // ---- checking
      ICON("Zebra", const int n = 7; auto w = [](int k) { return [=](double b) { return std::clamp(-1 + 2.0 * k / n + (k > 0 && k < n ? 0.13 * s(2.6 * b + 0.4) : 0), -1.0, 1.0); }; };
           for (int k = 0; k < n; ++k) { SurfaceLook l = look(k % 2 ? New : Old, 2, 16, k % 2 ? "13" : ""); const bool dark = k % 2; l.band = [=](double, double, double q, const Palette& p) { return dark ? p.shade(New, q * 0.25) : p.shade(Old, 0.62 + q * 0.38); }; g.surf(across(w(k), w(k + 1)), l); } rim(g)),
      ICON("EMap", Side h = [](double a) { return -0.12 + 0.13 * s(3 * a); }; SurfaceLook up = look(New, 18, 7, "0"), down = look(Old, 18, 6, "");
           up.band = [](double, double v, double, const Palette& p) { return p.shade(New, 1 - 0.75 * v); }; down.band = [](double, double v, double, const Palette& p) { return p.shade(Old, 0.75 - 0.7 * v); };
           g.surf(upward(h, [](double) { return 1.0; }), up).surf(upward([](double) { return -1.0; }, h), down); rim(g)),
      ICON("CurvatureAnalysis", SurfaceLook k = look(Old, 16, 8, "0123", 4, 3); k.band = [](double u, double v, double, const Palette&) {
             static const Rgb3 st[] = {{0.23, 0.43, 0.66}, {0.31, 0.62, 0.60}, {0.66, 0.72, 0.35}, {0.85, 0.64, 0.25}, {0.72, 0.29, 0.18}};
             const double x = std::clamp((0.5 + 0.5 * s(kPi * (1.35 * u + 0.55 * v) - 0.7)) * 4, 0.0, 3.999); const int i = int(x); const Rgb3 a = st[i], b = st[i + 1]; const double f = x - i;
             return Rgb3{a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f}; };
           g.surf([](double u, double v) { return V3{2 * u - 1, 1.4 * v - 0.7, 0.34 * s(2 * kPi * u * 0.9) + 0.12 * v}; }, k)),
      ICON("EdgeContinuity", g.surf([](double u, double v) { return sheet(0.5 + 0.5 * u, v); }, look(Old)).surf([](double u, double v) { return sheet(0.5 * u, v); }, look(Old));
           for (int k = 0; k < 6; ++k) { const V3 p = sheet(0.5, k / 5.0); g.path({p, move(p, 0, 0, 0.34 + 0.12 * s(kPi * k / 5))}, Line::Accent, 0.7); }
           g.curve([](double t) { return move(sheet(0.5, t), 0, 0, 0.34 + 0.12 * s(kPi * t)); }, Line::Accent, 0.7).curve(over(sheet, 0.5), Line::Accent, 1.1)),
      // ---- solids, and the same forms as meshes and SubD
      ICON("Box", box(g, -0.72, 0.72, -0.72, 0.72, -0.6, 0.6, New)),
      ICON("Sphere", ball(g, New)),
      ICON("Ellipsoid", ball(g, New, 0.95, {}, 1, 0.66)),
      ICON("Cylinder", drum(g, 0.72, 0.72, -0.75, 0.75, New)),
      ICON("Tube", hollow(g, 0.78, 0.46, -0.7, 0.7, New)),
      ICON("Cone", drum(g, 0.85, 0.01, -0.8, 0.95, New, false)),
      ICON("TruncatedCone", drum(g, 0.9, 0.42, -0.65, 0.7, New)),
      ICON("Pyramid", pyramid(g, 0.001, New)),
      ICON("TruncatedPyramid", pyramid(g, 0.45, New)),
      ICON("Torus", ringShape(g, 0.72, 0.3, New)),
      ICON("Paraboloid", g.surf([](double u, double v) { const double r = 0.85 * std::sqrt(v); return V3{r * c(2 * kPi * u), r * s(2 * kPi * u), -0.75 + 1.45 * v}; }, look(New, 24, 8, "2"))),
      ICON("Pipe", Curve f = [](double t) { return V3{2.1 * t - 1.05, 0.55 * s(2 * kPi * t), 0.25 * s(kPi * t)}; }; g.tube(f, 0.42).curve(f, Line::Pick, 0.6, true)),
      ICON("MeshBox", box(g, -0.72, 0.72, -0.72, 0.72, -0.6, 0.6, New, 3)),
      ICON("MeshSphere", ball(g, New, 0.9, {}, 1, 1, 5)),
      ICON("MeshEllipsoid", ball(g, New, 0.95, {}, 1, 0.66, 5)),
      ICON("MeshCylinder", drum(g, 0.72, 0.72, -0.75, 0.75, New, true, {}, 6)),
      ICON("MeshCone", drum(g, 0.85, 0.01, -0.8, 0.95, New, false, {}, 6)),
      ICON("MeshTruncatedCone", drum(g, 0.9, 0.42, -0.65, 0.7, New, true, {}, 6)),
      ICON("MeshTorus", ringShape(g, 0.72, 0.3, New, 1)),
      ICON("MeshPlane", g.surf(flat(-1, 1, -0.8, 0.8), look(New, 1, 1, "0123", 4, 4))),
      ICON("Mesh", g.surf([](double u, double v) { return V3{2 * u - 1, 1.6 * v - 0.8, 0.62 * std::exp(-((u - 0.45) * (u - 0.45) / 0.05 + (v - 0.55) * (v - 0.55) / 0.09))}; }, look(New, 5, 4, "0123", 5, 4))),
      ICON("SubDBox", g.surf(pillow, look(New, 40, 20, "")); auto on = [](double a, double b) { const V3 p = pillow((a + kPi) / (2 * kPi), 0.5 + b / kPi); return V3{p.x * 1.004, p.y * 1.004, p.z * 1.004}; };
           g.curve([=](double t) { return on(-2.75 + 3.2 * t, 0); }, Line::NewEdge, 0.6).curve([=](double t) { return on(-kPi / 2, -1.4 + 2.9 * t); }, Line::NewEdge, 0.6).curve([=](double t) { return on(0, -1.4 + 2.9 * t); }, Line::NewEdge, 0.6)),
      // ---- changing solids
      {"BooleanUnion", [] { return booleans('+'); }},
      {"BooleanDifference", [] { return booleans('-'); }},
      {"BooleanIntersection", [] { return booleans('&'); }},
      {"BooleanSplit", [] { return booleans('/'); }},
      {"MeshBooleanUnion", [] { return booleans('+'); }},
      {"MeshBooleanDifference", [] { return booleans('-'); }},
      {"MeshBooleanIntersection", [] { return booleans('&'); }},
      {"MeshBooleanSplit", [] { return booleans('/'); }},
      {"FilletEdge", [] { return edgeBlock(0); }},
      {"ChamferEdge", [] { return edgeBlock(1); }},
      {"BlendEdge", [] { return edgeBlock(2); }},
      ICON("Shell", const double a = 0.85, i = 0.6, z = 0.5; g.surf(flat(-i, i, -i, i, -0.3), look(Old, 1, 1)).surf([=](double u, double v) { return V3{-i + 2 * i * u, i, -0.3 + (z + 0.3) * v}; }, look(Old, 1, 1)).surf([=](double u, double v) { return V3{-i, -i + 2 * i * u, -0.3 + (z + 0.3) * v}; }, look(Old, 1, 1));
           g.surf([=](double u, double v) { return V3{-a + 2 * a * u, -a, -0.6 + (z + 0.6) * v}; }, look(Old, 1, 1)).surf([=](double u, double v) { return V3{a, -a + 2 * a * u, -0.6 + (z + 0.6) * v}; }, look(Old, 1, 1));
           const V3 o[] = {{-a, -a, z}, {a, -a, z}, {a, a, z}, {-a, a, z}}, n[] = {{-i, -i, z}, {i, -i, z}, {i, i, z}, {-i, i, z}};
           for (int k = 0; k < 4; ++k) { const V3 p = o[k], q = o[(k + 1) % 4], r = n[k], w = n[(k + 1) % 4]; g.surf([=](double u, double v) { const V3 e{p.x + (q.x - p.x) * u, p.y + (q.y - p.y) * u, z}, f{r.x + (w.x - r.x) * u, r.y + (w.y - r.y) * u, z}; return V3{e.x + (f.x - e.x) * v, e.y + (f.y - e.y) * v, z}; }, look(New, 1, 1, "02")); }),
      ICON("Cap", drum(g, 0.75, 0.75, -0.8, 0.35, Old, false).surf([](double u, double v) { return V3{0.75 * v * c(2 * kPi * u), 0.75 * v * s(2 * kPi * u), 0.75}; }, look(New, 18, 1, "2")).arrow({1.15, 0, 0.85}, {1.15, 0, 0.3})),
      ICON("ExtractSrf", box(g, -0.75, 0.75, -0.6, 0.6, -0.75, 0.25).surf(flat(-0.75, 0.75, -0.6, 0.6, 0.85), look(New, 1, 1)).arrow({0, 0, 0.3}, {0, 0, 0.8})),
      ICON("MoveFace", box(g, -0.75, 0.75, -0.6, 0.6, -0.75, 0.0).surf([](double u, double v) { return V3{-0.75 + 1.5 * u, -0.6, 0.4 * v}; }, look(New, 1, 1)).surf([](double u, double v) { return V3{0.75, -0.6 + 1.2 * u, 0.4 * v}; }, look(New, 1, 1)).surf(flat(-0.75, 0.75, -0.6, 0.6, 0.4), look(New, 1, 1)).arrow({0, 0, 0.4}, {0, 0, 1.1})),
      {"RoundHole", [] { return holes({{0, 0}}, 0.4); }},
      {"MakeHole", [] { return holes({{0, 0}}, 0.42); }},
      {"CopyHole", [] { return holes({{-0.45, 0}, {0.45, 0}}, 0.3, {false, true}); }},
      {"MoveHole", [] { return holes({{-0.45, 0}, {0.45, 0}}, 0.3, {false, true}).arrow({-0.35, 0, 0.35}, {0.4, 0, 0.35}); }},
      {"ArrayHole", [] { return holes({{-0.55, 0.35}, {0, 0.35}, {0.55, 0.35}, {-0.55, -0.35}, {0, -0.35}, {0.55, -0.35}}, 0.2); }},
      {"ArrayHolePolar", [] { std::vector<std::pair<double, double>> p; for (int i = 0; i < 6; ++i) p.push_back({0.58 * c(kPi / 3 * i), 0.45 * s(kPi / 3 * i)}); return holes(p, 0.17); }},
      // ---- extruding
      ICON("ExtrudeSrf", g.surf(flat(-0.8, 0.8, -0.6, 0.6, -0.6), look(Old, 1, 1)); box(g, -0.8, 0.8, -0.6, 0.6, -0.6, 0.35, New).arrow({0, 0, 0.35}, {0, 0, 1.1})),
      ICON("ExtrudeCrvTapered", Curve f = [](double t) { return V3{0.95 * (2 * t - 1), 0.32 * s(2 * kPi * t), 0}; }; g.surf([=](double u, double v) { const V3 p = f(u); return V3{p.x * (1 - 0.45 * v), p.y * (1 - 0.45 * v), 1.1 * v}; }, look(New, 14, 1)).curve(f, Line::Pick, 1.1)),
      ICON("ExtrudeCrvToPoint", Curve f = [](double t) { return V3{0.95 * (2 * t - 1), 0.32 * s(2 * kPi * t), 0}; }; g.surf([=](double u, double v) { const V3 p = f(u); return V3{p.x * (1 - v), p.y * (1 - v), 1.25 * v}; }, look(New, 14, 1)).curve(f, Line::Pick, 1.1).points({{0, 0, 1.25}})),
      ICON("ExtrudeCrvAlongCrv", Curve f = [](double t) { return V3{0.7 * (2 * t - 1), 0.25 * s(2 * kPi * t), 0}; }; auto k = [](double v) { return V3{0.45 * v * v, 0, 1.15 * v}; }; g.surf([=](double u, double v) { const V3 p = f(u), q = k(v); return V3{p.x + q.x, p.y, q.z}; }, look(New, 14, 6)).curve(f, Line::Pick, 1.1).curve([=](double t) { return move(k(t), 1.0); }, Line::Accent, 1)),
      // ---- lights and pictures
      ICON("SetDisplayMode Wireframe", SurfaceLook k = look(Old, 1, 1, ""); k.see = 0; g.reach({{-0.9, 0, 0}, {0.9, 0, 0}}); for (int i = 0; i < 4; ++i) g.curve([=](double q) { const double a = kAz + kPi * i / 4; return V3{0.9 * c(2 * kPi * q) * c(a), 0.9 * c(2 * kPi * q) * s(a) / 1.18, 0.9 * s(2 * kPi * q) / 1.12}; }, Line::Edge, 0.5, false, 40);
           for (double z : {-0.5, 0.0, 0.5}) g.curve([=](double q) { const double r = 0.9 * c(std::asin(z)); return V3{r * c(2 * kPi * q), r * s(2 * kPi * q) / 1.18, 0.9 * z / 1.12}; }, Line::Edge, 0.5, false, 40); rim(g)),
      {"SetDisplayMode Shaded", [] { return onBall(Old); }},
      {"SetDisplayMode Rendered", [] { Model g; g.surf([](double u, double v) { return V3{0.35 + 0.95 * v * c(2 * kPi * u), 0.1 + 0.8 * v * s(2 * kPi * u), -0.85}; }, look(Old, 20, 1, "")); ball(g, New); return g; }},
      {"Render", [] { Model g; g.surf([](double u, double v) { return V3{0.35 + 0.95 * v * c(2 * kPi * u), 0.1 + 0.8 * v * s(2 * kPi * u), -0.85}; }, look(Old, 20, 1, "")); ball(g, New); return g; }},
      {"SetDisplayMode Ghosted", [] { Model g; ball(g, Old); g.items[0].look.see = 0.5; return g; }},
      {"SetDisplayMode XRay", [] { Model g; ball(g, New); g.items[0].look.see = 0.35; return g; }},
      {"Materials", [] { return onBall(New); }},
  };
  return t;
}

}  // namespace

const std::function<Model()>* model(const std::string& name) {
  const auto it = table().find(name);
  return it == table().end() ? nullptr : &it->second;
}

}  // namespace ak::app::art
