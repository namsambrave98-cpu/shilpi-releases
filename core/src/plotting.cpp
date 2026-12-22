#include <akriti/plotting.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace ak {

double Linetype::length() const {
  double t = 0;
  for (double d : dashes) t += d;
  return t;
}

const std::vector<Linetype>& standardLinetypes() {
  static const std::vector<Linetype> v = {{kContinuous, {}},
                                          {"Border", {4, 1, 4, 1, 1, 1}},
                                          {"Center", {2.5, 0.5, 0.5, 0.5}},
                                          {"DashDot", {4, 1, 0, 1}},
                                          {"Dashed", {5, 5}},
                                          {"Dots", {0, 1}},
                                          {"Hidden", {2, 2}}};
  return v;
}

std::vector<double> parseDashes(const std::string& text) {
  std::vector<double> out;
  std::string t = text;
  std::replace(t.begin(), t.end(), ',', ' ');
  std::istringstream is(t);
  std::string w;
  while (is >> w) {
    char* end = nullptr;
    double v = std::strtod(w.c_str(), &end);
    if (end == w.c_str() || *end || !std::isfinite(v)) throw std::runtime_error("\"" + w + "\" is not a length");
    if (v < 0) throw std::runtime_error("dash lengths cannot be negative");
    out.push_back(v);
  }
  if (out.empty()) return out;
  if (out.size() == 1) return {};                 // one dash and no gap: a continuous line
  if (out.size() % 2) throw std::runtime_error("a pattern is pairs of dash and gap");
  double gaps = 0;
  for (std::size_t i = 1; i < out.size(); i += 2) gaps += out[i];
  if (gaps <= 0) throw std::runtime_error("the gaps must be longer than zero");
  if (out.size() > 8) throw std::runtime_error("a pattern can have at most four dashes and four gaps");
  return out;
}

std::string dashesText(const std::vector<double>& d) {
  std::string s;
  char b[32];
  for (double v : d) {
    std::snprintf(b, sizeof b, "%g", v);
    s += (s.empty() ? "" : ",") + std::string(b);
  }
  return s;
}

std::vector<std::vector<Vec3>> dashPath(const std::vector<Vec3>& path, const std::vector<double>& dashes, double scale) {
  std::vector<std::vector<Vec3>> out;
  if (path.size() < 2) return out;
  double total = 0;
  for (double d : dashes) total += d * scale;
  if (dashes.empty() || total <= 1e-9) return {path};
  std::size_t k = 0;            // which entry of the pattern
  double left = dashes[0] * scale;
  bool pen = true;
  std::vector<Vec3> cur{path[0]};
  auto end = [&] {
    if (!cur.empty()) {
      if (cur.size() == 1) cur.push_back(cur[0]);  // a dot
      out.push_back(cur);
    }
    cur.clear();
  };
  for (std::size_t i = 1; i < path.size(); ++i) {
    Vec3 a = path[i - 1], b = path[i];
    double len = (b - a).length(), at = 0;
    if (len <= 0) continue;
    // A pattern far finer than the line can show: draw it solid instead of millions of dashes.
    if (len / total > 200000) return {path};
    while (len - at >= left) {
      at += left;
      Vec3 p = a + (b - a) * (at / len);
      if (pen) {
        if (cur.empty() || (cur.back() - p).length() > 1e-12) cur.push_back(p);
        end();
      }
      pen = !pen;
      k = (k + 1) % dashes.size();
      left = dashes[k] * scale;
      if (pen) cur = {p};
    }
    left -= len - at;
    if (pen && (cur.empty() || (cur.back() - b).length() > 1e-12)) cur.push_back(b);
  }
  if (pen && cur.size() > 1) out.push_back(cur);
  return out;
}

const std::vector<HatchPattern>& standardHatches() {
  // Rhino's nine patterns as published in openNURBS (inches there, mm here), then three of our own.
  static const std::vector<HatchPattern> v = [] {
    const double in = 25.4;
    auto line = [&](double ang, double bx, double by, double off, std::vector<double> d = {}) {
      HatchLine l;
      l.angleDeg = ang, l.baseX = bx * in, l.baseY = by * in, l.offsetX = 0, l.offsetY = off * in;
      for (double x : d) l.dashes.push_back(x * in);
      return l;
    };
    std::vector<HatchPattern> p;
    p.push_back({"Solid", true, {}});
    p.push_back({"Hatch1", false, {line(0, 0, 0, 0.125)}});
    p.push_back({"Hatch2", false, {line(0, 0, 0, 0.375), line(0, 0, 0.0625, 0.375)}});
    p.push_back({"Hatch3", false, {line(0, 0, 0, 0.5), line(0, 0, 0.0625, 0.5), line(0, 0, 0.125, 0.5)}});
    p.push_back({"HatchDash", false, {line(0, 0, 0, 0.25), line(0, 0, 0.125, 0.25, {0.125, 0.125})}});
    p.push_back({"Grid", false, {line(0, 0, 0, 0.25), line(90, 0, 0, 0.25)}});
    p.push_back({"Grid60", false, {line(0, 0, 0, 0.25), line(60, 0, 0, 0.25), line(120, 0, 0, 0.25)}});
    p.push_back({"Plus", false, {line(0, -0.125, 0, 1, {0.25, 0.75}), line(90, 0, -0.125, 1, {0.25, 0.75})}});
    p.push_back({"Squares", false, {line(0, 0, 0, 0.25, {0.25, 0.25}), line(90, 0, 0, 0.25, {0.25, 0.25})}});
    HatchLine steelA, steelB, woodA;
    steelA.angleDeg = 45, steelA.offsetY = 2.5;
    p.push_back({"Metal", false, {steelA}});
    steelB = steelA, steelB.baseY = 0.9;
    p.push_back({"Steel", false, {steelA, steelB}});
    woodA.angleDeg = 0, woodA.offsetY = 1.5, woodA.dashes = {12, 1.5};
    HatchLine woodB = woodA;
    woodB.baseX = 6, woodB.baseY = 0.75;
    p.push_back({"Wood", false, {woodA, woodB}});
    return p;
  }();
  return v;
}

const std::vector<double>& standardPrintWidths() {
  static const std::vector<double> v = {0, kHairline, 0.05, 0.09, 0.13, 0.15, 0.18, 0.20, 0.25, 0.30, 0.35, 0.40, 0.50,
                                        0.53, 0.60, 0.70, 0.80, 0.90, 1.00, 1.06, 1.20, 1.40, 1.58, 2.00, 2.11, kNoPrint};
  return v;
}

std::string printWidthText(double w) {
  if (w < 0) return "No Print";
  if (w == 0) return "Default";
  if (w <= 0.001) return "Hairline";
  char b[32];
  std::snprintf(b, sizeof b, "%.2f", w);
  if (std::abs(std::atof(b) - w) > 1e-6) std::snprintf(b, sizeof b, "%g", w);
  return b;
}

std::optional<double> parsePrintWidth(const std::string& s) {
  std::string t;
  for (char c : s)
    if (!std::isspace((unsigned char)c)) t += char(std::tolower((unsigned char)c));
  if (t == "default") return 0.0;
  if (t == "hairline") return kHairline;
  if (t == "noprint" || t == "none") return kNoPrint;
  if (t.size() > 2 && t.substr(t.size() - 2) == "mm") t.resize(t.size() - 2);
  char* end = nullptr;
  double v = std::strtod(t.c_str(), &end);
  if (t.empty() || *end || !std::isfinite(v) || v < 0 || v > 50) return std::nullopt;
  return v;
}

}  // namespace ak
