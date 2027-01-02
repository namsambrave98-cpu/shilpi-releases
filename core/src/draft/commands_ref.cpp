// Attached drawings and pictures, clipping, coordinate systems, saved views, layer states, block attributes, and checking a drawing.
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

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
// Every object of the drawing, on all sheets.
std::vector<Id> everything(Session& s) {
  std::vector<Id> all;
  if (auto* m = dynamic_cast<MemDb*>(&s.db)) {
    all = m->orderOf("");
    for (auto& l : s.tables().layouts) { auto& o = m->orderOf(l.name); all.insert(all.end(), o.begin(), o.end()); }
  } else all = s.db.order();
  return all;
}
bool uses(const Tables& t, const Entity& e, const std::string& block, int depth = 0) {
  if (e.type != EType::Insert) return false;
  if (sameName(e.block, block)) return true;
  auto* b = depth < 16 ? t.block(e.block) : nullptr;
  return b && std::any_of(b->entities.begin(), b->entities.end(), [&](auto& q) { return uses(t, q, block, depth + 1); });
}

// ---- XREF ----
Task<> cmdXrefLine(Session& s) {
  Reply k = co_await s.askKey("Enter an option", {"?", "Bind", "Detach", "Path", "Unload", "Reload", "Overlay", "Attach"}, "Attach");
  if (k.key("Attach") || k.key("Overlay")) { s.ui({"xattach", k.key("Overlay") ? "overlay" : "", {}}); co_return; }
  Strs names;
  for (auto& [n, b] : s.tables().blocks) if (!b->path.empty() && !fromXref(b->name)) names.push_back(b->name);
  if (k.key("?")) {
    if (names.empty()) s.print("No drawings are attached.");
    for (auto& n : names) { auto* b = s.tables().block(n); s.print("\"" + n + "\"  " + b->path + (b->overlay ? "  Overlay" : "  Attach") + (b->unloaded ? "  Unloaded" : b->entities.empty() ? "  Not found" : "")); }
    co_return;
  }
  if (names.empty()) throw Fail("No drawings are attached.");
  Reply n = co_await s.askText("Enter xref name(s) or *", names.size() == 1 ? names[0] : "");
  const std::string want = n.kind == Reply::Text ? n.s : names.size() == 1 ? names[0] : "";
  if (want != "*") {
    auto* b = s.tables().block(want);
    if (!b || b->path.empty()) throw Fail("There is no attached drawing \"" + want + "\".");
    names = {b->name};
  }
  if (k.key("Reload")) { for (auto& q : names) s.ui({"xreload", q, {}}); co_return; }
  std::string path;
  if (k.key("Path")) {
    Reply p = co_await s.askText("Enter new path", s.tables().block(names[0])->path);
    if (p.kind != Reply::Text) co_return;
    path = p.s;
  }
  Tables t = s.tables();
  for (auto& q : names) {
    BlockDef b = *t.block(q);
    if (k.key("Path")) {
      b.path = path;
      t.blocks[b.name] = std::make_shared<const BlockDef>(b);
      s.ui({"xreload", q, {}});
    } else if (k.key("Unload")) {
      b.unloaded = true;
      b.entities.clear();
      t.blocks[b.name] = std::make_shared<const BlockDef>(b);
    } else if (k.key("Bind")) {
      if (b.unloaded || b.entities.empty()) { s.print("\"" + q + "\" is not loaded, so it cannot be bound."); continue; }
      const auto ids = everything(s);
      Ents es;
      for (Id i : ids) es.push_back(*s.db.get(i));
      std::vector<Entity*> ps;
      for (auto& e : es) ps.push_back(&e);
      bindDrawing(t, ps, q);
      for (std::size_t i = 0; i < ids.size(); ++i) if (!(es[i] == *s.db.get(ids[i]))) s.db.set(ids[i], es[i]);
      s.print("\"" + q + "\" is now an ordinary block.");
    } else if (k.key("Detach")) {
      for (Id i : everything(s)) if (s.db.get(i)->type == EType::Insert && sameName(s.db.get(i)->block, q)) s.db.erase(i);
      const std::string pre = lower(q) + "|";
      auto mine = [&](const std::string& n) { return lower(n).rfind(pre, 0) == 0; };
      std::erase_if(t.blocks, [&](auto& x) { return sameName(x.first, q) || mine(x.first); });
      std::erase_if(t.layers, [&](auto& x) { return mine(x.name); });
      std::erase_if(t.linetypes, [&](auto& x) { return mine(x.name); });
      std::erase_if(t.textStyles, [&](auto& x) { return mine(x.name); });
      std::erase_if(t.dimStyles, [&](auto& x) { return mine(x.name); });
      s.print("\"" + q + "\" detached.");
    }
  }
  s.db.setTables(t);
}

