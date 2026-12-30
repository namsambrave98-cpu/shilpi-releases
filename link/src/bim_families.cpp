// Task F (furniture families) and G (doors and windows): families made from 3D. See docs/BIM_FAMILIES.md and the plan
// "Design Studio and BIM: how the modes should work together".
#include <akriti/link/bim_families.hpp>
#include <akriti/link/bim_openings.hpp>

#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/materials.hpp>
#include <akriti/units.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::link {
namespace {

using json = nlohmann::json;

// ---- which blocks are families: a mark in the block's Url, which every edit, copy and file keeps

constexpr const char* kMark = "shilpi-family:";

struct Family {
  BlockPtr block;
  std::string uid, cls;
};

std::optional<Family> familyOf(const BlockPtr& b) {
  if (!b) return {};
  const auto at = b->url.find(kMark);
  if (at == std::string::npos) return {};
  std::string rest = b->url.substr(at + std::string(kMark).size());
  rest = rest.substr(0, rest.find(' '));
  const auto colon = rest.find(':');
  if (colon == std::string::npos) return {};
  return Family{b, rest.substr(0, colon), rest.substr(colon + 1)};
}

std::vector<Family> families(const Document& doc) {
  std::vector<Family> out;
  for (auto& b : doc.state().blocks)
    if (auto f = familyOf(b)) out.push_back(*f);
  return out;
}

std::string newUid() {
  std::random_device rd;
  std::ostringstream s;
  s << std::hex << std::setfill('0') << std::setw(8) << std::uint32_t(rd()) << std::setw(8) << std::uint32_t(rd());
  return s.str();
}

// Marks a block as a family of this class; one that is a family already keeps its identity.
void mark(Document& doc, int block, const std::string& cls) {
  const BlockPtr b = blocks::find(doc, block);
  const auto was = familyOf(b);
  if (was && was->cls == cls) return;
  blocks::edit(doc, block, [&](BlockDef& d) {
    std::string url = d.url;
    if (const auto at = url.find(kMark); at != std::string::npos) url.erase(at);
    while (!url.empty() && url.back() == ' ') url.pop_back();
    d.url = url + (url.empty() ? "" : " ") + kMark + (was ? was->uid : newUid()) + ":" + cls;
  });
}

const std::vector<std::pair<std::string, std::string>>& types() {
  static const std::vector<std::pair<std::string, std::string>> t{{"Furniture", "IfcFurniture"},
                                                                  {"Sanitary", "IfcSanitaryTerminal"},
                                                                  {"Lighting", "IfcLightFixture"},
                                                                  {"Appliance", "IfcElectricAppliance"},
                                                                  {"Door", "IfcDoor"},
                                                                  {"Window", "IfcWindow"},
                                                                  {"Other", "IfcBuildingElementProxy"}};
  return t;
}
std::string classOf(const std::string& type) {
  for (auto& [name, cls] : types())
    if (name == type) return cls;
  return types().front().second;
}

// ---- what a family sends to the library

struct Definition {
  json def;                     // {ifcClass, params, bodies}; null when nothing has a volume
  json symbol = json::array();  // items of the 2D symbol, mm about the insertion point
  int left = 0;                 // surfaces without a volume, which the BIM family goes without
  double width = 0, height = 0;  // mm, of the solid that cuts the wall (doors and windows)
  std::map<std::string, std::pair<std::string, double>> materials;  // BIM materials the bodies are of: name -> colour, opacity
  std::string why;               // why there is nothing to send
};

// The curves of a member, seen from above, as lines of a symbol.
void addLines(const Document& doc, const Object& o, json& items) {
  const double mm = units::mm(doc);
  for (TopExp_Explorer e(o.shape, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge edge = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(edge)) continue;
    const BRepAdaptor_Curve curve(edge);
    const GCPnts_TangentialDeflection points(curve, 0.1, 0.5 / mm);
    json pts = json::array();
    for (int i = 1; i <= points.NbPoints(); ++i) {
      const gp_Pnt p = points.Value(i);
      const json at = {std::round(p.X() * mm * 1000) / 1000, std::round(p.Y() * mm * 1000) / 1000};
      if (pts.empty() || pts.back() != at) pts.push_back(at);
    }
    if (pts.size() < 2) continue;  // seen end on
    const bool closed = pts.size() > 3 && pts.front() == pts.back();
    if (closed) pts.erase(pts.size() - 1);
    items.push_back({{"type", "polyline"}, {"pts", pts}, {"closed", closed}});
  }
}

// How the family gives along one axis when it is made larger or smaller. Its wide empty stretches (a pane between
// two bars, a panel between two rails) take the change in proportion; what is close together (a bar, a handle, a moulding)
// keeps its size. A shape with no such stretch, a round top for one, grows evenly.
struct Give {
  double lo = 0, hi = 0;                          // metres
  std::vector<std::pair<double, double>> stops;   // where, and how much of the change has been taken by there, 0 to 1
  double most = 0;                                // how much smaller it can be
  double at(double c) const {
    if (c <= stops.front().first) return 0;
    for (std::size_t i = 1; i < stops.size(); ++i)
      if (c <= stops[i].first) {
        const double run = stops[i].first - stops[i - 1].first;
        return run < 1e-12 ? stops[i].second : stops[i - 1].second + (stops[i].second - stops[i - 1].second) * (c - stops[i - 1].first) / run;
      }
    return 1;
  }
};
std::optional<Give> giveOf(std::vector<double> at) {
  std::sort(at.begin(), at.end());
  std::vector<double> c;
  for (double v : at)
    if (c.empty() || v - c.back() > 1e-4) c.push_back(v);
  if (c.size() < 2) return {};
  Give g;
  g.lo = c.front(), g.hi = c.back();
  const double size = g.hi - g.lo;
  double widest = 0, total = 0;
  for (std::size_t i = 1; i < c.size(); ++i) widest = std::max(widest, c[i] - c[i - 1]);
  const double least = std::max({0.4 * widest, 0.04 * size, 0.02});
  for (std::size_t i = 1; i < c.size(); ++i)
    if (c[i] - c[i - 1] >= least) total += c[i] - c[i - 1];
  auto mm = [](double v) { return std::round(v * 1e6) / 1e6; };
  if (total < 0.3 * size) {
    g.stops = {{mm(g.lo), 0}, {mm(g.hi), 1}};
    g.most = 0.95 * size;
    return g;
  }
  double done = 0;
  g.stops.push_back({mm(c.front()), 0});
  for (std::size_t i = 1; i < c.size(); ++i) {
    const double run = c[i] - c[i - 1];
    if (run < least) continue;
    if (mm(c[i - 1]) > g.stops.back().first) g.stops.push_back({mm(c[i - 1]), done / total});
    done += run;
    g.stops.push_back({mm(c[i]), done / total});
  }
  if (mm(c.back()) > g.stops.back().first) g.stops.push_back({mm(c.back()), 1});
  g.stops.back().second = 1;
  g.most = total - 0.005;
  return g;
}

// The material a body is of in BIM: the render material's name and colour, else one named by its colour.
std::string bodyMaterial(const Document& doc, const Object& o, Definition& out) {
  auto hex = [](const Color& c) {
    char s[8];
    std::snprintf(s, sizeof s, "#%02x%02x%02x", int(c.r), int(c.g), int(c.b));
    return std::string(s);
  };
  const MaterialPtr m = materialOf(doc, o);
  if (!m) {
    const std::string c = hex(doc.displayColor(o));
    if (c == "#000000") return {};   // drawn by its layer's plain black: no colour was chosen
    out.materials["Colour " + c] = {c, 1.0};
    return "Colour " + c;
  }
  out.materials[m->name] = {hex(m->base), m->opacity};
  return m->name;
}

Definition define(const Document& doc, const Family& f) {
  Definition out;
  Object use;  // one use at the base point: the members in the family's own frame
  use.block = BlockRef{};
  use.block->block = f.block->id;
  json bodies = json::array();
  const bool hole = cutsWalls(f.cls);  // a door or a window: some solid is what it cuts from the wall
  int solids = 0, cutters = 0;
  BBox opening;
  std::vector<double> along[3];
  for (const Object& o : blocks::members(doc, use, true)) {
    if (o.annotation || o.shape.IsNull()) continue;
    const GeomKind kind = o.kind();
    const bool cutter = hole && isOpening(doc, o);
    if (cutter && kind != GeomKind::Solid && kind != GeomKind::Mesh) continue;
    if (kind == GeomKind::Curve) {
      addLines(doc, o, out.symbol);
      continue;
    }
    if (kind == GeomKind::Surface || kind == GeomKind::PolySurface) {
      ++out.left;
      continue;
    }
    if (kind != GeomKind::Solid && kind != GeomKind::Mesh) continue;
    const Triangles t = lapinTriangles(doc, o);
    if (t.corners.empty()) continue;
    std::vector<double> metres(t.vertices.size());
    for (std::size_t i = 0; i < metres.size(); ++i) metres[i] = std::round(t.vertices[i] * 1000) / 1e6;
    for (std::size_t i = 0; i < metres.size(); ++i)
      if (!cutter || i % 3 != 1) along[i % 3].push_back(metres[i]);   // how deep the solid that cuts is says nothing of the frame
    const std::vector<std::int32_t> corners(t.corners.begin(), t.corners.end());
    const std::string name = cutter ? "Opening " + std::to_string(++cutters) : "Body " + std::to_string(++solids);
    if (cutter) opening.add(geom::boundingBox(o.shape));
    const json part = {{"name", name},
                       {"color", "#b9b2a6"},
                       {"v64", base64(metres.data(), metres.size() * sizeof(double))},
                       {"t64", base64(corners.data(), corners.size() * sizeof(std::int32_t))}};
    json body = {{"name", name}, {"op", "mesh"}, {"mesh", {{"parts", json::array({part})}}}};
    if (cutter) body["mode"] = "cutter";
    else if (const std::string material = bodyMaterial(doc, o, out); !material.empty()) body["material"] = material;
    bodies.push_back(std::move(body));
  }
  if (!solids) out.why = hole ? "needs a closed solid for its frame or leaf, besides the one that cuts the wall" : "needs a closed solid; nothing picked has a volume";
  else if (hole && !cutters) out.why = std::string("needs the solid that cuts the wall on the layer ") + kOpeningLayer;
  else out.def = {{"ifcClass", f.cls}, {"params", json::array()}, {"bodies", bodies}};
  if (opening.valid()) {
    const double mm = units::mm(doc);
    out.width = std::max(opening.max.x - opening.min.x, opening.max.y - opening.min.y) * mm;
    out.height = (opening.max.z - opening.min.z) * mm;
  }
  if (out.def.is_null()) return out;
  // Sizes of its own: each placed copy, and each named size of the family, may have another width, depth and height.
  const double mm = units::mm(doc) / 1000.0;
  const bool turned = opening.valid() && opening.max.y - opening.min.y > opening.max.x - opening.min.x;   // a door drawn along Y
  struct Side {
    int axis;
    const char *letter, *key, *label;
  };
  json stretch = json::array(), params = json::array();
  for (const Side& s : {Side{turned ? 1 : 0, turned ? "y" : "x", "W", "Width"}, Side{turned ? 0 : 1, turned ? "x" : "y", "D", "Depth"}, Side{2, "z", "H", "Height"}}) {
    const auto give = giveOf(along[s.axis]);
    if (!give) continue;
    const bool byOpening = opening.valid() && s.key[0] != 'D';   // a door is as wide as its opening, not as its frame
    const double from[3] = {opening.min.x, opening.min.y, opening.min.z}, to[3] = {opening.max.x, opening.max.y, opening.max.z};
    const double size = std::round((byOpening ? (to[s.axis] - from[s.axis]) * mm : give->hi - give->lo) * 1e6) / 1e6;
    if (size < 0.001) continue;
    json stops = json::array();
    for (auto& [c, share] : give->stops) stops.push_back({c, share});
    stretch.push_back({{"axis", s.letter}, {"to", s.key}, {"size", size}, {"at", give->at(0)}, {"stops", stops}});
    params.push_back({{"key", s.key}, {"label", s.label}, {"kind", "length"}, {"default", size}, {"min", std::max(0.001, std::ceil((size - give->most) * 1000) / 1000)}});
  }
  for (auto& b : out.def["bodies"]) b["stretch"] = stretch;
  out.def["params"] = params;
  return out;
}

// FNV-1a, so that a part is written again only when the family has changed.
std::string hashOf(const std::string& s) {
  std::uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  std::ostringstream out;
  out << std::hex << h;
  return out.str();
}

// ---- the library in Lapin

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
}

