#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>

#include <algorithm>

namespace ak::draft {

namespace {

using Strs = std::vector<std::string>;

bool wild(const std::string& pat, const std::string& s, std::size_t p = 0, std::size_t i = 0) {
  if (p == pat.size()) return i == s.size();
  if (pat[p] == '*') {
    for (std::size_t k = i; k <= s.size(); ++k) if (wild(pat, s, p + 1, k)) return true;
    return false;
  }
  return i < s.size() && (pat[p] == '?' || pat[p] == s[i]) && wild(pat, s, p + 1, i + 1);
}
std::vector<std::string> matching(const Tables& t, const std::string& list) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : list + ",") {
    if (c != ',') { cur += c; continue; }
    for (auto& l : t.layers) if (wild(lower(cur), lower(l.name))) out.push_back(l.name);
    cur.clear();
  }
  return out;
}
bool goodName(const std::string& n) { return !n.empty() && n.size() < 256 && n.find_first_of("<>/\\\":;?*|=`") == std::string::npos; }

// -LAYER, the typed form. The Layer Properties window does the rest.
Task<> cmdLayerLine(Session& s) {
  s.print("Current layer:  \"" + s.tables().current.layer + "\"");
  for (;;) {
    Reply r = co_await s.askKey("Enter an option", {"Make", "Set", "New", "Rename", "ON", "OFF", "Color", "Ltype", "LWeight", "Plot", "Freeze", "Thaw", "LOck", "Unlock", "?"}, "exit");
    if (r.key("exit")) co_return;
    if (r.key("?")) {
      for (auto& l : s.tables().layers)
        s.print("\"" + l.name + "\"  " + (l.on ? "on" : "off") + (l.frozen ? ", frozen" : "") + (l.locked ? ", locked" : "") + "  color " + colorName({l.name, l.color, l.trueColor, "", 1, 0}) + "  " + l.linetype);
      continue;
    }
    Reply n;
    if (r.key("Color")) {
      n = co_await s.askText("New color");
      Props p;
      if (n.kind != Reply::Text || !parseColor(n.s, p.color, p.trueColor) || p.color == kByLayer || p.color == kByBlock) { s.print("Invalid color."); continue; }
      Reply l = co_await s.askText("Enter name list of layer(s)", s.tables().current.layer);
      Tables t = s.tables();
      for (auto& k : matching(t, l.kind == Reply::Text ? l.s : t.current.layer)) t.layer(k)->color = p.color, t.layer(k)->trueColor = p.trueColor;
      s.db.setTables(t);
      continue;
    }
    if (r.key("Ltype")) {
      n = co_await s.askText("Enter loaded linetype name", "Continuous");
      std::string lt = n.kind == Reply::Text ? n.s : "Continuous";
      Tables t = s.tables();
      if (!t.linetype(lt)) {
        bool found = false;
        for (auto& k : standardLinetypes(!sameName(t.insunits, "Inches"))) if (sameName(k.name, lt)) t.linetypes.push_back(k), found = true;
        if (!found) { s.print("Linetype \"" + lt + "\" not found."); continue; }
      }
      Reply l = co_await s.askText("Enter name list of layer(s)", t.current.layer);
      for (auto& k : matching(t, l.kind == Reply::Text ? l.s : t.current.layer)) t.layer(k)->linetype = t.linetype(lt)->name;
      s.db.setTables(t);
      continue;
    }
    if (r.key("LWeight")) {
      Reply w = co_await s.askNumber("Enter lineweight (0.0mm - 2.11mm)");
      if (w.kind != Reply::Number || w.n < 0 || w.n > 2.11) { s.print("Invalid lineweight."); continue; }
      Reply l = co_await s.askText("Enter name list of layer(s)", s.tables().current.layer);
      Tables t = s.tables();
      for (auto& k : matching(t, l.kind == Reply::Text ? l.s : t.current.layer)) t.layer(k)->lineweight = int(std::lround(w.n * 100));
      s.db.setTables(t);
      continue;
    }
    if (r.key("Rename")) {
      Reply a = co_await s.askText("Enter old layer name");
      Reply b = co_await s.askText("Enter new layer name");
      Tables t = s.tables();
      if (!t.layer(a.s) || a.s == "0" || !goodName(b.s) || t.layer(b.s)) { s.print("Cannot rename that layer."); continue; }
      std::string old = t.layer(a.s)->name;
      t.layer(old)->name = b.s;
      if (sameName(t.current.layer, old)) t.current.layer = b.s;
      s.db.setTables(t);
      for (Id i : std::vector<Id>(s.db.order())) if (sameName(s.db.get(i)->props.layer, old)) { Entity e = *s.db.get(i); e.props.layer = b.s; s.db.set(i, e); }
      continue;
    }
    n = co_await s.askText(r.key("Make") || r.key("Set") ? "Enter layer name" : "Enter name list of layer(s)", r.key("Make") || r.key("Set") ? s.tables().current.layer : "");
    if (n.kind != Reply::Text) continue;
    Tables t = s.tables();
    if (r.key("Make") || r.key("New")) {
      std::string cur;
      for (char c : n.s + ",") {
        if (c != ',') { cur += c; continue; }
        if (!goodName(cur)) s.print("Invalid layer name.");
        else if (!t.layer(cur)) { LayerDef l; l.name = cur; t.layers.push_back(l); }
        if (r.key("Make") && t.layer(cur)) t.current.layer = t.layer(cur)->name;
        cur.clear();
      }
    } else if (r.key("Set")) {
      if (!t.layer(n.s)) { s.print("Cannot find layer " + n.s + "."); continue; }
      if (t.layer(n.s)->frozen) { s.print("Cannot set a frozen layer current."); continue; }
      t.current.layer = t.layer(n.s)->name;
    } else {
      auto m = matching(t, n.s);
      if (m.empty()) { s.print("No matching layer names found."); continue; }
      for (auto& k : m) {
        auto& l = *t.layer(k);
        if (r.key("ON")) l.on = true;
        else if (r.key("OFF")) l.on = false;
        else if (r.key("Thaw")) l.frozen = false;
        else if (r.key("LOck")) l.locked = true;
        else if (r.key("Unlock")) l.locked = false;
        else if (r.key("Plot")) l.plot = !l.plot;
        else if (r.key("Freeze")) {
          if (sameName(k, t.current.layer)) s.print("Cannot freeze layer \"" + k + "\". It is the CURRENT layer.");
          else l.frozen = true;
        }
      }
    }
    s.db.setTables(t);
  }
}

