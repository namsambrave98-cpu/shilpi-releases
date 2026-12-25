// Akriti core: fields in text, %<...>%: facts about the file, its pages and objects, and sums with them.
#include "annotation_internal.hpp"

#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layouts.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <stdexcept>

namespace ak::annotation {

namespace {

const char* const kUnknown = "####";

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string upper(std::string s) {
  for (auto& c : s) c = char(std::toupper((unsigned char)c));
  return s;
}

std::string dateText(std::time_t t, const std::string& format) {
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  static const std::pair<const char*, const char*> parts[] = {{"yyyy", "%Y"}, {"MMMM", "%B"}, {"MMM", "%b"}, {"MM", "%m"}, {"M", "%m0"}, {"dddd", "%A"}, {"ddd", "%a"},
                                                              {"dd", "%d"}, {"d", "%d0"}, {"yy", "%y"}, {"HH", "%H"}, {"H", "%H0"}, {"hh", "%I"}, {"h", "%I0"},
                                                              {"mm", "%M"}, {"ss", "%S"}, {"tt", "%p"}};
  std::string out;
  for (std::size_t i = 0; i < format.size();) {
    bool hit = false;
    if (format[i] == '\'') {   // words as they stand
      auto e = format.find('\'', i + 1);
      if (e != std::string::npos) {
        out += format.substr(i + 1, e - i - 1), i = e + 1;
        continue;
      }
    }
    for (auto& [k, f] : parts)
      if (format.compare(i, std::strlen(k), k) == 0) {
        char b[64];
        const bool one = std::strlen(f) == 3;   // without the zero in front
        std::strftime(b, sizeof b, std::string(f, 2).c_str(), &tm);
        out += one && b[0] == '0' ? b + 1 : b;
        i += std::strlen(k), hit = true;
        break;
      }
    if (!hit) out += format[i++];
  }
  return out;
}
// The usual short date of a region: "en-US" is 12/25/2026, most others 25/12/2026.
std::string usualDate(const std::string& region) {
  const auto r = lower(region);
  return r == "en-us" ? "M/d/yyyy" : r == "sv-se" || r == "en-ca" || r == "zh-cn" ? "yyyy-MM-dd" : r == "de-de" || r == "ru-ru" ? "dd.MM.yyyy" : "dd/MM/yyyy";
}

// A value on its way through a sum. Lengths, areas and volumes stay in the file's unit until they are written.
struct Value {
  bool text = false;
  std::string s;
  double n = 0;
  int power = 0;                 // 0 a plain number, 1 a length, 2 an area, 3 a volume
  std::string unit;              // written in this unit, not the style's
};
Value plain(double n) { return {false, "", n, 0, ""}; }
Value words(std::string s) { return {true, std::move(s), 0, 0, ""}; }

struct Reader {
  const Document& doc;
  const Annotation& a;
  std::string src;
  std::size_t p = 0;

  [[noreturn]] void fail() const { throw std::runtime_error("the field cannot be read"); }
  void space() { while (p < src.size() && std::isspace((unsigned char)src[p])) ++p; }
  bool take(char c) {
    space();
    if (p < src.size() && src[p] == c) return ++p, true;
    return false;
  }

  Annotation in(const Value& v) const {
    Annotation b = a;
    if (!v.unit.empty()) b.overrides[v.power == 1 ? "LengthUnits" : "AreaUnits"] = v.unit;
    return b;
  }
  double number(const Value& v) const {
    if (v.text) {
      char* e = nullptr;
      const double d = std::strtod(v.s.c_str(), &e);
      if (v.s.empty() || *e) fail();
      return d;
    }
    if (!v.power) return v.n;
    const Annotation b = in(v);
    const double k = modelMm(b) / unitMm(b, annotation::value(b, v.power == 1 ? "LengthUnits" : "AreaUnits")) * annotation::number(b, "LengthFactor");
    return v.n * std::pow(k, v.power);
  }
  std::string write(const Value& v) const {
    if (v.text) return v.s;
    const Annotation b = in(v);
    if (v.power == 1) return formatLength(b, v.n);
    if (v.power == 2) return formatArea(b, v.n);
    if (v.power == 3) return formatVolume(b, v.n);
    if (!std::isfinite(v.n)) fail();
    return decimal(a, v.n, std::max(1, int(annotation::number(a, "Precision"))));
  }

