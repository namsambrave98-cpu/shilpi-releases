// The handles of direct modification: what moves, what stays and what follows.
#include "steel_helpers.hpp"

#include <akriti/steel/handles.hpp>
#include <akriti/steel/numbering.hpp>

#include <algorithm>

using namespace steeltest;
using steel::Grip;

namespace {
std::string n(ObjectId id) { return " #" + std::to_string(id); }
std::vector<std::string> names(const steel::Entity& e, bool direct = true) {
  std::vector<std::string> out;
  for (const Grip& g : steel::handlesOf(e, direct)) out.push_back(g.name);
  return out;
}
bool near(const Vec3& a, const Vec3& b) { return (a - b).length() < 1e-6; }
}  // namespace

TEST_CASE("each kind of piece has its handles") {
  Frame f;
  using Names = std::vector<std::string>;
  CHECK(names(entity(f.doc, f.beam)) == Names{"start", "end", "middle"});
  CHECK(names(entity(f.doc, f.beam), false) == Names{"start", "end"});
  const auto plate = run(f.doc, "SteelPlate Profile=PL10 0,2000,0 500,2000,0 500,2400,0 0,2400,0 enter").front();
  CHECK(names(entity(f.doc, plate), false) == Names{"p1", "p2", "p3", "p4"});
  CHECK(names(entity(f.doc, plate)).size() == 8);
  const auto poly = run(f.doc, "SteelPolyBeam Profile=ISMB200 0,3000,0 1000,3000,0 2000,3500,0 enter").front();
  CHECK(names(entity(f.doc, poly)) == Names{"p1", "p2", "p3"});
  CHECK(steel::handlesOf(entity(f.doc, poly)).front().kind == Grip::Start);
}

TEST_CASE("an end goes where it is put; offsets and settings stay") {
  Frame f;
  run(f.doc, "SteelModify" + n(f.beam) + " enter startOffset \"15 0 0\"");
  const steel::PartData was = part(f.doc, f.beam);
  run(f.doc, "SteelMoveHandle" + n(f.beam) + " end 6000,0,4000 7500,0,4200");
  const steel::PartData& is = part(f.doc, f.beam);
  CHECK(near(is.points[0], was.points[0]));
  CHECK(near(is.points[1], {7500, 0, 4200}));
  CHECK(near(is.startOffset, was.startOffset));
  CHECK(is.profile == was.profile);
  CHECK(is.position == was.position);
  // The move is by the difference of the two points, so any reference point will do.
  run(f.doc, "SteelMoveHandle" + n(f.beam) + " start 0,0,0 0,0,100");
  CHECK(near(part(f.doc, f.beam).points[0], {0, 0, 4100}));
  run(f.doc, "SteelMoveHandle" + n(f.beam) + " middle 0,0,0 0,1000,0");
  CHECK(near(part(f.doc, f.beam).points[0], {0, 1000, 4100}));
  CHECK(near(part(f.doc, f.beam).points[1], {7500, 1000, 4200}));
}

TEST_CASE("a column's top is a handle too, and a mirrored column keeps its handles in step") {
  Frame f;
  run(f.doc, "SteelMoveHandle" + n(f.left) + " end 0,0,4500 0,0,5000");
  CHECK(near(part(f.doc, f.left).points[1], {0, 0, 5000}));
  f.doc.selectOnly({f.left});
  run(f.doc, "Mirror 3000,0,0 3000,1000,0");
  ObjectId copy = kNoObject;
  for (ObjectId id : steel::partIds(f.doc))
    if (id != f.left && id != f.right && id != f.beam) copy = id;
  REQUIRE(copy != kNoObject);
  CHECK(near(steel::handlesOf(entity(f.doc, copy))[1].at, {6000, 0, 5000}));
  run(f.doc, "SteelMoveHandle" + n(copy) + " end 6000,0,5000 6000,0,5200");
  CHECK(near(part(f.doc, copy).points[1], {6000, 0, 5200}));
  CHECK(near(part(f.doc, f.left).points[1], {0, 0, 5000}));
}

TEST_CASE("a plate's corner stays in its plane, an edge moves square to itself") {
  Document d;
  const auto id = run(d, "SteelPlate Profile=PL10 0,0,0 500,0,0 500,400,0 0,400,0 enter").front();
  run(d, "SteelMoveHandle" + n(id) + " p3 500,400,0 600,450,90");
  CHECK(near(part(d, id).points[2], {600, 450, 0}));
  run(d, "SteelMoveHandle" + n(id) + " edge1 0,0,0 70,-100,0");
  CHECK(near(part(d, id).points[0], {0, -100, 0}));
  CHECK(near(part(d, id).points[1], {500, -100, 0}));
}

