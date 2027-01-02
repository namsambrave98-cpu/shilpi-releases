#include <akriti/draft/text.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/drafting.hpp>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

int attachOf(const std::string& k) {
  static const std::pair<const char*, int> m[] = {{"TL", 1}, {"TC", 2}, {"TR", 3}, {"ML", 4}, {"MC", 5}, {"MR", 6}, {"BL", 7}, {"BC", 8}, {"BR", 9}};
  for (auto& [n, v] : m) if (k == n) return v;
  return 0;
}

Task<> cmdText(Session& s) {
  const Tables& t0 = s.tables();
  s.print("Current text style:  \"" + t0.textStyle + "\"  Text height:  " + s.len(t0.textHeight) + "  Annotative:  No");
  int attach = 0;
  Reply r;
  for (;;) {
    r = co_await s.askPoint(attach ? "Specify the alignment point of text" : "Specify start point of text", {"Justify", "Style"});
    if (r.key("Justify")) {
      Reply k = co_await s.askKey("Enter an option", {"Left", "Center", "Right", "Middle", "TL", "TC", "TR", "ML", "MC", "MR", "BL", "BC", "BR"}, "Left");
      attach = k.key("Left") ? 0 : k.key("Center") ? 8 : k.key("Right") ? 9 : k.key("Middle") ? 5 : attachOf(k.s);
      continue;
    }
    if (r.key("Style")) {
      Reply k = co_await s.askText("Enter style name", s.tables().textStyle);
      if (k.kind == Reply::Text) {
        if (!s.tables().textStyleDef(k.s)) { s.print("Cannot find text style \"" + k.s + "\"."); continue; }
        Tables t = s.tables();
        t.textStyle = t.textStyleDef(k.s)->name;
        s.db.setTables(t);
      }
      continue;
    }
    break;
  }
  if (r.kind != Reply::Point) co_return;
  P2 at = r.p;
  auto* st = s.tables().textStyleDef(s.tables().textStyle);
  double h = st ? st->height : 0;
  const double wf = st ? st->widthFactor : 1;  // read now: setting the tables below replaces the style
  if (h <= 0) {
    Reply k = co_await s.askDistance("Specify height", {}, at, s.len(s.tables().textHeight));
    h = k.kind == Reply::Number && k.n > 0 ? k.n : s.tables().textHeight;
    Tables t = s.tables();
    t.textHeight = h;
    s.db.setTables(t);
  }
  double rot = s.remembered("textrot", 0);
  Reply k = co_await s.askAngle("Specify rotation angle of text", {}, at, s.ang(rot));
  rot = s.direction(k, rot);
  s.num["textrot"] = rot - s.tables().ucs.angle;
  // Line after line until an empty one.
  for (;;) {
    Ask q;
    q.prompt = "Enter text";
    q.want = WantText;
    P2 here = at;
    q.preview = [here, h, rot](P2, Ents& out) { out.push_back(makeLine(here, here + polar({}, rot + kPi / 2, h))); };
    k = co_await s.ask(std::move(q));
    if (k.kind != Reply::Text) co_return;
    Entity e = makeText(at, "", h, rot);
    typeWords(e, k.s);
    e.attach = attach;
    e.widthFactor = wf;
    e.style = s.tables().textStyle;
    s.add(e);
    at = at + polar({}, rot - kPi / 2, h * 5 / 3);
  }
}

Task<> cmdMtext(Session& s) {
  s.print("Current text style:  \"" + s.tables().textStyle + "\"  Text height:  " + s.len(s.tables().textHeight));
  Reply r = co_await s.askPoint("Specify first corner");
  if (r.kind != Reply::Point) co_return;
  P2 a = r.p;
  int attach = 1;
  double h = s.tables().textHeight, rot = 0;                    // from the X of the UCS
  const double base = s.tables().ucs.angle;
  for (;;) {
    r = co_await s.askPoint("Specify opposite corner", {"Height", "Justify", "Rotation"}, a, [a, &s](P2 c, Ents& out) { out.push_back(makePolyline(s.rect(a, c), true)); }, "", Session::Corner);
    if (r.key("Height")) {
      Reply k = co_await s.askDistance("Specify height", {}, a, s.len(h));
      if (k.kind == Reply::Number && k.n > 0) {
        h = k.n;
        Tables t = s.tables();
        t.textHeight = h;
        s.db.setTables(t);
      }
      continue;
    }
    if (r.key("Justify")) { Reply k = co_await s.askKey("Enter justification", {"TL", "TC", "TR", "ML", "MC", "MR", "BL", "BC", "BR"}, "TL"); attach = std::max(1, attachOf(k.s)); continue; }
    if (r.key("Rotation")) { Reply k = co_await s.askAngle("Specify rotation angle", {}, a, s.ang(rot)); rot = s.direction(k, rot) - base; continue; }
    break;
  }
  if (r.kind != Reply::Point) co_return;
  P2 c = r.p;
  // The app shows a text box here; typed lines work as well, "\P" starts a new line.
  Ask q;
  q.prompt = "MText";
  q.want = WantText;
  q.base = a;
  q.band = false;
  Reply k = co_await s.ask(std::move(q));
  if (k.kind != Reply::Text) co_return;
  Entity e;
  e.type = EType::MText;
  const Xform to = Xform::rotate({}, base), own = Xform::rotate({}, -base);
  a = own(a), c = own(c);
  double x0 = std::min(a.x, c.x), x1 = std::max(a.x, c.x), y0 = std::min(a.y, c.y), y1 = std::max(a.y, c.y);
  int col = (attach - 1) % 3, row = (attach - 1) / 3;
  e.v = {{{col == 0 ? x0 : col == 1 ? (x0 + x1) / 2 : x1, row == 0 ? y1 : row == 1 ? (y0 + y1) / 2 : y0}}};
  e.v[0].p = to(e.v[0].p);
  std::string t = k.s;
  for (std::size_t p; (p = t.find("\\P")) != std::string::npos;) t.replace(p, 2, "\n");
  typeWords(e, t);
  e.height = h;
  e.rotation = rot + base;
  e.attach = attach;
  e.boxWidth = x1 - x0;
  e.style = s.tables().textStyle;
  s.add(e);
}

