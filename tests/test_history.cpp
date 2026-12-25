// History: outputs follow their inputs; edited outputs and deleted inputs break it.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/io.hpp>

#include <doctest.h>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
BBox box(Document& d, ObjectId i) { return geom::boundingBox(d.get(i)->shape); }
struct Recording {
  Recording() { history::setRecording(true), history::setUpdating(true); }
  ~Recording() { history::setRecording(false); }
};
}  // namespace

TEST_CASE("History: a loft follows its curves, and a chain follows along") {
  Recording on;
  Document d;
  auto a = run(d, "Line 0,0,0 100,0,0")[0];
  auto b = run(d, "Line 0,50,0 100,50,0")[0];
  auto loft = run(d, "Loft " + id(a) + " " + id(b) + " enter No Smooth")[0];
  REQUIRE(d.get(loft)->history);
  CHECK(box(d, loft).max.z == doctest::Approx(0).epsilon(1e-6));
  // Lifting one curve lifts that side of the loft.
  run(d, "Move " + id(b) + " enter 0,0,0 0,0,30");
  CHECK(box(d, loft).max.z == doctest::Approx(30).epsilon(1e-6));
  CHECK(d.get(loft)->history);
  // A thickening of the loft, recorded too, follows the loft when the curve moves again.
  auto ext = run(d, "ExtrudeCrv " + id(loft) + " enter 5 No")[0];
  REQUIRE(d.get(ext)->history);
  double before = box(d, ext).max.z;
  run(d, "Move " + id(b) + " enter 0,0,0 0,0,20");
  CHECK(box(d, loft).max.z == doctest::Approx(50).epsilon(1e-6));
  CHECK(box(d, ext).max.z > before + 10);
  // Undo puts both back together.
  run(d, "Undo");
  CHECK(box(d, loft).max.z == doctest::Approx(30).epsilon(1e-6));
  CHECK(box(d, ext).max.z == doctest::Approx(before));
  // Saved and read back, the history still works.
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  REQUIRE(e.get(loft)->history);
  run(e, "Move " + id(a) + " enter 0,0,0 0,0,-10");
  CHECK(geom::boundingBox(e.get(loft)->shape).min.z == doctest::Approx(-10).epsilon(1e-6));
  // Moving the loft itself breaks its history; it no longer follows.
  run(d, "Move " + id(loft) + " enter 0,0,0 0,0,100");
  CHECK(!d.get(loft)->history);
  double z = box(d, loft).max.z;
  run(d, "Move " + id(a) + " enter 0,0,0 0,0,1");
  CHECK(box(d, loft).max.z == doctest::Approx(z));
}

TEST_CASE("History: deleting an input breaks it; Purge, SelChildren and SelParents") {
  Recording on;
  Document d;
  auto a = run(d, "Line 0,0,0 100,0,0")[0];
  auto b = run(d, "Line 0,50,0 100,50,0")[0];
  auto loft = run(d, "Loft " + id(a) + " " + id(b) + " enter")[0];
  d.clearSelection();
  d.select(a);
  run(d, "SelChildren");
  CHECK(d.selection().count(loft));
  d.clearSelection();
  d.select(loft);
  run(d, "SelParents");
  CHECK(d.selection().count(a));
  CHECK(d.selection().count(b));
  run(d, "Delete " + id(b) + " enter");
  CHECK(d.get(loft));
  CHECK(!d.get(loft)->history);
  auto c = run(d, "Line 0,80,0 100,80,0")[0];
  auto l2 = run(d, "Loft " + id(a) + " " + id(c) + " enter")[0];
  run(d, "HistoryPurge " + id(l2) + " enter");
  CHECK(!d.get(l2)->history);
  history::setRecording(false);
  auto l3 = run(d, "Loft " + id(a) + " " + id(c) + " enter")[0];
  CHECK(!d.get(l3)->history);
}

TEST_CASE("History: layer and name leave the link; moving everything together keeps it") {
  Recording on;
  Document d;
  auto a = run(d, "Line 0,0,0 100,0,0")[0];
  auto b = run(d, "Line 0,50,0 100,50,0")[0];
  auto loft = run(d, "Loft " + id(a) + " " + id(b) + " enter")[0];
  REQUIRE(d.get(loft)->history);
  d.begin("Layer");
  Object o = *d.get(loft);
  o.layer = d.addLayer("Skins", {});
  o.name = "hull";
  d.replace(loft, o);
  d.commit();
  run(d, "SetObjectName " + id(loft) + " enter keel");
  CHECK(d.get(loft)->history);
  run(d, "Move " + id(a) + " " + id(b) + " " + id(loft) + " enter 0,0,0 0,0,40");
  REQUIRE(d.get(loft)->history);
  CHECK(box(d, loft).min.z == doctest::Approx(40).epsilon(1e-6));
  run(d, "Move " + id(a) + " enter 0,0,0 0,0,10");
  CHECK(box(d, loft).max.z == doctest::Approx(50).epsilon(1e-6));
  CHECK(d.get(loft)->name == "keel");
  CHECK(d.objectIds().size() == 3);
  // Moved with only one of its parents, it is on its own.
  run(d, "Move " + id(a) + " " + id(loft) + " enter 0,0,0 0,0,10");
  CHECK(!d.get(loft)->history);
}

