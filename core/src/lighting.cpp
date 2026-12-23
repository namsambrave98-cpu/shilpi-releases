// Lights, sun, surroundings and ground: see lighting.hpp.
#include <akriti/lighting.hpp>

#include <akriti/geometry.hpp>

#include "occt_util.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace ak::lighting {

using nlohmann::json;

namespace {
constexpr double kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180; }
double deg(double r) { return r * 180 / kPi; }

json get(const Document& d, const char* key) {
  const auto it = d.state().notes.find(key);
  if (it == d.state().notes.end()) return json::object();
  auto j = json::parse(it->second, nullptr, false);
  return j.is_object() ? j : json::object();
}
void put(Document& d, const char* key, const json& j) { d.setNote(key, j.dump()); }

Vec3 anyAcross(const Vec3& d) { return (std::abs(d.z) < 0.95 ? Vec3{0, 0, 1}.cross(d) : Vec3{1, 0, 0}.cross(d)).normalized(); }
double smooth(double a, double b, double x) {
  const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
  return t * t * (3 - 2 * t);
}
Vec3 mix(const Vec3& a, const Vec3& b, double t) { return a * (1 - t) + b * t; }
}  // namespace

Vec3 linear(const Color& c) { return {std::pow(c.r / 255.0, 2.2), std::pow(c.g / 255.0, 2.2), std::pow(c.b / 255.0, 2.2)}; }

// The lines: every light starts with the one from the light to what it points at (a point light: three
// short ones crossing where it is; a line light: the line itself). Then a spot's rim, a rectangle's sides.
std::optional<Shape> read(const Object& o) {
  if (!o.light) return {};
  std::vector<TopoDS_Edge> e;
  for (TopExp_Explorer x(o.shape, TopAbs_EDGE); x.More(); x.Next()) e.push_back(TopoDS::Edge(x.Current()));
  if (e.empty()) return {};
  auto ends = [&](std::size_t i) {
    BRepAdaptor_Curve c(e[i]);
    return std::pair{occ::toVec(c.Value(c.FirstParameter())), occ::toVec(c.Value(c.LastParameter()))};
  };
  const auto [a, b] = ends(0);
  Shape s;
  s.length = std::max((b - a).length(), 1e-9);
  using K = LightSource;
  if (o.light->kind == K::Point) return s.at = (a + b) * 0.5, s.length = 1, s;
  if (o.light->kind == K::Linear) return s.at = (a + b) * 0.5, s.u = (b - a) * 0.5, s.dir = {0, 0, -1}, s;
  s.at = a, s.dir = (b - a) / s.length;
  if (o.light->kind == K::Spot && e.size() > 1) {
    const double r = (ends(1).first - b).length();
    const double rim = std::atan2(r, s.length), full = rim * std::clamp(o.light->hardness / 100, 0.0, 0.999);
    s.cosRim = std::cos(rim), s.cosFull = std::cos(full);
  }
  if (o.light->kind == K::Rectangular && e.size() > 4) {
    const auto [p, q] = ends(1);
    const auto [q2, t] = ends(2);
    (void)q2;
    s.u = (q - p) * 0.5, s.v = (t - q) * 0.5;
  }
  return s;
}

Object make(LightSource::Kind kind, const Shape& s, double size) {
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  auto line = [&](const Vec3& p, const Vec3& q) { b.Add(c, BRepBuilderAPI_MakeEdge(occ::P(p), occ::P(q)).Edge()); };
  const Vec3 to = s.at + s.dir * s.length, x = anyAcross(s.dir), y = s.dir.cross(x);
  using K = LightSource;
  if (kind == K::Point) {
    for (const Vec3& d : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}, Vec3{0.6, 0.6, 0.5}, Vec3{-0.6, 0.6, 0.5}, Vec3{0.6, -0.6, 0.5}, Vec3{-0.6, -0.6, 0.5}}) line(s.at - d * size, s.at + d * size);
  } else if (kind == K::Linear) {
    line(s.at - s.u, s.at + s.u);
  } else {
    line(s.at, to);
    auto head = [&](const Vec3& tip) {
      for (const Vec3& d : {x, x * -1.0, y, y * -1.0}) line(tip, tip - s.dir * (size * 2) + d * (size * 0.7));
    };
    if (kind == K::Spot) {
      const double r = s.length * std::tan(std::acos(std::clamp(s.cosRim, 0.01, 0.99999)));
      b.Add(c, BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(occ::P(to), occ::D(s.dir), occ::D(x)), r)).Edge());
      for (const Vec3& d : {x, x * -1.0, y, y * -1.0}) line(s.at, to + d * r);
    } else if (kind == K::Directional) {
      head(to);
      for (const Vec3& d : {x, x * -1.0, y, y * -1.0}) line(s.at + d * size, s.at + d * size + s.dir * (s.length * 0.7));
    } else {
      const Vec3 k[4] = {s.at - s.u - s.v, s.at + s.u - s.v, s.at + s.u + s.v, s.at - s.u + s.v};
      for (int i = 0; i < 4; ++i) line(k[i], k[(i + 1) % 4]);
      head(to);
    }
  }
  Object o;
  o.shape = c;
  o.light.emplace();
  o.light->kind = kind;
  return o;
}