struct Part {
  std::string id, name, uid, hash, symbol;
  json def;
};

// The library's parts that came from Design Studio: their description says from which family.
std::vector<Part> readParts(LapinEngine& lapin) {
  const json answer = json::parse(lapin.call("doc.query", json{{"name", "studio.parts"}, {"args", json::object()}}.dump()));
  std::vector<Part> out;
  for (auto& p : answer.at("parts")) {
    if (!p.contains("def") || !p["def"].is_object()) continue;
    const json& def = p["def"];
    const std::string said = def.value("description", "");
    std::size_t lead = 0;
    for (const char* by : {"From Design Studio family ", "From Shilpi family "})  // the second: before the rename
      if (const std::string s = by; said.rfind(s, 0) == 0) lead = s.size();
    if (!lead) continue;
    std::istringstream words(said.substr(lead));
    std::string uid, hash;
    words >> uid >> hash;
    out.push_back({p.value("id", ""), p.value("name", ""), uid, hash, def.value("planSymbol", ""), def});
  }
  return out;
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// Which part is which family's, by block id. A renamed block keeps its part; a copy of a family block
// (CreateUniqueBlock) carries the same identity, so there the name decides and the copy gets its own.
std::map<int, Part> match(const std::vector<Family>& all, const std::vector<Part>& parts) {
  std::map<std::string, int> sharing;
  for (auto& f : all) ++sharing[f.uid];
  std::map<int, Part> out;
  std::set<std::string> taken;
  for (int pass = 0; pass < 2; ++pass)
    for (auto& f : all) {
      if (out.count(f.block->id)) continue;
      for (auto& p : parts) {
        if (p.uid != f.uid || taken.count(p.id)) continue;
        if (pass == 0 ? lower(p.name) != lower(f.block->name) : sharing[f.uid] > 1) continue;
        out[f.block->id] = p;
        taken.insert(p.id);
        break;
      }
    }
  return out;
}

// What was set for the family in BIM stays when its shape changes: formulas, the user's own parameters, named sizes, whether a
// size is each copy's own. A size left as it was made follows the shape.
void keepWhatWasSet(json& def, const json& old) {
  if (!old.is_object() || !old.contains("params") || !old["params"].is_array()) return;
  auto made = [&](const std::string& key) -> double {
    for (auto& b : old.value("bodies", json::array()))
      for (auto& s : b.value("stretch", json::array()))
        if (s.is_object() && s.value("to", json()) == key) return s.value("size", -1.0);
    return -1;
  };
  std::set<std::string> ours;
  for (auto& p : def["params"]) {
    const std::string key = p.value("key", "");
    ours.insert(key);
    for (auto& was : old["params"]) {
      if (!was.is_object() || was.value("key", "") != key) continue;
      const json fresh = p["default"], least = p["min"];
      p = was;
      const bool untouched = !was.contains("default") || (was["default"].is_number() && std::abs(was["default"].get<double>() - made(key)) < 1e-6);
      if (untouched && !was.contains("formula")) p["default"] = fresh;
      p["min"] = least;
    }
  }
  for (auto& was : old["params"])
    if (was.is_object() && !ours.count(was.value("key", ""))) def["params"].push_back(was);
  for (const char* key : {"sizes", "features"})
    if (old.contains(key)) def[key] = old[key];
}

// The materials its bodies name, made in the model when it has none of that name.
void makeMaterials(LapinEngine& lapin, const Definition& d) {
  if (d.materials.empty()) return;
  std::set<std::string> there;
  for (auto& n : json::parse(lapin.nodes()))
    if (n.is_object() && n.value("type", json()) == "IfcMaterial" && n.contains("name") && n["name"].is_string()) there.insert(n["name"].get<std::string>());
  for (auto& [name, look] : d.materials) {
    if (there.count(name)) continue;
    const json made = execute(lapin, "material.create", {{"name", name}, {"color", look.first}});
    if (look.second < 0.999 && made.is_object() && made.contains("id")) try {
        execute(lapin, "material.update", {{"id", made["id"]}, {"opacity", look.second}});
      } catch (const std::exception&) {  // the colour alone, then
      }
  }
}

void writePart(LapinEngine& lapin, const Family& f, Definition d, const std::string& hash, const Part* old) {
  lapin.call("doc.begin", json{{"label", "Family from Design Studio"}}.dump());
  try {
    if (!d.symbol.empty()) {
      const json symbol{{"scale", "model"}, {"category", "furniture"}, {"items", d.symbol}};
      std::string id = old ? old->symbol : "";
      if (!id.empty()) try {
          execute(lapin, "symbols.update", {{"id", id}, {"def", symbol}});
        } catch (const std::exception&) {
          id.clear();  // deleted in BIM
        }
      if (id.empty()) id = execute(lapin, "symbols.create", {{"name", f.block->name}, {"def", symbol}}).at("id").get<std::string>();
      d.def["planSymbol"] = id;
    }
    d.def["description"] = "From Design Studio family " + f.uid + " " + hash;
    if (old) keepWhatWasSet(d.def, old->def);
    makeMaterials(lapin, d);
    std::string part = old ? old->id : "";
    if (old) execute(lapin, "studio.updatePart", {{"id", old->id}, {"name", f.block->name}, {"def", d.def}});
    else part = execute(lapin, "studio.createPart", {{"name", f.block->name}, {"def", d.def}}).at("id").get<std::string>();
    // The opening's size, on the type: the door and window schedule reads it there.
    if (cutsWalls(f.cls))
      for (const auto& [name, mm] : {std::pair<const char*, double>{kOpeningWidth, d.width}, std::pair<const char*, double>{kOpeningHeight, d.height}})
        execute(lapin, "element.setParam", {{"ids", {part}}, {"name", name}, {"kind", "length"}, {"value", std::round(mm) / 1000.0}});
    lapin.call("doc.commit", "{}");
  } catch (...) {
    try {
      lapin.call("doc.rollback", "{}");
    } catch (const std::exception&) {
    }
    throw;
  }
}

// ---- the commands

// The engine that holds the open file's model, and what takes the model back afterwards; no engine
// when BIM is not open. Never another program's Lapin: only the app's or a script's own, or LAPIN_PORT.
struct BimLink {
  std::unique_ptr<LapinEngine> engine;
  std::function<void()> done;
};
BimLink bimLink() {
  auto hooks = swapLapinHooks({}, {});
  swapLapinHooks(hooks.first, hooks.second);
  int port = 0;
  if (hooks.first) port = hooks.first();
  else if (const char* p = std::getenv("LAPIN_PORT")) port = std::atoi(p);
  BimLink link;
  if (port) link.engine = LapinEngine::connect(port);
  link.done = hooks.second;
  return link;
}

// After a family was made or changed: into the BIM library now if BIM is open, else when it is opened.
std::string toLibrary(CommandContext& c) {
  BimLink link = bimLink();
  if (!link.engine) return "It goes into the BIM library when you open the BIM screen.";
  const auto wrong = syncFamilies(*link.engine, c.doc());
  for (auto& w : wrong) c.print(w);
  c.doc().keepBimModelInStep();  // one Undo takes back both sides
  if (link.done) link.done();
  return wrong.empty() ? "The BIM library has it." : "The BIM library could not take it (see above).";
}

InputSpec keyed(InputKind kind, const std::string& key, const std::string& prompt, const std::string& def = "") {
  InputSpec s;
  s.kind = kind;
  s.key = key;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
InputSpec objectsInput(const std::string& prompt, std::function<bool(const Object&)> filter) {
  InputSpec s = keyed(InputKind::Objects, "obj", prompt);
  s.filter = std::move(filter);
  s.repeat = true;
  return s;
}

bool oneUse(const Document& doc, const std::vector<ObjectId>& refs) {
  if (refs.size() != 1) return false;
  const auto o = doc.get(refObject(refs.front()));
  return o && o->block;
}

void makeFamily(CommandContext& c) {
  const Answers a = c.a();
  Document& doc = c.doc();
  if (doc.state().blockEdit) throw std::runtime_error("finish the family or block being edited first");
  const auto refs = a.objects("obj");
  const std::string cls = classOf(a.text("type"));
  int block = 0;
  if (oneUse(doc, refs)) {
    block = doc.get(refObject(refs.front()))->block->block;
    mark(doc, block, cls);
  } else {
    const std::string name = a.text("name");
    if (blocks::find(doc, name)) throw std::runtime_error("there is a block called " + name + " already; choose another name");
    std::vector<ObjectId> picked;
    for (auto id : refs) picked.push_back(refObject(id));
    ObjectId cutter = kNoObject;
    if (cutsWalls(cls)) {
      cutter = refObject(a.objects("opening").front());
      if (std::find(picked.begin(), picked.end(), cutter) == picked.end()) picked.push_back(cutter);
    }
    std::vector<Object> parts;
    for (auto id : picked) {
      parts.push_back(*doc.get(id));
      if (id == cutter) parts.back().layer = openingLayer(doc);
    }
    Plane base = Plane::worldXY();
    base.origin = a.point("base");
    const LayoutId space = parts.front().space;
    block = blocks::define(doc, name, parts, base);
    for (auto id : picked) doc.remove(id);
    Object use = blocks::use(doc, block, blocks::onto(base));
    use.space = space;
    c.created.push_back(doc.add(std::move(use)));
    mark(doc, block, cls);
  }
  const Family f = *familyOf(blocks::find(doc, block));
  const Definition d = define(doc, f);
  if (d.def.is_null()) throw std::runtime_error("the family " + d.why);
  if (d.left) c.print(std::to_string(d.left) + (d.left == 1 ? " open surface stays" : " open surfaces stay") + " in the 3D family only");
  if (cutsWalls(cls))
    c.print("The solid that cuts the wall is on the layer " + std::string(kOpeningLayer) + ", which is off. It should be at least as deep as the wall.");
  c.resultMessage = "Family " + f.block->name + " made. " + toLibrary(c);
}

void editFamily(CommandContext& c) {
  const Answers a = c.a();
  Document& doc = c.doc();
  if (const auto editing = doc.state().blockEdit) {
    const BlockPtr b = blocks::find(doc, editing->block);
    if (!familyOf(b)) throw std::runtime_error("a block that is not a family is being edited; finish it with BlockEditEnd");
    const std::string name = b->name;
    const bool keep = a.text("keep") != "Cancel";
    blocks::endEdit(doc, keep);
    c.resultMessage = keep ? "Family " + name + " saved; every copy follows. " + toLibrary(c) : "The family is as it was";
    return;
  }
  const BlockPtr b = blocks::find(doc, a.text("family"));
  if (!familyOf(b)) throw std::runtime_error("there is no family called " + a.text("family"));
  // Edit where one of its copies is: the selected one, else one that shows, else a hidden one (placed in BIM).
  const auto uses = blocks::uses(doc, b->id);
  ObjectId at = kNoObject;
  for (auto id : uses)
    if (doc.selection().count(id)) at = id;
  for (auto id : uses)
    if (at == kNoObject && !doc.get(id)->hidden) at = id;
  if (at == kNoObject && !uses.empty()) at = uses.front();
  if (at == kNoObject) at = doc.add(blocks::use(doc, b->id, blocks::onto(Plane::worldXY())));
  const std::string name = b->name;
  blocks::beginEdit(doc, at);
  if (cutsWalls(familyOf(b)->cls)) c.print(std::string("What it cuts from the wall is on the layer ") + kOpeningLayer + "; turn that layer on to change it.");
  c.resultMessage = "Editing " + name + " in its exact shape. Change it, then run EditFamily again to save.";
}

// ---- placing copies of a family in the BIM model

struct Floor {
  std::string id;
  double elevation = 0;  // mm
};

void readModel(LapinEngine& lapin, std::vector<Floor>& floors, std::set<std::string>& ids) {
  for (auto& n : json::parse(lapin.nodes())) {
    if (!n.is_object() || !n.contains("id") || !n["id"].is_string()) continue;
    ids.insert(n["id"].get<std::string>());
    if (n.value("type", json()) != "IfcBuildingStorey") continue;
    Floor f{n["id"].get<std::string>(), 0};
    if (n.contains("props") && n["props"].contains("elevation") && n["props"]["elevation"].is_number()) f.elevation = 1000.0 * n["props"]["elevation"].get<double>();
    floors.push_back(f);
  }
  std::sort(floors.begin(), floors.end(), [](const Floor& a, const Floor& b) { return a.elevation < b.elevation; });
}

// Where a copy stands, as BIM can say it: a point, a turn about the vertical and whether it is mirrored.
struct Pose {
  Vec3 at;          // mm
  double turn = 0;  // degrees
  bool mirror = false;
  double scale[3] = {1, 1, 1};  // along its own width, depth and height
};
std::optional<Pose> poseOf(const Document& doc, const blocks::Matrix& m) {
  Vec3 x{m[0], m[4], m[8]}, y{m[1], m[5], m[9]};
  const Vec3 z{m[2], m[6], m[10]};
  constexpr double eps = 1e-6;
  Pose p;
  p.scale[0] = std::hypot(x.x, x.y), p.scale[1] = std::hypot(y.x, y.y), p.scale[2] = z.z;
  if (p.scale[0] < eps || p.scale[1] < eps || p.scale[2] < eps) return {};
  if (std::abs(z.x) > eps || std::abs(z.y) > eps || std::abs(x.z) > eps || std::abs(y.z) > eps) return {};   // tilted
  if (std::abs(x.x * y.x + x.y * y.y) > eps * p.scale[0] * p.scale[1]) return {};                              // sheared
  p.at = {m[3] * units::mm(doc), m[7] * units::mm(doc), m[11] * units::mm(doc)};
  p.turn = std::atan2(-y.x, y.y) * 180.0 / std::acos(-1.0);
  p.mirror = blocks::mirrored(m);
  return p;
}

void placeFamily(CommandContext& c) {
  const Answers a = c.a();
  Document& doc = c.doc();
  BimLink link = bimLink();
  if (!link.engine) throw std::runtime_error("open the BIM screen first, so that Lapin is running");
  LapinEngine& lapin = *link.engine;
  const auto wrong = syncFamilies(lapin, doc);
  for (auto& w : wrong) c.print(w);

  std::vector<Floor> floors;
  std::set<std::string> inModel;
  readModel(lapin, floors, inModel);
  const auto read = readParts(lapin);
  const auto parts = match(families(doc), read);
  // What each part was made, by axis: a copy scaled in 3D becomes one of that size.
  struct Made {
    std::string key;
    int axis;
    double size;
  };
  std::map<std::string, std::vector<Made>> sizes;
  for (auto& p : read) {
    const json bodies = p.def.value("bodies", json::array());
    if (bodies.empty()) continue;
    for (auto& s : bodies[0].value("stretch", json::array()))
      if (s.is_object() && s.value("to", json()).is_string()) sizes[p.id].push_back({s["to"].get<std::string>(), s.value("axis", "x")[0] - 'x', s.value("size", 0.0)});
  }

  struct Todo {
    ObjectId use;
    std::string part;
    Pose pose;
    std::string name;  // of a door or window family
    std::vector<Vec3> opening;
  };
  std::vector<Cut> cuts;  // doors and windows, new and already there
  std::vector<Todo> todo;
  std::vector<std::string> stays;
  int already = 0;
  for (auto ref : a.objects("obj")) {
    const ObjectId id = refObject(ref);
    const auto o = doc.get(id);
    const std::string label = "#" + std::to_string(id);
    const BlockPtr b = o->block ? blocks::find(doc, o->block->block) : nullptr;
    const auto family = familyOf(b);
    if (!family) {
      stays.push_back(label + " is not a copy of a family");
      continue;
    }
    const auto element = o->userText.find(kElementKey);
    const auto from = o->userText.find(kSourceKey);
    if (element != o->userText.end() && from != o->userText.end() && from->second == std::to_string(id) && inModel.count(element->second)) {
      ++already;
      if (cutsWalls(family->cls)) cuts.push_back({element->second, {}});  // moved in BIM since, perhaps to another wall
      continue;
    }
    const auto part = parts.find(b->id);
    const auto pose = poseOf(doc, o->block->at);
    if (part == parts.end()) stays.push_back(label + " " + b->name + ": the BIM library does not have this family");
    else if (!pose || o->space != 0) stays.push_back(label + " " + b->name + ": a family stands upright (it can be moved, turned, mirrored and made larger or smaller, not tilted)");
    else {
      todo.push_back({id, part->second.id, *pose, {}, {}});
      if (cutsWalls(family->cls)) todo.back().name = b->name, todo.back().opening = openingCorners(doc, *o);
    }
  }
  for (auto& s : stays) c.print(s);
  if (todo.empty() && cuts.empty()) throw std::runtime_error(already ? "already in the BIM model" : "nothing to place: pick copies of a family");

  std::vector<std::string> elements;
  lapin.call("doc.begin", json{{"label", "Place families from Design Studio"}}.dump());
  try {
    if (floors.empty()) {
      const json made = execute(lapin, "storey.create", {{"name", "Ground floor"}, {"elevation", 0.0}});
      floors.push_back({made.at("id").get<std::string>(), 0});
    }
    for (auto& t : todo) {
      Floor floor = floors.front();
      for (auto& f : floors)
        if (f.elevation <= t.pose.at.z + 100.0) floor = f;
      json args{{"typeId", t.part},
                      {"storeyId", floor.id},
                      {"at", {t.pose.at.x / 1000.0, t.pose.at.y / 1000.0}},
                      {"z", (t.pose.at.z - floor.elevation) / 1000.0},
                      {"rotation", t.pose.turn},
                      {"mirror", t.pose.mirror}};
      json values = json::object();
      if (std::abs(t.pose.scale[0] - 1) > 1e-6 || std::abs(t.pose.scale[1] - 1) > 1e-6 || std::abs(t.pose.scale[2] - 1) > 1e-6)
        if (const auto it = sizes.find(t.part); it != sizes.end())
          for (auto& s : it->second) values[s.key] = std::round(s.size * t.pose.scale[s.axis] * 1e6) / 1e6;
      if (!values.empty()) args["values"] = values;
      elements.push_back(execute(lapin, "studio.placePart", args).at("id").get<std::string>());
      if (!t.name.empty()) {
        execute(lapin, "element.setParam", {{"ids", {elements.back()}}, {"name", kFamilyParam}, {"kind", "text"}, {"value", t.name}});
        cuts.push_back({elements.back(), t.opening});
      }
    }
    if (!cuts.empty()) {
      for (auto& line : cutWalls(lapin, cuts)) c.print(line);
      listOpenings(lapin);
    }
    lapin.call("doc.commit", "{}");
  } catch (...) {
    try {
      lapin.call("doc.rollback", "{}");
    } catch (const std::exception&) {
    }
    throw;
  }

  // Like SendToLapin: the copy in 3D is hidden with a note of its element, and BIM shows it now.
  for (std::size_t i = 0; i < todo.size(); ++i) {
    Object o = *doc.get(todo[i].use);
    o.userText[kElementKey] = elements[i];
    o.userText[kSourceKey] = std::to_string(todo[i].use);
    o.userText[kOwnerKey] = "bim";
    o.hidden = 1;
    doc.replace(todo[i].use, o);
  }
  doc.keepBimModelInStep();
  if (link.done) link.done();
  c.resultMessage = "Placed " + std::to_string(todo.size()) + " in BIM" + (already ? ", " + std::to_string(already) + " already there" : "") +
                    (stays.empty() ? "" : ", " + std::to_string(stays.size()) + " left in 3D") + ". The 3D copies are hidden, not deleted (Show).";
}

// What the BIM screen last brought the library up to date with.
struct Seen {
  const LapinEngine* engine = nullptr;
  std::shared_ptr<const std::string> model;
  std::vector<BlockPtr> blocks;
};
Seen& seen() {
  static Seen s;
  return s;
}

}  // namespace

std::string familyClass(const BlockDef& block) {
  const auto f = familyOf(std::make_shared<const BlockDef>(block));
  return f ? f->cls : std::string();
}

std::string familyDefinition(const Document& doc, int block) {
  const auto f = familyOf(blocks::find(doc, block));
  if (!f) return {};
  Definition d = define(doc, *f);
  if (d.def.is_null()) return {};
  d.def["symbol"] = d.symbol;
  return d.def.dump();
}

std::vector<std::string> syncFamilies(LapinEngine& lapin, const Document& doc) {
  std::vector<std::string> wrong;
  const auto all = families(doc);
  if (all.empty()) return wrong;
  try {
    const auto matched = match(all, readParts(lapin));
    for (auto& f : all) {
      try {
        const Definition d = define(doc, f);
        if (d.def.is_null()) {
          wrong.push_back("Family " + f.block->name + " " + d.why);
          continue;
        }
        const std::string hash = hashOf(d.def.dump() + d.symbol.dump());
        const auto old = matched.find(f.block->id);
        if (old != matched.end() && old->second.hash == hash && old->second.name == f.block->name) continue;
        writePart(lapin, f, d, hash, old == matched.end() ? nullptr : &old->second);
      } catch (const std::exception& e) {
        wrong.push_back("Family " + f.block->name + " did not reach the BIM library: " + e.what());
      }
    }
  } catch (const std::exception& e) {
    wrong.push_back(std::string("The BIM library could not be read: ") + e.what());
  }
  return wrong;
}

std::vector<std::string> refreshFamilies(LapinEngine& lapin, const Document& doc) {
  Seen& s = seen();
  if (s.engine == &lapin && s.model == doc.bimModel() && s.blocks == doc.state().blocks) return {};
  s = {&lapin, doc.bimModel(), doc.state().blocks};
  return syncFamilies(lapin, doc);
}

void registerFamilyCommands() {
  static std::once_flag once;
  std::call_once(once, [] {
    onBimOpen([](LapinEngine&, Document&) { seen() = {}; });
    registerOpeningSteps();
    auto& registry = CommandRegistry::instance();
    auto add = [&](CommandDef d) {
      d.group = "BIM";
      d.persona = Persona::All;
      d.changesBim = true;
      registry.add(std::move(d));
    };
    {
      CommandDef d;
      d.name = "MakeFamily";
      d.help = "Make a furniture, fixture, door or window family from solids or a block; flat curves picked with them become its 2D symbol";
      const auto wanted = [](const Object& o) { return o.kind() != GeomKind::Empty && !o.detail && !o.clip; };
      const std::string prompt = "Solids (and 2D symbol curves) or one block for the family";
      d.inputs = {objectsInput(prompt, wanted)};
      d.next = [wanted, prompt](const Answers& a) -> std::optional<InputSpec> {
        if (!a.has("obj")) return objectsInput(prompt, wanted);
        if (!oneUse(a.doc, a.objects("obj"))) {
          if (!a.has("base")) return keyed(InputKind::Point, "base", "Insertion point: the spot on the floor it is placed by");
          if (!a.has("name")) return keyed(InputKind::Text, "name", "Name of the family", blocks::freeName(a.doc, "Family 01"));
        }
        if (!a.has("type")) {
          InputSpec s = keyed(InputKind::Choice, "type", "Type", types().front().first);
          for (auto& t : types()) s.choices.push_back(t.first);
          return s;
        }
        if (cutsWalls(classOf(a.text("type"))) && !oneUse(a.doc, a.objects("obj")) && !a.has("opening")) {
          InputSpec s = keyed(InputKind::Objects, "opening", "The solid that cuts the wall");
          s.filter = [](const Object& o) { return o.kind() == GeomKind::Solid || o.kind() == GeomKind::Mesh; };
          s.fresh = true;  // never the first of what was already picked
          return s;
        }
        return std::nullopt;
      };
      d.run = makeFamily;
      add(std::move(d));
    }
    {
      CommandDef d;
      d.name = "EditFamily";
      d.help = "Open a family's exact shape in 3D; run it again to save, and every copy follows";
      d.next = [](const Answers& a) -> std::optional<InputSpec> {
        if (a.doc.state().blockEdit) {
          if (a.has("keep")) return std::nullopt;
          InputSpec s = keyed(InputKind::Choice, "keep", "Keep the changes", "Save");
          s.choices = {"Save", "Cancel"};
          return s;
        }
        if (a.has("family")) return std::nullopt;
        InputSpec s = keyed(InputKind::Choice, "family", "Family to edit");
        for (auto& f : families(a.doc)) s.choices.push_back(f.block->name);
        for (auto id : a.doc.selection())
          if (auto o = a.doc.get(id); o && o->block)
            if (auto f = familyOf(blocks::find(a.doc, o->block->block))) s.defaultValue = f->block->name;
        if (s.defaultValue.empty() && !s.choices.empty()) s.defaultValue = s.choices.front();
        return s;
      };
      d.run = editFamily;
      add(std::move(d));
    }
    {
      CommandDef d;
      d.name = "PlaceFamily";
      d.help = "Put copies of a family placed here (with Insert, Copy or Array) into the BIM model as elements";
      const auto isUse = [](const Object& o) { return o.block.has_value(); };
      const std::string prompt = "Copies of families to place in BIM";
      d.inputs = {objectsInput(prompt, isUse)};
      d.next = [isUse, prompt](const Answers& a) -> std::optional<InputSpec> {
        if (!a.has("obj")) return objectsInput(prompt, isUse);
        return std::nullopt;
      };
      d.run = placeFamily;
      add(std::move(d));
    }
  });
}

}  // namespace ak::link
