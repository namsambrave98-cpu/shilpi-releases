#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/tessellate.hpp>
#include <doctest.h>
#include "temp_file.hpp"

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& line) { return CommandSession::runLine(d, line); }
Document& chair(Document& d) {
  run(d, "Box 0,0 10,10 20");
  run(d, "MeshBox 20,0 30,10 10");
  run(d, "Text 0,-20,0 \"Chair\"");
  run(d, "Block all enter 0,0,0 Chair");
  return d;
}
}  // namespace

TEST_CASE("Blocks: make, insert, move, scale and take apart") {
  Document d;
  chair(d);
  REQUIRE(d.objectCount() == 1);
  REQUIRE(d.state().blocks.size() == 1);
  CHECK(d.state().blocks[0]->objects.size() == 3);
  auto id = d.objectIds()[0];
  CHECK(d.get(id)->kind() == GeomKind::Block);
  auto two = run(d, "Insert Chair Scale=2 Rotation=90 100,0,0");
  REQUIRE(two.size() == 1);
  BBox b = geom::boundingBox(d.get(two[0])->shape);
  CHECK(b.max.z == doctest::Approx(40).epsilon(1e-6));
  CHECK(b.min.x == doctest::Approx(80).epsilon(1e-3));   // turned a quarter, twice the size
  auto m = run(d, "Move #" + std::to_string(two[0]) + " enter 0,0,0 0,0,7");
  CHECK(geom::boundingBox(d.get(two[0])->shape).max.z == doctest::Approx(47).epsilon(1e-6));
  CHECK(d.get(two[0])->block->at[11] == doctest::Approx(7));
  CHECK(tessellate(d.get(id)->shape).triangleCount() == 1212);
  run(d, "Bend #" + std::to_string(id) + " enter 0,0,0 0,0,20 45");   // a block is carried along, not bent
  REQUIRE(d.get(id)->block);
  CHECK(tessellate(d.get(id)->shape).triangleCount() == 1212);
  auto parts = run(d, "Explode #" + std::to_string(two[0]) + " enter");
  CHECK(parts.size() == 3);
  CHECK(blocks::uses(d, d.state().blocks[0]->id).size() == 1);
  double v = 0;
  for (auto p : parts)
    if (d.get(p)->kind() == GeomKind::Solid) v += geom::volume(d.get(p)->shape);
  CHECK(v == doctest::Approx(2000 * 8));
}

TEST_CASE("Blocks: every use follows an edit, and undo takes it back") {
  Document d;
  chair(d);
  run(d, "Insert Chair 100,0,0");
  run(d, "Insert Chair Scale=3 200,0,0");
  auto ids = d.objectIds();
  run(d, "BlockEdit #" + std::to_string(ids[1]));
  CHECK(d.objectCount() == 5);   // two uses and three members
  run(d, "Sphere 105,5,40 5");
  // The document can be saved in the middle of it.
  Document mid;
  io::fromAkrString(mid, io::toAkrString(d));
  REQUIRE(mid.state().blockEdit);
  run(mid, "BlockEditEnd Cancel");
  CHECK(mid.objectCount() == 3);
  run(d, "BlockEditEnd Save");
  CHECK(d.objectCount() == 3);
  CHECK(d.state().blocks[0]->objects.size() == 4);
  CHECK(geom::boundingBox(d.get(ids[0])->shape).max.z == doctest::Approx(45).epsilon(1e-3));
  CHECK(geom::boundingBox(d.get(ids[2])->shape).max.z == doctest::Approx(135).epsilon(1e-3));
  d.undo();
  CHECK(d.state().blockEdit);
  d.undo(), d.undo();
  CHECK(!d.state().blockEdit);
  CHECK(geom::boundingBox(d.get(ids[0])->shape).max.z == doctest::Approx(20).epsilon(1e-3));
}

