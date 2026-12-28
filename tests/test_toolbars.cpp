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

TEST_CASE("toolbars: the left side shows what makes things for the picked tab") {
  BarLayout l = standardBars(false);
  const auto left = [](const BarLayout& k) { return k.shownIn(k.groups[std::size_t(k.where("Main").first)]); };
  CHECK(left(l) == "Main");                                  // Standard
  for (auto [tab, set] : {std::pair{"Curve Tools", "Make Curves"}, {"Surface Tools", "Make Surfaces"}, {"Solid Tools", "Make Solids"},
                          {"Mesh Tools", "Make Meshes"}, {"SubD Tools", "Make SubD"}, {"Render Tools", "Make Lights"}, {"Drafting", "Make Notes"}, {"Wrap", kWrapSide}}) {
    l.open(tab);
    CHECK(left(l) == set);
    CHECK(l.find(set)->tools.front().left == "Cancel");
    CHECK(!l.shown(set));                                    // not a tab of its own
  }
  l.open("Transform");
  CHECK(left(l) == "Main");
  l.pick(0, l.where("Solid Tools").second);
  CHECK(left(l) == "Make Solids");

  // Kept between runs; turned off, "Main" stays.
  BarLayout r;
  REQUIRE(r.read(l.text(), standardBars(false)));
  CHECK(left(r) == "Make Solids");
  CHECK(!r.shown("Make Solids"));
  r.follow = false;
  BarLayout q;
  REQUIRE(q.read(r.text(), standardBars(false)));
  CHECK(left(q) == "Main");

  // It goes with the left side wherever the user puts that, and a set placed by hand is not doubled.
  l.place({"Main"}, Edge::Float, {20, 30});
  CHECK(left(l) == "Make Solids");
  l.place({"Make Solids"}, Edge::Right);
  CHECK(left(l) == "Main");
  l.hide("Make Solids");
  CHECK(left(l) == "Make Solids");

  // A file from before this: the tab that was open decides, and no set comes up as a tab.
  BarLayout old = standardBars(false);
  old.open("Surface Tools");
  std::string t = old.text();
  for (const char* key : {"\"picked\"", "\"follow\""}) t.replace(t.find(key), 2, "\"x");
  REQUIRE(r.read(t, standardBars(false)));
  CHECK(left(r) == "Make Surfaces");

  BarLayout bim = standardBars(true);
  CHECK(left(bim) == "Make BIM");
}
