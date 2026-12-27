#include <akriti/draft/text.hpp>
#include <akriti/draft/nest_job.hpp>

#include <akriti/draft/file.hpp>
#include <akriti/draft/files.hpp>
#include <akriti/draft/geom2d.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <regex>
#include <sstream>

namespace ak::draft::nesting {

namespace {

constexpr const char* kSheetLayerName = "NEST-SHEET";
constexpr double kFlat = 0.02;              // mm: how closely curves are followed

std::string num(double v, int places = 2) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  std::string s = b;
  if (s.find('.') != std::string::npos) {
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
  }
  return s == "-0" ? "0" : s;
}

double loopArea(const std::vector<P2>& p) {
  double a = 0;
  for (std::size_t i = 0; i < p.size(); ++i) a += p[i].cross(p[(i + 1) % p.size()]);
  return std::fabs(a) / 2;
}
bool inLoop(const std::vector<P2>& p, P2 q) {
  bool in = false;
  for (std::size_t i = 0; i < p.size(); ++i) {
    const P2 a = p[i], b = p[(i + 1) % p.size()];
    if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) in = !in;
  }
  return in;
}
std::vector<P2> clean(std::vector<P2> p, double near) {
  std::vector<P2> out;
  for (P2 q : p)
    if (out.empty() || dist(out.back(), q) > near) out.push_back(q);
  while (out.size() > 1 && dist(out.front(), out.back()) <= near) out.pop_back();
  return out;
}
bool isText(const Entity& e) { return e.type == EType::Text || e.type == EType::MText; }
double polyLength(const nest::Poly& p) {
  double l = 0;
  for (std::size_t i = 0; i < p.size(); ++i) {
    const nest::V a = p[i], b = p[(i + 1) % p.size()];
    l += std::hypot(b.x - a.x, b.y - a.y);
  }
  return l;
}
Box2 boxOf(const nest::Poly& p) {
  Box2 b;
  for (nest::V q : p) b.add(P2{q.x, q.y});
  return b;
}
nest::V mapped(const Xform& m, nest::V p) {
  const P2 q = m(P2{p.x, p.y});
  return {q.x, q.y};
}
nest::Poly mapped(const Xform& m, const nest::Poly& p) {
  nest::Poly out;
  out.reserve(p.size());
  for (nest::V q : p) out.push_back(mapped(m, q));
  return out;
}

// Layers, line types and styles of `from` that `into` lacks.
void mergeTables(Tables& into, const Tables& from) {
  for (const auto& l : from.layers)
    if (!into.layer(l.name)) into.layers.push_back(l);
  for (const auto& t : from.linetypes)
    if (std::none_of(into.linetypes.begin(), into.linetypes.end(), [&](const auto& x) { return x.name == t.name; })) into.linetypes.push_back(t);
  for (const auto& t : from.textStyles)
    if (std::none_of(into.textStyles.begin(), into.textStyles.end(), [&](const auto& x) { return x.name == t.name; })) into.textStyles.push_back(t);
  for (const auto& t : from.dimStyles)
    if (std::none_of(into.dimStyles.begin(), into.dimStyles.end(), [&](const auto& x) { return x.name == t.name; })) into.dimStyles.push_back(t);
  for (const auto& [name, b] : from.blocks) into.blocks.emplace(name, b);
}
void ensureLayer(Tables& t, const std::string& name, int colour) {
  if (t.layer(name)) return;
  LayerDef l;
  l.name = name;
  l.color = colour;
  t.layers.push_back(l);
}

// The text of an object without formatting, as one line.
std::string plainText(const Entity& e) {
  std::string s = e.text;
  if (const auto n = s.find('\n'); n != std::string::npos) s = s.substr(0, n);
  return s;
}

}  // namespace

const char* useName(Use u) { return u == Use::Cut ? "Cut" : u == Use::Attach ? "Attach" : "Ignore"; }

double unitsPerMm(const Tables& t) {
  const std::string u = lower(t.insunits);
  if (u == "inches") return 1 / 25.4;
  if (u == "feet") return 1 / 304.8;
  if (u == "centimeters") return 0.1;
  if (u == "meters") return 0.001;
  return 1;
}

// "x4", "QTY 4", "4 NOS" on their own, or after a name: "Lock A x4".
bool quantityIn(const std::string& text, int& qty, std::string& rest) {
  static const std::regex alone(R"(^\s*(?:(?:qty|quantity)\s*[:=.\-]?\s*(\d{1,4})|x\s*(\d{1,4})|(\d{1,4})\s*(?:nos?|pcs?|x)\.?)\s*$)", std::regex::icase);
  static const std::regex after(R"(^(.*?)[\s,;\-]+(?:(?:qty|quantity)\s*[:=.\-]?\s*(\d{1,4})|x\s*(\d{1,4})|(\d{1,4})\s*(?:nos?|pcs?)\.?)\s*$)", std::regex::icase);
  std::smatch m;
  if (std::regex_match(text, m, alone)) {
    for (int i = 1; i <= 3; ++i)
      if (m[i].matched) qty = std::stoi(m[i]);
    rest.clear();
    return true;
  }
  if (std::regex_match(text, m, after)) {
    for (int i = 2; i <= 4; ++i)
      if (m[i].matched) qty = std::stoi(m[i]);
    rest = m[1];
    return true;
  }
  return false;
}

Use guessUse(const std::string& layer) {
  const std::string s = lower(layer);
  auto has = [&](const char* w) { return s.find(w) != std::string::npos; };
  if (has("sheet") || has("dim") || has("defpoints") || has("border") || has("title")) return Use::Ignore;
  if (has("etch") || has("mark") || has("text") || has("name") || has("label") || has("attach") || has("engrav") || has("scribe") || has("bend") || has("note"))
    return Use::Attach;
  return Use::Cut;
}

std::vector<LayerInfo> layersOf(const Db& db, const std::vector<Id>& ids) {
  std::map<std::string, LayerInfo> found;
  for (Id i : ids) {
    const Entity* e = db.get(i);
    if (!e) continue;
    LayerInfo& l = found[e->props.layer];
    l.name = e->props.layer;
    ++l.objects;
  }
  Tables t = db.tables();
  std::vector<LayerInfo> out;
  for (auto& [name, l] : found) {
    if (const LayerDef* d = t.layer(name)) l.colour = d->color;
    l.use = name == kSheetLayerName ? Use::Ignore : guessUse(name);
    out.push_back(l);
  }
  return out;
}

