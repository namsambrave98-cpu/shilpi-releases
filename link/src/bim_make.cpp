// Task D (Make BIM element): 3D objects as linked BIM elements. See akriti/link/bim_make.hpp and
// the plan "Design Studio and BIM: how the modes should work together", sections 3 and 6.
#include <akriti/link/bim_make.hpp>

#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/units.hpp>

#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_OBB.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Trsf.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <stdexcept>
#include <set>

namespace ak::link {

void registerBimBackgroundCommand();  // bim_background.cpp

namespace {

using json = nlohmann::json;
constexpr const char* kLinkAttr = "shilpi";  // on an element's externalAttrs

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
}
json query(LapinEngine& lapin, const std::string& name, json args) {
  return json::parse(lapin.call("doc.query", json{{"name", name}, {"args", std::move(args)}}.dump()), nullptr, false);
}

bool hasBody(const Object& o) {
  const auto k = o.kind();
  return !o.annotation && !o.block && !o.userText.count(bim::kViewKey) &&
         (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh);
}

std::string text(const Object& o, const char* key) {
  const auto it = o.userText.find(key);
  return it == o.userText.end() ? std::string() : it->second;
}

// The element an object is linked to; empty for a copy of a linked object, which carries the note too.
std::string linkedElement(const Object& o) {
  return text(o, kSourceKey) == std::to_string(o.id) ? text(o, kElementKey) : std::string();
}

struct Model {
  std::set<std::string> ids;
  std::vector<std::pair<std::string, json>> linked;  // element id, what Design Studio wrote on it
  struct Floor {
    std::string id;
    double elevation = 0;  // mm
  };
  std::vector<Floor> floors;  // lowest first
};

Model readModel(LapinEngine& lapin) {
  Model m;
  for (auto& n : json::parse(lapin.nodes())) {
    if (!n.is_object() || !n.contains("id") || !n["id"].is_string()) continue;
    const std::string id = n["id"];
    m.ids.insert(id);
    const json props = n.value("props", json::object());
    if (n.value("type", json()) == "IfcBuildingStorey") {
      Model::Floor f{id, 0};
      if (props.contains("elevation") && props["elevation"].is_number()) f.elevation = 1000.0 * props["elevation"].get<double>();
      m.floors.push_back(std::move(f));
    }
    const auto extra = props.find("externalAttrs");
    if (extra != props.end() && extra->is_object() && extra->contains(kLinkAttr) && (*extra)[kLinkAttr].is_object())
      m.linked.emplace_back(id, (*extra)[kLinkAttr]);
  }
  std::sort(m.floors.begin(), m.floors.end(), [](auto& a, auto& b) { return a.elevation < b.elevation; });
  return m;
}

// Changes when the object's shape or place does, and not with how finely it happens to be meshed.
std::string fingerprint(const Document& doc, const Object& o) {
  std::uint64_t h = 1469598103934665603ull;
  auto mix = [&](double v) {
    const auto q = std::uint64_t(std::llround(v * 1000.0));
    for (int i = 0; i < 8; ++i) h = (h ^ ((q >> (8 * i)) & 0xff)) * 1099511628211ull;
  };
  const double mm = units::mm(doc);
  auto point = [&](const gp_Pnt& p) { mix(p.X() * mm), mix(p.Y() * mm), mix(p.Z() * mm); };
  if (o.kind() == GeomKind::Mesh) {
    const Triangles t = lapinTriangles(doc, o);
    for (double v : t.vertices) mix(v);
    for (int c : t.corners) mix(c);
  } else {
    for (TopExp_Explorer v(o.shape, TopAbs_VERTEX); v.More(); v.Next()) point(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
    for (TopExp_Explorer f(o.shape, TopAbs_FACE); f.More(); f.Next()) {
      GProp_GProps g;
      BRepGProp::SurfaceProperties(f.Current(), g);
      mix(g.Mass() * mm);
      point(g.CentreOfMass());
    }
  }
  char out[20];
  std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
  return out;
}

using Points = std::vector<Vec3>;  // metres, as Lapin says them

// The element's corners, in the order Lapin keeps them: moving or turning it does not reorder them.
Points corners(LapinEngine& lapin, const std::string& id) {
  Points out;
  const json r = query(lapin, "element.bodies", {{"ids", {id}}});
  if (!r.contains("elements")) return out;
  for (auto& e : r["elements"])
    for (auto& p : e.value("parts", json::array()))
      for (auto& v : p.value("vertices", json::array()))
        if (v.is_array() && v.size() == 3) out.push_back({v[0].get<double>(), v[1].get<double>(), v[2].get<double>()});
  return out;
}

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 product(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double size(const Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

// Three corners well apart and not in a line, to read the element's place from later.
json anchorsOf(const Points& p) {
  if (p.size() < 3) return nullptr;
  std::size_t b = 0, c = 0;
  double far = 0, wide = 0;
  for (std::size_t i = 1; i < p.size(); ++i)
    if (const double d = size(sub(p[i], p[0])); d > far) far = d, b = i;
  for (std::size_t i = 1; i < p.size(); ++i)
    if (const double a = size(product(sub(p[b], p[0]), sub(p[i], p[0]))); a > wide) wide = a, c = i;
  if (!b || !c || b == c) return nullptr;
  json out = json::array();
  for (std::size_t i : {std::size_t(0), b, c}) out.push_back({i, p[i].x, p[i].y, p[i].z});
  return out;
}

// How the element was moved and turned in BIM since `anchors` were noted, in metres. None when it
// was not; `other` when what it is now is no rigid move of what it was (mirrored or cut there).
std::optional<gp_Trsf> moveSince(const json& anchors, const Points& now, bool& other) {
  other = false;
  if (!anchors.is_array() || anchors.size() != 3) return std::nullopt;
  std::array<Vec3, 3> was, is;
  for (std::size_t k = 0; k < 3; ++k) {
    const auto& a = anchors[k];
    const std::size_t i = a[0].get<std::size_t>();
    if (i >= now.size()) return other = true, std::nullopt;
    was[k] = {a[1].get<double>(), a[2].get<double>(), a[3].get<double>()};
    is[k] = now[i];
  }
  double furthest = 0;
  for (std::size_t k = 0; k < 3; ++k) furthest = std::max(furthest, size(sub(is[k], was[k])));
  if (furthest < 1e-4) return std::nullopt;
  for (std::size_t i = 0; i < 3; ++i)
    if (std::abs(size(sub(is[i], is[(i + 1) % 3])) - size(sub(was[i], was[(i + 1) % 3]))) > 1e-3) return other = true, std::nullopt;
  auto frame = [](const std::array<Vec3, 3>& p) {
    Vec3 u = sub(p[1], p[0]), w = product(u, sub(p[2], p[0]));
    const double lu = size(u), lw = size(w);
    u = {u.x / lu, u.y / lu, u.z / lu}, w = {w.x / lw, w.y / lw, w.z / lw};
    return std::array<Vec3, 3>{u, product(w, u), w};
  };
  const auto a = frame(was), b = frame(is);
  auto axis = [](const Vec3& v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; };
  double r[3][3], t[3];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r[i][j] = axis(b[0], i) * axis(a[0], j) + axis(b[1], i) * axis(a[1], j) + axis(b[2], i) * axis(a[2], j);
  for (int i = 0; i < 3; ++i) t[i] = axis(is[0], i) - (r[i][0] * was[0].x + r[i][1] * was[0].y + r[i][2] * was[0].z);
  gp_Trsf out;
  out.SetValues(r[0][0], r[0][1], r[0][2], t[0], r[1][0], r[1][1], r[1][2], t[1], r[2][0], r[2][1], r[2][2], t[2]);
  return out;
}

// Gives an element the object's shape (a new element when `id` is empty), and notes on it what it
// was given. The id, name, tags and schedule row of an element already there stay.
std::string putShape(LapinEngine& lapin, const Document& doc, const Object& o, std::string id, const std::string& cls,
                     const std::string& floor, const std::string& name) {
  const Triangles t = lapinTriangles(doc, o);
  if (t.corners.empty()) throw std::runtime_error("#" + std::to_string(o.id) + " has no surface to make an element of");
  const json body{{"positions", t.vertices}, {"indices", t.corners}};
  json mark{{"object", o.id}, {"hash", fingerprint(doc, o)}};
  const json origin{{"at", {0, 0, 0}}};
  if (id.empty()) {
    json args{{"ifcClass", cls}, {"body", body}, {"units", "mm"}, {"name", name}, {"owner", "Design Studio"}, {"attrs", {{kLinkAttr, mark}}}};
    if (!floor.empty()) args["storey"] = floor;
    id = execute(lapin, "element.createBody", std::move(args)).value("id", "");
    if (id.empty()) throw std::runtime_error("Lapin made nothing of #" + std::to_string(o.id));
  } else {
    execute(lapin, "element.setBody", {{"id", id}, {"body", body}, {"units", "mm"}, {"placement", origin}, {"attrs", {{kLinkAttr, mark}}}});
  }
  // The corners as Lapin keeps them are only known once it has the body.
  mark["anchors"] = anchorsOf(corners(lapin, id));
  execute(lapin, "element.setBody", {{"id", id}, {"body", body}, {"units", "mm"}, {"placement", origin}, {"attrs", {{kLinkAttr, mark}}}});
  return id;
}

// An element kept without its link: the same body, where it is now.
void unlink(LapinEngine& lapin, const std::string& id) {
  const json r = query(lapin, "element.bodies", {{"ids", {id}}});
  json parts = json::array();
  for (auto& e : r.value("elements", json::array()))
    for (auto& p : e.value("parts", json::array())) {
      json faces = json::array();
      const json& v = p.at("vertices");
      auto loop = [&](const json& indices) {
        json out = json::array();
        for (auto& i : indices) out.push_back(v.at(i.get<std::size_t>()));
        return out;
      };
      for (auto& f : p.value("faces", json::array())) {
        json face{{"outer", loop(f.at("outer"))}};
        if (f.contains("holes")) {
          face["holes"] = json::array();
          for (auto& h : f["holes"]) face["holes"].push_back(loop(h));
        }
        faces.push_back(std::move(face));
      }
      parts.push_back({{"name", p.value("name", "Body")}, {"faces", std::move(faces)}});
    }
  if (parts.empty()) return;
  execute(lapin, "element.setBody", {{"id", id}, {"body", {{"parts", parts}}}, {"units", "m"}, {"placement", {{"at", {0, 0, 0}}}}, {"attrs", nullptr}});
}

// ---- the commands ------------------------------------------------------------------------------

// The engine of the file's model: the app's (or a script's) when there is one, else Lapin's own ports.
std::unique_ptr<LapinEngine> engine(std::function<void()>& done) {
  auto hooks = swapLapinHooks({}, {});
  const auto port = hooks.first;
  done = hooks.second;
  swapLapinHooks(std::move(hooks.first), std::move(hooks.second));
  std::vector<int> ports{14912, 14913, 14914, 14915, 47810};
  if (port) ports = {port()};
  else if (const char* p = std::getenv("LAPIN_PORT")) ports = {std::atoi(p)};
  for (int p : ports)
    if (auto lapin = LapinEngine::connect(p)) return lapin;
  throw std::runtime_error("open the BIM screen first, so that Lapin is running");
}

const std::vector<std::pair<std::string, std::string>> kTypes{
    {"Wall", "IfcWall"},       {"Slab", "IfcSlab"},       {"Column", "IfcColumn"},   {"Beam", "IfcBeam"},
    {"Roof", "IfcRoof"},       {"Stair", "IfcStair"},     {"Railing", "IfcRailing"}, {"Covering", "IfcCovering"},
    {"Member", "IfcMember"},   {"Plate", "IfcPlate"},     {"Furniture", "IfcFurniture"}, {"Other", "IfcBuildingElementProxy"}};

std::string wordOf(const std::string& cls) {
  for (auto& [word, c] : kTypes)
    if (cls == c) return word;
  return cls.rfind("Ifc", 0) == 0 ? cls.substr(3) : cls;
}

std::string oneWord(std::string s) {
  std::erase(s, ' ');
  return s;
}

InputSpec pickObjects() {
  InputSpec s;
  s.kind = InputKind::Objects;
  s.prompt = "Objects to make BIM elements of";
  s.filter = hasBody;
  s.minCount = 1;
  s.repeat = true;
  s.key = "objects";
  return s;
}

// After the objects: what Design Studio suggests, with Type and Floor to correct it before Enter.
std::optional<InputSpec> askMake(const Answers& a) {
  if (!a.has("objects")) return pickObjects();
  if (a.has("accept")) return std::nullopt;
  std::map<std::string, int> suggested;
  for (auto id : a.objects("objects"))
    if (const auto o = a.doc.get(refObject(id))) ++suggested[wordOf(suggestBimClass(a.doc, *o))];
  std::string said;
  for (auto& [word, n] : suggested) said += (said.empty() ? "" : ", ") + std::to_string(n) + " " + word;
  std::vector<std::string> types{"Auto"}, floors{"Auto"};
  for (auto& t : kTypes) types.push_back(t.first);
  for (auto& l : bim::levels(a.doc)) floors.push_back(oneWord(l.name));
  InputSpec s;
  s.kind = InputKind::Choice;
  s.choices = {"Accept"};
  s.defaultValue = "Accept";
  s.key = "accept";
  s.prompt = "Design Studio suggests: " + said + ". Press Enter to make, or set Type and Floor first";
  s.options = {OptionSpec::list("Type", types, "Auto"), OptionSpec::list("Floor", floors, "Auto")};
  for (auto& o : s.options) o.remember = false;
  s.review = s.window = true;
  s.words = {"Type", "Floor"};
  return s;
}

void makeBimElement(CommandContext& c) {
  Document& doc = c.doc();
  const std::string type = c.a().opt("Type").empty() ? "Auto" : c.a().opt("Type");
  const std::string floor = c.a().opt("Floor").empty() ? "Auto" : c.a().opt("Floor");
  const std::vector<ObjectId> picked = c.a().objects("objects");
  std::function<void()> done;
  auto lapin = engine(done);
  Model model = readModel(*lapin);

  struct Job {
    ObjectId id;
    std::string cls, level, label;
  };
  std::vector<Job> native, shaped;
  int already = 0;
  for (auto ref : picked) {
    const auto o = doc.get(refObject(ref));
    if (!o || !hasBody(*o)) continue;
    if (const std::string e = linkedElement(*o); !e.empty() && model.ids.count(e)) {
      ++already;
      continue;
    }
    Job j{o->id, type == "Auto" ? suggestBimClass(doc, *o) : std::string(), "", ""};
    for (auto& [word, cls] : kTypes)
      if (type == word) j.cls = cls;
    for (auto& l : bim::levels(doc))
      if (floor == oneWord(l.name)) j.level = l.name;
    if (floor != "Auto" && j.level.empty()) throw std::runtime_error("there is no floor " + floor);
    j.label = o->name.empty() ? wordOf(j.cls) + " " + std::to_string(o->id) : o->name;
    const bool simple = j.cls == "IfcWall" || j.cls == "IfcSlab" || j.cls == "IfcColumn" || j.cls == "IfcBeam";
    (simple && o->kind() == GeomKind::Solid ? native : shaped).push_back(std::move(j));
  }
  if (native.empty() && shaped.empty())
    throw std::runtime_error(already ? "already a BIM element; BimUpdate brings BIM up to date" : "nothing to make an element of");

  // The simple ones go as SendToLapin sends them; those Lapin cannot make real are linked as shapes.
  int real = 0;
  std::vector<std::string> wasShape;
  if (!native.empty()) {
    const CommandDef* send = CommandRegistry::instance().find("SendToLapin");
    if (!send) throw std::runtime_error("SendToLapin is not there");
    for (auto& j : native) {
      Object o = *doc.get(j.id);
      if (!o.bim) o.bim = BimComponent{};
      o.bim->ifcClass = j.cls;
      if (!j.level.empty()) o.bim->level = j.level;
      doc.replace(j.id, o);
    }
    doc.clearSelection();
    for (auto& j : native) doc.select(j.id);
    CommandContext inner(doc, c.cplane(), {}, [&c](const std::string& m) { c.print(m); });
    send->run(inner);
    model = readModel(*lapin);
    for (auto& j : native) {
      const Object o = *doc.get(j.id);
      if (text(o, kOwnerKey) == "bim") ++real;
      else wasShape.push_back(linkedElement(o)), shaped.push_back(j);
    }
  }

  if (!shaped.empty()) {
    lapin->call("doc.begin", json{{"label", "Make BIM element"}}.dump());
    try {
      for (auto& id : wasShape)
        if (model.ids.count(id)) execute(*lapin, "element.delete", {{"ids", {id}}});
      for (auto& j : shaped) {
        Object o = *doc.get(j.id);
        // The floor asked for, else the highest one not above the object's underside.
        const double z = j.level.empty() ? measure::exactBox(o).min.z * units::mm(doc) + 100.0 : bim::elevationOf(doc, j.level);
        std::string storey;
        for (auto& f : model.floors)
          if (j.level.empty() ? storey.empty() || f.elevation <= z : std::abs(f.elevation - z) < 10.0) storey = f.id;
        if (storey.empty() && !j.level.empty()) {
          storey = execute(*lapin, "storey.create", {{"name", j.level}, {"elevation", z / 1000.0}}).value("id", "");
          model.floors.push_back({storey, z});
          std::sort(model.floors.begin(), model.floors.end(), [](auto& a, auto& b) { return a.elevation < b.elevation; });
        }
        o.userText[kElementKey] = putShape(*lapin, doc, o, "", j.cls, storey, j.label);
        o.userText[kSourceKey] = std::to_string(o.id);
        o.userText[kOwnerKey] = "shilpi";
        o.hidden = 0;  // it is edited here
        doc.replace(j.id, o);
        c.print("#" + std::to_string(j.id) + " " + j.label + ": " + wordOf(j.cls) + " in BIM, edited here in 3D");
      }
      lapin->call("doc.commit", "{}");
    } catch (...) {
      try {
        lapin->call("doc.rollback", "{}");
      } catch (const std::exception&) {
      }
      throw;
    }
  }
  doc.keepBimModelInStep();
  if (done) done();
  c.resultMessage = "Made " + std::to_string(real + int(shaped.size())) + " BIM element" + (real + shaped.size() == 1 ? "" : "s") + ": " +
                    std::to_string(real) + " edited in BIM, " + std::to_string(shaped.size()) + " edited in 3D" +
                    (already ? ", " + std::to_string(already) + " already there" : "") + ".";
}

std::string goneText(const Document& doc, const BimLinkReport& r) {
  std::string s;
  if (!r.goneIn3d.empty()) s += std::to_string(r.goneIn3d.size()) + " deleted in 3D and still in BIM";
  if (!r.goneInBim.empty()) {
    s += (s.empty() ? "" : "; ") + std::string("deleted in BIM and still in 3D:");
    for (auto id : r.goneInBim) {
      const auto o = doc.get(id);
      s += " #" + std::to_string(id) + (o && !o->name.empty() ? " " + o->name : "");
    }
  }
  return s;
}

void bimUpdate(CommandContext& c) {
  std::function<void()> done;
  auto lapin = engine(done);
  const BimLinkReport r = syncBimLinks(*lapin, c.doc());
  for (auto& n : r.notes) c.print(n);
  if (r.updated || r.moved) {
    c.doc().keepBimModelInStep();
    if (done) done();
  }
  if (r.gone()) c.print(goneText(c.doc(), r) + ". BimDeleteGone removes the other side; BimKeepGone keeps it and drops the link.");
  c.resultMessage = "BIM: " + std::to_string(r.updated) + " updated from 3D, " + std::to_string(r.moved) + " moved in 3D to match";
}

void settle(CommandContext& c, bool remove) {
  std::function<void()> done;
  auto lapin = engine(done);
  const BimLinkReport r = syncBimLinks(*lapin, c.doc());
  for (auto& n : r.notes) c.print(n);
  if (!r.gone() && !r.updated && !r.moved) throw std::runtime_error("nothing was deleted on one side only");
  settleBimLinks(*lapin, c.doc(), r, remove);
  c.doc().keepBimModelInStep();
  if (done) done();
  c.resultMessage = std::string(remove ? "Deleted the other side of " : "Kept and unlinked ") + std::to_string(r.goneIn3d.size() + r.goneInBim.size());
}

}  // namespace

std::string suggestBimClass(const Document& doc, const Object& o) {
  if (o.shape.IsNull()) return "IfcBuildingElementProxy";
  const double mm = units::mm(doc);
  Bnd_OBB box;
  BRepBndLib::AddOBB(o.shape, box, false, true, false);
  if (box.IsVoid()) return "IfcBuildingElementProxy";
  std::array<std::pair<double, gp_XYZ>, 3> side{{{2 * box.XHSize() * mm, box.XDirection()},
                                                  {2 * box.YHSize() * mm, box.YDirection()},
                                                  {2 * box.ZHSize() * mm, box.ZDirection()}}};
  std::sort(side.begin(), side.end(), [](auto& a, auto& b) { return a.first < b.first; });
  const double thin = side[0].first, mid = side[1].first, longest = side[2].first;
  double fill = 1;
  if (o.kind() == GeomKind::Solid && thin > 0) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(o.shape, g);
    fill = std::abs(g.Mass()) * mm * mm * mm / (thin * mid * longest);
  }
  // Much of its box empty, and no bigger than a room's contents: a table, a chair, a basin.
  if (fill < 0.45 && longest < 3500) return "IfcFurniture";
  const double up = std::abs(side[0].second.Z()), along = std::abs(side[2].second.Z());
  if (longest >= 2 * mid && mid <= 1200) {  // a bar
    if (along > 0.99) return "IfcColumn";
    if (along < 0.05) return "IfcBeam";
    return "IfcMember";
  }
  if (thin <= 0.5 * mid && thin <= 1000 && mid >= 800) {  // a plate
    if (up < 0.05) return "IfcWall";
    if (up > 0.99) return "IfcSlab";
    return "IfcRoof";
  }
  return longest < 2500 ? "IfcFurniture" : "IfcBuildingElementProxy";
}

bool hasBimLinks(const Document& doc) {
  if (!bimBackgroundLayers(doc).empty()) return true;
  for (auto& [id, o] : doc.state().objects)
    if (o->userText.count(kElementKey)) return true;
  return false;
}

BimLinkReport syncBimLinks(LapinEngine& lapin, Document& doc) {
  BimLinkReport r;
  const Model model = readModel(lapin);
  const double mm = units::mm(doc);
  for (auto& [id, mark] : model.linked) {
    const ObjectId from = mark.value("object", ObjectId(0));
    const auto o = doc.get(from);
    if (!o || linkedElement(*o) != id) {
      r.goneIn3d.push_back(id);
      continue;
    }
    if (!hasBody(*o)) continue;
    try {
      bool other = false;
      const auto move = moveSince(mark.value("anchors", json()), corners(lapin, id), other);
      const bool edited = mark.value("hash", "") != fingerprint(doc, *o);
      if (move) {
        gp_Trsf t = *move;
        t.SetTranslationPart(gp_Vec(t.TranslationPart() * (1000.0 / mm)));
        Object now = *o;
        const NamedShape moved = geom::transform({now.shape, now.names}, t);
        now.shape = moved.shape, now.names = moved.names;
        Transaction tx(doc, "Move from BIM");
        doc.replace(from, now);
        ++r.moved;
      }
      if (edited || move) putShape(lapin, doc, *doc.get(from), id, "", "", "");
      if (edited) ++r.updated;
      if (other && !edited)
        r.notes.push_back("#" + std::to_string(from) + " was mirrored or cut in BIM, which cannot be carried back to 3D");
    } catch (const std::exception& e) {
      r.notes.push_back("#" + std::to_string(from) + ": " + e.what());
    }
  }
  for (auto& [id, o] : doc.state().objects)
    if (const std::string e = linkedElement(*o); !e.empty() && !model.ids.count(e)) r.goneInBim.push_back(id);
  return r;
}

void settleBimLinks(LapinEngine& lapin, Document& doc, const BimLinkReport& report, bool remove) {
  if (!report.goneIn3d.empty()) {
    if (remove) execute(lapin, "element.delete", {{"ids", report.goneIn3d}});
    else
      for (auto& id : report.goneIn3d) unlink(lapin, id);
  }
  Transaction tx(doc, remove ? "Delete with BIM" : "Unlink from BIM");
  for (auto id : report.goneInBim) {
    if (!doc.get(id)) continue;
    if (remove) {
      doc.remove(id);
      continue;
    }
    Object o = *doc.get(id);
    o.userText.erase(kElementKey), o.userText.erase(kSourceKey), o.userText.erase(kOwnerKey);
    o.hidden = 0;
    doc.replace(id, o);
  }
}

void addBimMakeCommands() {
  static std::once_flag once;
  std::call_once(once, [] {
    auto& registry = CommandRegistry::instance();
    auto command = [](const char* name, const char* help, void (*run)(CommandContext&)) {
      CommandDef d;
      d.name = name;
      d.help = help;
      d.group = "BIM";
      d.persona = Persona::All;
      d.run = run;
      d.changesBim = true;
      return d;
    };
    CommandDef make = command("MakeBimElement",
                              "Make 3D objects BIM elements that stay linked: simple walls, slabs, columns and beams become real ones, "
                              "other shapes are edited in 3D and BIM follows",
                              makeBimElement);
    make.aliases = {"MakeBim"};
    make.inputs = {pickObjects()};
    make.next = askMake;
    registry.add(std::move(make));
    registry.add(command("BimUpdate", "Bring linked BIM elements up to date with their 3D objects, and 3D objects with moves made in BIM", bimUpdate));
    registry.add(command("BimDeleteGone", "Delete the other side of what was deleted in 3D only or in BIM only",
                         [](CommandContext& c) { settle(c, true); }));
    registry.add(command("BimKeepGone", "Keep the other side of what was deleted in 3D only or in BIM only, and drop the link",
                         [](CommandContext& c) { settle(c, false); }));
    registerBimBackgroundCommand();
  });
}

void registerBimMakeCommands() { registerLapinCommands(); }

}  // namespace ak::link