  Value sum() {
    Value l = product();
    while (true) {
      space();
      if (p >= src.size() || (src[p] != '+' && src[p] != '-')) return l;
      const double sign = src[p++] == '+' ? 1 : -1;
      Value r = product();
      if (sign > 0 && (l.text || r.text)) l = words(write(l) + write(r));
      else if (l.power == r.power && l.unit == r.unit && !l.text && !r.text) l.n += sign * r.n;
      else l = plain(number(l) + sign * number(r));
    }
  }
  Value product() {
    Value l = sign();
    while (true) {
      space();
      if (p >= src.size() || (src[p] != '*' && src[p] != '/' && src[p] != '%')) return l;
      const char op = src[p++];
      if (op == '*' && p < src.size() && src[p] == '*') {
        ++p;
        l = plain(std::pow(number(l), number(sign())));
        continue;
      }
      const bool whole = op == '/' && p < src.size() && src[p] == '/';
      if (whole) ++p;
      Value r = sign();
      if ((op == '/' || op == '%') && number(r) == 0) fail();
      const int power = op == '*' ? l.power + r.power : l.power - r.power;
      if (whole) l = plain(std::floor(number(l) / number(r)));
      else if (op == '%') l = plain(number(l) - std::floor(number(l) / number(r)) * number(r));
      else if (l.text || r.text || !l.unit.empty() != !r.unit.empty() ? (l.power && r.power) || l.text || r.text : power < 0 || power > 3)
        l = plain(op == '*' ? number(l) * number(r) : number(l) / number(r));
      else l = Value{false, "", op == '*' ? l.n * r.n : l.n / r.n, power, power ? (l.power ? l.unit : r.unit) : ""};
    }
  }
  Value sign() {
    if (take('-')) {
      Value v = sign();
      if (v.text) v = plain(number(v));
      v.n = -v.n;
      return v;
    }
    if (take('+')) return sign();
    Value v = one();
    if (take('^')) return plain(std::pow(number(v), number(sign())));
    return v;
  }
  std::string quoted() {
    const char q = src[p++];
    std::string s;
    while (p < src.size() && src[p] != q) s += src[p++];
    if (p >= src.size()) fail();
    ++p;
    return s;
  }
  std::string name() {
    std::string s;
    while (p < src.size() && (std::isalnum((unsigned char)src[p]) || src[p] == '_')) s += src[p++];
    return s;
  }
  Value one() {
    space();
    if (p >= src.size()) fail();
    Value v;
    const char c = src[p];
    if (c == '(') {
      ++p, v = sum();
      if (!take(')')) fail();
    } else if (c == '"' || c == '\'') {
      v = words(quoted());
    } else if (std::isdigit((unsigned char)c) || c == '.') {
      char* e = nullptr;
      v = plain(std::strtod(src.c_str() + p, &e));
      p = std::size_t(e - src.c_str());
    } else if (std::isalpha((unsigned char)c)) {
      std::string n = name();
      if (lower(n) == "math" && take('.')) n = name();
      v = called(lower(n));
    } else {
      fail();
    }
    // What is asked of a value: ModelUnits().upper()
    while (take('.')) {
      const std::string m = lower(name());
      std::vector<Value> with;
      if (!take('(')) fail();
      if (!take(')')) {
        do with.push_back(sum());
        while (take(','));
        if (!take(')')) fail();
      }
      v = asked(v, m, with);
    }
    return v;
  }
  Value asked(const Value& v, const std::string& m, const std::vector<Value>& with) {
    std::string s = write(v);
    if (m == "upper" || m == "toupper") return words(upper(s));
    if (m == "lower" || m == "tolower") return words(lower(s));
    if (m == "strip" || m == "trim") {
      while (!s.empty() && s.back() == ' ') s.pop_back();
      return words(s.substr(std::min(s.find_first_not_of(' '), s.size())));
    }
    if (m == "capitalize" || m == "title") {
      s = lower(s);
      for (std::size_t i = 0; i < s.size(); ++i)
        if (i == 0 || (m == "title" && s[i - 1] == ' ')) s[i] = char(std::toupper((unsigned char)s[i]));
      return words(s);
    }
    if (m == "replace" && with.size() == 2) {
      const std::string from = write(with[0]), to = write(with[1]);
      for (std::size_t q = 0; !from.empty() && (q = s.find(from, q)) != std::string::npos; q += to.size()) s.replace(q, from.size(), to);
      return words(s);
    }
    if (m == "tostring") return with.empty() ? words(s) : words(dotNet(number(v), write(with[0])));
    if (m == "format") return words(python(s, with));
    fail();
  }
  // "0.00", "#,##0.0", "F2", "N0", "D3".
  std::string dotNet(double d, const std::string& f) const {
    if (f.empty()) fail();
    int places = 0, zeros = 1;
    bool group = f.find(',') != std::string::npos;
    if (std::isalpha((unsigned char)f[0])) {
      const int n = f.size() > 1 ? std::atoi(f.c_str() + 1) : 2;
      const char k = char(std::toupper((unsigned char)f[0]));
      if (k == 'D') zeros = f.size() > 1 ? n : 1;
      else if (k == 'F' || k == 'N') places = n, group = k == 'N';
      else fail();
    } else {
      const auto dot = f.find('.');
      zeros = int(std::count(f.begin(), f.begin() + std::ptrdiff_t(std::min(dot, f.size())), '0'));
      if (dot != std::string::npos) places = int(f.size() - dot - 1);
    }
    return digits(d, zeros, std::clamp(places, 0, 9), group);
  }
  static std::string digits(double d, int zeros, int places, bool group) {
    char b[400];
    std::snprintf(b, sizeof b, "%.*f", places, std::abs(d));
    std::string s = b;
    std::size_t whole = std::min(s.find('.'), s.size());
    if (int(whole) < zeros) s.insert(0, std::size_t(std::min(zeros, 60)) - whole, '0'), whole = std::size_t(std::min(zeros, 60));
    if (group)
      for (std::size_t i = whole; i > 3; i -= 3) s.insert(i - 3, 1, ',');
    return d < 0 && s.find_first_not_of("0.,") != std::string::npos ? "-" + s : s;
  }
  // '{:03}'.format(NumPages()): the signs people use, 0 for zeros in front, a width, ',' and '.2f'.
  std::string python(const std::string& f, const std::vector<Value>& with) const {
    std::string out;
    std::size_t next = 0;
    for (std::size_t i = 0; i < f.size(); ++i) {
      if ((f[i] == '{' || f[i] == '}') && i + 1 < f.size() && f[i + 1] == f[i]) {
        out += f[i++];
        continue;
      }
      if (f[i] != '{') {
        out += f[i];
        continue;
      }
      const auto e = f.find('}', i);
      if (e == std::string::npos) fail();
      std::string in = f.substr(i + 1, e - i - 1), spec;
      i = e;
      if (auto c = in.find(':'); c != std::string::npos) spec = in.substr(c + 1), in.resize(c);
      const std::size_t k = in.empty() ? next++ : std::size_t(std::atoi(in.c_str()));
      if (k >= with.size()) fail();
      if (spec.empty()) {
        out += write(with[k]);
        continue;
      }
      const bool zero = spec[0] == '0', group = spec.find(',') != std::string::npos;
      const int width = std::atoi(spec.c_str());
      const auto dot = spec.find('.');
      const char type = std::isalpha((unsigned char)spec.back()) ? spec.back() : 0;
      if (type == 's' || with[k].text) {
        std::string s = write(with[k]);
        if (int(s.size()) < width) s.append(std::size_t(std::min(width, 200)) - s.size(), ' ');
        out += s;
        continue;
      }
      double d = number(with[k]);
      if (type == '%') d *= 100;
      const int places = dot != std::string::npos ? std::clamp(std::atoi(spec.c_str() + dot + 1), 0, 9) : type == 'f' ? 6 : d == std::round(d) ? 0 : 3;
      std::string s = digits(d, 1, places, group);
      if (spec.back() == '%') s = digits(d * 100, 1, places, group) + "%";
      const std::size_t minus = s[0] == '-' ? 1 : 0;
      if (int(s.size()) < width) s.insert(zero ? minus : 0, std::size_t(std::min(width, 200)) - s.size(), zero ? '0' : ' ');
      out += s;
    }
    return out;
  }

