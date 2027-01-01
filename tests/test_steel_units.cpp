// Steel in a file whose unit is not the millimetre: its numbers stay millimetres, what is picked and drawn is
// in the file's unit.
#include "steel_helpers.hpp"

#include <akriti/blocks.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/units.hpp>

#include <cstdio>

using namespace ak;
using namespace steeltest;

namespace {
std::string xyz(double x, double y, double z, double mm) {
  char b[128];
  std::snprintf(b, sizeof b, "%.9f,%.9f,%.9f", x / mm, y / mm, z / mm);
  return b;
}
// Two columns, a beam between them and an end plate, the same real size whatever the unit.
void frame(Document& d, LengthUnit unit) {
  d.begin("Units");
  d.setUnits(unit);
  d.commit();
  const double mm = unitToMm(unit);
  const ObjectId left = run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 " + xyz(0, 0, 0, mm) + " enter").front();
  run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 " + xyz(6000, 0, 0, mm) + " enter");
  const ObjectId beam = run(d, "SteelBeam Profile=ISMB250 Depth=Behind " + xyz(0, 0, 4000, mm) + " " + xyz(6000, 0, 4000, mm)).front();
  run(d, "SteelConnect 144 #" + std::to_string(left) + " #" + std::to_string(beam));
}
// Every shape's box in millimetres, object by object.
void sameAs(const Document& d, const Document& mmDoc, double mm) {
  REQUIRE(d.objectIds().size() == mmDoc.objectIds().size());
  for (ObjectId id : mmDoc.objectIds()) {
    CAPTURE(id);
    const auto a = d.get(id), b = mmDoc.get(id);
    REQUIRE(a);
    if (b->shape.IsNull()) {
      CHECK(a->shape.IsNull());
      continue;
    }
    REQUIRE_FALSE(a->shape.IsNull());
    const BBox p = geom::boundingBox(a->shape), q = geom::boundingBox(b->shape);
    CHECK((p.min * mm - q.min).length() < 0.05);
    CHECK((p.max * mm - q.max).length() < 0.05);
  }
}
}  // namespace

TEST_CASE("steel is the same real size in an inch, metre or foot file as in a millimetre one") {
  Document plain;
  frame(plain, LengthUnit::Millimetre);
  for (const LengthUnit unit : {LengthUnit::Inch, LengthUnit::Metre, LengthUnit::Foot}) {
    CAPTURE(unitName(unit));
    const double mm = unitToMm(unit);
    Document d;
    frame(d, unit);
    sameAs(d, plain, mm);
    // Moved and copied by distances in the file's unit.
    Document moved = Document{};
    frame(moved, unit);
    Document wanted;
    frame(wanted, LengthUnit::Millimetre);
    for (Document* q : {&moved, &wanted}) {
      const double per = q == &moved ? mm : 1;
      q->selectOnly(q->objectIds());
      run(*q, "Move " + xyz(0, 0, 0, per) + " " + xyz(1000, 500, 0, per));
    }
    sameAs(moved, wanted, mm);
    // Saved and opened again.
    Document back;
    io::fromAkrString(back, io::toAkrString(d));
    sameAs(back, plain, mm);
  }
}

TEST_CASE("changing the file's unit leaves steel the size it is") {
  Document plain, d;
  frame(plain, LengthUnit::Millimetre);
  frame(d, LengthUnit::Millimetre);
  units::change(d, LengthUnit::Metre, true);
  sameAs(d, plain, 1000);
  units::change(d, LengthUnit::Inch, false);  // numbers kept: steel is real millimetres all the same
  sameAs(d, plain, 25.4);
  units::change(d, LengthUnit::Millimetre, true);
  sameAs(d, plain, 1);
}

TEST_CASE("steel in a block is the right size in a metre file") {
  Document d;
  frame(d, LengthUnit::Metre);
  std::vector<Object> members;
  for (ObjectId id : d.objectIds()) members.push_back(*d.get(id));
  Document with;
  with.begin("Units");
  with.setUnits(LengthUnit::Metre);
  with.commit();
  const int block = blocks::define(with, "Frame", members, Plane{});
  with.begin("Use");
  const ObjectId use = with.add(blocks::use(with, block, blocks::Matrix{1, 0, 0, 2, 0, 1, 0, 0, 0, 0, 1, 0}));
  with.commit();
  const BBox b = geom::boundingBox(with.get(use)->shape);
  CHECK(b.max.z == doctest::Approx(4.5).epsilon(0.001));
  CHECK(b.max.x - b.min.x == doctest::Approx(6.3).epsilon(0.01));  // 6 m between 300 deep columns
  CHECK(b.max.x == doctest::Approx(8.15).epsilon(0.01));  // placed 2 m along
}

// A use at the origin is the case that was refused, and one away from it the other.
TEST_CASE("changing the unit or exporting works with a block of steel in the file") {
  Document d;
  d.begin("Units");
  d.setUnits(LengthUnit::Millimetre);
  d.commit();
  run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 0,0,0 enter");
  const std::vector<Object> members{*d.get(d.objectIds().front())};
  const int block = blocks::define(d, "Column", members, Plane{});
  d.begin("Use");
  const ObjectId home = d.add(blocks::use(d, block, blocks::Matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}));
  const ObjectId use = d.add(blocks::use(d, block, blocks::Matrix{1, 0, 0, 3000, 0, 1, 0, 0, 0, 0, 1, 0}));
  d.commit();
  const auto size = [&] { return geom::boundingBox(d.get(use)->shape); };
  const double tall = size().max.z, along = size().max.x;
  for (const bool keepSize : {true, false}) {
    CAPTURE(keepSize);
    units::change(d, LengthUnit::Metre, keepSize);
    CHECK(size().max.z == doctest::Approx(tall / 1000).epsilon(0.001));  // steel is its real size either way
    if (keepSize) CHECK(size().max.x == doctest::Approx(along / 1000).epsilon(0.001));
    Document mm;
    units::copyInMm(d, mm);  // as STEP and IFC are written
    CHECK(geom::boundingBox(mm.get(use)->shape).max.z == doctest::Approx(tall).epsilon(0.001));
    CHECK(geom::boundingBox(mm.get(home)->shape).max.z == doctest::Approx(tall).epsilon(0.001));
    CHECK(geom::boundingBox(d.get(home)->shape).max.z == doctest::Approx(tall / 1000).epsilon(0.001));
    CHECK(d.undo());
    CHECK(size().max.z == doctest::Approx(tall).epsilon(0.001));
  }
}
