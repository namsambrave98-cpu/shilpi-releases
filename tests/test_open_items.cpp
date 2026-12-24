// Things that were wrong or missing and are not any more.
#include <akriti/commands.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace ak;

namespace {
ObjectId run(Document& doc, const std::string& line) {
  auto made = CommandSession::runLine(doc, line, Plane::worldXY(), [](const std::string&) {});
  return made.empty() ? kNoObject : made[0];
}
ObjectId newest(const Document& doc) {
  auto ids = doc.objectIds();
  return *std::max_element(ids.begin(), ids.end());
}
std::string say(ObjectId id) { return "#" + std::to_string(id); }
}  // namespace

TEST_CASE("Chamfer takes a typed number as both its distances") {
  Document doc;
  const ObjectId a = run(doc, "Line 0,0 100,0"), b = run(doc, "Line 0,0 0,100");
  run(doc, "Chamfer 10 " + say(a) + "@60,0,0 " + say(b) + "@0,60,0");
  CHECK(geom::length(doc.get(newest(doc))->shape) == doctest::Approx(std::sqrt(200.0)));
}

TEST_CASE("RefitTrim works on a corner cut, a disk and a triangle") {
  for (const char* outline : {"Polyline 0,0 20,0 20,10 10,20 0,20 close", "Circle 10,10 5", "Polyline 0,0 20,0 10,15 close",
                              "Polyline 0,0 20,0 14,12 2,9 close"}) {
    CAPTURE(outline);
    Document doc;
    const ObjectId c = run(doc, outline);
    run(doc, "PlanarSrf " + say(c) + " enter");
    const ObjectId face = newest(doc);
    const double area = geom::area(doc.get(face)->shape);
    CHECK_NOTHROW(run(doc, "RefitTrim " + say(face) + ".e1"));
    CHECK(geom::area(doc.get(face)->shape) == doctest::Approx(area).epsilon(0.02));
  }
}

TEST_CASE("Circle and Arc take Rhino's ways of being drawn") {
  const double pi = 3.14159265358979;
  auto len = [](const std::string& line) {
    Document doc;
    const ObjectId id = run(doc, line);
    return geom::length(doc.get(id)->shape);
  };
  CHECK(len("Circle 0,0 5") == doctest::Approx(10 * pi));
  CHECK(len("Circle 0,0 Diameter 10") == doctest::Approx(10 * pi));
  CHECK(len("Circle 0,0 Circumference 100") == doctest::Approx(100));
  CHECK(len("Circle 2Point 0,0 10,0") == doctest::Approx(10 * pi));
  CHECK(len("Circle 3Point 0,0 10,0 5,5") == doctest::Approx(10 * pi));
  CHECK(len("Arc 10,0 0,10 -10,0") == doctest::Approx(10 * pi));
  CHECK(len("Arc Center 0,0 10,0 0,10") == doctest::Approx(5 * pi));
  CHECK(len("Arc Center 0,0 10,0 270") == doctest::Approx(15 * pi));
  CHECK(len("Arc Center 0,0 10,0 -90") == doctest::Approx(5 * pi));
  CHECK(len("Arc Direction 10,0 -10,0 10,10") == doctest::Approx(10 * pi));
  Document doc;
  const ObjectId c = run(doc, "Circle 3Point 0,0,0 10,0,0 5,0,5");
  CHECK(geom::boundingBox(doc.get(c)->shape).size().z == doctest::Approx(10));
}

TEST_CASE("words left over on a typed line are said so") {
  for (const char* line : {"Line 0,0 10,0 banana", "Circle 0,0 5 banana", "Rectangle 0,0 5,5 banana"}) {
    Document doc;
    std::string said;
    CommandSession::runLine(doc, line, Plane::worldXY(), [&](const std::string& m) { said += m + "\n"; });
    CHECK_MESSAGE(said.find("left out: banana") != std::string::npos, line);
    CHECK(doc.objectCount() == 1);
  }
  Document doc;
  std::string said;
  run(doc, "Line 0,0 10,0");
  CommandSession::runLine(doc, "Delete all enter banana", Plane::worldXY(), [&](const std::string& m) { said += m + "\n"; });
  CHECK(said.find("left out: banana") != std::string::npos);
  said.clear();
  CommandSession::runLine(doc, "Line 0,0 10,0 enter", Plane::worldXY(), [&](const std::string& m) { said += m + "\n"; });
  CHECK(said.find("left out") == std::string::npos);
}

TEST_CASE("ExtrudeCrv takes Solid as an option, and a distance typed or pointed") {
  Document doc;
  const ObjectId r = run(doc, "Rectangle 0,0 10,5");
  CHECK(geom::volume(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter 8"))->shape) == doctest::Approx(400));
  CHECK(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter 8 No"))->kind() == GeomKind::PolySurface);
  CHECK(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter Solid=No 8"))->kind() == GeomKind::PolySurface);
  CHECK(geom::volume(doc.get(run(doc, "ExtrudeCrv " + say(r) + " enter 5,2,3 Yes"))->shape) == doctest::Approx(150));
  // The preview follows the pointer.
  CommandSession s(doc, [](const std::string&) {});
  s.start("ExtrudeCrv " + say(r) + " enter Solid=Yes");
  const auto pv = s.preview(Vec3{5, 2.5, 6});
  REQUIRE(pv);
  REQUIRE(pv->shapes.size() == 1);
  CHECK(geom::volume(pv->shapes[0]) == doctest::Approx(300));
}

TEST_CASE("A drawing comes into the model at its real size, in the model's unit") {
  draft::MemDb db;
  draft::Session drawing(db, [](const std::string&) {});
  drawing.script("LINE 0,0 2500,0 \n");
  drawing.script("CIRCLE 0,0 500 \n");
  const auto path = std::filesystem::temp_directory_path() / "akriti_open_items_drawing.akd";
  std::ofstream(path, std::ios::binary) << draft::writeDrawing(db);
  Document doc;
  doc.editState("Units", [](Document::State& s) { s.units = LengthUnit::Metre; });
  const auto report = io::importFile(doc, path.string());
  std::filesystem::remove(path);
  CHECK(report.objects == 2);
  double longest = 0;
  for (auto id : doc.objectIds()) longest = std::max(longest, geom::boundingBox(doc.get(id)->shape).max.x);
  CHECK(longest == doctest::Approx(2.5).epsilon(1e-4));
}

TEST_CASE("A model in metres is saved as a .3dm at its real size") {
  if (!io::has3dmSupport()) return;
  Document doc;
  doc.editState("Units", [](Document::State& s) { s.units = LengthUnit::Metre; });
  run(doc, "Line 0,0 2.5,0");
  const auto path = std::filesystem::temp_directory_path() / "akriti_open_items_metres.3dm";
  io::save3dm(doc, path.string(), {});
  Document back;
  io::import3dm(back, path.string());
  std::filesystem::remove(path);
  REQUIRE(back.objectCount() == 1);
  CHECK(geom::length(back.get(back.objectIds()[0])->shape) == doctest::Approx(2500));
}