// ---- IMAGE: the window has already put the file's name and size aside ----
Task<> cmdImageLine(Session& s) {
  std::string file = std::exchange(s.str["imgfile"], "");
  double w = s.remembered("imgw", 0), h = s.remembered("imgh", 0);
  s.num.erase("imgw");
  s.num.erase("imgh");
  if (file.empty()) {
    Reply f = co_await s.askText("Enter image file name");
    if (f.kind != Reply::Text) co_return;
    file = f.s;
  }
  if (w <= 0 || h <= 0) {
    auto z = bitmapSize(findFile(file, s.str["folder"]));
    if (!z) throw Fail("Cannot read that picture.");
    w = z->first, h = z->second;
  }
  const double ratio = h / w;
  auto make = [file, ratio](P2 at, double width, double ang) {
    Entity e;
    e.type = EType::Image;
    e.text = file;
    P2 u = polar({}, ang, width);
    e.v = {{at}, {at + u}, {at + u.perp() * ratio}};
    return e;
  };
  Reply p = co_await s.askPoint("Specify insertion point", {}, {}, {}, "0,0");
  if (p.kind == Reply::Key) co_return;
  P2 at = p.kind == Reply::Point ? p.p : P2{};
  const double base = s.tables().ucs.angle;
  Reply k = co_await s.askDistance("Specify width of the picture", {}, at, "100", [make, at, base](P2 c, Ents& out) { out.push_back(make(at, std::max(1e-9, dist(c, at)), base)); });
  double width = k.kind == Reply::Number && k.n > 0 ? k.n : 100;
  k = co_await s.askAngle("Specify rotation angle", {}, at, "0", [make, at, width](P2 c, Ents& out) { out.push_back(make(at, width, (c - at).angle())); });
  s.add(make(at, width, s.direction(k, 0)));
}

// ---- XCLIP: show only part of a block, an attached drawing or a picture ----
Task<> cmdXclip(Session& s) {
  auto ids = co_await s.select();
  std::erase_if(ids, [&](Id i) { auto t = s.db.get(i)->type; return t != EType::Insert && t != EType::Image; });
  if (ids.empty()) throw Fail("No blocks, attached drawings or pictures were selected.");
  Reply k = co_await s.askKey("Enter clipping option", {"Delete", "generate Polyline", "New boundary"}, "New boundary");
  auto edge = [&](const Entity& e) { return e.type == EType::Image ? (e.loops.empty() ? std::vector<P2>{} : imageOutline(e)) : clipPolygon(e, s.tables()); };
  if (k.key("Delete")) {
    int n = 0;
    for (Id i : ids) { Entity e = *s.db.get(i); if (!e.loops.empty()) e.loops.clear(), s.db.set(i, e), ++n; }
    s.print(std::to_string(n) + (n == 1 ? " boundary removed." : " boundaries removed."));
    co_return;
  }
  if (k.key("generate Polyline")) {
    int n = 0;
    for (Id i : ids) if (auto q = edge(*s.db.get(i)); !q.empty()) s.add(makePolyline(q, true)), ++n;
    if (!n) s.print("Nothing there is clipped.");
    co_return;
  }
  k = co_await s.askKey("Specify clipping boundary", {"Select polyline", "Polygonal", "Rectangular"}, "Rectangular");
  std::vector<P2> poly;
  if (k.key("Select polyline")) {
    Reply r = co_await s.askEntity("Select polyline");
    if (!r.id) co_return;
    const Entity e = *s.db.get(r.id);
    if (e.type != EType::Polyline && e.type != EType::Circle && e.type != EType::Ellipse) throw Fail("That is not a polyline.");
    Box2 b = bounds(e);
    poly = flatten(e, dist(b.lo, b.hi) / 500);
    if (poly.size() > 1 && dist(poly.front(), poly.back()) < 1e-9) poly.pop_back();
  } else if (k.key("Polygonal")) {
    Reply r = co_await s.askPoint("Specify first point");
    while (r.kind == Reply::Point) {
      poly.push_back(r.p);
      r = co_await s.askPoint("Specify next point", {"Undo"}, poly.back(), [poly](P2 c, Ents& out) { auto q = poly; q.push_back(c); out.push_back(makePolyline(q, true)); });
      if (r.key("Undo") && poly.size() > 1) { poly.pop_back(); r.kind = Reply::Point; r.p = poly.back(); poly.pop_back(); }
    }
  } else {
    Reply a = co_await s.askPoint("Specify first corner");
    if (a.kind != Reply::Point) co_return;
    P2 o = a.p;
    Reply b = co_await s.askPoint("Specify opposite corner", {}, o, [o](P2 c, Ents& out) { out.push_back(makePolyline({o, {c.x, o.y}, c, {o.x, c.y}}, true)); }, "", Session::Corner);
    if (b.kind != Reply::Point) co_return;
    poly = {o, {b.p.x, o.y}, b.p, {o.x, b.p.y}};
  }
  double area2 = 0;
  for (std::size_t i = 0; i < poly.size(); ++i) area2 += poly[i].cross(poly[(i + 1) % poly.size()]);
  if (poly.size() < 3 || area2 == 0) throw Fail("The boundary has no area.");
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    std::vector<Vertex> l;
    if (e.type == EType::Image) {
      P2 a = e.p(0), u = e.p(1) - a, w = e.p(2) - a;
      const double x = u.cross(w);
      if (x == 0) continue;
      // Only the part on the picture counts.
      for (P2 p : poly) { P2 q = p - a; l.push_back({P2{std::clamp(q.cross(w) / x, 0.0, 1.0), std::clamp(u.cross(q) / x, 0.0, 1.0)}}); }
    } else {
      auto* b = s.tables().block(e.block);
      if (!b || e.sx == 0 || e.sy == 0) continue;
      const Xform back = Xform::move(b->base) * Xform::scale({}, 1 / e.sx, 1 / e.sy) * Xform::rotate({}, -e.rotation) * Xform::move(-e.p());
      for (P2 p : poly) l.push_back({back(p)});
    }
    e.loops = {l};
    s.db.set(i, e);
  }
}

