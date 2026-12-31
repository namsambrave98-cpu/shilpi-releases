#include <akriti/steel/report.hpp>

#include <akriti/steel/assembly.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/steel.hpp>
#include <akriti/geometry.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace ak::steel {
namespace {

std::string fix(double v, int places) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  return b;
}

struct Sum {
  int count = 0;
  double length = 0, weight = 0, area = 0;
};

Table assemblyReport(const Document& doc, bool withParts) {
  Table t{withParts ? "Assembly part list" : "Assembly list",
          withParts ? std::vector<std::string>{"Assembly", "Qty", "Part", "No.", "Profile", "Material", "Length", "Weight kg"}
                    : std::vector<std::string>{"Assembly", "Qty", "Main profile", "Length", "Weight kg each", "Weight kg total", "Area m2 total"},
          {}};
  const auto all = marks(doc);
  struct One {
    int count = 0;
    const Assembly* first = nullptr;
  };
  const auto groups = assemblies(doc);
  std::map<std::string, One> by;
  for (const Assembly& a : groups) {
    const auto m = all.find(a.main);
    if (m == all.end()) continue;
    One& o = by[m->second.shownAssembly() == "(?)" ? "(?) #" + std::to_string(a.main) : m->second.shownAssembly()];
    ++o.count;
    if (!o.first) o.first = &a;
  }
  Sum total;
  for (auto& [mark, o] : by) {
    double weight = 0, area = 0;
    for (ObjectId id : o.first->parts) weight += weightOf(*entityOf(doc, id)), area += areaOf(*entityOf(doc, id));
    const Entity& main = *entityOf(doc, o.first->main);
    total.count += o.count, total.weight += weight * o.count, total.area += area * o.count;
    if (!withParts) {
      t.rows.push_back({mark, std::to_string(o.count), main.as<PartData>()->profile, fix(cutLength(main), 0), fix(weight, 1),
                        fix(weight * o.count, 1), fix(area * o.count, 2)});
      continue;
    }
    std::map<std::string, std::pair<int, ObjectId>> parts;
    for (ObjectId id : o.first->parts) {
      const auto m = all.find(id);
      auto& p = parts[m == all.end() ? "(?)" : m->second.shownPart()];
      ++p.first, p.second = id;
    }
    for (auto& [part, p] : parts) {
      const Entity& e = *entityOf(doc, p.second);
      t.rows.push_back({mark, std::to_string(o.count), part, std::to_string(p.first), e.as<PartData>()->profile,
                        e.as<PartData>()->material, fix(cutLength(e), 0), fix(weightOf(e) * p.first, 1)});
    }
  }
  if (!withParts && !t.rows.empty())
    t.rows.push_back({"Total", std::to_string(total.count), "", "", "", fix(total.weight, 1), fix(total.area, 2)});
  return t;
}

Table partReport(const Document& doc) {
  Table t{"Part list", {"Part", "Qty", "Profile", "Material", "Length", "Weight kg each", "Weight kg total", "Area m2 total"}, {}};
  const auto all = marks(doc);
  std::map<std::string, std::pair<int, ObjectId>> by;
  for (auto& [id, m] : all) {
    auto& p = by[m.shownPart() == "(?)" ? "(?) #" + std::to_string(id) : m.shownPart()];
    ++p.first;
    p.second = id;
  }
  Sum total;
  for (auto& [mark, p] : by) {
    const Entity& e = *entityOf(doc, p.second);
    const double w = weightOf(e), a = areaOf(e);
    total.count += p.first, total.weight += w * p.first, total.area += a * p.first;
    t.rows.push_back({mark, std::to_string(p.first), e.as<PartData>()->profile, e.as<PartData>()->material, fix(cutLength(e), 0),
                      fix(w, 1), fix(w * p.first, 1), fix(a * p.first, 2)});
  }
  if (!t.rows.empty()) t.rows.push_back({"Total", std::to_string(total.count), "", "", "", "", fix(total.weight, 1), fix(total.area, 2)});
  return t;
}

