// Hide, Show, Lock, Unlock, Isolate and their swaps; hidden and locked objects cannot be picked.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <doctest.h>
#include "test_tmp.hpp"

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
int countSel(Document& d, const std::string& line) {
  d.clearSelection();
  run(d, line);
  return int(d.selection().size());
}
}  // namespace

TEST_CASE("Hide, Show, ShowSelected and HideSwap") {
  Document d;
  auto a = run(d, "Box 0,0 10,10 10")[0];
  auto b = run(d, "Sphere 30,0,0 5")[0];
  auto c = run(d, "Line 0,50 10,50")[0];
  run(d, "Hide " + id(a) + " " + id(b) + " enter");
  CHECK(!d.isVisible(*d.get(a)));
  CHECK(d.isVisible(*d.get(c)));
  CHECK(countSel(d, "SelAll") == 1);
  CHECK_THROWS(run(d, "Move " + id(a) + " enter 0,0,0 1,0,0"));  // hidden: cannot be picked
  run(d, "ShowSelected " + id(b) + " enter");
  CHECK(d.isVisible(*d.get(b)));
  CHECK(!d.isVisible(*d.get(a)));
  run(d, "HideSwap");
  CHECK(d.isVisible(*d.get(a)));
  CHECK(!d.isVisible(*d.get(b)));
  CHECK(!d.isVisible(*d.get(c)));
  // Saved and read back, in Akriti's own format and in .3dm.
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(e.get(b)->hidden == 1);
  if (io::has3dmSupport()) {
    std::string p = std::string(AKRITI_TEST_TMP) + "/hidden.3dm";
    io::exportFile(d, p);
    Document f;
    io::importFile(f, p);
    int hidden = 0;
    for (auto i : f.objectIds()) hidden += f.get(i)->hidden ? 1 : 0;
    CHECK(hidden == 2);
  }
  run(d, "Show");
  for (auto i : d.objectIds()) CHECK(d.isVisible(*d.get(i)));
  run(d, "Undo");
  CHECK(!d.isVisible(*d.get(b)));
}

TEST_CASE("Lock, Unlock, UnlockSelected and LockSwap; locked layers too") {
  Document d;
  auto a = run(d, "Box 0,0 10,10 10")[0];
  auto b = run(d, "Sphere 30,0,0 5")[0];
  run(d, "Lock " + id(a) + " enter");
  CHECK(d.isLocked(*d.get(a)));
  CHECK(d.isVisible(*d.get(a)));
  CHECK(countSel(d, "SelAll") == 1);
  CHECK_THROWS(run(d, "Delete " + id(a) + " enter"));
  CHECK(d.get(a));
  run(d, "LockSwap");
  CHECK(!d.isLocked(*d.get(a)));
  CHECK(d.isLocked(*d.get(b)));
  run(d, "UnlockSelected " + id(b) + " enter");
  CHECK(!d.isLocked(*d.get(b)));
  run(d, "Lock all enter");
  run(d, "Unlock");
  CHECK(countSel(d, "SelAll") == 2);
  // A locked layer locks its objects.
  Layer l = *d.layer(d.get(a)->layer);
  l.locked = true;
  d.setLayer(l);
  CHECK(d.isLocked(*d.get(b)));
  CHECK(countSel(d, "SelAll") == 0);
}

TEST_CASE("Isolate and IsolateLock leave the chosen objects, and undo cleanly") {
  Document d;
  auto a = run(d, "Box 0,0 10,10 10")[0];
  auto b = run(d, "Sphere 30,0,0 5")[0];
  auto c = run(d, "Line 0,50 10,50")[0];
  run(d, "Hide " + id(c) + " enter");
  run(d, "Isolate " + id(a) + " enter");
  CHECK(d.isVisible(*d.get(a)));
  CHECK(d.get(b)->hidden == 2);
  CHECK(d.get(c)->hidden == 1);  // was hidden before: stays hidden by Hide
  run(d, "Unisolate");
  CHECK(d.isVisible(*d.get(b)));
  CHECK(!d.isVisible(*d.get(c)));
  run(d, "Show");
  run(d, "IsolateLock " + id(b) + " enter");
  CHECK(d.isLocked(*d.get(a)));
  CHECK(d.isLocked(*d.get(c)));
  CHECK(!d.isLocked(*d.get(b)));
  d.clearSelection();
  run(d, "Move all enter 0,0,0 0,0,5");
  CHECK(geom::boundingBox(d.get(a)->shape).min.z == doctest::Approx(0));
  CHECK(geom::boundingBox(d.get(b)->shape).min.z == doctest::Approx(0));
  run(d, "UnisolateLock");
  for (auto i : d.objectIds()) CHECK(!d.isLocked(*d.get(i)));
}
