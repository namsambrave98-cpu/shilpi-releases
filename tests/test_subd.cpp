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

#include <algorithm>
#include <cmath>
#include <functional>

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
    for (auto& e : subd::Net(c).edges) c.crease[{e[0], e[1]}] = kSharp;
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

namespace {
struct Checked : Bench {
  ObjectId make(const std::string& line, bool shut, double volume = 0, double within = 0.02) {
    const auto i = run(line);
    INFO(line << "\n" << said);
    const auto o = doc.get(i);
    REQUIRE(o);
    REQUIRE(o->subd);
    CHECK(subd::trouble(o->subd->cage) == "");
    CHECK(subd::closed(o->subd->cage) == shut);
    CHECK(BRepCheck_Analyzer(o->shape).IsValid());
    if (volume) CHECK(geom::volume(o->shape) == doctest::Approx(volume).epsilon(within));
    return i;
  }
  std::string face(ObjectId i, const std::function<bool(const Vec3&)>& f) {   // the first face whose middle passes
    const auto o = doc.get(i);
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(o->shape, TopAbs_FACE, all);
    for (int k = 1; k <= all.Extent(); ++k)
      if (f(geom::centroid(all(k)))) return id(i) + ".f" + std::to_string(k);
    return "none";
  }
  std::string edges(ObjectId i, const std::function<bool(const Vec3&)>& f) {
    const auto o = doc.get(i);
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(o->shape, TopAbs_EDGE, all);
    std::string r;
    for (int k = 1; k <= all.Extent(); ++k)
      if (f(geom::centroid(all(k)))) r += id(i) + ".e" + std::to_string(k) + " ";
    return r;
  }
};
constexpr double kPi3 = 3.14159265358979;
}  // namespace

TEST_CASE("SubD shapes, by command") {
  Checked b;
  b.make("SubDSphere 0,0,0 100 QuadFaces=4", true, 4.0 / 3 * kPi3 * 1e6, 0.01);
  b.make("SubDEllipsoid 0,0,0 100 50 25", true, 4.0 / 3 * kPi3 * 125000, 0.08);
  b.make("SubDTorus 0,0,0 100 20", true, 2 * kPi3 * kPi3 * 100 * 400, 0.03);
  b.make("SubDCylinder 0,0,0 50 100", true, kPi3 * 2500 * 100, 0.02);
  b.make("SubDTruncatedCone 0,0,0 50 100 25", true, kPi3 * 100 / 3 * (2500 + 625 + 1250), 0.03);
  b.make("SubDCone 0,0,0 50 100", true, kPi3 * 2500 * 100 / 3, 0.05);
  b.make("SubDPlane 0,0,0 100,50,0", false);
  b.make("SubDBox 0,0,0 100,100,0 100 Crease=Yes", true, 1e6, 1e-5);
  const auto x = b.make("SubDBox 0,0,0 100,100,0 100 Crease=No XFaces=2 YFaces=2 ZFaces=2", true);
  b.run("SelSubD");
  CHECK(b.doc.selection().size() == 9);
  b.run("SelNone");
  b.run("SelOpenSubD");
  CHECK(b.doc.selection().size() == 1);
  b.run("SelNone");
  b.make("SubDDisplayToggle " + id(x) + " enter", true, 1e6, 1e-6);
  b.make("SubDDisplayToggle " + id(x) + " enter", true);
  b.run("ToNURBS " + id(x) + " enter");
  CHECK(!b.doc.get(x)->subd);
  CHECK(b.doc.get(x)->kind() == GeomKind::Solid);
}

