// 2D and BIM both ways. See akriti/link/bim_drawings.hpp.
// Lapin does the converting (drafting.convert) and the plans (export.dxf of a floor's plan);
// Design Studio passes the drawing's flat curves in, and keeps which element each line is.
#include <akriti/link/bim_drawings.hpp>

#include <akriti/bim.hpp>
#include <akriti/bim_plans.hpp>
#include <akriti/commands.hpp>
#include <akriti/link/loopback.hpp>
#include <akriti/onefile.hpp>
#include <akriti/units.hpp>

#include <akriti/draft/entity.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::link {
namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

std::string trimmed(const std::string& s) {
  const auto a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// ---- Lapin ------------------------------------------------------------------------------------------------------

struct Floor {
  std::string id, name;
  double elevation = 0;  // mm
};

std::vector<Floor> floorsOf(const json& nodes) {
  std::vector<Floor> floors;
  for (auto& n : nodes) {
    if (!n.is_object() || n.value("type", json()) != "IfcBuildingStorey" || !n.contains("id")) continue;
    Floor f{n["id"].get<std::string>(), "", 0};
    if (n.contains("name") && n["name"].is_string()) f.name = n["name"];
    if (n.contains("props") && n["props"].contains("elevation") && n["props"]["elevation"].is_number()) f.elevation = 1000.0 * n["props"]["elevation"].get<double>();
    floors.push_back(std::move(f));
  }
  std::sort(floors.begin(), floors.end(), [](const Floor& a, const Floor& b) { return a.elevation < b.elevation; });
  return floors;
}

// The floors as they are now. A connection that has been open a while first hands over the changes
// others made since its last call, which nodes() counts in; a second look is free of them.
std::vector<Floor> floorsNow(LapinEngine& lapin) {
  lapin.nodes();
  return floorsOf(json::parse(lapin.nodes()));
}

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
}

