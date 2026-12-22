// Handy extras: walls drawn as double lines, numbering, break lines, hatch editing, a calculator.
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

#include <algorithm>

namespace ak::draft {

namespace {
using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

CommandFn ask(const char* what, const char* arg = "") {
  return [what, arg](Session& s) -> Task<void> {
    s.ui({what, arg, {}});
    co_return;
  };
}

// ---- MLINE: two parallel polylines ----
Ents doubled(const std::vector<P2>& path, bool closed, double width, int just) {
  Ents out;
  if (path.size() < 2 || width <= 0) return out;
  // Offsets to the left of the way it was drawn. Top: the picked line is the upper one when drawn to the right.
  double a = just == 0 ? 0 : just == 1 ? width / 2 : width, b = a - width;
  const std::size_t n = path.size(), segs = closed ? n : n - 1;
  for (double d : {a, b}) {
    std::vector<P2> q;
    for (std::size_t i = 0; i < n; ++i) {
      const bool in = closed || i > 0, on = closed || i < segs;
      P2 u = in ? (path[i] - path[(i + n - 1) % n]).unit() : P2{}, w = on ? (path[(i + 1) % n] - path[i]).unit() : P2{};
      if (!in) u = w;
      if (!on) w = u;
      P2 m = u.perp() + w.perp();
      double k = m.dot(m) / 2;
      q.push_back(path[i] + (k > 0.05 ? m / k : u.perp()) * d);
    }
    out.push_back(makePolyline(q, closed));
  }
  return out;
}
Task<> cmdMline(Session& s) {
  static const char* names[] = {"Top", "Zero", "Bottom"};
  int just = int(s.remembered("mljust", 1));
  double width = s.remembered("mlscale", s.tables().metric ? 150 : 6);
  std::vector<P2> pts;
  bool closed = false;
  s.print(std::string("Current settings: Justification = ") + names[just] + ", Width = " + s.len(width));
  for (;;) {
    Preview pv = pts.empty() ? Preview{} : Preview([=](P2 c, Ents& out) { auto p = pts; if (dist(c, p.back()) > 0) p.push_back(c); for (auto& e : doubled(p, false, width, just)) out.push_back(e); });
    Strs keys = pts.empty() ? Strs{"Justification", "Scale"} : pts.size() > 2 ? Strs{"Close", "Undo"} : Strs{"Undo"};
    std::optional<P2> base;
    if (!pts.empty()) base = pts.back();
    Reply r = co_await s.askPoint(pts.empty() ? "Specify start point" : "Specify next point", keys, base, pv);
    if (r.kind == Reply::Point) { if (pts.empty() || dist(pts.back(), r.p) > 1e-12) pts.push_back(r.p); continue; }
    if (r.key("Justification")) {
      Reply k = co_await s.askKey("Enter justification type", {"Top", "Zero", "Bottom"}, names[just]);
      for (int i = 0; i < 3; ++i) if (k.key(names[i])) just = i;
      s.num["mljust"] = just;
      continue;
    }
    if (r.key("Scale")) {
      Reply k = co_await s.askDistance("Enter the width between the lines", {}, {}, s.len(width));
      if (k.kind == Reply::Number && k.n > 0) s.num["mlscale"] = width = k.n;
      continue;
    }
    if (r.key("Undo")) { if (!pts.empty()) pts.pop_back(); continue; }
    if (r.key("Close")) closed = true;
    break;
  }
  for (auto& e : doubled(pts, closed, width, just)) s.add(e);
}

// ---- BREAKLINE: a long line with the zigzag that says "it goes on" ----
Task<> cmdBreakline(Session& s) {
  double size = s.remembered("blsize", s.tables().textHeight * 2);
  auto make = [](P2 a, P2 b, double z) {
    P2 u = (b - a).unit(), n = u.perp(), m = (a + b) * 0.5;
    P2 e = u * (z / 2);
    return makePolyline({a - e, m - e, m - e * 0.5 + n * z, m + e * 0.5 - n * z, m + e, b + e}, false);
  };
  Reply a;
  for (;;) {
    a = co_await s.askPoint("Specify first point for breakline", {"Size"});
    if (!a.key("Size")) break;
    Reply k = co_await s.askDistance("Breakline symbol size", {}, {}, s.len(size));
    if (k.kind == Reply::Number && k.n > 0) s.num["blsize"] = size = k.n;
  }
  if (a.kind != Reply::Point) co_return;
  P2 p = a.p;
  Reply b = co_await s.askPoint("Specify second point for breakline", {}, p, [=](P2 c, Ents& out) { if (dist(c, p) > 0) out.push_back(make(p, c, size)); });
  if (b.kind == Reply::Point && dist(b.p, p) > 0) s.add(make(p, b.p, size));
}

// ---- TCOUNT: numbers in front of, after or instead of texts ----
Task<> cmdTcount(Session& s) {
  auto ids = co_await s.select();
  std::erase_if(ids, [&](Id i) { auto t = s.db.get(i)->type; return t != EType::Text && t != EType::MText; });
  if (ids.empty()) { s.print("No text selected."); co_return; }
  Reply o = co_await s.askKey("Sort selected objects by", {"X", "Y", "Select order"}, "Select order");
  if (o.key("X")) std::stable_sort(ids.begin(), ids.end(), [&](Id a, Id b) { return s.db.get(a)->p().x < s.db.get(b)->p().x; });
  if (o.key("Y")) std::stable_sort(ids.begin(), ids.end(), [&](Id a, Id b) { return s.db.get(a)->p().y > s.db.get(b)->p().y; });
  Reply n = co_await s.askText("Specify starting number and increment (Start,increment)", "1,1");
  int start = 1, step = 1;
  if (n.kind == Reply::Text) { start = std::atoi(n.s.c_str()); auto c = n.s.find(','); if (c != std::string::npos) step = std::atoi(n.s.c_str() + c + 1); }
  Reply k = co_await s.askKey("Placement of numbers in text", {"Overwrite", "Prefix", "Suffix"}, "Prefix");
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    std::string v = std::to_string(start);
    e.text = k.key("Overwrite") ? v : k.key("Suffix") ? e.text + " " + v : v + " " + e.text;
    e.raw.clear();
    s.db.set(i, e);
    start += step;
  }
  s.print(std::to_string(ids.size()) + " numbered.");
}

// ---- HATCHEDIT ----
Task<> cmdHatchedit(Session& s) {
  Id id = 0;
  if (s.selection.size() == 1 && s.db.get(*s.selection.begin())->type == EType::Hatch) id = *s.selection.begin();
  while (!id) {
    Reply r = co_await s.askEntity("Select hatch object");
    if (r.kind == Reply::Enter) co_return;
    if (r.id && s.db.get(r.id)->type == EType::Hatch) id = r.id;
    else s.print("That is not a hatch.");
  }
  Entity e = *s.db.get(id);
  Reply p = co_await s.askText("Enter a pattern name", e.pattern);
  std::string name = p.kind == Reply::Text ? p.s : e.pattern;
  double scale = e.patternScale, angle = e.patternAngle;
  if (!sameName(name, "SOLID")) {
    Reply k = co_await s.askNumber("Specify a scale for the pattern", {}, formatLength(scale, 2, 4));
    if (k.kind == Reply::Number && k.n > 0) scale = k.n;
    k = co_await s.askAngle("Specify an angle for the pattern", {}, {}, s.ang(angle));
    if (k.kind == Reply::Number) angle = k.n;
  }
  if (!sameName(name, "SOLID") && !hatchPattern(name)) throw Fail("There is no pattern called \"" + name + "\". There are " + hatchPatternList() + ".");
  setPattern(e, name, scale, angle, s.tables().metric);
  s.db.set(id, e);
}

// ---- ADDSELECTED: another one like this ----
Task<> cmdAddselected(Session& s) {
  Id id = s.selection.size() == 1 ? *s.selection.begin() : 0;
  if (!id) { Reply r = co_await s.askEntity("Select object"); id = r.id; }
  if (!id) co_return;
  const Entity e = *s.db.get(id);
  Tables t = s.tables();
  t.current = e.props;
  const char* cmd = nullptr;
  switch (e.type) {
    case EType::Line: cmd = "LINE"; break;
    case EType::Polyline: cmd = "PLINE"; break;
    case EType::Circle: cmd = "CIRCLE"; break;
    case EType::Arc: cmd = "ARC"; break;
    case EType::Ellipse: cmd = "ELLIPSE"; break;
    case EType::Spline: cmd = "SPLINE"; break;
    case EType::XLine: cmd = "XLINE"; break;
    case EType::Ray: cmd = "RAY"; break;
    case EType::Point: cmd = "POINT"; break;
    case EType::Text: cmd = "TEXT"; t.textStyle = e.style; t.textHeight = e.height; break;
    case EType::MText: cmd = "MTEXT"; t.textStyle = e.style; t.textHeight = e.height; break;
    case EType::Hatch: cmd = "HATCH"; s.str["hpname"] = e.pattern; s.num["hpscale"] = e.patternScale; s.num["hpang"] = e.patternAngle; break;
    case EType::Insert: cmd = "INSERT"; s.str["insname"] = e.block; break;
    case EType::Dimension: cmd = e.dim == "Aligned" ? "DIMALIGNED" : e.dim == "Radius" ? "DIMRADIUS" : e.dim == "Diameter" ? "DIMDIAMETER" : e.dim == "Angular" ? "DIMANGULAR" : e.dim == "Ordinate" ? "DIMORDINATE" : "DIMLINEAR"; t.dimStyle = e.style; break;
    case EType::Leader: cmd = "MLEADER"; break;
    default: break;
  }
  if (!cmd) throw Fail("That kind of object has no drawing command.");
  s.db.setTables(t);
  s.selection.clear();
  s.ui({"run", cmd, {}});
}

// ---- CAL ----
struct Calc {
  const std::string& t;
  std::size_t i = 0;
  bool ok = true;
  void skip() { while (i < t.size() && t[i] == ' ') ++i; }
  bool eat(char c) { skip(); if (i < t.size() && t[i] == c) { ++i; return true; } return false; }
  double atom() {
    skip();
    if (eat('-')) return -atom();
    if (eat('+')) return atom();
    if (eat('(')) { double v = sum(); if (!eat(')')) ok = false; return v; }
    std::size_t a = i;
    while (i < t.size() && std::isalpha((unsigned char)t[i])) ++i;
    if (i > a) {
      std::string f = lower(t.substr(a, i - a));
      if (f == "pi") return kPi;
      if (!eat('(')) { ok = false; return 0; }
      double v = sum();
      if (!eat(')')) ok = false;
      const double d = kPi / 180;
      if (f == "sqrt") return std::sqrt(v);
      if (f == "abs") return std::fabs(v);
      if (f == "sin") return std::sin(v * d);
      if (f == "cos") return std::cos(v * d);
      if (f == "tan") return std::tan(v * d);
      if (f == "asin") return std::asin(v) / d;
      if (f == "acos") return std::acos(v) / d;
      if (f == "atan") return std::atan(v) / d;
      ok = false;
      return 0;
    }
    // Numbers, feet and inches: 5'6"  5'-6 1/2" is left to the length reader, so take digits and marks together.
    while (i < t.size() && (std::isdigit((unsigned char)t[i]) || t[i] == '.' || t[i] == '\'' || t[i] == '"')) ++i;
    if (i == a) { ok = false; return 0; }
    auto v = parseLength(t.substr(a, i - a));
    if (!v) ok = false;
    return v.value_or(0);
  }
  double power() { double v = atom(); return eat('^') ? std::pow(v, power()) : v; }
  double product() {
    double v = power();
    for (;;) { if (eat('*')) v *= power(); else if (eat('/')) v /= power(); else return v; }
  }
  double sum() {
    double v = product();
    for (;;) { if (eat('+')) v += product(); else if (eat('-')) v -= product(); else return v; }
  }
};
Task<> cmdCal(Session& s) {
  Reply r = co_await s.askText("Expression");
  if (r.kind != Reply::Text) co_return;
  Calc c{r.s};
  double v = c.sum();
  c.skip();
  if (!c.ok || c.i != r.s.size() || !std::isfinite(v)) throw Fail("That expression does not work out. Try 12*(3+4.5) or sqrt(2)*100.");
  std::string plain = formatLength(v, 2, 8), own = s.len(v);
  s.print("= " + plain + (own != plain ? "   " + own : ""));
}

// ---- WBLOCK ----
Task<> cmdWblock(Session& s) {
  Reply k = co_await s.askKey("Write to a new drawing", {"Objects", "Block", "Entire drawing"}, "Objects");
  auto& out = s.outbox;
  out = {};
  out.tables = s.tables();
  if (k.key("Block")) {
    Reply n = co_await s.askText("Enter block name");
    auto* b = n.kind == Reply::Text ? s.tables().block(n.s) : nullptr;
    if (!b) throw Fail("There is no block of that name.");
    out.entities = b->entities;
    out.base = b->base;
  } else if (k.key("Entire drawing")) {
    for (Id i : s.db.order()) out.entities.push_back(*s.db.get(i));
  } else {
    Reply p = co_await s.askPoint("Specify insertion base point", {}, {}, {}, "0,0");
    if (p.kind == Reply::Point) out.base = p.p;
    auto ids = co_await s.select();
    if (ids.empty()) co_return;
    for (Id i : ids) out.entities.push_back(*s.db.get(i));
  }
  s.ui({"wblock", "", {}});
}
}  // namespace

