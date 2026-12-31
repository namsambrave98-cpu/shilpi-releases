// Structural mode: the numbered components make parts, holes and bolts, and solve again when
// their members change.
#include "steel_helpers.hpp"

#include <akriti/io.hpp>
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/component.hpp>

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>

#include <cmath>
#include <map>

using namespace steeltest;

namespace {
double overlap(const Document& d, ObjectId a, ObjectId b) {
  BRepAlgoAPI_Common c(steel::exactShape(entity(d, a)), steel::exactShape(entity(d, b)));
  return c.IsDone() ? volume(c.Shape()) : -1;
}
std::string n(ObjectId id) { return " #" + std::to_string(id); }
struct Box {
  double y0, y1, z0, z1;
};
Box boxOf(const Document& d, ObjectId id) {
  Bnd_Box b;
  BRepBndLib::AddOptimal(steel::exactShape(entity(d, id)), b, false, false);
  double x0, y0, z0, x1, y1, z1;
  b.Get(x0, y0, z0, x1, y1, z1);
  return {y0, y1, z0, z1};
}

// No part of a joint runs through another, its bolts drill what they list, and nothing failed.
void checkJoint(const Document& d, ObjectId j) {
  const auto& jd = joint(d, j);
  std::string notes;
  for (auto& s : jd.notes) notes += s + " | ";
  CAPTURE(notes);
  CHECK(jd.state == steel::JointData::Ok);
  std::vector<ObjectId> parts = jd.inputs;
  for (auto id : steel::steelObjects(d))
    if (entity(d, id).owner == j && entity(d, id).as<steel::PartData>()) parts.push_back(id);
  for (std::size_t i = 0; i < parts.size(); ++i)
    for (std::size_t k = i + 1; k < parts.size(); ++k) {
      const double v = overlap(d, parts[i], parts[k]);
      CAPTURE(parts[i]);
      CAPTURE(parts[k]);
      CHECK(v < 2000);  // fillet radii may touch a plate by a sliver
    }
  for (auto id : steel::steelObjects(d))
    if (entity(d, id).owner == j)
      if (const auto* b = entity(d, id).as<steel::BoltData>()) {
        CHECK(entity(d, id).boltAt.size() > 0);
        CHECK(entity(d, id).grip > 0);
        CHECK(entity(d, id).grip < 80);
        CHECK_FALSE(entity(d, b->boltTo).holes.empty());
        for (auto o : b->others) CHECK_FALSE(entity(d, o).holes.empty());
      }
}
}  // namespace

TEST_CASE("every listed component has a name, fields and a solver") {
  CHECK(steel::components().size() >= 12);
  for (auto& c : steel::components()) {
    CAPTURE(c.number);
    CHECK(c.solve);
    CHECK_FALSE(c.name.empty());
    CHECK_FALSE(c.fields.empty());
    CHECK(steel::componentByNumber(c.number) == &c);
  }
  CHECK(steel::findComponents("end plate").size() >= 2);
  CHECK(steel::findComponents("144").size() == 1);
}

TEST_CASE("end plate 144: plate on the flange, beam shortened, bolts drill both") {
  Frame f;
  const ObjectId j = run(f.doc, "SteelConnect 144" + n(f.left) + n(f.beam)).front();
  checkJoint(f.doc, j);
  const ObjectId plate = made(f.doc, j, "plate");
  // The plate touches the column flange at x = 150 and the beam starts after it.
  CHECK(part(f.doc, plate).profile.rfind("PL", 0) == 0);
  const double tp = steel::plateThickness(part(f.doc, plate).profile);
  const auto placed = steel::placedParts(entity(f.doc, plate)).front();
  CHECK(placed.frame.origin.x == doctest::Approx(150 + tp / 2));
  CHECK(steel::cutLength(entity(f.doc, f.beam)) == doctest::Approx(6000 - 150 - tp));
  const ObjectId bolts = made(f.doc, j, "bolts");
  CHECK(entity(f.doc, bolts).boltAt.size() == 4);  // two rows fit the flat of an ISMB250's web
  CHECK(entity(f.doc, f.left).holes.size() == 4);
  CHECK(entity(f.doc, plate).holes.size() == 4);
  CHECK(entity(f.doc, bolts).grip == doctest::Approx(tp + 13.1));
  // M16 8.8 unless a size is typed: two washers, the nut and two threads past the grip.
  CHECK(entity(f.doc, bolts).as<steel::BoltData>()->size == 16);
  CHECK(entity(f.doc, bolts).as<steel::BoltData>()->standard == "IS1364-8.8");
  const steel::BoltSize z = steel::boltSize(16);
  CHECK(entity(f.doc, bolts).boltLength >= entity(f.doc, bolts).grip + 2 * z.washerT + z.nut + 2 * z.pitch);

  SUBCASE("a deeper beam: same objects, more rows") {
    run(f.doc, "SteelModify" + n(f.beam) + " profile ISMB450");
    checkJoint(f.doc, j);
    CHECK(made(f.doc, j, "plate") == plate);
    CHECK(made(f.doc, j, "bolts") == bolts);
    CHECK(entity(f.doc, bolts).boltAt.size() == 10);
    CHECK(entity(f.doc, f.left).holes.size() == 10);
  }
  SUBCASE("a changed setting solves again") {
    run(f.doc, "SteelModify" + n(j) + " rows 3");
    CHECK(entity(f.doc, bolts).boltAt.size() == 6);
    CHECK(entity(f.doc, f.left).holes.size() == 6);
  }
  SUBCASE("deleting the beam takes the joint and the column's holes with it") {
    run(f.doc, "Delete" + n(f.beam) + " enter");
    CHECK(f.doc.objectCount() == 2);
    CHECK(entity(f.doc, f.left).holes.empty());
    CHECK(part(f.doc, f.left).cuts.empty());
  }
  SUBCASE("moving the whole frame moves the joint with it") {
    run(f.doc, "Move" + n(f.left) + n(f.right) + n(f.beam) + " enter 0,0,0 100,200,0");
    checkJoint(f.doc, j);
    CHECK(steel::placedParts(entity(f.doc, plate)).front().frame.origin.x == doctest::Approx(250 + tp / 2));
  }
  SUBCASE("a plate deleted by hand stays deleted") {
    run(f.doc, "Delete" + n(plate) + " enter");
    run(f.doc, "SteelModify" + n(j) + " rows 4");
    CHECK(steel::ownedBy(f.doc, j, "plate") == kNoObject);
  }
  SUBCASE("explode keeps everything, loose") {
    run(f.doc, "SteelExplode" + n(j));
    CHECK_FALSE(f.doc.get(j));
    CHECK(entity(f.doc, plate).owner == kNoObject);
    CHECK_FALSE(part(f.doc, f.beam).cuts.empty());
    run(f.doc, "SteelModify" + n(f.beam) + " profile ISMB300");
    CHECK(part(f.doc, plate).profile.rfind("PL", 0) == 0);
  }
}

