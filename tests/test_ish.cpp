// .ish files (the BIM model travels inside) and how the BIM model is shown.
#include <doctest.h>

#include <akriti/bim_view.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <filesystem>

using namespace ak;

namespace {
std::string at(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }
void run(Document& d, const std::string& line) { CommandSession::runLine(d, line, Plane::worldXY(), [](const std::string&) {}); }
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

  io::exportFile(d, at("shilpi-test.ish"));
  Document e;
  io::importFile(e, at("shilpi-test.ish"));
  REQUIRE(e.bimModel());
  CHECK(*e.bimModel() == model);

  d.setBimModel("");
  io::exportFile(d, at("shilpi-test.akr"));  // the old name still works
  io::importFile(e, at("shilpi-test.akr"));
  CHECK_FALSE(e.bimModel());
}

TEST_CASE("ish: the BIM model shows as locked solids and a plan per storey, and is replaced") {
  Document solid;
  run(solid, "Box 0,0,0 4000,200,0 3000");
  io::exportFile(solid, at("shilpi-test-wall.step"));

  Document d;
  run(d, "Line 0,0 100,0");
  CHECK(bim::showModel(d, at("shilpi-test-wall.step"), {{"Level 1", 0}, {"Level 2", 5000}}) == 1);
  CHECK(d.objectCount() == 6);  // the line, the wall, four plan lines of Level 1 (Level 2 cuts nothing)
  for (auto& [id, o] : d.state().objects)
    if (o->userText.count(bim::kViewKey)) CHECK(o->locked == 1);
  CHECK(bim::showModel(d, "", {}) == 0);
  CHECK(d.objectCount() == 1);
}