double strengthAt(const LightSource& l, const Shape& s, const Vec3& p) {
  if (l.kind == LightSource::Directional) return l.power / 100;
  const Vec3 d = p - s.at;
  const double r = std::max(d.length(), 1e-9);
  double k = l.power / 100 * l.reach * l.reach / (r * r);
  const double c = d.dot(s.dir) / r;
  if (l.kind == LightSource::Spot) k *= s.cosFull - s.cosRim < 1e-9 ? double(c >= s.cosRim) : smooth(s.cosRim, s.cosFull, c);
  if (l.kind == LightSource::Rectangular) k *= std::max(c, 0.0);
  if (l.kind == LightSource::Linear && s.u.length() > 1e-9) k *= std::sqrt(std::max(0.0, 1 - std::pow(d.dot(s.u.normalized()) / r, 2)));
  return k;
}

std::vector<ObjectPtr> lights(const Document& doc) {
  std::vector<ObjectPtr> out;
  for (auto& [id, o] : doc.state().objects)
    if (o->light && o->light->on && o->light->power > 0 && doc.isVisible(*o)) out.push_back(o);
  return out;
}

BBox litBox(const Document& doc) {
  if (std::none_of(doc.state().objects.begin(), doc.state().objects.end(), [](auto& p) { return p.second->light.has_value(); })) return doc.boundingBox();
  BBox b;
  for (auto& [id, o] : doc.state().objects)
    if (!o->light && doc.isVisible(*o)) b.add(geom::boundingBox(o->shape));
  return b;
}

// ---- the sun ------------------------------------------------------------------------------------

// From the Astronomical Almanac's low-precision formulas for the sun's place in the sky.
void solarPosition(const Sun& s, double& azimuth, double& altitude) {
  const int a = (14 - s.month) / 12, y = s.year + 4800 - a, m = s.month + 12 * a - 3;
  const long jdn = s.day + (153 * m + 2) / 5 + 365L * y + y / 4 - y / 100 + y / 400 - 32045;
  const double n = double(jdn) - 0.5 + (s.hours - s.zone) / 24 - 2451545.0;
  const double g = rad(std::fmod(357.528 + 0.9856003 * n, 360.0));
  const double lam = rad(std::fmod(280.460 + 0.9856474 * n, 360.0) + 1.915 * std::sin(g) + 0.020 * std::sin(2 * g));
  const double eps = rad(23.439 - 0.0000004 * n);
  const double ra = std::atan2(std::cos(eps) * std::sin(lam), std::cos(lam)), dec = std::asin(std::sin(eps) * std::sin(lam));
  const double gmst = std::fmod(280.46061837 + 360.98564736629 * n, 360.0);
  const double ha = rad(gmst + s.longitude) - ra, la = rad(s.latitude);
  altitude = deg(std::asin(std::clamp(std::sin(la) * std::sin(dec) + std::cos(la) * std::cos(dec) * std::cos(ha), -1.0, 1.0)));
  azimuth = std::fmod(deg(std::atan2(-std::sin(ha) * std::cos(dec), std::cos(la) * std::sin(dec) - std::sin(la) * std::cos(dec) * std::cos(ha))) + 360.0, 360.0);
}