// ---- layer states ----
Task<> cmdLayerstate(Session& s) {
  Reply k = co_await s.askKey("Enter an option", {"?", "Save", "Restore", "Rename", "Delete"}, "Restore");
  Tables t = s.tables();
  auto find = [&](const std::string& n) { return std::find_if(t.layerStates.begin(), t.layerStates.end(), [&](auto& q) { return sameName(q.first, n); }); };
  if (k.key("?")) {
    if (t.layerStates.empty()) s.print("No layer states are saved.");
    for (auto& [n, l] : t.layerStates) s.print("\"" + n + "\"  " + std::to_string(l.size()) + " layers");
    co_return;
  }
  Reply n = co_await s.askText("Enter layer state name", t.layerStates.size() == 1 && !k.key("Save") ? t.layerStates.begin()->first : "");
  const std::string name = n.kind == Reply::Text ? n.s : t.layerStates.size() == 1 && !k.key("Save") ? t.layerStates.begin()->first : "";
  if (name.empty()) co_return;
  auto had = find(name);
  if (k.key("Save")) {
    if (had != t.layerStates.end()) t.layerStates.erase(had);
    std::vector<LayerDef> keep;
    for (auto& l : t.layers) if (!fromXref(l.name)) keep.push_back(l);
    t.layerStates[name] = keep;
    s.print("Layer state \"" + name + "\" saved.");
  } else if (had == t.layerStates.end()) throw Fail("There is no layer state \"" + name + "\".");
  else if (k.key("Delete")) t.layerStates.erase(had);
  else if (k.key("Rename")) {
    Reply m = co_await s.askText("Enter new name");
    if (m.kind != Reply::Text) co_return;
    auto v = had->second;
    t.layerStates.erase(had);
    t.layerStates[m.s] = v;
  } else {
    for (auto& l : had->second) if (auto* q = t.layer(l.name)) { const std::string own = q->name, about = q->description; *q = l; q->name = own; q->description = about; if (!t.linetype(q->linetype)) q->linetype = "Continuous"; }
    if (auto* c = t.layer(t.current.layer)) c->frozen = false;
    s.print("Layer state \"" + had->first + "\" restored.");
  }
  s.db.setTables(t);
}

