#include "../app/src/toolbars.hpp"

#include <doctest.h>

using namespace ak::app;

TEST_CASE("toolbars: move, float, hide and bring back") {
  BarLayout l = standardBars(false);
  const std::size_t n = l.groups[0].bars.size();
  REQUIRE(l.groups.size() == 2);
  CHECK(l.find("curve")->name == "Curve Tools");
  CHECK(l.groups[1].edge == Edge::Left);

  l.place({"Curve Tools"}, Edge::Float, {300, 200});
  REQUIRE(l.groups.size() == 3);
  CHECK(l.groups[0].bars.size() == n - 1);
  CHECK(l.where("Curve Tools") == std::pair{2, 0});
  l.join("Drafting", 2, 0);                                  // as a tab beside it
  CHECK(l.groups[2].bars == std::vector<std::string>{"Drafting", "Curve Tools"});
  CHECK(l.groups[2].current() == "Drafting");
  l.dockGroup(2, Edge::Right);
  CHECK(l.groups[2].edge == Edge::Right);
  l.hide("Drafting"), l.hide("Curve Tools");
  CHECK(l.groups.size() == 2);
  CHECK(!l.shown("Curve Tools"));
  l.open("Curve Tools");
  CHECK(l.groups[0].current() == "Curve Tools");
  // Along the strip: to the front, then two places on.
  l.join("Curve Tools", 0, 0);
  CHECK(l.where("Curve Tools") == std::pair{0, 0});
  l.join("Curve Tools", 0, 2);
  CHECK(l.where("Curve Tools") == std::pair{0, 1});
  l.mergeGroup(1, 0, 0);
  CHECK(l.groups.size() == 1);
  CHECK(l.groups[0].current() == "Main");
}

TEST_CASE("toolbars: what the user made is kept, and later versions add to it") {
  const BarLayout standard = standardBars(false);
  BarLayout l = standard;
  Toolbar& mine = l.add("Racks");
  CHECK(l.add("racks").name == "racks 2");
  l.remove("racks 2");
  (void)mine;
  l.insert("Racks", 0, {"Box", "Pipe", "", "A rack", {{"Move", "", "", "", {}}}});
  l.insert("Racks", 9, {"Zoom Extents", "", "Zoom All", "", {}});
  l.place({"Racks"}, Edge::Float, {40, 50}, {200, 90});
  const Tool moved = l.take("Standard", 0);
  CHECK(moved.left == "New");
  l.insert("Racks", 1, moved);
  l.hide("SubD Tools");
  l.locked = true;
  l.button = 40;

  BarLayout r;
  REQUIRE(r.read(l.text(), standard));
  CHECK(r.find("Racks")->tools == l.find("Racks")->tools);
  CHECK(r.find("Racks")->tools.size() == 3);
  CHECK(r.find("Standard")->tools == l.find("Standard")->tools);
  CHECK(!r.shown("SubD Tools"));
  CHECK(r.shown("Racks"));
  CHECK(r.groups.back().pos == Spot{40, 50});
  CHECK(r.locked);
  CHECK(r.button == 40);
  CHECK(r.text() == l.text());

  // A toolbar that did not exist when the file was written comes into view.
  BarLayout newer = standard;
  newer.bars.push_back({"Brand new", {{"Box", "", "", "", {}}}, false});
  REQUIRE(r.read(l.text(), newer));
  CHECK(r.shown("Brand new"));
  CHECK(!r.shown("SubD Tools"));
  CHECK(r.groups[0].current() == l.groups[0].current());

  r.remove("Standard");                                      // a standard one goes back to how it was
  CHECK(r.find("Standard")->tools == standard.bars[0].tools);
  CHECK(!r.rename("Standard", "Mine"));
  CHECK(r.rename("Racks", "Shelves"));
  CHECK(r.shown("Shelves"));

  const std::string before = r.text();
  for (auto* bad : {"", "{", "[]", "{\"bars\":3}", "{\"bars\":[],\"groups\":[{\"bars\":[4]}],\"known\":[]}"}) CHECK(!r.read(bad, standard));
  CHECK(r.text() == before);
}