Task<> cmdTextedit(Session& s) {
  std::vector<std::pair<Id, Entity>> was;
  for (;;) {
    Reply r;
    if (s.selection.size() == 1) {
      r.kind = Reply::Pick;
      r.id = *s.selection.begin();
      s.selection.clear();
    } else r = co_await s.askEntity("Select an annotation object", {"Undo"});
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) {
      if (was.empty()) { s.print("Nothing to undo."); continue; }
      s.db.set(was.back().first, was.back().second);
      was.pop_back();
      continue;
    }
    if (!r.id) continue;
    Id id = r.id;
    Entity e = *s.db.get(id);
    const Entity old = e;
    if (e.type == EType::Insert) {
      if (e.attribs.empty()) { s.print("Object has no editable text."); continue; }
      for (auto& a : e.attribs) {
        Reply k = co_await s.askText(a.tag, a.field.empty() ? a.value : a.field);
        if (k.kind == Reply::Text) a.value = k.s;
      }
      was.push_back({id, old});
      s.db.set(id, e);
      continue;
    }
    if (e.type != EType::Text && e.type != EType::MText && e.type != EType::Dimension && e.type != EType::Leader && e.type != EType::AttDef) { s.print("Object has no editable text."); continue; }
    std::string now = e.type == EType::Dimension && e.text.empty() ? "<>" : e.type == EType::AttDef && !e.attribs.empty() ? e.attribs[0].tag : !e.field.empty() ? e.field : e.text;
    for (std::size_t p; (p = now.find('\n')) != std::string::npos;) now.replace(p, 1, "\\P");
    Reply k = co_await s.askText("Enter new text", now);
    if (k.kind == Reply::Text) {
      std::string t = k.s;
      if (e.type != EType::Text) for (std::size_t p; (p = t.find("\\P")) != std::string::npos;) t.replace(p, 2, "\n");
      if (e.type == EType::AttDef) { if (e.attribs.empty()) e.attribs.resize(1); e.attribs[0].tag = t; }
      else if (e.type == EType::Dimension) changeWords(e, t == "<>" ? "" : t);
      else typeWords(e, t);
      was.push_back({id, old});
      s.db.set(id, e);
    }
  }
}

// ---- dimensions ------------------------------------------------------------------------------------------
// They ask, and offer, what the same commands do on the 3D side; GstarCAD's names and short forms start them,
// and its own answers (H, V, R, T, Enter to pick an object) are taken too.

// Letters of the standard style are millimetres on paper, too small to see on a room. Where neither the style
// nor the dimension says a scale, one is taken from the size of what is drawn: 1:10, 1:20, 1:50 ...
double scaleToRead(Session& s, const Entity& e) {
  static struct { const Db* db = nullptr; const void* at = nullptr; std::size_t n = 0; std::uint64_t stamp = 0; Box2 box; } last;
  const auto& order = s.db.order();
  const std::uint64_t stamp = order.empty() ? 0 : order.back() * 1000003u + order.front();
  if (last.db != &s.db || last.n != order.size() || last.stamp != stamp || last.at != s.db.get(order.empty() ? 0 : order.back())) {
    Box2 b;
    for (Id i : order) {
      const Entity& q = *s.db.get(i);
      if (q.type == EType::Dimension || q.type == EType::Leader || q.type == EType::Text || q.type == EType::MText || q.type == EType::XLine || q.type == EType::Ray) continue;
      b.add(s.db.box(i));
    }
    last = {&s.db, s.db.get(order.empty() ? 0 : order.back()), order.size(), stamp, b};
  }
  Box2 b = last.box;
  for (auto& v : e.v) b.add(v.p);
  if (!b.valid()) return 1;
  const double across = (b.hi - b.lo).len() * drawingMm(s.tables());
  if (across < 2000) return 1;
  const double want = across / 40 / dimNumber(e, s.tables(), "TextHeight");
  double best = 1;
  for (double step : {10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0}) if (want >= step * 0.75) best = step;
  // One size of letters in a drawing: the last one's, unless the drawing has far outgrown it.
  for (auto i = order.rbegin(); i != order.rend(); ++i) {
    const Entity& q = *s.db.get(*i);
    if ((q.type != EType::Dimension && q.type != EType::Leader) || !q.own.count("ModelScale") || !sameName(q.style, e.style)) continue;
    const double k = std::atof(q.own.at("ModelScale").c_str());
    return k > 0 && best <= k * 5 && k <= best * 5 ? k : best;
  }
  return best;
}
// The scale of the view on a sheet that both points lie in: a dimension there says the size of the model behind it.
double viewScale(Session& s, const Entity& e) {
  for (Id i : s.db.order()) {
    const Entity& w = *s.db.get(i);
    if (w.type != EType::Viewport || !(w.patternScale > 0) || w.space != e.space) continue;
    const Box2 b{{w.p().x - w.sx / 2, w.p().y - w.sy / 2}, {w.p().x + w.sx / 2, w.p().y + w.sy / 2}};
    if (e.v.size() > 1 && b.contains(e.p(0)) && b.contains(e.p(1))) return 1 / w.patternScale;
  }
  return 1;
}
std::string sheetOf(Session& s) { auto* m = dynamic_cast<MemDb*>(&s.db); return m ? m->space : std::string(); }

// What every new dimension gets: its style, and a scale at which it can be read.
void dress(Session& s, Entity& e) {
  e.space = sheetOf(s);
  const Tables& t = s.tables();
  const double style = dimNumber(e, t, "ModelScale");
  if (!e.space.empty()) {
    if (const double k = viewScale(s, e); k != 1 && e.type == EType::Dimension && e.dim != "Angular") e.own["MeasureScale"] = formatLength(k, 2, 8);
    if (style != 1) setOwn(e, t, "ModelScale", "1");
  } else if (std::fabs(style - 1) < 1e-6 && !e.own.count("ModelScale")) {
    if (const double k = scaleToRead(s, e); k > 1) setOwn(e, t, "ModelScale", formatLength(k, 2, 0));
  }
}

struct Look {                                             // what the options of a run say
  std::string style, text;
  Settings own;
};
Entity dimOf(Session& s, const char* kind, std::vector<P2> pts, const Look& look = {}, double rotation = 0) {
  Entity e;
  e.type = EType::Dimension;
  e.dim = kind;
  for (auto p : pts) e.v.push_back({p});
  e.style = look.style.empty() ? s.tables().dimStyle : look.style;
  e.text = look.text == "<>" ? "" : look.text;
  e.rotation = rotation;
  for (auto& [k, v] : look.own) setOwn(e, s.tables(), k, v);
  dress(s, e);
  return e;
}
void tell(Session& s, const Entity& e) {
  std::string t = dimensionText(e, s.tables());
  if (t.rfind("\xE2\x8C\x92", 0) == 0) t.erase(0, 3);     // the arc sign is not in the letters of the command line
  s.print("Dimension text = " + t);
}
std::string shown(const char* option, const std::string& now) { return std::string(option) + "=" + now; }
std::string onOff(const char* option, bool on) { return shown(option, on ? "Yes" : "No"); }
std::string styleKey(Session& s, const Look& k) { return shown("Style", k.style.empty() ? s.tables().dimStyle : k.style); }

// The Style and Text options, the same at every question. True when the answer was one of them.
Task<bool> lookOption(Session& s, Reply r, Look& k) {
  if (r.key("Style")) {
    Strs names;
    for (auto& d : s.tables().dimStyles) if (d.name.find('|') == std::string::npos) names.push_back(d.name);
    std::string now = k.style;
    if (now.empty()) now = s.tables().dimStyle;
    Reply n = co_await s.askText("Annotation style", now, names);
    std::string want = n.kind == Reply::Enter ? "" : n.s, found;
    for (auto& d : s.tables().dimStyles) if (sameName(d.name, want)) found = d.name;
    if (!found.empty()) k.style = found;
    else if (!want.empty()) s.print("There is no annotation style called \"" + want + "\".");
    co_return true;
  }
  if (r.key("Text") || r.key("Mtext")) {
    std::string now = k.text;
    if (now.empty()) now = "<>";
    Reply n = co_await s.askText("Dimension text, <> stands for the measured figure", now);
    if (n.kind == Reply::Text) k.text = n.s;
    co_return true;
  }
  co_return false;
}