TEST_CASE("SubD objects from curves, meshes and solids") {
  Checked b;
  const auto c1 = b.run("Circle 0,0,0 50"), c2 = b.run("Circle 0,0,100 50"), c3 = b.run("Circle 0,0,200 50");
  const std::string three = id(c1) + " " + id(c2) + " " + id(c3) + " enter";
  b.make("SubDLoft " + three + " Cap=Yes Across=8 Between=0 Closed=No accept", true, kPi3 * 2500 * 200, 0.02);
  b.make("SubDLoft " + three + " Cap=No Between=2", false);
  const auto rail = b.run("Line 0,0,0 0,0,300");
  b.make("SubDSweep1 " + id(rail) + " " + id(c1) + " enter Cap=Yes", true, kPi3 * 2500 * 300, 0.02);
  const auto r1 = b.run("Line 0,0,0 0,300,0"), r2 = b.run("Line 100,0,0 100,300,0"), arch = b.run("Polyline 0,0,0 50,0,40 100,0,0 enter");
  b.make("SubDSweep2 " + id(r1) + " " + id(r2) + " enter " + id(arch) + " enter Cap=No", false);
  const auto star = b.run("Polyline 0,0,0 200,0,0 200,200,0 enter"), post = b.run("Line 200,0,0 200,0,200");
  b.make("MultiPipe " + id(star) + " " + id(post) + " enter 10 Cap=Yes", true);
  const auto m = b.run("MeshBox 0,0,0 100,100,0 100 XFaces=2 YFaces=2 ZFaces=2");
  b.make("ToSubD " + id(m) + " enter Creases=Yes DeleteInput=No", true, 1e6, 1e-5);
  b.make("ToSubD " + id(m) + " enter Creases=No DeleteInput=No", true);
  const auto box = b.run("Box 0,0,0 100,100,0 100");
  b.make("ToSubD " + id(box) + " enter Creases=Yes Corners=Yes DeleteInput=No", true, 1e6, 0.002);
  const auto ball = b.run("Sphere 0,0,0 100");
  b.make("AutomaticSubDFromMesh " + id(ball) + " enter Faces=400 DeleteInput=No", true, 4.0 / 3 * kPi3 * 1e6, 0.01);
  const auto q = b.run("QuadRemesh " + id(ball) + " enter Faces=800 SubD=No DeleteInput=No");
  const auto qm = mesh::of(b.doc.get(q)->shape);
  REQUIRE(qm);
  CHECK(mesh::closed(*qm));
  CHECK(mesh::oriented(*qm));
  CHECK(std::all_of(qm->f.begin(), qm->f.end(), [](auto& f) { return f.quad(); }));
  CHECK(qm->f.size() > 500);
  CHECK(qm->f.size() < 1200);
  CHECK(mesh::volume(*qm) == doctest::Approx(4.0 / 3 * kPi3 * 1e6).epsilon(0.03));
  const auto cr = b.run("QuadRemesh " + id(box) + " enter Faces=600 SubD=No KeepEdges=Yes DeleteInput=No");
  CHECK(mesh::volume(*mesh::of(b.doc.get(cr)->shape)) == doctest::Approx(1e6).epsilon(1e-6));
  const auto flat = b.run("Plane 0,0,0 100,50,0");
  const auto s = b.make("ToSubD " + id(flat) + " enter Corners=Yes", false);
  CHECK(geom::area(b.doc.get(s)->shape) == doctest::Approx(5000).epsilon(1e-6));
  const auto cv = b.run("Ellipse 0,0,0 100 50");
  const double was = geom::length(b.doc.get(cv)->shape);
  b.run("MakeSubDFriendly " + id(cv) + " enter Points=16");
  CHECK(geom::length(b.doc.get(cv)->shape) == doctest::Approx(was).epsilon(0.002));
  b.run("SelNone");
  b.run("SelSubDFriendlyCrv");
  CHECK(b.doc.selection().size() == 1);
  b.run("SubDUnfriend " + id(cv) + " enter");
  b.run("SelNone");
  b.run("SelSubDFriendlyCrv");
  CHECK(b.doc.selection().empty());
  const auto ol = b.run("Curve 0,0,0 50,50,0 100,0,0 150,80,0 200,0,0 enter");
  const double wl = geom::length(b.doc.get(ol)->shape);
  b.run("MakeSubDFriendly " + id(ol) + " enter Points=8");
  CHECK(geom::length(b.doc.get(ol)->shape) == doctest::Approx(wl).epsilon(0.01));
}

