// Akriti core: basic value types.
// All model coordinates are millimetres stored as doubles. The GPU only ever
// sees coordinates relative to a nearby local origin (see render/), so the
// 0.001 mm jewellery range and the 100 m+ site range both stay exact.
#pragma once

#include <optional>
#include <string>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace ak {

using ObjectId = std::uint64_t;
using LayerId = std::uint32_t;
constexpr ObjectId kNoObject = 0;

struct Vec3 {
  double x = 0, y = 0, z = 0;
  constexpr Vec3() = default;
  constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
  Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
  Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
  Vec3 operator-() const { return {-x, -y, -z}; }
  Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
  Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
  bool operator==(const Vec3&) const = default;
  double dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
  Vec3 cross(const Vec3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
  double length() const { return std::sqrt(dot(*this)); }
  Vec3 normalized() const { double l = length(); return l > 0 ? *this / l : Vec3{}; }
};

struct BBox {
  Vec3 min{1e300, 1e300, 1e300};
  Vec3 max{-1e300, -1e300, -1e300};
  bool valid() const { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
  void add(const Vec3& p) {
    min = {std::fmin(min.x, p.x), std::fmin(min.y, p.y), std::fmin(min.z, p.z)};
    max = {std::fmax(max.x, p.x), std::fmax(max.y, p.y), std::fmax(max.z, p.z)};
  }
  void add(const BBox& b) { if (b.valid()) { add(b.min); add(b.max); } }
  Vec3 center() const { return (min + max) * 0.5; }
  Vec3 size() const { return max - min; }
  double diagonal() const { return valid() ? size().length() : 0.0; }
};

struct Color {
  std::uint8_t r = 200, g = 200, b = 200, a = 255;
  bool operator==(const Color&) const = default;
  std::array<float, 4> toFloat() const { return {r / 255.f, g / 255.f, b / 255.f, a / 255.f}; }
  std::string toHex() const;
  static Color fromHex(const std::string& hex, Color fallback);
  static Color fromHex(const std::string& hex);
};

// A construction plane: origin plus orthonormal axes.
struct Plane {
  Vec3 origin{0, 0, 0};
  Vec3 xAxis{1, 0, 0};
  Vec3 yAxis{0, 1, 0};
  Vec3 normal() const { return xAxis.cross(yAxis).normalized(); }
  Vec3 toWorld(double u, double v, double w = 0) const { return origin + xAxis * u + yAxis * v + normal() * w; }
  static Plane worldXY() { return {}; }
  static Plane worldXZ() { return {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}}; }
  static Plane worldYZ() { return {{0, 0, 0}, {0, 1, 0}, {0, 0, 1}}; }
  bool operator==(const Plane&) const = default;
};

enum class LengthUnit { Millimetre, Centimetre, Metre, Inch, Foot };
const char* unitName(LengthUnit u);
double unitToMm(LengthUnit u);
// "mm", "millimetres", "Meters", "inch", "feet", "'" ... ; nothing for anything else.
std::optional<LengthUnit> unitFromName(const std::string& s);
// A length with its unit written, in millimetres: 5mm, 2.5cm, 1.2m, 4', 6", 4'6", 5'-6 1/2", 1m50cm.
// Nothing for a number with no unit, or for anything else.
std::optional<double> lengthInMm(const std::string& s);
// A typed length in a file whose unit is `file`: a plain number is in that unit already.
bool parseLengthText(const std::string& s, LengthUnit file, double& out);

}  // namespace ak