Vec3 towards(const Sun& s) {
  double az = s.azimuth, al = s.altitude;
  if (!s.byHand) solarPosition(s, az, al);
  const double t = rad(az + s.north);
  return {std::sin(t) * std::cos(rad(al)), std::cos(t) * std::cos(rad(al)), std::sin(rad(al))};
}

Vec3 sunColor(const Sun& s) {
  if (!s.on) return {};
  const double z = towards(s).z;
  if (z <= 0) return {};
  // More air to cross, less blue left; at the starting height it is a warm white.
  const double air = std::min(1 / (z + 0.02) - 1 / 0.72, 12.0);
  return Vec3{1.0 * std::exp(-0.045 * air), 0.965 * std::exp(-0.10 * air), 0.90 * std::exp(-0.22 * air)} * (2.4 * s.strength / 100);
}

Sun sun(const Document& doc) {
  const json j = get(doc, "render.sun");
  Sun s;
  s.on = j.value("on", s.on), s.byHand = j.value("byHand", s.byHand), s.azimuth = j.value("azimuth", s.azimuth), s.altitude = j.value("altitude", s.altitude);
  s.year = j.value("year", s.year), s.month = std::clamp(j.value("month", s.month), 1, 12), s.day = std::clamp(j.value("day", s.day), 1, 31), s.hours = j.value("hours", s.hours), s.zone = j.value("zone", s.zone);
  s.latitude = j.value("latitude", s.latitude), s.longitude = j.value("longitude", s.longitude), s.north = j.value("north", s.north), s.strength = j.value("strength", s.strength);
  return s;
}
void setSun(Document& doc, const Sun& s) {
  if (s == sun(doc)) return;
  put(doc, "render.sun", {{"on", s.on}, {"byHand", s.byHand}, {"azimuth", s.azimuth}, {"altitude", s.altitude}, {"year", s.year}, {"month", s.month}, {"day", s.day}, {"hours", s.hours},
                          {"zone", s.zone}, {"latitude", s.latitude}, {"longitude", s.longitude}, {"north", s.north}, {"strength", s.strength}});
}

// ---- surroundings ----------------------------------------------------------------------------------

const char* surroundingsName(Surroundings::Kind k) {
  static const char* n[] = {"Studio", "Sky", "Plain", "Gradient", "Picture"};
  return n[int(k)];
}

Surroundings surroundings(const Document& doc) {
  const json j = get(doc, "render.surroundings");
  Surroundings s;
  s.kind = Surroundings::Kind(std::clamp(j.value("kind", 0), 0, 4));
  if (j.contains("top")) s.top = Color::fromHex(j.value("top", std::string()));
  if (j.contains("bottom")) s.bottom = Color::fromHex(j.value("bottom", std::string()));
  s.picture = j.value("picture", s.picture), s.strength = j.value("strength", s.strength), s.turn = j.value("turn", s.turn);
  return s;
}
void setSurroundings(Document& doc, const Surroundings& s) {
  if (s == surroundings(doc)) return;
  put(doc, "render.surroundings", {{"kind", int(s.kind)}, {"top", s.top.toHex()}, {"bottom", s.bottom.toHex()}, {"picture", s.picture}, {"strength", s.strength}, {"turn", s.turn}});
}

