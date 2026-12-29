// The Push Pull mode's modelling: sticky drawing, pushing and pulling, offsets and erasing.
#include <doctest.h>

#include <akriti/edge_looks.hpp>
#include <akriti/geometry.hpp>
#include <akriti/pushpull.hpp>
#include <akriti/commands.hpp>

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace ak;

namespace {

int count(const TopoDS_Shape& s, TopAbs_ShapeEnum kind) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, kind, m);
  return m.Extent();
}
double volume(const TopoDS_Shape& s) {
  GProp_GProps p;
  BRepGProp::VolumeProperties(s, p);
  return p.Mass();
}
std::vector<ObjectId> ofKind(const Document& d, GeomKind k) {
  std::vector<ObjectId> out;
  for (ObjectId id : d.objectIds())
    if (d.get(id)->kind() == k) out.push_back(id);
  return out;
}
// The face of an object whose middle is nearest a point.
ObjectId faceNear(const Document& d, ObjectId id, const Vec3& p) {
  const int n = count(d.get(id)->shape, TopAbs_FACE);
  ObjectId best = kNoObject;
  double least = 1e100;
  for (int i = 1; i <= n; ++i) {
    const auto pl = pp::facePlane(d, faceRef(id, i));
    if (pl && (pl->origin - p).length() < least) least = (pl->origin - p).length(), best = faceRef(id, i);
  }
  return best;
}
void rectangle(Document& d, const Vec3& a, const Vec3& b) { pp::draw(d, pp::rectangleEdges(Plane::worldXY(), a, b), Plane::worldXY()); }

}  // namespace

TEST_CASE("push pull: a drawn rectangle is a surface, pulled it is a box") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  REQUIRE(d.objectCount() == 1);
  const ObjectId id = d.objectIds()[0];
  CHECK(d.get(id)->kind() == GeomKind::Surface);
  const auto up = pp::facePlane(d, id);
  REQUIRE(up);
  CHECK(up->normal().z == doctest::Approx(1));
  pp::pushPull(d, id, 40);
  CHECK(d.get(id)->kind() == GeomKind::Solid);
  CHECK(volume(d.get(id)->shape) == doctest::Approx(100 * 60 * 40));
  CHECK(d.undo());
  CHECK(d.get(id)->kind() == GeomKind::Surface);
}

TEST_CASE("push pull: four lines that close make a surface, three do not") {
  Document d;
  const Vec3 a{0, 0, 0}, b{50, 0, 0}, c{50, 30, 0}, e{0, 30, 0};
  pp::draw(d, pp::lineEdges({a, b}), Plane::worldXY());
  pp::draw(d, pp::lineEdges({b, c}), Plane::worldXY());
  pp::draw(d, pp::lineEdges({c, e}), Plane::worldXY());
  CHECK(ofKind(d, GeomKind::Curve).size() == 3);
  CHECK(ofKind(d, GeomKind::Surface).empty());
  const auto made = pp::draw(d, pp::lineEdges({e, a}), Plane::worldXY());
  CHECK(made.faces == 1);
  CHECK(ofKind(d, GeomKind::Surface).size() == 1);
  CHECK(ofKind(d, GeomKind::Curve).empty());
}

TEST_CASE("push pull: a circle on a box face splits it, pushed through it is a hole") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 100, 0});
  const ObjectId box = d.objectIds()[0];
  pp::pushPull(d, box, 20);
  const auto drawn = pp::draw(d, pp::circleEdges({50, 50, 20}, {0, 0, 1}, 10), Plane{{0, 0, 20}, {1, 0, 0}, {0, 1, 0}});
  CHECK(drawn.faces == 1);
  REQUIRE(d.objectCount() == 1);
  CHECK(d.get(box)->kind() == GeomKind::Solid);
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 7);
  // The round piece is the one in the middle of the top with a single edge.
  ObjectId disc = kNoObject;
  for (int i = 1; i <= 7; ++i) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(d.get(box)->shape, TopAbs_FACE, faces);
    if (count(faces(i), TopAbs_EDGE) == 1) disc = faceRef(box, i);
  }
  REQUIRE(disc != kNoObject);
  pp::pushPull(d, disc, -20);
  CHECK(volume(d.get(box)->shape) == doctest::Approx(100 * 100 * 20 - 3.14159265358979 * 100 * 20).epsilon(1e-6));
  CHECK(BRepCheck_Analyzer(d.get(box)->shape).IsValid());
}

