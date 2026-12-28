// Tests of task F (link/src/bim_families.cpp).
#include <doctest.h>

#include <akriti/bim_view.hpp>
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/link/bim_families.hpp>
#include <akriti/link/lapin.hpp>

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <string>

using json = nlohmann::json;

namespace {

struct Unhook {
  ~Unhook() { ak::link::setLapinHooks({}, {}); }
};

std::vector<ak::ObjectId> run(ak::Document& doc, const std::string& line) {
  return ak::CommandSession::runLine(doc, line, ak::Plane::worldXY(), [](const std::string& m) { MESSAGE(m); });
}

// A seat, a back that makes it lopsided, and the outline of a 2D symbol.
void drawChair(ak::Document& doc) {
  run(doc, "Box 0,0,0 500,500,0 450");
  run(doc, "Box 0,450,450 300,500,450 500");
  run(doc, "Rectangle 0,0 500,500");
}
std::string all(const ak::Document& doc) {
  std::string s;
  for (auto id : doc.objectIds()) s += "#" + std::to_string(id) + " ";
  return s + "enter";
}

}  // namespace

TEST_CASE("families: made from solids and curves, edited once, kept in the file") {
  ak::link::registerLapinCommands();
  ak::link::setLapinHooks([] { return 0; }, {});  // BIM not open
  Unhook unhook;
  ak::Document doc;
  drawChair(doc);
  run(doc, "MakeFamily " + all(doc) + " 0,0,0 Chair Furniture");
  const auto block = ak::blocks::find(doc, "Chair");
  REQUIRE(block != nullptr);
  const int id = block->id;
  CHECK(ak::link::familyClass(*block) == "IfcFurniture");
  REQUIRE(doc.objectCount() == 1);  // one copy where the originals were
  run(doc, "Insert Chair 2000,0,0");

  const json def = json::parse(ak::link::familyDefinition(doc, id));
  CHECK(def["ifcClass"] == "IfcFurniture");
  CHECK(def["bodies"].size() == 2);
  CHECK(def["symbol"].size() == 4);  // the rectangle's sides

  run(doc, "EditFamily Chair");
  REQUIRE(doc.state().blockEdit.has_value());
  run(doc, "Box 0,0,450 100,100,450 900");
  run(doc, "EditFamily Save");
  CHECK_FALSE(doc.state().blockEdit.has_value());
  CHECK(json::parse(ak::link::familyDefinition(doc, id))["bodies"].size() == 3);
  REQUIRE(doc.objectCount() == 2);
  for (auto use : doc.objectIds()) CHECK(ak::geom::boundingBox(doc.get(use)->shape).max.z == doctest::Approx(1350));

  const auto file = (std::filesystem::temp_directory_path() / "design-studio-family-test.akr").string();
  ak::io::saveAkr(doc, file);
  ak::Document back;
  ak::io::importFile(back, file);
  const auto again = ak::blocks::find(back, "Chair");
  REQUIRE(again != nullptr);
  CHECK(ak::link::familyClass(*again) == "IfcFurniture");
  CHECK(json::parse(ak::link::familyDefinition(back, again->id))["bodies"].size() == 3);
  std::filesystem::remove(file);
}

