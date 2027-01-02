// Filling areas: hatches, gradients and boundaries, with the area under the cursor shown before the click.
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/note.hpp>

#include <algorithm>
#include <chrono>

namespace ak::draft {

// ---- what the next hatch looks like -------------------------------------------------------------------------------
// Kept with the session, so the window beside the drawing and the command line change the same thing.

// Until a scale is typed, the pattern takes the one that gives the first area filled a couple of dozen lines, whatever
// the units of the drawing. Kept as the space between the lines, so another pattern looks as dense.
static double airy(const Loops& loops) {
  Entity h;
  h.type = EType::Hatch;
  h.loops = loops;
  return std::sqrt(area(h)) / 25;
}
static double fitting(const std::string& pattern, double space, bool metric) {
  auto* p = hatchPattern(pattern);
  double step = 0;
  if (p) for (auto& l : p->lines) step = std::max(step, std::fabs(l.step.y));
  if (step <= 0 || !(space > 0)) return 1;
  const double want = space / (step * (metric ? 25.4 : 1));
  const double ten = std::pow(10, std::floor(std::log10(want)));
  double best = ten;
  for (double k : {1.0, 2.0, 5.0, 10.0}) if (want >= ten * k * 0.75) best = ten * k;
  return best;
}

HatchLook hatchLook(const Session& s) {
  auto get = [&](const char* k, const char* d) { auto i = s.str.find(k); return i == s.str.end() || i->second.empty() ? std::string(d) : i->second; };
  HatchLook k;
  k.kind = get("hpkind", "pattern");
  k.pattern = get("hpname", "ANSI31");
  if (k.kind == "pattern" && sameName(k.pattern, "SOLID")) k.kind = "solid";
  k.scale = s.num.count("hpscale") ? s.remembered("hpscale", 1) : fitting(k.pattern, s.remembered("hpfit", s.remembered("hpsee", 0)), s.tables().metric);
  k.angle = s.remembered("hpang", 0);
  k.spacing = s.remembered("hpspace", 600 / drawingMm(s.tables()));
  k.crossed = s.remembered("hpdouble", 1) != 0;
  k.origin = get("hporigin", "");
  k.gradient = get("hpgrad", "");
  int ix = 7;
  std::optional<std::uint32_t> rgb;
  if (const auto b = get("hpback", ""); !b.empty() && parseColor(b, ix, rgb)) k.background = rgb ? *rgb : indexColor(ix);
  return k;
}

void rememberLook(Session& s, const HatchLook& k) {
  s.str["hpkind"] = k.kind;
  if (k.kind == "pattern") s.str["hpname"] = k.pattern, s.num["hpscale"] = k.scale;
  if (k.kind == "solid") s.str["hpname"] = "SOLID";
  if (k.kind == "lines") s.num["hpspace"] = k.spacing, s.num["hpdouble"] = k.crossed;
  if (k.kind == "gradient") s.str["hpgrad"] = k.gradient;
  s.num["hpang"] = k.angle;
  s.str["hporigin"] = k.origin;
  s.str["hpback"] = k.background ? std::to_string(*k.background >> 16 & 255) + "," + std::to_string(*k.background >> 8 & 255) + "," + std::to_string(*k.background & 255) : "";
}

namespace {
using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;
using Clock = std::chrono::steady_clock;

const char* kIslands[] = {"Ignore", "Outer", "Nested"};
AreaOptions areaOptions(const Session& s) {
  AreaOptions o;
  o.islands = Islands(std::clamp(int(s.remembered("hpisland", 1)), 0, 2));
  o.gap = std::max(0.0, s.remembered("hpgap", 0));
  return o;
}

// The area under the cursor, looked for again only when the cursor has left it. In a drawing where that takes long,
// it waits until the cursor rests.
struct Hover {
  std::optional<Loops> area;
  P2 at{1e300, 0}, seen{1e300, 0};
  AreaOptions with;
  double cost = 0;                                   // seconds the last search took
  Clock::time_point still;
  const std::optional<Loops>& look(const Session& s, P2 c) {
    const AreaOptions now = areaOptions(s);
    if (now.islands != with.islands || now.gap != with.gap) with = now, area.reset(), at = {1e300, 0};
    if (area && insideLoops(*area, c)) return area;
    if (!(c == seen)) seen = c, still = Clock::now();
    if (at == c) return area;
    area.reset();
    if (cost > 0.03 && Clock::now() - still < std::chrono::milliseconds(cost > 0.3 ? 400 : 120)) return area;
    AreaOptions o = with;
    o.maxObjects = 6000;
    const auto from = Clock::now();
    area = boundaryAround(s.db, c, o);
    cost = std::chrono::duration<double>(Clock::now() - from).count();
    at = c;
    return area;
  }
};

Props accent() { Props p; p.trueColor = 0x56AAFF; return p; }
void outline(const Loops& loops, Ents& out) {
  for (auto& l : loops) { Entity e; e.type = EType::Polyline; e.v = l; e.closed = true; e.props = accent(); out.push_back(e); }
}

// One run of HATCH, or of HATCHEDIT when it starts with a hatch.
struct Filling {
  Session& s;
  bool editing = false;
  std::vector<Id> made;
  std::map<Id, std::vector<P2>> picked;              // where was clicked for each
  std::map<Id, AreaOptions> how;
  std::vector<P2> loose;                             // open ends near the last click that found nothing
  Hover hover;
  std::optional<Loops> shown;                        // the last area seen under the cursor

