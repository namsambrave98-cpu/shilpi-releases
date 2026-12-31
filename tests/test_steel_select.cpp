// The selection switches: what a click or a window takes at each level.
#include "steel_helpers.hpp"

#include <akriti/steel/component.hpp>
#include <akriti/steel/select.hpp>

#include <algorithm>
#include <set>

using namespace steeltest;
using steel::Switches;
using Level = steel::Switches::Level;

namespace {
// A frame with an end plate at each end of the beam, a loose beam, and an ordinary box.
struct Scene : Frame {
  ObjectId joint, plate, bolts, weld, loose, box;
  Scene() {
    run(doc, "SteelConnect 144 #" + std::to_string(left) + " #" + std::to_string(beam));
    for (ObjectId id : steel::steelObjects(doc))
      if (entity(doc, id).as<steel::JointData>()) joint = id;
    plate = bolts = weld = kNoObject;
    for (ObjectId id : steel::steelObjects(doc)) {
      const auto& e = entity(doc, id);
      if (e.owner != joint) continue;
      if (e.as<steel::PartData>()) plate = id;
      if (e.as<steel::BoltData>()) bolts = id;
      if (e.as<steel::WeldData>()) weld = id;
    }
    loose = run(doc, "SteelBeam Profile=ISMB250 0,3000,0 2000,3000,0").front();
    box = run(doc, "Box 0,6000,0 1000,7000,0 500").front();
  }
  std::set<ObjectId> owned() const {
    std::set<ObjectId> out{joint};
    for (ObjectId id : steel::steelObjects(doc))
      if (entity(doc, id).owner == joint) out.insert(id);
    return out;
  }
};
std::set<ObjectId> picked(const Document& d, ObjectId hit, Level level, bool alt = false) {
  Switches s;
  s.level = level;
  const auto v = steel::picked(d, hit, s, alt);
  return {v.begin(), v.end()};
}
}  // namespace

TEST_CASE("four levels: components, objects in them, assemblies, objects in those") {
  Scene s;
  REQUIRE(s.plate != kNoObject);
  REQUIRE(s.bolts != kNoObject);
  REQUIRE(s.weld != kNoObject);
  using Set = std::set<ObjectId>;
  for (ObjectId hit : {s.loose, s.box})
    for (Level l : {Level::Components, Level::ComponentObjects, Level::AssemblyObjects}) CHECK(picked(s.doc, hit, l) == Set{hit});
  for (ObjectId hit : {s.plate, s.bolts, s.weld, s.joint}) {
    CAPTURE(hit);
    CHECK(picked(s.doc, hit, Level::Components) == s.owned());
    CHECK(picked(s.doc, hit, Level::ComponentObjects) == Set{hit});
    CHECK(picked(s.doc, hit, Level::AssemblyObjects) == Set{hit});
  }
  // The end plate is welded to the beam in the shop: one assembly. The column is another.
  const Set assembly = picked(s.doc, s.beam, Level::Assemblies);
  CHECK(assembly.count(s.beam));
  CHECK(assembly.count(s.plate));
  CHECK(assembly.count(s.weld));
  CHECK_FALSE(assembly.count(s.left));
  CHECK(picked(s.doc, s.plate, Level::Assemblies) == assembly);
  CHECK(picked(s.doc, s.plate, Level::ComponentObjects, true) == assembly);  // Alt
  CHECK(picked(s.doc, s.loose, Level::Assemblies) == Set{s.loose});
  CHECK(picked(s.doc, s.box, Level::Assemblies) == Set{s.box});
  CHECK(picked(s.doc, s.joint, Level::Assemblies) == Set{s.joint});  // a cone is in no assembly
}

TEST_CASE("a kind that is switched off is not hit at all") {
  Scene s;
  struct Row {
    bool Switches::*off;
    ObjectId hit;
  };
  for (const Row r : {Row{&Switches::parts, s.beam}, Row{&Switches::joints, s.joint}, Row{&Switches::bolts, s.bolts},
                      Row{&Switches::welds, s.weld}, Row{&Switches::parts, s.plate}, Row{&Switches::other, s.box}}) {
    CAPTURE(r.hit);
    Switches sw;
    sw.*(r.off) = false;
    CHECK(steel::picked(s.doc, r.hit, sw).empty());
    CHECK_FALSE(steel::allowed(s.doc, r.hit, sw));
  }
}

TEST_CASE("a window takes what its level says, once each") {
  Scene s;
  Switches sw;
  const auto v = steel::pickedInWindow(s.doc, {s.plate, s.bolts, s.beam}, sw);
  std::set<ObjectId> want = s.owned();
  want.insert(s.beam);
  CHECK(std::set<ObjectId>(v.begin(), v.end()) == want);
  CHECK(v.size() == want.size());
  sw.level = Level::ComponentObjects;
  CHECK(steel::pickedInWindow(s.doc, {s.plate, s.bolts, s.beam}, sw).size() == 3);
}

