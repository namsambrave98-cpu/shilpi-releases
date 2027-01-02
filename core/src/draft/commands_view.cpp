// Commands the screen carries out (zoom, windows, files), plus selection helpers.
#include <akriti/draft/text.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

Preview boxFrom(P2 a) { return [a](P2 c, Ents& out) { out.push_back(makePolyline({a, {c.x, a.y}, c, {a.x, c.y}}, true)); }; }

Task<> cmdZoom(Session& s) {
  Reply r = co_await s.askPoint("Specify corner of window, enter a scale factor (nX), or an option", {"All", "Center", "Extents", "Previous", "Scale", "Window", "Object"}, {}, {}, "real time");
  if (r.kind == Reply::Enter) co_return;
  if (r.kind == Reply::Text) { s.ui({"zoomscale", r.s, {}}); co_return; }
  if (r.key("All")) s.ui({"zoomall", "", {}});
  else if (r.key("Extents")) s.ui({"zoomextents", "", {}});
  else if (r.key("Previous")) s.ui({"zoomprevious", "", {}});
  else if (r.key("Object")) {
    auto ids = co_await s.select();
    Box2 b;
    for (Id i : ids) b.add(s.db.box(i));
    if (b.valid()) s.ui({"zoomwindow", "", {b.lo, b.hi}});
  } else if (r.key("Scale")) {
    Reply n = co_await s.askText("Enter a scale factor (nX)");
    if (n.kind == Reply::Text) s.ui({"zoomscale", n.s, {}});
  } else if (r.key("Center")) {
    Reply c = co_await s.askPoint("Specify center point");
    if (c.kind != Reply::Point) co_return;
    P2 p = c.p;
    Reply h = co_await s.askText("Enter magnification or height");
    s.ui({"zoomcenter", h.kind == Reply::Text ? h.s : "", {p}});
  } else {
    if (r.key("Window")) r = co_await s.askPoint("Specify first corner");
    if (r.kind != Reply::Point) co_return;
    P2 a = r.p;
    Reply b = co_await s.askPoint("Specify opposite corner", {}, a, boxFrom(a), "", Session::Corner);
    if (b.kind == Reply::Point) s.ui({"zoomwindow", "", {a, b.p}});
  }
}
Task<> cmdPan(Session& s) {
  Reply a = co_await s.askPoint("Specify base point (or hold the wheel and drag at any time)");
  if (a.kind != Reply::Point) co_return;
  P2 p = a.p;
  Reply b = co_await s.askPoint("Specify second point", {}, p);
  if (b.kind == Reply::Point) s.ui({"pan", "", {p, b.p}});
}