Found findParts(const Db& db, const std::vector<Id>& ids, const std::function<Use(const Entity&)>& use) {
  const Tables& t = db.tables();
  const double mm = unitsPerMm(t), tol = kFlat * mm, joinTol = 0.05 * mm;
  Found f;
  std::vector<Id> marks;
  struct Open {
    std::vector<P2> pts;
    Id id;
    bool used = false;
  };
  std::vector<Open> open;
  auto addLoop = [&](std::vector<P2> pts, std::vector<Id> from) {
    pts = clean(std::move(pts), tol / 4);
    if (pts.size() < 3 || loopArea(pts) <= tol * tol) return false;
    Loop l;
    l.area = loopArea(pts);
    for (P2 p : pts) l.box.add(p);
    l.pts = std::move(pts);
    l.ids = std::move(from);
    f.loops.push_back(std::move(l));
    return true;
  };
  auto wholeTurn = [](const Entity& e) { return e.type == EType::Circle || (e.type == EType::Ellipse && std::fabs(e.a1 - e.a0) >= 2 * kPi - 1e-9); };
  for (Id i : ids) {
    const Entity* e = db.get(i);
    if (!e || (!use && e->props.layer == kSheetLayerName)) continue;   // with choices made, the choice counts
    const Use u = use ? use(*e) : Use::Cut;
    if (u == Use::Ignore) continue;
    if (u == Use::Attach) {
      marks.push_back(i);
    } else if (e->type == EType::Insert) {
      // A block is one object: its closed outlines count, and the whole of it moves.
      bool any = false;
      for (const Entity& in : expand(*e, t))
        if (in.isCurve() && (wholeTurn(in) || isClosed(in))) any = addLoop(flatten(in, tol), {i}) || any;
      if (!any) marks.push_back(i);
    } else if (e->isCurve() && e->type != EType::XLine && e->type != EType::Ray) {
      auto pts = flatten(*e, tol);
      if (wholeTurn(*e) || isClosed(*e) || (pts.size() > 3 && dist(pts.front(), pts.back()) <= joinTol)) {
        if (!addLoop(pts, {i})) marks.push_back(i);
      } else if (pts.size() >= 2) {
        open.push_back({std::move(pts), i});
      }
    } else {
      marks.push_back(i);
    }
  }
  // Lines and arcs that meet end to end make outlines too.
  for (std::size_t a = 0; a < open.size(); ++a) {
    if (open[a].used) continue;
    std::vector<P2> run = open[a].pts;
    std::vector<std::size_t> in{a};
    open[a].used = true;
    for (bool grew = true; grew && dist(run.front(), run.back()) > joinTol;) {
      grew = false;
      for (std::size_t b = 0; b < open.size() && !grew; ++b) {
        if (open[b].used) continue;
        const auto& p = open[b].pts;
        if (dist(run.back(), p.front()) <= joinTol) run.insert(run.end(), p.begin() + 1, p.end()), grew = true;
        else if (dist(run.back(), p.back()) <= joinTol) run.insert(run.end(), p.rbegin() + 1, p.rend()), grew = true;
        if (grew) open[b].used = true, in.push_back(b);
      }
    }
    std::vector<Id> from;
    for (std::size_t k : in) from.push_back(open[k].id);
    if (!(run.size() > 3 && dist(run.front(), run.back()) <= joinTol && addLoop(run, from))) {
      // Not closed: each is a line on some part. Let the others try again.
      marks.push_back(open[a].id);
      for (std::size_t k = 1; k < in.size(); ++k) open[in[k]].used = false;
    }
  }
  // Which outline is inside which.
  std::vector<int> bySize(f.loops.size());
  for (std::size_t i = 0; i < bySize.size(); ++i) bySize[i] = static_cast<int>(i);
  std::stable_sort(bySize.begin(), bySize.end(), [&](int a, int b) { return f.loops[a].area > f.loops[b].area; });
  std::vector<char> copyOf(f.loops.size(), 0);
  for (std::size_t k = 0; k < bySize.size(); ++k) {
    Loop& l = f.loops[bySize[k]];
    for (std::size_t j = k; j-- > 0;) {                 // smallest first among the larger ones
      const Loop& big = f.loops[bySize[j]];
      if (copyOf[bySize[j]] || !big.box.grown(joinTol).contains(l.box)) continue;
      if (std::fabs(big.area - l.area) <= 1e-6 * big.area && dist(big.box.lo, l.box.lo) <= joinTol && dist(big.box.hi, l.box.hi) <= joinTol) {
        copyOf[bySize[k]] = 1;                          // drawn twice
        ++f.doubled;
        break;
      }
      int in = 0, of = 0;
      for (std::size_t v = 0; v < l.pts.size(); v += std::max<std::size_t>(1, l.pts.size() / 7)) ++of, in += inLoop(big.pts, l.pts[v]);
      if (in * 2 > of) {
        l.parent = bySize[j];
        l.depth = big.depth + 1;
        break;
      }
    }
  }
  std::vector<int> partOf(f.loops.size(), -1);
  for (int i : bySize) {
    const Loop& l = f.loops[i];
    if (copyOf[i]) continue;
    if (l.depth % 2 == 0) {
      partOf[i] = static_cast<int>(f.parts.size());
      FoundPart p;
      p.loop = i;
      p.ids = l.ids;
      f.parts.push_back(std::move(p));
    } else {
      FoundPart& p = f.parts[partOf[l.parent]];
      p.holes.push_back(i);
      partOf[i] = partOf[l.parent];
      p.ids.insert(p.ids.end(), l.ids.begin(), l.ids.end());
    }
  }
  for (std::size_t i = 0; i < f.loops.size(); ++i)
    if (copyOf[i]) marks.insert(marks.end(), f.loops[i].ids.begin(), f.loops[i].ids.end());
  // Everything else belongs to the part it lies on.
  std::vector<Box2> grown;
  for (const FoundPart& p : f.parts) grown.push_back(f.loops[p.loop].box.grown(joinTol));
  for (Id i : marks) {
    const Entity& e = *db.get(i);
    P2 at;
    if (isText(e)) {
      const Box2 b = boundsIn(e, t);
      at = b.valid() ? b.center() : e.p();
    } else if (e.isCurve() && !wholeTurn(e)) {
      const Range r = range(e);
      at = pointAt(e, (r.lo + r.hi) / 2);
    } else {
      const Box2 b = boundsIn(e, t);
      at = b.valid() ? b.center() : e.p();
    }
    int host = -1;
    for (std::size_t p = 0; p < f.parts.size(); ++p) {
      const FoundPart& part = f.parts[p];
      const Loop& l = f.loops[part.loop];
      if (!grown[p].contains(at) || !inLoop(l.pts, at)) continue;
      bool inHole = false;
      for (int h : part.holes) inHole = inHole || inLoop(f.loops[h].pts, at);
      if (!inHole && (host < 0 || l.area < f.loops[f.parts[host].loop].area)) host = static_cast<int>(p);
    }
    if (host < 0) {
      ++f.loose;
      continue;
    }
    f.parts[host].ids.push_back(i);
  }
  // Names and quantities written on the parts.
  for (FoundPart& p : f.parts) {
    for (Id i : p.ids) {
      const Entity& e = *db.get(i);
      if (!isText(e)) continue;
      int q = 0;
      std::string rest = e.text;
      if (quantityIn(e.text, q, rest) && q > 0) p.quantity = q;
      if (p.name.empty() && !rest.empty() && rest.size() <= 40 && rest.find('\n') == std::string::npos) p.name = rest, p.nameId = i;
    }
  }
  return f;
}

