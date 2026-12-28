// .ish files (the BIM model travels inside) and how the BIM model is shown.
#include <doctest.h>

#include <akriti/bim_plans.hpp>
#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>

using namespace ak;

namespace {
std::string at(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }
void run(Document& d, const std::string& line) { CommandSession::runLine(d, line, Plane::worldXY(), [](const std::string&) {}); }

// Walls as Lapin's STEP export writes them: each product named by its element's id, name and class,
// each solid with a colour (here Design Studio's own export, dressed up).
struct Wall {
  std::string id, name, box;
};
std::string lapinStep(const char* file, const std::vector<Wall>& walls) {
  Document d;
  for (auto& w : walls) run(d, "Box " + w.box);
  const std::string path = at(file);
  io::exportFile(d, path);
  std::ifstream in(path, std::ios::binary);
  const std::string step{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  in.close();

  std::string out;
  const std::regex product("=\\s*PRODUCT\\s*\\(\\s*'[^']*'\\s*,\\s*'[^']*'\\s*,\\s*'[^']*'");
  std::size_t last = 0, n = 0;
  for (std::sregex_iterator m(step.begin(), step.end(), product), end; m != end; ++m, ++n) {
    REQUIRE(n < walls.size());
    out += step.substr(last, std::size_t(m->position()) - last) + "=PRODUCT('" + walls[n].id + "','" + walls[n].name + "','IfcWall'";
    last = std::size_t(m->position() + m->length());
  }
  REQUIRE(n == walls.size());
  out += step.substr(last);

  std::string colours;
  const std::regex brep("#(\\d+)\\s*=\\s*MANIFOLD_SOLID_BREP");
  int next = 900000;
  for (std::sregex_iterator m(out.begin(), out.end(), brep), end; m != end; ++m) {
    auto ref = [&](int k) { return "#" + std::to_string(next + k); };
    colours += ref(1) + "=COLOUR_RGB('',1.,0.,0.);\n" + ref(2) + "=FILL_AREA_STYLE_COLOUR(''," + ref(1) + ");\n" + ref(3) + "=FILL_AREA_STYLE('',(" + ref(2) +
               "));\n" + ref(4) + "=SURFACE_STYLE_FILL_AREA(" + ref(3) + ");\n" + ref(5) + "=SURFACE_SIDE_STYLE('',(" + ref(4) + "));\n" + ref(6) +
               "=SURFACE_STYLE_USAGE(.BOTH.," + ref(5) + ");\n" + ref(7) + "=PRESENTATION_STYLE_ASSIGNMENT((" + ref(6) + "));\n" + ref(8) +
               "=STYLED_ITEM('color',(" + ref(7) + "),#" + (*m)[1].str() + ");\n";
    next += 10;
  }
  out.insert(out.rfind("ENDSEC;"), colours);
  out.insert(out.find("HEADER;") + 7, "\n/* Lapin STEP export */");
  std::ofstream(path, std::ios::binary | std::ios::trunc) << out;
  return path;
}

// The solids that show the BIM model, by element.
std::map<std::string, ObjectPtr> shownElements(const Document& d) {
  std::map<std::string, ObjectPtr> out;
  for (auto& [id, o] : d.state().objects)
    if (o->userText.count(bim::kViewKey) && o->kind() != GeomKind::Curve) out[o->userText.at(bim::kViewElementKey)] = o;
  return out;
}
}  // namespace

TEST_CASE("ish: the BIM model is kept, byte for byte, and undo leaves it alone") {
  Document d;
  run(d, "Box 0,0,0 10,10,0 10");
  std::string model = "PK\x03\x04";
  for (int i = 0; i < 1000; ++i) model += static_cast<char>(i * 7);
  const auto before = d.contentCounter();
  d.setBimModel(model);
  CHECK(d.contentCounter() != before);  // so it counts as unsaved work
  d.undo();
  REQUIRE(d.bimModel());
  CHECK(*d.bimModel() == model);

  io::exportFile(d, at("design-studio-test.ish"));
  Document e;
  io::importFile(e, at("design-studio-test.ish"));
  REQUIRE(e.bimModel());
  CHECK(*e.bimModel() == model);

  d.setBimModel("");
  io::exportFile(d, at("design-studio-test.akr"));  // the old name still works
  io::importFile(e, at("design-studio-test.akr"));
  CHECK_FALSE(e.bimModel());
}

TEST_CASE("ish: the BIM model shows as solids and a locked plan per storey, and is replaced") {
  Document solid;
  run(solid, "Box 0,0,0 4000,200,0 3000");
  io::exportFile(solid, at("design-studio-test-wall.step"));

  Document d;
  run(d, "Line 0,0 100,0");
  CHECK(bim::showModel(d, at("design-studio-test-wall.step"), {{"Level 1", 0}, {"Level 2", 5000}}) == 1);
  CHECK(d.objectCount() == 6);  // the line, the wall, four plan lines of Level 1 (Level 2 cuts nothing)
  for (auto& [id, o] : d.state().objects)
    if (o->userText.count(bim::kViewKey)) CHECK(o->locked == (o->kind() == GeomKind::Curve ? 1 : 0));
  CHECK(bim::showModel(d, "", {}) == 0);
  CHECK(d.objectCount() == 1);
}

TEST_CASE("ish: a BIM element keeps its id, name, class, colour and floor, and only what changed is replaced") {
  const std::vector<bim::Storey> floors{{"Ground", 0}, {"First", 3500}};
  const Wall first{"w1", "North wall", "0,0,0 4000,200,0 3000"}, second{"w2", "W\\X2\\00E4\\X0\\nde", "0,2000,0 4000,2200,0 3000"};
  const std::string two = lapinStep("design-studio-test-walls.step", {first, second});

  Document d;
  CHECK(bim::showModel(d, two, floors) == 2);
  const auto before = shownElements(d);
  REQUIRE(before.count("w1"));
  REQUIRE(before.count("w2"));
  CHECK(before.at("w1")->name == "North wall");
  CHECK(before.at("w2")->name == "W\xC3\xA4nde");
  CHECK(before.at("w1")->userText.at(bim::kViewClassKey) == "IfcWall");
  CHECK(before.at("w1")->userText.at(bim::kViewFloorKey) == "Ground");
  REQUIRE(before.at("w1")->color);
  CHECK(int(before.at("w1")->color->r) == 255);
  CHECK(int(before.at("w1")->color->g) == 0);
  CHECK(d.isSelectable(*before.at("w1")));
  CHECK(bim::elevationOf(d, "First") == doctest::Approx(3500));  // the model's floors are Design Studio's levels too

  // Shown again unchanged: nothing is touched, plan lines included.
  const auto ids = d.objectIds();
  const auto counter = d.contentCounter();
  CHECK(bim::showModel(d, two, floors) == 2);
  CHECK(d.objectIds() == ids);
  CHECK(d.contentCounter() == counter);

  // One wall made taller: only its solid is replaced, and it stays the same object.
  const std::string changed = lapinStep("design-studio-test-walls2.step", {first, {second.id, second.name, "0,2000,0 4000,2200,0 3400"}});
  CHECK(bim::showModel(d, changed, floors) == 2);
  const auto after = shownElements(d);
  CHECK(after.at("w1")->revision == before.at("w1")->revision);
  CHECK(after.at("w2")->id == before.at("w2")->id);
  CHECK(after.at("w2")->revision != before.at("w2")->revision);

  // Saved and opened again, the elements are the same ones.
  io::exportFile(d, at("design-studio-test-walls.ish"));
  Document e;
  io::importFile(e, at("design-studio-test-walls.ish"));
  CHECK(bim::showModel(e, changed, floors) == 2);
  CHECK(shownElements(e).at("w1")->id == after.at("w1")->id);
  CHECK(shownElements(e).at("w2")->id == after.at("w2")->id);

  // The engine's word on the floor goes before the height.
  bim::setFloors(e, R"([{"id":"s1","type":"IfcBuildingStorey","name":"First"},{"id":"w1","type":"IfcWall","storeyId":"s1"}])");
  CHECK(shownElements(e).at("w1")->userText.at(bim::kViewFloorKey) == "First");
  CHECK(shownElements(e).at("w2")->userText.at(bim::kViewFloorKey) == "Ground");
}

TEST_CASE("ish: Lapin's plan offered for a floor is drawn though the solids are the same") {
  const std::string one = lapinStep("design-studio-test-offer.step", {{"w1", "North wall", "0,0,0 4000,200,0 3000"}});
  Document d;
  CHECK(bim::showModel(d, one, {{"Ground", 0}}) == 1);
  bim::offerPlan("Ground", "0\nSECTION\n2\nENTITIES\n0\nLINE\n10\n0\n20\n0\n11\n9000\n21\n0\n0\nENDSEC\n0\nEOF\n");
  CHECK(bim::showModel(d, one, {{"Ground", 0}}) == 1);
  const Layer* plan = d.layerByName("BIM plan::Ground");
  REQUIRE(plan);
  int lines = 0;
  for (auto& [id, o] : d.state().objects) lines += o->layer == plan->id;
  CHECK(lines == 1);
  CHECK_FALSE(bim::hasOfferedPlans());
}

TEST_CASE("ish: an object sent to BIM and still on show is not shown a second time") {
  const std::string two = lapinStep("design-studio-test-own.step", {{"w1", "North wall", "0,0,0 4000,200,0 3000"}, {"w2", "South wall", "0,2000,0 4000,2200,0 3000"}});
  Document d;
  run(d, "Box 0,0,0 4000,200,0 3000");
  const ObjectId own = d.objectIds().back();
  Object o = *d.get(own);
  o.userText["bim.element"] = "w1";
  o.userText["bim.source"] = std::to_string(own);
  o.userText["bim.owner"] = "bim";
  d.replace(own, o);
  CHECK(bim::showModel(d, two, {{"Ground", 0}}) == 1);
  CHECK(shownElements(d).count("w1") == 0);
  CHECK(shownElements(d).count("w2") == 1);

  o = *d.get(own);
  o.hidden = 1;  // as SendToLapin leaves it
  d.replace(own, o);
  CHECK(bim::showModel(d, two, {{"Ground", 0}}) == 2);
  CHECK(shownElements(d).count("w1") == 1);

  // A shape still edited in 3D brings up no locked copy, hidden or not.
  o = *d.get(own);
  o.userText["bim.owner"] = "shilpi";
  d.replace(own, o);
  CHECK(bim::showModel(d, two, {{"Ground", 0}}) == 1);
  CHECK(shownElements(d).count("w1") == 0);
}
