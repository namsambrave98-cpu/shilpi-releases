#include <akriti/cplanes.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ak::cplanes {

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;

Vec3 flat(const Vec3& v, const Vec3& n) { return v - n * v.dot(n); }

Vec3 turned(const Vec3& v, const Vec3& axis, double degrees) {
  const double c = std::cos(degrees * kDeg), s = std::sin(degrees * kDeg);
  return v * c + axis.cross(v) * s + axis * (axis.dot(v) * (1 - c));
}

Plane make(const Vec3& origin, const Vec3& x, const Vec3& n) {
  return {origin, x, n.cross(x).normalized()};
}

// The world direction, of the six, that lies closest along `v`.
Vec3 worldAxis(const Vec3& v) {
  const double ax = std::abs(v.x), ay = std::abs(v.y), az = std::abs(v.z);
  if (ax >= ay && ax >= az) return {v.x < 0 ? -1.0 : 1.0, 0, 0};
  if (ay >= az) return {0, v.y < 0 ? -1.0 : 1.0, 0};
  return {0, 0, v.z < 0 ? -1.0 : 1.0};
}

}  // namespace

Plane fromNormal(const Vec3& origin, const Vec3& normal) {
  const Vec3 n = normal.normalized();
  Vec3 x = Vec3{0, 0, 1}.cross(n);
  if (x.length() < 1e-6) x = flat({1, 0, 0}, n);
  return make(origin, x.normalized(), n);
}

std::optional<Plane> standard(const std::string& name) {
  std::string s = name;
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  if (s == "top") return Plane::worldXY();
  if (s == "bottom") return Plane{{0, 0, 0}, {1, 0, 0}, {0, -1, 0}};
  if (s == "front") return Plane::worldXZ();
  if (s == "back") return Plane{{0, 0, 0}, {-1, 0, 0}, {0, 0, 1}};
  if (s == "right") return Plane::worldYZ();
  if (s == "left") return Plane{{0, 0, 0}, {0, -1, 0}, {0, 0, 1}};
  return std::nullopt;
}

Plane elevated(const Plane& p, double distance) {
  Plane q = p;
  q.origin = p.origin + p.normal() * distance;
  return q;
}

Plane through(const Plane& p, const Vec3& point) { return elevated(p, (point - p.origin).dot(p.normal())); }

Plane rotated(const Plane& p, const Vec3& a, const Vec3& b, double degrees) {
  if ((b - a).length() < 1e-12) return p;
  const Vec3 axis = (b - a).normalized();
  return {a + turned(p.origin - a, axis, degrees), turned(p.xAxis, axis, degrees), turned(p.yAxis, axis, degrees)};
}

Plane flipped(const Plane& p) { return {p.origin, p.xAxis, p.yAxis * -1.0}; }

std::optional<Plane> vertical(const Plane& current, const Vec3& origin, const Vec3& xPoint) {
  const Vec3 up = current.normal();
  const Vec3 x = flat(xPoint - origin, up);
  if (x.length() < 1e-9) return std::nullopt;
  return Plane{origin, x.normalized(), up};
}

std::optional<Plane> zAxis(const Vec3& origin, const Vec3& zPoint) {
  if ((zPoint - origin).length() < 1e-9) return std::nullopt;
  return fromNormal(origin, zPoint - origin);
}

Plane aligned(const Vec3& origin, const Vec3& normal, Align mode, const Vec3& objectX, const Vec3& viewUp) {
  const Vec3 n = normal.normalized();
  const Plane level = fromNormal(origin, n);
  Vec3 x{0, 0, 0};
  if (mode == Align::Object) {
    x = flat(objectX, n);
  } else if (mode == Align::World) {
    // x along the world direction that the face can hold best.
    x = flat(worldAxis(level.xAxis), n);
  } else {
    const Vec3 y = flat(viewUp, n);
    if (y.length() > 1e-6) x = y.normalized().cross(n);
  }
  if (x.length() < 1e-6) x = level.xAxis;
  return make(origin, x.normalized(), n);
}

}  // namespace ak::cplanes