TEST_CASE("Blocks inside blocks, and what cannot be") {
  Document d;
  chair(d);
  run(d, "Insert Chair 100,0,0");
  run(d, "Block all enter 0,0,0 Room");
  REQUIRE(d.objectCount() == 1);
  auto room = blocks::find(d, "room");
  REQUIRE(room);
  auto id = d.objectIds()[0];
  CHECK(blocks::members(d, *d.get(id), true).size() == 6);
  CHECK(blocks::members(d, *d.get(id), false).size() == 2);
  CHECK_THROWS(run(d, "Block all enter 0,0,0 Redefine=Yes Chair"));  // a chair holding a room of chairs
  run(d, "RenameBlock Chair Stool");
  run(d, "Insert Stool ScaleY=-1 0,300,0");
  run(d, "SelMirroredBlocks");
  CHECK(d.selection().size() == 1);
  run(d, "BlockResetScale selected enter");
  for (auto i : d.objectIds()) CHECK((blocks::mirrored(d.get(i)->block->at) || d.get(i)->block->at[5] == 1));
  run(d, "DeleteBlock Stool");
  CHECK(d.objectCount() == 0);          // the room held nothing else
  CHECK(d.state().blocks.empty());
}

TEST_CASE("Blocks go through .akr and .3dm") {
  Document d;
  chair(d);
  run(d, "Insert Chair Scale=2 Rotation=30 100,0,0");
  run(d, "Block all enter 5,5,0 Room");
  run(d, "Insert Room ScaleX=-1 0,400,0");
  auto check = [&](const Document& e) {
    REQUIRE(e.state().blocks.size() == 2);
    REQUIRE(e.objectCount() == d.objectCount());
    auto a = d.objectIds(), b = e.objectIds();
    for (std::size_t i = 0; i < a.size(); ++i) {
      REQUIRE(e.get(b[i])->block);
      BBox x = geom::boundingBox(d.get(a[i])->shape), y = geom::boundingBox(e.get(b[i])->shape);
      CHECK((x.min - y.min).length() < 1e-2);
      CHECK((x.max - y.max).length() < 1e-2);
    }
    CHECK(blocks::find(e, "Chair")->objects.size() == 3);
  };
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  check(e);
  if (io::has3dmSupport()) {
    Document f;
    io::import3dmBytes(f, io::export3dmBytes(d));
    check(f);
  }
  // Files without blocks get what the blocks show.
  CHECK(io::exportObjects(d, {}).size() == 12);
}

TEST_CASE("A file as a block, and tidying") {
  Document src;
  run(src, "Box 0,0 10,10 10");
  io::exportFile(src, tempFile("akriti_part.akr"));
  Document d;
  run(d, "Insert LinkFile=Yes \"" + tempFile("akriti_part.akr") + "\" 50,0,0");
  REQUIRE(d.state().blocks.size() == 1);
  CHECK(d.state().blocks[0]->name == "akriti_part");
  run(src, "Sphere 0,0,30 5");
  io::exportFile(src, tempFile("akriti_part.akr"));
  run(d, "UpdateLinkedBlocks");
  CHECK(d.state().blocks[0]->objects.size() == 2);
  CHECK(geom::boundingBox(d.get(d.objectIds()[0])->shape).max.z == doctest::Approx(35).epsilon(1e-3));
  run(d, "ExplodeBlock all enter");
  CHECK(d.objectCount() == 2);
  d.addLayer("Empty one");
  run(d, "Purge");
  CHECK(d.state().blocks.empty());
  CHECK(!d.layerByName("Empty one"));
}

