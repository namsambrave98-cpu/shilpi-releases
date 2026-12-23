// Make2D: hidden lines, layers, views and placement.
#include <doctest.h>

#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <map>
#include <memory>
#include <string>

using namespace ak;

namespace {

struct App {
  Document doc;
  void run(const std::string& t) {
    doc.clearSelection();
    CommandSession::runLine(doc, t);
  }
};
// Objects on a layer path, and their length.
struct On {
  int n = 0;
  double length = 0;
  BBox box;
};
On on(const Document& d, const std::string& path) {
  On r;
  for (auto& [id, o] : d.state().objects)
    if (d.layerPath(o->layer) == path) ++r.n, r.length += geom::length(o->shape), r.box.add(geom::boundingBox(o->shape));
  return r;
}

}  // namespace

TEST_CASE("Make2D: each line once, hidden lines apart") {
  App a;
  a.run("Box 0,0,0 100,50 20");
  a.run("Make2D #1 enter View=Top enter");
  CHECK(on(a.doc, "Make2D::Visible::Curves").n == 4);
  CHECK(on(a.doc, "Make2D::Visible::Curves").length == doctest::Approx(300));
  CHECK(on(a.doc, "Make2D::Hidden::Curves").n == 0);  // they lie under the visible ones
  CHECK(on(a.doc, "Make2D::Visible::Curves").box.min.x > 100);
}

TEST_CASE("Make2D: isometric hidden lines, layers with pens") {
  App a;
  a.run("Box 0,0,0 100,100 100");
  a.run("Make2D #1 enter View=Iso GroupOutput=Yes enter");
  const double e = 100 * std::sqrt(2.0 / 3);
  CHECK(on(a.doc, "Make2D::Visible::Curves").length == doctest::Approx(9 * e).epsilon(1e-4));
  CHECK(on(a.doc, "Make2D::Hidden::Curves").length == doctest::Approx(3 * e).epsilon(1e-4));
  bool dashed = false;
  for (auto& l : a.doc.state().layers)
    if (a.doc.layerPath(l.id) == "Make2D::Hidden::Curves") dashed = l.linetype == "Hidden" && l.printWidth > 0;
  CHECK(dashed);
  int grouped = 0;
  for (auto& [id, o] : a.doc.state().objects) grouped += !o->groups.empty();
  CHECK(grouped == 12);
}

TEST_CASE("Make2D: one thing in front of another, and curves behind and in front") {
  App a;
  a.run("Box 0,0,0 100,100 10");       // 1
  a.run("Box 25,25,50 75,75 10");      // 2, above it
  a.run("Line -50,50,30 150,50,30");   // 3, between them
  a.run("Line -50,90,30 150,90,30");   // 4, in front of the big one only
  a.run("Point 50,50,20");             // 5, hidden by the small one
  a.run("Make2D #1 #2 #3 #4 #5 enter View=Top enter");
  auto v = on(a.doc, "Make2D::Visible::Curves"), h = on(a.doc, "Make2D::Hidden::Curves");
  CHECK(v.length == doctest::Approx(400 + 200 + 150 + 200).epsilon(1e-3));
  CHECK(h.length == doctest::Approx(50).epsilon(1e-2));
}

TEST_CASE("Make2D: third angle and first angle line the views up") {
  App a;
  a.run("Box 0,0,0 100,50 20");
  a.run("Make2D #1 enter Projection=ThirdAngle HiddenLines=No GroupOutput=Yes Place=Origin enter");
  std::map<std::string, BBox> g;
  for (auto& [id, o] : a.doc.state().objects)
    if (!o->groups.empty()) g[o->groups[0]].add(geom::boundingBox(o->shape));
  REQUIRE(g.size() == 4);
  CHECK(g["Make2D Front"].min.x == doctest::Approx(g["Make2D Top"].min.x));
  CHECK(g["Make2D Top"].min.y > g["Make2D Front"].max.y);
  CHECK(g["Make2D Right"].min.y == doctest::Approx(g["Make2D Front"].min.y));
  CHECK(g["Make2D Right"].min.x > g["Make2D Front"].max.x);
  CHECK(g["Make2D Right"].size().x == doctest::Approx(50));
  App b;
  b.run("Box 0,0,0 100,50 20");
  b.run("Make2D #1 enter Projection=FirstAngle GroupOutput=Yes enter");
  BBox top, front;
  for (auto& [id, o] : b.doc.state().objects)
    if (!o->groups.empty()) (o->groups[0] == "Make2D Top" ? top : o->groups[0] == "Make2D Front" ? front : *std::make_unique<BBox>()).add(geom::boundingBox(o->shape));
  CHECK(top.max.y < front.min.y);
}

TEST_CASE("Make2D: tangent edges, outline of the scene, round things") {
  App a;
  a.run("Cylinder 0,0,0 30 80");
  a.run("Make2D #1 enter View=Front SceneSilhouette=Yes enter");
  CHECK(on(a.doc, "Make2D::Visible::Silhouettes").length == doctest::Approx(2 * 60 + 2 * 80).epsilon(1e-3));
  CHECK(on(a.doc, "Make2D::Visible::Curves").n == 0);
}

TEST_CASE("Make2D: clipping planes, layers of the objects, their look, and drawing again in place") {
  App a;
  a.doc.setCurrentLayer(a.doc.addLayer("Walls"));
  a.run("Box 0,0,0 100,100 100");
  a.run("ClippingPlane 0,0,50 100,100,50");
  auto planes = clip::active(a.doc);
  REQUIRE(planes.size() == 1);
  a.run("Make2D #1 enter View=Front enter");
  auto cut = on(a.doc, "Make2D::Visible::Clipping planes");
  CHECK(cut.length == doctest::Approx(100).epsilon(1e-3));
  a.doc.undo();
  a.run("Make2D #1 enter View=Front ClippingPlaneLines=No enter");
  CHECK(on(a.doc, "Make2D::Visible::Clipping planes").n == 0);
  CHECK(on(a.doc, "Make2D::Visible::Curves").length == doctest::Approx(200).epsilon(1e-3));
  auto first = on(a.doc, "Make2D::Visible::Curves").box;
  a.run("Make2D #1 enter View=Front LayerName=Again AlignWithPrevious=Yes ClippingPlaneLines=No SourceLayers=Yes Look=FromObjects enter");
  bool found = false;
  for (auto& l : a.doc.state().layers) {
    auto p = a.doc.layerPath(l.id);
    if (p.rfind("Again::Visible::Curves::", 0) != 0) continue;
    found = true;
    CHECK(on(a.doc, p).box.min.x == doctest::Approx(first.min.x));
    CHECK(on(a.doc, p).box.min.y == doctest::Approx(first.min.y));
  }
  CHECK(found);
}

TEST_CASE("Make2D: dimensions come along, seen square on") {
  App a;
  a.run("Box 0,0,0 100,50 20");
  a.run("DimAligned 0,0 100,0 50,-15");
  a.run("Make2D #1 #2 enter View=Top enter");
  int dims = 0;
  for (auto& [id, o] : a.doc.state().objects)
    if (id > 2 && o->annotation) ++dims;
  CHECK(dims == 1);
}