TEST_CASE("Faces and edges of SubD objects are changed by command") {
  Checked b;
  auto fresh = [&] { return b.make("SubDBox 0,0,0 100,100,0 100 Crease=No XFaces=2 YFaces=2 ZFaces=2", true); };
  auto top = [](const Vec3& p) { return p.z > 85; };
  auto low = [](const Vec3& p) { return p.z < 15; };
  auto x = fresh();
  const double plain = geom::volume(b.doc.get(x)->shape);
  auto f = b.face(x, top);
  REQUIRE(f != "none");
  b.make("ExtrudeSubD " + f + " enter 50 Direction=Normal", true);
  CHECK(geom::volume(b.doc.get(x)->shape) > plain * 1.05);
  b.make("Undo", true);
  x = fresh();
  b.make("Inset " + b.face(x, top) + " enter 5 Faces=Each", true);
  b.make("SubDivide " + b.face(x, low) + " enter", true);
  x = fresh();
  b.make("SubDivide " + id(x) + " enter", true, plain, 1e-3);
  x = fresh();
  b.make("Crease " + b.edges(x, top) + "enter", true);
  CHECK(!b.cage(x).crease.empty());
  b.make("RemoveCrease " + id(x) + " enter", true, plain, 1e-6);
  b.make("SubDCrease " + b.edges(x, top) + "enter", true);
  x = fresh();
  b.make("Bevel " + b.edges(x, top) + "enter 5 Segments=2", true);
  x = fresh();
  b.make("SubDExpandEdges " + b.edges(x, top) + "enter 5", true);
  x = fresh();
  const std::string e1 = b.edges(x, [](const Vec3& p) { return p.z > 85; });
  const std::string one = e1.substr(0, e1.find(' '));
  b.make("InsertEdge " + one + " 0.3 Way=Ring BothSides=No", true);
  x = fresh();
  b.make("InsertEdge " + id(x) + one.substr(one.find('.')) + " 0.3 Way=Loop BothSides=Yes", true);
  x = fresh();
  b.make("Slide " + id(x) + one.substr(one.find('.')) + " enter 0.3", true);
  x = fresh();
  b.make("SubDSpinEdge " + id(x) + one.substr(one.find('.')) + " enter", true);
  // A way through from top to bottom.
  x = fresh();
  b.make("Bridge " + b.face(x, top) + " enter " + b.face(x, low) + " enter Segments=2 Crease=No", true);
  CHECK(int(b.cage(x).v.size()) - int(subd::Net(b.cage(x)).edges.size()) + int(b.cage(x).f.size()) == 0);
  // Join=No makes the tunnel alone and leaves the box as it was; Seam moves the pairing round.
  x = fresh();
  const auto faces = b.cage(x).f.size(), objects = b.doc.objectCount();
  b.run("Bridge " + b.face(x, top) + " enter " + b.face(x, low) + " enter Segments=2 Join=No Seam=1");
  CHECK(b.cage(x).f.size() == faces);
  CHECK(b.doc.objectCount() == objects + 1);
  x = fresh();
  b.make("DeleteFaces " + b.face(x, top) + " enter", false);
  b.make("Fill " + id(x) + " enter", true);
  b.make("OffsetSubD " + id(x) + " enter -5 Solid=Yes", true);
  x = fresh();
  const auto y = b.run("Copy " + id(x) + " enter 0,0,0 0,0,200 Vertical=No enter");
  b.make("Bridge " + b.face(x, top) + " enter " + b.face(y, [](const Vec3& p) { return p.z < 215; }) + " enter Segments=3", true);
  CHECK(b.doc.get(y) == nullptr);
  x = fresh();
  b.make("Reflect " + id(x) + " enter 100,0,0 100,100,0 0,50,0", true);
  CHECK(b.cage(x).mirror);
  const auto before = b.cage(x).f.size();
  // An inset on one side shows up on the other.
  b.make("Inset " + b.face(x, [](const Vec3& p) { return p.x < 30; }) + " enter 5 Faces=Each", true);
  CHECK(b.cage(x).f.size() == before + 8);
  b.make("RemoveSymmetry " + id(x) + " enter", true);
  CHECK(!b.cage(x).mirror);
  b.make("RepairSubD " + id(x) + " enter", true);
  x = fresh();
  b.make("InsertPoint " + id(x) + " 50,0,75 enter", true);
  // Two open boxes stitched at their rims.
  const auto p = b.make("SubDPlane 0,0,0 100,50,0 XFaces=2 YFaces=2", false), q = b.make("SubDPlane 110,0,0 210,50,0 XFaces=2 YFaces=2", false);
  auto rimAt = [](double lo, double hi) { return [lo, hi](const Vec3& v) { return v.x > lo && v.x < hi && std::abs(v.y - 25) < 20; }; };
  b.make("Stitch " + b.edges(p, rimAt(98, 101)) + "enter " + b.edges(q, rimAt(109, 112)) + "enter", false);
  CHECK(b.cage(p).f.size() == 8);
  // Meshes too.
  const auto m = b.run("MeshBox 0,0,0 100,100,0 100 XFaces=2 YFaces=2 ZFaces=2");
  b.run("Inset " + id(m) + ".f1 enter 5 Faces=Each");
  CHECK(mesh::of(b.doc.get(m)->shape)->f.size() == 28);
  CHECK(mesh::closed(*mesh::of(b.doc.get(m)->shape)));
  b.run("SubDivide " + id(m) + " enter");
  CHECK(mesh::volume(*mesh::of(b.doc.get(m)->shape)) == doctest::Approx(1e6));
}