// ---- block attributes ----
// Inserts take on the fields their block has now, keeping the values they had.
int syncAttributes(Session& s, const std::string& name) {
  auto* b = s.tables().block(name);
  if (!b) return 0;
  int n = 0;
  for (Id i : everything(s)) {
    Entity e = *s.db.get(i);
    if (e.type != EType::Insert || !sameName(e.block, name)) continue;
    const Xform m = insertMatrix(e, *b);
    std::vector<Attrib> now;
    for (auto& q : b->entities) {
      if (q.type != EType::AttDef || q.attribs.empty()) continue;
      Entity w = q;
      transform(w, m);
      Attrib a{q.attribs[0].tag, q.attribs[0].value, w.p(), w.height, w.rotation, {}};
      for (auto& had : e.attribs) if (sameName(had.tag, a.tag)) a.value = had.value;
      now.push_back(a);
    }
    if (now == e.attribs) continue;
    e.attribs = now;
    s.db.set(i, e);
    ++n;
  }
  return n;
}
Task<> cmdAttsync(Session& s) {
  Reply r = co_await s.askEntity("Select a block to synchronize", {"Name"});
  std::string name;
  if (r.id) name = s.db.get(r.id)->block;
  else if (r.key("Name")) { Reply n = co_await s.askText("Enter block name"); if (n.kind == Reply::Text) name = n.s; }
  if (!s.tables().block(name)) throw Fail("No block chosen.");
  s.print(std::to_string(syncAttributes(s, name)) + " block(s) brought up to date.");
}
Task<> cmdBattman(Session& s) {
  Reply r = co_await s.askEntity("Select a block", {"Name"});
  std::string name;
  if (r.id) name = s.db.get(r.id)->block;
  else if (r.key("Name")) { Reply n = co_await s.askText("Enter block name"); if (n.kind == Reply::Text) name = n.s; }
  if (!s.tables().block(name)) throw Fail("No block chosen.");
  for (;;) {
    BlockDef b = *s.tables().block(name);
    std::vector<std::size_t> at;
    for (std::size_t i = 0; i < b.entities.size(); ++i) if (b.entities[i].type == EType::AttDef && !b.entities[i].attribs.empty()) at.push_back(i);
    if (at.empty()) throw Fail("\"" + b.name + "\" has no attributes.");
    Strs tags;
    for (auto i : at) { auto& e = b.entities[i]; tags.push_back(e.attribs[0].tag); s.print("  " + e.attribs[0].tag + "   prompt \"" + e.block + "\"   default \"" + e.attribs[0].value + "\"   height " + s.len(e.height)); }
    Reply t = co_await s.askText("Enter attribute tag to change", "done");
    if (t.kind != Reply::Text || lower(t.s) == "done") break;
    std::size_t which = at.size();
    for (std::size_t i = 0; i < tags.size(); ++i) if (sameName(tags[i], t.s)) which = i;
    if (which == at.size()) { s.print("There is no tag \"" + t.s + "\"."); continue; }
    Reply k = co_await s.askKey("Change", {"Tag", "Prompt", "Default", "Height", "move Up", "move dowN", "Remove"}, "Default");
    Entity& e = b.entities[at[which]];
    if (k.key("Remove")) b.entities.erase(b.entities.begin() + std::ptrdiff_t(at[which]));
    else if (k.key("move Up")) { if (which) std::swap(b.entities[at[which]], b.entities[at[which - 1]]); }
    else if (k.key("move dowN")) { if (which + 1 < at.size()) std::swap(b.entities[at[which]], b.entities[at[which + 1]]); }
    else if (k.key("Height")) {
      Reply h = co_await s.askDistance("Specify height", {}, {}, s.len(e.height));
      if (h.kind == Reply::Number && h.n > 0) e.height = h.n;
    } else {
      Reply v = co_await s.askText("Enter new " + lower(k.s), k.key("Tag") ? e.attribs[0].tag : k.key("Prompt") ? e.block : e.attribs[0].value);
      if (v.kind == Reply::Text) {
        if (k.key("Tag")) {
          // Values follow their field to its new name.
          const std::string was = e.attribs[0].tag;
          for (Id i : everything(s)) { Entity q = *s.db.get(i); if (q.type != EType::Insert || !sameName(q.block, name)) continue; for (auto& a : q.attribs) if (sameName(a.tag, was)) a.tag = v.s; s.db.set(i, q); }
          e.attribs[0].tag = v.s;
        } else if (k.key("Prompt")) e.block = v.s;
        else e.attribs[0].value = v.s;
      }
    }
    Tables all = s.tables();
    all.blocks[b.name] = std::make_shared<const BlockDef>(b);
    s.db.setTables(all);
    syncAttributes(s, name);
  }
}