TEST_CASE("joints on a column's web and on a beam's web") {
  Document d;
  const auto col = run(d, "SteelColumn Profile=ISMB300 Top=4500 Bottom=0 0,0,0 enter").front();
  const auto side = run(d, "SteelBeam Profile=ISMB200 Depth=Behind 0,0,3000 0,3000,3000").front();
  const auto j = run(d, "SteelConnect 146" + n(col) + n(side)).front();
  checkJoint(d, j);
  // Shear plate on the web (x = 0 plane), beam fitted 10 short of it.
  CHECK(steel::cutLength(entity(d, side)) == doctest::Approx(3000 - 7.7 / 2 - 10).epsilon(0.001));

  const auto main = run(d, "SteelBeam Profile=ISMB400 Depth=Behind 5000,0,3000 5000,6000,3000").front();
  const auto sec = run(d, "SteelBeam Profile=ISMB250 Depth=Behind 5000,3000,3000 8000,3000,3000").front();
  for (int number : {146, 144, 141}) {
    CAPTURE(number);
    const auto jj = run(d, "SteelConnect " + std::to_string(number) + n(main) + n(sec)).front();
    checkJoint(d, jj);
    // Tops level, so the secondary is notched at the top.
    bool notched = false;
    for (auto& c : part(d, sec).cuts)
      if (c.key == "notch.top") notched = true;
    CHECK(notched);
    d.undo();
  }
}

TEST_CASE("two sided joints share bolts through the main web") {
  Document d;
  const auto main = run(d, "SteelBeam Profile=ISMB400 Depth=Behind 0,0,3000 0,6000,3000").front();
  const auto a = run(d, "SteelBeam Profile=ISMB250 Depth=Behind 0,3000,3000 3000,3000,3000").front();
  const auto b = run(d, "SteelBeam Profile=ISMB250 Depth=Behind -3000,3000,3000 0,3000,3000").front();
  for (int number : {142, 143}) {
    CAPTURE(number);
    const auto j = run(d, "SteelConnect " + std::to_string(number) + n(main) + n(a) + n(b) + " enter").front();
    checkJoint(d, j);
    // One set of holes in the main web: two rows for the end plates, three fit the clip angles.
    CHECK(entity(d, main).holes.size() == (number == 142 ? 4 : 6));
    d.undo();
  }
}