// Layers saved by LAYISO, for LAYUNISO.
std::vector<LayerDef>& saved(Session&) {
  static std::vector<LayerDef> v;
  return v;
}

Task<> layerPick(Session& s, std::string prompt, std::function<void(LayerDef&, Tables&)> f, std::string done, bool currentToo) {
  std::vector<std::vector<LayerDef>> undo;
  for (;;) {
    Reply r = co_await s.askEntity(prompt, {"Undo"});
    if (r.kind == Reply::Enter) co_return;
    if (r.key("Undo")) {
      if (undo.empty()) continue;
      Tables t = s.tables();
      t.layers = undo.back();
      undo.pop_back();
      s.db.setTables(t);
      continue;
    }
    if (!r.id) continue;
    Tables t = s.tables();
    auto* l = t.layer(s.db.get(r.id)->props.layer);
    if (!l) continue;
    if (sameName(l->name, t.current.layer) && !currentToo) { s.print("Cannot freeze layer \"" + l->name + "\". It is the CURRENT layer."); continue; }
    undo.push_back(t.layers);
    f(*l, t);
    s.print("Layer \"" + l->name + "\" has been " + done + ".");
    s.db.setTables(t);
  }
}
Task<> cmdLayoff(Session& s) { co_await layerPick(s, "Select an object on the layer to be turned off", [](LayerDef& l, Tables&) { l.on = false; }, "turned off", true); }
Task<> cmdLayfrz(Session& s) { co_await layerPick(s, "Select an object on the layer to be frozen", [](LayerDef& l, Tables&) { l.frozen = true; }, "frozen", false); }
Task<> cmdLaylck(Session& s) {
  Reply r = co_await s.askEntity("Select an object on the layer to be locked");
  if (!r.id) co_return;
  Tables t = s.tables();
  if (auto* l = t.layer(s.db.get(r.id)->props.layer)) l->locked = true, s.print("Layer \"" + l->name + "\" has been locked.");
  s.db.setTables(t);
}
Task<> cmdLayulk(Session& s) {
  Reply r = co_await s.askEntity("Select an object on the layer to be unlocked");
  if (!r.id) co_return;
  Tables t = s.tables();
  if (auto* l = t.layer(s.db.get(r.id)->props.layer)) l->locked = false, s.print("Layer \"" + l->name + "\" has been unlocked.");
  s.db.setTables(t);
}
Task<> cmdLayon(Session& s) {
  Tables t = s.tables();
  for (auto& l : t.layers) l.on = true;
  s.db.setTables(t);
  s.print("All layers have been turned on.");
  co_return;
}
Task<> cmdLaythw(Session& s) {
  Tables t = s.tables();
  for (auto& l : t.layers) l.frozen = false;
  s.db.setTables(t);
  s.print("All layers have been thawed.");
  co_return;
}
Task<> cmdLayiso(Session& s) {
  auto ids = co_await s.select("Select objects on the layer(s) to be isolated");
  if (ids.empty()) co_return;
  std::set<std::string> keep;
  for (Id i : ids) keep.insert(lower(s.db.get(i)->props.layer));
  Tables t = s.tables();
  saved(s) = t.layers;
  std::string first;
  for (auto& l : t.layers) {
    if (keep.count(lower(l.name))) { l.on = true; if (first.empty()) first = l.name; }
    else l.on = false;
  }
  if (!keep.count(lower(t.current.layer))) t.current.layer = first;
  s.db.setTables(t);
  s.print(keep.size() == 1 ? "Layer \"" + first + "\" has been isolated." : std::to_string(keep.size()) + " layers have been isolated.");
}
Task<> cmdLayuniso(Session& s) {
  if (saved(s).empty()) throw Fail("Use LAYISO first.");
  Tables t = s.tables();
  for (auto& l : t.layers) for (auto& o : saved(s)) if (sameName(l.name, o.name)) l.on = o.on, l.frozen = o.frozen, l.locked = o.locked;
  saved(s).clear();
  s.db.setTables(t);
  s.print("Layers isolated by LAYISO command have been restored.");
  co_return;
}
Task<> cmdLaymcur(Session& s) {
  Reply r = co_await s.askEntity("Select object whose layer will become current");
  if (!r.id) co_return;
  Tables t = s.tables();
  if (auto* l = t.layer(s.db.get(r.id)->props.layer)) t.current.layer = l->name, s.print(l->name + " is now the current layer.");
  s.db.setTables(t);
}
Task<> cmdLaycur(Session& s) {
  auto ids = co_await s.select("Select objects to be changed to the current layer");
  for (Id i : ids) { Entity e = *s.db.get(i); e.props.layer = s.tables().current.layer; s.db.set(i, e); }
  if (!ids.empty()) s.print(std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " changed to layer \"" + s.tables().current.layer + "\" (the current layer).");
}
Task<> cmdLaymch(Session& s) {
  auto ids = co_await s.select("Select objects to be changed");
  if (ids.empty()) co_return;
  Reply r = co_await s.askEntity("Select object on destination layer", {"Name"});
  std::string to;
  if (r.key("Name")) {
    Reply n = co_await s.askText("Enter layer name");
    if (!s.tables().layer(n.s)) throw Fail("Cannot find layer " + n.s + ".");
    to = s.tables().layer(n.s)->name;
  } else if (r.id) to = s.db.get(r.id)->props.layer;
  else co_return;
  for (Id i : ids) { Entity e = *s.db.get(i); e.props.layer = to; s.db.set(i, e); }
  s.print(std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " changed to layer \"" + to + "\".");
}
// Blocks hold objects on layers too.
void retarget(Tables& t, const std::string& from, const std::string& to, bool drop) {
  for (auto& [n, b] : t.blocks) {
    if (std::none_of(b->entities.begin(), b->entities.end(), [&](const Entity& e) { return sameName(e.props.layer, from); })) continue;
    BlockDef c = *b;
    if (drop) std::erase_if(c.entities, [&](const Entity& e) { return sameName(e.props.layer, from); });
    else for (auto& e : c.entities) if (sameName(e.props.layer, from)) e.props.layer = to;
    b = std::make_shared<const BlockDef>(std::move(c));
  }
}
Task<> cmdLaymrg(Session& s) {
  Reply a = co_await s.askEntity("Select object on layer to merge", {"Name"});
  std::string from, to;
  if (a.key("Name")) { Reply n = co_await s.askText("Enter layer name"); from = n.s; }
  else if (a.id) from = s.db.get(a.id)->props.layer;
  else co_return;
  Reply b = co_await s.askEntity("Select object on target layer", {"Name"});
  if (b.key("Name")) { Reply n = co_await s.askText("Enter layer name"); to = n.s; }
  else if (b.id) to = s.db.get(b.id)->props.layer;
  else co_return;
  Tables t = s.tables();
  if (!t.layer(from) || !t.layer(to) || sameName(from, to) || from == "0") throw Fail("Those layers cannot be merged.");
  Reply k = co_await s.askKey("Do you wish to merge layer \"" + from + "\" into \"" + to + "\"?", {"Yes", "No"}, "No");
  if (!k.key("Yes")) co_return;
  to = t.layer(to)->name;
  for (Id i : std::vector<Id>(s.db.order())) if (sameName(s.db.get(i)->props.layer, from)) { Entity e = *s.db.get(i); e.props.layer = to; s.db.set(i, e); }
  retarget(t, from, to, false);
  std::erase_if(t.layers, [&](const LayerDef& l) { return sameName(l.name, from); });
  if (sameName(t.current.layer, from)) t.current.layer = to;
  s.db.setTables(t);
  s.print("Deleting layer \"" + from + "\". 1 layer deleted.");
}
Task<> cmdLaydel(Session& s) {
  Reply a = co_await s.askEntity("Select object on layer to delete", {"Name"});
  std::string name;
  if (a.key("Name")) { Reply n = co_await s.askText("Enter layer name"); name = n.s; }
  else if (a.id) name = s.db.get(a.id)->props.layer;
  else co_return;
  Tables t = s.tables();
  if (!t.layer(name) || name == "0" || sameName(name, t.current.layer)) throw Fail("Layer 0 and the current layer cannot be deleted.");
  int n = 0;
  for (Id i : s.db.order()) if (sameName(s.db.get(i)->props.layer, name)) ++n;
  Reply k = co_await s.askKey("Do you wish to delete layer \"" + name + "\" and the " + std::to_string(n) + " object(s) on it?", {"Yes", "No"}, "No");
  if (!k.key("Yes")) co_return;
  for (Id i : std::vector<Id>(s.db.order())) if (sameName(s.db.get(i)->props.layer, name)) s.db.erase(i);
  retarget(t, name, "", true);
  std::erase_if(t.layers, [&](const LayerDef& l) { return sameName(l.name, name); });
  s.db.setTables(t);
  s.print("Deleting layer \"" + name + "\". 1 layer deleted.");
}