TEST_CASE("History: a result that cannot be made again for a while keeps its link; more results join") {
  Recording on;
  Document d;
  auto box1 = run(d, "Box 0,0,0 10,10,0 10")[0];
  auto cut = run(d, "Line 30,-5,0 30,15,0")[0];
  auto edges = run(d, "Section " + id(box1) + " enter -5,5,5 25,5,5 enter");
  (void)cut;
  REQUIRE(!edges.empty());
  REQUIRE(d.get(edges[0])->history);
  const std::size_t before = d.objectIds().size();
  // Slid out of the section's way, there is nothing to cut: the link stays.
  run(d, "Move " + id(box1) + " enter 0,0,0 0,200,0");
  CHECK(d.get(edges[0])->history);
  run(d, "Move " + id(box1) + " enter 0,0,0 0,-200,0");
  CHECK(d.get(edges[0])->history);
  CHECK(box(d, edges[0]).max.x == doctest::Approx(10));
  CHECK(d.objectIds().size() == before);
}

TEST_CASE("Taking back inside a command does not write words into a text prompt") {
  Document d;
  CommandSession s(d, [](const std::string&) {});
  s.start("Text");
  int guard = 0;
  while (s.status() == CommandSession::Status::Collecting && s.currentInput()->kind != InputKind::Text && guard++ < 5) s.feedText("0,0,0");
  REQUIRE(s.currentInput());
  REQUIRE(s.currentInput()->kind == InputKind::Text);
  CHECK(!s.takeBack());
  CHECK(s.currentInput()->kind == InputKind::Text);
  CHECK(d.objectIds().empty());
  CommandSession l(d, [](const std::string&) {});
  l.start("Polyline");
  l.feedText("0,0,0");
  l.feedText("10,0,0");
  CHECK(l.takeBack());
  l.feedText("0,10,0");
  l.enter();
  l.finishWithDefaults();
  REQUIRE(d.objectIds().size() == 1);
  CHECK(box(d, d.objectIds()[0]).max.x == doctest::Approx(0));
}

TEST_CASE("History: when an update gives more results, the new ones are kept and follow too") {
  Recording on;
  Document d;
  auto circle = run(d, "Circle 0,0,0 5")[0];
  auto line = run(d, "Line 0,0,0 20,0,0")[0];
  auto hits = run(d, "Intersect " + id(circle) + " " + id(line) + " enter");
  REQUIRE(hits.size() == 1);
  REQUIRE(d.get(hits[0])->history);
  run(d, "Move " + id(line) + " enter 0,0,0 -10,0,0");
  CHECK(d.objectIds().size() == 4);
  run(d, "Move " + id(line) + " enter 0,0,0 0,3,0");
  CHECK(d.objectIds().size() == 4);
  int followed = 0;
  for (auto i : d.objectIds())
    if (auto o = d.get(i); o->history) {
      ++followed;
      CHECK(box(d, i).min.y == doctest::Approx(3));
    }
  CHECK(followed == 2);
}

TEST_CASE("History: moved together but not the same if made again, the result stands alone") {
  Recording on;
  Document d;
  auto crv = run(d, "Line 10,0,0 10,0,10")[0];
  auto rev = run(d, "Revolve " + id(crv) + " enter 0,0,0 0,0,10 360")[0];
  REQUIRE(d.get(rev)->history);
  run(d, "Move " + id(crv) + " " + id(rev) + " enter 0,0,0 100,0,0");
  CHECK(!d.get(rev)->history);
  CHECK((box(d, rev).min.x + box(d, rev).max.x) / 2 == doctest::Approx(100));
}

TEST_CASE("Selection commands used inside a command join its picks and do not end it") {
  Document d;
  auto a = run(d, "Line 0,0,0 10,0,0")[0];
  auto b = run(d, "Line 0,5,0 10,5,0")[0];
  run(d, "Point 3,3,0");
  d.clearSelection();
  CommandSession s(d, [](const std::string&) {});
  s.start("Move");
  REQUIRE(s.currentInput()->kind == InputKind::Objects);
  CHECK(s.selectInside("SelCrv"));
  CHECK(s.status() == CommandSession::Status::Collecting);
  CHECK(s.pendingObjects().size() == 2);
  CHECK(s.selectInside("SelNone"));
  CHECK(s.pendingObjects().empty());
  CHECK(s.selectInside("SelAll"));
  CHECK(s.pendingObjects().size() == 3);
  CHECK(!s.selectInside("Line"));
  s.enter();
  s.feedText("0,0,0");
  s.feedText("0,0,5");
  CHECK(box(d, a).min.z == doctest::Approx(5));
  CHECK(box(d, b).min.z == doctest::Approx(5));
}
