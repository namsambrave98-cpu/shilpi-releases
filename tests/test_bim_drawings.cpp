// Tests of task E: layers to BIM, and Lapin's plans in 2D (link/src/bim_drawings.cpp, core/src/bim_plans.cpp).
#include <doctest.h>

#include <akriti/bim.hpp>
#include <akriti/bim_plans.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/link/bim_drawings.hpp>
#include <akriti/onefile.hpp>

#include <akriti/draft/entity.hpp>

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>

using namespace ak;
using json = nlohmann::json;

namespace {

std::string pairs(std::initializer_list<const char*> v) {
  std::string out;
  for (const char* s : v) out += std::string(s) + "\r\n";
  return out;
}

// A small plan as Lapin writes one: a wall's line, a rounded polyline, a door as a mirrored block, a text.
std::string plan(const char* wallEnd) {
  return pairs({"0", "SECTION", "2", "BLOCKS",
                "0", "BLOCK", "2", "DOOR", "10", "0", "20", "0",
                "0", "LINE", "8", "0", "10", "0", "20", "0", "11", "0", "21", "900",
                "0", "ARC", "8", "0", "10", "0", "20", "0", "40", "900", "50", "0", "51", "90",
                "0", "ENDBLK", "0", "ENDSEC",
                "0", "SECTION", "2", "ENTITIES",
                "0", "LINE", "8", "IfcWall", "10", "0", "20", "0", "11", wallEnd, "21", "0",
                "1001", "LAPIN", "1002", "{", "1000", "v=1", "1000", "guid=W1", "1000", "name=Outer wall", "1002", "}",
                "0", "LWPOLYLINE", "8", "IfcSlab", "90", "2", "70", "0", "10", "0", "20", "1000", "42", "1", "10", "1000", "20", "1000",
                "0", "INSERT", "8", "IfcDoor", "2", "DOOR", "10", "2000", "20", "0", "41", "-1", "42", "1", "50", "0",
                "1001", "LAPIN", "1002", "{", "1000", "guid=D1", "1002", "}",
                "0", "TEXT", "8", "TEXT", "10", "5", "20", "5", "40", "100", "1", "Room",
                "0", "ENDSEC", "0", "EOF"});
}

std::vector<ObjectId> onLayer(const Document& doc, const std::string& path) {
  std::vector<ObjectId> out;
  for (auto& [id, o] : doc.state().objects)
    if (doc.layerPath(o->layer) == path) out.push_back(id);
  return out;
}

struct Home {
  std::filesystem::path dir = std::filesystem::temp_directory_path() / "design-studio-bim-drawings-test";
  Home() {
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
#if defined(_WIN32)
    _putenv_s("AKRITI_HOME", dir.string().c_str());
#else
    setenv("AKRITI_HOME", dir.c_str(), 1);
#endif
  }
  ~Home() {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }
};

}  // namespace

TEST_CASE("BIM plan: a DXF's lines, arcs and blocks, each with its element") {
  const auto curves = bim::readPlanDxf(plan("4000"), 1.0);
  REQUIRE(curves.size() == 4);  // the line, the polyline, the door's two; no text
  CHECK(curves[0].element == "W1");
  CHECK(curves[0].name == "Outer wall");
  CHECK(geom::boundingBox(curves[0].shape).max.x == doctest::Approx(4000));
  CHECK(curves[1].element.empty());
  CHECK(geom::boundingBox(curves[1].shape).min.y == doctest::Approx(500));  // a half circle below
  for (int i : {2, 3}) {
    CHECK(curves[std::size_t(i)].element == "D1");
    CHECK(geom::boundingBox(curves[std::size_t(i)].shape).max.x == doctest::Approx(2000));  // mirrored to the left
    CHECK(geom::boundingBox(curves[std::size_t(i)].shape).max.y == doctest::Approx(900));
  }
  CHECK(geom::boundingBox(curves[3].shape).min.x == doctest::Approx(1100));
  // In a model in metres.
  CHECK(geom::boundingBox(bim::readPlanDxf(plan("4000"), 1000.0)[0].shape).max.x == doctest::Approx(4));
}

