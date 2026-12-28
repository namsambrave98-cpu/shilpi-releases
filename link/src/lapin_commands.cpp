// SendToLapin: walls, slabs and columns drawn in Design Studio become elements of the BIM model.
#include <akriti/link/lapin.hpp>
#include <akriti/link/bim_drawings.hpp>

#include <akriti/bim.hpp>
#include <akriti/link/bim_families.hpp>
#include <akriti/link/bim_make.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/units.hpp>

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iterator>
#include <locale>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::link {
namespace {

using json = nlohmann::json;

std::function<int()> gPort;
std::function<void()> gDone;

bool hasBody(const Object& o) {
  const auto k = o.kind();
  return !o.annotation && (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh);
}

// One command of Lapin's, on the open project.
json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
}

struct Floor {
  std::string id, name;
  double elevation = 0;  // mm
};

// The model's floors, and the ids of everything in it.
void readModel(LapinEngine& lapin, std::vector<Floor>& floors, std::set<std::string>& ids) {
  for (auto& n : json::parse(lapin.nodes())) {
    if (!n.is_object() || !n.contains("id") || !n["id"].is_string()) continue;
    ids.insert(n["id"].get<std::string>());
    if (n.value("type", json()) != "IfcBuildingStorey") continue;
    Floor f{n["id"].get<std::string>(), "", 0};
    if (n.contains("name") && n["name"].is_string()) f.name = n["name"];
    if (n.contains("props") && n["props"].contains("elevation") && n["props"]["elevation"].is_number()) f.elevation = 1000.0 * n["props"]["elevation"].get<double>();
    floors.push_back(std::move(f));
  }
  std::sort(floors.begin(), floors.end(), [](const Floor& a, const Floor& b) { return a.elevation < b.elevation; });
}

// The floor an object belongs on: the one at its own level's height (made when the model has none there),
// else the highest floor not above it. Floors that are there are never changed or removed.
Floor floorFor(LapinEngine& lapin, const Document& doc, const Object& o, std::vector<Floor>& floors) {
  const std::string level = o.bim->level;
  bool known = false;
  for (auto& l : bim::levels(doc)) known = known || l.name == level;
  if (known) {
    const double z = bim::elevationOf(doc, level);
    for (auto& f : floors)
      if (std::abs(f.elevation - z) < 10.0) return f;
    const json made = execute(lapin, "storey.create", {{"name", level}, {"elevation", z / 1000.0}});
    floors.push_back({made.value("id", ""), level, z});
    std::sort(floors.begin(), floors.end(), [](const Floor& a, const Floor& b) { return a.elevation < b.elevation; });
    return {made.value("id", ""), level, z};
  }
  if (floors.empty()) return {};  // Lapin makes one
  // A slab hangs below its floor, so it is its top that says which.
  const BBox box = measure::exactBox(o);
  const double z = (o.bim->ifcClass == "IfcSlab" ? box.max.z : box.min.z) * units::mm(doc) + 100.0;
  Floor best = floors.front();
  for (auto& f : floors)
    if (f.elevation <= z) best = f;
  return best;
}

// Why Lapin cannot take this object as it is; empty when it can.
std::string notSendable(const Object& o) {
  if (o.block) return "a block (explode it first)";
  if (o.kind() == GeomKind::Mesh) return "a mesh (Lapin takes closed solids)";
  if (o.kind() != GeomKind::Solid) return "not a closed solid";
  return {};
}

// One object as a STEP file in millimetres, base64: its triangles as a faceted solid. Lapin's reader
// draws every such face, which it cannot for some curved surfaces (a sphere's).
std::string stepOf(const Document& doc, const Object& o) {
  const Triangles t = lapinTriangles(doc, o);
  if (t.corners.empty()) throw std::runtime_error("#" + std::to_string(o.id) + " has no surface to send");
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(6);
  out << "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION((''),'2;1');\nFILE_NAME('','',(''),(''),'','','');\n"
         "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'));\nENDSEC;\nDATA;\n#1=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n";
  int next = 2;
  const int first = next;
  for (std::size_t i = 0; i < t.vertices.size(); i += 3)
    out << '#' << next++ << "=CARTESIAN_POINT('',(" << t.vertices[i] << ',' << t.vertices[i + 1] << ',' << t.vertices[i + 2] << "));\n";
  std::string faces;
  for (std::size_t i = 0; i < t.corners.size(); i += 3) {
    out << '#' << next << "=POLY_LOOP('',(#" << first + t.corners[i] << ",#" << first + t.corners[i + 1] << ",#" << first + t.corners[i + 2] << "));\n";
    out << '#' << next + 1 << "=FACE_OUTER_BOUND('',#" << next << ",.T.);\n";
    out << '#' << next + 2 << "=FACE('',(#" << next + 1 << "));\n";
    faces += (faces.empty() ? "#" : ",#") + std::to_string(next + 2);
    next += 3;
  }
  out << '#' << next << "=CLOSED_SHELL('',(" << faces << "));\n";
  out << '#' << next + 1 << "=FACETED_BREP('',#" << next << ");\nENDSEC;\nEND-ISO-10303-21;\n";
  const std::string bytes = out.str();
  return base64(bytes.data(), bytes.size());
}