// Bars to buy: pieces packed into stock lengths, longest first, 5 mm lost at each saw cut.
int bars(std::vector<double> pieces, double stock) {
  std::sort(pieces.rbegin(), pieces.rend());
  std::vector<double> left;
  for (double p : pieces) {
    if (p > stock) return 0;  // longer than the bar: needs a splice or a mill length
    auto it = std::find_if(left.begin(), left.end(), [&](double l) { return l >= p + 5; });
    if (it == left.end()) left.push_back(stock - p);
    else *it -= p + 5;
  }
  return int(left.size());
}

Table materialReport(const Document& doc) {
  Table t{"Material list", {"Profile", "Material", "Pieces", "Total length m", "Weight kg", "6 m bars", "12 m bars"}, {}};
  struct Lot {
    std::vector<double> lengths;
    double weight = 0, area = 0;
    bool plate = false;
  };
  std::map<std::pair<std::string, std::string>, Lot> by;
  for (ObjectId id : partIds(doc)) {
    const Entity& e = *entityOf(doc, id);
    const PartData& p = *e.as<PartData>();
    Lot& l = by[{p.profile, p.material}];
    l.plate = p.form == PartData::PlateForm;
    l.lengths.push_back(cutLength(e));
    l.weight += weightOf(e);
  }
  double total = 0;
  for (auto& [key, l] : by) {
    double length = 0;
    for (double v : l.lengths) length += v;
    total += l.weight;
    auto count = [&](double stock) {
      if (l.plate) return std::string("-");
      const int n = bars(l.lengths, stock);
      return n ? std::to_string(n) : std::string("too long");
    };
    t.rows.push_back({key.first, key.second, std::to_string(l.lengths.size()), l.plate ? "-" : fix(length / 1000, 2),
                      fix(l.weight, 1), count(6000), count(12000)});
  }
  if (!t.rows.empty()) t.rows.push_back({"Total", "", "", "", fix(total, 1), "", ""});
  return t;
}

Table boltReport(const Document& doc) {
  Table t{"Bolt list", {"Bolt", "Standard", "Where", "Bolts", "Washers", "Nuts"}, {}};
  std::map<std::tuple<std::string, std::string, bool>, std::array<int, 3>> by;
  for (ObjectId id : steelObjects(doc)) {
    const Entity& e = *entityOf(doc, id);
    const BoltData* b = e.as<BoltData>();
    if (!b || !b->bolt) continue;
    const int n = int(e.boltAt.size());
    auto& v = by[{boltName(*b, e.boltLength), b->standard, b->site}];
    v[0] += n;
    v[1] += n * (int(b->washer1) + int(b->washer2) + int(b->washer3));
    v[2] += n * (int(b->nut1) + int(b->nut2));
  }
  for (auto& [k, v] : by)
    t.rows.push_back({std::get<0>(k), std::get<1>(k), std::get<2>(k) ? "site" : "shop", std::to_string(v[0]), std::to_string(v[1]),
                      std::to_string(v[2])});
  return t;
}

Table weldReport(const Document& doc) {
  Table t{"Weld list", {"Type", "Size", "Where", "All round", "Length m"}, {}};
  auto name = [](int type) {
    return type == 10 ? "fillet" : type == 2 ? "square butt" : type == 3 ? "V butt" : type == 4 ? "bevel butt" : "other";
  };
  std::map<std::tuple<std::string, double, bool, bool>, double> by;
  for (ObjectId id : steelObjects(doc)) {
    const WeldData* w = entityOf(doc, id)->as<WeldData>();
    if (!w) continue;
    double length = 0;
    for (auto& [a, b] : w->path) length += (b - a).length();
    for (const WeldSide& s : {w->above, w->below})
      if (s.type) by[{name(s.type), s.size, w->site, w->around}] += length;
  }
  for (auto& [k, v] : by)
    t.rows.push_back({std::get<0>(k), fix(std::get<1>(k), 0), std::get<2>(k) ? "site" : "shop", std::get<3>(k) ? "yes" : "no", fix(v / 1000, 2)});
  return t;
}

