// Faults in selecting, measuring and organising that gave wrong output or lost data.
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/layouts.hpp>

#include <doctest.h>

#include <string>
#include <vector>

using namespace ak;

namespace {
struct Run {
  Document doc;
  std::vector<std::string> log;
  void operator()(const std::string& line) {
    CommandSession::runLine(doc, line, Plane::worldXY(), [this](const std::string& s) { log.push_back(s); });
  }
  bool said(const std::string& part) const {
    for (auto& l : log)
      if (l.find(part) != std::string::npos) return true;
    return false;
  }
};
}  // namespace

TEST_CASE("a sublayer does not stand in the way of a top-level layer of the same name") {
  Document d;
  const LayerId walls = d.addLayer("A::Walls");
  const LayerId top = d.addLayer("Walls");
  CHECK(top != walls);
  CHECK(d.layerPath(top) == "Walls");
  CHECK(d.addLayer("Walls") == top);
  CHECK(d.addLayer("A::Walls") == walls);
}

TEST_CASE("a pasted layer comes back under its own parent with its looks") {
  Document from;
  const LayerId walls = from.addLayer("Site::Walls", Color{10, 20, 30});
  Layer l = *from.layer(walls);
  l.printWidth = 0.7;
  l.linetype = "Dashed";
  from.setLayer(l);
  Document to;
  const LayerId other = to.addLayer("Other::Walls");
  const LayerId made = blocks::bringLayer(to, from.state(), walls);
  CHECK(made != other);
  CHECK(to.layerPath(made) == "Site::Walls");
  CHECK(to.layer(made)->printWidth == 0.7);
  CHECK(to.layer(made)->linetype == "Dashed");
  CHECK(blocks::bringLayer(to, from.state(), walls) == made);
}

TEST_CASE("copies to a layer are grouped among themselves") {
  Run run;
  run("Line 0,0 10,0");
  run("Line 0,5 10,5");
  auto in = run.doc.objectIds();
  run("Group #" + std::to_string(in[0]) + " #" + std::to_string(in[1]) + " enter");
  run("CopyToLayer #" + std::to_string(in[0]) + " #" + std::to_string(in[1]) + " enter Plans");
  CHECK(run.said("There was no layer called Plans"));
  const auto ids = run.doc.objectIds();
  REQUIRE(ids.size() == 4);
  const auto a = run.doc.get(ids[0])->groups, b = run.doc.get(ids[1])->groups;
  const auto c = run.doc.get(ids[2])->groups, e = run.doc.get(ids[3])->groups;
  REQUIRE(a.size() == 1);
  CHECK(a == b);
  CHECK(c == e);
  CHECK(a != c);
  run("DupLayer Plans Plans2 Yes");
  const auto all = run.doc.objectIds();
  REQUIRE(all.size() == 6);
  CHECK(run.doc.get(all[4])->groups == run.doc.get(all[5])->groups);
  CHECK(run.doc.get(all[4])->groups != c);
}

TEST_CASE("Isolate leaves locked objects in view") {
  Run run;
  run("Line 0,0 10,0");
  run("Line 0,5 10,5");
  run("Line 0,9 10,9");
  const auto ids = run.doc.objectIds();
  run("Lock #" + std::to_string(ids[1]));
  run("Isolate #" + std::to_string(ids[0]));
  CHECK(!run.doc.get(ids[1])->hidden);
  CHECK(run.doc.get(ids[2])->hidden);
}

TEST_CASE("Crossing a boundary finds a long edge with no sample point inside") {
  Run run;
  run("Rectangle 0,0 1,1");
  const ObjectId bound = run.doc.objectIds().back();
  run("Line -100,0.53 977,0.53");
  const ObjectId line = run.doc.objectIds().back();
  run("Line -100,5 977,5");
  const ObjectId away = run.doc.objectIds().back();
  run.doc.clearSelection();
  run("SelBoundary #" + std::to_string(bound) + " Crossing");
  CHECK(run.doc.selection().count(line) == 1);
  CHECK(run.doc.selection().count(away) == 0);
}