// ---- parts ---------------------------------------------------------------------------------------
double Part::width() const { return boxOf(outline).hi.x - boxOf(outline).lo.x; }
double Part::height() const { return boxOf(outline).hi.y - boxOf(outline).lo.y; }
double Part::area() const {
  double a = nest::area(outline);
  for (const auto& h : holes) a -= nest::area(h);
  return a;
}
double Part::cutLength() const {
  double l = polyLength(outline);
  for (const auto& h : holes) l += polyLength(h);
  return l;
}
int Job::totalQuantity() const {
  int n = 0;
  for (const Part& p : parts) n += p.quantity;
  return n;
}

namespace {

void apply(Part& p, const Xform& m) {
  p.outline = mapped(m, p.outline);
  for (auto& h : p.holes) h = mapped(m, h);
  for (auto& e : p.objects) transform(e, m);
}
// Back to the lower left corner.
void settle(Part& p) {
  const Box2 b = boxOf(p.outline);
  apply(p, Xform::move({-b.lo.x, -b.lo.y}));
}
bool sameShape(const Part& a, const Part& b) {
  auto same = [](const nest::Poly& x, const nest::Poly& y) {
    if (x.size() != y.size()) return false;
    for (std::size_t i = 0; i < x.size(); ++i)
      if (std::hypot(x[i].x - y[i].x, x[i].y - y[i].y) > 0.05) return false;
    return true;
  };
  if (a.name != b.name || a.objects.size() != b.objects.size() || a.holes.size() != b.holes.size() || !same(a.outline, b.outline)) return false;
  for (std::size_t i = 0; i < a.holes.size(); ++i)
    if (!same(a.holes[i], b.holes[i])) return false;
  for (std::size_t i = 0; i < a.objects.size(); ++i)
    if (a.objects[i].type != b.objects[i].type || a.objects[i].props.layer != b.objects[i].props.layer || a.objects[i].text != b.objects[i].text) return false;
  return true;
}
Part shapePart(const std::string& name, const std::vector<Entity>& objects, const std::vector<std::vector<P2>>& loops, int quantity) {
  Part p;
  p.name = name;
  p.objects = objects;
  for (P2 q : clean(loops.front(), kFlat / 4)) p.outline.push_back({q.x, q.y});
  for (std::size_t i = 1; i < loops.size(); ++i) {
    p.holes.emplace_back();
    for (P2 q : clean(loops[i], kFlat / 4)) p.holes.back().push_back({q.x, q.y});
  }
  p.quantity = std::max(1, quantity);
  settle(p);
  return p;
}

}  // namespace

Imported addParts(Job& job, const Db& db, const std::vector<Id>& ids, const std::map<std::string, Use>& layers, const std::string& fallbackName,
                  bool groupSame) {
  auto use = [&](const Entity& e) {
    const auto it = layers.find(e.props.layer);
    return it == layers.end() ? Use::Cut : it->second;
  };
  const Found f = findParts(db, ids, use);
  Imported out;
  out.loose = f.loose;
  out.doubled = f.doubled;
  const Tables& t = db.tables();
  const double mm = unitsPerMm(t);
  mergeTables(job.tables, t);
  int unnamed = 0;
  for (const FoundPart& found : f.parts) {
    const P2 lo = f.loops[found.loop].box.lo;
    const Xform toPart = Xform::scale({}, 1 / mm, 1 / mm) * Xform::move({-lo.x, -lo.y});
    Part p;
    for (P2 q : f.loops[found.loop].pts) p.outline.push_back({(q.x - lo.x) / mm, (q.y - lo.y) / mm});
    for (int h : found.holes) {
      p.holes.emplace_back();
      for (P2 q : f.loops[h].pts) p.holes.back().push_back({(q.x - lo.x) / mm, (q.y - lo.y) / mm});
    }
    for (Id i : found.ids) {
      const Entity* src = db.get(i);
      if (!src) continue;
      std::vector<Entity> pieces;
      if (src->type == EType::Insert) pieces = expand(*src, t);
      else pieces.push_back(*src);
      for (Entity e : pieces) {
        if (isText(e)) {
          int q = 0;
          std::string rest;
          if (quantityIn(e.text, q, rest)) {          // "x4" is for the nester, not for the metal
            if (rest.empty()) continue;
            changeWords(e, rest);
          }
        }
        e.handle.clear();
        e.sources.clear();
        e.group.clear();
        e.space.clear();
        transform(e, toPart);
        p.objects.push_back(std::move(e));
      }
    }
    p.name = found.name;
    if (p.name.empty()) {
      ++unnamed;
      p.name = fallbackName + (f.parts.size() > 1 ? " " + std::to_string(unnamed) : "");
    }
    p.quantity = found.quantity;
    out.pieces += p.quantity;
    bool merged = false;
    if (groupSame)
      for (Part& old : job.parts) {
        Part probe = p;
        if (found.name.empty()) probe.name = old.name;
        if (sameShape(old, probe)) {
          old.quantity += p.quantity;
          merged = true;
          break;
        }
      }
    if (!merged) job.parts.push_back(std::move(p)), ++out.parts;
  }
  return out;
}