Task<> cmdSelectall(Session& s) {
  std::set<Id> k;
  for (Id i : s.db.order()) if (s.db.editable(i)) k.insert(i);
  s.print(std::to_string(k.size()) + " found");
  s.selection = k;
  co_return;
}
Task<> cmdSelect(Session& s) {
  auto ids = co_await s.select();
  s.selection = std::set<Id>(ids.begin(), ids.end());
}
Task<> cmdSelectsimilar(Session& s) {
  auto ids = co_await s.select();
  std::set<Id> k;
  for (Id i : s.db.order()) {
    if (!s.db.editable(i)) continue;
    const Entity& e = *s.db.get(i);
    for (Id j : ids) {
      const Entity& q = *s.db.get(j);
      if (e.type == q.type && sameName(e.props.layer, q.props.layer) && (e.type != EType::Insert || sameName(e.block, q.block))) { k.insert(i); break; }
    }
  }
  s.print(std::to_string(k.size()) + " found");
  s.selection = k;
}
Task<> cmdFastsel(Session& s) {
  Reply r = co_await s.askEntity("Select an object that touches the others");
  if (!r.id) co_return;
  std::set<Id> k{r.id};
  std::vector<Id> todo{r.id};
  while (!todo.empty()) {
    Id a = todo.back();
    todo.pop_back();
    const Entity e = *s.db.get(a);
    if (!e.isCurve()) continue;
    for (Id b : s.db.inBox(s.db.box(a).grown(1e-9)))
      if (!k.count(b) && s.db.editable(b) && !intersect(e, *s.db.get(b)).empty()) k.insert(b), todo.push_back(b);
  }
  s.print(std::to_string(k.size()) + " found");
  s.selection = k;
}
Task<> cmdQselect(Session& s) {
  Reply t = co_await s.askText("Enter object type (LINE, CIRCLE, TEXT, INSERT ... or *)", "*");
  std::string ty = t.kind == Reply::Text ? lower(t.s) : "*";
  if (ty == "polyline" || ty == "pline") ty = "lwpolyline";
  if (ty == "block") ty = "insert";
  Reply l = co_await s.askText("Enter layer name or *", "*");
  std::string la = l.kind == Reply::Text ? l.s : "*";
  Reply c = co_await s.askText("Enter color or *", "*");
  std::string co = c.kind == Reply::Text ? lower(c.s) : "*";
  std::set<Id> k;
  for (Id i : s.db.order()) {
    if (!s.db.editable(i)) continue;
    const Entity& e = *s.db.get(i);
    if (ty != "*" && lower(typeName(e.type)) != ty) continue;
    if (la != "*" && !sameName(e.props.layer, la)) continue;
    if (co != "*" && lower(colorName(e.props)) != co) continue;
    k.insert(i);
  }
  s.print(std::to_string(k.size()) + " item(s) selected.");
  s.selection = k;
}
Task<> cmdHide(Session& s) {
  const auto found1 = co_await s.select();   // apart from the loop: GCC drops it otherwise
  for (Id i : found1) s.db.hidden.insert(i);
}
Task<> cmdIsolate(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  std::set<Id> keep(ids.begin(), ids.end());
  for (Id i : s.db.order()) if (!keep.count(i)) s.db.hidden.insert(i);
}
Task<> cmdUnisolate(Session& s) {
  s.db.hidden.clear();
  co_return;
}
Task<> cmdFind(Session& s) {
  Reply f = co_await s.askText("Find what");
  if (f.kind != Reply::Text) co_return;
  std::string what = lower(f.s), original = f.s;
  Reply r = co_await s.askText("Replace with", "find only");
  std::set<Id> hit;
  Box2 b;
  for (Id i : std::vector<Id>(s.db.order())) {
    Entity e = *s.db.get(i);
    bool any = false;
    auto swap = [&](std::string& t) {
      for (std::size_t p = 0; (p = lower(t).find(what, p)) != std::string::npos;) {
        any = true;
        if (r.kind != Reply::Text) break;
        t.replace(p, what.size(), r.s);
        p += r.s.size();
      }
    };
    if (e.type == EType::Text || e.type == EType::MText || e.type == EType::Leader || e.type == EType::Dimension) { std::string now = e.text; swap(now); changeWords(e, now); }
    for (auto& a : e.attribs) swap(a.value);
    if (!any) continue;
    hit.insert(i);
    b.add(s.db.box(i));
    if (r.kind == Reply::Text) s.db.set(i, e);
  }
  s.print(std::to_string(hit.size()) + (r.kind == Reply::Text ? " object(s) changed." : " object(s) found."));
  s.selection = hit;
  if (!hit.empty() && r.kind != Reply::Text) s.ui({"zoomwindow", "", {b.lo, b.hi}});
}
Task<> cmdRename(Session& s) {
  Reply k = co_await s.askKey("Enter object type to rename", {"Block", "Dimstyle", "LAyer", "textSTyle"}, "Block");
  Reply a = co_await s.askText("Enter old name");
  Reply b = co_await s.askText("Enter new name");
  if (a.kind != Reply::Text || b.kind != Reply::Text) co_return;
  Tables t = s.tables();
  std::string from = a.s, to = b.s;
  std::function<void(Entity&)> fix;
  if (k.key("Block")) {
    auto* d = t.block(from);
    if (!d || t.block(to)) throw Fail("Cannot rename that block.");
    BlockDef c = *d;
    from = c.name;
    c.name = to;
    t.blocks.erase(from);
    t.blocks[to] = std::make_shared<const BlockDef>(c);
    fix = [&](Entity& e) { if (e.type == EType::Insert && sameName(e.block, from)) e.block = to; };
  } else if (k.key("LAyer")) {
    if (!t.layer(from) || t.layer(to) || from == "0") throw Fail("Cannot rename that layer.");
    t.layer(from)->name = to;
    if (sameName(t.current.layer, from)) t.current.layer = to;
    fix = [&](Entity& e) { if (sameName(e.props.layer, from)) e.props.layer = to; };
  } else if (k.key("Dimstyle")) {
    bool ok = false;
    for (auto& d : t.dimStyles) if (sameName(d.name, from)) d.name = to, ok = true;
    if (!ok) throw Fail("Cannot find that dimension style.");
    if (sameName(t.dimStyle, from)) t.dimStyle = to;
    fix = [&](Entity& e) { if ((e.type == EType::Dimension || e.type == EType::Leader) && sameName(e.style, from)) e.style = to; };
  } else {
    bool ok = false;
    for (auto& d : t.textStyles) if (sameName(d.name, from)) d.name = to, ok = true;
    if (!ok) throw Fail("Cannot find that text style.");
    if (sameName(t.textStyle, from)) t.textStyle = to;
    for (auto& d : t.dimStyles) if (sameName(d.textStyle, from)) d.textStyle = to;
    fix = [&](Entity& e) { if (e.type != EType::Dimension && e.type != EType::Leader && sameName(e.style, from)) e.style = to; };
  }
  for (auto& [n, d] : t.blocks) { BlockDef c = *d; for (auto& e : c.entities) fix(e); d = std::make_shared<const BlockDef>(c); }
  s.db.setTables(t);
  for (Id i : std::vector<Id>(s.db.order())) { Entity e = *s.db.get(i), o = e; fix(e); if (!(e == o)) s.db.set(i, e); }
}