TEST_CASE("BIM plan: a locked background in 2D that follows, while the person's own dimensions stay") {
  Document doc;
  draft::MemDb db;
  onefile::Links links;
  const bim::Storey floor{"Level 1", 0};
  CHECK(bim::placePlan(doc, floor, plan("4000")));
  CHECK_FALSE(bim::placePlan(doc, floor, plan("4000")));  // the same again changes nothing
  const Layer* layer = doc.layerByName("BIM plan::Level 1");
  REQUIRE(layer != nullptr);
  CHECK(layer->locked);
  CHECK(layer->visible);
  onefile::sync(db, doc, links, onefile::Side::Model);
  auto inDrawing = [&] {
    std::vector<draft::Entity> out;
    for (auto id : db.orderOf(""))
      if (const draft::Entity* e = db.get(id); e && e->props.layer == "BIM plan$Level 1") out.push_back(*e);
    return out;
  };
  CHECK(inDrawing().size() == 4);
  REQUIRE(db.tables().layer("BIM plan$Level 1") != nullptr);
  CHECK(db.tables().layer("BIM plan$Level 1")->locked);

  // The person draws over it.
  draft::Entity own;
  own.type = draft::EType::Line;
  own.v = {{{0, -500}}, {{4000, -500}}};
  db.begin("mine");
  const draft::Id mine = db.add(own);
  db.commit();
  onefile::sync(db, doc, links, onefile::Side::Drawing);

  // The wall gets longer in BIM.
  CHECK(bim::placePlan(doc, floor, plan("6000")));
  onefile::sync(db, doc, links, onefile::Side::Model);
  REQUIRE(db.get(mine) != nullptr);
  CHECK(db.get(mine)->v[1].p.x == doctest::Approx(4000));
  const auto now = inDrawing();
  CHECK(now.size() == 4);
  CHECK(std::any_of(now.begin(), now.end(), [](auto& e) { return e.type == draft::EType::Line && e.v.size() == 2 && std::abs(e.v[1].p.x - 6000) < 1e-6; }));
}

TEST_CASE("layers to BIM: the list of what each layer becomes") {
  const auto c = link::readLayerChoices("A-WALL:wall, Ground::A-FLOOR: slabs; S-COLS:columns,A-DOOR:none");
  REQUIRE(c.size() == 4);
  CHECK(c[0] == std::pair<std::string, std::string>{"A-WALL", "walls"});
  CHECK(c[1] == std::pair<std::string, std::string>{"Ground::A-FLOOR", "floor"});
  CHECK(c[2].second == "columns");
  CHECK(c[3].second == "nothing");
  CHECK_THROWS(link::readLayerChoices("A-WALL"));
  CHECK_THROWS(link::readLayerChoices("A-WALL:sofa"));
  Home home;
  link::rememberLayerChoices(c);
  CHECK(link::rememberedLayerChoices().at("ground::a-floor") == "floor");
}

