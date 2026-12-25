#include <akriti/calc.hpp>

#include <cctype>
#include <cmath>
#include <cstdlib>

namespace ak::calc {

namespace {

constexpr double kPi = 3.14159265358979323846;

// An angle value is held in radians and marked; a length value is held in the file's unit.
struct Value {
  double v = 0;
  bool angle = false;
};

struct Parser {
  const std::string& s;
  bool forAngle;
  LengthUnit file;
  std::size_t i = 0;
  int depth = 0;
  bool bad = false;

  char peek(std::size_t k = 0) const { return i + k < s.size() ? s[i + k] : '\0'; }
  bool take(char c) {
    if (peek() != c) return false;
    ++i;
    return true;
  }
  Value fail() {
    bad = true;
    return {};
  }

  Value sum() {
    if (++depth > 64) return fail();
    Value a = product();
    while (!bad && (peek() == '+' || peek() == '-')) {
      const char op = s[i++];
      const Value b = product();
      // In an angle, a bare number beside one in radians is in degrees.
      double x = a.v, y = b.v;
      if (forAngle && a.angle != b.angle) (a.angle ? y : x) *= kPi / 180;
      a = {op == '+' ? x + y : x - y, a.angle || b.angle};
    }
    --depth;
    return a;
  }
  Value product() {
    Value a = factor();
    while (!bad && (peek() == '*' || peek() == '/')) {
      const char op = s[i++];
      const Value b = factor();
      if (op == '/' && b.v == 0) return fail();
      a = {op == '*' ? a.v * b.v : a.v / b.v, a.angle || b.angle};
    }
    return a;
  }
  Value factor() {
    if (take('-')) {
      Value a = factor();
      a.v = -a.v;
      return a;
    }
    if (take('+')) return factor();
    if (++depth > 64) return fail();
    Value a = primary();
    --depth;
    return a;
  }

  std::string word() {
    std::string w;
    while (std::isalpha((unsigned char)peek())) w += char(std::tolower((unsigned char)s[i++]));
    return w;
  }
  bool number(double& v) {
    const std::size_t a = i;
    while (std::isdigit((unsigned char)peek())) ++i;
    if (take('.'))
      while (std::isdigit((unsigned char)peek())) ++i;
    if (i == a || (i == a + 1 && s[a] == '.')) return false;
    // An exponent: 1.2e10. (Not the e of a word.)
    if ((peek() == 'e' || peek() == 'E') && (std::isdigit((unsigned char)peek(1)) || ((peek(1) == '-' || peek(1) == '+') && std::isdigit((unsigned char)peek(2))))) {
      i += 2;
      while (std::isdigit((unsigned char)peek())) ++i;
    }
    v = std::strtod(s.substr(a, i - a).c_str(), nullptr);
    return true;
  }

  // The unit written after a number or a bracket, if any.
  Value suffix(Value a) {
    const std::size_t back = i;
    if (peek() == '\'' || peek() == '"') {
      const char q = s[i++];
      if (forAngle) return {a.v / (q == '\'' ? 60 : 3600) * kPi / 180, true};
      return {a.v * (q == '\'' ? 304.8 : 25.4) / unitToMm(file), a.angle};
    }
    if (peek() == '\xC2' && peek(1) == '\xB0') {  // the degree sign
      i += 2;
      return dms(a.v);
    }
    const std::string u = word();
    if (u.empty()) return a;
    if (u == "d" || u == "deg" || u == "degree" || u == "degrees") return dms(a.v);
    if (u == "radian" || u == "radians" || u == "rad") return {a.v, true};
    if (u == "grad" || u == "grade" || u == "grads" || u == "gradian" || u == "gradians") return {a.v * kPi / 200, true};
    double mm = 0;
    if (u == "um") mm = 0.001;
    else if (u == "km") mm = 1e6;
    else if (auto n = unitFromName(u)) mm = unitToMm(*n);
    if (mm > 0 && !forAngle) return {a.v * mm / unitToMm(file), a.angle};
    i = back;
    bad = true;
    return a;
  }
  // 15d, then maybe minutes and seconds: 15d30'22.5"
  Value dms(double degrees) {
    double minutes = 0, seconds = 0, v = 0;
    std::size_t back = i;
    if (number(v) && take('\'')) minutes = v, back = i;
    else i = back;
    if (number(v) && take('"')) seconds = v;
    else i = back;
    const double sign = degrees < 0 ? -1 : 1;
    return {(degrees + sign * (minutes / 60 + seconds / 3600)) * kPi / 180, true};
  }

