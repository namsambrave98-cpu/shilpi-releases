#include <akriti/steel/nc.hpp>

#include <akriti/parts/light.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/steel.hpp>
#include <akriti/geometry.hpp>
#include <akriti/work.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::steel {
namespace {

constexpr double kDeg = 57.29577951308232;

std::string num(double v) {
  if (std::fabs(v) < 0.005) v = 0;
  char b[32];
  std::snprintf(b, sizeof b, "%.2f", v);
  return b;
}
// File and field text: ASCII, no line breaks.
std::string plain(const std::string& s) {
  std::string out;
  for (unsigned char c : s) out += c >= 32 && c < 127 ? char(c) : '_';
  return out;
}
std::string fileName(const std::string& mark) {
  std::string out;
  for (unsigned char c : mark)
    if (std::isalnum(c) || c == '-' || c == '_') out += char(c);
  return out.empty() ? "part" : out;
}

const char* codeOf(const parts::Section& s) {
  using S = parts::Shape;
  switch (s.shape) {
    case S::I: return "I";
    case S::Channel: return "U";
    case S::Angle: return "L";
    case S::Tee: return "T";
    case S::Box: return "M";
    case S::Pipe: return "RO";
    case S::Rod: return "RU";
    case S::Flat: return "B";
    case S::Lipped: return "C";
    default: return "SO";
  }
}

// One face of a piece: its outlines and drilled holes in the file's coordinates.
struct Face {
  char letter = 'v';
  std::vector<std::vector<parts::P2>> outer, inner;
  struct Hole {
    double x, y, d, slot, angle;
  };
  std::vector<Hole> holes;
};

struct Piece {
  std::vector<Face> faces;
  double length = 0, height = 0, width = 0;
};

// The faces of a placed part: x from the start of the sawn piece, y from the lower edge of the
// face (web faces) or from the -z edge (flanges); plates from the lower left of their outline.
Piece faces(const parts::Part& part) {
  Piece out;
  parts::Part bare = part;
  bare.holes.clear();
  const auto slabs = parts::slabs(bare, 0);
  const bool plate = part.form == parts::Part::Plate;
  const double h = part.section.h, b = part.section.b;
  double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
  auto local = [&](const parts::Slab& sl, const parts::P2& q) { return sl.point(q.x, q.y, sl.thick / 2); };
  for (const auto& sl : slabs)
    for (const auto& piece : sl.pieces)
      for (const auto& q : piece.outer) {
        const Vec3 p = local(sl, q);
        x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
      }
  if (x1 < x0) return out;
  out.length = x1 - x0;
  out.height = plate ? y1 - y0 : h;
  out.width = plate ? 0 : b;
  for (const auto& sl : slabs) {
    const bool flange = !plate && (sl.face == 'o' || sl.face == 'u');
    auto map = [&](const parts::P2& q) {
      const Vec3 p = local(sl, q);
      double y = plate ? p.y - y0 : flange ? p.z + b / 2 : p.y + h / 2;
      // A web is drawn over the whole depth of the section, not only between the flanges.
      if (!plate && sl.face == 'v' && (part.section.shape == parts::Shape::I || part.section.shape == parts::Shape::Channel)) {
        if (std::fabs(y - part.section.tf) < 0.01) y = 0;
        else if (std::fabs(y - (h - part.section.tf)) < 0.01) y = h;
      }
      return parts::P2{p.x - x0, y};
    };
    Face* face = nullptr;
    for (auto& f : out.faces)
      if (f.letter == (plate ? 'v' : sl.face)) face = &f;
    if (!face) out.faces.push_back({plate ? 'v' : sl.face, {}, {}, {}}), face = &out.faces.back();
    for (const auto& piece : sl.pieces) {
      std::vector<parts::P2> loop;
      for (const auto& q : piece.outer) loop.push_back(map(q));
      face->outer.push_back(loop);
      for (const auto& hole : piece.holes) {
        loop.clear();
        for (const auto& q : hole) loop.push_back(map(q));
        face->inner.push_back(loop);
      }
    }
    for (const parts::Hole& hole : part.holes) {
      const Vec3 u = hole.dir.normalized();
      const double un = u.dot(sl.n);
      if (std::fabs(un) < 0.25) continue;
      const double w = (sl.origin + sl.n * (sl.thick / 2) - hole.at).dot(sl.n) / un;
      if (w < hole.from - 0.5 || w > hole.to + 0.5) continue;
      const Vec3 at = hole.at + u * w - sl.origin;
      const parts::P2 c{at.dot(sl.s), at.dot(sl.q)};
      bool on = false;
      for (const auto& piece : sl.pieces) on = on || parts::inside(piece.outer, c);
      if (!on) continue;
      const parts::P2 m = map(c);
      double angle = 0;
      if (hole.slotLength > 1e-6) {
        const Vec3 d = hole.slotDir - sl.n * hole.slotDir.dot(sl.n);
        angle = std::atan2(plate || !flange ? d.y : d.z, d.x) * kDeg;
        if (angle < 0) angle += 180;
        if (angle >= 180) angle -= 180;
      }
      // A slot's place is its centre.
      face->holes.push_back({m.x, m.y, hole.diameter, hole.slotLength, angle});
    }
  }
  for (auto& f : out.faces)
    std::sort(f.holes.begin(), f.holes.end(), [](const Face::Hole& a, const Face::Hole& b) { return std::tie(a.x, a.y) < std::tie(b.x, b.y); });
  return out;
}

struct ByMark {
  ObjectId first = kNoObject;
  int quantity = 0;
  std::string mark;
};

std::vector<ByMark> byMark(const Document& doc, const std::vector<ObjectId>& only) {
  const auto all = marks(doc);
  const std::set<ObjectId> chosen(only.begin(), only.end());
  std::map<std::string, ByMark> out;
  int unmarked = 0;
  for (auto& [id, m] : all) {
    if (!chosen.empty() && !chosen.count(id)) continue;
    if (!m.partCurrent) {
      ++unmarked;
      continue;
    }
    ByMark& b = out[m.part];
    if (b.first == kNoObject) b.first = id, b.mark = m.part;
  }
  if (unmarked) throw std::runtime_error(std::to_string(unmarked) + " part(s) have no up to date mark. Number the model first (NumberModified).");
  // Quantities count every part with the mark, picked or not.
  for (auto& [id, m] : all)
    if (auto it = out.find(m.part); it != out.end() && m.partCurrent) ++it->second.quantity;
  std::vector<ByMark> list;
  for (auto& [k, v] : out) list.push_back(v);
  return list;
}

std::string header(const Document& doc, const Entity& e, const parts::Part& part, const Piece& piece, const std::string& mark,
                   int quantity) {
  const Project pr = project(doc);
  auto setting = [&](const char* k) {
    auto it = pr.settings.find(k);
    return it == pr.settings.end() ? std::string("-") : plain(it->second);
  };
  const PartData& p = *e.as<PartData>();
  const bool plate = part.form == parts::Part::Plate;
  const parts::Section& s = part.section;
  double webStart = 0, webEnd = 0, flangeStart = 0, flangeEnd = 0;
  for (const parts::Cut& c : part.cuts) {
    if (c.kind != parts::Cut::Plane || plate || std::fabs(c.normal.x) < 0.2) continue;
    const Vec3 n = c.normal.x < 0 ? c.normal * -1.0 : c.normal;
    const double web = std::atan2(n.y, n.x) * kDeg, flange = std::atan2(n.z, n.x) * kDeg;
    const bool start = c.atEnd == 0 || (c.atEnd < 0 && c.normal.x < 0);
    (start ? webStart : webEnd) = web;
    (start ? flangeStart : flangeEnd) = flange;
  }
  std::ostringstream os;
  auto line = [&](const std::string& v) { os << "  " << v << "\r\n"; };
  os << "ST\r\n";
  line(setting("job"));
  line("-");
  line(std::to_string(p.assemblyMark.number ? p.assemblyMark.number : 1));
  line(plain(mark));
  line(plain(p.material));
  line(std::to_string(quantity));
  line(plain(plate ? p.profile : part.section.name));
  line(plate ? "B" : codeOf(s));
  line(num(piece.length));
  if (plate) {
    line(num(piece.height));
    line(num(0));
    line(num(part.thickness));
    line(num(part.thickness));
    line(num(0));
    line(num(7850e-6 * piece.height * part.thickness));      // kg per m of length
    line(num(2 * (piece.height + part.thickness) / 1000));   // m2 per m
  } else {
    line(num(s.h));
    line(num(s.b));
    line(num(s.tf));
    line(num(s.tw));
    line(num(s.r1));
    line(num(parts::massPerMetre(s)));
    line(num(parts::paintPerMetre(s)));
  }
  line(num(webStart));
  line(num(webEnd));
  line(num(flangeStart));
  line(num(flangeEnd));
  line(plain(p.name));
  line(plain(p.finish.empty() ? "-" : p.finish));
  line("-");
  line("-");
  return os.str();
}

std::string nc1(const Document& doc, const Entity& e, const parts::Part& part, const std::string& mark, int quantity) {
  const Piece piece = faces(part);
  std::ostringstream os;
  os << header(doc, e, part, piece, mark, quantity);
  bool holes = false;
  for (const Face& f : piece.faces) holes = holes || !f.holes.empty();
  if (holes) {
    os << "BO\r\n";
    for (const Face& f : piece.faces)
      for (const auto& h : f.holes) {
        os << "  " << f.letter << "  " << num(h.x) << "u " << num(h.y) << "  " << num(h.d);
        if (h.slot > 1e-6) os << "  " << num(0) << "l " << num(h.slot) << "  " << num(0) << "  " << num(h.angle);
        os << "\r\n";
      }
  }
  // Round tubes and rods have no flat faces: their length is in the header.
  auto block = [&](const char* name, char face, const std::vector<parts::P2>& loop, bool anticlockwise) {
    std::vector<parts::P2> l = loop;
    if ((parts::area(l) > 0) != anticlockwise) std::reverse(l.begin(), l.end());
    // Start at the lower left corner.
    auto first = std::min_element(l.begin(), l.end(), [](const parts::P2& a, const parts::P2& b) { return std::tie(a.x, a.y) < std::tie(b.x, b.y); });
    std::rotate(l.begin(), first, l.end());
    l.push_back(l.front());
    os << name << "\r\n";
    for (const auto& q : l) os << "  " << face << "  " << num(q.x) << "u " << num(q.y) << "  " << num(0) << "\r\n";
  };
  for (const Face& f : piece.faces) {
    for (const auto& l : f.outer) block("AK", f.letter, l, true);
    for (const auto& l : f.inner) block("IK", f.letter, l, false);
  }
  os << "EN\r\n";
  return os.str();
}

// ---- DXF (R12, the plainest form every machine reads) ----------------------------------------
struct Dxf {
  std::ostringstream os;
  void pair(int code, const std::string& v) { os << code << "\n" << v << "\n"; }
  void loop(const char* layer, const std::vector<parts::P2>& l) {
    pair(0, "POLYLINE"), pair(8, layer), pair(66, "1"), pair(70, "1");
    for (const auto& q : l) pair(0, "VERTEX"), pair(8, layer), pair(10, num(q.x)), pair(20, num(q.y));
    pair(0, "SEQEND"), pair(8, layer);
  }
  void circle(const char* layer, double x, double y, double r) {
    pair(0, "CIRCLE"), pair(8, layer), pair(10, num(x)), pair(20, num(y)), pair(40, num(r));
  }
  void text(const char* layer, double x, double y, double height, const std::string& t) {
    pair(0, "TEXT"), pair(8, layer), pair(10, num(x)), pair(20, num(y)), pair(40, num(height)), pair(1, plain(t));
  }
};

std::string dxf(const parts::Part& part, const std::string& label) {
  const Piece piece = faces(part);
  Dxf d;
  d.pair(0, "SECTION"), d.pair(2, "ENTITIES");
  for (const Face& f : piece.faces) {
    for (const auto& l : f.outer) d.loop("CUT", l);
    for (const auto& l : f.inner) d.loop("CUT", l);
    for (const auto& h : f.holes) {
      if (h.slot <= 1e-6) {
        d.circle("HOLE", h.x, h.y, h.d / 2);
        d.circle("MARK", h.x, h.y, 1);  // a punch mark at the centre
      } else {
        d.loop("HOLE", parts::slot({h.x, h.y}, h.d / 2, h.slot, h.angle / kDeg, 48));
      }
    }
  }
  const double th = std::clamp(piece.height / 12, 5.0, 25.0);
  d.text("TEXT", piece.length / 2 - th * double(label.size()) * 0.35, piece.height / 2 - th / 2, th, label);
  d.pair(0, "ENDSEC"), d.pair(0, "EOF");
  return d.os.str();
}

}  // namespace

