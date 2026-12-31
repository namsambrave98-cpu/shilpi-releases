#include <akriti/parts/section.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace ak::parts {

extern const unsigned char kSteelSections[];
extern const unsigned long kSteelSectionsSize;

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kSteelDensity = 7850;  // kg/m3
}  // namespace

const char* shapeName(Shape s) {
  switch (s) {
    case Shape::I: return "I";
    case Shape::Channel: return "C";
    case Shape::Angle: return "L";
    case Shape::Tee: return "T";
    case Shape::Box: return "BOX";
    case Shape::Pipe: return "PIPE";
    case Shape::Rod: return "ROD";
    case Shape::Flat: return "FLAT";
    case Shape::Zed: return "Z";
    case Shape::Lipped: return "CC";
  }
  return "?";
}

double sectionArea(const Section& s) {
  if (s.area > 0) return s.area;
  const double h = s.h, b = s.b, tw = s.tw, tf = s.tf;
  const double fillet = (1 - kPi / 4) * s.r1 * s.r1;
  switch (s.shape) {
    case Shape::I: return b * tf + s.bottomWidth() * s.bottomThickness() + (h - tf - s.bottomThickness()) * tw + 4 * fillet;
    case Shape::Channel: return 2 * b * tf + (h - 2 * tf) * tw + 2 * fillet;
    case Shape::Angle: return tw * (h + b - tw) + fillet;
    case Shape::Tee: return b * tf + (h - tf) * tw + 2 * fillet;
    case Shape::Box: {
      const double ro = s.r1 > 0 ? s.r1 : (tw <= 6 ? 2.0 * tw : 1.5 * tw), ri = std::max(ro - tw, 0.0);
      return h * b - (h - 2 * tw) * (b - 2 * tw) - (4 - kPi) * (ro * ro - ri * ri);
    }
    case Shape::Pipe: return kPi / 4 * (h * h - (h - 2 * tw) * (h - 2 * tw));
    case Shape::Rod: return kPi / 4 * h * h;
    case Shape::Flat: return h * b;
    case Shape::Zed: return tw * (h + 2 * b - 2 * tw);
    case Shape::Lipped: return tw * (h + 2 * b + 2 * s.lip - 4 * tw);
  }
  return 0;
}

double massPerMetre(const Section& s) { return s.mass > 0 ? s.mass : sectionArea(s) * 1e-6 * kSteelDensity; }

double paintPerMetre(const Section& s) {
  switch (s.shape) {
    case Shape::Pipe:
    case Shape::Rod: return kPi * s.h / 1000;
    case Shape::Box: return 2 * (s.h + s.b) / 1000;
    case Shape::I: return (2 * s.h + 2 * s.b + 2 * s.bottomWidth() - 2 * s.tw) / 1000;
    case Shape::Channel: return (2 * s.h + 4 * s.b - 2 * s.tw) / 1000;
    case Shape::Zed:
    case Shape::Lipped: return 2 * (s.h + 2 * s.b + 2 * s.lip) / 1000;
    default: return 2 * (s.h + s.b) / 1000;
  }
}