  // What stands between the brackets of a fact: "a","b", also without quotes.
  std::vector<std::string> facts() {
    std::vector<std::string> out;
    if (!take('(')) return out;
    std::string cur;
    char quote = 0;
    bool any = false;
    for (; p < src.size(); ++p) {
      const char c = src[p];
      if (quote) {
        if (c == quote) quote = 0;
        else cur += c;
      } else if (c == '"' || c == '\'') {
        quote = c, any = true;
      } else if (c == ',') {
        out.push_back(cur), cur.clear(), any = true;
      } else if (c == ')') {
        ++p;
        while (!cur.empty() && cur.back() == ' ' ) cur.pop_back();
        if (any || !cur.empty()) out.push_back(cur);
        return out;
      } else if (c != ' ' || !cur.empty()) {
        cur += c, any = true;
      }
    }
    fail();
  }

  Value called(const std::string& n) {
    using F = double (*)(double);
    static const std::map<std::string, F> maths = {{"sin", std::sin}, {"cos", std::cos}, {"tan", std::tan}, {"asin", std::asin}, {"acos", std::acos}, {"atan", std::atan},
                                                   {"sqrt", std::sqrt}, {"ceil", std::ceil}, {"floor", std::floor}, {"trunc", std::trunc}, {"int", std::trunc}, {"fabs", std::fabs}, {"abs", std::fabs}, {"exp", std::exp},
                                                   {"log", std::log}, {"log10", std::log10}, {"radians", [](double d) { return d * 3.14159265358979323846 / 180; }},
                                                   {"degrees", [](double d) { return d * 180 / 3.14159265358979323846; }}, {"float", [](double d) { return d; }}};
    if (n == "pi") return plain(3.14159265358979323846);
    if (n == "round" || n == "min" || n == "max" || n == "pow" || n == "str" || maths.count(n)) {
      std::vector<Value> with;
      if (!take('(')) fail();
      do with.push_back(sum());
      while (take(','));
      if (!take(')')) fail();
      if (n == "str") return words(write(with[0]));
      const double x = number(with[0]), y = with.size() > 1 ? number(with[1]) : 0;
      if (n == "round") {
        const double k = std::pow(10.0, std::clamp(y, -9.0, 9.0));
        Value v = plain(std::round(x * k) / k);
        return y > 0 ? words(decimal(a, v.n, int(y))) : v;
      }
      if (n == "pow") return plain(std::pow(x, y));
      if (n == "min" || n == "max") {
        double m = x;
        for (auto& w : with) m = n == "min" ? std::min(m, number(w)) : std::max(m, number(w));
        return plain(m);
      }
      return plain(maths.at(n)(x));
    }
    return fact(n, facts());
  }