Part rectanglePart(const std::string& name, double x, double y, int quantity) {
  const std::vector<P2> pts{{0, 0}, {x, 0}, {x, y}, {0, y}};
  return shapePart(name, {makePolyline(pts, true)}, {pts}, quantity);
}
Part circlePart(const std::string& name, double radius, int quantity) {
  const Entity c = makeCircle({radius, radius}, radius);
  return shapePart(name, {c}, {flatten(c, kFlat)}, quantity);
}
Part ringPart(const std::string& name, double outer, double inner, int quantity) {
  const Entity a = makeCircle({outer, outer}, outer), b = makeCircle({outer, outer}, inner);
  return shapePart(name, {a, b}, {flatten(a, kFlat), flatten(b, kFlat)}, quantity);
}
void turnPart(Part& p, double degrees) {
  apply(p, Xform::rotate({}, degrees * kPi / 180));
  settle(p);
}
void flipPart(Part& p, bool horizontal) {
  apply(p, horizontal ? Xform::mirror({0, 0}, {0, 1}) : Xform::mirror({0, 0}, {1, 0}));
  settle(p);
}

void addCsv(Job& job, const std::string& text, const OpenDrawing& file, std::string& notes) {
  std::istringstream in(text);
  std::string line;
  int row = 0;
  while (std::getline(in, line)) {
    ++row;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t,") == std::string::npos) continue;
    std::vector<std::string> f{""};
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
      const char c = line[i];
      if (c == '"') {
        if (quoted && i + 1 < line.size() && line[i + 1] == '"') f.back() += '"', ++i;
        else quoted = !quoted;
      } else if (c == ',' && !quoted) f.emplace_back();
      else f.back() += c;
    }
    f.resize(10);
    const std::string type = lower(f[0]);
    if (type == "type") continue;
    auto value = [&](int i, double otherwise) {
      return f[i].find_first_not_of(" \t") == std::string::npos ? otherwise : std::atof(f[i].c_str());
    };
    const int quantity = std::max(1, static_cast<int>(value(2, 1)));
    const int rotation = static_cast<int>(value(3, -1));
    const bool sheet = value(7, 0) != 0;
    const std::string name = !f[1].empty() ? f[1] : "Row " + std::to_string(row);
    const std::size_t before = job.parts.size();
    if (sheet) {
      if (type == "rectangle" && value(8, 0) > 0 && value(9, 0) > 0) job.sheets.push_back({name, value(8, 0), value(9, 0), quantity});
      else notes += "Line " + std::to_string(row) + ": a sheet must be a Rectangle with two sizes.\n";
      continue;
    }
    if (type == "rectangle" && value(8, 0) > 0 && value(9, 0) > 0) job.parts.push_back(rectanglePart(name, value(8, 0), value(9, 0), quantity));
    else if (type == "circle" && value(8, 0) > 0) job.parts.push_back(circlePart(name, value(8, 0), quantity));
    else if (type == "ring" && value(9, 0) > 0 && value(8, 0) > value(9, 0)) job.parts.push_back(ringPart(name, value(8, 0), value(9, 0), quantity));
    else if (type == "file" && file) {
      MemDb db;
      std::string why;
      if (!file(f[1], db, why)) {
        notes += "Line " + std::to_string(row) + ": " + f[1] + " would not open. " + why + "\n";
        continue;
      }
      std::map<std::string, Use> uses;
      for (const auto& l : layersOf(db, db.order())) uses[l.name] = l.use;
      std::string stem = f[1].substr(f[1].find_last_of("/\\") + 1);
      stem = stem.substr(0, stem.find_last_of('.'));
      addParts(job, db, db.order(), uses, stem);
      for (std::size_t p = before; p < job.parts.size(); ++p) job.parts[p].quantity *= quantity;
    } else {
      notes += "Line " + std::to_string(row) + " was not understood.\n";
      continue;
    }
    for (std::size_t p = before; p < job.parts.size(); ++p) {
      job.parts[p].rotation = rotation < 0 ? -1 : rotation;
      job.parts[p].tilt = value(4, 0);
      job.parts[p].mirror = value(5, 0) != 0;
      job.parts[p].priority = std::clamp(static_cast<int>(value(6, 2)), 0, 4);
    }
  }
}

