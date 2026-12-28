// Tests of task D (link/src/bim_make.cpp and bim_background.cpp).
#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/link/bim_make.hpp>

#include <nlohmann/json.hpp>

#include <doctest.h>

#include <cstdlib>
#include <algorithm>
#include <array>
#include <filesystem>

namespace {
using json = nlohmann::json;

ak::ObjectId run(ak::Document& doc, const std::string& line) {
  ak::CommandSession::runLine(doc, line, ak::Plane::worldXY(), [](const std::string& m) { MESSAGE(m); });
  return doc.objectIds().empty() ? ak::kNoObject : doc.objectIds().back();
}

std::string elementOf(const ak::Document& doc, ak::ObjectId id) {
  const auto o = doc.get(id);
  const auto it = o->userText.find(ak::link::kElementKey);
  return it == o->userText.end() ? std::string() : it->second;
}
}  // namespace

TEST_CASE("BIM make: the class suggested from the shape") {
  ak::Document doc;
  auto suggest = [&](const std::string& line) { return ak::link::suggestBimClass(doc, *doc.get(run(doc, line))); };
  CHECK(suggest("Box 0,0,0 4000,200,0 3000") == "IfcWall");
  CHECK(suggest("Box 0,1000,0 4000,4000,0 150") == "IfcSlab");
  CHECK(suggest("Box 0,5000,0 300,5300,0 3000") == "IfcColumn");
  CHECK(suggest("Box 0,6000,2700 4000,6200,2700 300") == "IfcBeam");
  CHECK(suggest("Box 0,7000,0 800,7800,0 700") == "IfcFurniture");
  CHECK(suggest("Box 0,9000,0 6000,15000,0 4000") == "IfcBuildingElementProxy");
}

TEST_CASE("BIM make: the commands are there") {
  ak::link::registerLapinCommands();  // the one call the app, the CLI and the MCP server make
  for (const char* name : {"MakeBimElement", "BimUpdate", "BimDeleteGone", "BimKeepGone", "BimBackground", "SendToLapin"}) {
    CAPTURE(name);
    CHECK(ak::CommandRegistry::instance().find(name) != nullptr);
  }
}

