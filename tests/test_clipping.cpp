// Clipping planes: made on the construction plane, flipped, switched on and off; sections.
#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/sections.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <cmath>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
}

TEST_CASE("Clipping planes cut away the side their normal points to") {
  Document d;
  run(d, "Sphere 0,0,0 30");
  auto c = run(d, "ClippingPlane -60,-60,10 100,60,10")[0];
  auto planes = clip::active(d);
  REQUIRE(planes.size() == 1);
  CHECK(planes[0].normal.z == doctest::Approx(1));
  CHECK(planes[0].origin.z == doctest::Approx(10));
  CHECK(clip::clipped(planes, {0, 0, 20}));
  CHECK(!clip::clipped(planes, {0, 0, 0}));
  run(d, "Flip #" + std::to_string(c) + " enter");
  planes = clip::active(d);
  CHECK(planes[0].normal.z == doctest::Approx(-1));
  CHECK(clip::clipped(planes, {0, 0, 0}));
  run(d, "ClippingSections");
  CHECK(d.objectCount() == 3);
  run(d, "DisableClippingPlane #" + std::to_string(c) + " enter");
  CHECK(clip::active(d).empty());
  run(d, "EnableClippingPlane #" + std::to_string(c) + " enter");
  CHECK(clip::active(d).size() == 1);
  run(d, "Hide #" + std::to_string(c) + " enter");
  CHECK(clip::active(d).empty());  // a hidden clipping plane cuts nothing
}

TEST_CASE("A clipping plane with a depth leaves a slice") {
  Document d;
  auto box = run(d, "Box 0,0,0 100,100 200")[0];
  auto c = run(d, "ClippingPlane CustomDepth=Yes Depth=30 -10,-10,150 110,110,150")[0];
  auto planes = clip::active(d);
  REQUIRE(planes.size() == 2);
  CHECK(clip::clipped(planes, {50, 50, 160}));
  CHECK(!clip::clipped(planes, {50, 50, 130}));
  CHECK(clip::clipped(planes, {50, 50, 110}));
  auto cuts = sections::cuts(d, {});
  REQUIRE(cuts.size() == 2);
  CHECK(cuts[0].object == box);
  // Depth 0 shows the cut alone: one face, and nothing else is left.
  run(d, "ClippingPlaneProperties #" + std::to_string(c) + " enter Depth=0 enter");
  planes = clip::active(d);
  CHECK(clip::clipped(planes, {50, 50, 149}));
  CHECK(sections::cuts(d, {}).size() == 1);
  run(d, "ClippingPlaneProperties #" + std::to_string(c) + " enter CustomDepth=No enter");
  CHECK(clip::active(d).size() == 1);
}

TEST_CASE("A clipping plane can cut chosen objects and layers only") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 200")[0];
  run(d, "Layer Steel");
  auto b = run(d, "Box 200,0,0 300,100 200")[0];
  run(d, "Layer Default");
  auto c = "#" + std::to_string(run(d, "ClippingPlane AllViews=Yes -10,-10,150 310,110,150")[0]);
  auto cutIds = [&] {
    std::set<ObjectId> s;
    for (auto& k : sections::cuts(d, {})) s.insert(k.object);
    return s;
  };
  CHECK(cutIds() == std::set<ObjectId>{a, b});
  run(d, "ClippingPlaneObjects " + c + " enter Mode=Include #" + std::to_string(a) + " enter");
  CHECK(cutIds() == std::set<ObjectId>{a});
  run(d, "ClippingPlaneObjects " + c + " enter Mode=Exclude #" + std::to_string(a) + " enter");
  CHECK(cutIds() == std::set<ObjectId>{b});
  run(d, "ClippingPlaneLayers " + c + " enter Exclude Steel");
  CHECK(cutIds().empty());
  run(d, "ClippingPlaneLayers " + c + " enter Include Steel");
  CHECK(cutIds() == std::set<ObjectId>{a, b});       // the object list still counts
  // Deleting the layer takes it off the list.
  layers::remove(d, {d.layerByName("Steel")->id});
  CHECK(d.get(std::stoull(c.substr(1)))->clip->layers.empty());
}

