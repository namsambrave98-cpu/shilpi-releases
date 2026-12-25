// The 2D drawing as scripts see it.
#include "toolbox_impl.hpp"

#include <akriti/draft/text.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/files.hpp>

#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

#include <algorithm>
#include <cmath>
#include <map>

namespace ak::ai::detail {

using namespace ak::draft;
using draft::Entity;
using draft::Id;

namespace {

draft::Session& session(Host& h) {
  auto* s = h.drafting();
  if (!s) throw ToolError("No 2D drawing is open");
  return *s;
}
MemDb& database(Host& h) {
  auto* d = h.drawing();
  if (!d) throw ToolError("No 2D drawing is open");
  return *d;
}

Entity makeRect(const Box2& b) {
  Entity e;
  e.type = EType::Polyline;
  e.closed = true;
  e.v = {{b.lo}, {P2{b.hi.x, b.lo.y}}, {b.hi}, {P2{b.lo.x, b.hi.y}}};
  return e;
}

std::string num(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.12g", v);
  // Without an exponent, which is not how sizes are typed.
  if (std::string(b).find('e') != std::string::npos) std::snprintf(b, sizeof b, "%.10f", v);
  return b;
}
json pt(P2 p) { return json::array({tidy(p.x), tidy(p.y)}); }

bool isPoint(const json& j) { return j.is_array() && (j.size() == 2 || j.size() == 3) && std::all_of(j.begin(), j.end(), [](auto& x) { return x.is_number(); }); }
P2 pointFrom(const json& j) {
  if (!isPoint(j)) throw ToolError("a 2D point is [x,y], not " + ak::ai::plainText(j.dump(), 60));
  return {j[0].template get<double>(), j[1].template get<double>()};
}

Id idFrom(const MemDb& db, const std::string& ref) {
  Id id = 0;
  if (ref.size() > 1 && ref[0] == 'd') id = std::strtoull(ref.c_str() + 1, nullptr, 10);
  if (!id) throw ToolError("\"" + ak::ai::plainText(ref, 40) + "\" is not a 2D object; they are written d5");
  if (!db.get(id)) throw ToolError("There is no 2D object d" + std::to_string(id));
  return id;
}
bool isObject(const json& j) { return j.is_object() && j.contains("$o"); }
// "d12" as a plain word also names an object where one is asked for.
bool looksLikeId(const std::string& s) { return s.size() > 1 && s[0] == 'd' && s.find_first_not_of("0123456789", 1) == std::string::npos; }

// Somewhere on what is drawn, for commands that ask where an object was picked.
P2 onObject(const Entity& e, const Tables& t) {
  if (e.type == EType::Circle || e.type == EType::Arc) return polar(e.p(), e.type == EType::Arc ? e.a0 + norm2pi(e.a1 - e.a0) / 2 : 0, e.radius);
  if (e.isCurve()) return pointAt(e, paramAtLength(e, length(e) / 2));
  const Box2 b = boundsIn(e, t);
  return b.valid() ? b.center() : e.p();
}

}  // namespace

std::string draftRefused(const draft::Command& c) {
  static const std::map<std::string, std::string> no{
      {"UNDO", "Use undo() alone in a script"}, {"U", "Use undo() alone in a script"}, {"REDO", "Redo is for the person"},
      {"OPEN", "Use open(path)"}, {"NEW", "New drawings are for the person"}, {"CLOSE", "Closing is for the person"}, {"QUIT", "Closing is for the person"},
      {"SAVE", "Use save(path)"}, {"QSAVE", "Use save(path)"}, {"SAVEAS", "Use save(path)"}, {"PLOT", "Use exportTo(\"....pdf\")"},
      {"EXPORTPDF", "Use exportTo(\"....pdf\")"}, {"PUBLISH", "Use exportTo(\"....pdf\")"}};
  if (auto i = no.find(c.name); i != no.end()) return i->second;
  // These run code or read files by themselves, or only open a window.
  static const std::set<std::string> person{"SCRIPT", "APPLOAD", "LISPLOAD", "ACTRECORD", "ACTSTOP", "ACTPLAY", "WBLOCK", "XATTACH", "IMAGEATTACH", "PDFATTACH", "PDFIMPORT",
      "-PDFIMPORT", "-IMAGE", "-XREF", "XREF", "COMPARE", "DATAEXTRACTION", "OPENSHEETSET", "NEWSHEETSET", "SHEETSET", "RECOVER", "ADCENTER", "TOOLPALETTES", "OPTIONS", "DSETTINGS",
      "HELP", "TEXTSCR", "GRIPS", "MACRO", "VLIDE", "PAGESETUP", "QSELECT", "PTYPE", "SYSVDLG", "ALIASEDIT", "SPELL"};
  if (person.count(c.name)) return c.name + " is for the person only";
  const std::string g = lower(c.group);
  if (g.find("routine") != std::string::npos || g.find("lisp") != std::string::npos || g.find("script") != std::string::npos) return c.name + " runs a routine of the person's own";
  return {};
}

std::string draftUsage(const std::string& name) {
  // What it asks for depends on the answers; the first question is always the same.
  draft::MemDb db;
  draft::blankDrawing(db);
  draft::Session s(db, [](const std::string&) {});
  std::string p;
  try {
    if (s.start(name) && s.busy()) p = s.prompt();
    if (s.busy()) s.escape();
  } catch (...) {
  }
  while (!p.empty() && (p.back() == ' ' || p.back() == ':')) p.pop_back();
  return "draft." + name + "(" + (p.empty() ? "" : ak::ai::plainText(p, 160) + " ...") + ")";
}

DraftRun draftCall(Host& h, const std::string& name, const json& args) {
  auto& s = session(h);
  auto& db = database(h);
  auto* c = draft::Commands::instance().find(name);
  if (!c) {
    std::vector<std::string> all;
    for (auto& x : draft::Commands::instance().all()) all.push_back(x.name);
    std::string near = closeNames(name, all);
    if (near.empty()) for (auto* x : draft::Commands::instance().complete(name.substr(0, 3), 12)) near += (near.empty() ? "" : ", ") + x->name;
    throw ToolError("No 2D command is called " + ak::ai::plainText(name, 40) + (near.empty() ? "" : ". Near it: " + near));
  }
  if (auto why = draftRefused(*c); !why.empty()) throw ToolError(why);
  const std::string full = "draft." + c->name;
  if (s.busy()) s.escape();
  s.selection.clear();
  s.relativeInput = false;
  // Picks by a place find what lies within a hair of it.
  Box2 all;
  for (Id id : db.order()) all.add(db.box(id));
  s.pickRadius = all.valid() ? std::max(1e-6, (all.hi - all.lo).len() * 1e-4) : 1e-6;

  // What the session prints goes to the window's own log; here it is gathered from the messages it keeps.
  DraftRun out;
  struct Listen {
    draft::Session& s;
    std::function<void(const std::string&)> was;
    ~Listen() { s.setPrinter(std::move(was)); }
  } listen{s, s.setPrinter([&](const std::string& m) {
    if (out.said.size() < 4000) out.said += (out.said.empty() ? "" : "\n") + m;
  })};

  auto stop = [&](const std::string& why) {
    std::string p = s.busy() ? s.prompt() : "";
    if (s.busy()) s.escape();
    throw ToolError(full + ": " + why + (p.empty() ? "" : ". It asks: " + ak::ai::plainText(p, 200)));
  };
  auto requests = [&] {
    auto r = std::move(s.requests);
    s.requests.clear();
    for (auto& q : r) {
      if (q.what == "space") draftSpace(h, q.arg);
      else if (q.what.rfind("zoom", 0) == 0 || q.what == "pan" || q.what == "regen" || q.what == "plan" || q.what == "viewgo" || q.what == "lookat" || q.what == "saveprefs" ||
               q.what == "learnt" || q.what == "viewsave" || q.what == "rules" || q.what == "toggle") s.requests.push_back(q);   // for the window, if there is one
      else {
        s.requests.clear();
        stop("this way of using it opens a window");
      }
    }
  };
  auto refused = [&](const json& j, const std::string& was) {
    // Still at the same question, and it said why.
    if (s.busy() && !out.said.empty() && s.prompt() == was) {
      auto nl = out.said.rfind('\n');
      std::string last = nl == std::string::npos ? out.said : out.said.substr(nl + 1);
      for (const char* w : {"Requires", "Point or option", "Invalid", "Select an object or", "cannot be the answer"})
        if (last.find(w) != std::string::npos) stop(ak::ai::plainText(j.dump(), 80) + " was not accepted: " + last);
    }
  };
  std::function<void(const json&)> give = [&](const json& j) {
    if (!s.busy()) stop("it was finished before " + ak::ai::plainText(j.dump(), 60));
    const std::string was = s.prompt();
    const Ask* q = s.ask();
    if (j.is_null()) s.enter();
    else if (j.is_boolean()) s.text(j.get<bool>() ? "Yes" : "No");
    else if (j.is_number()) s.text(num(j.get<double>()));
    else if (isObject(j) || (j.is_string() && looksLikeId(j.get<std::string>()) && q && (q->want & WantPick))) {
      const Id id = idFrom(db, isObject(j) ? j["$o"].get<std::string>() : j.get<std::string>());
      const bool many = q && q->selecting;
      s.give({id}, isObject(j) && j.contains("at") ? pointFrom(j["at"]) : onObject(*db.get(id), db.tables()));
      if (many && s.busy() && s.ask() && s.ask()->selecting) s.enter();
    } else if (j.is_string()) {
      const std::string t = j.get<std::string>();
      if (!t.empty() && (t[0] == '(' || t[0] == '!') && !s.wantsText()) stop("routines cannot be typed here");
      s.text(t);
    } else if (isPoint(j)) {
      const P2 p = pointFrom(j);
      if (q && !(q->want & WantPoint) && !q->base && (q->want & (WantNumber | WantAngle))) stop("a number is wanted, not a point");
      s.point(db.tables().ucs.world(p));
    } else if (j.is_array()) {
      if (std::any_of(j.begin(), j.end(), [&](auto& x) { return isObject(x) || (x.is_string() && looksLikeId(x.template get<std::string>())); })) {
        std::vector<Id> ids;
        for (auto& x : j) ids.push_back(idFrom(db, isObject(x) ? x["$o"].template get<std::string>() : x.template get<std::string>()));
        if (q && q->selecting) {
          s.give(ids, onObject(*db.get(ids[0]), db.tables()));
          if (s.busy() && s.ask() && s.ask()->selecting) s.enter();
        } else {
          for (auto& x : j) give(x);
          return;
        }
      } else {
        for (auto& x : j) give(x);
        if (s.busy() && !j.empty()) s.enter();   // the end of a list of points
        return;
      }
    } else stop(ak::ai::plainText(j.dump(), 60) + " is not an answer a 2D command takes");
    refused(j, was);
    requests();
  };

  if (!s.start(c->name)) stop("it could not be started");
  requests();
  // Objects end the picking by themselves, so the Enter that a person would press after them is not needed.
  for (std::size_t i = 0; i < args.size(); ++i) {
    const bool picking = s.ask() && s.ask()->selecting;
    give(args[i]);
    if (picking && i + 1 < args.size() && args[i + 1].is_null() && !args[i].is_null() && !(s.ask() && s.ask()->selecting)) ++i;
  }
  // Enter ends commands that go on asking, and takes what is offered for the rest.
  std::string prompt;
  for (int i = 0; s.busy() && i < 12; ++i) {
    prompt = s.prompt();
    s.enter();
    requests();
  }
  if (s.busy()) stop("it still needs an answer");
  if (!s.trouble.empty()) throw ToolError(full + ": " + s.trouble);
  for (Id id : s.created)
    if (db.get(id)) out.made.push_back(id);
  s.selection.clear();
  return out;
}

// ---- properties -------------------------------------------------------------------------------

static const char* friendly(EType t) {
  switch (t) {
    case EType::Polyline: return "POLYLINE";
    default: return typeName(t);
  }
}

json draftGet(Host& h, const std::string& ref, const std::string& key) {
  auto& db = database(h);
  const Entity& e = *db.get(idFrom(db, ref));
  auto one = [&](const std::string& k) -> json {
    const bool text = e.type == EType::Text || e.type == EType::MText || e.type == EType::AttDef;
    if (k == "kind" || k == "type") return friendly(e.type);
    if (k == "layer") return ak::ai::plainText(e.props.layer);
    if (k == "color") return colorName(e.props);
    if (k == "linetype") return e.props.linetype;
    if (k == "lineweight") return e.props.lineweight < 0 ? json(nullptr) : json(e.props.lineweight / 100.0);
    if (k == "box") {
      const Box2& b = db.box(idFrom(db, ref));
      return b.valid() ? json::array({pt(b.lo), pt(b.hi)}) : json(nullptr);
    }
    if (k == "center") return e.isCurve() && e.type != EType::Circle && e.type != EType::Arc && e.type != EType::Ellipse ? pt(db.box(idFrom(db, ref)).center()) : pt(e.p());
    if (k == "points") {
      json a = json::array();
      for (auto& v : e.v) if (a.size() < 2000) a.push_back(v.bulge ? json::array({tidy(v.p.x), tidy(v.p.y), tidy(v.bulge)}) : pt(v.p));
      return a;
    }
    if (k == "closed") return e.closed || e.type == EType::Circle;
    if (k == "radius") return e.type == EType::Circle || e.type == EType::Arc ? json(tidy(e.radius)) : json(nullptr);
    if (k == "length") return e.isCurve() ? json(tidy(length(e))) : json(nullptr);
    if (k == "area") return e.isCurve() || e.type == EType::Hatch ? json(tidy(area(e))) : json(nullptr);
    if (k == "text") return text ? json(ak::ai::plainText(e.text, 2000)) : e.type == EType::Dimension ? json(ak::ai::plainText(draft::dimensionText(e, db.tables()), 200)) : json(nullptr);
    if (k == "height") return text ? json(tidy(e.height)) : json(nullptr);
    if (k == "rotation") return tidy(e.rotation * 180 / kPi);
    if (k == "block") return e.type == EType::Insert ? json(ak::ai::plainText(e.block)) : json(nullptr);
    if (k == "attributes") {
      json a = json::object();
      for (auto& x : e.attribs) a[ak::ai::plainText(x.tag, 60)] = ak::ai::plainText(x.value, 400);
      return a;
    }
    if (k == "pattern") return e.type == EType::Hatch ? json(e.pattern) : json(nullptr);
    if (k == "space") return ak::ai::plainText(e.space);
    return nullptr;
  };
  if (key != "info") return one(key);
  json j = json::object();
  for (const char* k : {"kind", "layer", "color", "points", "radius", "closed", "length", "area", "text", "height", "rotation", "block", "attributes", "pattern"}) {
    json v = one(k);
    if (!v.is_null() && v != json::object() && v != json(false) && v != json("") && !(k == std::string("rotation") && v == json(0.0)) && !(k == std::string("color") && v == json("ByLayer"))) j[k] = v;
  }
  return j;
}

void draftSet(Host& h, const std::string& ref, const std::string& key, const json& v) {
  auto& db = database(h);
  const Id id = idFrom(db, ref);
  Entity e = *db.get(id);
  auto text = [&] { if (!v.is_string()) throw ToolError(key + " must be text"); return v.get<std::string>(); };
  auto number = [&] { if (!v.is_number()) throw ToolError(key + " must be a number"); return v.get<double>(); };
  if (key == "layer") {
    const std::string n = text();
    if (!db.tables().layer(n)) throw ToolError("There is no 2D layer " + ak::ai::plainText(n, 60) + "; make it with draft.layer(name)");
    e.props.layer = db.tables().layer(n)->name;
  } else if (key == "color") {
    if (!parseColor(v.is_number() ? num(v.get<double>()) : text(), e.props.color, e.props.trueColor)) throw ToolError("Colours are names, numbers 1 to 255, \"r,g,b\" or ByLayer");
  } else if (key == "linetype") e.props.linetype = text();
  else if (key == "text") typeWords(e, text()), e.field.clear();
  else if (key == "height") e.height = number();
  else if (key == "rotation") e.rotation = number() * kPi / 180;
  else if (key == "radius") e.radius = number();
  else if (key == "closed") e.closed = v.is_boolean() && v.get<bool>();
  else if (key == "points") {
    if (!v.is_array() || v.empty()) throw ToolError("points must be a list of [x,y]");
    e.v.clear();
    for (auto& p : v) {
      Vertex q;
      q.p = pointFrom(p);
      if (p.size() == 3) q.bulge = p[2].get<double>();
      e.v.push_back(q);
    }
  } else throw ToolError("\"" + ak::ai::plainText(key, 40) + "\" cannot be set on a 2D object; use a command");
  db.set(id, e);
}

json draftObjects(Host& h, const json& f) {
  auto& db = database(h);
  const std::string type = lower(str(f, "type", str(f, "kind"))), layer = str(f, "layer"), text = lower(str(f, "text")), block = str(f, "block");
  const bool all = flag(f, "all");
  json out = json::array();
  std::vector<P2> window;
  if (f.contains("in")) {
    const json& w = f["in"];
    if (!w.is_array() || w.size() < 2) throw ToolError("\"in\" is two corners [[x,y],[x,y]] or the corners of an outline");
    for (auto& p : w) window.push_back(pointFrom(p));
    if (window.size() == 2) window = {window[0], {window[1].x, window[0].y}, window[1], {window[0].x, window[1].y}};
  }
  const bool crossing = flag(f, "crossing");
  auto says = [&](const Entity& e) {
    if (lower(e.text).find(text) != std::string::npos) return true;
    return std::any_of(e.attribs.begin(), e.attribs.end(), [&](auto& a) { return lower(a.value).find(text) != std::string::npos; });
  };
  auto from = [&](const std::vector<Id>& ids) {
    for (Id id : ids) {
      const Entity& e = *db.get(id);
      if (!type.empty() && lower(friendly(e.type)) != type && lower(typeName(e.type)) != type) continue;
      if (!layer.empty() && !sameName(e.props.layer, layer)) continue;
      if (!block.empty() && !sameName(e.block, block)) continue;
      if (!text.empty() && !says(e)) continue;
      if (!window.empty()) {
        const Box2 b = db.box(id);
        if (!b.valid()) continue;
        const std::vector<P2> q{b.lo, {b.hi.x, b.lo.y}, b.hi, {b.lo.x, b.hi.y}};
        const bool boxed = e.type == EType::Insert || e.type == EType::Dimension || e.type == EType::Leader;
        const bool within = boxed ? std::all_of(q.begin(), q.end(), [&](P2 p) { return insidePolygon(window, p); }) : windowed(e, window);
        if (!within && !(crossing && (boxed ? std::any_of(q.begin(), q.end(), [&](P2 p) { return insidePolygon(window, p); }) || crossed(makeRect(b), window) : crossed(e, window)))) continue;
      }
      out.push_back("d" + std::to_string(id));
    }
  };
  from(db.order());
  if (all)
    for (auto& l : db.tables().layouts)
      if (l.name != db.space) from(db.orderOf(l.name));
  return out;
}

json draftSummary(Host& h) {
  auto* db = h.drawing();
  if (!db) return nullptr;
  std::map<std::string, int> kinds, layers;
  Box2 box;
  for (Id id : db->order()) {
    const Entity& e = *db->get(id);
    ++kinds[lower(friendly(e.type))], ++layers[e.props.layer];
    box.add(db->box(id));
  }
  if (kinds.empty() && h.links()) return nullptr;
  if (kinds.empty() && h.drawingPath().empty() && db->tables().layouts.empty()) return nullptr;
  json j;
  const bool shared = h.links();   // one file with the model, whose summary has the rest
  if (!shared && !h.drawingPath().empty()) j["file"] = ak::ai::plainText(h.drawingPath(), 400);
  if (!db->space.empty()) j["on_layout"] = ak::ai::plainText(db->space);
  if (db->tables().insunits != "Millimeters") j["units"] = db->tables().insunits;
  j["objects"] = kinds;
  if (box.valid() && !shared) j["box"] = json::array({pt(box.lo), pt(box.hi)});
  json l = json::object();
  for (auto& x : db->tables().layers) {
    const int n = layers.count(x.name) ? layers[x.name] : 0;
    if (l.size() >= 80 && !n) continue;
    if (l.size() >= 200) break;
    std::string s = std::to_string(n);
    if (!x.on || x.frozen) s += " off";
    if (x.locked) s += " locked";
    if (sameName(x.name, db->tables().current.layer)) s += " current";
    l[ak::ai::plainText(x.name)] = s == std::to_string(n) ? json(n) : json(s);
  }
  if (!shared) j["layers"] = l;
  json p = json::array();
  for (auto& x : db->tables().layouts) if (!shared || !db->orderOf(x.name).empty()) p.push_back(ak::ai::plainText(x.name, 60));
  if (!p.empty()) j["layouts"] = p;
  if (!db->tables().blocks.empty()) {
    json p = json::array();
    for (auto& [n, b] : db->tables().blocks) if (p.size() < 60 && n.rfind("*", 0) != 0) p.push_back(ak::ai::plainText(b->name, 60));
    if (!p.empty()) j["blocks"] = p;
  }
  return j;
}

void draftLayer(Host& h, const std::string& name, const json& o) {
  auto& db = database(h);
  if (name.empty()) throw ToolError("A layer needs a name");
  Tables t = db.tables();
  LayerDef* l = t.layer(name);
  if (!l) {
    LayerDef n;
    n.name = name;
    t.layers.push_back(n);
    l = &t.layers.back();
  }
  for (auto& [k, v] : o.items()) {
    if (k == "color") {
      std::optional<std::uint32_t> rgb;
      int i = 7;
      if (!parseColor(v.is_number() ? num(v.get<double>()) : str(o, "color"), i, rgb) || (i < 1 || i > 255)) throw ToolError("Colours are names, numbers 1 to 255 or \"r,g,b\"");
      l->color = i, l->trueColor = rgb;
    } else if (k == "linetype") {
      const std::string n = str(o, "linetype");
      if (!t.linetype(n)) {
        bool found = false;
        for (auto& s : standardLinetypes(t.metric))
          if (sameName(s.name, n)) t.linetypes.push_back(s), found = true;
        if (!found) throw ToolError("There is no linetype " + ak::ai::plainText(n, 40));
        l = t.layer(name);
      }
      l->linetype = t.linetype(n)->name;
    } else if (k == "lineweight") l->lineweight = int(std::lround(number(o, "lineweight", 0.25, 0, 2.11) * 100));
    else if (k == "on") l->on = flag(o, "on", true), l->frozen = l->on ? false : l->frozen;
    else if (k == "locked") l->locked = flag(o, "locked");
    else if (k == "current") { if (flag(o, "current")) t.current.layer = l->name; }
    else throw ToolError("A 2D layer takes color, linetype, lineweight, on, locked and current, not " + ak::ai::plainText(k, 40));
  }
  db.setTables(std::move(t));
}

void draftSpace(Host& h, const std::string& name) {
  auto& db = database(h);
  if (name.empty() || lower(name) == "model") { db.space.clear(); return; }
  for (auto& l : db.tables().layouts)
    if (sameName(l.name, name)) { db.space = l.name; return; }
  throw ToolError("There is no 2D layout " + ak::ai::plainText(name, 60));
}

}  // namespace ak::ai::detail