TEST_CASE("push pull: a split top raised keeps its line, and pulling a plain face keeps the box clean") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  const ObjectId box = d.objectIds()[0];
  pp::pushPull(d, box, 20);
  pp::pushPull(d, faceNear(d, box, {50, 30, 20}), 10);
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 6);
  CHECK(volume(d.get(box)->shape) == doctest::Approx(100 * 60 * 30));
  // A line across the top makes two faces of it.
  pp::draw(d, pp::lineEdges({{50, 0, 30}, {50, 60, 30}}), Plane{{0, 0, 30}, {1, 0, 0}, {0, 1, 0}});
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 7);
  CHECK(ofKind(d, GeomKind::Curve).empty());
  pp::pushPull(d, faceNear(d, box, {75, 30, 30}), 15);
  CHECK(volume(d.get(box)->shape) == doctest::Approx(100 * 60 * 30 + 50 * 60 * 15));
  CHECK(BRepCheck_Analyzer(d.get(box)->shape).IsValid());
}

TEST_CASE("push pull: a line that ends inside a face stays a line") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::draw(d, pp::lineEdges({{0, 30, 0}, {40, 30, 0}}), Plane::worldXY());
  CHECK(ofKind(d, GeomKind::Surface).size() == 1);
  CHECK(ofKind(d, GeomKind::Curve).size() == 1);
  // Carried on to the far side, the two pieces split the face.
  pp::draw(d, pp::lineEdges({{40, 30, 0}, {100, 30, 0}}), Plane::worldXY());
  CHECK(ofKind(d, GeomKind::Curve).empty());
  int faces = 0;
  for (ObjectId id : d.objectIds()) faces += count(d.get(id)->shape, TopAbs_FACE);
  CHECK(faces == 2);
}

TEST_CASE("push pull: standing lines on a floor close into walls") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::draw(d, pp::lineEdges({{0, 0, 0}, {0, 0, 30}}));
  pp::draw(d, pp::lineEdges({{100, 0, 0}, {100, 0, 30}}));
  const auto made = pp::draw(d, pp::lineEdges({{0, 0, 30}, {100, 0, 30}}));
  CHECK(made.faces == 1);
  CHECK(ofKind(d, GeomKind::Curve).empty());
  REQUIRE(d.objectCount() == 1);
  CHECK(count(d.get(d.objectIds()[0])->shape, TopAbs_FACE) == 2);
}

TEST_CASE("push pull: offsetting a face draws a border inside it") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  const ObjectId id = d.objectIds()[0];
  const auto made = pp::offsetFace(d, id, 10);
  CHECK(made.faces == 1);
  int faces = 0;
  for (ObjectId o : d.objectIds()) faces += count(d.get(o)->shape, TopAbs_FACE);
  CHECK(faces == 2);
}

TEST_CASE("push pull: erasing the line between two faces joins them") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::draw(d, pp::lineEdges({{50, 0, 0}, {50, 60, 0}}), Plane::worldXY());
  REQUIRE(d.objectCount() == 1);
  const ObjectId id = d.objectIds()[0];
  REQUIRE(count(d.get(id)->shape, TopAbs_FACE) == 2);
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(d.get(id)->shape, TopAbs_EDGE, edges);
  ObjectId middle = kNoObject;
  for (int i = 1; i <= edges.Extent(); ++i)
    if (std::abs(geom::centroid(edges(i)).x - 50) < 0.01) middle = edgeRef(id, i);
  REQUIRE(middle != kNoObject);
  pp::erase(d, middle);
  REQUIRE(d.objectCount() == 1);
  CHECK(count(d.get(d.objectIds()[0])->shape, TopAbs_FACE) == 1);
}

TEST_CASE("push pull: erasing an outline edge takes the face and leaves the other lines") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  const ObjectId id = d.objectIds()[0];
  pp::erase(d, edgeRef(id, 1));
  CHECK(ofKind(d, GeomKind::Surface).empty());
  CHECK(ofKind(d, GeomKind::Curve).size() == 3);
}

TEST_CASE("push pull: a face follows a path") {
  Document d;
  pp::draw(d, pp::circleEdges({0, 0, 0}, {0, 0, 1}, 5), Plane::worldXY());
  const ObjectId disc = d.objectIds()[0];
  const ObjectId path = d.addShape(geom::line({0, 0, 0}, {0, 0, 50}).shape);
  const ObjectId tube = pp::followMe(d, disc, path);
  CHECK(volume(d.get(tube)->shape) == doctest::Approx(3.14159265358979 * 25 * 50));
  CHECK(!d.get(disc));
}