// A question for a point whose options stay as they are clicked. `quiet` ones are taken when typed.
Task<Reply> askDim(Session& s, std::string prompt, Strs keys, Strs quiet = {}, std::optional<P2> base = {}, Preview pv = {}) {
  Ask q;
  q.prompt = std::move(prompt);
  q.keys = std::move(keys);
  q.quiet = std::move(quiet);
  q.base = base;
  q.band = base.has_value();
  q.preview = std::move(pv);
  co_return co_await s.ask(std::move(q));
}

// The part of an object that was picked: one side of a polyline, or the object.
std::optional<Entity> sidePicked(Session& s, const Reply& r) {
  if (!r.id) return std::nullopt;
  Entity e = *s.db.get(r.id);
  if (!e.isCurve() || e.type == EType::XLine || e.type == EType::Ray) return std::nullopt;
  if (e.type == EType::Polyline) {
    double d = 1e300;
    Entity best = e;
    for (auto& q : explode(e)) if (distanceTo(q, r.p) < d) d = distanceTo(q, r.p), best = q;
    e = best;
  }
  return e;
}

// Level, upright or along the points, as the 3D side decides it.
double across(Session& s, P2 a, P2 b, P2 loc, const std::string& way) {
  const double base = s.tables().ucs.angle;
  if (way == "Horizontal") return base;
  if (way == "Vertical") return base + kPi / 2;
  Plane pl;
  pl.xAxis = {std::cos(base), std::sin(base), 0}, pl.yAxis = {-std::sin(base), std::cos(base), 0};
  auto v = [](P2 p) { return Vec3{p.x, p.y, 0}; };
  const Vec3 d = drafting::linearAxis(pl, v(a), v(b), v(loc));
  return base + (std::fabs(d.dot(pl.xAxis)) > 0.5 ? 0 : kPi / 2);
}

// Dim, DimAligned and DimRotated: one dimension or a chain of them.
Task<> straight(Session& s, std::string kind) {
  Look look;
  std::string way = "Automatic";
  std::optional<double> turn;
  bool chain = s.remembered("dim.continue", 0) != 0, stack = s.remembered("dim.baseline", 0) != 0;
  auto keys = [&](bool object, bool line) {
    Strs k;
    if (object) k.push_back("Object");
    k.push_back(styleKey(s, look));
    k.push_back(onOff("Continue", chain));
    k.push_back(onOff("Baseline", stack));
    if (line && kind == "Linear") k.push_back(shown("Direction", way));
    if (line) k.push_back("Text");
    return k;
  };
  const Strs quiet{"Horizontal", "Vertical", "Rotated", "Mtext"};
  auto option = [&](const Reply& r) {
    if (r.key("Continue")) chain = !chain, stack = stack && !chain;
    else if (r.key("Baseline")) stack = !stack, chain = chain && !stack;
    else if (r.key("Direction")) way = way == "Automatic" ? "Horizontal" : way == "Horizontal" ? "Vertical" : "Automatic";
    else if (r.key("Horizontal") || r.key("Vertical")) way = r.s, turn.reset();
    else return false;
    s.num["dim.continue"] = chain, s.num["dim.baseline"] = stack;
    return true;
  };
  if (kind == "Rotated") {
    Reply r = co_await s.askAngle("Rotation angle, or first point of the direction");
    if (r.kind == Reply::Enter) turn = s.tables().ucs.angle;
    else if (r.kind == Reply::Number) turn = s.direction(r, 0);
    else co_return;
    kind = "Linear";
  }
  P2 a, b;
  std::optional<Entity> round;
  for (;;) {
    Reply r = co_await askDim(s, "First dimension point", keys(true, false), quiet);
    if (co_await lookOption(s, r, look)) continue;
    if (option(r)) continue;
    if (r.kind == Reply::Point) {
      a = r.p;
      for (;;) {
        r = co_await askDim(s, "Second dimension point", keys(false, false), quiet, a);
        if (co_await lookOption(s, r, look)) continue;
        if (option(r)) continue;
        break;
      }
      if (r.kind != Reply::Point) co_return;
      b = r.p;
      break;
    }
    if (!r.key("Object") && r.kind != Reply::Enter) co_return;
    r = co_await s.askEntity("Select the line, curve or edge to dimension");
    if (!r.id) co_return;
    auto e = sidePicked(s, r);
    if (!e) throw Fail("Object selected is not a line, arc, or circle.");
    if (e->type == EType::Circle) round = e;
    else {
      const Range g = range(*e);
      a = pointAt(*e, g.lo), b = pointAt(*e, g.hi);
    }
    break;
  }
  if (!round && dist(a, b) < 1e-12) throw Fail("The two points are the same.");
  auto one = [&s, &look, &way, &turn, &round, &kind](P2 p, P2 q, P2 loc) {
    if (round) {
      P2 u = (loc - round->p()).unit();
      if (u.len() < 0.5) u = {1, 0};
      return dimOf(s, "Diameter", {round->p(), round->p() + u * round->radius, loc}, look);
    }
    if (kind == "Aligned") return dimOf(s, "Aligned", {p, q, loc}, look);
    return dimOf(s, "Linear", {p, q, loc}, look, turn ? *turn : across(s, p, q, loc, way));
  };
  P2 loc;
  for (;;) {
    Preview pv = [&one, a, b](P2 c, Ents& out) { out.push_back(one(a, b, c)); };
    Reply r = co_await askDim(s, "Dimension line location", keys(false, true), quiet, std::nullopt, pv);
    if (co_await lookOption(s, r, look)) continue;
    if (r.key("Rotated")) { Reply k = co_await s.askAngle("Rotation angle, or first point of the direction", {}, {}, "0"); turn = s.direction(k, 0); continue; }
    if (option(r)) continue;
    if (r.kind != Reply::Point) co_return;
    loc = r.p;
    break;
  }
  const Entity first = one(a, b, loc);
  s.add(first);
  tell(s, first);
  if (round || (!chain && !stack)) co_return;
  // On along the same line, or stacked above it from the first point.
  const P2 u = kind == "Aligned" ? (b - a).unit() : polar({}, first.rotation, 1);
  P2 up = u.perp();
  if ((loc - a).dot(up) < 0) up = -up;
  std::vector<std::pair<Id, P2>> made;
  P2 from = b;
  look.text.clear();
  auto next = [&](P2 q) {
    const Tables& t = s.tables();
    const double step = dimNumber(first, t, "BaselineSpacing") * dimNumber(first, t, "ModelScale") / (first.space.empty() ? drawingMm(t) : 1);
    Entity e = dimOf(s, "Linear", {stack ? a : from, q, stack ? loc + up * (step * double(made.size() + 1)) : loc}, look, u.angle());
    if (auto k = first.own.find("ModelScale"); k != first.own.end()) e.own["ModelScale"] = k->second;
    else e.own.erase("ModelScale");
    return e;
  };
  for (;;) {
    Strs k;
    if (!made.empty()) k.push_back("Undo");
    Preview pv = [&next](P2 c, Ents& out) { out.push_back(next(c)); };
    Reply r = co_await askDim(s, "Next dimension point", k, Strs(), std::nullopt, pv);
    if (r.key("Undo")) {
      s.db.erase(made.back().first);
      std::erase(s.created, made.back().first);
      from = made.back().second;
      made.pop_back();
      continue;
    }
    if (r.kind != Reply::Point) co_return;
    const Entity e = next(r.p);
    if (measured(e) < 1e-12) continue;
    made.push_back({s.add(e), from});
    tell(s, e);
    from = r.p;
  }
}
Task<> cmdDim(Session& s) { co_await straight(s, "Linear"); }
Task<> cmdDimaligned(Session& s) { co_await straight(s, "Aligned"); }
Task<> cmdDimrotated(Session& s) { co_await straight(s, "Rotated"); }