// A request with no questions.
CommandFn ask(const char* what, const char* arg = "") {
  return [what, arg](Session& s) -> Task<void> {
    s.ui({what, arg, {}});
    co_return;
  };
}
Task<> cmdUndo(Session& s) { s.ui({"undo", "", {}}); co_return; }

}  // namespace

void registerView(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* g, const char* h, CommandFn f, bool edits = false) { c.add({n, std::move(a), g, h, std::move(f), edits, true}); };
  add("ZOOM", {"Z"}, "View", "Look closer or wider", cmdZoom);
  add("PAN", {"P"}, "View", "Slide the drawing", cmdPan);
  add("REGEN", {"RE", "REGENALL", "REA", "REDRAW", "R", "REDRAWALL", "RA"}, "View", "Draw everything afresh", ask("regen"));
  add("CLEANSCREENON", {"CLEANSCREENOFF"}, "View", "Only the drawing and the command line", ask("clean"));
  add("PROPERTIES", {"PR", "CH", "MO", "PROPS"}, "Windows", "Show or hide the Properties window", ask("properties"));
  add("LAYER", {"LA", "DDLMODES"}, "Windows", "Layer Properties window", ask("layers"));
  add("DSETTINGS", {"DS", "SE", "OSNAP", "OS", "DDOSNAP"}, "Windows", "Snap, tracking and input settings", ask("dsettings"));
  add("DIMSTYLE", {"D", "DST", "DDIM", "ANNOTATIONSTYLES", "DIMSTYLES"}, "Windows", "Dimension styles", ask("dimstyle"));
  add("STYLE", {"ST"}, "Windows", "Text styles", ask("style"));
  add("LINETYPE", {"LT", "LTYPE", "DDLTYPE"}, "Windows", "Line types", ask("linetype"));
  add("OPTIONS", {"OP"}, "Windows", "Settings", ask("options"));
  add("TEXTSCR", {}, "Windows", "Full command history", ask("textscr"));
  add("HELP", {"?"}, "Windows", "List of commands", ask("help"));
  add("NEW", {"QNEW"}, "File", "Start a new drawing", ask("new"));
  add("OPEN", {}, "File", "Open a drawing", ask("open"));
  add("QSAVE", {"SAVE"}, "File", "Save the drawing", ask("save"));
  add("SAVEAS", {}, "File", "Save under another name or type", ask("saveas"));
  add("CLOSE", {}, "File", "Close the drawing", ask("close"));
  add("PLOT", {"PRINT"}, "File", "Print or make a PDF", ask("plot"));
  add("SHEETTEMPLATE", {"NEWSHEET"}, "File", "A new sheet with a border and title block from a template", ask("sheettemplate"));
  add("EXPORTPDF", {"EPDF"}, "File", "Make a PDF", ask("plot"));
  add("QUIT", {"EXIT"}, "File", "Leave " AK_APP_NAME, ask("quit"));
  add("UNDO", {"U"}, "Edit", "Undo the last command", cmdUndo);
  add("REDO", {"MREDO"}, "Edit", "Redo what was undone", ask("redo"));
  add("SELECT", {}, "Edit", "Make a selection for the next command", cmdSelect);
  add("SELECTALL", {"AI_SELALL"}, "Edit", "Select everything", cmdSelectall);
  add("SELECTSIMILAR", {}, "Edit", "Select objects like the picked ones", cmdSelectsimilar);
  add("FASTSEL", {"FS"}, "Edit", "Select everything connected to an object", cmdFastsel);
  add("QSELECT", {}, "Edit", "Quick Select window", ask("qselect"));
  add("FILTER", {"FI", "-QSELECT"}, "Edit", "Select by type, layer and colour", cmdQselect);
  add("HIDEOBJECTS", {}, "Edit", "Hide objects for now", cmdHide);
  add("ISOLATEOBJECTS", {"ISOLATE"}, "Edit", "Hide everything else for now", cmdIsolate);
  add("UNISOLATEOBJECTS", {"UNISOLATE", "UNHIDE"}, "Edit", "Show hidden objects again", cmdUnisolate);
  add("FIND", {}, "Edit", "Find and replace text", cmdFind, true);
  add("RENAME", {"REN", "-RENAME"}, "Edit", "Rename layers, blocks and styles", cmdRename, true);
}

}  // namespace ak::draft