TEST_CASE("deleting a picked component takes what it made; deleting one of those keeps it away") {
  Scene s;
  SUBCASE("the component") {
    const auto all = picked(s.doc, s.plate, Level::Components);
    s.doc.selectOnly({all.begin(), all.end()});
    run(s.doc, "Delete");
    for (ObjectId id : all) CHECK_FALSE(s.doc.get(id));
    CHECK(s.doc.get(s.beam));
    CHECK(s.doc.get(s.left));
    CHECK(part(s.doc, s.beam).cuts.empty());
    CHECK(entity(s.doc, s.left).holes.empty());
  }
  SUBCASE("one object of it") {
    s.doc.selectOnly({s.weld});
    run(s.doc, "Delete");
    CHECK_FALSE(s.doc.get(s.weld));
    REQUIRE(s.doc.get(s.joint));
    // Solved again by a change to a member: the weld stays away.
    run(s.doc, "SteelModify #" + std::to_string(s.beam) + " profile ISMB300");
    int welds = 0, all = 0;
    for (ObjectId id : steel::steelObjects(s.doc))
      if (entity(s.doc, id).owner == s.joint) ++all, welds += entity(s.doc, id).as<steel::WeldData>() != nullptr;
    CHECK(all > 0);
    CHECK(welds < 2);
  }
}

TEST_CASE("copying members with their component copies the component") {
  Scene s;
  std::set<ObjectId> all = s.owned();
  all.insert(s.left), all.insert(s.beam);
  s.doc.selectOnly({all.begin(), all.end()});
  const auto before = steel::steelObjects(s.doc).size();
  run(s.doc, "Copy 0,0,0 0,9000,0 enter");
  std::size_t joints = 0;
  for (ObjectId id : steel::steelObjects(s.doc))
    if (const auto* j = entity(s.doc, id).as<steel::JointData>(); j && id != s.joint) {
      ++joints;
      for (ObjectId in : j->inputs) {
        CHECK(in != s.left);
        CHECK(in != s.beam);
        CHECK(s.doc.get(in));
      }
    }
  CHECK(joints == 1);
  CHECK(steel::steelObjects(s.doc).size() == before + all.size());
}

TEST_CASE("a member copied on its own leaves the component and its cuts behind") {
  Scene s;
  REQUIRE_FALSE(part(s.doc, s.beam).cuts.empty());
  s.doc.selectOnly({s.beam, s.joint});
  run(s.doc, "Copy 0,0,0 0,9000,0 enter");
  ObjectId copy = kNoObject;
  std::size_t joints = 0;
  for (ObjectId id : steel::steelObjects(s.doc)) {
    if (entity(s.doc, id).as<steel::JointData>()) ++joints;
    else if (const auto* p = entity(s.doc, id).as<steel::PartData>(); p && entity(s.doc, id).owner == kNoObject && id != s.beam &&
                                                              p->points.front().y > 8000 && p->profile == "ISMB250")
      copy = id;
  }
  CHECK(joints == 1);
  REQUIRE(copy != kNoObject);
  CHECK(part(s.doc, copy).cuts.empty());
  CHECK(entity(s.doc, copy).guid != entity(s.doc, s.beam).guid);
}

TEST_CASE("taking a component away gives its members back uncut") {
  Scene s;
  REQUIRE_FALSE(part(s.doc, s.beam).cuts.empty());
  s.doc.selectOnly({s.joint});
  run(s.doc, "Delete");
  CHECK(part(s.doc, s.beam).cuts.empty());
  CHECK(entity(s.doc, s.left).holes.empty());
  CHECK_FALSE(s.doc.get(s.plate));
  s.doc.undo();
  CHECK_FALSE(part(s.doc, s.beam).cuts.empty());
}

TEST_CASE("moving a picked component alone leaves it where its members are") {
  Scene s;
  const auto was = entity(s.doc, s.plate).as<steel::PartData>()->points;
  const auto all = picked(s.doc, s.plate, Level::Components);
  s.doc.selectOnly({all.begin(), all.end()});
  run(s.doc, "Move 0,0,0 0,500,0");
  ObjectId plate = kNoObject;
  for (ObjectId id : steel::steelObjects(s.doc))
    if (entity(s.doc, id).owner == s.joint && entity(s.doc, id).as<steel::PartData>()) plate = id;
  REQUIRE(plate != kNoObject);
  CHECK(entity(s.doc, plate).as<steel::PartData>()->points == was);
}

TEST_CASE("a component copied without its members leaves nothing behind on the originals") {
  Scene s;
  const auto before = steel::steelObjects(s.doc).size();
  const auto holes = entity(s.doc, s.left).holes.size();
  const auto all = picked(s.doc, s.plate, Level::Components);
  s.doc.selectOnly({all.begin(), all.end()});
  run(s.doc, "Copy 0,0,0 0,0,-1500 enter");
  CHECK(steel::steelObjects(s.doc).size() == before);
  CHECK(entity(s.doc, s.left).holes.size() == holes);
}

TEST_CASE("an assembly or component pick passes over hidden pieces") {
  Scene s;
  auto o = *s.doc.get(s.plate);
  {
    ak::Transaction tx(s.doc, "Hide");
    o.hidden = 1;
    s.doc.replace(s.plate, o);
  }
  for (Level level : {Level::Assemblies, Level::Components}) {
    const auto got = picked(s.doc, level == Level::Assemblies ? s.beam : s.bolts, level);
    CHECK(std::find(got.begin(), got.end(), s.plate) == got.end());
  }
}