TEST_CASE("Length measures the edge that was picked") {
  Run run;
  run("Box 0,0,0 10,20,0 5");
  const ObjectId box = run.doc.objectIds().back();
  run.log.clear();
  run("Length #" + std::to_string(box) + ".e1 enter");
  CHECK(run.said(" edge 1: "));
  CHECK(!run.said("140"));
}

TEST_CASE("Volume says when a thing is open, and refuses a curve") {
  Run run;
  run("Rectangle 0,0 10,10");
  const ObjectId rect = run.doc.objectIds().back();
  CHECK_THROWS_WITH(run("Volume #" + std::to_string(rect)), doctest::Contains("has no volume"));
  run("Sphere 0,0,0 5");
  run.log.clear();
  run("Volume #" + std::to_string(run.doc.objectIds().back()));
  CHECK(!run.said("open"));
  run("Plane 0,0,0 5,5,0");
  run.log.clear();
  run("Volume #" + std::to_string(run.doc.objectIds().back()));
  CHECK(run.said("not a true volume"));
}

TEST_CASE("SelPrev goes back one step after a Sel command") {
  Run run;
  run("Line 0,0 10,0");
  run("Circle 20,0 5");
  run("Point 40,0");
  const auto ids = run.doc.objectIds();
  run.doc.selectOnly({ids[0]});
  run.doc.selectOnly({ids[2]});
  run("SelCrv");
  CHECK(run.doc.previousSelection() == std::set<ObjectId>{ids[2]});
}

TEST_CASE("a gradient hatch drawn on a page prints in its colours") {
  Run run;
  run("-Layout Plan A3 Landscape 0 FirstAngle");
  const LayoutId page = run.doc.view().layout;
  auto colours = [&] {
    std::set<int> seen;
    for (auto& g : layouts::draw(run.doc, page).groups)
      for (auto& i : g.items)
        if (i.kind == layouts::Item::Fill) seen.insert(i.pen.color.r * 65536 + i.pen.color.g * 256 + i.pen.color.b);
    return seen.size();
  };
  run("Rectangle 10,10 110,60");
  run("Hatch #" + std::to_string(run.doc.objectIds().back()) + " enter Rotation=0 Gradient=Linear Colours=\"#000000 #ffffff\" enter");
  CHECK(colours() > 10);
}

TEST_CASE("a gradient hatch in the model prints in its colours through a detail") {
  Run run;
  run("Rectangle 0,0 100,50");
  run("Hatch #" + std::to_string(run.doc.objectIds().back()) + " enter Rotation=0 Gradient=Linear Colours=\"#000000 #ffffff\" enter");
  run("-Layout Plan A3 Landscape 0 FirstAngle");
  const LayoutId page = run.doc.view().layout;
  layouts::addDetail(run.doc, page, {20, 20, 220, 200}, "Top", 1);
  std::set<int> seen;
  for (auto& g : layouts::draw(run.doc, page).groups)
    for (auto& i : g.items)
      if (i.kind == layouts::Item::Fill) seen.insert(i.pen.color.r * 65536 + i.pen.color.g * 256 + i.pen.color.b);
  CHECK(seen.size() > 10);
}


TEST_CASE("a solid hatch in the model is filled in a detail, and solids on it stay in view") {
  Run run;
  run("Rectangle 0,0 100,50");
  run("Hatch #" + std::to_string(run.doc.objectIds().back()) + " enter Rotation=0 Pattern=Solid enter");
  run("-Layout Plan A3 Landscape 0 FirstAngle");
  const LayoutId page = run.doc.view().layout;
  auto det = layouts::addDetail(run.doc, page, {20, 20, 220, 200}, "Top", 1);
  layouts::editDetail(run.doc, det, "x", [](DetailView& v) { v.display = "Hidden"; });
  auto fills = [&] {
    std::vector<layouts::Item> out;
    for (auto& g : layouts::draw(run.doc, page).groups)
      for (auto& i : g.items)
        if (i.kind == layouts::Item::Fill) out.push_back(i);
    return out;
  };
  CHECK(fills().size() == 1);
  run.doc.setView({});
  run("Box 10,10,5 30,30,5 10");
  const auto with = fills();
  CHECK(with.size() > 100);   // in pieces, leaving out what the box covers
}