TEST_CASE("base plate, cap, stiffeners, splices, haunch and gusset") {
  Document d;
  const auto col = run(d, "SteelColumn Profile=ISMB300 Top=4000 Bottom=0 0,0,0 enter").front();
  const auto base = run(d, "SteelDetail 1004" + n(col) + " 0,0,0").front();
  checkJoint(d, base);
  CHECK(entity(d, made(d, base, "anchors")).boltAt.size() == 4);
  CHECK(entity(d, made(d, base, "anchors")).boltLength == doctest::Approx(450));
  const auto cap = run(d, "SteelDetail 1002" + n(col) + " 0,0,4000").front();
  checkJoint(d, cap);
  const auto stiff = run(d, "SteelDetail 1003" + n(col) + " 0,0,2000").front();
  checkJoint(d, stiff);
  CHECK(joint(d, stiff).number == 1003);
  CHECK(made(d, stiff, "0.right") != made(d, stiff, "0.left"));

  const auto a = run(d, "SteelBeam Profile=ISMB300 0,5000,0 3000,5000,0").front();
  const auto b = run(d, "SteelBeam Profile=ISMB300 3000,5000,0 6000,5000,0").front();
  for (int number : {77, 14}) {
    CAPTURE(number);
    const auto j = run(d, "SteelConnect " + std::to_string(number) + n(a) + n(b)).front();
    checkJoint(d, j);
    d.undo();
  }

  const auto c2 = run(d, "SteelColumn Profile=ISMB400 Top=5000 Bottom=0 0,9000,0 enter").front();
  const auto raf = run(d, "SteelBeam Profile=ISMB300 Depth=Behind 0,9000,5000 6000,9000,6000").front();
  const auto haunch = run(d, "SteelConnect 40" + n(c2) + n(raf)).front();
  checkJoint(d, haunch);
  // The column runs up past the rafter's top flange at its face, and the top stiffener is inside it.
  CHECK(boxOf(d, c2).z1 > 5020);
  CHECK(boxOf(d, made(d, haunch, "stiffener.top.right")).z1 < boxOf(d, c2).z1);

  const auto c3 = run(d, "SteelColumn Profile=ISMB300 Top=5000 Bottom=0 0,15000,0 enter").front();
  const auto brace = run(d, "SteelBrace Profile=ISA75X75X8 0,15000,1000 3000,15000,3500").front();
  const auto g = run(d, "SteelConnect 11" + n(c3) + n(brace) + " enter").front();
  checkJoint(d, g);
  CHECK(entity(d, brace).holes.size() >= 2);
}

TEST_CASE("apex: two rafters meeting at an angle get end plates on the halving plane, and haunches") {
  for (int number : {14, 106}) {
    CAPTURE(number);
    Document d;
    const auto a = run(d, "SteelBeam Profile=ISMB300 Depth=Behind 0,0,6000 0,6000,7000").front();
    const auto b = run(d, "SteelBeam Profile=ISMB300 Depth=Behind 0,12000,6000 0,6000,7000").front();
    const auto j = run(d, "SteelConnect " + std::to_string(number) + n(a) + n(b)).front();
    checkJoint(d, j);
    // Both plates stand upright across the frame, back to back at mid span.
    const auto pa = boxOf(d, made(d, j, "plate.a")), pb = boxOf(d, made(d, j, "plate.b"));
    CHECK(pa.y1 == doctest::Approx(6000).epsilon(1e-4));
    CHECK(pb.y0 == doctest::Approx(6000).epsilon(1e-4));
    CHECK(pa.y1 - pa.y0 < 40);
    // Bolt rows sit on whole 5 mm.
    const auto& bolts = entity(d, made(d, j, "bolts.1"));
    REQUIRE(bolts.boltAt.size() == 2);
    if (number == 106) {
      CHECK(boxOf(d, made(d, j, "a.haunch.flange")).z0 < pa.z0 + 100);
      CHECK(made(d, j, "b.haunch.web") != made(d, j, "a.haunch.web"));
      CHECK(pa.z1 - pa.z0 > 600);
    }
  }
}

TEST_CASE("auto connection joins open beam ends once: end plates on columns, shear plates on beams") {
  Document d;
  for (const char* at : {"0,0,0", "6000,0,0", "0,5000,0", "6000,5000,0"})
    run(d, std::string("SteelColumn Profile=ISMB300 Top=4000 Bottom=0 ") + at + " enter");
  run(d, "SteelBeam Profile=ISMB250 Depth=Behind 0,0,4000 6000,0,4000");
  run(d, "SteelBeam Profile=ISMB250 Depth=Behind 0,5000,4000 6000,5000,4000");
  run(d, "SteelBeam Profile=ISMB200 Depth=Behind 3000,0,4000 3000,5000,4000");
  d.clearSelection();  // with beams picked, only theirs are joined
  run(d, "SteelAutoConnect enter");
  std::map<int, int> numbers;
  for (ObjectId id : steel::steelObjects(d))
    if (const auto* j = entity(d, id).as<steel::JointData>()) {
      ++numbers[j->number];
      CHECK(j->state == steel::JointData::Ok);
    }
  CHECK(numbers[144] == 4);
  CHECK(numbers[146] == 2);
  const auto count = d.objectCount();
  d.clearSelection();
  run(d, "SteelAutoConnect enter");
  CHECK(d.objectCount() == count);
}

TEST_CASE("assemblies gather what is welded or bolted in the shop") {
  Frame f;
  const auto j = run(f.doc, "SteelConnect 144" + n(f.left) + n(f.beam)).front();
  const auto all = steel::assemblies(f.doc);
  const auto at = steel::assemblyIndex(all);
  CHECK(all.size() == 3);
  CHECK(at.at(f.beam) == at.at(made(f.doc, j, "plate")));
  CHECK(at.at(f.beam) != at.at(f.left));
  CHECK(all[at.at(f.beam)].main == f.beam);
}