Entity linear(Session& s, P2 a, P2 b, P2 loc, std::optional<double> forced) { return dimOf(s, "Linear", {a, b, loc}, {}, forced ? *forced : across(s, a, b, loc, "Automatic")); }

Task<> placeDim(Session& s, std::function<Entity(P2, const Look&)> make, std::string prompt) {
  Look look;
  for (;;) {
    const Strs keys{styleKey(s, look), "Text"}, quiet{"Mtext"};
    Preview pv = [&make, &look](P2 c, Ents& out) { out.push_back(make(c, look)); };
    Reply r = co_await askDim(s, prompt, keys, quiet, std::nullopt, pv);
    if (co_await lookOption(s, r, look)) continue;
    if (r.kind != Reply::Point) co_return;
    Entity e = make(r.p, look);
    s.add(e);
    tell(s, e);
    co_return;
  }
}

std::optional<Entity> roundPart(const Entity& e, P2 at) {
  if (e.type == EType::Circle || e.type == EType::Arc) return e;
  if (e.type == EType::Polyline) for (auto& q : explode(e)) if (q.type == EType::Arc && distanceTo(q, at) < 1e-6 * (1 + q.radius) + 1e-3 * q.radius) return q;
  return std::nullopt;
}
// The circle that fits a curve best where it was picked.
std::optional<Entity> bendAt(const Entity& e, P2 at) {
  if (auto k = roundPart(e, at)) return k;
  if (!e.isCurve() || (e.type != EType::Spline && e.type != EType::Ellipse)) return std::nullopt;
  const Range g = range(e);
  const double h = (g.hi - g.lo) * 1e-4, t = std::clamp(closest(e, at), g.lo + h, g.hi - h);
  auto k = circle3(pointAt(e, t - h), pointAt(e, t), pointAt(e, t + h));
  if (!k || k->radius > 1e7 * (1 + length(e))) return std::nullopt;
  return k;
}
Task<> roundDim(Session& s, bool radius) {
  Look look;
  std::optional<Entity> c;
  bool there = s.remembered("dim.oncurve", 0) != 0;
  P2 on;
  while (!c) {
    const Strs keys{styleKey(s, look), onOff("PointOnCurve", there)};
    Reply r = co_await s.askEntity("Select curve for the dimension", keys);
    if (co_await lookOption(s, r, look)) continue;
    if (r.key("PointOnCurve")) { there = !there, s.num["dim.oncurve"] = there; continue; }
    if (r.kind == Reply::Enter) co_return;
    if (!r.id) continue;
    const Entity e = *s.db.get(r.id);
    c = bendAt(e, r.p);
    if (!c) { s.print("The curve is straight there; pick a bend, a circle or an arc."); continue; }
    on = r.p;
    if (there) {
      Reply p = co_await s.askPoint("Point on the curve");
      if (p.kind != Reply::Point) co_return;
      if (auto k = bendAt(e, p.p)) c = k, on = p.p;
    }
  }
  const P2 o = c->p();
  const double R = c->radius;
  const std::string kind = radius ? "Radius" : "Diameter";
  // On a bend that changes all along, the figure belongs to the place that was picked.
  const bool fixed = there || (c->type != EType::Circle && c->type != EType::Arc);
  for (;;) {
    auto make = [&s, &look, o, R, kind, fixed, on](P2 q) {
      P2 u = ((fixed ? on : q) - o).unit();
      if (u.len() < 0.5) u = {1, 0};
      return dimOf(s, kind.c_str(), {o, o + u * R, q}, look);
    };
    const Strs keys{styleKey(s, look), "Text"}, quiet{"Mtext"};
    Preview pv = [make](P2 q, Ents& out) { out.push_back(make(q)); };
    Reply r = co_await askDim(s, "Location for the dimension text", keys, quiet, std::nullopt, pv);
    if (co_await lookOption(s, r, look)) continue;
    if (r.kind != Reply::Point) co_return;
    const Entity e = make(r.p);
    s.add(e);
    tell(s, e);
    co_return;
  }
}
Task<> cmdDimradius(Session& s) { co_await roundDim(s, true); }
Task<> cmdDimdiameter(Session& s) { co_await roundDim(s, false); }

Task<> cmdDimangular(Session& s) {
  Look look;
  P2 v, a, b;
  bool lines = false;
  Reply r;
  for (;;) {
    const Strs keys{styleKey(s, look), "Points"};
    r = co_await s.askEntity("Select an arc or the first line", keys);
    if (co_await lookOption(s, r, look)) continue;
    break;
  }
  if (r.kind == Reply::Enter || r.key("Points")) {
    Reply k = co_await s.askPoint("Vertex of the angle");
    if (k.kind != Reply::Point) co_return;
    v = k.p;
    k = co_await s.askPoint("Point in the first direction", {}, v);
    if (k.kind != Reply::Point) co_return;
    a = k.p;
    k = co_await s.askPoint("Point in the second direction", {}, v);
    if (k.kind != Reply::Point) co_return;
    b = k.p;
  } else {
    auto e = sidePicked(s, r);
    if (!e) co_return;
    if (e->type == EType::Arc) v = e->p(), a = pointAt(*e, e->a0), b = pointAt(*e, e->a1);
    else if (e->type == EType::Circle) {
      v = e->p();
      a = v + (r.p - v).unit() * e->radius;
      Reply k = co_await s.askPoint("Point in the second direction", {}, v);
      if (k.kind != Reply::Point) co_return;
      b = k.p;
    } else if (e->type == EType::Line) {
      Reply k = co_await s.askEntity("Select the second line");
      auto f = sidePicked(s, k);
      if (!f) co_return;
      if (f->type != EType::Line) throw Fail("Object selected is not a line.");
      auto x = intersect(*e, *f, true, true);
      if (x.empty()) throw Fail("The two lines are parallel.");
      v = x[0].p;
      auto far = [&](const Entity& q) { return dist(q.p(0), v) > dist(q.p(1), v) ? q.p(0) : q.p(1); };
      a = far(*e), b = far(*f), lines = true;
    } else throw Fail("Object selected is not a line, arc or circle.");
  }
  std::string style = look.style;
  std::function<Entity(P2, const Look&)> make = [&s, v, a, b, lines, style](P2 q, const Look& k) {
    Look w = k;
    if (w.style.empty()) w.style = style;
    Entity e = dimOf(s, "Angular", {v, a, b, q}, w);
    if (lines) faceLegs(e);
    return e;
  };
  co_await placeDim(s, make, "Dimension location");
}