Table connectionReport(const Document& doc) {
  Table t{"Connection list", {"Component", "Name", "State", "At x", "At y", "At z", "Notes"}, {}};
  for (ObjectId id : steelObjects(doc)) {
    const JointData* j = entityOf(doc, id)->as<JointData>();
    if (!j) continue;
    const Vec3 at = j->picks.empty() ? Vec3{} : j->picks.front();
    std::string notes;
    for (auto& n : j->notes) notes += (notes.empty() ? "" : " ") + n;
    t.rows.push_back({std::to_string(j->number), j->name, j->state == JointData::Ok ? "OK" : j->state == JointData::Problem ? "Check" : "Failed",
                      fix(at.x, 0), fix(at.y, 0), fix(at.z, 0), notes});
  }
  return t;
}

Table drawingReport(const Document& doc) {
  Table t{"Drawing list", {"Type", "Mark", "Name", "Sheet", "Scale", "Revision", "Issued"}, {}};
  const Project pr = project(doc);
  for (const DrawingRecord& d : pr.drawings)
    t.rows.push_back({std::string(1, d.type), d.mark, d.name, d.sheet.empty() ? "auto" : d.sheet,
                      d.scale > 0 ? "1:" + fix(d.scale, 0) : "auto", d.revision, d.issued ? "yes" : "no"});
  return t;
}

}  // namespace

std::string Table::csv() const {
  std::ostringstream os;
  auto row = [&](const std::vector<std::string>& r) {
    for (std::size_t i = 0; i < r.size(); ++i) {
      std::string v = r[i];
      // A spreadsheet must not read a cell as a formula.
      if (!v.empty() && (v[0] == '=' || v[0] == '+' || v[0] == '@' || v[0] == '-') && v.size() > 1 && !std::isdigit(static_cast<unsigned char>(v[1])))
        v = "'" + v;
      if (v.find_first_of(",\"\r\n") != std::string::npos) {
        std::string q = "\"";
        for (char c : v) q += c == '"' ? std::string("\"\"") : std::string(1, c);
        v = q + "\"";
      }
      os << (i ? "," : "") << v;
    }
    os << "\r\n";
  };
  row(columns);
  for (auto& r : rows) row(r);
  return os.str();
}

std::string Table::text() const {
  std::vector<std::size_t> width(columns.size(), 0);
  auto fit = [&](const std::vector<std::string>& r) {
    for (std::size_t i = 0; i < r.size() && i < width.size(); ++i) width[i] = std::max(width[i], r[i].size());
  };
  fit(columns);
  for (auto& r : rows) fit(r);
  std::ostringstream os;
  auto row = [&](const std::vector<std::string>& r) {
    for (std::size_t i = 0; i < r.size(); ++i) os << r[i] << std::string(width[i] - r[i].size() + 2, ' ');
    os << "\n";
  };
  os << name << "\n";
  row(columns);
  for (auto& r : rows) row(r);
  return os.str();
}

std::vector<std::string> reportKinds() { return {"assembly", "assemblyparts", "part", "material", "bolt", "weld", "connection", "drawing"}; }

Table report(const Document& doc, const std::string& kind) {
  std::string k = kind;
  for (char& c : k) c = char(std::tolower(static_cast<unsigned char>(c)));
  if (k == "assembly") return assemblyReport(doc, false);
  if (k == "assemblyparts") return assemblyReport(doc, true);
  if (k == "part") return partReport(doc);
  if (k == "material") return materialReport(doc);
  if (k == "bolt") return boltReport(doc);
  if (k == "weld") return weldReport(doc);
  if (k == "connection") return connectionReport(doc);
  if (k == "drawing") return drawingReport(doc);
  throw std::runtime_error("There is no report '" + kind + "'. Kinds: assembly, assemblyparts, part, material, bolt, weld, connection, drawing.");
}

}  // namespace ak::steel