TEST_CASE("families: curves alone make none") {
  ak::link::registerLapinCommands();
  ak::link::setLapinHooks([] { return 0; }, {});
  Unhook unhook;
  ak::Document doc;
  run(doc, "Rectangle 0,0 500,500");
  CHECK_THROWS(run(doc, "MakeFamily " + all(doc) + " 0,0,0 Nothing Furniture"));
  CHECK(ak::blocks::find(doc, "Nothing") == nullptr);
  CHECK(doc.objectCount() == 1);
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("families: in a real engine's library, placed and updated" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  namespace fs = std::filesystem;
  const int port = std::atoi(std::getenv("LAPIN_PORT"));
  const fs::path dir = fs::temp_directory_path() / "design-studio-family-engine";
  fs::create_directories(dir);
  auto engine = ak::link::LapinEngine::connect(port, 2000);
  REQUIRE(engine != nullptr);
  ak::link::registerLapinCommands();
  ak::link::BimSync sync(std::move(engine), (dir / "model.lapin").string());
  sync.load(nullptr);

  ak::Document doc;
  ak::link::setLapinHooks([port] { return port; }, [&] {
    if (auto model = sync.pull()) doc.setBimModel(*model);
  });
  Unhook unhook;

  auto parts = [&] {
    return json::parse(sync.engine().call("doc.query", json{{"name", "studio.parts"}, {"args", json::object()}}.dump())).at("parts");
  };
  const std::string step = (dir / "model.step").string();
  auto solids = [&] {
    fs::remove(step);
    return sync.engine().exportStep(step);
  };
  // Everything BIM held at the last solids(), as Design Studio shows it.
  auto inBim = [&] {
    ak::Document shown;
    ak::bim::showModel(shown, step, {});
    ak::BBox box;
    for (auto id : shown.objectIds()) box.add(ak::geom::boundingBox(shown.get(id)->shape));
    return box;
  };

  drawChair(doc);
  run(doc, "MakeFamily " + all(doc) + " 0,0,0 Chair Furniture");
  REQUIRE(parts().size() == 1);
  CHECK(parts()[0].at("name") == "Chair");
  CHECK(parts()[0].at("uses") == 0);
  CHECK(parts()[0].at("def").value("planSymbol", "") != "");
  CHECK(doc.bimModel() == nullptr);  // a library alone is not a BIM model yet; it is made again when BIM opens

  // A copy turned and mirrored lands where it stands in 3D.
  run(doc, "Delete #" + std::to_string(doc.objectIds().front()) + " enter");
  const auto turned = run(doc, "Insert Chair ScaleX=-1 Rotation=30 3000,2000,0");
  REQUIRE(turned.size() == 1);
  const ak::BBox here = ak::geom::boundingBox(doc.get(turned[0])->shape);
  run(doc, "PlaceFamily #" + std::to_string(turned[0]) + " enter");
  CHECK(doc.get(turned[0])->hidden == 1);
  CHECK(doc.get(turned[0])->userText.count(ak::link::kElementKey) == 1);
  REQUIRE(doc.bimModel() != nullptr);
  CHECK(solids() == 2);
  const ak::BBox there = inBim();
  CHECK(there.min.x == doctest::Approx(here.min.x).epsilon(0.001));
  CHECK(there.min.y == doctest::Approx(here.min.y).epsilon(0.001));
  CHECK(there.max.x == doctest::Approx(here.max.x).epsilon(0.001));
  CHECK(there.max.y == doctest::Approx(here.max.y).epsilon(0.001));
  CHECK(there.max.z == doctest::Approx(here.max.z).epsilon(0.001));
  CHECK_THROWS(run(doc, "PlaceFamily #" + std::to_string(turned[0]) + " enter"));  // there already

  // Nine more make ten.
  std::string nine;
  for (int i = 0; i < 9; ++i) nine += "#" + std::to_string(run(doc, "Insert Chair " + std::to_string(i * 1000) + ",5000,0").front()) + " ";
  run(doc, "PlaceFamily " + nine + "enter");
  CHECK(parts()[0].at("uses") == 10);
  CHECK(solids() == 20);

  // One edit changes all ten.
  run(doc, "EditFamily Chair");
  run(doc, "Box 0,0,450 100,100,450 900");
  run(doc, "EditFamily Save");
  REQUIRE(parts().size() == 1);
  CHECK(parts()[0].at("uses") == 10);
  CHECK(solids() == 30);
  CHECK(inBim().max.z == doctest::Approx(1350).epsilon(0.001));

  // One undo takes back both sides.
  REQUIRE(doc.undo());
  sync.load(doc.bimModel().get());
  CHECK(solids() == 20);

  // Bringing the library up to date again writes nothing twice.
  CHECK(ak::link::syncFamilies(sync.engine(), doc).empty());
  CHECK(parts().size() == 1);
  CHECK_FALSE(sync.pull().has_value());
}