  bool metric() const { return s.tables().metric; }
  bool follow() const { return s.remembered("hpassoc", 1) != 0; }

  void colour(Entity& h) const {
    const Tables& t = s.tables();
    auto get = [&](const char* k) { auto i = s.str.find(k); return i == s.str.end() ? std::string() : i->second; };
    if (const auto c = get("hpcolor"); !c.empty()) { int ix = kByLayer; std::optional<std::uint32_t> rgb; if (parseColor(c, ix, rgb)) h.props.color = ix, h.props.trueColor = rgb; }
    else if (!editing) h.props.color = t.current.color, h.props.trueColor = t.current.trueColor;
    if (const auto l = get("hplayer"); !l.empty() && t.layer(l)) h.props.layer = t.layer(l)->name;
    if (s.num.count("hptrans")) h.props.transparency = int(s.remembered("hptrans", -1));
  }
  Entity with(const Loops& loops) const {
    Entity h;
    h.type = EType::Hatch;
    h.loops = loops;
    h.props = s.tables().current;
    colour(h);
    if (!s.num.count("hpfit")) s.num["hpsee"] = airy(loops);
    dress(h, hatchLook(s), metric());
    return h;
  }
  bool sane(const Entity& h) const {
    if (h.patternLines.empty() || hatchLineCount(h) <= 200000) return true;
    s.print("Hatch spacing too dense. Use a larger scale.");
    return false;
  }
  void tie(Entity& h, const std::vector<P2>& inside) const {
    h.sources.clear();
    h.fit.clear();
    if (follow()) h.sources = boundarySources(s.db, h.loops);
    if (!h.sources.empty()) h.fit = inside;
    const int k = int(areaOptions(s).islands);
    if (k == 1) h.own.erase("Islands");
    else h.own["Islands"] = kIslands[k];
  }
  // Behind everything, so the outline and what lies inside stay in sight; or on top.
  void place(Id id) const {
    auto order = s.db.order();
    std::erase(order, id);
    if (s.remembered("hpbehind", 1) != 0) order.insert(order.begin(), id);
    else order.push_back(id);
    s.db.setOrder(order);
  }
  bool taken(P2 p) const {
    for (Id i : made) if (auto* e = s.db.get(i); e && insideLoops(e->loops, p)) return true;
    return false;
  }
  void lay(const Loops& loops, std::optional<P2> inside) {
    if (!s.num.count("hpscale") && !s.num.count("hpfit")) s.num["hpfit"] = airy(loops);
    std::vector<P2> at;
    if (inside) at.push_back(*inside);
    if (!made.empty() && (editing || s.remembered("hpsep", 0) == 0) && s.db.get(made.back())) {
      // One hatch for all that is picked: the next area joins it.
      const Id id = made.back();
      Entity h = *s.db.get(id);
      h.loops.insert(h.loops.end(), loops.begin(), loops.end());
      if (!sane(h)) return;
      auto& all = picked[id];
      all.insert(all.end(), at.begin(), at.end());
      tie(h, all);
      s.db.set(id, h);
      grown.push_back({id, loops.size(), at.size()});
    } else {
      Entity h = with(loops);
      if (!sane(h)) return;
      const Props p = h.props;
      const Id id = s.add(h);
      h = *s.db.get(id);
      const std::string layer = h.props.layer;        // where AUTOLAYER puts it
      h.props = p;
      if (auto l = s.str.find("hplayer"); l == s.str.end() || l->second.empty()) h.props.layer = layer;
      tie(h, at);
      s.db.set(id, h);
      place(id);
      made.push_back(id);
      picked[id] = at;
      grown.push_back({id, 0, 0});
    }
    tell();
  }
  struct Step { Id id; std::size_t loops, points; };
  std::vector<Step> grown;
  void back() {
    if (grown.empty()) return s.print("Nothing to undo in this hatch.");
    const Step k = grown.back();
    grown.pop_back();
    if (!k.loops) {
      s.db.erase(k.id);
      std::erase(s.created, k.id);
      std::erase(made, k.id);
    } else {
      Entity h = *s.db.get(k.id);
      h.loops.resize(h.loops.size() - k.loops);
      auto& at = picked[k.id];
      at.resize(at.size() - k.points);
      tie(h, at);
      s.db.set(k.id, h);
    }
    tell();
  }
  // What has been filled so far takes the look as it is now.
  void again() {
    if (!s.num.count("hpscale") && !s.num.count("hpfit") && !made.empty() && s.db.get(made[0])) s.num["hpfit"] = airy(s.db.get(made[0])->loops);
    for (Id i : made) {
      if (!s.db.get(i)) continue;
      Entity h = *s.db.get(i);
      const auto& at = picked[i];
      if (!at.empty() && !editing) {
        Loops all;
        bool found = true;
        for (P2 p : at) if (auto l = boundaryAround(s.db, p, areaOptions(s))) all.insert(all.end(), l->begin(), l->end()); else found = false;
        if (found) h.loops = all;
      }
      dress(h, hatchLook(s), metric());
      colour(h);
      if (!sane(h)) break;
      if (!editing || follow() != !h.sources.empty()) tie(h, at);
      if (h == *s.db.get(i)) continue;
      s.db.set(i, h);
    }
    if (!editing || behind != s.remembered("hpbehind", 1)) for (Id i : made) place(i);
    behind = s.remembered("hpbehind", 1);
    tell();
  }
  double behind = 1;
  void tell() const {
    std::string all;
    for (Id i : made) all += (all.empty() ? "" : ",") + std::to_string(i);
    s.str["hpmade"] = all;
  }
  void preview(P2 c, Ents& out) {
    if (!loose.empty()) {
      const double r = std::max(s.pickRadius * 2.5, 1e-9);
      for (P2 p : loose) { Entity k = makeCircle(p, r); k.props.color = 1; out.push_back(k); }
    }
    // With the mouse at the hatch window, the area seen last goes on showing what the settings do.
    const bool aside = s.remembered("hpaside", 0) != 0;
    if (!aside && taken(c)) return;
    if (!aside) { if (auto& now = hover.look(s, c)) shown = now; else return; }
    if (!shown || (aside && !made.empty())) return;
    auto& area = shown;
    Entity h = with(*area);
    if (!h.patternLines.empty() && hatchLineCount(h) > 60000) { outline(*area, out); return; }
    // Over everything while it is shown, so it lets what lies under it through.
    const bool filled = h.patternLines.empty() || h.own.count("Background");
    if (filled) h.props.transparency = std::max(h.props.transparency, 40);
    out.push_back(h);
    outline(*area, out);
  }
  // Takes the smallest area or island around the point out of the hatch.
  void remove(P2 p) {
    const Id id = made.empty() ? 0 : made.back();
    if (!id) return;
    Entity h = *s.db.get(id);
    int at = -1;
    double least = 1e300;
    for (std::size_t i = 0; i < h.loops.size(); ++i) {
      Entity k;
      k.type = EType::Polyline, k.closed = true, k.v = h.loops[i];
      if (const double a = area(k); insideLoop(h.loops[i], p) && a < least) least = a, at = int(i);
    }
    if (at < 0) return s.print("That point is not in the hatch.");
    const auto gone = h.loops[std::size_t(at)];
    // An island is filled over; an area goes with the islands in it.
    int around = 0;
    for (std::size_t i = 0; i < h.loops.size(); ++i) around += int(i) != at && insideLoop(h.loops[i], pointInside(gone));
    if (around % 2 == 1) h.loops.erase(h.loops.begin() + at);
    else std::erase_if(h.loops.held(), [&](auto& l) { return l == gone || insideLoop(gone, pointInside(l)); });
    if (h.loops.empty()) return s.print("A hatch keeps at least one area.");
    h.sources.clear(), h.fit.clear();
    picked[id].clear();
    s.db.set(id, h);
  }
  // Polylines along the edge.
  void edges() {
    int n = 0;
    for (Id i : made) if (auto* e = s.db.get(i)) {
      const auto loops = e->loops;
      for (auto& l : loops) { Entity k; k.type = EType::Polyline; k.closed = true; k.v = l; s.add(k); ++n; }
    }
    s.print(std::to_string(n) + (n == 1 ? " polyline" : " polylines") + " drawn along the edge.");
  }
};

Task<> askGradient(Session& s) {
  Entity now;
  now.type = EType::Hatch;
  now.block = s.str["hpgrad"].empty() ? Gradient{}.text() : s.str["hpgrad"];
  Gradient g = gradient(now).value_or(Gradient{});
  Strs names{"Linear", "Cylinder", "Spherical", "Hemispherical", "CUrved", "INvcylinder", "invSpherical"};
  Reply k = co_await s.askKey("Enter the kind of gradient", names, "Linear");
  g.name = k.s;
  std::transform(g.name.begin(), g.name.end(), g.name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  for (int i = 0; i < 2; ++i) {
    std::uint32_t& c = i ? g.to : g.from;
    const std::string def = std::to_string(c >> 16 & 255) + "," + std::to_string(c >> 8 & 255) + "," + std::to_string(c & 255);
    Reply n = co_await s.askText(i ? "Enter second colour" : "Enter first colour", def);
    int ix = 7;
    std::optional<std::uint32_t> rgb;
    if (n.kind != Reply::Text) continue;
    if (!parseColor(n.s, ix, rgb) || (!rgb && (ix < 1 || ix > 255))) { s.print("That is not a colour."); continue; }
    c = rgb ? *rgb : indexColor(ix);
  }
  Reply a = co_await s.askAngle("Specify an angle for the gradient", {}, {}, s.ang(s.remembered("hpang", 0)));
  if (a.kind == Reply::Number) s.num["hpang"] = a.n;
  s.str["hpgrad"] = g.text();
}

Task<> askPattern(Session& s) {
  const HatchLook now = hatchLook(s);
  const std::string was = now.kind == "lines" ? "User" : now.kind == "solid" ? "SOLID" : now.pattern;
  Reply p;
  const Strs keys{"?", "User"};
  p = co_await s.askText("Enter a pattern name", was, keys);
  if (p.key("?")) { s.print(hatchPatternList()); co_return; }
  std::string pat = was;
  if (p.kind == Reply::Text) {
    if (!hatchPattern(p.s) && !sameName(p.s, now.pattern)) { s.print("Unknown pattern. Known: " + hatchPatternList()); co_return; }
    pat = hatchPattern(p.s) ? hatchPattern(p.s)->name : now.pattern;
  }
  if (p.key("User")) pat = "User";
  if (pat == "User") {
    s.str["hpkind"] = "lines";
    Reply a = co_await s.askAngle("Specify an angle for the lines", {}, {}, s.ang(now.angle));
    if (a.kind == Reply::Number) s.num["hpang"] = a.n;
    Reply d = co_await s.askDistance("Specify the space between the lines", {}, {}, s.len(now.spacing));
    if (d.kind == Reply::Number && d.n > 0) s.num["hpspace"] = d.n;
    Reply c = co_await s.askKey("Lines both ways?", {"Yes", "No"}, now.crossed ? "Yes" : "No");
    if (c.kind == Reply::Key) s.num["hpdouble"] = c.key("Yes");
    co_return;
  }
  s.str["hpname"] = pat;
  s.str["hpkind"] = pat == "SOLID" ? "solid" : "pattern";
  if (pat == "SOLID") co_return;
  Reply n = co_await s.askNumber("Specify a scale for the pattern", {}, formatLength(hatchLook(s).scale, 2, 4));
  if (n.kind == Reply::Number && n.n > 0) s.num["hpscale"] = n.n;
  n = co_await s.askAngle("Specify an angle for the pattern", {}, {}, s.ang(now.angle));
  if (n.kind == Reply::Number) s.num["hpang"] = n.n;
}

Task<> fill(Session& s, bool fade, Id edit) {
  if (!edit) s.str["hpkind"] = fade ? "gradient" : s.str["hpkind"].empty() || s.str["hpkind"] == "gradient" ? sameName(s.str["hpname"], "SOLID") ? "solid" : "pattern" : s.str["hpkind"];
  auto run = std::make_shared<Filling>(Filling{s});
  Filling& f = *run;
  f.editing = edit != 0;
  f.behind = s.remembered("hpbehind", 1);
  // Changing a hatch leaves what new ones look like alone.
  struct Keep {
    Session& s;
    bool on;
    std::map<std::string, double> num;
    std::map<std::string, std::string> str;
    ~Keep() { if (on) s.num = num, s.str = str; s.str.erase("hpmade"), s.num.erase("hpaside"); }
  } keep{s, f.editing, s.num, s.str};
  if (edit) {
    const Entity e = *s.db.get(edit);
    rememberLook(s, lookOf(e, f.metric()));
    s.str["hpcolor"] = colorName(e.props);
    s.str["hplayer"] = e.props.layer;
    s.num["hptrans"] = e.props.transparency;
    s.num["hpassoc"] = !e.sources.empty();
    auto k = e.own.find("Islands");
    s.num["hpisland"] = k == e.own.end() ? 1 : k->second == "Ignore" ? 0 : 2;
    f.made = {edit};
    f.picked[edit] = e.fit;
  }
  f.tell();
  for (;;) {
    Ask q;
    q.prompt = f.editing ? "Pick internal point to add an area" : "Pick internal point";
    q.keys = {"Select objects", "Properties", "Origin", "Match"};
    if (f.editing) q.keys.insert(q.keys.end(), {"Remove", "Boundary"});
    q.keys.push_back("Undo");
    q.quiet = {"Associative", "Islands", "Gap", "SEparate", "COlor", "BAckground", "Transparency", "LAyer", "DRaw order", "Apply now"};
    if (!f.editing) q.quiet.push_back("BOundary");
    q.want = WantPoint;
    q.snaps = false;
    q.preview = [run](P2 c, Ents& out) { run->preview(c, out); };
    f.hover.area.reset(), f.hover.at = {1e300, 0};
    Reply r = co_await s.ask(std::move(q));
    f.loose.clear();
    if (r.kind == Reply::Enter) co_return;
    if (r.kind == Reply::Point) {
      if (f.taken(r.p)) { s.print("That area is filled already."); continue; }
      AreaOptions o = areaOptions(s);
      o.loose = &f.loose;
      auto loops = f.hover.area && insideLoops(*f.hover.area, r.p) ? f.hover.area : boundaryAround(s.db, r.p, o);
      if (!loops) {
        const auto n = f.loose.size();
        s.print(n ? "Valid hatch boundary not found. The red circles show ends that touch nothing; the Gap option closes openings." : "Valid hatch boundary not found.");
        continue;
      }
      f.loose.clear();
      f.lay(*loops, r.p);
      continue;
    }
    if (r.key("Undo")) { f.back(); continue; }
    if (r.key("Select objects")) {
      auto ids = co_await s.select("Select objects", false);
      Ents cs;
      for (Id i : ids) if (s.db.get(i)->isCurve()) cs.push_back(*s.db.get(i));
      auto loops = loopsFrom(cs);
      if (loops.empty()) s.print("Those objects do not enclose an area.");
      else f.lay(loops, std::nullopt);
      continue;
    }
    if (r.key("Remove")) {
      Reply p = co_await s.askPoint("Pick inside the area or island to take out");
      if (p.kind == Reply::Point) f.remove(p.p);
      continue;
    }
    if (r.key("Boundary") || r.key("BOundary")) { f.edges(); continue; }
    // The rest changes how it looks, here and on what this run has filled.
    if (r.key("Properties")) {
      if (s.str["hpkind"] == "gradient") co_await askGradient(s);
      else co_await askPattern(s);
    } else if (r.key("Associative")) {
      Reply k = co_await s.askKey("Should the hatch follow its boundary?", {"Yes", "No"}, f.follow() ? "Yes" : "No");
      if (k.kind == Reply::Key) s.num["hpassoc"] = k.key("Yes");
    } else if (r.key("SEparate")) {
      Reply k = co_await s.askKey("A hatch of its own for each area?", {"Yes", "No"}, s.remembered("hpsep", 0) != 0 ? "Yes" : "No");
      if (k.kind == Reply::Key) s.num["hpsep"] = k.key("Yes");
      continue;
    } else if (r.key("DRaw order")) {
      Reply k = co_await s.askKey("Where does the hatch lie?", {"Behind", "Front"}, s.remembered("hpbehind", 1) != 0 ? "Behind" : "Front");
      if (k.kind == Reply::Key) s.num["hpbehind"] = k.key("Behind");
    } else if (r.key("Islands")) {
      Reply k = co_await s.askKey("Islands inside the area", {"Outer", "Nested", "Ignore"}, kIslands[int(areaOptions(s).islands)]);
      if (k.kind == Reply::Key) s.num["hpisland"] = k.key("Ignore") ? 0 : k.key("Nested") ? 2 : 1;
    } else if (r.key("Gap")) {
      Reply k = co_await s.askDistance("Widest opening to close", {}, {}, s.len(s.remembered("hpgap", 0)));
      if (k.kind == Reply::Number && k.n >= 0) s.num["hpgap"] = k.n;
      continue;
    } else if (r.key("Origin")) {
      const Strs keys{"Drawing", "Corner", "Middle"};
      Reply k = co_await s.askPoint("Where the pattern starts from", keys);
      if (k.key("Drawing")) s.str["hporigin"].clear();
      else if (k.key("Corner")) s.str["hporigin"] = "corner";
      else if (k.key("Middle")) s.str["hporigin"] = "middle";
      else if (k.kind == Reply::Point) { char b[80]; std::snprintf(b, sizeof b, "%.10g,%.10g", k.p.x, k.p.y); s.str["hporigin"] = b; }
    } else if (r.key("COlor") || r.key("BAckground")) {
      const bool back = r.key("BAckground");
      auto& at = s.str[back ? "hpback" : "hpcolor"];
      const Strs keys = back ? Strs{"None"} : Strs{"Current"};
      Reply k = co_await s.askText(back ? "Colour behind the pattern" : "Colour of the hatch", at.empty() ? keys[0] : at, keys);
      int ix = 7;
      std::optional<std::uint32_t> rgb;
      if (k.kind == Reply::Key) at.clear();
      else if (k.kind == Reply::Text && !parseColor(k.s, ix, rgb)) s.print("That is not a colour.");
      else if (k.kind == Reply::Text) at = k.s;
    } else if (r.key("Transparency")) {
      Reply k = co_await s.askNumber("Percent transparent, 0 to 90", {"Bylayer"}, s.remembered("hptrans", -1) < 0 ? "Bylayer" : formatLength(s.remembered("hptrans", 0), 2, 0));
      if (k.key("Bylayer")) s.num["hptrans"] = -1;
      else if (k.kind == Reply::Number) s.num["hptrans"] = std::clamp(std::round(k.n), 0.0, 90.0);
    } else if (r.key("LAyer")) {
      auto& at = s.str["hplayer"];
      Reply k = co_await s.askText("Layer for the hatch", at.empty() ? "Current" : at, {"Current"});
      if (k.kind == Reply::Key) at.clear();
      else if (k.kind == Reply::Text) { if (s.tables().layer(k.s)) at = s.tables().layer(k.s)->name; else s.print("There is no layer \"" + k.s + "\"."); }
    } else if (r.key("Match")) {
      Reply k = co_await s.askEntity("Select a hatch to take the look of");
      const Entity* e = k.id ? s.db.get(k.id) : nullptr;
      if (!e || e->type != EType::Hatch) { if (e) s.print("That is not a hatch."); continue; }
      rememberLook(s, lookOf(*e, f.metric()));
      s.str["hpcolor"] = colorName(e->props);
      s.num["hptrans"] = e->props.transparency;
      s.str["hplayer"] = e->props.layer;
    }
    f.again();
  }
}

Task<> cmdHatch(Session& s) { co_await fill(s, false, 0); }
Task<> cmdGradient(Session& s) { co_await fill(s, true, 0); }

Task<> pickHatch(Session& s, Id& id) {
  if (s.selection.size() == 1 && s.db.get(*s.selection.begin())->type == EType::Hatch) id = *s.selection.begin();
  while (!id) {
    Reply r = co_await s.askEntity("Select hatch object");
    if (r.kind == Reply::Enter) co_return;
    if (r.id && s.db.get(r.id)->type == EType::Hatch) id = r.id;
    else s.print("That is not a hatch.");
  }
}
Task<> cmdHatchedit(Session& s) {
  Id id = 0;
  co_await pickHatch(s, id);
  if (!id) co_return;
  if (!s.db.editable(id)) throw Fail("That hatch is on a locked layer.");
  s.selection.clear();                                    // so it shows as it is while it changes
  co_await fill(s, false, id);
}
Task<> cmdHatchEdge(Session& s) {
  auto ids = co_await s.select("Select hatches");
  Filling f{s};
  for (Id i : ids) if (s.db.get(i)->type == EType::Hatch) f.made.push_back(i);
  if (f.made.empty()) s.print("No hatch selected.");
  else f.edges();
}

// The questions of old, one after the other, for scripts.
Task<> cmdHatchAsk(Session& s) {
  Id id = 0;
  if (s.selection.size() == 1 && s.db.get(*s.selection.begin())->type == EType::Hatch) id = *s.selection.begin();
  while (!id) {
    Reply r = co_await s.askEntity("Select hatch object");
    if (r.kind == Reply::Enter) co_return;
    if (r.id && s.db.get(r.id)->type == EType::Hatch) id = r.id;
    else s.print("That is not a hatch.");
  }
  Entity e = *s.db.get(id);
  Reply p;
  for (;;) {
    std::vector<std::string> keys{"Associate"};
    if (!e.sources.empty()) keys[0] = "Disassociate";
    p = co_await s.askText("Enter a pattern name", e.pattern, keys);
    if (p.key("Disassociate")) e.sources.clear(), e.fit.clear();
    else if (p.key("Associate")) {
      e.sources = boundarySources(s.db, e.loops);
      s.print(e.sources.empty() ? "No objects run along all of its edge." : "The hatch now follows " + std::to_string(e.sources.size()) + (e.sources.size() == 1 ? " object." : " objects."));
    } else break;
    s.db.set(id, e);
  }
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

Task<> cmdBoundary(Session& s) {
  auto hover = std::make_shared<Hover>();
  for (;;) {
    hover->area.reset(), hover->at = {1e300, 0};
    Ask q;
    q.prompt = "Pick internal point";
    q.snaps = false;                                        // a place inside, not a corner nearby
    q.preview = [hover, &s](P2 c, Ents& out) { if (auto& a = hover->look(s, c)) outline(*a, out); };
    Reply r = co_await s.ask(std::move(q));
    if (r.kind != Reply::Point) co_return;
    auto loops = boundaryAround(s.db, r.p, areaOptions(s));
    if (!loops) { s.print("Valid boundary not found."); continue; }
    for (auto& l : *loops) {
      Entity e;
      e.type = EType::Polyline;
      e.v = l;
      e.closed = true;
      s.add(e);
    }
    s.print("BOUNDARY created " + std::to_string(loops->size()) + (loops->size() == 1 ? " polyline" : " polylines"));
  }
}

}  // namespace

void registerHatch(Commands& c) {
  c.add({"HATCH", {"H", "BH", "BHATCH", "-HATCH"}, "Draw", "Fill an enclosed area with a pattern", cmdHatch, true, false});
  c.add({"GRADIENT", {"GD"}, "Draw", "Fill an enclosed area with colours that run into each other", cmdGradient, true, false});
  c.add({"BOUNDARY", {"BO"}, "Draw", "Polyline around an enclosed area", cmdBoundary, true, false});
  c.add({"HATCHEDIT", {"HE"}, "Modify", "Change a hatch: its pattern, colours, origin and areas", cmdHatchedit, true, true});
  c.add({"-HATCHEDIT", {}, "Modify", "Change a hatch's pattern, scale and angle from the command line", cmdHatchAsk, true, true});
  c.add({"HATCHGENERATEBOUNDARY", {}, "Modify", "Polylines along the edge of a hatch", cmdHatchEdge, true, true});
}

}  // namespace ak::draft
