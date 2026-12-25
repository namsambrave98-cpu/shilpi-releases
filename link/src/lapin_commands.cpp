// SendToLapin and GetFromLapin: Shilpi's BIM objects into the open Lapin as its own walls,
// slabs and columns, and Lapin's elements (doors, windows, the cut walls) back into Shilpi.
// An object and its Lapin element are matched by their IFC GlobalId.
#include <akriti/link/lapin.hpp>

#include <akriti/bim.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/units.hpp>

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>

namespace ak::link {
namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

constexpr const char* kFromLapin = "lapin";  // user text on objects made in Lapin

class Lapin {
 public:
  Lapin() {
    std::vector<int> ports;
    if (const char* p = std::getenv("LAPIN_PORT")) ports.push_back(std::atoi(p));
    // The desktop app's engine is on 14912 (14913... for further windows), a development run on 47810.
    else ports = {14912, 14913, 14914, 14915, 47810};
    for (int port : ports) {
      socket_ = LapinSocket::open(port, 300);
      if (!socket_) continue;
      try {
        if (call("engine.hello", json::object(), 3000).value("engine", "") == "lapin") return;
      } catch (const std::exception&) {
      }
      socket_.reset();
    }
    throw std::runtime_error("Lapin is not open. Start Lapin (free, lapinbim.com) on this computer, open or start a project, and run this again.");
  }

  // One call: its result. Nodes pushed ahead of a large answer are kept in `pushed`.
  json call(const std::string& method, const json& params, int timeoutMs = 180000) {
    const int id = ++last_;
    if (!socket_->send(json{{"id", id}, {"method", method}, {"params", params}}.dump()))
      throw std::runtime_error("Lapin closed the connection");
    std::string message;
    while (socket_->receive(message, timeoutMs)) {
      json m = json::parse(lapinMessage(message), nullptr, false);
      if (!m.is_object()) continue;
      if (m.contains("event")) {
        if (m["event"] == "diff" && m.contains("data") && m["data"].contains("nodes"))
          for (auto& n : m["data"]["nodes"]) pushed.push_back(n);
        continue;
      }
      if (!m.contains("id") || m["id"] != id) continue;
      if (m.contains("error") && m["error"].is_string()) throw std::runtime_error("Lapin: " + m["error"].get<std::string>());
      return m.contains("result") ? m["result"] : json::object();
    }
    throw std::runtime_error("Lapin did not answer");
  }

  std::vector<json> pushed;