TEST_CASE("SubD objects go through a Rhino file with their cages") {
  if (!io::has3dmSupport()) return;
  Checked b;
  const auto x = b.make("SubDBox 0,0,0 100,100,0 100 Crease=Yes XFaces=2 YFaces=2 ZFaces=2", true, 1e6, 1e-5);
  const auto y = b.make("SubDPlane 0,0,0 100,50,0 XFaces=3 YFaces=2", false);
  const std::string f = tempFile("subd.3dm");
  io::export3dm(b.doc, f, {});
  Document d;
  io::import3dm(d, f);
  REQUIRE(d.objectCount() == 2);
  for (auto id : d.objectIds()) {
    const auto o = d.get(id);
    REQUIRE(o->subd);
    const auto& w = b.cage(o->subd->cage.f.size() == 6 ? y : x);
    CHECK(o->subd->cage.f.size() == w.f.size());
    CHECK(o->subd->cage.crease.size() == w.crease.size());
    CHECK(o->subd->cage.corner.size() == (o->subd->cage.f.size() == 6 ? 4 : 8));
  }
  CHECK(geom::volume(d.get(d.objectIds()[0])->shape) + geom::volume(d.get(d.objectIds()[1])->shape) == doctest::Approx(1e6).epsilon(1e-5));
}

TEST_CASE("A crease can be partly sharp, and files keep how sharp") {
  Bench b;
  const auto x = b.run("SubDBox 0,0,0 100,100,0 100 Crease=No XFaces=2 YFaces=2 ZFaces=2");
  auto volume = [&] { return geom::volume(b.doc.get(x)->shape); };
  const double smooth = volume();
  std::vector<double> at;
  for (const char* p : {"25", "50", "80"}) {
    b.run("Crease " + id(x) + " enter Sharpness=" + p + " enter");
    at.push_back(volume());
    CHECK(misfit(b.cage(x)) < 0.5);
  }
  CHECK(smooth < at[0]);
  CHECK(at[0] < at[1]);
  CHECK(at[1] < at[2]);
  CHECK(subd::describe(b.cage(x)).find("soft crease") != std::string::npos);
  CHECK(sharpness(b.cage(x).crease, b.cage(x).crease.begin()->first) == doctest::Approx(3.2));
  b.run("Crease " + id(x) + " enter Sharpness=100 enter");
  CHECK(volume() > at[2]);
  CHECK(volume() == doctest::Approx(1e6).epsilon(1e-5));
  b.run("RemoveCrease " + id(x) + " enter");
  CHECK(volume() == doctest::Approx(smooth));
  // Some edges only, so soft and smooth meet at points.
  b.run("Crease " + id(x) + ".e1 " + id(x) + ".e2 " + id(x) + ".e3 enter Sharpness=40 enter");
  CHECK(b.cage(x).crease.size() == 3);
  CHECK(misfit(b.cage(x)) < 0.5);
  const auto kept = b.cage(x).crease;
  if (io::has3dmSupport()) {
    const std::string f = tempFile("soft.3dm");
    io::export3dm(b.doc, f, {});
    Document d;
    io::import3dm(d, f);
    REQUIRE(d.objectCount() == 1);
    const auto got = d.get(d.objectIds()[0])->subd->cage.crease;
    REQUIRE(got.size() == kept.size());
    for (auto& [k, h] : got) CHECK(h == doctest::Approx(1.6));
  }
  const std::string f = tempFile("soft.akr");
  io::saveAkr(b.doc, f);
  Document d;
  io::loadAkr(d, f);
  REQUIRE(d.objectCount() == 1);
  CHECK(d.get(d.objectIds()[0])->subd->cage.crease == kept);
}