Task<> cmdPurge(Session& s) {
  Reply k = co_await s.askKey("Enter type of unused objects to purge", {"Blocks", "LAyers", "LTypes", "Dimstyles", "textSTyles", "All"}, "All");
  Reply o;
  if (k.kind != Reply::Key) co_return;
  Tables t = s.tables();
  int total = 0;
  const bool all = k.key("All");
  for (bool more = true; more;) {
    more = false;
    std::set<std::string> layers{lower(t.current.layer), "0", "defpoints"}, lts{"continuous", "bylayer", "byblock", lower(t.current.linetype)}, blocks, dims{lower(t.dimStyle)}, texts{lower(t.textStyle)};
    auto use = [&](const Entity& e) {
      layers.insert(lower(e.props.layer));
      lts.insert(lower(e.props.linetype));
      if (e.type == EType::Insert) blocks.insert(lower(e.block));
      if (e.type == EType::Dimension || e.type == EType::Leader) dims.insert(lower(e.style));
      if (e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef) texts.insert(lower(e.style));
    };
    for (Id i : s.db.order()) use(*s.db.get(i));
    for (auto& [n, b] : t.blocks) for (auto& e : b->entities) use(e);
    for (auto& d : t.dimStyles) texts.insert(lower(d.textStyle));
    auto drop = [&](auto& v, const std::set<std::string>& used, const std::string& what) {
      for (auto i = v.begin(); i != v.end();)
        if (!used.count(lower(i->name)) && v.size() > 1) {
          s.print("Deleting " + what + " \"" + i->name + "\".");
          i = v.erase(i);
          ++total;
          more = true;
        } else ++i;
    };
    if (all || k.key("Blocks")) {
      for (auto i = t.blocks.begin(); i != t.blocks.end();) {
        if (blocks.count(lower(i->first))) { ++i; continue; }
        s.print("Deleting block \"" + i->first + "\".");
        i = t.blocks.erase(i);
        ++total;
        more = true;
      }
    }
    if (all || k.key("LAyers")) drop(t.layers, layers, "layer");
    for (auto& l : t.layers) lts.insert(lower(l.linetype));
    if (all || k.key("LTypes")) drop(t.linetypes, lts, "linetype");
    if (all || k.key("Dimstyles")) drop(t.dimStyles, dims, "dimension style");
    if (all || k.key("textSTyles")) drop(t.textStyles, texts, "text style");
  }
  s.db.setTables(t);
  s.print(total ? std::to_string(total) + " unused item(s) purged." : "No unreferenced items found.");
}

