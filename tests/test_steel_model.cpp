// Structural mode: members and plates from their numbers, moving them, saving and undo.
#include "steel_helpers.hpp"

#include <akriti/io.hpp>
#include <akriti/parts/section.hpp>

#include <cmath>

using namespace steeltest;

namespace {
BBox boxOf(const Document& d, ObjectId id) {
  BBox b;
  const auto ps = steel::placedParts(entity(d, id));
  const BBox l = steel::localBox(entity(d, id));
  const auto& f = ps.front().frame;
  for (int i = 0; i < 8; ++i) b.add(f.point({i & 1 ? l.max.x : l.min.x, i & 2 ? l.max.y : l.min.y, i & 4 ? l.max.z : l.min.z}));
  return b;
}
void checkBox(const BBox& b, const Vec3& lo, const Vec3& hi) {
  CHECK(b.min.x == doctest::Approx(lo.x));
  CHECK(b.min.y == doctest::Approx(lo.y));
  CHECK(b.min.z == doctest::Approx(lo.z));
  CHECK(b.max.x == doctest::Approx(hi.x));
  CHECK(b.max.y == doctest::Approx(hi.y));
  CHECK(b.max.z == doctest::Approx(hi.z));
}
}  // namespace

TEST_CASE("a beam sits where its position says: on plane, depth and rotation") {
  // ISMB300 (300 x 140) drawn left to right along x at z = 0, work plane XY.
  struct Row {
    const char* options;
    double y0, y1, z0, z1;
  };
  for (const Row r : {Row{"Rotation=Top OnPlane=Middle Depth=Middle", -70, 70, -150, 150},
                      {"Rotation=Top OnPlane=Left Depth=Middle", 0, 140, -150, 150},
                      {"Rotation=Top OnPlane=Right Depth=Middle", -140, 0, -150, 150},
                      {"Rotation=Top OnPlane=Middle Depth=Behind", -70, 70, -300, 0},
                      {"Rotation=Top OnPlane=Middle Depth=Front", -70, 70, 0, 300},
                      {"Rotation=Front OnPlane=Middle Depth=Middle", -150, 150, -70, 70},
                      {"Rotation=Front OnPlane=Left Depth=Behind", 0, 300, -140, 0},
                      {"Rotation=Below OnPlane=Right Depth=Front", -140, 0, 0, 300},
                      {"Rotation=Back OnPlane=Middle Depth=Middle", -150, 150, -70, 70},
                      {"Rotation=Top OnPlane=Left OnPlaneOffset=10 Depth=Behind DepthOffset=20", 10, 150, -320, -20}}) {
    CAPTURE(r.options);
    Document d;
    const auto id = run(d, std::string("SteelBeam Profile=ISMB300 ") + r.options + " 0,0,0 1000,0,0").front();
    checkBox(boxOf(d, id), {0, r.y0, r.z0}, {1000, r.y1, r.z1});
  }
}

TEST_CASE("a column's web follows its rotation") {
  Document d;
  const auto front = run(d, "SteelColumn Profile=ISMB300 Rotation=Front Top=3000 Bottom=0 0,0,0 enter").front();
  checkBox(boxOf(d, front), {-150, -70, 0}, {150, 70, 3000});
  const auto top = run(d, "SteelColumn Profile=ISMB300 Rotation=Top Top=3000 Bottom=0 2000,0,0 enter").front();
  checkBox(boxOf(d, top), {1930, -150, 0}, {2070, 150, 3000});
}

TEST_CASE("shapes hold the right volume and follow edits, and marks of the type") {
  Document d;
  const auto id = run(d, "SteelBeam Profile=ISMB300 0,0,0 6000,0,0").front();
  const auto s = parts::Catalogue::instance().find("ISMB300");
  // Exact solid against the section's catalogue area (the fillets and slopes make up the difference).
  CHECK(volume(steel::exactShape(entity(d, id))) == doctest::Approx(s->area * 6000).epsilon(0.02));
  CHECK(steel::weightOf(entity(d, id)) == doctest::Approx(46.02 * 6));
  CHECK(part(d, id).type == "Beam");
  run(d, "SteelModify #" + std::to_string(id) + " profile ISMB200");
  CHECK(part(d, id).profile == "ISMB200");
  CHECK(boxOf(d, id).size().z == doctest::Approx(200));
  CHECK_THROWS(run(d, "SteelModify #" + std::to_string(id) + " profile ISMB123"));
  CHECK_THROWS(run(d, "SteelModify #" + std::to_string(id) + " nothing 1"));
  CHECK_THROWS(run(d, "SteelBeam Profile=XYZ 0,0,0 1000,0,0"));
}