TEST_CASE("Rows of edges and faces of SubD objects are picked, and edges melt away") {
  Checked b;
  const auto x = b.make("SubDBox 0,0,0 100,100,0 100 XFaces=4 YFaces=4 ZFaces=4", true);
  const auto o = b.doc.get(x);
  const auto& c = o->subd->cage;
  const subd::Net n(c);
  // An edge in the middle of a side.
  int at = -1;
  for (std::size_t e = 0; e < n.edges.size() && at < 0; ++e) {
    const Vec3 m = (c.v[std::size_t(n.edges[e][0])] + c.v[std::size_t(n.edges[e][1])]) * 0.5;
    if (std::abs(m.x - 50) < 1e-6 && std::abs(m.z - 37.5) < 1e-6 && m.y < 0.001) at = int(e);
  }
  REQUIRE(at >= 0);
  int k = 0;
  for (std::size_t i = 0; i < o->subd->edgeOf.size(); ++i)
    if (o->subd->edgeOf[i] == at) k = int(i) + 1;
  REQUIRE(k > 0);
  auto parts = [&](const std::string& cmd) {
    CommandSession s(b.doc, [](const std::string&) {});
    s.start(cmd);
    s.feedObjects({edgeRef(x, k)});
    s.finishWithDefaults();
    return s.takeParts();
  };
  CHECK(parts("SelEdgeLoop").size() == subd::edgeLoop(c, n, at).size());
  CHECK(parts("SelEdgeLoop").size() == 16);
  CHECK(parts("SelEdgeRing").size() == 16);
  const auto f = parts("SelFaceLoop");
  CHECK(f.size() == 16);
  CHECK(std::all_of(f.begin(), f.end(), [](ObjectId r) { return isFaceRef(r); }));
  const SubD d = subd::dissolved(c, {at});
  CHECK(d.f.size() == c.f.size() - 1);
  CHECK(subd::trouble(d).empty());
  CHECK(subd::closed(d));
  const auto& ring = n.vertexEdges[std::size_t(n.edges[std::size_t(at)][0])];
  const SubD p = subd::dissolved(c, {ring.begin(), ring.end()});
  CHECK(p.f.size() == c.f.size() - 3);
  CHECK(p.v.size() == c.v.size() - 1);
  CHECK(geom::volume(subd::form(p)->shape) == doctest::Approx(geom::volume(o->shape)).epsilon(0.05));
}

