// Tests of task G (link/src/bim_openings.cpp).
#include <doctest.h>

#include <akriti/bim_view.hpp>
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/link/bim_families.hpp>
#include <akriti/link/bim_openings.hpp>
#include <akriti/link/lapin.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using json = nlohmann::json;

namespace {

struct Unhook {
  ~Unhook() { ak::link::setLapinHooks({}, {}); }
};

std::vector<ak::ObjectId> run(ak::Document& doc, const std::string& line) {
  return ak::CommandSession::runLine(doc, line, ak::Plane::worldXY(), [](const std::string& m) { MESSAGE(m); });
}

// A pane for the window and the solid that cuts, 1200 wide and 1000 high about the insertion point's left
// foot; the cutting solid reaches 600 either side, further than the wall is thick. Returns the family line.
std::string drawWindow(ak::Document& doc, const std::string& name) {
  const auto pane = run(doc, "Box 0,-20,0 1200,20,0 1000");
  const auto hole = run(doc, "Box 0,-600,0 1200,600,0 1000");
  return "MakeFamily #" + std::to_string(pane.front()) + " #" + std::to_string(hole.front()) + " enter 0,0,0 " + name + " Window #" +
         std::to_string(hole.front());
}

}  // namespace

TEST_CASE("openings: a window family keeps the solid it cuts with on its own layer, which is off") {
  ak::link::registerLapinCommands();
  ak::link::setLapinHooks([] { return 0; }, {});  // BIM not open
  Unhook unhook;
  ak::Document doc;
  run(doc, drawWindow(doc, "Window01"));
  const auto block = ak::blocks::find(doc, "Window01");
  REQUIRE(block != nullptr);
  CHECK(ak::link::familyClass(*block) == "IfcWindow");
  const ak::Layer* layer = doc.layerByName(ak::link::kOpeningLayer);
  REQUIRE(layer != nullptr);
  CHECK_FALSE(layer->visible);
  const json def = json::parse(ak::link::familyDefinition(doc, block->id));
  REQUIRE(def["bodies"].size() == 2);
  int cutters = 0;
  for (auto& b : def["bodies"]) cutters += b.value("mode", "") == "cutter";
  CHECK(cutters == 1);
  CHECK(ak::link::openingCorners(doc, *doc.get(doc.objectIds().front())).size() == 8);
  // As wide and as high as its opening, deep as its pane; every body gives the same way.
  REQUIRE(def["params"].size() == 3);
  CHECK(def["params"][0]["key"] == "W");
  CHECK(def["params"][0]["default"].get<double>() == doctest::Approx(1.2));
  CHECK(def["params"][1]["default"].get<double>() == doctest::Approx(0.04));
  CHECK(def["params"][2]["default"].get<double>() == doctest::Approx(1.0));
  CHECK(def["bodies"][0]["stretch"] == def["bodies"][1]["stretch"]);

  // A door or window of the cutting solid alone, or without one, is none.
  const auto only = run(doc, "Box 0,0,0 900,100,0 2100");
  CHECK_THROWS(run(doc, "MakeFamily #" + std::to_string(only.front()) + " enter 0,0,0 Door01 Door #" + std::to_string(only.front())));
}