  ObjectPtr named(const std::string& s) const {
    if (s.empty()) return nullptr;
    if (s[0] == '#') return doc.get(ObjectId(std::strtoull(s.c_str() + 1, nullptr, 10)));
    for (auto& [id, o] : doc.state().objects)
      if (o->name == s) return o;
    return nullptr;
  }
  static std::string unitNamed(const std::string& s) {
    auto u = unitFromName(s);
    if (!u) return {};
    return *u == LengthUnit::Centimetre ? "Centimetres" : *u == LengthUnit::Metre ? "Metres" : *u == LengthUnit::Inch ? "Inches" : *u == LengthUnit::Foot ? "Feet" : "Millimetres";
  }
  std::string scaleOf(const Object& o, const std::string& form) const {
    if (!o.detail || !o.detail->isParallel()) fail();
    const double k = o.detail->scale * unitToMm(doc.state().units);  // real mm for one mm of paper
    auto short_ = [](double v) {
      char b[32];
      std::snprintf(b, sizeof b, "%.4g", v);
      return std::string(b);
    };
    if (form == "1:#") return k >= 1 - 1e-9 ? "1:" + short_(k) : short_(1 / k) + ":1";
    if (form == "#:1") return short_(1 / k) + ":1";
    if (form == "1=#") return "1\" = " + short_(k / 12) + "'";
    if (form == "#=1" || form == "#=1-0") return fraction(12 / k, 64) + "\" = 1'" + (form == "#=1-0" ? "-0\"" : "");
    return short_(1 / k);
  }