// ---- running ---------------------------------------------------------------------------------------
namespace {

struct Prepared {
  std::vector<nest::Part> parts;
  nest::Options opt;
  std::vector<int> sheetOf;                 // stock entry to job sheet
};
double cross(const Settings& s, const SheetLayout& l) { return s.direction % 180 == 0 ? l.width : l.length; }

Prepared prepare(const Job& job) {
  Prepared out;
  const Settings& s = job.set;
  const int dir = ((s.direction % 360) + 360) % 360;
  for (const Part& p : job.parts) {
    nest::Part n;
    n.outline = p.outline;
    n.holes = p.holes;
    n.quantity = p.quantity;
    n.mayMirror = p.mirror;
    n.priority = 4 - std::clamp(p.priority, 0, 4);
    if (p.rotation >= 0) {
      const int step = p.rotation == 0 ? 360 : p.rotation;
      for (int a = 0; a < 360; a += step) {
        // The layout is turned by `dir` afterwards, so the nester is given the turns less that.
        const double base = (a - dir) * kPi / 180;
        n.angles.push_back(base);
        if (p.tilt > 0) n.angles.push_back(base - p.tilt * kPi / 180), n.angles.push_back(base + p.tilt * kPi / 180);
      }
    }
    out.parts.push_back(std::move(n));
  }
  const double l = s.left, r = s.uniformEdge ? s.left : s.right, t = s.uniformEdge ? s.left : s.top, b = s.uniformEdge ? s.left : s.bottom;
  for (std::size_t i = 0; i < job.sheets.size(); ++i) {
    const Sheet& sh = job.sheets[i];
    const double il = sh.length - l - r, iw = sh.width - t - b;
    if (il <= 0 || iw <= 0 || sh.quantity <= 0) continue;
    nest::Stock k;
    k.width = dir % 180 == 0 ? il : iw;
    k.height = dir % 180 == 0 ? iw : il;
    k.quantity = sh.quantity;
    out.opt.stock.push_back(k);
    out.sheetOf.push_back(static_cast<int>(i));
  }
  if (!out.opt.stock.empty()) out.opt.width = out.opt.stock[0].width, out.opt.height = out.opt.stock[0].height;
  out.opt.margin = 0;
  out.opt.gap = s.spacing + 2 * kFlat;
  out.opt.tolerance = std::min(0.15, s.spacing * 0.1);
  out.opt.seconds = s.fixedRun ? s.runSeconds : 3600;
  out.opt.partInPart = s.partInPart;
  out.opt.mode = s.mode;
  return out;
}

Layout layoutOf(const Job& job, const Prepared& pre, const nest::Result& r, double seconds) {
  Layout out;
  out.seconds = seconds;
  out.wanted = job.totalQuantity();
  out.unplaced = r.unplaced;
  out.unplaced.resize(job.parts.size(), 0);
  out.raw = r;
  const Settings& s = job.set;
  const int dir = ((s.direction % 360) + 360) % 360;
  const double left = s.left, right = s.uniformEdge ? s.left : s.right, top = s.uniformEdge ? s.left : s.top, bottom = s.uniformEdge ? s.left : s.bottom;
  for (const nest::SheetUse& u : r.sheets) {
    const Sheet& sh = job.sheets[pre.sheetOf.empty() ? 0 : pre.sheetOf[std::clamp<int>(u.stock, 0, static_cast<int>(pre.sheetOf.size()) - 1)]];
    SheetLayout sl;
    sl.name = sh.name;
    sl.length = sh.length;
    sl.width = sh.width;
    out.sheets.push_back(sl);
  }
  std::vector<Box2> reachBox(out.sheets.size());
  for (const nest::Placement& pl : r.placements) {
    SheetLayout& sl = out.sheets[pl.sheet];
    const double il = sl.length - left - right, iw = sl.width - top - bottom;
    Xform turn;
    if (dir == 90) turn = Xform::move({il, 0}) * Xform::rotate({}, kPi / 2);
    else if (dir == 180) turn = Xform::move({il, iw}) * Xform::rotate({}, kPi);
    else if (dir == 270) turn = Xform::move({0, iw}) * Xform::rotate({}, -kPi / 2);
    Xform m = Xform::move({pl.x, pl.y}) * Xform::rotate({}, pl.angle);
    if (pl.mirrored) m = m * Xform::mirror({0, 0}, {0, 1});
    Placed p;
    p.part = pl.part;
    p.copy = pl.copy;
    p.m = Xform::move({left, bottom}) * turn * m;
    for (nest::V q : job.parts[pl.part].outline) {
      const nest::V w = mapped(p.m, q);
      reachBox[pl.sheet].add(P2{w.x, w.y});
    }
    sl.partArea += job.parts[pl.part].area();
    sl.parts.push_back(p);
  }
  out.placed = static_cast<int>(r.placements.size());
  for (std::size_t k = 0; k < out.sheets.size(); ++k) {
    SheetLayout& sl = out.sheets[k];
    const Box2& b = reachBox[k];
    if (b.valid())
      sl.reach = dir == 0 ? b.hi.x + right : dir == 90 ? b.hi.y + top : dir == 180 ? sl.length - b.lo.x + left : sl.width - b.lo.y + bottom;
    sl.util = sl.partArea / (sl.length * sl.width);
    sl.utilToEnd = sl.reach > 0 ? sl.partArea / (sl.reach * cross(s, sl)) : 0;
    const bool last = k + 1 == out.sheets.size();
    out.partArea += sl.partArea;
    out.sheetArea += last ? sl.reach * cross(s, sl) : sl.length * sl.width;
    out.length += last ? sl.reach : (dir % 180 == 0 ? sl.length : sl.width);
  }
  out.util = out.sheetArea > 0 ? out.partArea / out.sheetArea : 0;
  return out;
}

}  // namespace

std::string cannotRun(const Job& job) {
  if (job.parts.empty()) return "Add some parts first (Parts tab).";
  if (job.totalQuantity() < 1) return "Every quantity is nought.";
  if (job.totalQuantity() > 3000) return "More than 3000 pieces is too many for one run.";
  if (job.sheets.empty()) return "Add a sheet first (Sheets tab).";
  if (prepare(job).opt.stock.empty()) return "No sheet has room inside its edge spacing, or every sheet quantity is nought.";
  return {};
}

Layout run(const Job& job, const std::atomic<bool>* stop, const std::function<void(const Layout&)>& found,
           const std::function<void(double)>& progress) {
  Prepared pre = prepare(job);
  const auto began = std::chrono::steady_clock::now();
  auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
  pre.opt.stop = stop;
  pre.opt.progress = progress;
  if (found) pre.opt.better = [&](const nest::Result& r) { found(layoutOf(job, pre, r, since())); };
  const nest::Result r = nest::nest(pre.parts, pre.opt);
  return layoutOf(job, pre, r, since());
}

int clashes(const Job& job, const Layout& l) {
  Prepared pre = prepare(job);
  return static_cast<int>(nest::check(pre.parts, l.raw.placements, pre.opt, l.raw.sheets).size());
}

std::vector<Nest> nestsOf(const Layout& l) {
  std::vector<Nest> out;
  auto same = [&](const SheetLayout& a, const SheetLayout& b) {
    if (a.parts.size() != b.parts.size() || a.length != b.length || a.width != b.width) return false;
    std::vector<char> used(b.parts.size(), 0);
    for (const Placed& p : a.parts) {
      bool hit = false;
      for (std::size_t j = 0; j < b.parts.size() && !hit; ++j) {
        const Placed& q = b.parts[j];
        if (used[j] || q.part != p.part) continue;
        if (std::fabs(p.m.tx - q.m.tx) < 0.1 && std::fabs(p.m.ty - q.m.ty) < 0.1 && std::fabs(p.m.a - q.m.a) < 1e-4 && std::fabs(p.m.b - q.m.b) < 1e-4 &&
            std::fabs(p.m.c - q.m.c) < 1e-4 && std::fabs(p.m.d - q.m.d) < 1e-4)
          used[j] = 1, hit = true;
      }
      if (!hit) return false;
    }
    return true;
  };
  for (std::size_t k = 0; k < l.sheets.size(); ++k) {
    bool merged = false;
    for (Nest& n : out)
      if (same(l.sheets[n.first], l.sheets[k])) {
        ++n.times;
        n.sheets.push_back(static_cast<int>(k));
        merged = true;
        break;
      }
    if (!merged) out.push_back({static_cast<int>(k), 1, {static_cast<int>(k)}});
  }
  return out;
}