std::vector<SlabSpec> slabsOf(const Section& s) {
  const double h = s.h, b = s.b, tw = s.tw, tf = s.tf;
  const double y0 = -h / 2, z0 = -b / 2;
  std::vector<SlabSpec> v;
  auto stand = [&](double y, double z, double width, double thick, char face) { v.push_back({y, z, false, width, thick, face}); };
  auto lie = [&](double y, double z, double width, double thick, char face) { v.push_back({y, z, true, width, thick, face}); };
  switch (s.shape) {
    case Shape::I: {
      const double b2 = s.bottomWidth(), t2 = s.bottomThickness();
      lie(h / 2 - tf, -b / 2, b, tf, 'o');
      lie(y0, -b2 / 2, b2, t2, 'u');
      stand(y0 + t2, -tw / 2, h - tf - t2, tw, 'v');
      break;
    }
    case Shape::Channel:
      lie(h / 2 - tf, z0, b, tf, 'o');
      lie(y0, z0, b, tf, 'u');
      stand(y0 + tf, z0, h - 2 * tf, tw, 'v');
      break;
    case Shape::Angle:
      stand(y0, z0, h, tw, 'v');
      lie(y0, z0 + tw, b - tw, tw, 'u');
      break;
    case Shape::Tee:
      lie(h / 2 - tf, z0, b, tf, 'o');
      stand(y0, -tw / 2, h - tf, tw, 'v');
      break;
    case Shape::Box:
      lie(h / 2 - tw, z0, b, tw, 'o');
      lie(y0, z0, b, tw, 'u');
      stand(y0 + tw, z0, h - 2 * tw, tw, 'v');
      stand(y0 + tw, b / 2 - tw, h - 2 * tw, tw, 'h');
      break;
    case Shape::Flat:
      stand(y0, z0, h, b, 'v');
      break;
    case Shape::Zed:
      stand(y0, z0 + (b - tw / 2) - tw / 2, h, tw, 'v');
      lie(h / 2 - tw, tw / 2, b - tw, tw, 'o');
      lie(y0, -b + tw / 2, b - tw, tw, 'u');
      // For a Z the flanges reach both ways from the web, so the box is twice as wide.
      v[0].z = -tw / 2;
      break;
    case Shape::Lipped:
      stand(y0, z0, h, tw, 'v');
      lie(h / 2 - tw, z0 + tw, b - tw, tw, 'o');
      lie(y0, z0 + tw, b - tw, tw, 'u');
      if (s.lip > tw) {
        stand(h / 2 - s.lip, b / 2 - tw, s.lip - tw, tw, 'h');
        stand(y0 + tw, b / 2 - tw, s.lip - tw, tw, 'h');
      }
      break;
    case Shape::Pipe:
    case Shape::Rod:
      break;
  }
  return v;
}

