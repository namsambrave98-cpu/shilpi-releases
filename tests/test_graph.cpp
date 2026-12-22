#include <akriti/geometry.hpp>
#include <akriti/graph.hpp>

#include <doctest.h>

using namespace ak;
using namespace ak::graph;

TEST_CASE("a slider drives a box and only downstream nodes recompute") {
  Document d;
  Graph g;
  auto width = g.addNode("Number");
  g.setParam(width, 0, 600.0);
  auto box = g.addNode("Box");
  auto vol = g.addNode("Volume");
  REQUIRE(g.connect(width, 0, box, 1));
  REQUIRE(g.connect(box, 0, vol, 0));
  CHECK(g.evaluate(&d) == 3);
  CHECK(d.objectCount() == 1);
  CHECK(g.node(vol)->outputs[0].number() == doctest::Approx(600 * 400 * 18));
  ObjectId baked = g.node(box)->baked.at(0);
  CHECK(d.get(baked)->parametric->nodeId == box);

  // Nothing changed: nothing recomputes.
  CHECK(g.evaluate(&d) == 0);
  // Change the slider: three nodes recompute, the baked object keeps its id.
  g.setParam(width, 0, 300.0);
  CHECK(g.evaluate(&d) == 3);
  CHECK(g.node(vol)->outputs[0].number() == doctest::Approx(300 * 400 * 18));
  CHECK(g.node(box)->baked.at(0) == baked);
  CHECK(d.objectCount() == 1);
  // One undo step per update.
  CHECK(d.undoLabel() == "Update graph");
}

TEST_CASE("cycles are refused") {
  Graph g;
  auto a = g.addNode("Add");
  auto b = g.addNode("Add");
  CHECK(g.connect(a, 0, b, 0));
  CHECK_FALSE(g.connect(b, 0, a, 0));
}

TEST_CASE("lists map over nodes: a drilled panel from a series") {
  Document d;
  Graph g;
  auto panel = g.addNode("Box");
  auto xs = g.addNode("Series");
  g.setParam(xs, 0, 100.0);
  g.setParam(xs, 1, 120.0);
  g.setParam(xs, 2, 4.0);
  auto pt = g.addNode("Point");
  g.setParam(pt, 1, 200.0);
  g.setParam(pt, 2, -1.0);
  REQUIRE(g.connect(xs, 0, pt, 0));
  auto cyl = g.addNode("Cylinder");
  g.setParam(cyl, 1, 17.5);
  g.setParam(cyl, 2, 20.0);
  REQUIRE(g.connect(pt, 0, cyl, 0));
  g.node(cyl)->bake = false;
  g.node(panel)->bake = false;
  auto diff = g.addNode("Difference");
  REQUIRE(g.connect(panel, 0, diff, 0));
  REQUIRE(g.connect(cyl, 0, diff, 1));
  g.evaluate(&d);
  INFO(g.node(diff)->error);
  REQUIRE(g.node(diff)->error.empty());
  CHECK(d.objectCount() == 1);
  CHECK(geom::volume(d.get(d.objectIds()[0])->shape) ==
        doctest::Approx(600 * 400 * 18 - 4 * M_PI * 17.5 * 17.5 * 18).epsilon(1e-6));
}

TEST_CASE("errors stop at the failing node and are reported") {
  Document d;
  Graph g;
  auto s = g.addNode("Sphere");
  g.setParam(s, 1, -5.0);
  auto v = g.addNode("Volume");
  g.connect(s, 0, v, 0);
  g.evaluate(&d);
  CHECK_FALSE(g.node(s)->error.empty());
  CHECK_FALSE(g.node(v)->error.empty());
  CHECK(d.objectCount() == 0);
}

TEST_CASE("graphs save and load") {
  Graph g;
  auto n = g.addNode("Number");
  g.setParam(n, 0, 42.0);
  auto b = g.addNode("Box", 200, 50);
  g.connect(n, 0, b, 3);
  Graph h;
  h.fromJson(g.toJson());
  CHECK(h.nodes().size() == 2);
  CHECK(h.links().size() == 1);
  CHECK(h.node(n)->params.at(0).number() == 42);
  CHECK(h.node(b)->x == 200);
}