TEST_CASE("openings: a framed window's bars keep their thickness when it is made wider") {
  ak::link::registerLapinCommands();
  ak::link::setLapinHooks([] { return 0; }, {});
  Unhook unhook;
  ak::Document doc;
  std::string all;
  for (const char* box : {"Box 0,-50,0 60,50,0 1500", "Box 570,-50,0 630,50,0 1500", "Box 1140,-50,0 1200,50,0 1500", "Box 60,-10,0 570,10,0 1500", "Box 630,-10,0 1140,10,0 1500"})
    all += "#" + std::to_string(run(doc, box).front()) + " ";
  const auto hole = run(doc, "Box 0,-600,0 1200,600,0 1500");
  run(doc, "MakeFamily " + all + "#" + std::to_string(hole.front()) + " enter 0,0,0 Framed Window #" + std::to_string(hole.front()));
  const json def = json::parse(ak::link::familyDefinition(doc, ak::blocks::find(doc, "Framed")->id));
  const json& x = def["bodies"][0]["stretch"][0];
  CHECK(x["axis"] == "x");
  CHECK(x["at"].get<double>() == doctest::Approx(0));
  // Level over the two side bars and the one in the middle, half of the change at it.
  const json stops = x["stops"];
  auto share = [&](double c) {
    for (std::size_t i = 1; i < stops.size(); ++i)
      if (c <= stops[i][0].get<double>() + 1e-9) {
        const double a = stops[i - 1][0], b = stops[i][0], s = stops[i - 1][1], t = stops[i][1];
        return b - a < 1e-9 ? t : s + (t - s) * (c - a) / (b - a);
      }
    return 1.0;
  };
  CHECK(share(0.06) == doctest::Approx(0));
  CHECK(share(0.57) == doctest::Approx(0.5));
  CHECK(share(0.63) == doctest::Approx(0.5));
  CHECK(share(1.14) == doctest::Approx(1));
  CHECK(def["params"][0]["min"].get<double>() == doctest::Approx(0.185).epsilon(0.02));
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("openings: a window cuts its wall in a real engine" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  namespace fs = std::filesystem;
  const int port = std::atoi(std::getenv("LAPIN_PORT"));
  const fs::path dir = fs::temp_directory_path() / "design-studio-opening-engine";
  fs::create_directories(dir);
  auto engine = ak::link::LapinEngine::connect(port, 2000);
  REQUIRE(engine != nullptr);
  ak::link::registerLapinCommands();
  ak::link::BimSync sync(std::move(engine), (dir / "model.lapin").string());
  sync.load(nullptr);
  ak::link::LapinEngine& lapin = sync.engine();

  ak::Document doc;
  ak::link::setLapinHooks([port] { return port; }, [&] {
    if (auto model = sync.pull()) doc.setBimModel(*model);
  });
  Unhook unhook;

  auto execute = [&](const std::string& command, json args) {
    return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()), nullptr, false);
  };
  auto query = [&](const std::string& name, json args) {
    return json::parse(lapin.call("doc.query", json{{"name", name}, {"args", std::move(args)}}.dump()), nullptr, false);
  };
  const std::string step = (dir / "model.step").string();
  // The volume of everything BIM holds, in cubic metres.
  auto volume = [&] {
    fs::remove(step);
    lapin.exportStep(step);
    ak::Document shown;
    ak::bim::showModel(shown, step, {});
    double v = 0;
    for (auto id : shown.objectIds())
      if (shown.get(id)->kind() == ak::GeomKind::Solid) v += ak::geom::volume(shown.get(id)->shape) / 1e9;
    return v;
  };

  const std::string floor = execute("storey.create", {{"name", "Ground floor"}, {"elevation", 0.0}}).at("id").get<std::string>();
  auto wall = [&](double y) {
    return execute("architecture.addWall", {{"x1", 0.0}, {"y1", y}, {"x2", 6.0}, {"y2", y}, {"storeyId", floor}, {"join", false}}).at("id").get<std::string>();
  };
  const std::string front = wall(0), back = wall(4);
  // Where the front wall stands across, from its own body (it may be drawn on one face).
  double y0 = 1e9, y1 = -1e9;
  const json standing = query("element.bodies", {{"ids", {front}}});
  for (auto& e : standing.at("elements"))
    for (auto& p : e.at("parts"))
      for (auto& v : p.at("vertices")) y0 = std::min(y0, v[1].get<double>()), y1 = std::max(y1, v[1].get<double>());
  const double thick = y1 - y0, middle = (y0 + y1) / 2;
  MESSAGE("wall from y " << y0 << " to " << y1);
  REQUIRE(thick > 0.05);
  REQUIRE(thick < 1.0);

  const double whole = volume(), cut = 1.2 * 1.0 * thick, pane = 1.2 * 0.04 * 1.0;

  run(doc, drawWindow(doc, "Window01"));
  run(doc, "Delete #" + std::to_string(doc.objectIds().back()) + " enter");  // the copy MakeFamily left
  auto insert = [&](double x) {
    return run(doc, "Insert Window01 " + std::to_string(x) + "," + std::to_string(middle * 1000) + ",900").front();
  };
  // How many points of Lapin's own floor plan stand where a window's sides will be, 3500 and 4700 along.
  const auto dxf = dir / "plan.dxf";
  auto jambs = [&] {
    fs::remove(dxf);
    lapin.call("export.dxf", json{{"id", "plan:" + floor}, {"profile", "round-trip"}, {"path", dxf.string()}}.dump());
    std::ifstream in(dxf);
    std::string code, value;
    int found = 0;
    while (std::getline(in, code) && std::getline(in, value)) {
      const int c = std::atoi(code.c_str());
      if (c != 10 && c != 11) continue;
      const double x = std::atof(value.c_str());
      for (double side : {3500.0, 4700.0, 3.5, 4.7})
        if (std::abs(x - side) < 1e-3) ++found;
    }
    return found;
  };
  const int plain = jambs();

  const auto first = insert(1000), second = insert(3500);
  run(doc, "PlaceFamily #" + std::to_string(first) + " enter");
  CHECK(volume() == doctest::Approx(whole - cut + pane).epsilon(0.001));
  run(doc, "PlaceFamily #" + std::to_string(second) + " enter");
  CHECK(volume() == doctest::Approx(whole - 2 * cut + 2 * pane).epsilon(0.001));
  const int holed = jambs();
  MESSAGE("plan points at a window's sides: " << plain << " before, " << holed << " after");
  CHECK(holed > plain);

  const std::string one = doc.get(first)->userText.at(ak::link::kElementKey);
  const std::string two = doc.get(second)->userText.at(ak::link::kElementKey);
  auto cutOnly = [&](const std::string& id) { return query("studio.cutters", {{"id", id}}).at("cutOnly"); };
  CHECK(cutOnly(one) == json::array({front}));

  // The schedule lists both, with the family's name and size.
  std::string schedule;
  for (auto& n : json::parse(lapin.nodes()))
    if (n.value("type", "") == "LapinSchedule" && n.value("name", "") == ak::link::kOpeningSchedule) {
      CHECK(schedule.empty());  // made once
      schedule = n.value("id", "");
    }
  REQUIRE_FALSE(schedule.empty());
  const std::string table = query("schedule.csv", {{"id", schedule}}).dump();
  MESSAGE(table);
  CHECK(table.find("Window01") != std::string::npos);
  CHECK(table.find("Ground floor") != std::string::npos);
  CHECK(table.find("1200") != std::string::npos);
  CHECK(table.find("1000") != std::string::npos);

  // One of them made wider and higher in BIM: its pane and its hole follow, the other stays.
  execute("studio.setPartValues", {{"ids", {two}}, {"values", {{"W", 1.5}, {"H", 1.2}}}});
  CHECK(volume() == doctest::Approx(whole - cut - 1.5 * 1.2 * thick + pane + 1.5 * 0.04 * 1.2).epsilon(0.001));
  CHECK(query("schedule.csv", {{"id", schedule}}).dump().find("1500") != std::string::npos);
  execute("studio.setPartValues", {{"ids", {two}}, {"values", {{"W", 1.2}, {"H", 1.0}}}});
  CHECK(volume() == doctest::Approx(whole - 2 * cut + 2 * pane).epsilon(0.001));

  // IFC says it: windows, and openings in the wall.
  const auto ifc = dir / "model.ifc";
  fs::remove(ifc);
  lapin.call("project.exportIfc", json{{"path", ifc.string()}}.dump());
  std::ifstream in(ifc);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  CHECK(text.find("IFCWINDOW(") != std::string::npos);
  CHECK(text.find("IFCOPENINGELEMENT(") != std::string::npos);

  // Moved along the wall in BIM, the hole goes with it.
  execute("element.transform", {{"ids", {one}}, {"op", "move"}, {"by", {0.5, 0.0}}});
  CHECK(volume() == doctest::Approx(whole - 2 * cut + 2 * pane).epsilon(0.001));
  // Moved to the other wall, it cuts that one once BIM is left.
  execute("element.transform", {{"ids", {one}}, {"op", "move"}, {"by", {0.0, 4.0}}});
  ak::link::runBimLeave(lapin, doc);
  CHECK(cutOnly(one) == json::array({back}));
  CHECK(volume() == doctest::Approx(whole - 2 * cut + 2 * pane).epsilon(0.001));

  // Deleted, the wall closes; with both gone no group of walls is left behind.
  execute("element.delete", {{"ids", {one}}});
  CHECK(volume() == doctest::Approx(whole - cut + pane).epsilon(0.001));
  execute("element.delete", {{"ids", {two}}});
  CHECK(volume() == doctest::Approx(whole).epsilon(0.001));
  // A copy scaled in 3D becomes a window of that size.
  const auto wide = run(doc, "Insert Window01 ScaleX=1.5 2000," + std::to_string(middle * 1000) + ",900").front();
  run(doc, "PlaceFamily #" + std::to_string(wide) + " enter");
  CHECK(volume() == doctest::Approx(whole - 1.5 * cut + 1.5 * pane).epsilon(0.001));
  execute("element.delete", {{"ids", {doc.get(wide)->userText.at(ak::link::kElementKey)}}});
  ak::link::runBimLeave(lapin, doc);
  CHECK(query("group.list", json::object()).empty());
}
