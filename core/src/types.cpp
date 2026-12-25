#include <initializer_list>
#include <cstdlib>
#include <cctype>
#include <akriti/types.hpp>
#include <akriti/calc.hpp>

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
std::optional<LengthUnit> unitFromName(const std::string& s) {
  std::string t;
  for (char c : s) t += char(std::tolower((unsigned char)c));
  auto is = [&](std::initializer_list<const char*> names) {
    for (const char* n : names)
      if (t == n) return true;
    return false;
  };
  if (is({"mm", "millimetre", "millimetres", "millimeter", "millimeters"})) return LengthUnit::Millimetre;
  if (is({"cm", "centimetre", "centimetres", "centimeter", "centimeters"})) return LengthUnit::Centimetre;
  if (is({"m", "metre", "metres", "meter", "meters"})) return LengthUnit::Metre;
  if (is({"in", "inch", "inches", "\""})) return LengthUnit::Inch;
  if (is({"ft", "foot", "feet", "'"})) return LengthUnit::Foot;
  return std::nullopt;
}

std::optional<double> lengthInMm(const std::string& in) {
  std::size_t i = 0;
  auto peek = [&](std::size_t k = 0) { return i + k < in.size() ? in[i + k] : '\0'; };
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  auto spaces = [&] {
    while (peek() == ' ') ++i;
  };
  auto number = [&](double& v) {
    const std::size_t a = i;
    while (digit(peek())) ++i;
    if (peek() == '.') ++i;
    while (digit(peek())) ++i;
    const std::string t = in.substr(a, i - a);
    if (t.empty() || t == ".") return false;
    v = std::strtod(t.c_str(), nullptr);
    return true;
  };
  spaces();
  double sign = 1;
  if (peek() == '-' || peek() == '+') sign = in[i++] == '-' ? -1 : 1;
  double total = 0;
  bool any = false, feet = false;
  while (true) {
    double v = 0;
    if (!number(v)) return std::nullopt;
    if (peek() == '/') {  // 1/2
      ++i;
      double d = 0;
      if (!number(d) || d == 0) return std::nullopt;
      v /= d;
    } else if ((peek() == ' ' || peek() == '-') && digit(peek(1))) {  // 6 1/2, 6-1/2
      const std::size_t back = i;
      ++i;
      double n = 0, d = 0;
      if (number(n) && peek() == '/' && (++i, number(d)) && d != 0) v += n / d;
      else i = back;
    }
    spaces();
    std::string unit;
    if (peek() == '\'' && peek(1) == '\'') unit = "\"", i += 2;
    else if (peek() == '\'' || peek() == '"') unit = std::string(1, in[i++]);
    else
      while (std::isalpha((unsigned char)peek())) unit += char(std::tolower((unsigned char)in[i++]));
    double mm = 0;
    if (unit.empty()) {
      // The inches after feet need no mark: 4'6
      if (!feet || i < in.size()) return std::nullopt;
      mm = 25.4;
    } else if (unit == "um") {
      mm = 0.001;
    } else if (unit == "km") {
      mm = 1e6;
    } else if (auto u = unitFromName(unit)) {
      mm = unitToMm(*u);
    } else {
      return std::nullopt;
    }
    total += v * mm;
    any = true;
    feet = mm == 304.8;
    spaces();
    if (i >= in.size()) break;
    if (peek() == '-') ++i, spaces();
  }
  if (!any) return std::nullopt;
  return sign * total;
}

bool parseLengthText(const std::string& s, LengthUnit file, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (end == s.c_str() + s.size()) {
    out = v;
    return true;
  }
  if (auto mm = lengthInMm(s)) {
    out = *mm / unitToMm(file);
    return true;
  }
  if (auto v2 = calc::length(s, file)) {  // a formula: 2*25, 10*sin(30degrees), 1-3/4
    out = *v2;
    return true;
  }
  return false;
}

}  // namespace ak