Task<> cmdDimarc(Session& s) {
  Reply r = co_await s.askEntity("Select arc or polyline arc segment");
  if (!r.id) co_return;
  auto c = roundPart(*s.db.get(r.id), r.p);
  if (!c || c->type != EType::Arc) throw Fail("Object selected is not an arc.");
  P2 o = c->p(), a = pointAt(*c, c->a0), b = pointAt(*c, c->a1);
  co_await placeDim(s, [&s, o, a, b](P2 q, const Look& k) { return dimOf(s, "ArcLength", {o, a, b, q}, k); }, "Dimension line location");
}
Task<> cmdDimordinate(Session& s) {
  // Counted from a base point, the origin of the UCS until another is given, along its X and Y.
  const UcsDef ucs = s.tables().ucs;
  Look look;
  P2 base = ucs.origin, a;
  std::string way = "Automatic";
  auto keys = [&](bool first) {
    Strs k{styleKey(s, look)};
    if (first) k.push_back("Basepoint");
    k.push_back(shown("Direction", way));
    Entity e;
    e.type = EType::Dimension, e.style = look.style.empty() ? s.tables().dimStyle : look.style, e.own = look.own;
    for (const char* w : {"Kink1", "Kink2"}) k.push_back(shown(w, dimValue(e, s.tables(), w)));
    if (!first) k.push_back("Text");
    return k;
  };
  const Strs quiet{"XDatum", "YDatum", "Mtext"};
  Reply r;
  auto simple = [&](const Reply& q) {
    if (q.key("Direction")) way = way == "Automatic" ? "XDatum" : way == "XDatum" ? "YDatum" : "Automatic";
    else if (q.key("XDatum") || q.key("YDatum")) way = q.s;
    else return false;
    return true;
  };
  for (;;) {
    r = co_await askDim(s, "Dimension location", keys(true), quiet);
    if (co_await lookOption(s, r, look)) continue;
    if (simple(r)) continue;
    if (r.key("Kink1") || r.key("Kink2")) {
      const std::string k = r.s.substr(0, 5);
      std::string ask = "Length of the slope";
      if (k == "Kink1") ask = "Bend from the text";
      Reply n = co_await s.askNumber(ask);
      if (n.kind == Reply::Number && n.n >= 0) look.own[k] = formatLength(n.n, 2, 6);
      continue;
    }
    if (r.key("Basepoint")) { Reply b = co_await s.askPoint("Base point"); if (b.kind == Reply::Point) base = b.p; continue; }
    if (r.kind != Reply::Point) co_return;
    a = r.p;
    break;
  }
  auto make = [&s, &look, &way, ucs, base, a](P2 end) {
    P2 e = ucs.local(end), b = ucs.local(a);
    // A forced direction keeps the reading whichever way the leader goes.
    const bool level = std::fabs(e.x - b.x) >= std::fabs(e.y - b.y);
    if (way == "XDatum" && level) e = {b.x + (e.x - b.x) * 1e-6, e.y == b.y ? b.y + 1 : e.y};
    if (way == "YDatum" && !level) e = {e.x == b.x ? b.x + 1 : e.x, b.y + (e.y - b.y) * 1e-6};
    return dimOf(s, "Ordinate", {a, ucs.world(e), base}, look, ucs.angle);
  };
  for (;;) {
    Preview pv = [make, a](P2 c, Ents& out) { if (dist(a, c) > 0) out.push_back(make(c)); };
    r = co_await askDim(s, "Leader end point", keys(false), quiet, a, pv);
    if (co_await lookOption(s, r, look)) continue;
    if (simple(r)) continue;
    if (r.key("Kink1") || r.key("Kink2")) {
      const std::string k = r.s.substr(0, 5);
      std::string ask = "Length of the slope";
      if (k == "Kink1") ask = "Bend from the text";
      Reply n = co_await s.askNumber(ask);
      if (n.kind == Reply::Number && n.n >= 0) look.own[k] = formatLength(n.n, 2, 6);
      continue;
    }
    break;
  }
  if (r.kind != Reply::Point || dist(r.p, a) < 1e-12) co_return;
  const Entity d = make(r.p);
  s.add(d);
  tell(s, d);
}

const Entity* lastLinear(Session& s) {
  const Entity* l = nullptr;
  Id best = 0;
  for (Id i : s.db.order()) { auto* e = s.db.get(i); if (e->type == EType::Dimension && (e->dim == "Linear" || e->dim == "Aligned") && i > best) best = i, l = e; }
  return l;
}
Task<> chainDim(Session& s, bool baseline) {
  std::optional<Entity> base;
  if (auto* l = lastLinear(s)) base = *l;
  std::vector<Id> made;
  std::vector<Entity> prev;
  bool side = false;  // false: carry on from the second origin
  if (!base) {
    Reply r = co_await s.askEntity(baseline ? "Select base dimension" : "Select continued dimension");
    if (!r.id || s.db.get(r.id)->type != EType::Dimension) throw Fail("Linear dimension required.");
    base = *s.db.get(r.id);
  }
  auto next = [&s, baseline](const Entity& b, P2 q, bool first) {
    Entity e = b;
    P2 from = baseline ? b.p(first ? 1 : 0) : b.p(first ? 0 : 1);
    P2 u = b.dim == "Aligned" ? (b.p(1) - b.p(0)).unit() : polar({}, b.rotation, 1), n = u.perp();
    P2 loc = b.p(2);
    if (baseline) {
      double side2 = (loc - from).dot(n) >= 0 ? 1 : -1;
      const Tables& t = s.tables();
      loc = loc + n * (side2 * dimNumber(b, t, "BaselineSpacing") * dimNumber(b, t, "ModelScale") / (b.space.empty() ? drawingMm(t) : 1));
    }
    e.dim = "Linear";
    e.rotation = u.angle();
    e.v = {{from}, {q}, {loc}};
    e.text.clear();
    e.fit.clear();
    e.block.clear();
    e.handle.clear();
    return e;
  };
  for (;;) {
    Entity b = *base;
    bool sd = side;
    Reply r = co_await s.askPoint("Next dimension point", {"Select", "Undo"}, {}, [next, b, sd](P2 c, Ents& out) { out.push_back(next(b, c, sd)); }, made.empty() ? "Select" : "exit");
    if (r.kind == Reply::Enter && !made.empty()) co_return;
    if (r.key("Select") || r.kind == Reply::Enter) {
      Reply k = co_await s.askEntity(baseline ? "Select base dimension" : "Select continued dimension");
      if (!k.id) co_return;
      const Entity* e = s.db.get(k.id);
      if (e->type != EType::Dimension || (e->dim != "Linear" && e->dim != "Aligned")) { s.print("Linear dimension required."); continue; }
      base = *e;
      side = dist(k.p, e->p(0)) < dist(k.p, e->p(1));
      continue;
    }
    if (r.key("Undo")) {
      if (made.empty()) { s.print("Command has been completely undone."); continue; }
      s.db.erase(made.back());
      std::erase(s.created, made.back());
      made.pop_back();
      base = prev.back();
      prev.pop_back();
      continue;
    }
    if (r.kind != Reply::Point) continue;
    Entity e = next(*base, r.p, side);
    e.props = base->props;
    made.push_back(s.add(e, false));
    prev.push_back(*base);
    tell(s, e);
    base = e;
    side = false;
  }
}
Task<> cmdDimcontinue(Session& s) { co_await chainDim(s, false); }
Task<> cmdDimbaseline(Session& s) { co_await chainDim(s, true); }