// ---- AUDIT ----
Task<> cmdAudit(Session& s) {
  Reply k = co_await s.askKey("Fix any errors detected?", {"Yes", "No"}, "Yes");
  const bool fix = k.key("Yes");
  Tables t = s.tables();
  int found = 0;
  std::map<std::string, int> what;
  auto err = [&](const char* m) { ++found; ++what[m]; };
  auto fine = [](double v) { return std::isfinite(v) && std::fabs(v) < 1e15; };
  // One object: true when it can be kept.
  auto check = [&](Entity& e) {
    bool good = !e.v.empty() || e.type == EType::Hatch;
    for (auto& q : e.v) good &= fine(q.p.x) && fine(q.p.y) && fine(q.bulge);
    for (auto& l : e.loops) for (auto& q : l) good &= fine(q.p.x) && fine(q.p.y);
    good &= fine(e.rotation) && fine(e.height) && fine(e.radius) && fine(e.sx) && fine(e.sy);
    if (!good) { err("objects with impossible coordinates, removed"); return false; }
    if (e.type == EType::Insert && !t.block(e.block)) { err("references to blocks that are not there, removed"); return false; }
    if (e.type == EType::Line && dist(e.p(0), e.p(1)) == 0) { err("lines without length, removed"); return false; }
    if ((e.type == EType::Text || e.type == EType::MText) && e.text.empty() && e.raw.empty()) { err("empty texts, removed"); return false; }
    if (!t.layer(e.props.layer)) { err("objects on a layer that is not there, put on layer 0"); e.props.layer = "0"; }
    if (!sameName(e.props.linetype, "ByLayer") && !sameName(e.props.linetype, "ByBlock") && !t.linetype(e.props.linetype)) { err("unknown line types, set to ByLayer"); e.props.linetype = "ByLayer"; }
    if ((e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef) && !t.textStyleDef(e.style)) { err("unknown text styles, set to the first one"); e.style = t.textStyles.front().name; }
    if (e.type == EType::Dimension && std::none_of(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& d) { return sameName(d.name, e.style); })) { err("unknown dimension styles, set to the first one"); e.style = t.dimStyles.front().name; }
    return true;
  };
  for (auto& l : t.layers) if (!t.linetype(l.linetype)) { err("layers with an unknown line type, set to Continuous"); l.linetype = "Continuous"; }
  if (!t.layer(t.current.layer)) { err("the current layer was missing, now 0"); t.current.layer = "0"; }
  for (auto& [n, b] : t.blocks) {
    BlockDef d = *b;
    const int was = found;
    std::erase_if(d.entities, [&](Entity& e) { if (uses(t, e, d.name)) { err("blocks that contain themselves, cut"); return true; } return !check(e); });
    if (found != was) b = std::make_shared<const BlockDef>(std::move(d));
  }
  const auto all = everything(s);
  std::vector<std::pair<Id, std::optional<Entity>>> change;
  for (Id i : all) {
    Entity e = *s.db.get(i);
    const int was = found;
    const bool keep = check(e);
    if (found != was) change.push_back({i, keep ? std::optional<Entity>(e) : std::nullopt});
  }
  if (fix && found) {
    s.db.setTables(t);
    for (auto& [i, e] : change) { if (e) s.db.set(i, *e); else s.db.erase(i); }
  }
  s.print(std::to_string(all.size()) + " objects audited");
  for (auto& [m, n] : what) s.print("  " + std::to_string(n) + " " + m);
  s.print("Total errors found " + std::to_string(found) + ", fixed " + std::to_string(fix ? found : 0));
}

Task<> cmdLimits(Session& s) {
  Tables t = s.tables();
  Reply a = co_await s.askPoint("Specify lower left corner", {}, {}, {}, s.len(t.limLo.x) + "," + s.len(t.limLo.y));
  P2 lo = a.kind == Reply::Point ? a.p : t.limLo;
  Reply b = co_await s.askPoint("Specify upper right corner", {}, lo, [lo](P2 c, Ents& out) { out.push_back(makePolyline({lo, {c.x, lo.y}, c, {lo.x, c.y}}, true)); }, s.len(t.limHi.x) + "," + s.len(t.limHi.y));
  P2 hi = b.kind == Reply::Point ? b.p : t.limHi;
  if (hi.x <= lo.x || hi.y <= lo.y) throw Fail("Invalid limits.");
  t.limLo = lo;
  t.limHi = hi;
  s.db.setTables(t);
}