// ---- drawing ---------------------------------------------------------------------------------------
std::vector<Id> draw(const Job& job, const Layout& l, const DrawOptions& o, Db& db, P2 at) {
  Tables t = db.tables();
  mergeTables(t, job.tables);
  if (o.sheetOutlines || o.statistics) ensureLayer(t, o.sheetLayer, 8);
  if (o.singleLayer) ensureLayer(t, o.partsLayer, 7);
  if (o.labels) ensureLayer(t, "NEST-NAMES", 3);
  db.setTables(t);
  const double mm = unitsPerMm(db.tables());
  int run = 1;
  for (Id i : db.order()) {
    const std::string& g = db.get(i)->group;
    if (g.rfind("NEST", 0) == 0) run = std::max(run, std::atoi(g.c_str() + 4) + 1);
  }
  const auto nests = nestsOf(l);
  std::vector<int> which;
  if (o.only >= 0 && o.only < static_cast<int>(nests.size())) which.push_back(nests[o.only].first);
  else
    for (std::size_t k = 0; k < l.sheets.size(); ++k) which.push_back(static_cast<int>(k));
  std::vector<Id> made;
  auto put = [&](Entity e) { made.push_back(db.add(std::move(e))); };
  const int turn = ((o.orientation % 360) + 360) % 360;
  double x = 0;
  for (int k : which) {
    const SheetLayout& s = l.sheets[k];
    const double w = turn % 180 == 0 ? s.length : s.width, h = turn % 180 == 0 ? s.width : s.length;
    Xform orient;
    if (turn == 90) orient = Xform::move({s.width, 0}) * Xform::rotate({}, kPi / 2);
    else if (turn == 180) orient = Xform::move({s.length, s.width}) * Xform::rotate({}, kPi);
    else if (turn == 270) orient = Xform::move({0, s.length}) * Xform::rotate({}, -kPi / 2);
    const Xform place = Xform::move(at) * Xform::scale({}, mm, mm) * Xform::move({x, 0});
    const P2 o0 = at + P2{x * mm, 0};
    if (o.sheetOutlines) {
      Entity rect = makePolyline({o0, o0 + P2{w * mm, 0}, o0 + P2{w * mm, h * mm}, o0 + P2{0, h * mm}}, true);
      rect.props.layer = o.sheetLayer;
      put(rect);
    }
    const double textSize = std::min(s.length, s.width) / 40 * mm;
    if (o.statistics) {
      Entity label = makeText(o0 - P2{0, textSize * 1.6},
                              "Sheet " + std::to_string(k + 1) + " of " + std::to_string(l.sheets.size()) + ": " + num(s.length) + " x " + num(s.width) + ", " +
                                  std::to_string(s.parts.size()) + " pieces, " + num(100 * s.util, 1) + "% used",
                              textSize);
      label.props.layer = o.sheetLayer;
      put(label);
    }
    for (const Placed& p : s.parts) {
      const Part& part = job.parts[p.part];
      const Xform m = place * orient * p.m;
      const std::string group = "NEST" + std::to_string(run) + " " + part.name + " #" + std::to_string(p.copy + 1);
      bool named = false;
      for (const Entity& src : part.objects) {
        Entity e = src;
        named = named || isText(e);
        transform(e, m);
        if (o.singleLayer) e.props.layer = o.partsLayer;
        e.group = group;
        put(std::move(e));
      }
      if (o.labels && !named) {
        nest::Part n;
        n.outline = part.outline;
        n.holes = part.holes;
        double room = 0;
        const nest::V c = nest::labelPoint(n, &room);
        const double h2 = std::min({textSize * 0.6 / mm, room * 0.8, room * 2.6 / std::max<std::size_t>(part.name.size(), 1)});
        if (h2 > 0.8) {
          const P2 world = m(P2{c.x, c.y});
          Entity text = makeText(world - P2{h2 * mm * 0.33 * static_cast<double>(part.name.size()), h2 * mm * 0.5}, part.name, h2 * mm);
          text.props.layer = "NEST-NAMES";
          text.group = group;
          put(std::move(text));
        }
      }
    }
    x += w + std::max(100.0, w * 0.05);
  }
  return made;
}

void partDrawing(const Job& job, int part, MemDb& out) {
  blankDrawing(out);
  Tables t = out.tables();
  mergeTables(t, job.tables);
  out.setTables(t);
  if (part < 0 || part >= static_cast<int>(job.parts.size())) return;
  out.begin("part");
  for (const Entity& e : job.parts[part].objects) out.add(e);
  out.commit();
}

void layoutDrawing(const Job& job, const Layout& l, const DrawOptions& o, MemDb& out) {
  blankDrawing(out);
  out.begin("nest");
  draw(job, l, o, out, {0, 0});
  out.commit();
}

// ---- tables and reports -----------------------------------------------------------------------------
namespace {

std::string csvField(const std::string& s) {
  if (s.find_first_of(",\"\n") == std::string::npos) return s;
  std::string out = "\"";
  for (char c : s) out += c == '"' ? "\"\"" : std::string(1, c);
  return out + "\"";
}
std::string html(const std::string& s) {
  std::string out;
  for (char c : s)
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  return out;
}
struct Summary {
  int nests = 0, sheets = 0, nested = 0;
  double sheetArea = 0, partArea = 0;
  struct Size {
    std::string name;
    double length, width;
    int needed;
  };
  std::vector<Size> sizes;
  std::vector<int> made;                    // for each part
};
Summary summaryOf(const Job& job, const Layout& l) {
  Summary s;
  s.nests = static_cast<int>(nestsOf(l).size());
  s.sheets = static_cast<int>(l.sheets.size());
  s.nested = l.placed;
  s.made.resize(job.parts.size(), 0);
  for (const SheetLayout& sh : l.sheets) {
    s.sheetArea += sh.length * sh.width;
    s.partArea += sh.partArea;
    for (const Placed& p : sh.parts) ++s.made[p.part];
    auto it = std::find_if(s.sizes.begin(), s.sizes.end(), [&](const Summary::Size& z) { return z.length == sh.length && z.width == sh.width; });
    if (it == s.sizes.end()) s.sizes.push_back({sh.name, sh.length, sh.width, 1});
    else ++it->needed;
  }
  return s;
}

}  // namespace

std::string partDataCsv(const Job& job) {
  std::string out = "Name,Dim X,Dim Y,Area,Cut Distance,Entry Points,Quantity\n";
  for (const Part& p : job.parts)
    out += csvField(p.name) + "," + num(p.width()) + "," + num(p.height()) + "," + num(p.area()) + "," + num(p.cutLength()) + "," + std::to_string(p.pierces()) + "," +
           std::to_string(p.quantity) + "\n";
  return out;
}