std::vector<std::vector<Corner>> outlineOf(const Section& s) {
  const double h = s.h, b = s.b, tw = s.tw, tf = s.tf, r1 = s.r1, r2 = s.r2;
  const double y1 = h / 2, y0 = -h / 2, z1 = b / 2, z0 = -b / 2;
  std::vector<std::vector<Corner>> out;
  const double taper = s.slope > 90 ? std::tan((s.slope - 90) * kPi / 180) : 0;
  switch (s.shape) {
    case Shape::I: {
      const double b2 = s.bottomWidth() / 2, t2 = s.bottomThickness();
      // Sloped flanges: tf is measured a quarter of the way in from the tip.
      const double out1 = (z1 - tw / 2) / 2 * taper, in1 = out1;
      out.push_back({{y0, -b2, 0}, {y0, b2, 0}, {y0 + t2 - out1, b2, r2}, {y0 + t2 + in1, tw / 2, r1},
                     {y1 - tf - in1, tw / 2, r1}, {y1 - tf + out1, z1, r2}, {y1, z1, 0}, {y1, z0, 0},
                     {y1 - tf + out1, z0, r2}, {y1 - tf - in1, -tw / 2, r1}, {y0 + t2 + in1, -tw / 2, r1}, {y0 + t2 - out1, -b2, r2}});
      break;
    }
    case Shape::Channel: {
      const double half = (b - tw) / 2 * taper;
      out.push_back({{y0, z0, 0}, {y0, z1, 0}, {y0 + tf - half, z1, r2}, {y0 + tf + half, z0 + tw, r1},
                     {y1 - tf - half, z0 + tw, r1}, {y1 - tf + half, z1, r2}, {y1, z1, 0}, {y1, z0, 0}});
      break;
    }
    case Shape::Angle:
      out.push_back({{y0, z0, 0}, {y0, z1, 0}, {y0 + tw, z1, r2}, {y0 + tw, z0 + tw, r1}, {y1, z0 + tw, r2}, {y1, z0, 0}});
      break;
    case Shape::Tee:
      out.push_back({{y0, -tw / 2, 0}, {y0, tw / 2, 0}, {y1 - tf, tw / 2, r1}, {y1 - tf, z1, r2}, {y1, z1, 0}, {y1, z0, 0},
                     {y1 - tf, z0, r2}, {y1 - tf, -tw / 2, r1}});
      break;
    case Shape::Box: {
      const double ro = r1 > 0 ? r1 : (tw <= 6 ? 2.0 * tw : 1.5 * tw), ri = std::max(ro - tw, 0.0);
      out.push_back({{y0, z0, ro}, {y0, z1, ro}, {y1, z1, ro}, {y1, z0, ro}});
      out.push_back({{y0 + tw, z0 + tw, ri}, {y0 + tw, z1 - tw, ri}, {y1 - tw, z1 - tw, ri}, {y1 - tw, z0 + tw, ri}});
      break;
    }
    case Shape::Pipe:
      out.push_back({{y0, z0, h / 2}, {y0, z1, h / 2}, {y1, z1, h / 2}, {y1, z0, h / 2}});
      out.push_back({{y0 + tw, z0 + tw, h / 2 - tw}, {y0 + tw, z1 - tw, h / 2 - tw}, {y1 - tw, z1 - tw, h / 2 - tw}, {y1 - tw, z0 + tw, h / 2 - tw}});
      break;
    case Shape::Rod:
      out.push_back({{y0, z0, h / 2}, {y0, z1, h / 2}, {y1, z1, h / 2}, {y1, z0, h / 2}});
      break;
    case Shape::Flat:
      out.push_back({{y0, z0, 0}, {y0, z1, 0}, {y1, z1, 0}, {y1, z0, 0}});
      break;
    case Shape::Zed: {
      const double t2 = tw / 2;
      out.push_back({{y0, -b + t2, 0}, {y0, t2, 0}, {y1 - tw, t2, 0}, {y1 - tw, b - t2, 0}, {y1, b - t2, 0}, {y1, -t2, 0},
                     {y0 + tw, -t2, 0}, {y0 + tw, -b + t2, 0}});
      break;
    }
    case Shape::Lipped: {
      const double l = std::max(s.lip, tw);
      out.push_back({{y0, z0, 0}, {y0, z1, 0}, {y0 + l, z1, 0}, {y0 + l, z1 - tw, 0}, {y0 + tw, z1 - tw, 0}, {y0 + tw, z0 + tw, 0},
                     {y1 - tw, z0 + tw, 0}, {y1 - tw, z1 - tw, 0}, {y1 - l, z1 - tw, 0}, {y1 - l, z1, 0}, {y1, z1, 0}, {y1, z0, 0}});
      break;
    }
  }
  return out;
}

std::string normalName(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (std::isspace(c)) continue;
    if (c == 'x' || c == 'X') {
      // x between numbers is the times sign; elsewhere it is a letter.
      const bool before = !out.empty() && (std::isdigit(static_cast<unsigned char>(out.back())) || out.back() == '.');
      std::size_t j = i + 1;
      while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
      if (before && j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) {
        out += '*';
        continue;
      }
    }
    if (c == 0xC3 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x97) {  // the multiplication sign
      out += '*', ++i;
      continue;
    }
    out += char(std::toupper(c));
  }
  return out;
}