// With a real Lapin engine running (.github/workflows/bim-addon.yml).
TEST_CASE("layers to BIM and back with a real engine" * doctest::skip(std::getenv("LAPIN_PORT") == nullptr)) {
  Home home;
  const int port = std::atoi(std::getenv("LAPIN_PORT"));
  auto engine = link::LapinEngine::connect(port, 2000);
  REQUIRE(engine != nullptr);
  link::registerLapinCommands();
  link::BimSync sync(std::move(engine), (home.dir / "model.lapin").string());
  sync.load(nullptr);

  Document doc;
  auto say = [](const std::string& m) { MESSAGE(m); };
  auto run = [&](const std::string& line) { CommandSession::runLine(doc, line, Plane::worldXY(), say); };
  auto draw = [&](const std::string& layer, const std::string& line) {
    const ObjectId before = doc.objectCount() ? doc.objectIds().back() : 0;
    run(line);
    REQUIRE(doc.objectIds().back() != before);
    Object o = *doc.get(doc.objectIds().back());
    o.layer = doc.addLayer(layer);
    doc.replace(o.id, o);
    return o.id;
  };
  // One clean room, one wall with a gap, a floor outline that closes and one that does not, a column mark.
  const ObjectId outline = draw("A-WALL", "Rectangle 0,0 5000,4000");
  draw("A-WALL", "Line 7000,0 9000,0");
  const ObjectId farLine = draw("A-WALL", "Line 9200,0 11000,0");
  draw("A-FLOOR", "Rectangle 0,0 5000,4000");
  draw("A-FLOOR", "Polyline 7000,0 9000,0 9000,2000 7000,2000 enter");
  draw("S-COLS", "Circle 2500,2000 200");

  std::optional<std::string> model;
  link::setLapinHooks([port] { return port; }, [&] {
    model = sync.pull();
    if (model) doc.setBimModel(*model);
  });
  struct Unhook {
    ~Unhook() { link::setLapinHooks({}, {}); }
  } unhook;
  const std::string map = "\"A-WALL:walls, A-FLOOR:floor, S-COLS:columns\"";
  // What the test's own connection is told of the command's changes comes with its next look: take it first.
  auto look = [&] {
    sync.engine().nodes();
    return sync.engine().state();
  };
  auto nodesNow = [&] {
    sync.engine().nodes();
    return json::parse(sync.engine().nodes());
  };

  // Counting first: it says what it would make and changes nothing.
  const int empty = look().elements;
  run("LayersToBimCount " + map);
  CHECK(look().elements == empty);
  CHECK(doc.get(outline)->userText.count(link::kElementKey) == 0);
  CHECK_FALSE(model.has_value());

  run("LayersToBim " + map);
  REQUIRE(model.has_value());
  CHECK(look().elements >= 8);  // 4 walls round the room, 2 apart, a floor, a column
  CHECK(doc.get(outline)->userText.count(link::kElementKey) == 1);
  CHECK(doc.get(outline)->userText.at(link::kOwnerKey) == "bim");
  const json nodes = nodesNow();
  auto count = [&](const char* type) {
    return std::count_if(nodes.begin(), nodes.end(), [&](const json& n) { return n.value("type", "") == std::string(type); });
  };
  CHECK(count("IfcWall") == 6);
  CHECK(count("IfcSlab") == 1);
  CHECK(count("IfcColumn") == 1);
  // Lapin's plan is on its locked layer, each line knowing its element.
  // The new project has floors below and above; the lines were made on the current one.
  const std::string planLayer = "BIM plan::" + bim::currentLevel(doc);
  const auto lines = onLayer(doc, planLayer);
  REQUIRE(lines.size() > 6);
  CHECK(std::count_if(lines.begin(), lines.end(), [&](ObjectId id) { return doc.get(id)->userText.count(link::kElementKey); }) > 0);
  REQUIRE(doc.layerByName(planLayer) != nullptr);
  CHECK(doc.layerByName(planLayer)->locked);
  CHECK(link::rememberedLayerChoices().at("a-wall") == "walls");
  // Nothing twice.
  CHECK_THROWS(run("LayersToBim " + map));

  // A wall changed in BIM: the plan follows.
  auto extent = [&] {
    double top = -1e9;
    for (ObjectId id : onLayer(doc, planLayer)) top = std::max(top, geom::boundingBox(doc.get(id)->shape).max.x);
    return top;
  };
  CHECK(extent() > 10500);
  const std::string far = doc.get(farLine)->userText.at(link::kElementKey);
  sync.engine().call("doc.execute", json{{"command", "element.delete"}, {"args", {{"ids", json::array({far})}}}}.dump());
  run("BimPlans");
  CHECK(extent() < 9500);
}