 private:
  std::unique_ptr<LapinSocket> socket_;
  int last_ = 0;
};

// A file in the system's temporary folder that goes away again.
struct TempFile {
  fs::path path;
  explicit TempFile(const char* ending) {
    std::random_device rd;
    path = fs::temp_directory_path() / ("shilpi-lapin-" + std::to_string(rd()) + std::to_string(rd()) + ending);
  }
  ~TempFile() {
    std::error_code ec;
    fs::remove(path, ec);
  }
  std::string utf8() const {
    const auto u = path.u8string();
    return {u.begin(), u.end()};
  }
};

bool hasBody(const Object& o) {
  const auto k = o.kind();
  return !o.annotation && (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh);
}

std::string newGlobalId() {
  std::random_device rd;
  auto word = [&] { return (std::uint64_t(rd()) << 32) | rd(); };
  return bim::compressGuid(word(), word());
}

// Every BIM object gets a GlobalId of its own (a copy starts with its original's).
void giveGlobalIds(Document& doc) {
  std::set<std::string> taken;
  std::vector<ObjectId> need;
  for (auto& [id, o] : doc.state().objects)
    if (o->bim && (o->bim->globalId.size() != 22 || !taken.insert(o->bim->globalId).second)) need.push_back(id);
  for (auto id : need) {
    Object o = *doc.get(id);
    o.bim->globalId = newGlobalId();
    doc.replace(id, o);
  }
}

std::string plural(int n, std::string cls) {
  if (cls.rfind("Ifc", 0) == 0) cls = cls.substr(3);
  return std::to_string(n) + " " + cls + (n == 1 ? "" : "s");
}

void sendToLapin(CommandContext& c) {
  Document& doc = c.doc();
  const std::set<ObjectId> picked(doc.selection().begin(), doc.selection().end());
  std::vector<ObjectId> ids;
  for (auto& [id, o] : doc.state().objects)
    if (o->bim && hasBody(*o) && (picked.empty() ? doc.isVisible(*o, {}) : picked.count(id) > 0)) ids.push_back(id);
  if (ids.empty())
    throw std::runtime_error("nothing to send: make walls, slabs or columns with the BIM tools, or give solids an IFC class (IfcClass)");

  Lapin lapin;
  giveGlobalIds(doc);
  TempFile file(".ifc");
  bim::exportIfc(doc, file.utf8(), ids);
  std::ifstream in(file.path, std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  if (bytes.empty()) throw std::runtime_error("could not write the IFC file for Lapin");

  const json r = lapin.call("project.importIfc", {{"data", base64(bytes.data(), bytes.size())}, {"name", "Shilpi.ifc"},
                                                  {"mode", "auto"}, {"group", false}});
  std::string native;
  if (r.contains("recognizedByClass") && r["recognizedByClass"].is_object())
    for (auto& [cls, n] : r["recognizedByClass"].items())
      if (n.is_number_integer()) native += (native.empty() ? "" : ", ") + plural(n.get<int>(), cls);
  std::string said = "Sent " + std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " to Lapin";
  said += native.empty() ? "" : ". As Lapin's own elements: " + native;
  const int plain = r.value("references", 0);
  if (plain > 0) said += ". As plain shapes Lapin cannot edit: " + std::to_string(plain);
  if (r.contains("notes") && r["notes"].is_array()) {
    int shown = 0;
    for (auto& n : r["notes"])
      if (n.is_string() && shown++ < 3) c.print("Lapin: " + n.get<std::string>());
  }
  c.resultMessage = said;
}

void getFromLapin(CommandContext& c) {
  Document& doc = c.doc();
  Lapin lapin;
  const json answer = lapin.call("doc.nodes", json::object());
  std::vector<json> nodes = std::move(lapin.pushed);
  if (answer.contains("nodes"))
    for (auto& n : answer["nodes"]) nodes.push_back(n);

  auto text = [](const json& n, const char* key) {
    return n.contains(key) && n[key].is_string() ? n[key].get<std::string>() : std::string();
  };
  // Lapin's storeys, in metres.
  std::map<std::string, std::pair<std::string, double>> storeys;
  for (auto& n : nodes)
    if (text(n, "type") == "IfcBuildingStorey") {
      double z = 0;
      if (n.contains("props") && n["props"].contains("elevation") && n["props"]["elevation"].is_number()) z = n["props"]["elevation"];
      storeys[text(n, "id")] = {text(n, "name"), z};
    }

  std::map<std::string, std::vector<ObjectId>> mine;  // by GlobalId
  for (auto& [id, o] : doc.state().objects)
    if (o->bim && !o->bim->globalId.empty()) mine[o->bim->globalId].push_back(id);

  int added = 0, updated = 0, removed = 0;
  std::set<std::string> present;
  for (auto& n : nodes) {
    const std::string gid = text(n, "id"), cls = text(n, "type"), storey = text(n, "storeyId");
    if (!storeys.count(storey) || cls.rfind("Ifc", 0) != 0) continue;
    if (cls == "IfcOpeningElement" || cls == "IfcSpace" || cls == "IfcGrid" || cls == "IfcAnnotation") continue;
    present.insert(gid);
    const auto old = mine.find(gid);
    // Where Lapin only holds Shilpi's own shape as triangles ("reference"), Shilpi's exact one stays.
    const bool plain = n.contains("props") && n["props"].value("reference", json()) == true;
    if (plain && old != mine.end() && !doc.get(old->second.front())->userText.count(kFromLapin)) continue;

    TempFile file(".step");
    const json r = lapin.call("project.exportStep", {{"path", file.utf8()}, {"ids", json::array({gid})}});
    if (r.value("solids", 0) <= 0) continue;
    Document scratch;
    scratch.setUnits(doc.state().units);  // so the millimetre file arrives at its real size
    io::importFile(scratch, file.utf8());
    TopoDS_Compound all;
    BRep_Builder build;
    build.MakeCompound(all);
    TopoDS_Shape one;
    int parts = 0;
    for (auto& [id, o] : scratch.state().objects) build.Add(all, o->shape), one = o->shape, ++parts;
    if (!parts) continue;
    const TopoDS_Shape shape = parts == 1 ? one : TopoDS_Shape(all);

    const auto& [level, metres] = storeys.at(storey);
    if (!level.empty()) bim::setLevel(doc, level, metres * 1000.0 / units::mm(doc));

    Object made;
    if (old != mine.end()) made = *doc.get(old->second.front());
    else {
      made.layer = doc.addLayer("Lapin::" + cls.substr(3));
      made.bim = BimComponent{};
      made.bim->globalId = gid;
      made.userText[kFromLapin] = "made in Lapin";
      made.name = text(n, "name");
    }
    made.shape = shape;
    made.names = nameFresh(shape, nextTag("lapin"));
    made.bim->ifcClass = cls;
    made.bim->level = level;
    if (old != mine.end()) doc.replace(old->second.front(), made), ++updated;
    else doc.add(std::move(made)), ++added;
  }

  // What came from Lapin and is no longer there goes; what was drawn in Shilpi never does.
  // An empty project (a new one, or none yet) takes nothing away.
  for (auto& [gid, ids] : mine)
    if (!present.empty() && !present.count(gid))
      for (auto id : ids)
        if (auto o = doc.get(id); o && o->userText.count(kFromLapin)) removed += doc.remove(id);

  c.resultMessage = "From Lapin: " + std::to_string(added) + " new, " + std::to_string(updated) + " updated" +
                    (removed ? ", " + std::to_string(removed) + " removed" : "");
}

}  // namespace

void registerLapinCommands() {
  static std::once_flag once;
  std::call_once(once, [] {
    auto& registry = CommandRegistry::instance();
    auto add = [&](const char* name, const char* shortName, const char* help, void (*run)(CommandContext&)) {
      CommandDef d;
      d.name = name;
      d.aliases = {shortName};
      d.help = help;
      d.group = "BIM";
      d.persona = Persona::All;
      d.run = run;
      registry.add(std::move(d));
    };
    add("SendToLapin", "ToLapin", "Send the BIM objects (or the selected ones) to the Lapin open on this computer", sendToLapin);
    add("GetFromLapin", "FromLapin", "Bring Lapin's elements, with their doors and windows, into this model", getFromLapin);
  });
}

}  // namespace ak::link