TEST_CASE("Clipping planes cut the views they are asked to") {
  Document d;
  run(d, "Box 0,0,0 100,100 200");
  auto id = run(d, "ClippingPlane -10,-10,150 110,110,150")[0];
  auto on = [&](const ViewContext& v) { return clip::cutsView(d, *d.get(id), v); };
  run(d, "-Layout Plan A3 Landscape 1 FirstAngle");
  auto lay = d.state().layouts[0].id;
  auto det = layouts::detailsOn(d, lay)[0]->id;
  CHECK((on({0, 0, 0}) && on({0, 0, 3}) && on({lay, det})));
  CHECK(!on({lay, 0}));
  clip::setCutsView(d, id, {0, 0, 0}, false);
  CHECK((!on({0, 0, 0}) && on({0, 0, 1}) && on({0, 0, 3}) && on({lay, det})));   // the rest stays as it was
  clip::setCutsView(d, id, {lay, det}, false);
  CHECK((on({0, 0, 1}) && !on({lay, det})));
  d.undo();
  CHECK(on({lay, det}));
  d.setView({});
  run(d, "ClearClippingSections AllViews=Yes enter");
  CHECK((!on({0, 0, 1}) && !on({0, 0, 3}) && !on({lay, det})));
  clip::setCutsView(d, id, {lay, det}, true);
  CHECK((!on({0, 0, 1}) && on({lay, det})));
  run(d, "EnableClippingPlane AllViews=Yes #" + std::to_string(id) + " enter");
  CHECK((on({0, 0, 0}) && on({0, 0, 3}) && on({lay, det})));
}

TEST_CASE("Other shapes of clipping plane") {
  Document d;
  run(d, "Box 0,0,0 100,100 200");
  run(d, "ClippingPlane Shape=Vertical -10,50,0 110,50,0 200");
  auto p = clip::active(d);
  REQUIRE(p.size() == 1);
  CHECK(p[0].normal.y == doctest::Approx(-1));          // drawn left to right: what is beyond stays
  d.undo();
  run(d, "ClippingPlane Shape=Center 50,50,100 150,150,100");
  p = clip::active(d);
  CHECK((p[0].origin.x == doctest::Approx(50) && p[0].origin.z == doctest::Approx(100)));
  d.undo();
  run(d, "ClippingPlane Shape=3Point 0,0,0 100,0,0 0,100,100");
  p = clip::active(d);
  CHECK(p[0].normal.z == doctest::Approx(std::sqrt(0.5)));
  run(d, "ClippingPlane Shape=Corners 0,0,0 1,1,0");    // options are remembered: put it back
}

TEST_CASE("Clipping plane settings come back from both file formats") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 200")[0];
  run(d, "Layer Steel");
  run(d, "Box 200,0,0 300,100 200");
  auto id = run(d, "ClippingPlane CustomDepth=Yes Depth=25 -10,-10,150 310,110,150")[0];
  run(d, "ClippingPlaneObjects #" + std::to_string(id) + " enter Mode=Exclude #" + std::to_string(a) + " enter");
  run(d, "ClippingPlaneLayers #" + std::to_string(id) + " enter Exclude Steel");
  run(d, "ClippingPlaneProperties #" + std::to_string(id) + " enter Label=Dot enter");
  clip::setCutsView(d, id, {0, 0, 0}, false);
  run(d, "ClippingPlane CustomDepth=No Depth=0 0,0,0 1,1,0");
  d.undo();
  io::saveAkr(d, std::string(AKRITI_TEST_TMP) + "/clip.akr");
  if (io::has3dmSupport()) io::exportFile(d, std::string(AKRITI_TEST_TMP) + "/clip.3dm");
  for (std::string ext : {".akr", ".3dm"}) {
    CAPTURE(ext);
    if (ext == ".3dm" && !io::has3dmSupport()) continue;
    Document e;
    if (ext == ".akr") io::loadAkr(e, std::string(AKRITI_TEST_TMP) + "/clip.akr");
    else io::importFile(e, std::string(AKRITI_TEST_TMP) + "/clip.3dm");
    ObjectPtr c;
    ObjectId box = 0;
    for (auto& [i, o] : e.state().objects) {
      if (clip::isClippingPlane(*o)) c = o;
      else if (o->layer == 0) box = i;
    }
    REQUIRE(c);
    REQUIRE(c->clip);
    CHECK(c->clip->deep);
    CHECK(c->clip->depth == doctest::Approx(25));
    CHECK(c->clip->cuts == ClipOptions::Cuts::Exclude);
    CHECK(c->clip->objects == std::set<ObjectId>{box});
    CHECK(c->clip->layers == std::set<LayerId>{e.layerByName("Steel")->id});
    CHECK(c->clip->panes == std::set<int>{1, 2, 3});
    CHECK(c->clip->label == ClipOptions::Label::Dot);
  }
}
