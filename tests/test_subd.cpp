// SubD objects: the surface of a cage, editing cages, and the commands.
#include "doctest.h"

#include "temp_file.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <cmath>

using namespace ak;

namespace {
SubD cube(double s) { return subd::fromMesh(mesh::box(Plane::worldXY(), s, s, s, 1, 1, 1)); }
// The furthest the finely divided cage lies from the shape's own surface at places along its patches.
double misfit(const SubD& s) {
  const auto f = subd::form(s);
  const SubD fine = subd::refined(s, 5);
  const auto at = subd::onSurface(fine);
  const Mesh m = subd::cageMesh([&] {
    SubD q = fine;
    q.v = at;
    return q;
  }());
  double worst = 0;
  for (TopExp_Explorer e(f->shape, TopAbs_FACE); e.More(); e.Next()) {
    BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
    for (double u : {0.07, 0.31, 0.5, 0.83})
      for (double v : {0.11, 0.5, 0.77}) {
        const gp_Pnt p = a.Value(u, v);
        const Vec3 q{p.X(), p.Y(), p.Z()};
        worst = std::max(worst, (mesh::closestPoint(m, q) - q).length());
      }
  }
  return worst;
}
struct Bench {
  Document doc;
  std::string said;
  CommandSession s{doc, [this](const std::string& m) { said += m + "\n"; }};
  bool ok = false;
  ObjectId run(const std::string& line, bool expect = true) {
    said.clear();
    auto st = s.start(line);
    if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
    ok = st == CommandSession::Status::Done;
    INFO(line << "\n" << said);
    CHECK(ok == expect);
    return doc.lastCreated().empty() ? kNoObject : doc.lastCreated().back();
  }
  const SubD& cage(ObjectId id) {
    const auto o = doc.get(id);
    REQUIRE(o);
    REQUIRE(o->subd);
    return o->subd->cage;
  }
};
std::string id(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("The surface of a SubD is closed, smooth and where subdividing leads to") {
  SUBCASE("a cube") {
    const auto f = subd::form(cube(100));
    CHECK(f->shape.ShapeType() == TopAbs_SOLID);
    CHECK(BRepCheck_Analyzer(f->shape).IsValid());
    CHECK(f->faceOf.size() == 6);
    CHECK(f->edgeOf.size() == 12);
    CHECK(f->vertexOf.size() == 8);
    const double v = geom::volume(f->shape);
    CHECK(v > 100 * 100 * 100 * 0.3);
    CHECK(v < 100 * 100 * 100 * 0.6);
    CHECK(misfit(cube(100)) < 0.1);
  }
  SUBCASE("creased all over it is the cube itself") {
    SubD c = cube(100);
    for (auto& e : subd::Net(c).edges) c.crease.insert({e[0], e[1]});
    CHECK(geom::volume(subd::form(c)->shape) == doctest::Approx(1e6).epsilon(1e-6));
  }
  SUBCASE("regular parts are single cubic patches, exactly") {
    const SubD p = subd::fromMesh(mesh::plane(Plane::worldXY(), 100, 100, 6, 6));
    SubD q = p;
    for (auto& v : q.v) v.z = 0.01 * v.x * v.y / 10 + 5 * std::sin(v.x * 0.05);
    CHECK(misfit(q) < 0.02);
    const auto f = subd::form(q);
    int single = 0;
    for (TopExp_Explorer e(f->shape, TopAbs_FACE); e.More(); e.Next()) single += BRepAdaptor_Surface(TopoDS::Face(e.Current())).NbUKnots() == 2;
    CHECK(single == 32);  // all but the rounded corners
    CHECK(BRepCheck_Analyzer(f->shape).IsValid());
  }
  SUBCASE("faces with three and five sides") {
    SubD s;
    // A five-sided prism with a pointed top.
    for (int k = 0; k < 5; ++k) s.v.push_back({50 * std::cos(k * 1.2566370614), 50 * std::sin(k * 1.2566370614), 0});
    for (int k = 0; k < 5; ++k) s.v.push_back(s.v[std::size_t(k)] + Vec3{0, 0, 60});
    s.v.push_back({0, 0, 100});
    s.f.push_back({4, 3, 2, 1, 0});
    for (int k = 0; k < 5; ++k) s.f.push_back({k, (k + 1) % 5, 5 + (k + 1) % 5, 5 + k}), s.f.push_back({5 + k, 5 + (k + 1) % 5, 10});
    REQUIRE(subd::closed(s));
    const auto f = subd::form(s);
    CHECK(BRepCheck_Analyzer(f->shape).IsValid());
    CHECK(f->shape.ShapeType() == TopAbs_SOLID);
    CHECK(f->faceOf.size() == 5 + 5 + 15);
    CHECK(misfit(s) < 0.25);
    s.flat = true;
    CHECK(BRepCheck_Analyzer(subd::form(s)->shape).IsValid());
  }
}

TEST_CASE("Moving, stretching and bending a SubD takes its cage along; cutting it makes NURBS") {
  Bench b;
  const auto s = b.doc.add(subd::object(cube(100)));
  b.run("Move " + id(s) + " enter 0,0,0 500,0,20 Vertical=No");
  CHECK(b.cage(s).v.size() == 8);
  BBox box;
  for (auto& v : b.cage(s).v) box.add(v);
  CHECK(box.min.x == doctest::Approx(500));
  CHECK(box.max.x == doctest::Approx(600));
  b.run("Scale1D " + id(s) + " enter 500,0,0 600,0,0 800,0,0");
  const auto o = b.doc.get(s);
  REQUIRE(o->subd);
  // The cage it has still makes the shape it has.
  CHECK(geom::volume(subd::form(o->subd->cage)->shape) == doctest::Approx(geom::volume(o->shape)).epsilon(1e-6));
  b.run("Mirror " + id(s) + " enter 0,0,0 0,100,0");
  const auto m = b.doc.lastCreated().back();
  REQUIRE(b.doc.get(m)->subd);
  CHECK(geom::volume(subd::form(b.cage(m))->shape) > 0);
  Object bent = *o;
  bent.shape = geom::transform({o->shape, {}}, gp_Trsf()).shape;
  b.doc.replace(s, bent);
  CHECK(b.doc.get(s)->subd);
  bent.shape = geom::box({0, 0, 0}, {1, 1, 1}).shape;
  b.doc.replace(s, bent);
  CHECK(!b.doc.get(s)->subd);
  const std::string f = tempFile("subd.akr");
  io::saveAkr(b.doc, f);
  Document d;
  io::loadAkr(d, f);
  REQUIRE(d.get(m)->subd);
  CHECK(d.get(m)->subd->cage == b.cage(m));
}

TEST_CASE("Cages are edited without breaking them") {
  using namespace subd;
  auto good = [](const SubD& s, bool shut) {
    CHECK(trouble(s) == "");
    CHECK(oriented(s));
    CHECK(closed(s) == shut);
    CHECK(BRepCheck_Analyzer(form(s)->shape).IsValid());
  };
  const SubD c = cube(100);
  const Net n(c);
  int top = -1;
  for (std::size_t i = 0; i < c.f.size(); ++i)
    if (std::all_of(c.f[i].begin(), c.f[i].end(), [&](int k) { return c.v[std::size_t(k)].z > 50; })) top = int(i);
  SUBCASE("extrude and inset") {
    const SubD e = extruded(c, {top}, {}, [](int, const Vec3& p) { return p + Vec3{0, 0, 50}; });
    CHECK(e.f.size() == 10);
    good(e, true);
    const SubD i = inset(c, {top}, 10, true);
    CHECK(i.f.size() == 10);
    good(i, true);
    double least = 1e9;
    for (auto& p : i.v)
      if (p.z > 99 && p.x > 1) least = std::min(least, p.x);
    CHECK(least == doctest::Approx(10));
    good(inset(c, {top, top == 0 ? 1 : 0}, 10, false), true);
  }
  SUBCASE("bevel") {
    std::set<int> all;
    for (std::size_t e = 0; e < n.edges.size(); ++e) all.insert(int(e));
    const SubD b = beveled(c, all, 10, 1, false);
    CHECK(b.f.size() == 6 + 12 + 8);
    good(b, true);
    good(beveled(c, all, 10, 3, false), true);
    good(beveled(c, {0}, 10, 1, false), true);
    good(beveled(c, {0}, 10, 2, true), true);
    std::set<int> rim(n.faceEdges[std::size_t(top)].begin(), n.faceEdges[std::size_t(top)].end());
    const SubD r = beveled(c, rim, 10, 1, false);
    CHECK(r.f.size() == 6 + 4);
    good(r, true);
  }
  SUBCASE("rows of edges") {
    CHECK(edgeRing(c, n, 0).size() == 4);
    CHECK(faceLoop(c, n, 0).size() == 4);
    const SubD r = withLoop(c, 0, 0.3, true);
    CHECK(r.f.size() == 10);
    good(r, true);
    const SubD l = withLoop(c, 0, 0.3, false);
    CHECK(l.f.size() == 10);
    good(l, true);
    const SubD g = refined(c, 2);
    CHECK(g.f.size() == 96);
    good(g, true);
    good(withLoop(g, 5, 0.5, true), true);
  }
  SUBCASE("holes, bridges and lids") {
    int bottom = -1;
    for (std::size_t i = 0; i < c.f.size(); ++i)
      if (std::all_of(c.f[i].begin(), c.f[i].end(), [&](int k) { return c.v[std::size_t(k)].z < 50; })) bottom = int(i);
    const SubD i = inset(c, {top, bottom}, 25, true);
    SubD h = i;
    std::set<int> inner{top, bottom};
    h = withoutFaces(i, inner);
    good(h, false);
    auto l = openLoops(h);
    REQUIRE(l.size() == 2);
    const SubD b = bridged(h, l[0], l[1], 3);
    CHECK(b.f.size() == h.f.size() + 12);
    good(b, true);
    // One hole through it: points - edges + faces = 0.
    CHECK(int(b.v.size()) - int(Net(b).edges.size()) + int(b.f.size()) == 0);
    good(filled(filled(h, l[0]), l[1]), true);
  }
  SUBCASE("the rest") {
    good(splitFaces(c, {top}), true);
    CHECK(splitFaces(c, {top}).f.size() == 5 + 4);
    good(spun(refined(c), 0), true);
    good(slid(refined(c), {0}, 0.4), true);
    const SubD o = offset(c, 5, true);
    good(o, true);
    const SubD p = fromMesh(mesh::plane(Plane::worldXY(), 100, 100, 2, 2), 180, true);
    const SubD thick = offset(p, 10, true);
    good(thick, true);
    CHECK(geom::volume(form(thick)->shape) == doctest::Approx(1e5).epsilon(1e-4));
    Plane x;
    x.origin = {50, 0, 0}, x.xAxis = {0, 1, 0}, x.yAxis = {0, 0, 1};
    SubD m = reflected(c, x, true);
    good(m, true);
    CHECK(m.f.size() == 10);
    CHECK(m.mirror);
    // Moving one side's point moves its twin.
    int k = 0;
    for (std::size_t i = 0; i < m.v.size(); ++i)
      if (m.v[i].x > 99) k = int(i);
    const SubD q = moved(m, {k}, [](const Vec3& p) { return p + Vec3{7, 0, 0}; });
    BBox box;
    for (auto& v : q.v) box.add(v);
    CHECK(box.min.x == doctest::Approx(-7));
    CHECK(box.max.x == doctest::Approx(107));
    // A way over one face, side to side.
    good(withPath(refined(c), {{50, 0, 50}, {50, 0, 100}}), true);
  }
  SUBCASE("through points") {
    const SubD ball = fromMesh(mesh::quadBall(Plane::worldXY(), {100, 100, 100}, 4));
    const SubD t = through(ball, ball.v);
    double off = 0;
    for (auto& p : onSurface(t)) off = std::max(off, std::abs(p.length() - 100));
    CHECK(off < 1e-6);
    CHECK(geom::volume(form(t)->shape) == doctest::Approx(4.0 / 3 * 3.14159265 * 1e6).epsilon(0.003));
  }
  SUBCASE("pipes") {
    const SubD cross = pipes({{{0, 0, 0}, {200, 0, 0}}, {{0, 0, 0}, {0, 200, 0}}, {{0, 0, 0}, {0, 0, 200}}, {{0, 0, 0}, {-200, 0, 0}}}, 10, true, 0.01);
    good(cross, true);
    const SubD bend = pipes({{{0, 0, 0}, {100, 0, 0}, {200, 50, 0}}, {{200, 50, 0}, {200, 300, 0}}}, 10, true, 0.01);
    good(bend, true);
    const auto s = form(pipes({{{0, 0, 0}, {500, 0, 0}, {1000, 0, 0}}}, 10, true, 0.01));
    CHECK(geom::volume(s->shape) == doctest::Approx(3.14159265 * 100 * 1000).epsilon(0.06));
  }
}