TEST_CASE("Block attributes: each use says its own words") {
  Document d;
  run(d, "Box 0,0,0 10,10 20");
  auto t = run(d, "Text 0,-20,0 \"D-01\"");
  REQUIRE(t.size() == 1);
  run(d, "ConvertTextToBlockAttribute #" + std::to_string(t[0]) + " enter Number \"Door number\"");
  auto o = d.get(t[0]);
  CHECK(o->annotation->text == "%<BlockAttributeText(\"Number\",\"Door number\",\"D-01\")>%");
  CHECK(annotation::attributes(o->annotation->text).at(0).prompt == "Door number");
  run(d, "Block all enter 0,0,0 Door");
  auto two = run(d, "Insert Door 100,0,0");
  REQUIRE(two.size() == 1);
  auto words = [&](ObjectId id) {
    for (auto& m : blocks::drawn(d, *d.get(id)))
      if (m->annotation) return m->annotation->text;
    return std::string();
  };
  const ObjectId first = d.objectIds()[0] == two[0] ? d.objectIds()[1] : d.objectIds()[0];
  CHECK(d.get(two[0])->userText.at("Number") == "D-01");
  CHECK(words(two[0]) == "D-01");
  run(d, "SetUserText #" + std::to_string(two[0]) + " enter Number D-02");
  CHECK(words(two[0]) == "D-02");
  CHECK(words(first) == "D-01");

  // Another attribute in the definition: the uses get its key when asked.
  Object more = *d.get(run(d, "Text 0,-40,0 \"%<UserText('block','Fire','Fire rating','30')>%\"").at(0));
  blocks::edit(d, 1, [&](BlockDef& b) { b.objects.push_back(std::make_shared<const Object>(more)); });
  CHECK(d.get(two[0])->userText.count("Fire") == 0);
  d.clearSelection();
  run(d, "AddMissingBlockAttributeKeys");
  CHECK(d.get(two[0])->userText.at("Fire") == "30");
  CHECK(d.get(first)->userText.at("Fire") == "30");
  CHECK(d.get(two[0])->userText.at("Number") == "D-02");

  // Through a file and back, and taken apart into plain text.
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  bool there = false;
  for (auto id : e.objectIds())
    if (e.get(id)->block)
      for (auto& m : blocks::drawn(e, *e.get(id))) there = there || (m->annotation && m->annotation->text == "D-02");
  CHECK(there);
  if (io::has3dmSupport()) {
    Document r;
    io::import3dmBytes(r, io::export3dmBytes(d));
    std::set<std::string> said;
    for (auto id : r.objectIds())
      if (r.get(id)->block)
        for (auto& m : blocks::drawn(r, *r.get(id)))
          if (m->annotation) said.insert(m->annotation->text);
    CHECK(said == std::set<std::string>{"30", "D-01", "D-02"});
  }
  bool plain = false;
  for (auto id : run(d, "ExplodeBlock #" + std::to_string(two[0]))) plain = plain || (d.get(id)->annotation && d.get(id)->annotation->text == "D-02");
  CHECK(plain);
}

TEST_CASE("Insert can take its rotation from a picked point") {
  Document d;
  CommandSession::runLine(d, "Line 0,0 10,0");
  CommandSession::runLine(d, "Block #1 enter 0,0,0 bar");
  CommandSession::runLine(d, "Insert bar PickRotation=Yes 50,0 50,20");
  const auto made = d.objectIds().back();
  const BBox b = geom::boundingBox(d.get(made)->shape, true);
  CHECK(b.max.y == doctest::Approx(10).epsilon(1e-4));
  CHECK(b.size().x < 1e-3);
}

TEST_CASE("Bending commands carry blocks along unbent") {
  Document d;
  CommandSession::runLine(d, "Line 0,0 10,0");
  d.clearSelection();
  CommandSession::runLine(d, "Box 100,0 110,10 10");
  d.clearSelection();
  const ObjectId block = CommandSession::runLine(d, "Block #2 enter 100,0,0 Lump").at(0);
  REQUIRE(d.get(block)->block);
  d.clearSelection();
  CommandSession::runLine(d, "Twist #1 #" + std::to_string(block) + " enter 0,0,0 200,0,0 90");
  bool still = false;
  for (auto id : d.objectIds()) still |= bool(d.get(id)->block);
  CHECK(still);
}

TEST_CASE("BlockBasePoint moves the base point and leaves every use where it is") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  run("Line 0,0 10,0");
  const ObjectId a = run("Block #1 enter 0,0,0 part").at(0);
  const ObjectId b = run("InsertBlock part 100,0").at(0);
  auto low = [&](ObjectId id) { return geom::boundingBox(d.get(id)->shape).min; };
  run("BlockBasePoint #" + std::to_string(a) + " 10,0");
  CHECK(low(a).x == doctest::Approx(0));
  CHECK(low(b).x == doctest::Approx(100));
  CHECK(d.get(a)->block->at[3] == doctest::Approx(10));
  CHECK(d.get(b)->block->at[3] == doctest::Approx(110));
  // A new use is placed by the new base point.
  const ObjectId c = run("InsertBlock part 200,0").at(0);
  CHECK(low(c).x == doctest::Approx(190));
}