TEST_CASE("BIM make: the background is what is on the chosen layers, as DXF") {
  ak::link::registerBimMakeCommands();
  ak::Document doc;
  CHECK(ak::link::bimBackgroundDxf(doc).empty());
  const ak::LayerId site = doc.addLayer("Site plan");
  const ak::ObjectId line = run(doc, "Line 0,0 5000,3000");
  const ak::ObjectId box = run(doc, "Box 0,0,0 100,100,0 100");
  const ak::ObjectId other = run(doc, "Line 0,0 9000,9000");
  for (ak::ObjectId id : {line, box}) {
    ak::Object o = *doc.get(id);
    o.layer = site;
    doc.replace(id, o);
  }
  REQUIRE(other != ak::kNoObject);
  run(doc, "BimBackground Site plan");
  REQUIRE(ak::link::bimBackgroundLayers(doc) == std::vector<std::string>{"Site plan"});
  const std::string dxf = ak::link::bimBackgroundDxf(doc);
  auto count = [&](const std::string& what) {
    int n = 0;
    for (auto at = dxf.find(what); at != std::string::npos; at = dxf.find(what, at + 1)) ++n;
    return n;
  };
  CHECK(count("\nLINE\n") == 1);
  CHECK(count("\n3DFACE\n") == 12);
  CHECK(dxf.find("9000.000") == std::string::npos);
  run(doc, "BimBackground None");
  CHECK(ak::link::bimBackgroundLayers(doc).empty());
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("BIM make: linked elements in a real engine" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  namespace fs = std::filesystem;
  const int port = std::atoi(std::getenv("LAPIN_PORT"));
  const fs::path dir = fs::temp_directory_path() / "design-studio-bim-make-test";
  fs::create_directories(dir);
  auto engine = ak::link::LapinEngine::connect(port, 2000);
  REQUIRE(engine != nullptr);
  ak::link::registerBimMakeCommands();
  ak::link::BimSync sync(std::move(engine), (dir / "model.lapin").string());
  sync.load(nullptr);
  auto& lapin = sync.engine();

  ak::Document doc;
  ak::link::setLapinHooks([port] { return port; }, [&] {
    if (const auto model = sync.pull()) doc.setBimModel(*model);
  });
  struct Unhook {
    ~Unhook() { ak::link::setLapinHooks({}, {}); }
  } unhook;

  auto execute = [&](const std::string& command, const json& args) {
    return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", args}}.dump()));
  };
  auto node = [&](const std::string& id) {
    for (auto& n : json::parse(lapin.nodes()))
      if (n.value("id", "") == id) return n;
    return json();
  };
  auto bounds = [&](const std::string& id) {  // metres
    const json f = json::parse(lapin.call("doc.query", json{{"name", "element.bodies"}, {"args", {{"ids", {id}}}}}.dump()));
    double lo[3] = {1e9, 1e9, 1e9}, hi[3] = {-1e9, -1e9, -1e9};
    for (auto& e : f.at("elements"))
      for (auto& p : e.at("parts"))
        for (auto& v : p.at("vertices"))
          for (int k = 0; k < 3; ++k) {
            const double x = v.at(std::size_t(k));
            lo[k] = std::min(lo[k], x), hi[k] = std::max(hi[k], x);
          }
    return std::array<double, 6>{lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]};
  };

  // A plain wall becomes a real one; a table stays a shape that 3D edits.
  const ak::ObjectId wall = run(doc, "Box 0,0,0 4000,200,0 3000");
  doc.selectOnly({wall});
  run(doc, "MakeBimElement");
  REQUIRE(doc.get(wall)->userText.count(ak::link::kOwnerKey) == 1);
  CHECK(doc.get(wall)->userText.at(ak::link::kOwnerKey) == "bim");
  CHECK(doc.get(wall)->hidden == 1);

  const ak::ObjectId table = run(doc, "Box 6000,1000,0 7200,1800,0 750");
  doc.selectOnly({table});
  run(doc, "MakeBimElement");
  const std::string element = elementOf(doc, table);
  REQUIRE_FALSE(element.empty());
  CHECK(doc.get(table)->userText.at(ak::link::kOwnerKey) == "shilpi");
  CHECK(doc.get(table)->hidden == 0);
  REQUIRE(node(element) != json());
  CHECK(node(element).at("type") == "IfcFurniture");

  // Edited twice in 3D: the same element, with the mark it was given.
  execute("element.setMark", {{"id", element}, {"mark", "T-01"}});
  const json marked = node(element);
  double grow = 1.0;
  for (double step : {1.5, 1.2}) {
    grow *= step;
    ak::Object o = *doc.get(table);
    const ak::NamedShape s = ak::geom::scale({o.shape, o.names}, {6000, 1000, 0}, step);
    o.shape = s.shape, o.names = s.names;
    doc.replace(table, o);
    run(doc, "BimUpdate");
    CHECK(elementOf(doc, table) == element);
    CHECK(bounds(element)[3] - bounds(element)[0] == doctest::Approx(1.2 * grow).epsilon(0.001));
  }
  REQUIRE(marked.at("props").value("mark", "") == "T-01");
  CHECK(node(element).at("props").value("mark", "") == "T-01");
  CHECK(node(element).at("name") == marked.at("name"));

  // Moved and turned in BIM: the object follows, keeping its shape.
  const auto before = ak::geom::boundingBox(doc.get(table)->shape);
  execute("element.transform", {{"ids", {element}}, {"op", "rotate"}, {"center", {6.0, 1.0}}, {"angle", 90}});
  execute("element.transform", {{"ids", {element}}, {"op", "move"}, {"by", {1.0, 2.0}}});
  run(doc, "BimUpdate");
  const auto after = ak::geom::boundingBox(doc.get(table)->shape);
  CHECK(after.max.x - after.min.x == doctest::Approx(before.max.y - before.min.y).epsilon(0.001));
  CHECK(after.max.x == doctest::Approx(bounds(element)[3] * 1000).epsilon(0.001));
  CHECK(after.min.y == doctest::Approx(bounds(element)[1] * 1000).epsilon(0.001));
  CHECK(after.max.z == doctest::Approx(before.max.z).epsilon(0.001));

  // Deleted in BIM: the object stays until the person says.
  execute("element.delete", {{"ids", {element}}});
  run(doc, "BimUpdate");
  REQUIRE(doc.get(table) != nullptr);
  run(doc, "BimKeepGone");
  CHECK(elementOf(doc, table).empty());

  // Deleted in 3D: the element stays until the person says.
  doc.selectOnly({table});
  run(doc, "MakeBimElement Type=Furniture");
  const std::string again = elementOf(doc, table);
  REQUIRE_FALSE(again.empty());
  doc.remove(table);
  run(doc, "BimUpdate");
  CHECK(node(again) != json());
  run(doc, "BimDeleteGone");
  CHECK(node(again) == json());

  // Making is one step, on both sides.
  const ak::ObjectId ball = run(doc, "Sphere 9000,9000,500 500");
  doc.selectOnly({ball});
  run(doc, "MakeBimElement");
  const std::string made = elementOf(doc, ball);
  REQUIRE_FALSE(made.empty());
  REQUIRE(doc.undo());
  CHECK(elementOf(doc, ball).empty());
  sync.load(doc.bimModel().get());
  CHECK(node(made) == json());

  // The background comes in locked, and goes again.
  const ak::LayerId site = doc.addLayer("Site");
  ak::Object o = *doc.get(ball);
  o.layer = site;
  doc.replace(ball, o);
  run(doc, "BimBackground Site");
  auto links = [&] { return json::parse(lapin.call("doc.query", R"({"name":"link.list","args":{}})")); };
  CHECK(ak::link::showBimBackground(lapin, doc));
  CHECK(ak::link::showBimBackground(lapin, doc));  // again replaces it
  REQUIRE(links().size() == 1);
  CHECK(links()[0].at("halftone") == true);
  CHECK(ak::link::hideBimBackground(lapin));
  CHECK(links().empty());
}
