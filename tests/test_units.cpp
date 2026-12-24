// Typed units, and changing the unit of a file.
#include <doctest.h>

#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/onefile.hpp>
#include <akriti/units.hpp>

#include "temp_file.hpp"

using namespace ak;

namespace {
ObjectPtr only(const Document& doc) {
  REQUIRE(doc.objectCount() == 1);
  return doc.get(doc.objectIds()[0]);
}
ObjectId run(Document& doc, const std::string& line) {
  auto made = CommandSession::runLine(doc, line, Plane::worldXY(), [](const std::string&) {});
  return made.empty() ? kNoObject : made[0];
}
double lengthOf(const Document& doc, ObjectId id) { return geom::length(doc.get(id)->shape); }
}  // namespace

TEST_CASE("lengths written with their unit") {
  CHECK(*lengthInMm("5mm") == doctest::Approx(5));
  CHECK(*lengthInMm("2.5cm") == doctest::Approx(25));
  CHECK(*lengthInMm("1.2m") == doctest::Approx(1200));
  CHECK(*lengthInMm("4'") == doctest::Approx(1219.2));
  CHECK(*lengthInMm("6\"") == doctest::Approx(152.4));
  CHECK(*lengthInMm("4'6\"") == doctest::Approx(1371.6));
  CHECK(*lengthInMm("4'6") == doctest::Approx(1371.6));
  CHECK(*lengthInMm("5'-6 1/2\"") == doctest::Approx(66.5 * 25.4));
  CHECK(*lengthInMm("1/2\"") == doctest::Approx(12.7));
  CHECK(*lengthInMm("-2ft") == doctest::Approx(-609.6));
  CHECK(*lengthInMm("1m50cm") == doctest::Approx(1500));
  CHECK(*lengthInMm("3IN") == doctest::Approx(76.2));
  for (const char* no : {"5", "abc", "5x", "mm", "4'x", "", "1..2m", "inf", "5,2mm"}) CHECK_MESSAGE(!lengthInMm(no), no);
  double v = 0;
  CHECK(parseLengthText("2m", LengthUnit::Millimetre, v));
  CHECK(v == doctest::Approx(2000));
  CHECK(parseLengthText("250", LengthUnit::Metre, v));
  CHECK(v == doctest::Approx(250));
  CHECK(parseLengthText("250mm", LengthUnit::Metre, v));
  CHECK(v == doctest::Approx(0.25));
}

TEST_CASE("typed lines take units, in the file's own unit") {
  Document doc;
  const ObjectId line = run(doc, "Line 0,0 1m,0");
  CHECK(lengthOf(doc, line) == doctest::Approx(1000));
  const ObjectId feet = run(doc, "Line 0,0 4'6\",0");
  CHECK(lengthOf(doc, feet) == doctest::Approx(1371.6));
  const ObjectId polar = run(doc, "Line 0,0 2cm<90");
  CHECK(lengthOf(doc, polar) == doctest::Approx(20));
  const ObjectId circle = run(doc, "Circle 0,0 1\"");
  CHECK(lengthOf(doc, circle) == doctest::Approx(2 * 3.14159265358979 * 25.4));

  Document metres;
  units::change(metres, LengthUnit::Metre, true);
  const ObjectId m = run(metres, "Line 0,0 2,0");
  CHECK(lengthOf(metres, m) == doctest::Approx(2));
  const ObjectId mm = run(metres, "Line 0,0 500mm,0");
  CHECK(lengthOf(metres, mm) == doctest::Approx(0.5));
}

TEST_CASE("changing the unit keeps sizes or keeps numbers") {
  Document doc;
  const ObjectId id = run(doc, "Line 0,0 1000,0");
  run(doc, "Units m Yes");
  CHECK(doc.state().units == LengthUnit::Metre);
  CHECK(lengthOf(doc, id) == doctest::Approx(1));
  doc.undo();
  CHECK(doc.state().units == LengthUnit::Millimetre);
  CHECK(lengthOf(doc, id) == doctest::Approx(1000));
  run(doc, "Units m No");
  CHECK(lengthOf(doc, id) == doctest::Approx(1000));
  run(doc, "Units ft Yes");
  CHECK(lengthOf(doc, id) == doctest::Approx(1000 / 0.3048));
}

TEST_CASE("a wall's usual size is the same size in any unit") {
  Document mm, m;
  units::change(m, LengthUnit::Metre, true);
  const ObjectId a = run(mm, "Wall 0,0 3000,0 enter"), b = run(m, "Wall 0,0 3,0 enter");
  CHECK(geom::volume(mm.get(a)->shape) == doctest::Approx(3000.0 * 230 * 3000));
  CHECK(geom::volume(m.get(b)->shape) == doctest::Approx(3.0 * 0.23 * 3));
}

