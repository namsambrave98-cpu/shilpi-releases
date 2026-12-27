// NEST: lays flat parts out on sheets with as little waste as it can, and NESTCHECK, which
// looks over the layout after pieces have been moved by hand. A part is a closed outline with
// whatever lies inside it: holes, score lines, marks and its name. All of it travels together.
#include <akriti/draft/text.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/nest_job.hpp>
#include <akriti/nesting.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <regex>

namespace ak::draft {

namespace {

using nesting::Found;
using nesting::FoundPart;
using nesting::Loop;
using nesting::quantityIn;

constexpr const char* kSheetLayer = "NEST-SHEET";
constexpr const char* kNameLayer = "NEST-NAMES";

double perMm(const Tables& t) { return nesting::unitsPerMm(t); }
// A typed length. 8' or 6" mean feet and inches whatever the drawing is in.
std::optional<double> typedLength(const Tables& t, const std::string& s) {
  auto v = parseLength(s);
  if (v && (s.find('\'') != std::string::npos || s.find('"') != std::string::npos)) return *v * 25.4 * perMm(t);
  return v;
}
std::string num(double v, int places = 2) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  std::string s = b;
  if (s.find('.') != std::string::npos) {
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
  }
  return s;
}

// The part as the nester wants it, about the lower left corner of its outline.
nest::Part asNestPart(const Found& f, const FoundPart& p, P2 origin) {
  nest::Part out;
  for (P2 q : f.loops[p.loop].pts) out.outline.push_back({q.x - origin.x, q.y - origin.y});
  for (int h : p.holes) {
    out.holes.emplace_back();
    for (P2 q : f.loops[h].pts) out.holes.back().push_back({q.x - origin.x, q.y - origin.y});
  }
  return out;
}

void ensureLayer(Session& s, const char* name, int colour) {
  if (s.tables().layer(name)) return;
  Tables t = s.tables();
  LayerDef l;
  l.name = name;
  l.color = colour;
  t.layers.push_back(l);
  s.db.setTables(t);
}

struct Settings {
  double width, height, gap, margin, seconds;
  std::string turn;
  nest::Mode mode;
  bool mirror, names, holes;
  int copies;
};
Settings settings(Session& s) {
  const double mm = perMm(s.tables());
  Settings o;
  o.width = s.remembered("nest.width", 2440 * mm);
  o.height = s.remembered("nest.height", 1220 * mm);
  o.gap = s.remembered("nest.gap", 2 * mm);
  o.margin = s.remembered("nest.margin", 5 * mm);
  o.seconds = s.remembered("nest.seconds", 20);
  o.turn = s.str.count("nest.turn") ? s.str["nest.turn"] : "Free";
  o.mode = static_cast<nest::Mode>(std::clamp(static_cast<int>(s.remembered("nest.mode", 0)), 0, 3));
  o.mirror = s.remembered("nest.mirror", 0) != 0;
  o.names = s.remembered("nest.names", 1) != 0;
  o.holes = s.remembered("nest.holes", 1) != 0;
  o.copies = static_cast<int>(s.remembered("nest.copies", 1));
  return o;
}
void keep(Session& s, const Settings& o) {
  s.num["nest.width"] = o.width;
  s.num["nest.height"] = o.height;
  s.num["nest.gap"] = o.gap;
  s.num["nest.margin"] = o.margin;
  s.num["nest.seconds"] = o.seconds;
  s.str["nest.turn"] = o.turn;
  s.num["nest.mode"] = static_cast<int>(o.mode);
  s.num["nest.mirror"] = o.mirror;
  s.num["nest.names"] = o.names;
  s.num["nest.holes"] = o.holes;
  s.num["nest.copies"] = o.copies;
}
std::vector<double> anglesFor(const std::string& turn) {
  if (lower(turn) == "free") return {};
  double step = lower(turn) == "none" ? 360 : std::atof(turn.c_str());
  if (step <= 0) step = 360;
  std::vector<double> out;
  for (double d = 0; d < 360 - 1e-9; d += step) out.push_back(d * kPi / 180);
  return out;
}

Task<> cmdNest(Session& s) {
  auto ids = co_await s.select("Select parts to nest, with their holes, marks and names");
  if (ids.empty()) co_return;
  Settings o = settings(s);
  for (;;) {
    s.print((o.width > 0 ? "Sheet " + s.len(o.width) + " x " + s.len(o.height) : "Roll " + s.len(o.height) + " wide") + ", gap " + s.len(o.gap) + ", edge " +
            s.len(o.margin) + ", turning " + o.turn + (o.mirror ? ", may flip" : "") + ", " + std::to_string(o.copies) + " of each, " + num(o.seconds, 0) + " seconds.");
    Reply k = co_await s.askKey("Press Enter to nest or change", {"Go", "Sheet", "Gap", "Edge", "Turn", "Flip", "Copies", "Time", "Names", "Holes", "Mode"}, "Go");
    if (k.key("Go")) break;
    if (k.key("Sheet")) {
      Reply r = co_await s.askText("Sheet length,width (length 0 for a roll)", s.len(o.width) + "," + s.len(o.height));
      if (r.kind == Reply::Text) {
        const auto c = r.s.find_first_of(",xX*");
        std::optional<double> w, h;
        if (c != std::string::npos) w = typedLength(s.tables(), r.s.substr(0, c)), h = typedLength(s.tables(), r.s.substr(c + 1));
        if (w && h && *w >= 0 && *h > 0) o.width = *w, o.height = *h;
        else s.print("Type two sizes, such as 2440,1220 or 8',4'.");
      }
    } else if (k.key("Gap") || k.key("Edge")) {
      const bool gap = k.key("Gap");
      Reply r = co_await s.askText(gap ? "Least gap between parts, cut width included" : "Clear border round the sheet", s.len(gap ? o.gap : o.margin));
      if (r.kind == Reply::Text) {
        auto v = typedLength(s.tables(), r.s);
        if (v && *v >= 0) (gap ? o.gap : o.margin) = *v;
        else s.print("Not a size.");
      }
    } else if (k.key("Turn")) {
      Reply r = co_await s.askText("Free, None, or a step in degrees such as 90 or 180 (for a grain)", o.turn);
      if (r.kind == Reply::Text) {
        const std::string v = lower(r.s);
        if (v == "free" || v == "f") o.turn = "Free";
        else if (v == "none" || v == "n" || v == "0") o.turn = "None";
        else if (std::atof(v.c_str()) > 0) o.turn = num(std::atof(v.c_str()));
        else s.print("Type Free, None or a number of degrees.");
      }
    } else if (k.key("Flip")) {
      Reply r = co_await s.askKey("May parts be turned face down", {"Yes", "No"}, o.mirror ? "Yes" : "No");
      o.mirror = r.key("Yes");
    } else if (k.key("Names")) {
      Reply r = co_await s.askKey("Write a name on each piece", {"Yes", "No"}, o.names ? "Yes" : "No");
      o.names = r.key("Yes");
    } else if (k.key("Mode")) {
      Reply r = co_await s.askKey("Way of nesting: Ribbons for long curved strips, Surfaces for large plates", {"Automatic", "General", "Ribbons", "Surfaces"},
                                  nesting::kModeNames[static_cast<int>(o.mode)]);
      for (int i = 0; i < 4; ++i)
        if (r.key(nesting::kModeNames[i])) o.mode = static_cast<nest::Mode>(i);
    } else if (k.key("Holes")) {
      Reply r = co_await s.askKey("Put small parts inside the holes of large ones", {"Yes", "No"}, o.holes ? "Yes" : "No");
      o.holes = r.key("Yes");
    } else if (k.key("Copies")) {
      Reply r = co_await s.askNumber("Copies of every part", {}, std::to_string(o.copies));
      if (r.kind == Reply::Number && r.n >= 1 && r.n <= 10000) o.copies = static_cast<int>(r.n);
    } else if (k.key("Time")) {
      Reply r = co_await s.askNumber("Seconds to spend (longer packs tighter)", {}, num(o.seconds, 0));
      if (r.kind == Reply::Number && r.n >= 0 && r.n <= 3600) o.seconds = r.n;
    }
  }
  keep(s, o);

  const Found f = nesting::findParts(s.db, ids);
  if (f.parts.empty()) {
    s.print("No closed outline was selected.");
    co_return;
  }
  const double mm = perMm(s.tables()), flatness = 0.02 * mm;
  std::vector<nest::Part> parts;
  std::vector<P2> origins;
  int pieces = 0;
  for (const FoundPart& p : f.parts) {
    origins.push_back(f.loops[p.loop].box.lo);
    nest::Part n = asNestPart(f, p, origins.back());
    n.quantity = p.quantity * o.copies;
    n.angles = anglesFor(o.turn);
    n.mayMirror = o.mirror;
    pieces += n.quantity;
    parts.push_back(std::move(n));
  }
  if (pieces > 1500) {
    s.print(std::to_string(pieces) + " pieces are too many for one go; nest up to 1500.");
    co_return;
  }
  nest::Options opt;
  opt.width = o.width;
  opt.height = o.height;
  opt.margin = o.margin;
  opt.gap = o.gap + 2 * flatness;               // curves were followed to within this
  opt.tolerance = std::min(0.15 * mm, o.gap * 0.1);
  opt.seconds = o.seconds;
  opt.mode = o.mode;
  opt.partInPart = o.holes;
  s.print("Nesting " + std::to_string(pieces) + " pieces of " + std::to_string(parts.size()) + " parts...");
  const nest::Result r = nest::nest(parts, opt);
  if (r.placements.empty()) {
    s.print("None of the parts fits the sheet.");
    co_return;
  }

  // Draw the sheets to the right of what was selected, and the pieces on them.
  ensureLayer(s, kSheetLayer, 8);
  Box2 from;
  for (Id i : ids)
    if (const Entity* e = s.db.get(i)) from.add(boundsIn(*e, s.tables()));
  const double between = o.height * 0.15;
  const double textSize = o.height / 40;
  double x = from.hi.x + between;
  std::vector<P2> at;
  for (std::size_t k = 0; k < r.sheets.size(); ++k) {
    const nest::SheetUse& u = r.sheets[k];
    const double w = o.width > 0 ? o.width : u.length;
    const P2 o0{x, from.lo.y};
    at.push_back(o0);
    Entity rect = makePolyline({o0, o0 + P2{w, 0}, o0 + P2{w, o.height}, o0 + P2{0, o.height}}, true);
    rect.props.layer = kSheetLayer;
    s.add(rect, false);
    Entity label = makeText(o0 - P2{0, textSize * 1.6},
                            "Sheet " + std::to_string(k + 1) + " of " + std::to_string(r.sheets.size()) + ": " + std::to_string(u.parts) + " pieces, " +
                                num(100 * u.usage, 1) + "% used",
                            textSize);
    label.props.layer = kSheetLayer;
    s.add(label, false);
    x += w + between;
  }
  // Group names that are not taken yet.
  int run = 1;
  for (Id i : s.db.order()) {
    const std::string& g = s.db.get(i)->group;
    if (g.rfind("NEST", 0) == 0) run = std::max(run, std::atoi(g.c_str() + 4) + 1);
  }
  bool named = false;
  std::vector<std::string> names(parts.size());
  std::vector<nest::V> labelAt(parts.size());
  std::vector<double> labelRoom(parts.size(), 0);
  for (std::size_t p = 0; p < parts.size(); ++p) {
    names[p] = f.parts[p].name.empty() ? "P" + std::to_string(p + 1) : f.parts[p].name;
    labelAt[p] = nest::labelPoint(parts[p], &labelRoom[p]);
  }
  std::vector<Id> made;
  for (const nest::Placement& pl : r.placements) {
    const FoundPart& p = f.parts[pl.part];
    Xform m = Xform::move(at[pl.sheet] + P2{pl.x, pl.y}) * Xform::rotate({}, pl.angle);
    if (pl.mirrored) m = m * Xform::mirror({0, 0}, {0, 1});
    m = m * Xform::move(-origins[pl.part]);
    const std::string group = "NEST" + std::to_string(run) + " " + names[pl.part] + " #" + std::to_string(pl.copy + 1);
    for (Id i : p.ids) {
      const Entity* src = s.db.get(i);
      if (!src) continue;
      Entity e = *src;
      if ((e.type == EType::Text || e.type == EType::MText) && (i == p.nameId || !e.text.empty())) {
        int q = 0;
        std::string rest;
        if (quantityIn(e.text, q, rest)) {          // "x4" is for the nester, not for the metal
          if (rest.empty()) continue;
          changeWords(e, rest);
        }
      }
      e.handle.clear();
      e.sources.clear();
      e.group = group;
      transform(e, m);
      made.push_back(s.add(e, false));
    }
    if (o.names && f.parts[pl.part].nameId == 0) {
      const std::string& name = names[pl.part];
      const double room = labelRoom[pl.part];
      const double h = std::min({textSize * 0.6, room * 0.8, room * 2.6 / std::max<std::size_t>(name.size(), 1)});
      if (h > 0.8 * mm) {
        const nest::V c = labelAt[pl.part];
        const P2 world = (Xform::move(at[pl.sheet] + P2{pl.x, pl.y}) * Xform::rotate({}, pl.angle) *
                          (pl.mirrored ? Xform::mirror({0, 0}, {0, 1}) : Xform{}))(P2{c.x, c.y});
        ensureLayer(s, kNameLayer, 3);
        Entity text = makeText(world - P2{h * 0.33 * static_cast<double>(name.size()), h * 0.5}, name, h);
        text.props.layer = kNameLayer;
        text.group = group;
        made.push_back(s.add(text, false));
        named = true;
      }
    }
  }
  s.ui({"zoom", "extents", {}});

  // What came of it.
  std::string out = std::to_string(r.placed()) + " pieces on " + std::to_string(r.sheets.size()) + (o.width > 0 ? (r.sheets.size() == 1 ? " sheet." : " sheets.") : " length of roll.");
  for (std::size_t k = 0; k < r.sheets.size(); ++k) {
    const nest::SheetUse& u = r.sheets[k];
    out += "\n  Sheet " + std::to_string(k + 1) + ": " + std::to_string(u.parts) + " pieces, " + num(100 * u.usage, 1) + "% of it used, filled to " + s.len(u.length) + ".";
    if (o.width > 0 && k + 1 == r.sheets.size() && o.width - u.length > 0.02 * o.width)
      out += " Offcut left: " + s.len(o.width - u.length) + " x " + s.len(o.height) + ".";
  }
  out += "\n  Material used, not counting the offcut: " + num(100 * r.usage, 1) + "%.";
  for (std::size_t p = 0; p < r.unplaced.size(); ++p)
    if (r.unplaced[p]) out += "\n  " + std::to_string(r.unplaced[p]) + " of " + names[p] + " do not fit the sheet and were left out.";
  if (f.loose) out += "\n  " + std::to_string(f.loose) + " objects lie on no part and were left behind.";
  if (f.doubled) out += "\n  " + std::to_string(f.doubled) + " outlines were drawn twice; one of each was used.";
  if (named) out += std::string("\n  Names are on layer ") + kNameLayer + "; switch it off if they are not to be marked.";
  s.print(out);
}

// ---- NESTCHECK ------------------------------------------------------------------------------
Task<> cmdNestcheck(Session& s) {
  std::vector<Id> ids;
  if (!s.selection.empty()) ids.assign(s.selection.begin(), s.selection.end());
  s.selection.clear();
  Settings o = settings(s);
  Reply r = co_await s.askText("Least gap between pieces", s.len(o.gap));
  if (r.kind == Reply::Text)
    if (auto v = typedLength(s.tables(), r.s); v && *v >= 0) o.gap = *v;
  // Sheets are the outlines on their layer.
  std::vector<Box2> sheets;
  for (Id i : s.db.order()) {
    const Entity& e = *s.db.get(i);
    if (e.props.layer == kSheetLayer && e.type == EType::Polyline && e.closed) sheets.push_back(bounds(e));
  }
  if (ids.empty())                                       // every nested piece
    for (Id i : s.db.order())
      if (s.db.get(i)->group.rfind("NEST", 0) == 0) ids.push_back(i);
  const Found f = nesting::findParts(s.db, ids);
  if (f.parts.empty()) {
    s.print("There are no nested pieces to check.");
    co_return;
  }
  const double mm = perMm(s.tables());
  std::vector<nest::Part> parts;
  std::vector<nest::Placement> places;
  P2 lo{1e300, 1e300};
  for (const FoundPart& p : f.parts) lo = {std::min(lo.x, f.loops[p.loop].box.lo.x), std::min(lo.y, f.loops[p.loop].box.lo.y)};
  for (std::size_t p = 0; p < f.parts.size(); ++p) {
    parts.push_back(asNestPart(f, f.parts[p], lo - P2{1, 1}));
    places.push_back({static_cast<int>(p), 0, 0, 0, 0, 0, false});
  }
  nest::Options opt;
  opt.width = 0;
  opt.height = 1e300;
  opt.margin = 0;
  opt.gap = std::max(o.gap - 0.05 * mm, 0.0);
  auto clashes = nest::check(parts, places, opt);
  int touching = 0, outside = 0;
  std::set<std::size_t> bad;
  for (const auto& c : clashes) {
    if (c.b < 0) continue;
    ++touching;
    bad.insert(static_cast<std::size_t>(c.a));
    bad.insert(static_cast<std::size_t>(c.b));
  }
  if (!sheets.empty())
    for (std::size_t p = 0; p < f.parts.size(); ++p) {
      const Box2& b = f.loops[f.parts[p].loop].box;
      const bool on = std::any_of(sheets.begin(), sheets.end(), [&](const Box2& sh) { return sh.grown(-o.margin + 0.05 * mm).contains(b); });
      if (!on) ++outside, bad.insert(p);
    }
  if (bad.empty()) {
    s.print(std::to_string(f.parts.size()) + " pieces checked: all clear.");
    co_return;
  }
  for (std::size_t p : bad) s.selection.insert(f.parts[p].ids.begin(), f.parts[p].ids.end());
  std::string out = std::to_string(f.parts.size()) + " pieces checked.";
  if (touching) out += " " + std::to_string(touching) + " pairs are closer than the gap or overlap.";
  if (outside) out += " " + std::to_string(outside) + " are off a sheet or in its border.";
  s.print(out + " They are selected.");
}

}  // namespace

void registerNest(Commands& c) {
  c.add({"NEST", {"NESTING"}, "Modify", "Lay closed parts out on sheets with the least waste", cmdNest, true, true});
  c.add({"NESTCHECK", {}, "Modify", "Look for pieces that overlap or sit too close after moving them", cmdNestcheck, false, true});
}

}  // namespace ak::draft
