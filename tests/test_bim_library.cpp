#include <doctest.h>

#include <akriti/link/bim_library.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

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


// The names of a class among the model's nodes, each node once (nodes() may list one twice: a change
// still on its way, and the answer).
std::multiset<std::string> namesOf(ak::link::LapinEngine& engine, const std::string& cls) {
  std::set<std::string> ids;
  std::multiset<std::string> out;
  const json nodes = json::parse(engine.nodes());
  for (auto& n : nodes)
    if (n.value("type", "") == cls && n.contains("name") && n["name"].is_string() && ids.insert(n.value("id", "")).second)
      out.insert(n["name"].get<std::string>());
  return out;
}
}  // namespace

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("the BIM library: its types and sections go into a real engine, once" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  auto engine = ak::link::LapinEngine::connect(std::atoi(std::getenv("LAPIN_PORT")), 2000);
  REQUIRE(engine != nullptr);
  auto execute = [&](const char* command, const json& args) {
    return json::parse(engine->call("doc.execute", json{{"command", command}, {"args", args}}.dump()));
  };
  auto wall = [&](const char* name, double thickness) {
    return execute("architecture.createWallType", {{"name", name}, {"layers", json::array({{{"material", "Brick"}, {"thickness", thickness}, {"core", true}}})}})["id"];
  };
  // A pack written by this engine itself.
  engine->fresh();
  json ids = json::array({wall("Library wall A", 0.23), wall("Library wall B", 0.115)});
  const json pack = json::parse(engine->call("doc.query", json{{"name", "types.export"}, {"args", {{"ids", ids}, {"name", "Design Studio walls"}}}}.dump()));
  const fs::path root = madeLibrary(pack["text"].get<std::string>());

  // A project that has its own type of one of the names keeps it, and gets no second one.
  engine->fresh();
  wall("library wall b", 0.5);
  auto got = ak::link::loadLibrary(*engine, utf8(root));
  CHECK(got.failed.empty());
  CHECK(got.types == 1);
  CHECK(got.profiles == 2);
  CHECK(namesOf(*engine, "IfcWallType").count("Library wall A") == 1);
  CHECK(namesOf(*engine, "IfcWallType").count("Library wall B") == 0);
  CHECK(namesOf(*engine, "IfcWallType").count("library wall b") == 1);
  CHECK(namesOf(*engine, "LapinSectionProfile").count("ISMB 125") == 1);
  CHECK(namesOf(*engine, "IfcFurnitureType").count("Test box") == 0);  // models come in only when picked

  got = ak::link::loadLibrary(*engine, utf8(root));
  CHECK(got.types == 0);
  CHECK(got.profiles == 0);
  CHECK(namesOf(*engine, "IfcWallType").count("Library wall A") == 1);

  // The add-on's patched engine hands Lapin's window the furniture models.
  if (std::getenv("SHILPI_LAPIN_PATCHED")) {
    const json list = json::parse(engine->call("shilpi.models", "{}"));
    REQUIRE(list["models"].size() == 1);  // the one that points outside the folder is left out
    CHECK(list["models"][0]["name"] == "Test box");
    const json model = json::parse(engine->call("shilpi.model", json{{"file", "models/living/box.glb"}}.dump()));
    CHECK_THROWS(engine->call("shilpi.model", json{{"file", "../outside.glb"}}.dump()));
    CHECK_THROWS(engine->call("shilpi.model", json{{"file", "design-studio-walls.lapintypes"}}.dump()));
    // What the window then does with it, and what its furniture tool does at a click.
    json args{{"data", model["data"]}, {"name", model["name"]}, {"licence", model["licence"]}, {"source", "Design Studio"}, {"group", model["category"]}};
    for (const char* key : {"predefined", "size", "slots"}) args[key] = model[key];
    const json made = execute("furniture.importModel", args);
    const json type = execute("furniture.createType", {{"kind", "model"}, {"name", "Test box"}, {"spec", {{"model", made["model"]}}}});
    std::string floor;
    for (auto& n : json::parse(engine->nodes()))
      if (n.value("type", "") == "IfcBuildingStorey") floor = n.value("id", "");
    REQUIRE_FALSE(floor.empty());
    CHECK_NOTHROW(execute("furniture.place", {{"storeyId", floor}, {"typeId", type["id"]}, {"x", 1.0}, {"y", 1.0}}));
    engine->call("shilpi.library", json{{"folder", ""}}.dump());
    CHECK(json::parse(engine->call("shilpi.models", "{}"))["models"].empty());
  }
  fs::remove_all(root);
}

// With the real packs too (library/build.py --out; the workflow sets SHILPI_LIBRARY): every type and
// section of every pack arrives under its own name.
TEST_CASE("the BIM library: every pack goes into a project" *
          doctest::skip(std::getenv("LAPIN_PORT") == nullptr || std::getenv("SHILPI_LIBRARY") == nullptr)) {
  auto engine = ak::link::LapinEngine::connect(std::atoi(std::getenv("LAPIN_PORT")), 2000);
  REQUIRE(engine != nullptr);
  const std::string folder = std::getenv("SHILPI_LIBRARY");
  engine->fresh();
  const auto got = ak::link::loadLibrary(*engine, folder);
  for (auto& f : got.failed) MESSAGE(f);
  CHECK(got.failed.empty());
  CHECK(got.types > 100);
  CHECK(got.profiles > 10);
  int checked = 0;
  for (auto& file : fs::directory_iterator(fs::u8path(folder))) {
    const bool profiles = file.path().extension() == ".lapinprofiles";
    if (!profiles && file.path().extension() != ".lapintypes") continue;
    const json pack = json::parse(std::ifstream(file.path(), std::ios::binary));
    for (auto& t : pack[profiles ? "profiles" : "types"]) {
      const std::string name = t.value("name", ""), cls = profiles ? "LapinSectionProfile" : t.value("class", "");
      CHECK_MESSAGE(namesOf(*engine, cls).count(name) >= 1, cls, " ", name);
      ++checked;
    }
  }
  CHECK(checked > 100);
  const auto again = ak::link::loadLibrary(*engine, folder);
  CHECK(again.types == 0);
  CHECK(again.profiles == 0);
}