std::vector<OutputFile> ncFiles(const Document& doc, const std::vector<ObjectId>& only) {
  std::vector<OutputFile> out;
  for (const ByMark& m : byMark(doc, only)) {
    work::check();
    const Entity& e = *entityOf(doc, m.first);
    const auto placed = placedParts(e);
    for (std::size_t i = 0; i < placed.size(); ++i) {
      const std::string suffix = placed.size() > 1 ? "_" + std::to_string(i + 1) : "";
      out.push_back({fileName(m.mark) + suffix + ".nc1", m.mark, nc1(doc, e, placed[i].part, m.mark + suffix, m.quantity), m.quantity});
    }
  }
  return out;
}

std::vector<OutputFile> plateDxfFiles(const Document& doc, const std::vector<ObjectId>& only) {
  std::vector<OutputFile> out;
  for (const ByMark& m : byMark(doc, only)) {
    work::check();
    const Entity& e = *entityOf(doc, m.first);
    const PartData& p = *e.as<PartData>();
    if (p.form != PartData::PlateForm) continue;
    const auto placed = placedParts(e);
    if (placed.empty()) continue;
    const std::string label = m.mark + "  " + p.profile + "  " + p.material + "  x" + std::to_string(m.quantity);
    out.push_back({fileName(m.mark) + ".dxf", m.mark, dxf(placed.front().part, label), m.quantity});
  }
  return out;
}

}  // namespace ak::steel