// SMARTDIM chooses the kind from what is picked.
Task<> cmdSmartdim(Session& s) {
  for (;;) {
    Ask q;
    q.prompt = "Select objects or first dimension point";
    q.keys = {"Angular", "Baseline", "Continue", "Ordinate", "Undo"};
    q.want = WantPick;
    q.preview = [&s](P2 c, Ents& out) {
      Id i = s.pickAt(c, s.pickRadius);
      if (!i) return;
      const Entity& e = *s.db.get(i);
      if (auto k = roundPart(e, c)) out.push_back(dimOf(s, k->type == EType::Arc ? "Radius" : "Diameter", {k->p(), k->p() + P2{k->radius, 0}, k->p() + polar({}, kPi / 4, k->radius * 1.3)}));
    };
    Reply r = co_await s.ask(std::move(q));
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Angular")) { co_await cmdDimangular(s); continue; }
    if (r.key("Baseline")) { co_await chainDim(s, true); continue; }
    if (r.key("Continue")) { co_await chainDim(s, false); continue; }
    if (r.key("Ordinate")) { co_await cmdDimordinate(s); continue; }
    if (r.key("Undo")) { if (!s.created.empty()) s.db.erase(s.created.back()), s.created.pop_back(); continue; }
    if (r.kind != Reply::Pick) continue;
    const Entity* e = r.id ? s.db.get(r.id) : nullptr;
    if (e) if (auto k = roundPart(*e, r.p)) {
      P2 o = k->p();
      double R = k->radius;
      const std::string kind = k->type == EType::Arc ? "Radius" : "Diameter";
      co_await placeDim(s, [&s, o, R, kind](P2 c, const Look& w) { P2 u = (c - o).unit(); if (u.len() < 0.5) u = {1, 0}; return dimOf(s, kind.c_str(), {o, o + u * R, c}, w); }, "Location for the dimension text");
      continue;
    }
    P2 a = r.p, b;
    Entity l;
    bool have = false;
    if (e && e->type == EType::Line) l = *e, have = true;
    if (e && e->type == EType::Polyline) { double d = 1e300; for (auto& k : explode(*e)) if (distanceTo(k, r.p) < d) d = distanceTo(k, r.p), l = k, have = k.type == EType::Line; }
    // Near an end, a click is that end; along the line, the line itself.
    if (have && std::min(dist(r.p, l.p(0)), dist(r.p, l.p(1))) > s.pickRadius) a = l.p(0), b = l.p(1);
    else {
      if (e) {
        std::vector<SnapPoint> ends;
        staticSnaps(*e, SnapEnd | SnapNode, ends);
        double near = s.pickRadius * 2;
        for (auto& k : ends) if (dist(k.p, r.p) < near) near = dist(k.p, r.p), a = k.p;
      }
      s.lastPoint = a;
      Reply k = co_await s.askPoint("Second dimension point", {}, a);
      if (k.kind != Reply::Point) continue;
      b = k.p;
    }
    if (dist(a, b) < 1e-12) continue;
    co_await placeDim(s, [&s, a, b](P2 c, const Look& w) {
      // Across or up when the cursor is square to that side, aligned otherwise.
      P2 d = b - a;
      if (std::fabs(d.x) < 1e-9 || std::fabs(d.y) < 1e-9) return dimOf(s, "Linear", {a, b, c}, w, across(s, a, b, c, "Automatic"));
      double lx = std::min(a.x, b.x), hx = std::max(a.x, b.x), ly = std::min(a.y, b.y), hy = std::max(a.y, b.y);
      bool inX = c.x >= lx && c.x <= hx, inY = c.y >= ly && c.y <= hy;
      return inX != inY ? dimOf(s, "Linear", {a, b, c}, w, across(s, a, b, c, "Automatic")) : dimOf(s, "Aligned", {a, b, c}, w);
    }, "Dimension line location");
  }
}

Task<> cmdQdim(Session& s) {
  auto ids = co_await s.select("Select geometry to dimension");
  if (ids.empty()) co_return;
  std::vector<P2> pts;
  for (Id i : ids) {
    const Entity& e = *s.db.get(i);
    std::vector<SnapPoint> sp;
    staticSnaps(e, e.type == EType::Circle ? unsigned(SnapCenter) : unsigned(SnapEnd), sp);
    for (auto& p : sp) pts.push_back(p.p);
  }
  if (pts.size() < 2) throw Fail("Nothing to dimension.");
  auto build = [&s, pts](P2 c) {
    Box2 b;
    for (auto p : pts) b.add(p);
    double ox = std::max({b.lo.x - c.x, c.x - b.hi.x, 0.0}), oy = std::max({b.lo.y - c.y, c.y - b.hi.y, 0.0});
    bool vert = ox > oy;
    // One origin per position: the one nearest the dimension line.
    std::vector<P2> q = pts;
    std::sort(q.begin(), q.end(), [&](P2 x, P2 y) { return vert ? x.y < y.y : x.x < y.x; });
    std::vector<P2> u;
    for (auto p : q) {
      double k = vert ? p.y : p.x;
      if (!u.empty() && std::fabs(k - (vert ? u.back().y : u.back().x)) < 1e-9) {
        if (std::fabs(vert ? p.x - c.x : p.y - c.y) < std::fabs(vert ? u.back().x - c.x : u.back().y - c.y)) u.back() = p;
      } else u.push_back(p);
    }
    Ents out;
    for (std::size_t i = 1; i < u.size(); ++i) out.push_back(dimOf(s, "Linear", {u[i - 1], u[i], c}, {}, vert ? kPi / 2 : 0));
    return out;
  };
  Reply r = co_await s.askPoint("Specify dimension line position", {}, {}, [build](P2 c, Ents& out) { for (auto& e : build(c)) out.push_back(e); });
  if (r.kind == Reply::Point) for (auto& e : build(r.p)) s.add(e);
}