std::string summaryCsv(const Job& job, const Layout& l) {
  const Summary s = summaryOf(job, l);
  std::string out = "Job Summary\nNo. of Nests," + std::to_string(s.nests) + "\nNo. of Sheets," + std::to_string(s.sheets) + "\nParts Nested," + std::to_string(s.nested) +
                    " of " + std::to_string(l.wanted) + "\nNesting Efficiency %," + num(100 * l.util) + "\nSheet Utilization %," +
                    num(s.sheetArea > 0 ? 100 * s.partArea / s.sheetArea : 0) + "\nArea (Sheets) mm2," + num(s.sheetArea, 0) + "\nArea (Parts) mm2," + num(s.partArea, 0) + "\n";
  if (job.set.costPerM2 > 0) out += "Estimated Material Cost," + num(s.sheetArea / 1e6 * job.set.costPerM2) + "\n";
  out += "\nSheet Requirements\nSheet Name,Qty Needed,X Dim,Y Dim,Area\n";
  for (const auto& z : s.sizes)
    out += csvField(z.name) + "," + std::to_string(z.needed) + "," + num(z.length) + "," + num(z.width) + "," + num(z.length * z.width * z.needed, 0) + "\n";
  out += "\nParts List\nNested Part Name,Nested Qty,Req Qty,Diff To Req,X Dim,Y Dim,Area\n";
  for (std::size_t i = 0; i < job.parts.size(); ++i) {
    const Part& p = job.parts[i];
    out += csvField(p.name) + "," + std::to_string(s.made[i]) + "," + std::to_string(p.quantity) + "," + std::to_string(s.made[i] - p.quantity) + "," + num(p.width()) + "," +
           num(p.height()) + "," + num(p.area() * s.made[i], 0) + "\n";
  }
  return out;
}

std::string sheetSvg(const Job& job, const SheetLayout& s, double width, bool ids) {
  const double k = width / s.length, height = s.width * k;
  auto path = [&](const nest::Poly& p, const Xform& m) {
    std::string d;
    for (std::size_t i = 0; i < p.size(); ++i) {
      const nest::V q = mapped(m, p[i]);
      d += (i ? "L" : "M") + num(q.x * k, 1) + " " + num(height - q.y * k, 1);
    }
    return d + "Z";
  };
  std::string out = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + num(width, 0) + " " + num(height, 0) + "\" width=\"100%\">" +
                    "<rect x=\"0\" y=\"0\" width=\"" + num(width, 0) + "\" height=\"" + num(height, 0) + "\" fill=\"#eef3f8\" stroke=\"#1d4e89\"/>";
  for (const Placed& p : s.parts) {
    const Part& part = job.parts[p.part];
    std::string d = path(part.outline, p.m);
    for (const auto& h : part.holes) d += path(h, p.m);
    out += "<path d=\"" + d + "\" fill=\"#f2b8a2\" fill-rule=\"evenodd\" stroke=\"#8a2b0e\" stroke-width=\"0.6\"/>";
  }
  if (ids)
    for (const Placed& p : s.parts) {
      const Part& part = job.parts[p.part];
      nest::Part n;
      n.outline = part.outline;
      n.holes = part.holes;
      const nest::V c = mapped(p.m, nest::labelPoint(n));
      out += "<text x=\"" + num(c.x * k, 1) + "\" y=\"" + num(height - c.y * k + 3, 1) + "\" font-size=\"8\" text-anchor=\"middle\" font-family=\"sans-serif\">" +
             std::to_string(p.part + 1) + "</text>";
    }
  return out + "</svg>";
}

std::string reportHtml(const Job& job, const Layout& l, bool detailed, const std::string& title, const std::string& when) {
  const Summary s = summaryOf(job, l);
  std::string out = "<!doctype html><html><head><meta charset=\"utf-8\"><title>" + html(title) +
                    "</title><style>body{font:13px/1.45 system-ui,Segoe UI,sans-serif;margin:24px;color:#111}h1{font-size:19px}h2{font-size:15px;margin-top:20px}"
                    "table{border-collapse:collapse;margin:6px 0}td,th{border:1px solid #bbb;padding:3px 9px;text-align:right}td:first-child,th:first-child{text-align:left}"
                    ".page{page-break-before:always}svg{max-height:70vh}</style></head><body>";
  out += "<h1>" + std::string(detailed ? "Detailed Report" : "Summary Report") + ": " + html(title) + "</h1><p>" + html(when) + "</p>";
  auto row = [](const std::vector<std::string>& cells, const char* tag = "td") {
    std::string r = "<tr>";
    for (const auto& c : cells) r += std::string("<") + tag + ">" + c + "</" + tag + ">";
    return r + "</tr>";
  };
  if (!detailed) {
    out += "<h2>Job Summary</h2><table>" + row({"No. of Nests", std::to_string(s.nests)}) + row({"No. of Sheets", std::to_string(s.sheets)}) +
           row({"Parts Nested", std::to_string(s.nested) + " of " + std::to_string(l.wanted)}) + row({"Nesting Efficiency", num(100 * l.util) + "%"}) +
           row({"Sheet Utilization", num(s.sheetArea > 0 ? 100 * s.partArea / s.sheetArea : 0) + "%"}) + row({"Area (Sheets)", num(s.sheetArea / 1e6, 3) + " m&sup2;"}) +
           row({"Area (Parts)", num(s.partArea / 1e6, 3) + " m&sup2;"});
    if (job.set.costPerM2 > 0) out += row({"Estimated Material Cost", num(s.sheetArea / 1e6 * job.set.costPerM2)});
    out += "</table><h2>Sheet Requirements</h2><table>" + row({"Sheet Name", "Qty Needed", "X Dim", "Y Dim", "Area (m&sup2;)"}, "th");
    for (const auto& z : s.sizes)
      out += row({html(z.name), std::to_string(z.needed), num(z.length), num(z.width), num(z.length * z.width * z.needed / 1e6, 3)});
    out += "</table><h2>Parts List</h2><table>" + row({"Nested Part Name", "Nested Qty", "Req Qty", "Diff To Req", "X Dim", "Y Dim", "Area (mm&sup2;)"}, "th");
    for (std::size_t i = 0; i < job.parts.size(); ++i) {
      const Part& p = job.parts[i];
      out += row({html(p.name), std::to_string(s.made[i]), std::to_string(p.quantity), std::to_string(s.made[i] - p.quantity), num(p.width()), num(p.height()),
                  num(p.area() * s.made[i], 0)});
    }
    return out + "</table></body></html>";
  }
  int n = 0;
  for (const Nest& nest : nestsOf(l)) {
    const SheetLayout& sh = l.sheets[nest.first];
    out += std::string(n ? "<div class=\"page\">" : "<div>") + "<h2>Nest " + std::to_string(n + 1) + " (x" + std::to_string(nest.times) + ")</h2><table>" +
           row({"Sheet", html(sh.name)}) + row({"Sheet Dims", num(sh.length) + " x " + num(sh.width)}) + row({"Nest Length", num(sh.reach, 0)}) +
           row({"Sheet Area", num(sh.length * sh.width / 1e6, 3) + " m&sup2;"}) + row({"Total Part Area", num(sh.partArea / 1e6, 3) + " m&sup2;"}) +
           row({"Nest Efficiency", num(100 * sh.utilToEnd) + "%"}) + row({"Sheet Utilization", num(100 * sh.util) + "%"}) +
           row({"Parts Nested", std::to_string(sh.parts.size())}) + "</table>" + sheetSvg(job, sh, 1100, true);
    std::map<int, int> qty;
    for (const Placed& p : sh.parts) ++qty[p.part];
    out += "<table>" + row({"ID", "Part Name", "Width", "Length", "Cut Length", "Area", "Qty in Nest", "Prod by Nest", "Total in Job"}, "th");
    for (const auto& [part, count] : qty) {
      const Part& p = job.parts[part];
      out += row({std::to_string(part + 1), html(p.name), num(p.width()), num(p.height()), num(p.cutLength(), 0), num(p.area(), 0), std::to_string(count),
                  std::to_string(count * nest.times), std::to_string(p.quantity)});
    }
    out += "</table></div>";
    ++n;
  }
  return out + "</body></html>";
}