// The DXF Lapin writes of a floor's plan, each line carrying its element (the BIM round-trip profile).
std::string planDxf(LapinEngine& lapin, const std::string& floor) {
  std::random_device rd;
  const fs::path file = fs::temp_directory_path() / ("design-studio-plan-" + std::to_string(rd()) + std::to_string(rd()) + ".dxf");
  struct Remove {
    const fs::path& p;
    ~Remove() {
      std::error_code ec;
      fs::remove(p, ec);
    }
  } remove{file};
  const auto u8 = file.u8string();
  lapin.call("export.dxf", json{{"id", "plan:" + floor}, {"profile", "round-trip"}, {"path", std::string(u8.begin(), u8.end())}}.dump());
  std::ifstream in(file, std::ios::binary);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

// The hooks SendToLapin was given: which engine holds the open file's model, and how to take it back.
std::pair<std::function<int()>, std::function<void()>> hooks() {
  auto h = swapLapinHooks({}, {});
  swapLapinHooks(h.first, h.second);
  return h;
}

std::unique_ptr<LapinEngine> openEngine() {
  const auto h = hooks();
  // The desktop app's engine is on 14912 (14913... for further windows), a development run on 47810.
  std::vector<int> ports{14912, 14913, 14914, 14915, 47810};
  if (h.first) ports = {h.first()};
  else if (const char* p = std::getenv("LAPIN_PORT")) ports = {std::atoi(p)};
  for (int port : ports)
    if (auto lapin = LapinEngine::connect(port)) return lapin;
  throw std::runtime_error("open the BIM screen first, so that Lapin is running");
}

// ---- the drawing's curves ---------------------------------------------------------------------------------------

struct Source {
  ObjectId object = 0;
  json shape;  // Lapin's, in metres
};

json point(draft::P2 p) { return json::array({p.x, p.y}); }

// A spline, or a curve that is no drafting entity of its own: points along it.
json sampled(const TopoDS_Shape& shape, double perMetre) {
  json pts = json::array();
  auto walk = [&](const TopoDS_Edge& edge) {
    BRepAdaptor_Curve c(edge);
    const bool back = edge.Orientation() == TopAbs_REVERSED;
    const int n = c.GetType() == GeomAbs_Line ? 1 : 32;
    for (int i = pts.empty() ? 0 : 1; i <= n; ++i) {
      const double f = double(back ? n - i : i) / n;
      const gp_Pnt p = c.Value(c.FirstParameter() + f * (c.LastParameter() - c.FirstParameter()));
      pts.push_back(json::array({p.X() / perMetre, p.Y() / perMetre}));
    }
  };
  TopoDS_Shape s = shape;
  while (s.ShapeType() == TopAbs_COMPOUND && TopoDS_Iterator(s).More()) s = TopoDS_Iterator(s).Value();
  if (s.ShapeType() == TopAbs_EDGE) walk(TopoDS::Edge(s));
  else if (s.ShapeType() == TopAbs_WIRE)
    for (BRepTools_WireExplorer w(TopoDS::Wire(s)); w.More(); w.Next()) walk(w.Current());
  bool closed = false;
  if (pts.size() > 3) {
    const double dx = pts.front()[0].get<double>() - pts.back()[0].get<double>(), dy = pts.front()[1].get<double>() - pts.back()[1].get<double>();
    closed = std::hypot(dx, dy) < 1e-6;
    if (closed) pts.erase(pts.size() - 1);
  }
  return {{"type", "polyline"}, {"pts", std::move(pts)}, {"closed", closed}};
}

// The object as one of Lapin's shapes; nothing for what is not a flat curve of the drawing (a block, a text,
// a hatch, a solid ...).
std::optional<json> shapeFor(const Object& o, double perMetre) {
  if (o.annotation || o.block || o.shape.IsNull() || o.bim) return std::nullopt;
  // What the drafting screen only shows (letters, hatch lines, block inserts) is a locked bundle of edges.
  if (o.locked && o.shape.ShapeType() == TopAbs_COMPOUND) return std::nullopt;
  const auto e = onefile::entityOf(o, perMetre);
  if (!e || e->v.empty()) return std::nullopt;
  using draft::EType;
  switch (e->type) {
    case EType::Line:
      if (e->v.size() < 2) return std::nullopt;
      return json{{"type", "line"}, {"a", point(e->v[0].p)}, {"b", point(e->v[1].p)}};
    case EType::Circle: return json{{"type", "circle"}, {"c", point(e->v[0].p)}, {"r", e->radius}};
    case EType::Arc: return json{{"type", "arc"}, {"c", point(e->v[0].p)}, {"r", e->radius}, {"start", e->a0}, {"end", e->a1}};
    case EType::Ellipse: {
      const bool whole = std::fabs(e->a1 - e->a0 - 2 * draft::kPi) < 1e-9;
      return json{{"type", "ellipse"}, {"c", point(e->v[0].p)}, {"m", point(e->major)}, {"ratio", e->ratio},
                  {"start", whole ? 0 : e->a0}, {"end", whole ? 0 : e->a1}};
    }
    case EType::Polyline: {
      json pts = json::array(), bulges = json::array();
      for (auto& v : e->v) pts.push_back(point(v.p)), bulges.push_back(v.bulge);
      return json{{"type", "polyline"}, {"pts", pts}, {"closed", e->closed}, {"bulges", bulges}};
    }
    case EType::Spline: return sampled(o.shape, perMetre);
    default: return std::nullopt;
  }
}

std::string shownName(const Document& doc, LayerId id) {
  const std::string path = doc.layerPath(id);
  return path.empty() ? std::string("Default") : path;
}

std::optional<LayerId> layerNamed(const Document& doc, const std::string& name) {
  const std::string want = lower(name);
  for (auto& l : doc.state().layers)
    if (lower(doc.layerPath(l.id)) == want) return l.id;
  for (auto& l : doc.state().layers)
    if (lower(l.name) == want) return l.id;
  return std::nullopt;
}

// Already made into an element that the model still has.
bool made(const Object& o, const std::set<std::string>& inModel) {
  const auto element = o.userText.find(kElementKey);
  const auto from = o.userText.find(kSourceKey);
  return element != o.userText.end() && from != o.userText.end() && from->second == std::to_string(o.id) && inModel.count(element->second);
}

// ---- LayersToBim ------------------------------------------------------------------------------------------------

std::string plural(int n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// `countOnly`: everything is made to count it, and taken back.
void layersToBim(CommandContext& c, bool countOnly) {
  Document& doc = c.doc();
  std::string given = c.has(0) ? trimmed(c.text(0)) : std::string();
  std::string onFloor = c.has(1) ? trimmed(c.text(1)) : std::string();
  // A list typed with spaces and no quotes arrives in two parts.
  if (onFloor.find(':') != std::string::npos) given += "," + onFloor, onFloor.clear();

  std::vector<std::pair<std::string, std::string>> choices;
  if (!given.empty()) choices = readLayerChoices(given);
  else {
    const auto kept = rememberedLayerChoices();
    for (auto& l : doc.state().layers)
      if (const auto k = kept.find(lower(doc.layerPath(l.id))); k != kept.end()) choices.emplace_back(doc.layerPath(l.id), k->second);
  }
  choices.erase(std::remove_if(choices.begin(), choices.end(), [](auto& p) { return p.second == "nothing"; }), choices.end());
  if (choices.empty()) throw std::runtime_error("say what each layer becomes, as A-WALL:walls, A-FLOOR:floor, S-COLS:columns");

  const double perMetre = 1000.0 / units::mm(doc);
  auto lapin = openEngine();
  std::set<std::string> inModel;
  const json nodes = json::parse(lapin->nodes());
  for (auto& n : nodes)
    if (n.is_object() && n.contains("id") && n["id"].is_string()) inModel.insert(n["id"].get<std::string>());

  struct Job {
    std::string layer, target;
    std::vector<Source> sources;
    int other = 0, already = 0, converted = 0, elements = 0, left = 0;
    std::string why;
  };
  std::vector<Job> jobs;
  int curves = 0, already = 0;
  for (auto& [name, target] : choices) {
    const auto id = layerNamed(doc, name);
    if (!id) throw std::runtime_error("there is no layer " + name);
    Job job{shownName(doc, *id), target, {}};
    for (auto& [oid, o] : doc.state().objects) {
      if (o->layer != *id || o->hidden || o->userText.count(bim::kViewKey) || o->space != 0 || o->detail) continue;  // what is hidden is not in the window's count either
      if (made(*o, inModel)) {
        ++job.already, ++already;
      } else if (auto shape = shapeFor(*o, perMetre)) {
        job.sources.push_back({oid, std::move(*shape)});
      } else {
        ++job.other;
      }
    }
    curves += int(job.sources.size());
    jobs.push_back(std::move(job));
  }
  if (!curves) {
    for (auto& j : jobs)
      c.print(j.layer + ": nothing to convert" + (j.already ? ", " + plural(j.already, "line") + " already in BIM" : std::string()) +
              (j.other ? ", " + plural(j.other, "block, text or hatch") + " (not converted)" : std::string()));
    throw std::runtime_error(already ? "these layers are in BIM already; delete the elements there to make them again"
                                     : "these layers have no lines, arcs or outlines to convert");
  }

  std::string floorName, floorId;
  int total = 0;
  // One step on Lapin's side; counting takes all of it back again.
  lapin->call("doc.begin", json{{"label", "Layers from Design Studio"}}.dump());
  try {
    std::vector<Floor> floors = floorsOf(nodes);
    std::string want = onFloor.empty() ? bim::currentLevel(doc) : onFloor;
    const Floor* found = nullptr;
    for (auto& f : floors)
      if (lower(f.name) == lower(want)) found = &f;
    if (!found && onFloor.empty() && !floors.empty()) found = &floors.front();
    if (found) {
      floorName = found->name, floorId = found->id;
    } else {
      bool known = false;
      for (auto& l : bim::levels(doc))
        if (lower(l.name) == lower(want)) known = true, want = l.name;
      // A floor at that height is that floor, whatever it is called in BIM: no second one over it.
      if (known)
        for (auto& f : floors)
          if (std::abs(f.elevation - bim::elevationOf(doc, want)) < 1.0) found = &f;
      if (!known) {
        std::string names;
        for (auto& f : floors) names += (names.empty() ? "" : ", ") + f.name;
        throw std::runtime_error("there is no floor " + want + (names.empty() ? std::string() : "; the floors are " + names));
      }
      if (found) {
        floorName = found->name, floorId = found->id;
      } else {
        const json storey = execute(*lapin, "storey.create", {{"name", want}, {"elevation", bim::elevationOf(doc, want) / 1000.0}});
        floorName = want, floorId = storey.value("id", "");
      }
    }
    const std::string view = "plan:" + floorId;

    for (auto& job : jobs) {
      for (auto& s : job.sources) {
        const json drawn = execute(*lapin, "drafting.draw", {{"viewId", view}, {"layer", "0"}, {"shape", s.shape}});
        const std::string draftId = drawn.at("ids").at(0).get<std::string>();
        const json args{{"viewId", view}, {"ids", json::array({draftId})}, {"converter", job.target}, {"options", json::object()}};
        const json preview = json::parse(lapin->call("doc.query", json{{"name", "drafting.convertPreview"}, {"args", args}}.dump()));
        const json& shape = preview.at("shapes").at(0);
        if (shape.contains("error") && shape["error"].is_string()) {
          ++job.left;
          if (job.why.empty()) job.why = shape["error"].get<std::string>();
          execute(*lapin, "element.delete", {{"ids", json::array({draftId})}});
          continue;
        }
        json converting = args;
        converting["keep"] = false;
        const json result = execute(*lapin, "drafting.convert", std::move(converting));
        const json ids = result.value("ids", json::array());
        ++job.converted;
        job.elements += int(ids.size());
        total += int(ids.size());
        if (!countOnly && !ids.empty()) {
          Object o = *doc.get(s.object);
          o.userText[kElementKey] = ids.front().get<std::string>();
          o.userText[kSourceKey] = std::to_string(s.object);
          o.userText[kOwnerKey] = "bim";
          doc.replace(s.object, o);
        }
      }
    }
    lapin->call(countOnly || !total ? "doc.rollback" : "doc.commit", "{}");
  } catch (...) {
    try {
      lapin->call("doc.rollback", "{}");
    } catch (const std::exception&) {
    }
    throw;
  }

  for (auto& j : jobs) {
    std::string line = j.layer + " to " + j.target + ": " + plural(j.converted, "line") + (countOnly ? " would make " : " made ") + plural(j.elements, "element");
    if (j.left) line += "; " + std::to_string(j.left) + " left (" + j.why + ")";
    if (j.already) line += "; " + std::to_string(j.already) + " already in BIM";
    if (j.other) line += "; " + plural(j.other, "block, text or hatch") + " not converted";
    c.print(line);
  }
  if (countOnly) {
    c.resultMessage = "Would make " + plural(total, "BIM element") + " on " + floorName + ". Nothing was changed.";
    return;
  }
  if (!total) throw std::runtime_error("Lapin could make nothing of these lines");

  // One Undo here takes this back on both sides.
  doc.keepBimModelInStep();
  rememberLayerChoices(choices);
  const auto done = hooks().second;
  std::vector<std::pair<bim::Storey, std::string>> plans;
  for (auto& f : floorsOf(json::parse(lapin->nodes()))) plans.push_back({{f.name, f.elevation}, planDxf(*lapin, f.id)});
  if (done) {
    for (auto& [storey, dxf] : plans) bim::offerPlan(storey.name, dxf);
    done();
  }
  for (auto& [storey, dxf] : plans) bim::placePlan(doc, storey, dxf);
  c.resultMessage = "Made " + plural(total, "BIM element") + " on " + floorName + ". The drawing's lines are kept.";
}

void bimPlans(CommandContext& c) {
  auto lapin = openEngine();
  const int changed = refreshBimPlans(*lapin, c.doc());
  c.resultMessage = changed ? "BIM plan drawn for " + plural(changed, "floor") : std::string("The BIM plans are up to date");
}

fs::path choicesFile() { return fs::u8path(userFolder()) / "bim-layers.json"; }

}  // namespace

const std::vector<std::pair<std::string, std::string>>& bimLayerTargets() {
  static const std::vector<std::pair<std::string, std::string>> targets{
      {"nothing", "Nothing"}, {"walls", "Walls"},     {"floor", "Floor"},     {"columns", "Columns"}, {"beams", "Beams"},
      {"stair", "Stair"},     {"railing", "Railing"}, {"ceiling", "Ceiling"}, {"roof", "Roof"},       {"room", "Room"}};
  return targets;
}

std::string bimLayerTarget(const std::string& word) {
  std::string w = lower(trimmed(word));
  if (w == "none" || w == "skip" || w == "-") w = "nothing";
  if (w == "slab" || w == "slabs" || w == "floors") w = "floor";
  if (w == "wall" || w == "column" || w == "beam") w += "s";
  if (w == "stairs" || w == "railings" || w == "ceilings" || w == "roofs" || w == "rooms") w.pop_back();
  for (auto& [key, label] : bimLayerTargets())
    if (key == w) return key;
  return {};
}

std::vector<std::pair<std::string, std::string>> readLayerChoices(const std::string& text) {
  std::vector<std::pair<std::string, std::string>> out;
  std::string part;
  std::istringstream in(text);
  std::string all = text;
  std::replace(all.begin(), all.end(), ';', ',');
  in.str(all);
  while (std::getline(in, part, ',')) {
    part = trimmed(part);
    if (part.empty()) continue;
    const auto at = part.rfind(':');
    if (at == std::string::npos || at == 0) throw std::runtime_error("\"" + part + "\": write each layer as name:what, for example A-WALL:walls");
    const std::string layer = trimmed(part.substr(0, at)), target = bimLayerTarget(part.substr(at + 1));
    if (layer.empty() || target.empty()) {
      std::string can;
      for (auto& [key, label] : bimLayerTargets()) can += (can.empty() ? "" : ", ") + key;
      throw std::runtime_error("\"" + part + "\": a layer can become " + can);
    }
    out.emplace_back(layer, target);
  }
  return out;
}

std::map<std::string, std::string> rememberedLayerChoices() {
  std::map<std::string, std::string> out;
  try {
    std::ifstream in(choicesFile(), std::ios::binary);
    if (!in) return out;
    const json j = json::parse(in, nullptr, false);
    if (j.is_object())
      for (auto& [k, v] : j.items())
        if (v.is_string() && !bimLayerTarget(v.get<std::string>()).empty()) out[k] = bimLayerTarget(v.get<std::string>());
  } catch (const std::exception&) {  // a list that cannot be read is no list
  }
  return out;
}

void rememberLayerChoices(const std::vector<std::pair<std::string, std::string>>& choices) {
  auto all = rememberedLayerChoices();
  for (auto& [layer, target] : choices) all[lower(layer)] = target;
  try {
    const auto u8 = choicesFile().u8string();
    writePrivateFile(std::string(u8.begin(), u8.end()), json(all).dump(1));
  } catch (const std::exception&) {  // not remembering is no reason to fail
  }
}

int refreshBimPlans(LapinEngine& engine, Document& doc) {
  int changed = 0;
  for (auto& f : floorsNow(engine))
    changed += bim::placePlan(doc, {f.name, f.elevation}, planDxf(engine, f.id));
  return changed;
}

void offerBimPlans(LapinEngine& engine) {
  for (auto& f : floorsNow(engine)) bim::offerPlan(f.name, planDxf(engine, f.id));
}

void registerBimDrawingCommands() {
  static std::once_flag once;
  std::call_once(once, [] {
    auto& registry = CommandRegistry::instance();
    InputSpec layers;
    layers.kind = InputKind::Text;
    layers.prompt = "Layers and what each becomes, as A-WALL:walls,A-FLOOR:floor (Enter for the choices used before)";
    layers.minCount = 0;
    InputSpec floor;
    floor.kind = InputKind::Text;
    floor.prompt = "Floor (Enter for the current one)";
    floor.minCount = 0;
    {
      CommandDef d;
      d.name = "LayersToBim";
      d.aliases = {"L2B"};
      d.help = "Make BIM walls, floors, columns and more from the lines of drawing layers, as \"A-WALL:walls,A-FLOOR:floor\", on a floor";
      d.group = "BIM";
      d.persona = Persona::All;
      d.inputs = {layers, floor};
      d.run = [](CommandContext& c) { layersToBim(c, false); };
      d.changesBim = true;
      registry.add(std::move(d));
    }
    {
      CommandDef d;
      d.name = "LayersToBimCount";
      d.help = "Say what LayersToBim would make, and change nothing";
      d.group = "BIM";
      d.persona = Persona::All;
      d.inputs = {layers, floor};
      d.run = [](CommandContext& c) { layersToBim(c, true); };
      d.changesBim = true;
      registry.add(std::move(d));
    }
    {
      CommandDef d;
      d.name = "BimPlans";
      d.help = "Draw the BIM model's plan of each floor on its locked layer, for the 2D screen";
      d.group = "BIM";
      d.persona = Persona::All;
      d.run = bimPlans;
      d.changesBim = true;
      registry.add(std::move(d));
    }
    onBimOpen([](LapinEngine&, Document&) { bim::forgetOfferedPlans(); });
    onBimLeaveLast([](LapinEngine& lapin, Document& doc) {
      // A changed model is drawn anew just after this (bim::showModel): hand it the plans. Else draw them here.
      const bool changed = lapin.state().dirty;
      bim::forgetOfferedPlans();
      for (auto& f : floorsNow(lapin)) {
        if (changed) bim::offerPlan(f.name, planDxf(lapin, f.id));
        else bim::placePlan(doc, {f.name, f.elevation}, planDxf(lapin, f.id));
      }
    });
  });
}

}  // namespace ak::link