Task<> cmdDimcenter(Session& s) {
  Reply r = co_await s.askEntity("Select arc or circle");
  if (!r.id) co_return;
  auto c = roundPart(*s.db.get(r.id), r.p);
  if (!c) throw Fail("Object selected is not a circle or arc.");
  P2 o = c->p();
  double m = c->radius * 0.1, far = c->radius * 1.15;
  for (P2 u : {P2{1, 0}, P2{0, 1}}) {
    s.add(makeLine(o - u * m, o + u * m));
    for (double k : {-1.0, 1.0}) s.add(makeLine(o + u * (k * 2 * m), o + u * (k * far)));
  }
}
Task<> cmdCenterline(Session& s) {
  Reply a = co_await s.askEntity("Select first line");
  if (!a.id) co_return;
  Reply b = co_await s.askEntity("Select second line");
  if (!b.id) co_return;
  Entity x = *s.db.get(a.id), y = *s.db.get(b.id);
  if (x.type != EType::Line || y.type != EType::Line) throw Fail("Requires two lines.");
  P2 p0 = x.p(0), p1 = x.p(1), q0 = y.p(0), q1 = y.p(1);
  if ((p1 - p0).dot(q1 - q0) < 0) std::swap(q0, q1);
  Entity c = makeLine((p0 + q0) * 0.5, (p1 + q1) * 0.5);
  P2 u = (c.p(1) - c.p(0)).unit();
  double ext = length(c) * 0.05;
  c.v[0].p = c.v[0].p - u * ext;
  c.v[1].p = c.v[1].p + u * ext;
  Tables t = s.tables();
  if (!t.linetype("CENTER")) {
    for (auto& l : standardLinetypes(!sameName(t.insunits, "Inches"))) if (l.name == "CENTER") t.linetypes.push_back(l);
    s.db.setTables(t);
  }
  Id id = s.add(c);
  Entity e = *s.db.get(id);
  e.props.linetype = "CENTER";
  s.db.set(id, e);
}

Task<> leader(Session& s, bool multi) {
  Reply r = co_await s.askPoint("Arrow tip");
  if (r.kind != Reply::Point) co_return;
  std::vector<P2> q{r.p};
  auto mk = [&s, multi](const std::vector<P2>& p, const std::string& t) {
    Entity e;
    e.type = EType::Leader;
    for (auto k : p) e.v.push_back({k});
    e.text = t;
    e.style = multi && !s.tables().leaderStyle.empty() ? s.tables().dimStyleDef(s.tables().leaderStyle).name : s.tables().dimStyle;
    e.height = 0;                                          // the style's
    dress(s, e);
    return e;
  };
  for (;;) {
    r = co_await s.askPoint(q.size() == 1 ? "Next point of the leader" : "Next point of the leader, Enter for the text", {}, q.back(), [q, mk](P2 c, Ents& out) { auto k = q; k.push_back(c); if (dist(q.back(), c) > 0) out.push_back(mk(k, "")); });
    if (r.kind != Reply::Point) break;
    if (dist(r.p, q.back()) > 1e-12) q.push_back(r.p);
  }
  if (q.size() < 2) co_return;
  Ask w;                                                    // the app shows its text box beside the end of the leader
  w.prompt = "Leader text";
  w.want = WantText;
  w.base = q.back();
  w.band = false;
  Reply t = co_await s.ask(std::move(w));
  if (t.kind != Reply::Text) t.s.clear();
  for (std::size_t p; (p = t.s.find("\\P")) != std::string::npos;) t.s.replace(p, 2, "\n");
  s.add(mk(q, t.s));
}
Task<> cmdQleader(Session& s) { co_await leader(s, false); }
Task<> cmdMleader(Session& s) { co_await leader(s, true); }

Task<> cmdDimstyleLine(Session& s) {
  s.print("Current dimension style: " + s.tables().dimStyle);
  Reply k = co_await s.askKey("Enter a dimension style option", {"Save", "Restore", "STatus", "Apply", "?"}, "Restore");
  Tables t = s.tables();
  if (k.key("?")) { for (auto& d : t.dimStyles) s.print("\"" + d.name + "\""); co_return; }
  if (k.key("STatus")) {
    auto& d = t.dimStyleDef(t.dimStyle);
    s.print("Overall scale " + formatLength(d.scale, 2, 4) + ", arrow " + formatLength(d.arrow, 2, 4) + ", text " + formatLength(d.text, 2, 4) + ", precision " + std::to_string(d.precision));
    co_return;
  }
  if (k.key("Apply")) {
    const auto found6 = co_await s.select();   // apart from the loop: GCC drops it otherwise
    for (Id i : found6) { Entity e = *s.db.get(i); if (e.type == EType::Dimension || e.type == EType::Leader) e.style = t.dimStyle, s.db.set(i, e); }
    co_return;
  }
  Reply n = co_await s.askText("Enter name for dimension style");
  if (n.kind != Reply::Text) co_return;
  bool have = std::any_of(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& d) { return sameName(d.name, n.s); });
  if (k.key("Save")) {
    DimStyleDef d = t.dimStyleDef(t.dimStyle);
    d.name = n.s;
    if (have) { for (auto& q : t.dimStyles) if (sameName(q.name, n.s)) q = d; }
    else t.dimStyles.push_back(d);
  } else if (!have) throw Fail("Cannot find dimension style \"" + n.s + "\".");
  t.dimStyle = t.dimStyleDef(n.s).name;
  s.db.setTables(t);
}
Task<> cmdDimscale(Session& s) {
  Tables t = s.tables();
  double now = t.dimStyleDef(t.dimStyle).scale;
  Reply r = co_await s.askNumber("Enter new value for DIMSCALE", {}, formatLength(now, 2, 4));
  if (r.kind != Reply::Number) co_return;
  if (r.n <= 0) throw Fail("Value must be positive and nonzero.");
  for (auto& d : t.dimStyles) if (sameName(d.name, t.dimStyle)) d.scale = r.n;
  s.db.setTables(t);
}
// Where in Entity::v the text of a dimension goes when it is moved by hand; 0: it cannot be.
std::size_t textPlace(const Entity& e) {
  return e.dim == "Angular" || e.dim == "ArcLength" ? 4 : e.dim == "Jogged" ? 0 : 3;
}
Task<> cmdDimedit(Session& s) {
  Reply k = co_await s.askKey("Enter type of dimension editing", {"Home", "New"}, "Home");
  std::string t;
  if (k.key("New")) { Reply n = co_await s.askText("Enter dimension text", "<>"); t = n.kind == Reply::Text ? n.s : ""; }
  const auto found7 = co_await s.select();   // apart from the loop: GCC drops it otherwise
  for (Id i : found7) {
    Entity e = *s.db.get(i);
    if (e.type != EType::Dimension) continue;
    if (k.key("New")) e.text = t == "<>" ? "" : t;
    else if (const std::size_t at = textPlace(e); at && e.v.size() > at) e.v.resize(at);
    s.db.set(i, e);
  }
}
Task<> cmdDimtedit(Session& s) {
  Reply r = co_await s.askEntity("Select dimension");
  if (!r.id) co_return;
  Id id = r.id;
  Entity e = *s.db.get(id);
  if (e.type != EType::Dimension) throw Fail("Object selected is not a dimension.");
  const std::size_t place = textPlace(e);
  if (!place) throw Fail("The text of this dimension stays with its line.");
  auto put = [e, place](P2 c) {
    Entity k = e;
    k.v.resize(std::max(k.v.size(), place + 1));
    k.v[place].p = c;
    return k;
  };
  Reply p = co_await s.askPoint("New place for the text", {"Home"}, {}, [put](P2 c, Ents& out) { out.push_back(put(c)); });
  if (p.key("Home")) { if (e.v.size() > place) e.v.resize(place); s.db.set(id, e); }
  else if (p.kind == Reply::Point) s.db.set(id, put(p.p));
}
Task<> cmdDimrecenter(Session& s) {
  const auto ids = co_await s.select("Select dimensions");
  int n = 0;
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    const std::size_t at = textPlace(e);
    if (e.type != EType::Dimension || !at || e.v.size() <= at) continue;
    e.v.resize(at);
    s.db.set(i, e);
    ++n;
  }
  s.print(std::to_string(n) + (n == 1 ? " dimension changed" : " dimensions changed"));
}
// Even spacing between stacked dimensions.
Task<> cmdDimspace(Session& s) {
  Reply r = co_await s.askEntity("Select base dimension");
  if (!r.id || s.db.get(r.id)->type != EType::Dimension) co_return;
  Entity b = *s.db.get(r.id);
  if (b.dim != "Linear" && b.dim != "Aligned") throw Fail("Linear dimension required.");
  auto ids = co_await s.select("Select dimensions to space");
  Reply v = co_await s.askDistance("Enter value", {"Auto"}, {}, "Auto");
  double gap = v.kind == Reply::Number ? v.n : dimNumber(b, s.tables(), "BaselineSpacing") * dimNumber(b, s.tables(), "ModelScale") / (b.space.empty() ? drawingMm(s.tables()) : 1);
  P2 u = b.dim == "Aligned" ? (b.p(1) - b.p(0)).unit() : polar({}, b.rotation, 1), n = u.perp();
  std::vector<std::pair<double, Id>> k;
  for (Id i : ids) if (i != r.id && s.db.get(i)->type == EType::Dimension) k.push_back({(s.db.get(i)->p(2) - b.p(2)).dot(n), i});
  std::sort(k.begin(), k.end(), [](auto& x, auto& y) { return std::fabs(x.first) < std::fabs(y.first); });
  int up = 0, down = 0;
  for (auto& [d, i] : k) {
    int m = d >= 0 ? ++up : -++down;
    Entity e = *s.db.get(i);
    e.v[2].p = e.v[2].p + n * (gap * m - d);
    s.db.set(i, e);
  }
}