// ---- UCS ----
Task<> cmdUcs(Session& s) {
  Tables t = s.tables();
  s.print(t.ucs.plain() ? "Current UCS: *WORLD*" : "Current UCS: " + (t.ucs.name.empty() ? "*NO NAME*" : t.ucs.name) + "  origin " + s.len(t.ucs.origin.x) + "," + s.len(t.ucs.origin.y) + "  turned " + s.ang(t.ucs.angle));
  Reply r = co_await s.askPoint("Specify origin of UCS", {"NAmed", "OBject", "Previous", "World", "Z"}, {}, {}, "World");
  UcsDef u = t.ucs;
  u.name.clear();
  if (r.key("NAmed")) {
    Reply k = co_await s.askKey("Enter an option", {"Restore", "Save", "Delete", "?"}, "Restore");
    if (k.key("?")) { for (auto& q : t.ucss) s.print("\"" + q.name + "\"  origin " + formatLength(q.origin.x, 2, 4) + "," + formatLength(q.origin.y, 2, 4) + "  turned " + s.ang(q.angle)); co_return; }
    Reply n = co_await s.askText("Enter name of UCS");
    if (n.kind != Reply::Text) co_return;
    auto had = std::find_if(t.ucss.begin(), t.ucss.end(), [&](auto& q) { return sameName(q.name, n.s); });
    if (k.key("Save")) {
      u.name = n.s;
      if (had != t.ucss.end()) *had = u; else t.ucss.push_back(u);
    } else if (had == t.ucss.end()) throw Fail("Cannot find UCS \"" + n.s + "\".");
    else if (k.key("Delete")) { t.ucss.erase(had); s.db.setTables(t); co_return; }
    else u = *had;
  } else if (r.key("OBject")) {
    Reply o = co_await s.askEntity("Select object to align UCS");
    if (!o.id) co_return;
    const Entity e = *s.db.get(o.id);
    u.origin = e.p();
    if (e.type == EType::Line || e.type == EType::Polyline) {
      Entity part = e;
      if (e.type == EType::Polyline) { double best = 1e300; for (auto& q : explode(e)) if (double d = distanceTo(q, o.p); d < best) best = d, part = q; }
      Range g = range(part);
      P2 a = pointAt(part, g.lo), b = pointAt(part, g.hi);
      if (dist(b, o.p) < dist(a, o.p)) std::swap(a, b);
      u.origin = a;
      u.angle = (b - a).angle();
    } else if (e.type == EType::Image) u.angle = (e.p(1) - e.p(0)).angle();
    else if (e.type == EType::Insert || e.type == EType::Text || e.type == EType::MText || (e.type == EType::Dimension && e.dim == "Linear")) u.angle = e.rotation;
  } else if (r.key("Previous")) {
    if (!s.num.count("ucspx")) throw Fail("There is no previous UCS.");
    u.origin = {s.num["ucspx"], s.num["ucspy"]};
    u.angle = s.num["ucspa"];
  } else if (r.key("Z")) {
    Reply a = co_await s.askAngle("Specify rotation angle about Z axis", {}, {}, "90");
    u.angle = std::remainder(u.angle + (a.kind == Reply::Number ? a.n : kPi / 2), 2 * kPi);
  } else if (r.kind == Reply::Point) {
    u.origin = r.p;
    P2 o = r.p;
    Reply x = co_await s.askPoint("Specify point on X-axis", {}, o, {}, "accept");
    if (x.kind == Reply::Point && dist(x.p, o) > 1e-12) u.angle = (x.p - o).angle();
  } else u = {};
  if (std::fabs(u.angle) < 1e-14) u.angle = 0;
  s.num["ucspx"] = t.ucs.origin.x;
  s.num["ucspy"] = t.ucs.origin.y;
  s.num["ucspa"] = t.ucs.angle;
  t.ucs = u;
  s.db.setTables(t);
}
Task<> cmdPlan(Session& s) {
  Reply k = co_await s.askKey("Enter an option", {"Current ucs", "Ucs", "World"}, "Current ucs");
  double a = k.key("Current ucs") ? s.tables().ucs.angle : 0;
  if (k.key("Ucs")) {
    Reply n = co_await s.askText("Enter name of UCS");
    bool have = false;
    for (auto& u : s.tables().ucss) if (n.kind == Reply::Text && sameName(u.name, n.s)) a = u.angle, have = true;
    if (!have) throw Fail("Cannot find that UCS.");
  }
  s.num["plan"] = a;
  s.ui({"plan", "", {}});
}

