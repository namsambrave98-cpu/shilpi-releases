// Results that were wrong: skins that replaced their original, rows of edges taken for whole openings,
// SubD objects joined as surfaces, flat display taken for the form, and different things called duplicates.
#include <doctest.h>

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>

#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

using namespace ak;

namespace {
struct Desk {
  Document doc;
  std::string said;
  CommandSession s{doc, [this](const std::string& m) { said += m + "\n"; }};
  ObjectId run(const std::string& line, bool expect = true) {
    said.clear();
    auto st = s.start(line);
    if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
    INFO(line << "\n" << said);
    CHECK((st == CommandSession::Status::Done) == expect);
    return doc.lastCreated().empty() ? kNoObject : doc.lastCreated().back();
  }
  std::string edges(ObjectId i, const std::function<bool(const Vec3&)>& f) {
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(doc.get(i)->shape, TopAbs_EDGE, all);
    std::string r;
    for (int k = 1; k <= all.Extent(); ++k)
      if (f(geom::centroid(all(k)))) r += "#" + std::to_string(i) + ".e" + std::to_string(k) + " ";
    return r;
  }
  std::size_t picked(const std::string& line) {
    doc.clearSelection();
    run(line);
    return doc.selection().size();
  }
};
std::string ref(ObjectId i) { return "#" + std::to_string(i); }
double middle(const Object& o) { return geom::boundingBox(o.shape).center().z; }
}  // namespace

TEST_CASE("OffsetSubD without Solid keeps the original and adds a second skin") {
  Desk d;
  const auto a = d.run("SubDPlane 0,0,0 100,50,0 XFaces=2 YFaces=2");
  const auto b = d.run("OffsetSubD " + ref(a) + " enter 10 Solid=No");
  REQUIRE(d.doc.objectCount() == 2);
  REQUIRE(a != b);
  REQUIRE(d.doc.get(a)->subd);
  REQUIRE(d.doc.get(b)->subd);
  CHECK(middle(*d.doc.get(a)) == doctest::Approx(0));
  CHECK(std::abs(middle(*d.doc.get(b))) == doctest::Approx(10));
  d.run("OffsetSubD " + ref(a) + " enter 10 Solid=Yes");
  CHECK(d.doc.objectCount() == 2);
  CHECK(d.doc.get(a)->kind() == GeomKind::Solid);
}

TEST_CASE("OffsetMesh to both sides without Solid gives both skins") {
  Desk d;
  const auto a = d.run("MeshPlane 0,0,0 100,50,0");
  d.run("OffsetMesh " + ref(a) + " enter 5 BothSides=Yes Solid=No DeleteInput=No");
  REQUIRE(d.doc.objectCount() == 3);
  double low = 0, high = 0;
  for (auto id : d.doc.objectIds()) low = std::min(low, middle(*d.doc.get(id))), high = std::max(high, middle(*d.doc.get(id)));
  CHECK(low == doctest::Approx(-5));
  CHECK(high == doctest::Approx(5));
}

TEST_CASE("Join makes one SubD of SubD objects whose edges match") {
  Desk d;
  const auto a = d.run("SubDPlane 0,0,0 100,50,0 XFaces=2 YFaces=2"), b = d.run("SubDPlane 100,0,0 200,50,0 XFaces=2 YFaces=2");
  const auto j = d.run("Join " + ref(a) + " " + ref(b) + " enter");
  REQUIRE(d.doc.objectCount() == 1);
  const auto o = d.doc.get(j);
  REQUIRE(o);
  REQUIRE(o->subd);
  CHECK(o->subd->cage.f.size() == 8);
  CHECK(o->subd->cage.v.size() == 15);
  CHECK(subd::openLoops(o->subd->cage).size() == 1);
  CHECK(geom::area(o->shape) == doctest::Approx(10000).epsilon(1e-6));
  // Sides divided in another way do not match, and nothing is changed.
  const auto c = d.run("SubDPlane 200,0,0 300,50,0 XFaces=2 YFaces=3");
  d.run("Join " + ref(j) + " " + ref(c) + " enter", false);
  CHECK(d.doc.get(j)->subd);
  CHECK(d.doc.get(c)->subd);
}