std::optional<Section> parametric(const std::string& raw) {
  const std::string n = normalName(raw);
  std::size_t i = 0;
  while (i < n.size() && std::isalpha(static_cast<unsigned char>(n[i]))) ++i;
  const std::string word = n.substr(0, i);
  if (word.empty()) return {};
  std::vector<double> v;
  std::vector<char> sep;
  while (i < n.size()) {
    char* end = nullptr;
    const double x = std::strtod(n.c_str() + i, &end);
    if (end == n.c_str() + i || !(x > 0) || x > 1e5) return {};
    v.push_back(x);
    i = std::size_t(end - n.c_str());
    if (i < n.size()) {
      if (n[i] != '*' && n[i] != '-') return {};
      sep.push_back(n[i++]);
      if (i >= n.size()) return {};
    }
  }
  Section s;
  s.name = n;
  auto done = [&]() -> std::optional<Section> {
    if (!(s.h > 0) || !(s.b > 0)) return {};
    if (s.shape != Shape::Flat && s.shape != Shape::Rod) {
      if (!(s.tw > 0)) return {};
      if (s.shape == Shape::Box || s.shape == Shape::Pipe) {
        if (2 * s.tw >= std::min(s.h, s.b)) return {};
      } else if (s.tw >= s.b && s.shape != Shape::Zed) {
        return {};
      } else if (2 * s.tf >= s.h) {
        return {};
      }
    }
    return s;
  };
  const std::size_t k = v.size();
  if ((word == "PL" || word == "FL" || word == "FB" || word == "PLT" || word == "FLT") && k >= 1 && k <= 2) {
    s.shape = Shape::Flat;
    if (k == 1) s.h = 100, s.b = v[0];
    else s.h = std::max(v[0], v[1]), s.b = std::min(v[0], v[1]);
    return done();
  }
  if ((word == "D" || word == "ROD" || word == "RD") && k == 1) {
    s.shape = Shape::Rod, s.h = s.b = v[0];
    return done();
  }
  if ((word == "PD" || word == "CHS" || word == "PIPE" || word == "O" || word == "NB") && k == 2) {
    s.shape = Shape::Pipe, s.h = s.b = v[0], s.tw = v[1];
    return done();
  }
  if ((word == "P" || word == "SHS" || word == "RHS" || word == "TUB") && (k == 2 || k == 3)) {
    s.shape = Shape::Box, s.h = v[0], s.b = k == 2 ? v[0] : v[1], s.tw = v[k - 1];
    return done();
  }
  if ((word == "L" || word == "RSA" || word == "ISA") && (k == 2 || k == 3)) {
    s.shape = Shape::Angle, s.h = v[0], s.b = k == 2 ? v[0] : v[1], s.tw = v[k - 1], s.tf = s.tw;
    s.r1 = s.tw, s.r2 = s.tw / 2;
    return done();
  }
  if ((word == "U" || word == "C") && k == 4) {
    s.shape = Shape::Channel, s.h = v[0], s.b = v[1], s.tw = v[2], s.tf = v[3], s.r1 = v[3], s.r2 = v[3] / 2;
    return done();
  }
  if (word == "T" && k == 4) {
    s.shape = Shape::Tee, s.h = v[0], s.b = v[1], s.tw = v[2], s.tf = v[3];
    return done();
  }
  if (word == "Z" && (k == 3 || k == 4)) {
    s.shape = Shape::Zed, s.h = v[0], s.b = v[1], s.tw = v[k - 1], s.tf = s.tw;
    return done();
  }
  if ((word == "CC" || word == "ZZ") && k == 4) {
    s.shape = word == "CC" ? Shape::Lipped : Shape::Zed, s.h = v[0], s.b = v[1], s.lip = v[2], s.tw = v[3], s.tf = v[3];
    return done();
  }
  if (word == "I" && k == 4) {
    s.shape = Shape::I, s.h = v[0], s.b = v[1], s.tw = v[2], s.tf = v[3];
    return done();
  }
  if ((word == "HI" || word == "WI") && k >= 4) {
    // h-tw-tf*b, or h-tw-tf*b-tf2*b2
    if (sep.size() < 3 || sep[0] != '-' || sep[1] != '-' || sep[2] != '*') return {};
    s.shape = Shape::I, s.h = v[0], s.tw = v[1], s.tf = v[2], s.b = v[3];
    if (k == 6) s.tf2 = v[4], s.b2 = v[5];
    else if (k != 4) return {};
    return done();
  }
  if (word == "HK" && k == 5) {  // h-tw-tf*b-web distance
    s.shape = Shape::Box, s.h = v[0], s.tw = v[1], s.tf = v[2], s.b = v[3];
    return done();
  }
  return {};
}