TEST_CASE("push pull: a small face follows the border of a face") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::pushPull(d, d.objectIds()[0], 40);
  const ObjectId box = ofKind(d, GeomKind::Solid).at(0);
  const Plane front = Plane::worldXZ();
  pp::draw(d, pp::rectangleEdges(front, {0, 0, 35}, {5, 0, 40}), front);
  REQUIRE(count(d.get(box)->shape, TopAbs_FACE) == 7);
  const ObjectId made = pp::followMeRound(d, faceNear(d, box, {2.5, 0, 37.5}), faceNear(d, box, {50, 30, 40}));
  CHECK(made == box);
  CHECK(BRepCheck_Analyzer(d.get(box)->shape).IsValid());
  CHECK(volume(d.get(box)->shape) == doctest::Approx(100 * 60 * 40 - (100 * 60 - 90 * 50) * 5));
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 11);  // flat faces come out whole, with no seam across them
}

TEST_CASE("push pull: a face turns about a circle's axis") {
  Document d;
  pp::draw(d, pp::circleEdges({0, 0, 0}, {0, 0, 1}, 20), Plane::worldXY());
  const ObjectId disc = d.objectIds()[0];
  const Plane side = Plane::worldXZ();
  pp::draw(d, pp::rectangleEdges(side, {20, 0, 0}, {25, 0, 5}), side);
  ObjectId profile = kNoObject;
  for (ObjectId id : ofKind(d, GeomKind::Surface))
    if (id != disc) profile = id;
  REQUIRE(profile != kNoObject);
  const ObjectId ring = pp::followMeRound(d, profile, disc);
  CHECK(volume(d.get(ring)->shape) == doctest::Approx(3.14159265358979 * (25 * 25 - 20 * 20) * 5));
}

TEST_CASE("push pull: a hidden edge is not drawn and comes back") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::pushPull(d, d.objectIds()[0], 40);
  const ObjectId box = ofKind(d, GeomKind::Solid).at(0);
  auto drawn = [&](int edge) {
    DisplayMesh m = tessellate(d.get(box)->shape);
    edgelooks::apply(m, *d.get(box));
    for (auto e : m.segmentEdge)
      if (int(e & 0x0fffffffu) == edge) return true;
    return false;
  };
  Object looks = *d.get(box);
  REQUIRE(edgelooks::hide(looks, 3, false));
  d.replace(box, looks);
  CHECK(!drawn(3));
  CHECK(drawn(4));
  CHECK(edgelooks::hidden(*d.get(box), true).empty());
  CHECK(count(d.get(box)->shape, TopAbs_EDGE) == 12);
  CommandSession::runLine(d, "UnhideEdges");
  CHECK(drawn(3));
}

TEST_CASE("push pull: taking a face out leaves the rest") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::pushPull(d, d.objectIds()[0], 40);
  const ObjectId box = ofKind(d, GeomKind::Solid).at(0);
  pp::removeFaces(d, {faceNear(d, box, {50, 30, 40})});
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 5);
  CHECK(d.objectCount() == 1);
  Document e;
  rectangle(e, {0, 0, 0}, {10, 10, 0});
  pp::removeFaces(e, {faceRef(e.objectIds()[0], 1)});
  CHECK(ofKind(e, GeomKind::Surface).empty());
  CHECK(ofKind(e, GeomKind::Curve).size() == 4);
}

TEST_CASE("push pull: a picked face is copied on its own") {
  Document d;
  rectangle(d, {0, 0, 0}, {100, 60, 0});
  pp::pushPull(d, d.objectIds()[0], 40);
  const ObjectId box = ofKind(d, GeomKind::Solid).at(0);
  const auto made = pp::copyParts(d, {faceNear(d, box, {50, 30, 40})}, {0, 0, 10});
  REQUIRE(made.size() == 1);
  CHECK(d.get(made[0])->kind() == GeomKind::Surface);
  const auto at = pp::facePlane(d, made[0]);
  REQUIRE(at);
  CHECK(at->origin.z == doctest::Approx(50));
  CHECK(count(d.get(box)->shape, TopAbs_FACE) == 6);
  CHECK(pp::copyParts(d, {edgeRef(box, 1)}, {0, 0, 100}).size() == 1);
  CHECK(ofKind(d, GeomKind::Curve).size() == 1);
}
