#include <akriti/types.hpp>

#include <cstdio>

namespace ak {

std::string Color::toHex() const {
  char buf[16];
  std::snprintf(buf, sizeof buf, "#%02x%02x%02x", r, g, b);
  return buf;
}

Color Color::fromHex(const std::string& hex, Color fallback) {
  std::string h = hex;
  if (!h.empty() && h[0] == '#') h = h.substr(1);
  if (h.size() != 6) return fallback;
  unsigned v = 0;
  if (std::sscanf(h.c_str(), "%06x", &v) != 1) return fallback;
  return Color{static_cast<std::uint8_t>((v >> 16) & 255), static_cast<std::uint8_t>((v >> 8) & 255),
               static_cast<std::uint8_t>(v & 255), 255};
}

const char* unitName(LengthUnit u) {
  switch (u) {
    case LengthUnit::Millimetre: return "mm";
    case LengthUnit::Centimetre: return "cm";
    case LengthUnit::Metre: return "m";
    case LengthUnit::Inch: return "in";
    case LengthUnit::Foot: return "ft";
  }
  return "mm";
}

double unitToMm(LengthUnit u) {
  switch (u) {
    case LengthUnit::Millimetre: return 1.0;
    case LengthUnit::Centimetre: return 10.0;
    case LengthUnit::Metre: return 1000.0;
    case LengthUnit::Inch: return 25.4;
    case LengthUnit::Foot: return 304.8;
  }
  return 1.0;
}

}  // namespace ak

namespace ak {
Color Color::fromHex(const std::string& hex) { return fromHex(hex, Color{}); }
}  // namespace ak