Catalogue& Catalogue::instance() {
  static Catalogue c;
  return c;
}

Catalogue::Catalogue() {
  if (kSteelSectionsSize > 2) load(std::string(reinterpret_cast<const char*>(kSteelSections), kSteelSectionsSize));
}

void Catalogue::add(Section s, const std::vector<std::string>& aliases) {
  const std::string key = normalName(s.name);
  if (key.empty()) return;
  auto it = byName_.find(key);
  std::size_t at;
  if (it != byName_.end() && normalName(all_[it->second].name) == key) {
    at = it->second;
    all_[at] = std::move(s);
  } else {
    at = all_.size();
    all_.push_back(std::move(s));
    byName_[key] = at;
  }
  for (auto& a : aliases) byName_.emplace(normalName(a), at);
}

std::size_t Catalogue::load(const std::string& text) {
  const auto doc = nlohmann::json::parse(text, nullptr, false);
  if (doc.is_discarded()) return 0;
  std::size_t read = 0;
  const auto packs = doc.is_array() ? doc : nlohmann::json::array({doc});
  for (auto& p : packs) {
    const std::string pack = p.value("pack", "user");
    for (auto& j : p.value("items", nlohmann::json::array())) {
      try {
        Section s;
        s.name = j.value("name", "");
        const std::string kind = j.value("kind", "");
        s.shape = kind == "I" || kind == "H" ? Shape::I
                  : kind == "C" || kind == "U" ? Shape::Channel
                  : kind == "L" ? Shape::Angle
                  : kind == "T" ? Shape::Tee
                  : kind == "RHS" || kind == "SHS" ? Shape::Box
                  : kind == "CHS" ? Shape::Pipe
                  : kind == "ROUND" ? Shape::Rod
                  : kind == "Z" ? Shape::Zed
                  : kind == "CSEC" ? Shape::Lipped : Shape::Flat;
        s.h = j.value("h", 0.0), s.b = j.value("b", 0.0), s.tw = j.value("tw", 0.0), s.tf = j.value("tf", 0.0);
        s.r1 = j.value("r1", 0.0), s.r2 = j.value("r2", 0.0), s.slope = j.value("slope", 90.0), s.lip = j.value("lip", 0.0);
        s.mass = j.value("mass", 0.0), s.area = j.value("area", 0.0) * 100;  // packs give cm2
        s.pack = pack;
        if (s.name.empty() || !(s.h > 0)) continue;
        add(std::move(s), j.value("alias", std::vector<std::string>{}));
        ++read;
      } catch (const nlohmann::json::exception&) {
      }
    }
  }
  return read;
}

std::optional<Section> Catalogue::find(const std::string& name) const {
  std::string key = normalName(name);
  auto it = byName_.find(key);
  if (it == byName_.end() && key.rfind("IS", 0) == 0) it = byName_.find(key.substr(2));
  if (it != byName_.end()) return all_[it->second];
  return parametric(name);
}

std::vector<std::string> Catalogue::search(const std::string& text, std::size_t limit) const {
  const std::string key = normalName(text);
  std::vector<std::string> first, then;
  for (auto& s : all_) {
    const std::string n = normalName(s.name);
    if (n.rfind(key, 0) == 0) first.push_back(s.name);
    else if (n.find(key) != std::string::npos) then.push_back(s.name);
  }
  first.insert(first.end(), then.begin(), then.end());
  if (first.size() > limit) first.resize(limit);
  return first;
}

}  // namespace ak::parts