  Value fact(const std::string& n, const std::vector<std::string>& arg) {
    auto at = [&](std::size_t i) { return i < arg.size() ? arg[i] : std::string(); };
    const auto& st = doc.state();
    if (n == "date") return words(dateText(std::time(nullptr), at(0).empty() ? usualDate(at(1)) : at(0)));
    if (n == "datemodified") {
      std::time_t when = std::time(nullptr);
      const std::string& f = fileName();
      std::error_code no;
      const auto t = std::filesystem::last_write_time(std::filesystem::path(std::u8string(f.begin(), f.end())), no);
      if (!f.empty() && !no)
        when = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now() +
                                                    std::chrono::duration_cast<std::chrono::system_clock::duration>(t - std::filesystem::file_time_type::clock::now()));
      return words(dateText(when, at(0).empty() ? usualDate(at(1)) : at(0)));
    }
    if (n == "filename") {
      std::string f = fileName();
      if (f.empty()) return words("Untitled");
      const int how = at(0).empty() ? 1 : std::atoi(at(0).c_str());   // 1: without the folder, 2: without the ending
      if (how & 1) f = f.substr(f.find_last_of("/\\") + 1);
      if (how & 2)
        if (auto d = f.rfind('.'); d != std::string::npos && (f.find_last_of("/\\") == std::string::npos || d > f.find_last_of("/\\"))) f.resize(d);
      return words(f);
    }
    if (n == "modelunits") return words(unitName(st.units));
    if (n == "notes") return words(st.notes.count("Notes") ? st.notes.at("Notes") : "");
    if (n == "documenttext") {
      if (!st.notes.count(at(0))) fail();
      return words(st.notes.at(at(0)));
    }
    if (n == "numpages") return plain(double(st.layouts.size()));
    const LayoutId here = pageOf(doc, a);
    const bool other = n == "objectpagename" || n == "objectpagenumber";
    if (n == "pagename" || n == "pagenumber" || n == "pagewidth" || n == "pageheight" || n == "papername" || other) {
      LayoutId which = here;
      if (other) {
        auto o = named(at(0));
        if (!o || !o->space) fail();
        which = o->space;
      }
      for (std::size_t i = 0; i < st.layouts.size(); ++i) {
        const Layout& l = st.layouts[i];
        if (n == "pagename" && !at(0).empty() ? l.name != at(0) && std::to_string(i + 1) != at(0) : l.id != which) continue;
        if (n == "pagename" || n == "objectpagename") return words(l.name);
        if (n == "pagenumber" || n == "objectpagenumber") return plain(double(i + 1));
        if (n == "pagewidth") return plain(l.width);
        if (n == "pageheight") return plain(l.height);
        auto s = layouts::pageSizeName(l.width, l.height);
        return words(s.empty() ? decimal(a, l.width, 1) + " x " + decimal(a, l.height, 1) : s);
      }
      if (n == "pagenumber") return plain(0);
      fail();
    }
    if (n == "blockinstancecount") {
      auto b = blocks::find(doc, at(0));
      if (!b) fail();
      double k = 0;
      for (auto& [id, o] : st.objects) k += o->block && o->block->block == b->id;
      return plain(k);
    }
    if (n == "detailscale") {
      auto o = named(at(0));
      if (at(0).empty()) o = a.through ? doc.get(a.through) : nullptr;
      if (!o)
        for (auto& [id, d] : st.objects)
          if (d->detail && d->space == here && d->detail->title == at(0)) o = d;
      if (!o && arg.empty() && here)
        if (auto all = layouts::detailsOn(doc, here); all.size() == 1) o = all[0];
      if (!o) fail();
      return words(scaleOf(*o, at(1)));
    }
    static const std::set<std::string> known{"usertext", "objectname", "layername", "objectlayer", "blockname", "blockdescription", "area", "volume", "curvelength", "length", "pointcoordinate"};
    if (!known.count(n)) fail();
    auto o = named(at(0));
    if (!o) fail();
    if (n == "usertext") {
      if (!o->userText.count(at(1))) fail();
      return words(o->userText.at(at(1)));
    }
    if (n == "objectname") {
      if (o->name.empty() && o->block)
        if (auto b = blocks::find(doc, o->block->block)) return words(b->name);
      return words(o->name);
    }
    if (n == "layername" || n == "objectlayer") return words(doc.layerPath(o->layer));
    if (n == "blockname" || n == "blockdescription") {
      auto b = o->block ? blocks::find(doc, o->block->block) : nullptr;
      if (!b) fail();
      return words(n == "blockname" ? b->name : b->description);
    }
    const std::string unit = unitNamed(at(1));
    if (n == "area") return {false, "", areaOf(*o), 2, unit};
    if (n == "volume") {
      const auto open = lower(at(1));
      if ((open == "false" || open == "0") && o->kind() != GeomKind::Solid) return {false, "", 0, 3, ""};
      return {false, "", geom::volume(o->shape), 3, unit};
    }
    if (n == "curvelength" || n == "length") return {false, "", geom::length(o->shape), 1, unit};
    const Vec3 q = geom::boundingBox(o->shape, true).center();
    std::string axes = lower(at(1)), out;
    std::erase_if(axes, [](char c) { return c != 'x' && c != 'y' && c != 'z'; });
    if (axes.empty()) axes = "xyz";
    if (axes.size() == 1) return {false, "", axes == "x" ? q.x : axes == "y" ? q.y : q.z, 1, ""};
    for (char c : axes) out += (out.empty() ? "" : ", ") + formatLength(a, c == 'x' ? q.x : c == 'y' ? q.y : q.z);
    return words(out);
  }
};

}  // namespace