// ---- VIEW ----
Task<> cmdView(Session& s) {
  Reply k = co_await s.askKey("Enter an option", {"?", "Delete", "Restore", "Save", "Window"}, "Restore");
  if (k.key("?")) {
    if (s.tables().views.empty()) s.print("No views are saved.");
    for (auto& v : s.tables().views) s.print("\"" + v.name + "\"  " + (v.space.empty() ? "Model" : v.space));
    co_return;
  }
  Reply n = co_await s.askText("Enter view name");
  if (n.kind != Reply::Text) co_return;
  if (k.key("Save")) { s.ui({"viewsave", n.s, {}}); co_return; }
  if (k.key("Window")) {
    Reply a = co_await s.askPoint("Specify first corner");
    if (a.kind != Reply::Point) co_return;
    P2 o = a.p;
    Reply b = co_await s.askPoint("Specify opposite corner", {}, o, [o](P2 c, Ents& out) { out.push_back(makePolyline({o, {c.x, o.y}, c, {o.x, c.y}}, true)); }, "", Session::Corner);
    if (b.kind == Reply::Point) s.ui({"viewsave", n.s, {o, b.p}});
    co_return;
  }
  Tables t = s.tables();
  auto had = std::find_if(t.views.begin(), t.views.end(), [&](auto& v) { return sameName(v.name, n.s); });
  if (had == t.views.end()) throw Fail("Cannot find view \"" + n.s + "\".");
  if (k.key("Restore")) { s.ui({"viewgo", had->name, {}}); co_return; }
  t.views.erase(had);
  s.db.setTables(t);
}
}  // namespace

void registerReferences(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* g, const char* h, CommandFn f, bool edits = true) { c.add({n, std::move(a), g, h, std::move(f), edits, true}); };
  add("XATTACH", {"XA"}, "Reference", "Attach another drawing", ask("xattach"), false);
  add("XREF", {"XR", "EXTERNALREFERENCES", "ER"}, "Reference", "Attached drawings and pictures", ask("xref"), false);
  add("-XREF", {"-XR"}, "Reference", "Attached drawings from the command line", cmdXrefLine);
  add("IMAGEATTACH", {"IAT", "IMAGE", "IM"}, "Reference", "Put a picture in the drawing", ask("image"), false);
  add("-IMAGE", {"-IM"}, "Reference", "Put a picture in the drawing from the command line", cmdImageLine);
  add("XCLIP", {"XC", "CLIP", "IMAGECLIP", "ICL"}, "Reference", "Show only part of a block, attached drawing or picture", cmdXclip);
  add("LAYERSTATE", {"LAS", "LMAN", "-LAYERSTATE"}, "Layers", "Save how all layers are set and go back to it", cmdLayerstate);
  add("BATTMAN", {}, "Block", "Change the attributes of a block everywhere", cmdBattman);
  add("ATTSYNC", {}, "Block", "Bring blocks up to date with their attributes", cmdAttsync);
  add("AUDIT", {}, "File", "Look for errors in the drawing and mend them", cmdAudit);
  add("RECOVER", {}, "File", "Open a damaged drawing and mend it", ask("recover"), false);
  add("LIMITS", {}, "Settings", "The size of the drawing area", cmdLimits);
  add("UCS", {}, "Settings", "Where coordinates count from and which way X runs", cmdUcs);
  add("PLAN", {}, "View", "Turn the view so X runs to the right", cmdPlan, false);
  add("VIEW", {"V"}, "View", "Saved views", ask("views"), false);
  add("-VIEW", {"-V"}, "View", "Save a view and go back to it, from the command line", cmdView);
  add("MSPACE", {"MS"}, "Layout", "Work on the model through a viewport", ask("mspace"), false);
  add("PSPACE", {"PS"}, "Layout", "Back to the sheet from a viewport", ask("pspace"), false);
}

}  // namespace ak::draft
