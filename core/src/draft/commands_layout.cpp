// Sheets, viewports and tables.
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/layouts.hpp>
#include <akriti/sheet_templates.hpp>

#include <algorithm>

namespace ak::draft {

namespace {
using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

// The space the commands draw in, when the drawing has spaces.
MemDb* mem(Session& s) { return dynamic_cast<MemDb*>(&s.db); }

// A sheet from a template, by typed answers (scripts and the command line).
Task<> cmdTemplate(Session& s) {
  auto* m = mem(s);
  if (!m) co_return;
  std::string names;
  for (auto& t : sheets::templates::all()) names += (names.empty() ? "" : ", ") + t.name;
  s.print("Templates: " + names);
  Reply a = co_await s.askText("Enter template name", "Engineering");
  Reply b = co_await s.askText("Enter paper size", "A3");
  Reply c = co_await s.askKey("Enter orientation", {"Landscape", "Portrait"}, "Landscape");
  const std::string size = b.kind == Reply::Text ? b.s : "A3";
  double w = 0, h = 0;
  for (auto& p : layouts::pageSizes())
    if (sameName(p.name, size)) w = p.width, h = p.height;
  if (w == 0) {
    const auto x = size.find_first_of("xX");
    if (x != std::string::npos) w = std::atof(size.c_str()), h = std::atof(size.c_str() + x + 1);
  }
  if (w <= 0 || h <= 0) throw Fail("Paper size is A4 to A0, or width x height in mm.");
  if (!c.key("Portrait") && w < h) std::swap(w, h);
  if (c.key("Portrait") && w > h) std::swap(w, h);
  try {
    const auto t = sheets::templates::find(a.kind == Reply::Text ? a.s : "Engineering");
    s.ui({"space", sheets::templates::newSheet(*m, t, w, h, ""), {}});
  } catch (const std::exception& e) {
    throw Fail(e.what());
  }
}

Task<> cmdLayout(Session& s) {
  auto* m = mem(s);
  if (!m) co_return;
  Reply k = co_await s.askKey("Enter layout option", {"Copy", "Delete", "New", "Rename", "Set", "?"}, "Set");
  Tables t = s.tables();
  auto find = [&](const std::string& n) { for (auto& l : t.layouts) if (sameName(l.name, n)) return &l; return (LayoutDef*)nullptr; };
  std::string cur = m->space.empty() && !t.layouts.empty() ? t.layouts[0].name : m->space;
  if (k.key("?")) { for (auto& l : t.layouts) s.print("  " + l.name + "  " + l.paper); co_return; }
  if (k.key("New")) {
    std::string def;
    for (int i = 1;; ++i) { def = "Layout" + std::to_string(i); if (!find(def)) break; }
    Reply n = co_await s.askText("Enter new layout name", def);
    std::string name = n.kind == Reply::Text ? n.s : def;
    if (find(name) || sameName(name, "Model")) throw Fail("A layout of that name exists.");
    LayoutDef l;
    if (!t.layouts.empty()) l = t.layouts.back();
    l.name = name;
    t.layouts.push_back(l);
    s.db.setTables(t);
    s.ui({"space", name, {}});
    co_return;
  }
  Reply n = co_await s.askText(k.key("Rename") ? "Enter layout to rename" : k.key("Delete") ? "Enter name of layout to delete" : k.key("Copy") ? "Enter layout to copy" : "Enter layout to make current", cur);
  std::string from = n.kind == Reply::Text ? n.s : cur;
  if (k.key("Set") && sameName(from, "Model")) { s.ui({"space", "", {}}); co_return; }
  auto* l = find(from);
  if (!l) throw Fail("Layout \"" + from + "\" not found.");
  from = l->name;
  if (k.key("Set")) { s.ui({"space", from, {}}); co_return; }
  const std::vector<Id> ids = m->orderOf(from);
  if (k.key("Delete")) {
    if (t.layouts.size() < 2) throw Fail("The last layout stays.");
    for (Id i : ids) s.db.erase(i);
    std::erase_if(t.layouts, [&](auto& q) { return q.name == from; });
    s.db.setTables(t);
    if (m->space == from) s.ui({"space", "", {}});
    co_return;
  }
  Reply to = co_await s.askText(k.key("Rename") ? "Enter new layout name" : "Enter layout name for copy", k.key("Rename") ? from : from + " (2)");
  std::string name = to.kind == Reply::Text ? to.s : k.key("Rename") ? from : from + " (2)";
  if (name == from) co_return;
  if ((find(name) && !sameName(name, from)) || sameName(name, "Model")) throw Fail("A layout of that name exists.");
  LayoutDef c = *l;
  if (k.key("Rename")) l->name = name;
  else { c.name = name; t.layouts.push_back(c); }
  s.db.setTables(t);
  const std::string was = m->space;
  std::vector<Entity> es;
  for (Id i : ids) es.push_back(*s.db.get(i));
  if (k.key("Rename")) for (Id i : ids) s.db.erase(i);
  m->space = name;
  for (auto& e : es) { e.space = name; s.db.add(e); }
  m->space = was;
  s.ui({"space", name, {}});
}

double scaleFrom(const std::string& in) {
  std::string a = in, b;
  auto c = in.find_first_of(":=/");
  if (c == std::string::npos) { auto v = parseLength(in); return v && *v > 0 ? *v : 0; }
  auto x = parseLength(in.substr(0, c)), y = parseLength(in.substr(c + 1));
  return x && y && *x > 0 && *y > 0 ? *x / *y : 0;
}

Task<> cmdMview(Session& s) {
  auto* m = mem(s);
  if (!m || m->space.empty()) throw Fail("Viewports go on a layout. Click a layout tab first.");
  Reply a = co_await s.askPoint("Specify corner of viewport", {"Fit"});
  Box2 b;
  if (a.key("Fit")) {
    for (auto& l : s.tables().layouts) if (l.name == m->space) b = l.sheet(l.margin);
  } else if (a.kind == Reply::Point) {
    P2 o = a.p;
    Reply c = co_await s.askPoint("Specify opposite corner", {}, o, [o](P2 q, Ents& out) { out.push_back(makePolyline({o, {q.x, o.y}, q, {o.x, q.y}}, true)); }, "", Session::Corner);
    if (c.kind != Reply::Point) co_return;
    b.add(o);
    b.add(c.p);
  } else co_return;
  if (b.hi.x - b.lo.x < 0.05 || b.hi.y - b.lo.y < 0.05) throw Fail("The viewport is too small.");
  Box2 all;
  for (Id i : m->orderOf("")) if (auto t = s.db.get(i)->type; t != EType::XLine && t != EType::Ray) all.add(s.db.box(i));
  Entity e;
  e.type = EType::Viewport;
  e.sx = b.hi.x - b.lo.x;
  e.sy = b.hi.y - b.lo.y;
  e.v = {{b.center()}, {all.valid() ? all.center() : P2{}}};
  e.patternScale = all.valid() ? std::min(e.sx / std::max(1e-9, all.hi.x - all.lo.x), e.sy / std::max(1e-9, all.hi.y - all.lo.y)) * 0.95 : 1;
  s.add(e);
}

Task<Id> pickPort(Session& s) {
  if (s.selection.size() == 1 && s.db.get(*s.selection.begin())->type == EType::Viewport) { Id i = *s.selection.begin(); s.selection.clear(); co_return i; }
  Id only = 0;
  int n = 0;
  for (Id i : s.db.order()) if (s.db.get(i)->type == EType::Viewport) only = i, ++n;
  if (n == 1) co_return only;
  if (!n) throw Fail("There is no viewport here. Make one with MVIEW.");
  for (;;) {
    Reply r = co_await s.askEntity("Select viewport");
    if (r.kind == Reply::Enter) co_return Id(0);
    if (r.id && s.db.get(r.id)->type == EType::Viewport) co_return r.id;
    s.print("That is not a viewport. Pick its edge.");
  }
}
Task<> cmdVpscale(Session& s) {
  Id i = co_await pickPort(s);
  if (!i) co_return;
  Entity e = *s.db.get(i);
  Reply r = co_await s.askText("Enter scale, paper to model (1:50)", "1:" + formatLength(1 / e.patternScale, 2, 3));
  if (r.kind != Reply::Text) co_return;
  double k = scaleFrom(r.s);
  if (k <= 0) throw Fail("Write the scale like 1:50.");
  e.patternScale = k;
  s.db.set(i, e);
}
// Give a viewport any outline: a drawn shape or points on the sheet.
Task<> cmdVpclip(Session& s) {
  Id i = co_await pickPort(s);
  if (!i) co_return;
  const bool had = !s.db.get(i)->loops.empty();
  std::vector<std::string> keys{"Polygonal"};
  if (had) keys.push_back("Delete");
  Reply r;
  for (;;) {
    r = co_await s.askEntity("Select clipping object", keys, false, "Polygonal");
    if (r.id != i || !i) break;
    s.print("That is the viewport itself. Pick the shape to cut it to.");
  }
  Entity e = *s.db.get(i);
  if (r.key("Delete")) {
    e.loops.clear();
    s.db.set(i, e);
    co_return;
  }
  std::vector<P2> q;
  if (r.id) {
    const Entity c = *s.db.get(r.id);
    if (!(c.type == EType::Circle || ((c.type == EType::Polyline || c.type == EType::Ellipse || c.type == EType::Spline) && isClosed(c)))) throw Fail("Pick a closed shape: a polyline, circle, ellipse or spline.");
    Box2 b = bounds(c);
    q = flatten(c, dist(b.lo, b.hi) / 2000);
    if (q.size() > 1 && dist(q.front(), q.back()) < 1e-9) q.pop_back();
  } else {
    if (r.kind != Reply::Enter && !r.key("Polygonal")) co_return;
    Reply p = co_await s.askPoint("Specify start point");
    while (p.kind == Reply::Point) {
      q.push_back(p.p);
      p = co_await s.askPoint("Specify next point", {"Undo"}, q.back(), [q](P2 c, Ents& out) { auto l = q; l.push_back(c); out.push_back(makePolyline(l, true)); });
      if (p.key("Undo") && q.size() > 1) { q.pop_back(); p.kind = Reply::Point; p.p = q.back(); q.pop_back(); }
    }
  }
  double area = 0;
  for (std::size_t k = 0; k < q.size(); ++k) area += q[k].cross(q[(k + 1) % q.size()]);
  if (q.size() < 3 || std::fabs(area) < 1e-9) throw Fail("The outline has no area.");
  setViewportOutline(e, q);
  s.db.set(i, e);
  if (r.id) s.db.erase(r.id);                             // it became the edge
}
// Slide what a viewport shows.
Task<> cmdVpview(Session& s) {
  Id i = co_await pickPort(s);
  if (!i) co_return;
  Reply a = co_await s.askPoint("Specify base point in the viewport", {"Scale", "Center"});
  Entity e = *s.db.get(i);
  if (a.key("Scale")) {
    Reply r = co_await s.askText("Enter scale, paper to model (1:50)");
    if (r.kind == Reply::Text && scaleFrom(r.s) > 0) e.patternScale = scaleFrom(r.s), s.db.set(i, e);
    co_return;
  }
  if (a.key("Center")) {
    auto* m = mem(s);
    Box2 all;
    if (m) for (Id q : m->orderOf("")) if (auto t = s.db.get(q)->type; t != EType::XLine && t != EType::Ray) all.add(s.db.box(q));
    if (all.valid()) e.v[1].p = all.center(), s.db.set(i, e);
    co_return;
  }
  if (a.kind != Reply::Point) co_return;
  P2 o = a.p;
  Reply b = co_await s.askPoint("Specify second point", {}, o);
  if (b.kind != Reply::Point) co_return;
  e.v[1].p = e.p(1) - (b.p - o) / e.patternScale;
  s.db.set(i, e);
}

// Rows of cells as lines and text, tied together as a group: every drafting program reads them the same.
}  // namespace
Task<> placeTable(Session& s, std::string cells) {
  std::vector<Strs> g;
  for (std::size_t a = 0; a < cells.size();) {
    std::size_t e = std::min(cells.find('\n', a), cells.size());
    Strs row{""};
    for (std::size_t i = a; i < e; ++i) { if (cells[i] == '\t') row.push_back(""); else row.back() += cells[i]; }
    g.push_back(row);
    a = e + 1;
  }
  std::size_t nc = 0;
  for (auto& r : g) nc = std::max(nc, r.size());
  double th = s.tables().textHeight, rh = s.remembered("tablerow", 0), cw = s.remembered("tablecol", 0);
  if (rh <= 0) rh = th * 2;
  if (cw <= 0) cw = th * 12;
  const auto* st = s.tables().textStyleDef(s.tables().textStyle);
  static const TextStyleDef plain;
  std::vector<double> x{0};
  for (std::size_t c = 0; c < nc; ++c) {
    double w = cw;
    for (auto& r : g) if (c < r.size()) w = std::max(w, textWidth(r[c], st ? *st : plain, th) + th * 1.6);
    x.push_back(x.back() + w);
  }
  rh = std::max(rh, th * 1.5);
  auto build = [=, &s](P2 o) {
    Ents out;
    const double H = rh * double(g.size());
    for (std::size_t r = 0; r <= g.size(); ++r) out.push_back(makeLine(o - P2{0, rh * double(r)}, o + P2{x.back(), -rh * double(r)}));
    for (double q : x) out.push_back(makeLine(o + P2{q, 0}, o + P2{q, -H}));
    for (std::size_t r = 0; r < g.size(); ++r)
      for (std::size_t c = 0; c < g[r].size(); ++c) {
        if (g[r][c].empty()) continue;
        Entity e = makeText(o + P2{x[c] + th * 0.8, -rh * (double(r) + 0.5)}, g[r][c], th);
        e.attach = 4;
        e.style = s.tables().textStyle;
        out.push_back(e);
      }
    return out;
  };
  Reply p = co_await s.askPoint("Specify insertion point", {}, {}, [build](P2 c, Ents& out) { for (auto& e : build(c)) out.push_back(e); });
  if (p.kind != Reply::Point) co_return;
  int n = 1;
  for (Id i : s.db.order()) if (s.db.get(i)->group.rfind("Table", 0) == 0) n = std::max(n, std::atoi(s.db.get(i)->group.c_str() + 5) + 1);
  for (auto& e : build(p.p)) { e.group = "Table" + std::to_string(n); s.add(e); }
}
namespace {
Task<> cmdTable(Session& s) {
  std::string cells = s.str.count("tablecells") ? s.str["tablecells"] : "";
  if (cells.empty()) {
    Reply c = co_await s.askNumber("Enter number of columns", {}, "3");
    Reply r = co_await s.askNumber("Enter number of rows", {}, "4");
    int nc = c.kind == Reply::Number ? std::clamp(int(c.n), 1, 100) : 3, nr = r.kind == Reply::Number ? std::clamp(int(r.n), 1, 1000) : 4;
    for (int i = 0; i < nr; ++i) cells += std::string(std::size_t(nc - 1), '\t') + "\n";
  }
  s.str["tablecells"].clear();
  co_await placeTable(s, cells);
}

Task<> cmdCopytolayer(Session& s) {
  auto ids = co_await s.select("Select objects to copy");
  if (ids.empty()) co_return;
  Reply r = co_await s.askEntity("Select object on destination layer", {"Name"});
  std::string to;
  if (r.id) to = s.db.get(r.id)->props.layer;
  else if (r.key("Name")) { Reply n = co_await s.askText("Enter layer name"); if (n.kind == Reply::Text && s.tables().layer(n.s)) to = s.tables().layer(n.s)->name; }
  if (to.empty()) throw Fail("No layer chosen.");
  std::vector<Entity> es;
  for (Id i : ids) { es.push_back(*s.db.get(i)); es.back().props.layer = to; }
  Reply a = co_await s.askPoint("Specify base point", {"Displacement", "eXit"}, {}, {}, "eXit");
  P2 by;
  if (a.kind == Reply::Point) {
    P2 o = a.p;
    Reply b = co_await s.askPoint("Specify second point", {}, o, [es, o](P2 c, Ents& out) { for (auto e : es) { transform(e, Xform::move(c - o)); out.push_back(e); } });
    if (b.kind == Reply::Point) by = b.p - o;
  } else if (a.key("Displacement")) {
    Reply b = co_await s.askPoint("Specify displacement", {}, P2{});
    if (b.kind == Reply::Point) by = b.p;
  }
  for (auto& e : es) { transform(e, Xform::move(by)); s.add(e, false); }
  s.print(std::to_string(ids.size()) + " object(s) copied to layer \"" + to + "\".");
}

CommandFn ask(const char* what) {
  return [what](Session& s) -> Task<void> {
    s.ui({what, "", {}});
    co_return;
  };
}
Task<> cmdModel(Session& s) { s.ui({"space", "", {}}); co_return; }

}  // namespace

void registerLayout(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f, bool edits = true) { c.add({n, std::move(a), "Layout", h, std::move(f), edits, true}); };
  add("COPYTOLAYER", {}, "Copy objects to another layer", cmdCopytolayer);
  add("LAYOUT", {"LO"}, "Make, copy, rename and delete sheets", cmdLayout);
  add("PAGESETUP", {}, "Paper size and plot colours of a sheet", ask("pagesetup"), false);
  add("-SHEETTEMPLATE", {}, "A new sheet from a template, by typed answers", cmdTemplate);
  add("MVIEW", {"MV", "-VPORTS", "VPORTS"}, "A window on a sheet that shows the model", cmdMview);
  add("VPSCALE", {}, "Scale of a viewport", cmdVpscale);
  add("VPCLIP", {}, "Give a viewport any outline", cmdVpclip);
  add("VPVIEW", {}, "Slide the model behind a viewport", cmdVpview);
  add("MODEL", {}, "Go to the model", cmdModel, false);
  add("-TABLE", {}, "Lines and text in rows and columns", cmdTable);
  add("TABLE", {"TB"}, "Table window", ask("table"), false);
  add("PTYPE", {"DDPTYPE"}, "How points look", ask("ptype"), false);
  add("UNITS", {"UN", "DDUNITS"}, "Units window", ask("units"), false);
}

}  // namespace ak::draft
