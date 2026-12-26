// SendToLapin: walls, slabs and columns drawn in Shilpi become elements of the BIM model.
#include <akriti/link/lapin.hpp>

#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>



#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>

namespace ak::link {
namespace {

namespace fs = std::filesystem;

std::function<int()> gPort;
std::function<void()> gDone;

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

  giveGlobalIds(doc);
  TempFile file(".ifc");
  bim::exportIfc(doc, file.utf8(), ids);
  std::ifstream in(file.path, std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  if (bytes.empty()) throw std::runtime_error("could not write the IFC file for Lapin");

  std::vector<std::string> notes;
  const std::string said = lapin->importIfc(bytes, notes);
  for (auto& n : notes) c.print("Lapin: " + n);
  // They are the BIM model's now; the BIM screen shows them back in 3D and 2D.
  for (auto id : ids) doc.remove(id);
  if (gDone) gDone();
  c.resultMessage = "Sent " + std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " to BIM" + said;
}

}  // namespace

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
    add("SendToLapin", "ToLapin", "Turn walls, slabs and columns drawn here (all, or the selected ones) into BIM elements", sendToLapin);
  });
}

}  // namespace ak::link