void registerMore(Commands& c) {
  c.add({"MLINE", {"ML"}, "Draw", "Two parallel lines, for walls", cmdMline, true, false});
  c.add({"BREAKLINE", {}, "Draw", "A line with a break symbol", cmdBreakline, true, false});
  c.add({"TCOUNT", {}, "Annotate", "Number texts in order", cmdTcount, true, true});
  c.add({"HATCHEDIT", {"HE", "-HATCHEDIT"}, "Modify", "Change a hatch's pattern, scale and angle", cmdHatchedit, true, true});
  c.add({"ADDSELECTED", {}, "Draw", "Draw another object like the picked one", cmdAddselected, true, true});
  c.add({"CAL", {"QC", "QUICKCALC"}, "Inquiry", "Work out a sum", cmdCal, false, false});
  c.add({"WBLOCK", {"W", "-WBLOCK"}, "Block", "Save objects or a block as a drawing of their own", cmdWblock, false, true});
  c.add({"ORTHO", {}, "Settings", "Straight up or across, on or off (F8)", ask("toggle", "ortho"), false, false});
  c.add({"SNAP", {"SN"}, "Settings", "Snap to a grid, on or off (F9)", ask("toggle", "snap"), false, false});
  c.add({"GRID", {}, "Settings", "Show the grid, on or off (F7)", ask("toggle", "grid"), false, false});
  c.add({"POLAR", {}, "Settings", "Polar tracking, on or off (F10)", ask("toggle", "polar"), false, false});
  c.add({"DYNMODE", {}, "Settings", "Typing beside the cursor, on or off (F12)", ask("toggle", "dyn"), false, false});
  c.add({"LWDISPLAY", {}, "Settings", "Show line weights, on or off", ask("toggle", "lwt"), false, false});
  c.add({"QUICKPROPERTIES", {"QP"}, "Settings", "Small properties box beside a selection, on or off", ask("toggle", "qp"), false, false});
  c.add({"PUBLISH", {}, "File", "Every sheet in one PDF", ask("plotall"), false, false});
  c.add({"SCRIPT", {"SCR"}, "File", "Run commands from a text file", ask("script"), false, false});
}

}  // namespace ak::draft
