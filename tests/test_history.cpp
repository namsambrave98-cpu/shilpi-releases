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