// ---- current properties ----------------------------------------------------------------------------------------
Task<> cmdColor(Session& s) {
  Reply r = co_await s.askText("Enter default object color", colorName(s.tables().current));
  if (r.kind != Reply::Text) co_return;
  Tables t = s.tables();
  if (!parseColor(r.s, t.current.color, t.current.trueColor)) throw Fail("Invalid color.");
  s.db.setTables(t);
}
Task<> cmdLinetype(Session& s) {
  Reply k = co_await s.askKey("Enter an option", {"Set", "Load", "?"}, "Set");
  Tables t = s.tables();
  auto std = standardLinetypes(!sameName(t.insunits, "Inches"));
  if (k.key("?")) {
    for (auto& l : t.linetypes) s.print("\"" + l.name + "\"  " + l.description);
    co_return;
  }
  Reply n = co_await s.askText(k.key("Load") ? "Enter linetype(s) to load" : "Specify linetype name", k.key("Load") ? "" : t.current.linetype);
  if (n.kind != Reply::Text) co_return;
  bool found = t.linetype(n.s) || sameName(n.s, "ByLayer") || sameName(n.s, "ByBlock");
  for (auto& l : std) if ((n.s == "*" || sameName(l.name, n.s)) && !t.linetype(l.name)) t.linetypes.push_back(l), found = true;
  if (!found && n.s != "*") throw Fail("Linetype \"" + n.s + "\" not found.");
  if (!k.key("Load")) t.current.linetype = t.linetype(n.s) ? t.linetype(n.s)->name : sameName(n.s, "ByBlock") ? "ByBlock" : "ByLayer";
  s.db.setTables(t);
}
Task<> cmdLtscale(Session& s) {
  Reply r = co_await s.askNumber("Enter new linetype scale factor", {}, formatLength(s.tables().ltscale, 2, 4));
  if (r.kind != Reply::Number) co_return;
  if (r.n <= 0) throw Fail("Value must be positive and nonzero.");
  Tables t = s.tables();
  t.ltscale = r.n;
  s.db.setTables(t);
  s.print("Regenerating model.");
}
Task<> cmdLweight(Session& s) {
  const int cur = s.tables().current.lineweight;
  Reply r = co_await s.askText("Enter default lineweight for new objects", cur == kLwByLayer ? "ByLayer" : formatLength(cur / 100.0, 2, 2));
  if (r.kind != Reply::Text) co_return;
  Tables t = s.tables();
  if (sameName(r.s, "ByLayer")) t.current.lineweight = kLwByLayer;
  else if (sameName(r.s, "Default")) t.current.lineweight = kLwDefault;
  else if (auto v = parseLength(r.s); v && *v >= 0 && *v <= 2.11) t.current.lineweight = int(std::lround(*v * 100));
  else throw Fail("Enter a weight from 0 to 2.11 mm, or ByLayer.");
  s.db.setTables(t);
}
Task<> cmdUnits(Session& s) {
  Tables t = s.tables();
  s.print("Report formats: 1. Scientific  2. Decimal  3. Engineering  4. Architectural  5. Fractional");
  Reply r = co_await s.askNumber("Enter choice, 1 to 5", {}, std::to_string(t.lunits));
  if (r.kind == Reply::Number && r.n >= 1 && r.n <= 5) t.lunits = int(r.n);
  if (t.lunits <= 3) {
    r = co_await s.askNumber("Enter number of digits to right of decimal point (0 to 8)", {}, std::to_string(t.luprec));
    if (r.kind == Reply::Number && r.n >= 0 && r.n <= 8) t.luprec = int(r.n);
  } else {
    r = co_await s.askNumber("Enter denominator of smallest fraction to display (1, 2, 4, 8, 16, 32, 64, 128, or 256)", {}, std::to_string(1 << t.luprec));
    if (r.kind == Reply::Number && r.n >= 1 && r.n <= 256) t.luprec = int(std::lround(std::log2(r.n)));
  }
  s.print("Systems of angle measure: 1. Decimal degrees  2. Degrees/minutes/seconds  4. Radians");
  r = co_await s.askNumber("Enter choice", {}, std::to_string(t.aunits + 1));
  if (r.kind == Reply::Number && (r.n == 1 || r.n == 2 || r.n == 4)) t.aunits = int(r.n) - 1;
  r = co_await s.askNumber("Enter number of fractional places for display of angles (0 to 8)", {}, std::to_string(t.auprec));
  if (r.kind == Reply::Number && r.n >= 0 && r.n <= 8) t.auprec = int(r.n);
  s.db.setTables(t);
}

}  // namespace