// The element an object was sent as, if the model still has it. A copy of a sent object is not sent.
bool alreadySent(const Object& o, const std::set<std::string>& inModel) {
  const auto element = o.userText.find(kElementKey);
  const auto from = o.userText.find(kSourceKey);
  return element != o.userText.end() && from != o.userText.end() && from->second == std::to_string(o.id) && inModel.count(element->second);
}

struct Sent {
  ObjectId object = 0;
  std::string label, floor;
  std::vector<std::string> elements;
  int native = 0;
  std::string why;  // for what stayed a shape
};

// Nothing is deleted on either side: each solid is added to its floor as STEP, Lapin is asked to make it
// a real element, and the original is hidden with a note of which element it became. (An IFC import would
// replace the model's floors with the file's, and lose the empty ones.)
void sendToLapin(CommandContext& c) {
  Document& doc = c.doc();
  const std::set<ObjectId> picked(doc.selection().begin(), doc.selection().end());
  std::vector<ObjectId> ids;
  for (auto& [id, o] : doc.state().objects)
    if (o->bim && hasBody(*o) && !o->userText.count(bim::kViewKey) && (picked.empty() ? doc.isVisible(*o, {}) : picked.count(id) > 0)) ids.push_back(id);
  if (ids.empty())
    throw std::runtime_error("nothing to send: make walls, slabs or columns with the BIM tools, or give solids an IFC class (IfcClass)");

  const std::unique_ptr<LapinEngine> lapin = commandEngine();
  if (!lapin) throw std::runtime_error("open the BIM screen first, so that Lapin is running");

  std::vector<Floor> floors;
  std::set<std::string> inModel;
  readModel(*lapin, floors, inModel);

  std::vector<ObjectId> send;
  std::vector<std::string> stays;
  int already = 0;
  for (auto id : ids) {
    const Object& o = *doc.get(id);
    if (alreadySent(o, inModel)) ++already;
    else if (const std::string why = notSendable(o); !why.empty()) stays.push_back("#" + std::to_string(id) + " stays in 3D, not sent: " + why);
    else send.push_back(id);
  }
  if (send.empty()) {
    for (auto& s : stays) c.print(s);
    if (already) throw std::runtime_error("already in the BIM model; delete it there to send it again");
    throw std::runtime_error("nothing Lapin can take: it needs closed solids");
  }

  // All of it is one step on Lapin's side; a failure leaves the model as it was.
  std::vector<Sent> sent;
  lapin->call("doc.begin", json{{"label", "Send from Design Studio"}}.dump());
  try {
    json items = json::array();
    for (auto id : send) {
      const Object& o = *doc.get(id);
      Sent s;
      s.object = id;
      std::string cls = o.bim->ifcClass;
      s.label = !o.name.empty() ? o.name : (cls.rfind("Ifc", 0) == 0 ? cls.substr(3) : cls) + " " + std::to_string(id);
      const Floor floor = floorFor(*lapin, doc, o, floors);
      s.floor = floor.name;
      // Not asReferences: classify and convert reads a wall from the solid Lapin makes of the triangles,
      // and finds no prism in the same triangles kept as a reference.
      json args{{"data", stepOf(doc, o)}, {"name", "Design Studio.step"}};
      if (!floor.id.empty()) args["storeyId"] = floor.id;
      const json made = execute(*lapin, "studio.importStep", std::move(args));
      if (made.contains("ids"))
        for (auto& e : made["ids"]) s.elements.push_back(e.get<std::string>());
      if (s.elements.empty()) throw std::runtime_error("Lapin took nothing of #" + std::to_string(id));
      execute(*lapin, "group.remove", {{"ids", s.elements}});  // an import arrives grouped
      for (auto& e : s.elements) {
        execute(*lapin, "element.rename", {{"id", e}, {"name", s.label}});
        items.push_back({{"id", e}, {"class", cls}, {"native", true}});
      }
      sent.push_back(std::move(s));
    }
    const json classed = execute(*lapin, "studio.bimify", {{"items", items}});
    std::set<std::string> native;
    std::map<std::string, std::string> kept;
    if (classed.contains("converted"))
      for (auto& e : classed["converted"]) native.insert(e.get<std::string>());
    if (classed.contains("kept"))
      for (auto& k : classed["kept"]) kept[k.value("id", "")] = k.value("why", "");
    for (auto& s : sent)
      for (auto& e : s.elements) {
        if (native.count(e)) ++s.native;
        else if (s.why.empty()) s.why = kept.count(e) ? kept[e] : "Lapin has no real element for this class";
      }
    lapin->call("doc.commit", "{}");
  } catch (...) {
    try {
      lapin->call("doc.rollback", "{}");
    } catch (const std::exception&) {
    }
    throw;
  }

  int whole = 0;
  for (auto& s : sent) {
    Object o = *doc.get(s.object);
    o.userText[kElementKey] = s.elements.front();
    o.userText[kSourceKey] = std::to_string(s.object);
    const bool real = s.native == int(s.elements.size());
    o.userText[kOwnerKey] = real ? "bim" : "shilpi";
    o.hidden = 1;  // the BIM model shows it now; Show brings the original back
    doc.replace(s.object, o);
    whole += real;
    c.print("#" + std::to_string(s.object) + " " + s.label + (real ? ": BIM element" : ": kept as a shape (" + s.why + ")") + (s.floor.empty() ? "" : ", on " + s.floor));
  }
  for (auto& s : stays) c.print(s);
  // One Undo in 3D takes this back on both sides.
  doc.keepBimModelInStep();
  if (gDone) gDone();
  c.resultMessage = "Sent " + std::to_string(sent.size()) + " to BIM: " + std::to_string(whole) + " real BIM element" + (whole == 1 ? "" : "s") +
                    ", " + std::to_string(sent.size() - whole) + " kept as a shape" + (stays.empty() ? "" : ", " + std::to_string(stays.size()) + " not sent") +
                    (already ? ", " + std::to_string(already) + " already there" : "") + ". The originals are hidden, not deleted (Show).";
}

}  // namespace

