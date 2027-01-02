#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/note.hpp>

#include <algorithm>

namespace ak::draft {

Clipboard& Session::clipboard() {
  static Clipboard c;
  return c;
}

void adoptTables(Tables& to, const Tables& from, const std::vector<Entity>& es) {
  for (auto& e : es) {
    if (!to.layer(e.props.layer)) if (auto* l = from.layer(e.props.layer)) {
      to.layers.push_back(*l);
      if (!to.linetype(l->linetype)) if (auto* t = from.linetype(l->linetype)) to.linetypes.push_back(*t);
    }
    if (!to.linetype(e.props.linetype)) if (auto* t = from.linetype(e.props.linetype)) to.linetypes.push_back(*t);
    if (e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef)
      if (!to.textStyleDef(e.style)) if (auto* t = from.textStyleDef(e.style)) to.textStyles.push_back(*t);
    if (e.type == EType::Dimension || e.type == EType::Leader) {
      bool have = false;
      for (auto& d : to.dimStyles) have = have || sameName(d.name, e.style);
      if (!have) for (auto& d : from.dimStyles) if (sameName(d.name, e.style)) to.dimStyles.push_back(d);
    }
    if (e.type == EType::Insert && !to.block(e.block))
      if (auto* b = from.block(e.block)) {
        to.blocks[b->name] = std::make_shared<const BlockDef>(*b);
        adoptTables(to, from, b->entities);
      }
  }
}

namespace {

using Strs = std::vector<std::string>;
using Ents = std::vector<Entity>;

bool goodName(const std::string& n) { return !n.empty() && n.size() < 256 && n.find_first_of("<>/\\\":;?|=`,") == std::string::npos; }

// True when block `outer` holds `inner` at any depth.
bool holds(const Tables& t, const std::string& outer, const std::string& inner, int depth = 0) {
  if (sameName(outer, inner)) return true;
  auto* b = t.block(outer);
  if (!b || depth > 16) return false;
  for (auto& e : b->entities) if (e.type == EType::Insert && holds(t, e.block, inner, depth + 1)) return true;
  return false;
}

Task<> cmdBlock(Session& s) {
  Reply n;
  for (;;) {
    n = co_await s.askText("Enter block name", "", {"?"});
    if (n.kind == Reply::Enter) co_return;
    if (n.key("?")) {
      for (auto& [k, b] : s.tables().blocks) if (k.empty() || k[0] != '*') s.print("\"" + k + "\"  " + std::to_string(b->entities.size()) + " objects");
      continue;
    }
    if (!goodName(n.s)) { s.print("Invalid block name."); continue; }
    if (s.tables().block(n.s)) {
      Reply k = co_await s.askKey("Block \"" + n.s + "\" already exists. Redefine it?", {"Yes", "No"}, "No");
      if (!k.key("Yes")) continue;
    }
    break;
  }
  std::string name = s.tables().block(n.s) ? s.tables().block(n.s)->name : n.s;
  Reply p = co_await s.askPoint("Specify insertion base point", {}, {}, {}, "0,0");
  P2 base = p.kind == Reply::Point ? p.p : P2{};
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  BlockDef b;
  b.name = name;
  b.base = base;
  for (Id i : ids) {
    Entity e = *s.db.get(i);
    if (e.type == EType::Insert && holds(s.tables(), e.block, name)) throw Fail("Block " + name + " references itself.");
    e.group.clear();
    e.sources.clear();
    b.entities.push_back(e);
  }
  Reply k = co_await s.askKey("Selected objects", {"Retain", "Convert to block", "Delete"}, "Convert to block");
  Tables t = s.tables();
  t.blocks[name] = std::make_shared<const BlockDef>(b);
  s.db.setTables(t);
  if (!k.key("Retain")) for (Id i : ids) s.db.erase(i);
  if (k.key("Convert to block")) {
    Entity e;
    e.type = EType::Insert;
    e.v = {{base}};
    e.block = name;
    for (auto& q : b.entities) if (q.type == EType::AttDef && !q.attribs.empty()) e.attribs.push_back({q.attribs[0].tag, q.attribs[0].value, q.p(), q.height, q.rotation, {}});
    s.add(e);
  }
  s.print("Block \"" + name + "\" defined with " + std::to_string(b.entities.size()) + (b.entities.size() == 1 ? " object." : " objects."));
}

Task<> cmdInsert(Session& s) {
  std::string last = s.str.count("insname") ? s.str["insname"] : "";
  Reply n;
  for (;;) {
    n = co_await s.askText("Enter block name", last, {"?"});
    if (n.key("?")) { for (auto& [k, b] : s.tables().blocks) if (k.empty() || k[0] != '*') s.print("\"" + k + "\""); continue; }
    if (n.kind == Reply::Enter && last.empty()) co_return;
    if (n.kind == Reply::Enter) n.s = last;
    if (!s.tables().block(n.s)) { s.print("\"" + n.s + "\" is not a block in this drawing."); continue; }
    break;
  }
  const std::string name = s.tables().block(n.s)->name;
  s.str["insname"] = name;
  Entity e;
  e.type = EType::Insert;
  e.block = name;
  // An attached drawing in other units comes in at its real size, whatever scale is typed.
  const std::string& drawn = s.tables().block(name)->units;
  const double unit = unitsApart(drawn, s.tables().insunits);
  if (unit != 1) s.print("\"" + name + "\" is drawn in " + lower(drawn) + ": scaled by " + formatLength(unit, 2, 6) + " to fit " + lower(s.tables().insunits) + ".");
  e.sx = e.sy = unit;
  const double base = s.tables().ucs.angle;
  e.rotation = base;
  bool askScale = true, askRot = true;
  const Tables* t = &s.tables();
  Reply p;
  for (;;) {
    p = co_await s.askPoint("Specify insertion point", {"Scale", "X", "Y", "Rotate"}, {}, [e, t](P2 c, Ents& out) { Entity k = e; k.v = {{c}}; out.push_back(k); });
    if (p.key("Rotate")) { Reply k = co_await s.askAngle("Specify rotation angle", {}, {}, s.ang(e.rotation - base)); e.rotation = s.direction(k, e.rotation - base); askRot = false; continue; }
    if (p.kind == Reply::Key) {
      Reply k = co_await s.askDistance(p.key("Scale") ? "Specify scale factor for XYZ axes" : p.key("X") ? "Specify X scale factor" : "Specify Y scale factor", {}, {}, "1");
      double f = (k.kind == Reply::Number && k.n != 0 ? k.n : 1) * unit;
      if (!p.key("Y")) e.sx = f;
      if (!p.key("X")) e.sy = f;
      askScale = false;
      continue;
    }
    break;
  }
  if (p.kind != Reply::Point) co_return;
  P2 at = p.p;
  e.v = {{at}};
  if (askScale) {
    Reply k = co_await s.askDistance("Enter X scale factor, specify opposite corner", {}, at, "1", [e](P2, Ents& out) { out.push_back(e); });
    if (k.kind == Reply::Number && k.n != 0) e.sx = k.n * unit;
    k = co_await s.askDistance("Enter Y scale factor", {}, at, "use X scale factor", [e](P2, Ents& out) { out.push_back(e); });
    e.sy = k.kind == Reply::Number && k.n != 0 ? k.n * unit : e.sx;
  }
  if (askRot) {
    Reply k = co_await s.askAngle("Specify rotation angle", {}, at, "0", [e, at](P2 c, Ents& out) { Entity q = e; q.rotation = (c - at).angle(); out.push_back(q); });
    e.rotation = s.direction(k, 0);
  }
  auto* b = s.tables().block(name);
  Xform m = Xform::move(at) * Xform::rotate({}, e.rotation) * Xform::scale({}, e.sx, e.sy) * Xform::move(-b->base);
  std::vector<Entity> defs;
  for (auto& q : b->entities) if (q.type == EType::AttDef && !q.attribs.empty()) defs.push_back(q);
  if (!defs.empty()) s.print("Enter attribute values");
  for (auto& d : defs) {
    Entity q = d;
    transform(q, m);
    Reply k = co_await s.askText(d.block.empty() ? d.attribs[0].tag : d.block, d.attribs[0].value);
    e.attribs.push_back({d.attribs[0].tag, k.kind == Reply::Text ? k.s : d.attribs[0].value, q.p(), q.height, q.rotation, {}});
  }
  s.add(e);
}

Task<> cmdAttdef(Session& s) {
  Reply t = co_await s.askText("Enter attribute tag name");
  if (t.kind != Reply::Text) co_return;
  std::string tag = t.s;
  std::replace(tag.begin(), tag.end(), ' ', '_');
  std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  Reply p = co_await s.askText("Enter attribute prompt", tag);
  Reply d = co_await s.askText("Enter default attribute value");
  Reply at = co_await s.askPoint("Specify start point of text");
  if (at.kind != Reply::Point) co_return;
  Reply h = co_await s.askDistance("Specify height", {}, at.p, s.len(s.tables().textHeight));
  Reply r = co_await s.askAngle("Specify rotation angle of text", {}, at.p, "0");
  Entity e;
  e.type = EType::AttDef;
  e.v = {{at.p}};
  e.attribs = {{tag, d.kind == Reply::Text ? d.s : "", at.p, 0, 0, {}}};
  e.block = p.kind == Reply::Text ? p.s : tag;
  e.height = h.kind == Reply::Number && h.n > 0 ? h.n : s.tables().textHeight;
  e.rotation = s.direction(r, 0);
  e.style = s.tables().textStyle;
  s.add(e);
}

Task<> cmdAttedit(Session& s) {
  Reply r = s.picked();
  if (!r) r = co_await s.askEntity("Select block reference");
  if (!r.id) co_return;
  Id id = r.id;
  Entity e = *s.db.get(id);
  if (e.type != EType::Insert || e.attribs.empty()) throw Fail("That block has no editable attributes.");
  for (auto& a : e.attribs) {
    Reply k = co_await s.askText(a.tag, a.field.empty() ? a.value : a.field);
    if (k.kind == Reply::Text) a.value = k.s;
  }
  s.db.set(id, e);
}

// Edit a block's contents in the drawing: the parts come out, BCLOSE or REFCLOSE puts them back.
Task<> cmdRefedit(Session& s) {
  if (s.tables().open) throw Fail("A block is already open for editing. Save or discard its changes first (REFCLOSE).");
  Reply r = s.picked();
  if (!r) r = co_await s.askEntity("Select reference");
  if (!r.id) co_return;
  const Entity e = *s.db.get(r.id);
  if (e.type != EType::Insert) throw Fail("Object selected is not a block.");
  if (!s.db.editable(r.id)) throw Fail("That block is on a locked layer.");
  if (std::fabs(std::fabs(e.sx) - std::fabs(e.sy)) > 1e-9 * std::fabs(e.sx)) throw Fail("Only evenly scaled references can be edited in place.");
  auto* b = s.tables().block(e.block);
  if (!b) co_return;
  Xform m = Xform::move(e.p()) * Xform::rotate({}, e.rotation) * Xform::scale({}, e.sx, e.sy) * Xform::move(-b->base);
  const std::vector<Entity> parts = b->entities;
  for (auto q : parts) {
    transform(q, m);
    q.group = kOpenBlock;
    s.add(q, false);
  }
  Tables t = s.tables();
  t.open = {b->name, r.id, e.p(), e.rotation, e.sx, e.sy};
  s.db.setTables(t);
  s.print("Editing block \"" + t.open.name + "\". What you draw now joins it. Save changes or Discard changes (REFCLOSE) when done.");
}
Task<> cmdRefset(Session& s) {
  if (!s.tables().open) throw Fail("No block is open for editing.");
  Reply k = co_await s.askKey("Transfer objects between the working set and the drawing", {"Add", "Remove"}, "Add");
  const auto found8 = co_await s.select();   // apart from the loop: GCC drops it otherwise
  for (Id i : found8) { Entity e = *s.db.get(i); e.group = k.key("Add") ? kOpenBlock : ""; s.db.set(i, e); }
}
void storeEdited(Session& s) {
  auto b = openBlock(s.db);
  if (!b) return;
  Tables t = s.tables();
  const std::string name = b->name;
  if (b->entities.empty()) throw Fail("Nothing is left in block \"" + name + "\". Undo, or discard the changes.");
  if (std::any_of(b->entities.begin(), b->entities.end(), [&](const Entity& e) { return e.type == EType::Insert && holds(t, e.block, name); })) throw Fail("The block would contain itself.");
  t.blocks[name] = std::make_shared<const BlockDef>(*b);
  s.db.setTables(t);
  // Every insert is drawn anew.
  for (Id i : std::vector<Id>(s.db.order())) if (s.db.get(i)->type == EType::Insert) s.db.set(i, *s.db.get(i));
  s.print("Block \"" + name + "\" saved.");
}
Task<> cmdBsave(Session& s) {
  if (!s.tables().open) throw Fail("No block is open for editing.");
  storeEdited(s);
  co_return;
}
Task<> cmdRefclose(Session& s) {
  if (!s.tables().open) throw Fail("No block is open for editing.");
  Reply k = co_await s.askKey("Enter option", {"Save", "Discard"}, "Save");
  if (!k.key("Discard")) storeEdited(s);
  else s.print("Changes to block \"" + s.tables().open.name + "\" discarded.");
  std::vector<Id> parts;
  for (Id i : s.db.order()) if (s.db.get(i)->group == kOpenBlock) parts.push_back(i);
  for (Id i : parts) s.db.erase(i);
  Tables t = s.tables();
  t.open = {};
  s.db.setTables(t);
}

Task<> cmdBase(Session& s) {
  Reply n = co_await s.askEntity("Select block reference to change its base point");
  if (!n.id) co_return;
  const Entity e = *s.db.get(n.id);
  if (e.type != EType::Insert) throw Fail("Object selected is not a block.");
  Reply p = co_await s.askPoint("Specify new base point", {}, e.p());
  if (p.kind != Reply::Point) co_return;
  Tables t = s.tables();
  BlockDef b = *t.block(e.block);
  // Inserts move so nothing changes place.
  Xform inv = Xform::move(b.base) * Xform::scale({}, 1 / e.sx, 1 / e.sy) * Xform::rotate({}, -e.rotation) * Xform::move(-e.p());
  P2 nb = inv(p.p), old = b.base;
  b.base = nb;
  t.blocks[b.name] = std::make_shared<const BlockDef>(b);
  s.db.setTables(t);
  auto shift = [&](Entity& q) {
    if (q.type != EType::Insert || !sameName(q.block, b.name)) return false;
    q.v[0].p = q.p() + (Xform::rotate({}, q.rotation) * Xform::scale({}, q.sx, q.sy))(nb - old);
    return true;
  };
  // References inside other blocks too.
  bool nested = false;
  for (auto& [k, d] : t.blocks) {
    BlockDef c = *d;
    bool any = false;
    for (auto& q : c.entities) any |= shift(q);
    if (any) { d = std::make_shared<const BlockDef>(c); nested = true; }
  }
  if (nested) s.db.setTables(t);
  for (Id i : std::vector<Id>(s.db.order())) {
    Entity q = *s.db.get(i);
    if (shift(q)) s.db.set(i, q);
  }
}

Task<> cmdBcount(Session& s) {
  auto ids = co_await s.select("Select objects or <all>");
  std::map<std::string, int> n;
  auto count = [&](Id i) { auto* e = s.db.get(i); if (e->type == EType::Insert) ++n[e->block]; };
  if (ids.empty()) for (Id i : s.db.order()) count(i);
  else for (Id i : ids) count(i);
  if (n.empty()) s.print("No blocks found.");
  for (auto& [k, c] : n) s.print(k + " ....... " + std::to_string(c));
}
Task<> cmdBurst(Session& s) {
  const auto found9 = co_await s.select();   // apart from the loop: GCC drops it otherwise
  for (Id i : found9) {
    const Entity e = *s.db.get(i);
    if (e.type != EType::Insert) continue;
    auto parts = expand(e, s.tables());
    s.db.erase(i);
    for (auto& p : parts) s.add(p, false);
  }
}
Task<> cmdNcopy(Session& s) {
  Reply r = co_await s.askEntity("Select nested objects to copy");
  if (!r.id) co_return;
  const Entity e = *s.db.get(r.id);
  std::optional<Entity> pick;
  if (e.type != EType::Insert) pick = e;
  else { double d = 1e300; for (auto& q : expand(e, s.tables())) if (distanceTo(q, r.p) < d) d = distanceTo(q, r.p), pick = q; }
  if (!pick) co_return;
  Reply a = co_await s.askPoint("Specify base point", {}, {}, {}, "same place");
  if (a.kind != Reply::Point) { s.add(*pick, false); co_return; }
  P2 o = a.p;
  Entity g = *pick;
  Reply b = co_await s.askPoint("Specify second point", {}, o, [g, o](P2 c, Ents& out) { Entity k = g; transform(k, Xform::move(c - o)); out.push_back(k); });
  if (b.kind == Reply::Point) transform(g, Xform::move(b.p - o));
  s.add(g, false);
}

Task<> cmdGroup(Session& s) {
  Reply n;
  auto ids = co_await s.select("Select objects");
  if (ids.empty()) co_return;
  int k = 1;
  std::set<std::string> have;
  for (Id i : s.db.order()) have.insert(s.db.get(i)->group);
  while (have.count("*A" + std::to_string(k))) ++k;
  n = co_await s.askText("Enter a group name", "unnamed");
  std::string name = n.kind == Reply::Text ? n.s : "*A" + std::to_string(k);
  if (have.count(name)) throw Fail("Group \"" + name + "\" already exists.");
  for (Id i : ids) { Entity e = *s.db.get(i); e.group = name; s.db.set(i, e); }
  s.print(n.kind == Reply::Text ? "Group \"" + name + "\" has been created." : "Unnamed group has been created.");
}
Task<> cmdUngroup(Session& s) {
  auto ids = co_await s.select("Select group");
  std::set<std::string> g;
  for (Id i : ids) if (!s.db.get(i)->group.empty()) g.insert(s.db.get(i)->group);
  for (Id i : std::vector<Id>(s.db.order())) if (g.count(s.db.get(i)->group)) { Entity e = *s.db.get(i); e.group.clear(); s.db.set(i, e); }
  s.print(g.empty() ? "Object is not a group member." : std::to_string(g.size()) + (g.size() == 1 ? " group exploded." : " groups exploded."));
}

// ---- clipboard
void toClip(Session& s, const std::vector<Id>& ids, std::optional<P2> base) {
  auto& c = Session::clipboard();
  c = {};
  Box2 b;
  for (Id i : ids) {
    c.entities.push_back(*s.db.get(i));
    c.entities.back().group.clear();
    if (s.db.get(i)->type != EType::XLine && s.db.get(i)->type != EType::Ray) b.add(s.db.box(i));
  }
  c.tables.layers.clear();
  adoptTables(c.tables, s.tables(), c.entities);
  c.base = base ? *base : b.valid() ? b.lo : P2{};
}
Task<> cmdCopyclip(Session& s) {
  auto ids = co_await s.select();
  if (!ids.empty()) toClip(s, ids, {});
  s.selection = std::set<Id>(ids.begin(), ids.end());
}
Task<> cmdCutclip(Session& s) {
  auto ids = co_await s.select();
  if (ids.empty()) co_return;
  toClip(s, ids, {});
  for (Id i : ids) s.db.erase(i);
}
Task<> cmdCopybase(Session& s) {
  Reply p = co_await s.askPoint("Specify base point");
  if (p.kind != Reply::Point) co_return;
  P2 b = p.p;
  auto ids = co_await s.select();
  if (!ids.empty()) toClip(s, ids, b);
}
Task<> paste(Session& s, int how) {
  const auto& c = Session::clipboard();
  if (c.entities.empty()) throw Fail("Nothing to paste.");
  P2 b = c.base;
  Ents g = c.entities;
  if (g.size() > 3000) g.resize(3000);
  P2 at = b;
  if (how != 1) {
    Reply p = co_await s.askPoint("Specify insertion point", {}, {}, [g, b](P2 q, Ents& out) { for (auto e : g) transform(e, Xform::move(q - b)), out.push_back(e); });
    if (p.kind != Reply::Point) co_return;
    at = p.p;
  }
  Tables t = s.tables();
  adoptTables(t, c.tables, c.entities);
  if (how == 2) {
    int n = 1;
    while (t.block("A$C" + std::to_string(n))) ++n;
    BlockDef d;
    d.name = "A$C" + std::to_string(n);
    d.base = b;
    d.entities = c.entities;
    for (auto& e : d.entities) e.sources.clear();
    t.blocks[d.name] = std::make_shared<const BlockDef>(d);
    s.db.setTables(t);
    Entity e;
    e.type = EType::Insert;
    e.v = {{at}};
    e.block = d.name;
    s.add(e);
    co_return;
  }
  s.db.setTables(t);
  std::vector<Id> made;
  for (auto e : c.entities) transform(e, Xform::move(at - b)), made.push_back(s.add(e, false));
}
Task<> cmdPasteclip(Session& s) { co_await paste(s, 0); }
Task<> cmdPasteorig(Session& s) { co_await paste(s, 1); }
Task<> cmdPasteblock(Session& s) { co_await paste(s, 2); }

}  // namespace

void registerBlocks(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f) { c.add({n, std::move(a), "Block", h, std::move(f), true, true}); };
  add("BLOCK", {"B", "-BLOCK", "-B", "BMAKE"}, "Make a block from objects", cmdBlock);
  add("INSERT", {"I", "-INSERT", "-I"}, "Place a block", cmdInsert);
  add("ATTDEF", {"ATT", "-ATTDEF"}, "Text field for a block", cmdAttdef);
  add("ATTEDIT", {"ATE", "EATTEDIT", "ATTIPEDIT"}, "Change the text fields of a block", cmdAttedit);
  add("REFEDIT", {"BEDIT", "BE"}, "Edit a block's contents in place", cmdRefedit);
  add("REFSET", {}, "Add objects to the block being edited, or take them out", cmdRefset);
  add("BSAVE", {"BS"}, "Save the block being edited and go on", cmdBsave);
  add("REFCLOSE", {"BCLOSE", "BC"}, "Finish editing a block", cmdRefclose);
  add("CHANGEBASE", {}, "Move a block's base point without moving the block", cmdBase);
  add("BCOUNT", {}, "Count blocks", cmdBcount);
  add("BURST", {}, "Explode blocks and keep their text", cmdBurst);
  add("NCOPY", {}, "Copy one object out of a block", cmdNcopy);
  add("GROUP", {"G"}, "Objects that select together", cmdGroup);
  add("UNGROUP", {}, "Undo a group", cmdUngroup);
  add("COPYCLIP", {}, "Copy to the clipboard", cmdCopyclip);
  add("CUTCLIP", {}, "Cut to the clipboard", cmdCutclip);
  add("COPYBASE", {}, "Copy to the clipboard with a base point", cmdCopybase);
  add("PASTECLIP", {}, "Paste", cmdPasteclip);
  add("PASTEORIG", {}, "Paste at the same coordinates", cmdPasteorig);
  add("PASTEBLOCK", {}, "Paste as one block", cmdPasteblock);
}

}  // namespace ak::draft
