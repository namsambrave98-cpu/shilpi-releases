#include <doctest.h>

#include <akriti/link/bim_library.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>

namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;

void write(const fs::path& file, const std::string& bytes) {
  fs::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary) << bytes;
}

// A box as the library's models are stored: one mesh, positions and indices.
std::string boxGlb() {
  const float p[] = {0, 0, 0, 1, 0, 0, 1, 0, -1, 0, 0, -1, 0, 1, 0, 1, 1, 0, 1, 1, -1, 0, 1, -1};
  const std::uint16_t i[] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
  std::string bin(sizeof p + sizeof i, '\0');
  std::memcpy(bin.data(), p, sizeof p);
  std::memcpy(bin.data() + sizeof p, i, sizeof i);
  const json doc = json::parse(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
    "materials":[{"name":"body"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
    "accessors":[{"bufferView":0,"componentType":5126,"count":8,"type":"VEC3","min":[0,0,-1],"max":[1,1,0]},
                 {"bufferView":1,"componentType":5123,"count":36,"type":"SCALAR"}],
    "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":96},{"buffer":0,"byteOffset":96,"byteLength":72}],
    "buffers":[{"byteLength":168}]})");
  std::string text = doc.dump();
  while (text.size() % 4) text += ' ';
  auto number = [](std::uint32_t v) { return std::string{char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; };
  return "glTF" + number(2) + number(std::uint32_t(28 + text.size() + bin.size())) + number(std::uint32_t(text.size())) + "JSON" + text +
         number(std::uint32_t(bin.size())) + std::string("BIN\0", 4) + bin;
}

// A small library folder: a type pack, a profile pack and one model.
fs::path madeLibrary(const std::string& walls) {
  const fs::path root = fs::temp_directory_path() / "design-studio-library-test";
  fs::remove_all(root);
  write(root / "design-studio-walls.lapintypes", walls);
  write(root / "design-studio-steel.lapinprofiles",
        R"({"format":"lapin-profiles","version":1,"name":"Indian steel sections","material":"steel","standard":"IS",
            "profiles":[{"name":"ISMB 100","family":"ISMB","kind":"I","h":0.1,"b":0.05,"tw":0.0047,"tf":0.007,"standard":"IS","material":"steel"},
                        {"name":"ISMB 125","family":"ISMB","kind":"I","h":0.125,"b":0.075,"tw":0.005,"tf":0.008,"standard":"IS","material":"steel"}]})");
  write(root / "models" / "living" / "box.glb", boxGlb());
  write(root / "models" / "index.json",
        R"({"format":"shilpi-models","version":1,"models":[
            {"name":"Test box","category":"Living room","file":"models/living/box.glb","size":[1.0,1.0,1.0],"predefined":"NOTDEFINED",
             "slots":{"body":"body"},"author":"Design Studio","licence":"CC0-1.0","source":"made for this test"},
            {"name":"Outside","category":"Living room","file":"../outside.glb"}]})");
  return root;
}

std::string utf8(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}

std::string storeyId(ak::link::LapinEngine& engine) {
  const json nodes = json::parse(engine.nodes());
  for (auto& n : nodes)
    if (n.value("type", "") == "IfcBuildingStorey") return n.value("id", "");
  return {};
}

const ak::link::LibraryItem* named(const std::vector<ak::link::LibraryItem>& items, const std::string& name) {
  for (auto& i : items)
    if (i.name == name) return &i;
  return nullptr;
}
}  // namespace