TEST_CASE("what would be nonsense is refused and nothing changes") {
  Frame f;
  const auto plate = run(f.doc, "SteelPlate Profile=PL10 0,2000,0 500,2000,0 500,2400,0 0,2400,0 enter").front();
  const steel::Entity member = entity(f.doc, f.beam), flat = entity(f.doc, plate);
  CHECK_THROWS(steel::moveHandle(member, "end", {0.5, 0, 4000}));       // shorter than 1 mm
  CHECK_THROWS(steel::moveHandle(flat, "p3", {-500, 2100, 0}));         // across itself
  CHECK_THROWS(steel::moveHandle(flat, "p3", {500, 2000, 0}));          // two corners on each other
  CHECK_THROWS(steel::moveHandle(member, "p9", {0, 0, 0}));
  CHECK(entity(f.doc, f.beam) == member);
}

TEST_CASE("lengthening a connected beam keeps what there was and the component follows, in one step") {
  Frame f;
  run(f.doc, "SteelConnect 144" + n(f.right) + n(f.beam));
  run(f.doc, "NumberModified");
  ObjectId joint = kNoObject, plate = kNoObject;
  for (ObjectId id : steel::steelObjects(f.doc)) {
    if (entity(f.doc, id).as<steel::JointData>()) joint = id;
  }
  for (ObjectId id : steel::steelObjects(f.doc))
    if (entity(f.doc, id).owner == joint && entity(f.doc, id).as<steel::PartData>()) plate = id;
  REQUIRE(plate != kNoObject);
  const auto before = steel::steelObjects(f.doc);
  const steel::Mark mark = part(f.doc, f.beam).partMark;
  const Vec3 plateWas = part(f.doc, plate).points.front();
  // The column goes 500 further out, then the beam's end after it.
  run(f.doc, "SteelMoveHandle" + n(f.right) + " middle 0,0,0 500,0,0");
  run(f.doc, "SteelMoveHandle" + n(f.beam) + " end 6000,0,4000 6500,0,4000");
  CHECK(steel::steelObjects(f.doc) == before);
  CHECK(part(f.doc, f.beam).partMark.number == mark.number);
  CHECK(steeltest::joint(f.doc, joint).state == steel::JointData::Ok);
  CHECK(part(f.doc, plate).points.front().x == doctest::Approx(plateWas.x + 500));
  // A component's own plate has no handles.
  CHECK(steel::handlesOf(entity(f.doc, plate)).empty());
  CHECK_THROWS(run(f.doc, "SteelMoveHandle" + n(plate) + " p1 0,0,0 10,0,0"));
  f.doc.undo();
  CHECK(part(f.doc, f.beam).points[1].x == doctest::Approx(6000));
  CHECK(part(f.doc, plate).points.front().x == doctest::Approx(plateWas.x + 500));
}

TEST_CASE("several handles move together, on one piece or more") {
  Frame f;
  run(f.doc, "SteelMoveHandle" + n(f.left) + " end," + std::to_string(f.right) + ":end 0,0,4500 0,0,5000");
  CHECK(near(part(f.doc, f.left).points[1], {0, 0, 5000}));
  CHECK(near(part(f.doc, f.right).points[1], {6000, 0, 5000}));
  run(f.doc, "SteelMoveHandle" + n(f.beam) + " start,end 0,0,0 0,0,300");
  CHECK(near(part(f.doc, f.beam).points[0], {0, 0, 4300}));
  CHECK(near(part(f.doc, f.beam).points[1], {6000, 0, 4300}));
  f.doc.undo();
  CHECK(near(part(f.doc, f.beam).points[0], {0, 0, 4000}));
}

TEST_CASE("two plate corners moved together keep the plate flat and whole") {
  ak::Document d;
  const auto id = run(d, "SteelPlate Profile=PL10 0,0,0 500,0,0 500,400,0 0,400,0 enter").front();
  const std::string n = " #" + std::to_string(id);
  run(d, "SteelMoveHandle" + n + " p1,p3 0,0,0 0,0,300");
  for (const auto& p : entity(d, id).as<steel::PartData>()->points) CHECK(p.z == doctest::Approx(0));
  CHECK_THROWS(run(d, "SteelMoveHandle" + n + " p1,p2 0,0,0 0,400,0"));
  CHECK_FALSE(d.get(id)->shape.IsNull());
  CHECK(entity(d, id).as<steel::PartData>()->points.front().y == doctest::Approx(0));
}