Task<> cmdStyle(Session& s) {
  Reply n = co_await s.askText("Enter name of text style", s.tables().textStyle);
  Tables t = s.tables();
  std::string name = n.kind == Reply::Text ? n.s : t.textStyle;
  TextStyleDef d = t.textStyleDef(name) ? *t.textStyleDef(name) : TextStyleDef{};
  if (!t.textStyleDef(name)) s.print("New style."), d.name = name;
  Reply k = co_await s.askText("Specify full font name", d.font);
  if (k.kind == Reply::Text) d.font = k.s;
  k = co_await s.askDistance("Specify height of text", {}, {}, s.len(d.height));
  if (k.kind == Reply::Number && k.n >= 0) d.height = k.n;
  k = co_await s.askNumber("Specify width factor", {}, formatLength(d.widthFactor, 2, 4));
  if (k.kind == Reply::Number && k.n > 0) d.widthFactor = k.n;
  if (t.textStyleDef(name)) { for (auto& q : t.textStyles) if (sameName(q.name, name)) q = d; }
  else t.textStyles.push_back(d);
  t.textStyle = d.name;
  s.db.setTables(t);
  s.print("\"" + d.name + "\" is now the current text style.");
}

}  // namespace

void registerAnnotate(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f) { c.add({n, std::move(a), "Annotate", h, std::move(f), true, true}); };
  add("TEXT", {"DT", "DTEXT"}, "Single lines of text", cmdText);
  add("MTEXT", {"MT", "T"}, "A paragraph of text in a box", cmdMtext);
  add("TEXTEDIT", {"ED", "DDEDIT", "TEDIT"}, "Change text", cmdTextedit);
  add("-STYLE", {"-ST"}, "Text styles from the command line", cmdStyle);
  add("DIM", {"DIMENSION"}, "Horizontal or vertical dimension; Continue and Baseline make a chain", cmdDim);
  add("DIMLINEAR", {"DLI", "DIMLIN"}, "Horizontal or vertical dimension; Continue and Baseline make a chain", cmdDim);
  add("DIMALIGNED", {"DAL", "DIMALI", "DIMA"}, "Dimension along the line between two points", cmdDimaligned);
  add("DIMROTATED", {"DIMROT"}, "Dimension measured in a direction you give", cmdDimrotated);
  add("SMARTDIM", {}, "Dimension whatever is picked", cmdSmartdim);
  add("DIMRADIUS", {"DRA", "DIMRAD", "DIMR"}, "Radius of a circle, an arc or a bend in a curve", cmdDimradius);
  add("DIMDIAMETER", {"DDI", "DIMDIA", "DIMD"}, "Diameter of a circle, an arc or a bend in a curve", cmdDimdiameter);
  add("DIMANGULAR", {"DAN", "DIMANG", "DIMANGLE"}, "Angle of an arc, between two lines, or from three points", cmdDimangular);
  add("DIMARC", {"DAR"}, "Length along an arc", cmdDimarc);
  add("DIMORDINATE", {"DOR", "DIMORD"}, "Distance from a base point along x or y, at the end of a leader", cmdDimordinate);
  add("DIMCONTINUE", {"DCO", "DIMCONT"}, "Next dimension in a row", cmdDimcontinue);
  add("DIMBASELINE", {"DBA", "DIMBASE"}, "Dimensions stacked from one origin", cmdDimbaseline);
  add("QDIM", {}, "Dimension several objects at once", cmdQdim);
  add("DIMCENTER", {"DCE", "CENTERMARK"}, "Centre mark and centre lines", cmdDimcenter);
  add("CENTERLINE", {}, "Centre line between two lines", cmdCenterline);
  add("DIMSPACE", {}, "Even spacing between dimensions", cmdDimspace);
  add("DIMEDIT", {"DED", "DIMED"}, "Change or reset dimension text", cmdDimedit);
  add("DIMTEDIT", {"DIMTED", "DIMMOVETEXT"}, "Move the text of a dimension", cmdDimtedit);
  add("DIMRECENTERTEXT", {"DIMRECENTRETEXT"}, "Put dimension text back in its usual place", cmdDimrecenter);
  add("-DIMSTYLE", {}, "Dimension styles from the command line", cmdDimstyleLine);
  add("DIMSCALE", {}, "Overall size of dimensions in the current style", cmdDimscale);
  add("QLEADER", {"LE", "LEADER", "LEAD"}, "Arrow with a note", cmdQleader);
  add("MLEADER", {"MLD"}, "Arrow with a note", cmdMleader);
}

}  // namespace ak::draft