Vec3 skyAt(const Surroundings& s, const Sun& sun, const Vec3& d0, double rough) {
  const double k = s.strength / 100, t = rad(-s.turn);
  const Vec3 d{d0.x * std::cos(t) - d0.y * std::sin(t), d0.x * std::sin(t) + d0.y * std::cos(t), d0.z};
  if (s.kind == Surroundings::Plain) return linear(s.top) * k;
  if (s.kind == Surroundings::Gradient || s.kind == Surroundings::Picture) return mix(linear(s.bottom), linear(s.top), smooth(-0.25, 0.6, d.z)) * k;
  if (s.kind == Surroundings::Sky) {
    // A clear sky: deep blue above, pale at the horizon, warm round a low sun; dark when it has set.
    const Vec3 to = towards(sun);
    const double day = smooth(-0.12, 0.25, to.z), low = 1 - smooth(0.05, 0.45, to.z), near = std::max(d0.dot(to), 0.0);
    Vec3 zenith = mix({0.012, 0.018, 0.045}, {0.13, 0.27, 0.62}, day), horizon = mix({0.03, 0.035, 0.06}, mix({0.62, 0.74, 0.90}, {0.95, 0.62, 0.38}, low * 0.7), day);
    const double up = std::clamp(d.z, 0.0, 1.0);
    Vec3 c = mix(horizon, zenith, std::pow(up, 0.45));
    c += Vec3{1.0, 0.85, 0.62} * (day * (0.45 * std::pow(near, 12) + 0.25 * low * std::pow(near, 3)));
    if (d.z < 0) c = mix(c, Vec3{0.24, 0.22, 0.19} * (0.15 + 0.85 * day), smooth(0, 0.08 + rough * 0.4, -d.z));
    return c * k;
  }
  // Studio: a photographer's daylight, a soft sky over a pale ground with two large windows and one overhead.
  // The same as the Rendered views' own shader.
  const double up = std::clamp(d.z, -1.0, 1.0);
  const Vec3 horizon{0.86, 0.89, 0.93}, zenith{0.42, 0.58, 0.82}, floor{0.52, 0.51, 0.49};
  Vec3 c = up >= 0 ? mix(horizon, zenith, std::pow(up, 0.6)) : mix(horizon, floor, std::pow(-up, 0.4));
  const double edge = 0.03 + rough * 0.5;
  c = c * (0.62 + 0.38 * smooth(-edge, edge, d.z));
  c = mix(c, {0.66, 0.70, 0.75}, std::min(1.0, rough * rough * 1.4));
  auto box = [&](const Vec3& to, const Vec3& side, double hx, double hy) {
    const double f = d.dot(to);
    if (f <= 0.05) return 0.0;
    const Vec3 u = to.cross(side);
    const double qx = std::abs(d.dot(side) / f), qy = std::abs(d.dot(u) / f), e = 0.04 + rough * 1.2;
    auto fall = [&](double h, double q) { return 1 - smooth(std::max(h - e, 0.0), h + e, q); };
    return fall(hx, qx) * fall(hy, qy) * (hx * hy) / ((hx + rough) * (hy + rough));
  };
  const double w = box(Vec3{-0.62, -0.62, 0.48}.normalized(), Vec3{0.62, -0.62, 0}.normalized(), 0.55, 0.38) * 1.5 + box(Vec3{0.80, -0.35, 0.35}.normalized(), Vec3{0.35, 0.80, 0}.normalized(), 0.22, 0.50) * 0.9 +
                   box({0, 0, 1}, {1, 0, 0}, 0.5, 0.5) * 0.5;
  return (c + Vec3{1.0, 0.98, 0.94} * w) * k;
}

Ground ground(const Document& doc) {
  const json j = get(doc, "render.ground");
  Ground g;
  g.on = j.value("on", g.on), g.automatic = j.value("automatic", g.automatic), g.height = j.value("height", g.height), g.material = j.value("material", g.material), g.shadowOnly = j.value("shadowOnly", g.shadowOnly);
  return g;
}
void setGround(Document& doc, const Ground& g) {
  if (g == ground(doc)) return;
  put(doc, "render.ground", {{"on", g.on}, {"automatic", g.automatic}, {"height", g.height}, {"material", g.material}, {"shadowOnly", g.shadowOnly}});
}

Settings settings(const Document& doc) {
  const json j = get(doc, "render.settings");
  Settings s;
  s.width = std::clamp(j.value("width", 0), 0, 16384), s.height = std::clamp(j.value("height", 0), 0, 16384), s.passes = std::clamp(j.value("passes", s.passes), 1, 100000), s.bounces = std::clamp(j.value("bounces", s.bounces), 1, 64);
  s.clean = j.value("clean", s.clean), s.clearBackground = j.value("clearBackground", s.clearBackground), s.exposure = j.value("exposure", s.exposure), s.focus = j.value("focus", s.focus), s.aperture = j.value("aperture", s.aperture);
  return s;
}
void setSettings(Document& doc, const Settings& s) {
  if (s == settings(doc)) return;
  put(doc, "render.settings", {{"width", s.width}, {"height", s.height}, {"passes", s.passes}, {"bounces", s.bounces}, {"clean", s.clean}, {"clearBackground", s.clearBackground}, {"exposure", s.exposure}, {"focus", s.focus}, {"aperture", s.aperture}});
}

}  // namespace ak::lighting