TEST_CASE("the BIM library: its packs and models as one list to search") {
  const fs::path root = madeLibrary(R"({"format":"lapin-type-pack","version":1,"name":"Design Studio walls",
      "types":[{"ref":"a","class":"IfcWallType","name":"Brick 230 external","attrs":{}}],"resources":[]})");
  const auto items = ak::link::libraryItems(utf8(root));
  REQUIRE(items.size() == 4);  // the model that points outside the folder is left out
  const auto* wall = named(items, "Brick 230 external");
  REQUIRE(wall != nullptr);
  CHECK(wall->category == "Walls");
  CHECK(wall->key == "a");
  const auto* box = named(items, "Test box");
  REQUIRE(box != nullptr);
  CHECK(box->category == "Furniture: Living room");
  CHECK(box->detail == "1000 x 1000 x 1000 mm");
  CHECK(ak::link::libraryMatches(*wall, ""));
  CHECK(ak::link::libraryMatches(*wall, "WALL brick"));
  CHECK(ak::link::libraryMatches(*box, "living box"));
  CHECK_FALSE(ak::link::libraryMatches(*box, "living brick"));
  CHECK(ak::link::libraryItems(utf8(root / "nothing-here")).empty());
  fs::remove_all(root);
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("the BIM library: one item into a real engine, once" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  auto engine = ak::link::LapinEngine::connect(std::atoi(std::getenv("LAPIN_PORT")), 2000);
  REQUIRE(engine != nullptr);
  auto execute = [&](const char* command, const json& args) {
    return json::parse(engine->call("doc.execute", json{{"command", command}, {"args", args}}.dump()));
  };
  // The types of a name among the model's nodes. A type's layer set or model carries its name too, and
  // types.list would leave an imported model's type out.
  auto types = [&](const std::string& name) {
    std::set<std::string> ids;  // nodes() may list one twice (a change still on its way, and the answer)
    const json nodes = json::parse(engine->nodes());
    for (auto& t : nodes) {
      const std::string kind = t.value("type", "");
      if (kind.size() < 4 || kind.compare(kind.size() - 4, 4, "Type") != 0) continue;
      if (t.contains("name") && t["name"].is_string() && t["name"] == name) ids.insert(t.value("id", ""));
    }
    return int(ids.size());
  };
  // A pack written by this engine itself: two wall types, of which only the chosen one must arrive.
  engine->fresh();
  json ids = json::array();
  for (const char* name : {"Library wall A", "Library wall B"})
    ids.push_back(execute("architecture.createWallType", {{"name", name}, {"layers", json::array({{{"material", "Brick"}, {"thickness", 0.23}, {"core", true}}})}})["id"]);
  const json pack = json::parse(engine->call("doc.query", json{{"name", "types.export"}, {"args", {{"ids", ids}, {"name", "Design Studio walls"}}}}.dump()));
  const fs::path root = madeLibrary(pack["text"].get<std::string>());
  engine->fresh();

  const auto items = ak::link::libraryItems(utf8(root));
  for (const char* name : {"Library wall A", "Test box", "ISMB 125"}) {
    const auto* item = named(items, name);
    REQUIRE_MESSAGE(item != nullptr, name);
    const auto added = ak::link::addFromLibrary(*engine, utf8(root), *item);
    MESSAGE(added.said);
    // With the add-on's patched engine the window is asked to start the placing tool; a section has none.
    if (std::getenv("SHILPI_LAPIN_PATCHED")) CHECK(added.placing == (item->kind != ak::link::LibraryItem::Kind::Profile));
    CHECK_NOTHROW(ak::link::addFromLibrary(*engine, utf8(root), *item));
  }
  CHECK(types("Library wall A") == 1);
  CHECK(types("Library wall B") == 0);
  CHECK(types("Test box") == 1);

  // The furniture type made of the model can be put down, which is what the window's tool then does.
  const auto box = ak::link::addFromLibrary(*engine, utf8(root), *named(items, "Test box"));
  const std::string floor = engine->state().storeys.empty() ? "" : storeyId(*engine);
  REQUIRE_FALSE(floor.empty());
  CHECK_NOTHROW(execute("furniture.place", {{"storeyId", floor}, {"typeId", box.typeId}, {"x", 1.0}, {"y", 1.0}}));
  fs::remove_all(root);
}

// With the real packs too (library/build.py --out; the workflow sets SHILPI_LIBRARY): the first item of
// every pack goes in, and is of a class the window knows a placing tool for (lapin-addon/patches).
TEST_CASE("the BIM library: every pack's items arrive as something that can be placed" *
          doctest::skip(std::getenv("LAPIN_PORT") == nullptr || std::getenv("SHILPI_LIBRARY") == nullptr)) {
  auto engine = ak::link::LapinEngine::connect(std::atoi(std::getenv("LAPIN_PORT")), 2000);
  REQUIRE(engine != nullptr);
  const std::string folder = std::getenv("SHILPI_LIBRARY");
  const std::set<std::string> placed{"IfcWallType", "IfcSlabType", "IfcDoorType", "IfcWindowType", "IfcStairType", "LapinCeilingType",
                                     "IfcColumnType", "IfcBeamType", "IfcFootingType", "IfcFurnitureType", "LapinDeviceType",
                                     "IfcCableCarrierSegmentType", "IfcDistributionSystem"};
  engine->fresh();
  std::set<std::string> seen;
  int added = 0;
  for (const auto& item : ak::link::libraryItems(folder)) {
    // One of each pack, and of each class within the MEP packs, which mix them.
    const bool mep = item.file.find("electrical") != std::string::npos || item.file.find("pipework") != std::string::npos ||
                     item.file.find("sanitary") != std::string::npos;
    if (!mep && !seen.insert(item.file).second) continue;
    INFO(item.file, ": ", item.name);
    ak::link::LibraryAdded got;
    REQUIRE_NOTHROW(got = ak::link::addFromLibrary(*engine, folder, item));
    ++added;
    if (item.kind == ak::link::LibraryItem::Kind::Profile) continue;
    std::string kind;
    const json nodes = json::parse(engine->nodes());
    for (auto& n : nodes)
      if (n.value("id", "") == got.typeId) kind = n.value("type", "");
    CHECK_MESSAGE(placed.count(kind) == 1, item.name, " is a ", kind);
  }
  CHECK(added > 10);
}