TEST_CASE("Radiate and RadiateFind keep a SubD the same all the way round") {
  Checked b;
  const auto x = b.run("SubDBox 0,0,0 100,100,0 50 Crease=No XFaces=4 YFaces=4 ZFaces=2");
  REQUIRE(x);
  auto spun = [](const SubD& s, Vec3 at, int n) {   // the worst distance from a turned point to the nearest one
    double worst = 0;
    for (auto& p : s.v) {
      const double a = 2 * 3.14159265358979 / n, c = std::cos(a), q = std::sin(a);
      const Vec3 d = p - at, t = at + Vec3{c * d.x - q * d.y, q * d.x + c * d.y, d.z};
      double best = 1e300;
      for (auto& o : s.v) best = std::min(best, (o - t).length());
      worst = std::max(worst, best);
    }
    return worst;
  };
  // Pull one corner out, then make all four the same.
  b.make("Radiate " + id(x) + " enter 50,50,0 100,50,0 4", true);
  CHECK(b.cage(x).turns == 4);
  CHECK(spun(b.cage(x), {50, 50, 0}, 4) < 1e-6);
  const auto before = b.cage(x).f.size();
  CHECK(before == 64);
  b.make("Inset " + b.face(x, [](const Vec3& p) { return p.z > 40 && p.x > 75 && p.y > 55 && p.y < 75; }) + " enter 3 Faces=Each", true);
  CHECK(b.cage(x).turns == 4);
  CHECK(b.cage(x).f.size() == before + 16);
  CHECK(spun(b.cage(x), {50, 50, 0}, 4) < 1e-6);
  // One point moved: its three partners follow.
  SubD s = b.cage(x);
  int k = 0;
  for (std::size_t i = 0; i < s.v.size(); ++i) if ((s.v[i] - s.v[std::size_t(k)]).dot({1, 1, 1}) > 0) k = int(i);
  const SubD m = subd::moved(s, {k}, [](const Vec3& p) { return p + Vec3{7, 3, 5}; });
  CHECK(spun(m, {50, 50, 0}, 4) < 1e-6);
  CHECK((m.v[std::size_t(k)] - s.v[std::size_t(k)]).length() > 5);
  // It goes along when the object is moved, and into the file.
  b.run("Move " + id(x) + " enter 0,0,0 300,0,0");
  CHECK(b.cage(x).around->origin.x == doctest::Approx(350));
  Document d;
  io::fromAkrString(d, io::toAkrString(b.doc));
  CHECK(d.get(x)->subd->cage.turns == 4);
  b.make("RemoveSymmetry " + id(x) + " enter", true);
  CHECK(b.cage(x).turns == 0);
  // A slice whose sides differ is refused, and the object stays.
  const auto y = b.run("SubDBox 0,0,0 100,60,0 50 Crease=No XFaces=3 YFaces=2 ZFaces=1");
  b.run("Radiate " + id(y) + " enter 50,30,0 100,30,0 4", false);
  CHECK(b.cage(y).turns == 0);

  // A ring of twelve found from two of its faces a quarter apart, though it is a little out of shape.
  std::vector<std::vector<Vec3>> rings;
  for (int i = 0; i < 12; ++i) {
    std::vector<Vec3> r;
    for (int j = 0; j < 6; ++j) {
      const double a = i * 3.14159265358979 / 6, c = j * 3.14159265358979 / 3, w = 60 + 15 * std::cos(c) + (i == 2 ? 0.5 : 0);
      r.push_back({w * std::cos(a), w * std::sin(a), 15 * std::sin(c)});
    }
    rings.push_back(r);
  }
  const SubD ring = subd::sweepRings(rings, true, true, false);
  REQUIRE(ring.f.size() == 72);
  auto near = [&](double deg) {
    const double a = deg * 3.14159265358979 / 180;
    const Vec3 at{std::cos(a) * 75, std::sin(a) * 75, 7};
    int best = 0;
    double far = 1e300;
    for (std::size_t i = 0; i < ring.f.size(); ++i) {
      Vec3 c;
      for (int v : ring.f[i]) c += ring.v[std::size_t(v)] / double(ring.f[i].size());
      if ((c - at).length() < far) far = (c - at).length(), best = int(i);
    }
    return best;
  };
  const SubD r = subd::foundAround(ring, near(15), near(105));
  CHECK(r.turns == 4);
  CHECK(std::abs(r.around->normal().z) == doctest::Approx(1).epsilon(1e-3));
  CHECK(subd::foundAround(ring, near(15), near(45)).turns == 12);
}

TEST_CASE("Slide can go a given distance") {
  SubD s;
  for (double y : {0.0, 10.0})
    for (double x : {0.0, 10.0, 30.0}) s.v.push_back({x, y, 0});
  s.f = {{0, 1, 4, 3}, {1, 2, 5, 4}};
  const int middle = subd::Net(s).edge(1, 4);
  const SubD out = subd::slid(s, {middle}, 0.5, 4);
  CHECK(std::abs(out.v[1].x - 10) == doctest::Approx(4));
  CHECK(std::abs(out.v[4].x - 10) == doctest::Approx(4));
}