TEST_CASE("dimensions read the same after the unit changes, and at their real size") {
  Document doc;
  run(doc, "Dim 0,0 1000,0 500,300");
  const auto before = only(doc);
  REQUIRE(before->annotation);
  const double height = before->annotation->height;
  run(doc, "Units m Yes");
  const auto after = only(doc);
  CHECK(after->annotation->height == doctest::Approx(height / 1000));
  CHECK(after->annotation->display.find('1') != std::string::npos);
  CHECK(geom::boundingBox(after->shape).size().x == doctest::Approx(1).epsilon(0.05));
}

TEST_CASE("a file in metres is written out in millimetres and read back the same size") {
  Document doc;
  units::change(doc, LengthUnit::Metre, true);
  run(doc, "Box 0,0,0 2,1,0 3");
  const std::string step = tempFile("units.step");
  io::exportFile(doc, step);
  Document mm;
  io::importFile(mm, step);
  CHECK(geom::volume(only(mm)->shape) == doctest::Approx(6e9));
  Document back;
  units::change(back, LengthUnit::Metre, true);
  io::importFile(back, step);
  CHECK(geom::volume(only(back)->shape) == doctest::Approx(6));
  CHECK(doc.state().units == LengthUnit::Metre);
  CHECK(geom::volume(only(doc)->shape) == doctest::Approx(6));
}

TEST_CASE("the drawing and the model change unit together") {
  Document doc;
  draft::MemDb db;
  draft::Session s(db, [](const std::string&) {});
  s.script("LINE 0,0 1m,0 \n");
  onefile::Links links;
  onefile::sync(db, doc, links, onefile::Side::Drawing);
  CHECK(geom::length(only(doc)->shape) == doctest::Approx(1000));
  units::change(doc, LengthUnit::Metre, true);
  units::changeDrawing(db, LengthUnit::Metre, 0.001);
  CHECK(db.tables().insunits == "Meters");
  onefile::sync(db, doc, links, onefile::Side::Model);
  CHECK(geom::length(only(doc)->shape) == doctest::Approx(1));
  const auto* e = db.get(db.orderOf("").at(0));
  REQUIRE(e);
  CHECK(draft::dist(e->p(0), e->p(1)) == doctest::Approx(1));
  // Typed in the drawing with another unit, a length comes out in metres.
  s.script("LINE 0,1 250mm,1 \n");
  const auto* f = db.get(db.orderOf("").at(1));
  REQUIRE(f);
  CHECK(draft::dist(f->p(0), f->p(1)) == doctest::Approx(0.25));
}

TEST_CASE("feet and inches in a drawing that is in millimetres") {
  draft::MemDb db;
  draft::Session s(db, [](const std::string&) {});
  s.script("LINE 0,0 @4'6\"<0 \n");
  REQUIRE(db.orderOf("").size() == 1);
  const auto* e = db.get(db.orderOf("")[0]);
  CHECK(draft::dist(e->p(0), e->p(1)) == doctest::Approx(1371.6));
}

TEST_CASE("a copied state goes on numbering after its objects") {
  Document doc;
  const ObjectId a = run(doc, "Line 0,0 10,0"), b = run(doc, "Line 0,0 0,10");
  Document copy;
  copy.editState("Copy", [&](Document::State& s) { s = doc.state(); });
  const ObjectId c = run(copy, "Line 0,0 5,5");
  CHECK(c != a);
  CHECK(c != b);
  CHECK(copy.objectCount() == 3);
}

TEST_CASE("ThicknessAnalysis with windows leaves the model alone") {
  Document doc;
  run(doc, "Box 0,0,0 100,80 40");
  run(doc, "Box 120,0,0 220,80 4");
  std::shared_ptr<Document> shown;
  setAnalysisDisplay([&](std::shared_ptr<Document> d) { shown = d; });
  const auto before = doc.contentCounter();
  run(doc, "ThicknessAnalysis all enter enter enter enter");
  setAnalysisDisplay({});
  CHECK(doc.objectCount() == 2);
  CHECK(doc.contentCounter() == before);
  CHECK(doc.state().layers.size() == 1);
  REQUIRE(shown);
  std::size_t copies = 0;
  for (ObjectId id : shown->objectIds())
    if (shown->get(id)->userText.count("Thickness")) ++copies;
    else CHECK(shown->get(id)->hidden);
  CHECK(copies >= 3);
  CHECK(shown->objectCount() == copies + 2);
}