Triangles lapinTriangles(const Document& doc, const Object& o) {
  Triangles out;
  if (o.shape.IsNull()) return out;
  BRepMesh_IncrementalMesh(o.shape, 0.5 / units::mm(doc));  // within half a millimetre
  const double mm = units::mm(doc);
  std::map<std::array<long long, 3>, int> seen;
  for (TopExp_Explorer f(o.shape, TopAbs_FACE); f.More(); f.Next()) {
    const TopoDS_Face face = TopoDS::Face(f.Current());
    TopLoc_Location where;
    const auto mesh = BRep_Tool::Triangulation(face, where);
    if (mesh.IsNull()) continue;
    auto corner = [&](int i) {
      const gp_Pnt p = mesh->Node(i).Transformed(where.Transformation());
      const std::array<long long, 3> key{std::llround(p.X() * mm * 1000), std::llround(p.Y() * mm * 1000), std::llround(p.Z() * mm * 1000)};
      const auto [at, added] = seen.emplace(key, int(out.vertices.size() / 3));
      if (added) out.vertices.insert(out.vertices.end(), {p.X() * mm, p.Y() * mm, p.Z() * mm});
      return at->second;
    };
    for (int t = 1; t <= mesh->NbTriangles(); ++t) {
      int a, b, c;
      mesh->Triangle(t).Get(a, b, c);
      if ((face.Orientation() == TopAbs_REVERSED) != where.Transformation().IsNegative()) std::swap(b, c);
      const int i = corner(a), j = corner(b), k = corner(c);
      if (i != j && j != k && i != k) out.corners.insert(out.corners.end(), {i, j, k});
    }
  }
  return out;
}

void setLapinHooks(std::function<int()> port, std::function<void()> done) {
  gPort = std::move(port);
  gDone = std::move(done);
}

std::pair<std::function<int()>, std::function<void()>> swapLapinHooks(std::function<int()> port, std::function<void()> done) {
  auto before = std::make_pair(std::move(gPort), std::move(gDone));
  gPort = std::move(port);
  gDone = std::move(done);
  return before;
}

std::unique_ptr<LapinEngine> commandEngine() {
  // The desktop app's engine is on 14912 (14913... for further windows), a development run on 47810.
  std::vector<int> ports{14912, 14913, 14914, 14915, 47810};
  if (gPort) ports = {gPort()};
  else if (const char* p = std::getenv("LAPIN_PORT")) ports = {std::atoi(p)};
  for (int port : ports)
    if (auto lapin = LapinEngine::connect(port)) return lapin;
  return nullptr;
}

void commandEngineChanged() {
  if (gDone) gDone();
}

void registerLapinCommands() {
  static std::once_flag once;
  std::call_once(once, [] {
    registerBimDrawingCommands();  // task E
    auto& registry = CommandRegistry::instance();
    auto add = [&](const char* name, const char* shortName, const char* help, void (*run)(CommandContext&)) {
      CommandDef d;
      d.name = name;
      d.aliases = {shortName};
      d.help = help;
      d.group = "BIM";
      d.persona = Persona::All;
      d.run = run;
      d.changesBim = true;
      registry.add(std::move(d));
    };
    registerFamilyCommands();
    addBimMakeCommands();
    add("SendToLapin", "ToLapin", "Add walls, slabs and columns drawn here (all, or the selected ones) to the BIM model as elements; nothing is deleted", sendToLapin);
  });
}

}  // namespace ak::link