  Value primary() {
    if (take('(')) {
      const Value a = sum();
      if (!take(')')) return fail();
      return suffix(a);
    }
    if (peek() == '\xCF' && peek(1) == '\x80') {  // the letter pi
      i += 2;
      return suffix({kPi, false});
    }
    double v;
    if (number(v)) return suffix({v, false});
    std::string name = word();
    while (!name.empty() && std::isdigit((unsigned char)peek())) name += s[i++];  // log10, atan2
    if (name == "pi") return suffix({kPi, false});
    if (!take('(')) return fail();
    const Value a = sum();
    Value b;
    bool two = false;
    if (take(',')) b = sum(), two = true;
    if (!take(')') || bad) return fail();
    if (name == "pow" || name == "atan2") {
      if (!two) return fail();
      return name == "pow" ? Value{std::pow(a.v, b.v), false} : suffix({std::atan2(a.v, b.v), forAngle});
    }
    if (two) return fail();
    const double x = a.v;  // radians when it was written with an angle unit
    if (name == "sin") return suffix({std::sin(x), false});
    if (name == "cos") return suffix({std::cos(x), false});
    if (name == "tan") return suffix({std::tan(x), false});
    if (name == "asin") return suffix({std::asin(x), forAngle});
    if (name == "acos") return suffix({std::acos(x), forAngle});
    if (name == "atan") return suffix({std::atan(x), forAngle});
    if (name == "ln") return suffix({std::log(x), false});
    if (name == "log10") return suffix({std::log10(x), false});
    if (name == "exp") return suffix({std::exp(x), false});
    if (name == "sinh") return suffix({std::sinh(x), false});
    if (name == "cosh") return suffix({std::cosh(x), false});
    if (name == "tanh") return suffix({std::tanh(x), false});
    if (name == "sqrt") return suffix({std::sqrt(x), false});
    return fail();
  }
};

std::optional<double> run(const std::string& text, bool forAngle, LengthUnit file) {
  if (text.empty() || text.size() > 512) return std::nullopt;
  // 1-3/4 is one and three quarters, not a subtraction.
  {
    std::size_t k = text[0] == '-' || text[0] == '+' ? 1 : 0;
    auto digits = [&] {
      const std::size_t a = k;
      while (k < text.size() && std::isdigit((unsigned char)text[k])) ++k;
      return k > a ? std::strtod(text.substr(a, k - a).c_str(), nullptr) : -1.0;
    };
    const double whole = digits();
    if (whole >= 0 && k < text.size() && text[k] == '-') {
      ++k;
      const double n = digits();
      if (n >= 0 && k < text.size() && text[k] == '/') {
        ++k;
        const double d = digits();
        if (d > 0 && k == text.size()) return (text[0] == '-' ? -1 : 1) * (whole + n / d);
      }
    }
  }
  Parser p{text, forAngle, file};
  const Value v = p.sum();
  if (p.bad || p.i != text.size()) return std::nullopt;
  const double out = forAngle && v.angle ? v.v * 180 / kPi : v.v;
  if (!std::isfinite(out)) return std::nullopt;
  return out;
}

}  // namespace

std::optional<double> length(const std::string& text, LengthUnit file) { return run(text, false, file); }
std::optional<double> angle(const std::string& text) { return run(text, true, LengthUnit::Millimetre); }

}  // namespace ak::calc