std::string fieldValue(const Document& doc, const Annotation& a, const std::string& code) {
  if (auto k = attributeOf(code)) return k->standard.empty() ? "<" + k->key + ">" : k->standard;  // outside a use
  try {
    Reader r{doc, a, code};
    const Value v = r.sum();
    r.space();
    if (r.p != code.size()) return kUnknown;
    return r.write(v);
  } catch (const std::exception&) {
    return kUnknown;
  }
}

const std::vector<Field>& fieldList() {
  static const std::vector<Field> f{
      {"Date", "Date(\"dd/MM/yyyy\")", "File"},
      {"Date last saved", "DateModified(\"dd/MM/yyyy\")", "File"},
      {"File name", "FileName(\"1\")", "File"},
      {"File name, no ending", "FileName(\"3\")", "File"},
      {"File name with folder", "FileName(\"0\")", "File"},
      {"Units of the model", "ModelUnits()", "File"},
      {"Document notes", "Notes()", "File"},
      {"Document text", "DocumentText(\"Key\")", "File"},
      {"Page name", "PageName()", "Page"},
      {"Page number", "PageNumber()", "Page"},
      {"Number of pages", "NumPages()", "Page"},
      {"Paper size", "PaperName()", "Page"},
      {"Page width", "PageWidth()", "Page"},
      {"Page height", "PageHeight()", "Page"},
      {"Scale of a detail", "DetailScale(\"@\",\"1:#\")", "Page"},
      {"Area", "Area(\"@\")", "Object"},
      {"Length of a curve", "CurveLength(\"@\")", "Object"},
      {"Volume", "Volume(\"@\")", "Object"},
      {"Name of an object", "ObjectName(\"@\")", "Object"},
      {"Layer of an object", "ObjectLayer(\"@\")", "Object"},
      {"Text kept with an object", "UserText(\"@\",\"Key\")", "Object"},
      {"Coordinates of a point", "PointCoordinate(\"@\",\"XYZ\")", "Object"},
      {"Name of a block", "BlockName(\"@\")", "Object"},
      {"Description of a block", "BlockDescription(\"@\")", "Object"},
      {"How often a block is used", "BlockInstanceCount(\"Name\")", "Object"},
      {"Page an object is on", "ObjectPageName(\"@\")", "Object"},
  };
  return f;
}
std::string fieldCode(const Field& f, ObjectId object) {
  std::string c = f.code;
  if (auto p = c.find("\"@\""); p != std::string::npos) c.replace(p + 1, 1, "#" + std::to_string(object));
  return "%<" + c + ">%";
}

}  // namespace ak::annotation