void registerLayers(Commands& c) {
  auto add = [&](const char* n, Strs a, const char* h, CommandFn f, bool pick = true) { c.add({n, std::move(a), "Layers", h, std::move(f), true, pick}); };
  add("-LAYER", {"-LA"}, "Layers from the command line", cmdLayerLine);
  add("LAYOFF", {}, "Turn off the layer of a picked object", cmdLayoff);
  add("LAYON", {}, "Turn all layers on", cmdLayon);
  add("LAYFRZ", {}, "Freeze the layer of a picked object", cmdLayfrz);
  add("LAYTHW", {}, "Thaw all layers", cmdLaythw);
  add("LAYLCK", {}, "Lock the layer of a picked object", cmdLaylck);
  add("LAYULK", {}, "Unlock the layer of a picked object", cmdLayulk);
  add("LAYISO", {}, "Show only the layers of picked objects", cmdLayiso);
  add("LAYUNISO", {}, "Bring back what LAYISO hid", cmdLayuniso);
  add("LAYMCUR", {}, "Make a picked object's layer current", cmdLaymcur);
  add("LAYCUR", {}, "Move objects to the current layer", cmdLaycur);
  add("LAYMCH", {}, "Move objects to another object's layer", cmdLaymch);
  add("LAYMRG", {}, "Merge one layer into another", cmdLaymrg);
  add("LAYDEL", {}, "Delete a layer and what is on it", cmdLaydel);
  add("PURGE", {"PU", "-PURGE"}, "Remove unused blocks, layers and styles", cmdPurge);
  add("COLOR", {"COL", "COLOUR", "-COLOR"}, "Colour of new objects", cmdColor);
  add("-LINETYPE", {"-LT"}, "Load line types and choose one for new objects", cmdLinetype);
  add("LTSCALE", {"LTS"}, "Scale of all line types", cmdLtscale);
  add("LWEIGHT", {"LW", "LINEWEIGHT"}, "Line weight of new objects", cmdLweight);
  add("UNITS", {"UN", "-UNITS", "DDUNITS"}, "How lengths and angles are written", cmdUnits);
}

}  // namespace ak::draft