TEST_CASE("plates: thickness, chamfers and weight") {
  Document d;
  const auto id = run(d, "SteelPlate Profile=PL12 0,0,0 300,0,0 300,200,0 0,200,0 enter").front();
  CHECK(volume(steel::exactShape(entity(d, id))) == doctest::Approx(300 * 200 * 12));
  CHECK(steel::weightOf(entity(d, id)) == doctest::Approx(300 * 200 * 12 * 7850e-9));
  run(d, "SteelChamfer #" + std::to_string(id) + " 300,200,0 40");
  CHECK(volume(steel::exactShape(entity(d, id))) == doctest::Approx((300 * 200 - 800) * 12));
  CHECK(volume(d.get(id)->shape) == doctest::Approx((300 * 200 - 800) * 12));
}

TEST_CASE("cuts and fittings change the length and the volume") {
  Document d;
  const auto id = run(d, "SteelBeam Profile=PL10*100 0,0,0 1000,0,0").front();
  run(d, "SteelFit #" + std::to_string(id) + " 800,-100,0 800,100,0");
  CHECK(steel::cutLength(entity(d, id)) == doctest::Approx(800));
  run(d, "SteelFit #" + std::to_string(id) + " 1200,-100,0 1200,100,0");
  CHECK(steel::cutLength(entity(d, id)) == doctest::Approx(1200));
  run(d, "SteelLineCut #" + std::to_string(id) + " 100,-100,0 100,100,0 0,0,0");
  CHECK(steel::cutLength(entity(d, id)) == doctest::Approx(1100));
  run(d, "SteelRemoveCuts #" + std::to_string(id));
  CHECK(steel::cutLength(entity(d, id)) == doctest::Approx(1000));
}

TEST_CASE("steel moves, copies, turns and mirrors as numbers") {
  Document d;
  const auto id = run(d, "SteelBeam Profile=ISMC200 OnPlane=Left 0,0,0 1000,0,0").front();
  const Vec3 before = boxOf(d, id).center();
  run(d, "Move #" + std::to_string(id) + " enter 0,0,0 0,500,100");
  CHECK(part(d, id).points[0] == Vec3{0, 500, 100});
  CHECK(boxOf(d, id).center().y == doctest::Approx(before.y + 500));
  const auto copy = run(d, "Copy #" + std::to_string(id) + " enter 0,0,0 0,0,1000 enter").front();
  CHECK(part(d, copy).points[0].z == doctest::Approx(1100));
  CHECK(entity(d, copy).guid != entity(d, id).guid);
  const auto col = run(d, "SteelColumn Profile=ISMB300 Top=3000 Bottom=0 2000,0,0 enter").front();
  run(d, "Rotate #" + std::to_string(col) + " enter 2000,0,0 90");
  checkBox(boxOf(d, col), {1930, -150, 0}, {2070, 150, 3000});
  const BBox was = boxOf(d, id);
  run(d, "Mirror #" + std::to_string(id) + " enter Copy=No 0,0,0 1,0,0");
  const BBox now = boxOf(d, id);
  CHECK(now.min.y == doctest::Approx(-was.max.y));
  CHECK(now.max.y == doctest::Approx(-was.min.y));
  CHECK_THROWS(run(d, "Scale1D #" + std::to_string(id) + " enter 0,0,0 100,0,0 200,0,0"));
}

TEST_CASE("steel saves as numbers and opens the same, and undo puts it back") {
  Frame f;
  run(f.doc, "SteelConnect 144 #" + std::to_string(f.left) + " #" + std::to_string(f.beam));
  const std::string saved = io::toAkrString(f.doc);
  CHECK(saved.find("\"brep\"") == std::string::npos);  // no shapes written
  Document d;
  io::fromAkrString(d, saved);
  CHECK(d.objectCount() == f.doc.objectCount());
  CHECK(io::toAkrString(d) == saved);
  for (auto id : steel::steelObjects(d)) {
    CAPTURE(id);
    CHECK_FALSE(d.get(id)->shape.IsNull());
  }
  // Undo takes back the joint and everything it made, and its cuts.
  f.doc.undo();
  CHECK(f.doc.objectCount() == 3);
  CHECK(part(f.doc, f.beam).cuts.empty());
  f.doc.redo();
  CHECK(io::toAkrString(f.doc) == saved);
}