// ---- keeping a job ---------------------------------------------------------------------------------
std::string writeJob(const Job& job) {
  using json = nlohmann::json;
  json j;
  j["shilpiNest"] = 1;
  const Settings& s = job.set;
  j["settings"] = {{"spacing", s.spacing}, {"uniformEdge", s.uniformEdge}, {"top", s.top}, {"left", s.left}, {"right", s.right}, {"bottom", s.bottom},
                   {"fixedRun", s.fixedRun}, {"runSeconds", s.runSeconds}, {"direction", s.direction}, {"partInPart", s.partInPart}, {"mode", static_cast<int>(s.mode)}, {"costPerM2", s.costPerM2}};
  for (const Sheet& sh : job.sheets) j["sheets"].push_back({{"name", sh.name}, {"length", sh.length}, {"width", sh.width}, {"quantity", sh.quantity}});
  for (const Part& p : job.parts) {
    MemDb db;
    blankDrawing(db);
    Tables t = db.tables();
    mergeTables(t, job.tables);
    db.setTables(t);
    db.asGiven = true;
    for (const Entity& e : p.objects) db.add(e);
    auto poly = [](const nest::Poly& q) {
      json a = json::array();
      for (nest::V v : q) a.push_back(v.x), a.push_back(v.y);
      return a;
    };
    json jp = {{"name", p.name}, {"quantity", p.quantity}, {"rotation", p.rotation}, {"tilt", p.tilt}, {"mirror", p.mirror}, {"priority", p.priority},
               {"outline", poly(p.outline)}, {"holes", json::array()}, {"drawing", writeDrawing(db)}};
    for (const auto& h : p.holes) jp["holes"].push_back(poly(h));
    j["parts"].push_back(std::move(jp));
  }
  return j.dump(1, ' ', false, json::error_handler_t::replace);
}

bool readJob(const std::string& text, Job& job, std::string& why) {
  using json = nlohmann::json;
  try {
    const json j = json::parse(text);
    if (!j.contains("shilpiNest")) {
      why = "This is not a nesting job.";
      return false;
    }
    Job out;
    const json& js = j.at("settings");
    Settings& s = out.set;
    s.spacing = js.value("spacing", s.spacing);
    s.uniformEdge = js.value("uniformEdge", s.uniformEdge);
    s.top = js.value("top", s.top);
    s.left = js.value("left", s.left);
    s.right = js.value("right", s.right);
    s.bottom = js.value("bottom", s.bottom);
    s.fixedRun = js.value("fixedRun", s.fixedRun);
    s.runSeconds = js.value("runSeconds", s.runSeconds);
    s.direction = js.value("direction", s.direction);
    s.partInPart = js.value("partInPart", s.partInPart);
    s.mode = static_cast<nest::Mode>(std::clamp(js.value("mode", 0), 0, 3));
    s.costPerM2 = js.value("costPerM2", s.costPerM2);
    for (const json& sh : j.value("sheets", json::array()))
      out.sheets.push_back({sh.value("name", std::string("Sheet")), sh.value("length", 2440.0), sh.value("width", 1220.0), sh.value("quantity", 100)});
    for (const json& jp : j.value("parts", json::array())) {
      Part p;
      p.name = jp.value("name", std::string("Part"));
      p.quantity = jp.value("quantity", 1);
      p.rotation = jp.value("rotation", -1);
      p.tilt = jp.value("tilt", 0.0);
      p.mirror = jp.value("mirror", false);
      p.priority = std::clamp(jp.value("priority", 2), 0, 4);
      auto poly = [](const json& a) {
        nest::Poly q;
        for (std::size_t i = 0; i + 1 < a.size(); i += 2) q.push_back({a[i].get<double>(), a[i + 1].get<double>()});
        return q;
      };
      p.outline = poly(jp.at("outline"));
      for (const json& h : jp.value("holes", json::array())) p.holes.push_back(poly(h));
      MemDb db;
      std::string bad;
      if (!readDrawing(jp.at("drawing").get<std::string>(), db, bad)) {
        why = "A part in the job could not be read. " + bad;
        return false;
      }
      mergeTables(out.tables, db.tables());
      for (Id i : db.order()) p.objects.push_back(*db.get(i));
      if (p.outline.size() < 3) continue;
      out.parts.push_back(std::move(p));
    }
    job = std::move(out);
    return true;
  } catch (const std::exception&) {
    why = "The job file is damaged.";
    return false;
  }
}

}  // namespace ak::draft::nesting