TEST_CASE("Bridge joins the picked edges, not the whole border they lie on") {
  Desk d;
  const auto a = d.run("SubDPlane 0,0,0 100,50,0 XFaces=2 YFaces=2"), b = d.run("SubDPlane 150,0,0 250,50,0 XFaces=2 YFaces=2");
  auto at = [](double x) { return [x](const Vec3& p) { return std::abs(p.x - x) < 0.01; }; };
  // Two rows on one side are refused.
  d.run("Bridge " + d.edges(a, at(0)) + d.edges(a, at(100)) + "enter " + d.edges(b, at(150)) + "enter", false);
  CHECK(d.doc.objectCount() == 2);
  const auto r = d.run("Bridge " + d.edges(a, at(100)) + "enter " + d.edges(b, at(150)) + "enter Segments=1");
  REQUIRE(d.doc.objectCount() == 1);
  REQUIRE(d.doc.get(r)->subd);
  const SubD& s = d.doc.get(r)->subd->cage;
  CHECK(s.f.size() == 10);
  CHECK(subd::openLoops(s).size() == 1);
  CHECK(subd::oriented(s));
  CHECK(geom::area(d.doc.get(r)->shape) == doctest::Approx(12500).epsilon(1e-6));
}

TEST_CASE("The flat display of a SubD does not change what its smooth form is") {
  Desk d;
  const auto a = d.run("SubDBox 0,0,0 100,100,0 100 Crease=No XFaces=2 YFaces=2 ZFaces=2");
  const double smooth = geom::volume(d.doc.get(a)->shape);
  REQUIRE(smooth < 9.5e5);
  d.run("SubDDisplayToggle " + ref(a) + " enter");
  REQUIRE(d.doc.get(a)->subd->cage.flat);
  CHECK(geom::volume(subd::smoothShape(*d.doc.get(a))) == doctest::Approx(smooth).epsilon(1e-6));
  const auto m = mesh::of(d.doc.get(d.run("Mesh " + ref(a) + " enter"))->shape);
  REQUIRE(m);
  CHECK(mesh::volume(*m) == doctest::Approx(smooth).epsilon(0.02));
}

TEST_CASE("SelDup finds what is really the same, and nothing else") {
  SUBCASE("the diagonals of a square") {
    Desk d;
    d.run("Line 0,0 100,100"), d.run("Line 0,100 100,0");
    CHECK(d.picked("SelDup") == 0);
    d.run("Line 100,100 0,0");   // the first, from its other end
    CHECK(d.picked("SelDup") == 1);
    CHECK(d.picked("SelDupAll") == 2);
  }
  SUBCASE("equal parts a little apart, far from the origin") {
    Desk d;
    d.run("Box 100000,0,0 100010,10,0 10"), d.run("Box 100002,0,0 100012,10,0 10");
    CHECK(d.picked("SelDup") == 0);
    d.run("Box 100000,0,0 100010,10,0 10");
    CHECK(d.picked("SelDup") == 1);
  }
  SUBCASE("meshes in one box") {
    Desk d;
    Mesh a;
    a.v = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}};
    Mesh b = a;
    a.f = {{0, 1, 2}, {0, 2, 3}};
    b.f = {{0, 1, 3}, {1, 2, 3}};
    d.doc.addShape(mesh::toShape(a)), d.doc.addShape(mesh::toShape(b));
    CHECK(d.picked("SelDup") == 0);
    // The same faces, kept in another order.
    Mesh c;
    c.v = {a.v[3], a.v[2], a.v[1], a.v[0]};
    c.f = {{1, 0, 3}, {3, 2, 1}};
    d.doc.addShape(mesh::toShape(c));
    CHECK(d.picked("SelDup") == 1);
  }
}