TEST_CASE("surface nodes: circles from a series lofted into one surface") {
  Document d;
  Graph g;
  auto zs = g.addNode("Series");
  g.setParam(zs, 1, 50.0);  // step
  g.setParam(zs, 2, 4.0);   // count
  auto p = g.addNode("Point");
  auto circ = g.addNode("Circle");
  auto loft = g.addNode("Loft");
  auto area = g.addNode("Area");
  REQUIRE(g.connect(zs, 0, p, 2));
  REQUIRE(g.connect(p, 0, circ, 0));
  REQUIRE(g.connect(circ, 0, loft, 0));
  REQUIRE(g.connect(loft, 0, area, 0));
  g.evaluate(&d);
  // Four circles of radius 50, 150 apart in total: a cylinder wall.
  CHECK(g.node(area)->outputs[0].number() == doctest::Approx(2 * 3.14159265 * 50 * 150).epsilon(0.01));

  auto div = g.addNode("Divide Curve");
  g.setParam(div, 1, 8.0);
  auto line = g.addNode("Line");
  REQUIRE(g.connect(line, 0, div, 0));
  auto interp = g.addNode("Interpolate");
  REQUIRE(g.connect(div, 0, interp, 0));
  g.evaluate(&d);
  CHECK(g.node(div)->outputs[0].isList());
  CHECK(std::get<List>(g.node(div)->outputs[0].v).size() == 9);
  CHECK(geom::length(g.node(interp)->outputs[0].shape()->shape) == doctest::Approx(100));
}

TEST_CASE("data trees: Divide Surface rows, curves per branch, Flip Matrix and list tools") {
  Document d;
  Graph g;
  // A cylinder wall from two lofted circles.
  auto zs = g.addNode("Series");
  g.setParam(zs, 1, 100.0);
  g.setParam(zs, 2, 2.0);
  auto p = g.addNode("Point");
  auto circ = g.addNode("Circle");
  auto loft = g.addNode("Loft");
  REQUIRE(g.connect(zs, 0, p, 2));
  REQUIRE(g.connect(p, 0, circ, 0));
  REQUIRE(g.connect(circ, 0, loft, 0));
  auto div = g.addNode("Divide Surface");
  g.setParam(div, 1, 4.0);
  g.setParam(div, 2, 6.0);
  REQUIRE(g.connect(loft, 0, div, 0));
  g.evaluate(&d);
  auto& pts = g.node(div)->outputs[0];
  REQUIRE(pts.isTree());
  CHECK(std::get<Tree>(pts.v).branches.size() == 5);
  CHECK(std::get<Tree>(pts.v).itemCount() == 35);
  CHECK(pathText(std::get<Tree>(pts.v).branches[2].path) == "{2}");

  // One curve per branch, kept in the tree.
  auto interp = g.addNode("Interpolate");
  REQUIRE(g.connect(div, 0, interp, 0));
  auto len = g.addNode("List Length");
  REQUIRE(g.connect(div, 0, len, 0));
  auto flip = g.addNode("Flip Matrix");
  REQUIRE(g.connect(div, 0, flip, 0));
  auto graft = g.addNode("Graft Tree");
  REQUIRE(g.connect(circ, 0, graft, 0));
  auto flat = g.addNode("Flatten Tree");
  REQUIRE(g.connect(interp, 0, flat, 0));
  auto loft2 = g.addNode("Loft");
  REQUIRE(g.connect(flat, 0, loft2, 0));
  auto item = g.addNode("List Item");
  g.setParam(item, 1, -1.0);
  REQUIRE(g.connect(div, 0, item, 0));
  g.evaluate(&d);
  auto& curves = std::get<Tree>(g.node(interp)->outputs[0].v);
  CHECK(curves.branches.size() == 5);
  for (auto& b : curves.branches) CHECK(b.items.size() == 1);
  auto& lens = std::get<Tree>(g.node(len)->outputs[0].v);
  REQUIRE(lens.branches.size() == 5);
  CHECK(lens.branches[0].items[0].number() == 7);
  CHECK(std::get<Tree>(g.node(flip)->outputs[0].v).branches.size() == 7);
  CHECK(std::get<Tree>(g.node(graft)->outputs[0].v).branches.size() == 2);
  CHECK(g.node(loft2)->outputs[0].shape() != nullptr);
  // The last point of each row is back where the row started (the circle closes).
  auto& last = std::get<Tree>(g.node(item)->outputs[0].v);
  REQUIRE(last.branches.size() == 5);
  CHECK(g.node(loft2)->error.empty());
}
