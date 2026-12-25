// Five faults that lost work without saying so: bent bodies, faces of polysurfaces, capping,
// CurveBoolean's DeleteInput=Used, and what a mesh looks like after an edit.
#include <akriti/commands.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/surfaces.hpp>

#include <doctest.h>

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom_BezierSurface.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

#include <cmath>
#include <map>
#include <set>

using namespace ak;

namespace {
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum what) {
  TopTools_IndexedMapOfShape m;
  TopExp::MapShapes(s, what, m);
  return m.Extent();
}
TopoDS_Shape cube(double x, double size = 10) { return BRepPrimAPI_MakeBox(gp_Pnt(x, 0, 0), size, size, size).Shape(); }
TopoDS_Shape both(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  BRep_Builder bb;
  TopoDS_Compound c;
  bb.MakeCompound(c);
  bb.Add(c, a), bb.Add(c, b);
  return c;
}
TopoDS_Face quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
  BRepBuilderAPI_MakePolygon p;
  for (auto& q : {a, b, c, d}) p.Add(gp_Pnt(q.x, q.y, q.z));
  p.Close();
  return BRepBuilderAPI_MakeFace(p.Wire(), true).Face();
}
TopoDS_Shape sewn(const std::vector<TopoDS_Shape>& faces) {
  BRepBuilderAPI_Sewing s(1e-4);
  for (auto& f : faces) s.Add(f);
  s.Perform();
  return s.SewedShape();
}
ObjectId put(Document& d, const TopoDS_Shape& s) {
  Object o;
  o.shape = s;
  o.names = nameFresh(s, "test");
  return d.add(o);
}
std::vector<ObjectId> run(Document& d, const std::string& line) {
  d.clearSelection();
  return CommandSession::runLine(d, line);
}
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
}  // namespace

TEST_CASE("Bending keeps every body of an object, and a hollow solid its cavity") {
  const srf::Warp shift = [](const Vec3& p) { return p + Vec3{0, 0, 5}; };
  const TopoDS_Shape two = srf::deform(both(cube(0), cube(30)), shift);
  CHECK(count(two, TopAbs_SOLID) == 2);
  CHECK(count(two, TopAbs_FACE) == 12);
  CHECK(geom::volume(two) == doctest::Approx(2000));

  Document d;
  run(d, "Box 0,0 30,30 30");
  auto inner = BRepPrimAPI_MakeBox(gp_Pnt(10, 10, 10), 10, 10, 10).Shape();
  const ObjectId cutter = put(d, inner);
  run(d, "BooleanDifference #1 enter " + ref(cutter) + " enter Yes");
  REQUIRE(d.objectCount() == 1);
  const TopoDS_Shape hollow = d.get(d.objectIds()[0])->shape;
  REQUIRE(count(hollow, TopAbs_SHELL) == 2);
  const TopoDS_Shape bent = srf::deform(hollow, shift);
  CHECK(count(bent, TopAbs_SHELL) == 2);
  CHECK(count(bent, TopAbs_SOLID) == 1);
  CHECK(geom::volume(bent) == doctest::Approx(27000 - 1000));
  CHECK(BRepCheck_Analyzer(bent).IsValid());
  const TopoDS_Shape twisted = srf::deform(hollow, srf::twistWarp({15, 15, 0}, {15, 15, 30}, 30, false));
  CHECK(count(twisted, TopAbs_SHELL) == 2);
  CHECK(geom::volume(twisted) == doctest::Approx(26000).epsilon(0.02));
}

TEST_CASE("ShrinkTrimmedSrfToEdge keeps every face of a polysurface") {
  Document d;
  run(d, "Box 0,0 10,10 10");
  const ObjectId id = d.objectIds()[0];
  run(d, "ShrinkTrimmedSrfToEdge " + ref(id) + " enter");
  CHECK(count(d.get(id)->shape, TopAbs_FACE) == 6);
  CHECK(count(d.get(id)->shape, TopAbs_EDGE) == 12);
  CHECK(geom::volume(d.get(id)->shape) == doctest::Approx(1000));
  CHECK(BRepCheck_Analyzer(d.get(id)->shape).IsValid());
}

TEST_CASE("ConnectSrf changes the clicked face of a polysurface and keeps the others") {
  const TopoDS_Shape a = sewn({quad({0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}),
                               quad({10, 0, 0}, {20, 0, 0}, {20, 10, 0}, {10, 10, 0})});
  const TopoDS_Shape b = quad({25, 0, 2}, {25, 10, 2}, {25, 10, 8}, {25, 0, 8});
  TopoDS_Shape bOut;
  const TopoDS_Shape aOut = srf::connectSrf(a, {20, 5, 0}, b, {25, 5, 2}, bOut);
  CHECK(count(aOut, TopAbs_FACE) == 2);
  CHECK(geom::area(aOut) == doctest::Approx(250));
  CHECK(geom::area(bOut) == doctest::Approx(80));
}

TEST_CASE("SetSurfaceTangent works on the face of the picked edge and keeps the others") {
  auto sheet = [](double x) {
    TColgp_Array2OfPnt p(1, 3, 1, 3);
    for (int i = 1; i <= 3; ++i)
      for (int j = 1; j <= 3; ++j) p.SetValue(i, j, gp_Pnt(x + 5 * (i - 1), 5 * (j - 1), 0));
    return BRepBuilderAPI_MakeFace(Handle(Geom_Surface)(new Geom_BezierSurface(p)), 1e-7).Face();
  };
  const TopoDS_Shape two = sewn({sheet(0), sheet(10)});
  auto edgeAt = [&](double x) {
    for (TopExp_Explorer e(two, TopAbs_EDGE); e.More(); e.Next())
      if (std::abs(geom::centroid(e.Current()).x - x) < 1e-6) return e.Current();
    return TopoDS_Shape();
  };
  // The far edge of the second face: that face changes, and the first one is left alone.
  const TopoDS_Shape out = srf::setSurfaceTangent(two, edgeAt(20), {1, 0, 1});
  CHECK(count(out, TopAbs_FACE) == 2);
  CHECK(srf::openEdges(out) == srf::openEdges(two));
  CHECK(geom::boundingBox(out, true).size().z > 0.5);  // the face now leaves its edge tilted
  int flat = 0;
  for (TopExp_Explorer f(out, TopAbs_FACE); f.More(); f.Next()) flat += geom::boundingBox(f.Current(), true).size().z < 1e-6;
  CHECK(flat == 1);
  CHECK_THROWS_AS(srf::setSurfaceTangent(two, edgeAt(10), {1, 0, 1}), GeometryError);
}

TEST_CASE("Cap keeps every body of an object") {
  auto open = [](double x) {
    BRep_Builder b;
    TopoDS_Compound c;
    b.MakeCompound(c);
    int n = 0;
    for (TopExp_Explorer f(cube(x), TopAbs_FACE); f.More(); f.Next())
      if (++n < 6) b.Add(c, f.Current());
    std::vector<TopoDS_Shape> faces;
    for (TopExp_Explorer f(c, TopAbs_FACE); f.More(); f.Next()) faces.push_back(f.Current());
    return sewn(faces);
  };
  for (const TopoDS_Shape& in : {both(open(0), open(30)), both(cube(30), open(0))}) {
    Document d;
    const ObjectId id = put(d, in);
    run(d, "Cap " + ref(id) + " enter");
    const TopoDS_Shape out = d.get(id)->shape;
    CHECK(count(out, TopAbs_SOLID) == 2);
    CHECK(count(out, TopAbs_FACE) == 12);
    CHECK(geom::volume(out) == doctest::Approx(2000));
  }
}

TEST_CASE("CurveBoolean DeleteInput=Used takes only the stretches that became the outline") {
  Document d;
  run(d, "Rectangle 0,0 10,10");
  run(d, "Line -5,5 15,5");
  const auto made = run(d, "CurveBoolean all enter DeleteInput=Used 5,2 enter");
  REQUIRE(made.size() >= 1);
  double outline = 0, rest = 0;
  const std::set<ObjectId> result(made.begin(), made.end());
  int others = 0;
  for (auto id : d.objectIds()) {
    const double l = geom::length(d.get(id)->shape);
    if (result.count(id)) outline += l;
    else rest += l, ++others;
  }
  CHECK(outline == doctest::Approx(30));
  CHECK(rest == doctest::Approx(20 + 10));  // the upper half of the rectangle and both ends of the line
  CHECK(others == 3);
}

namespace {
// A flat mesh of 3 x 3 squares whose picture coordinates and colours follow from where a point is.
Mesh painted() {
  Mesh m;
  for (int j = 0; j <= 3; ++j)
    for (int i = 0; i <= 3; ++i) {
      m.v.push_back({10.0 * i, 10.0 * j, 0});
      m.uv.push_back({i / 3.0, j / 3.0});
      m.color.push_back(Color{std::uint8_t(30 * i), std::uint8_t(30 * j), 0, 255});
    }
  for (int j = 0; j < 3; ++j)
    for (int i = 0; i < 3; ++i) {
      const int a = j * 4 + i;
      m.f.push_back({a, a + 1, a + 5, a + 4});
    }
  return m;
}
int places(const Mesh& m) { return mesh::Topology(m).count(); }
}  // namespace

TEST_CASE("Mesh edits keep texture coordinates and colours") {
  for (const char* line : {"Inset #1.f5 enter 2 Faces=Each", "InsertEdge #1.e1 0.5 Way=Ring BothSides=No"}) {
    CAPTURE(line);
    Document d;
    const ObjectId id = put(d, mesh::toShape(painted()));
    REQUIRE(id == 1);
    run(d, line);
    const auto m = mesh::of(d.get(id)->shape);
    REQUIRE(m->f.size() > 9);
    REQUIRE(m->uv.size() == m->v.size());
    REQUIRE(m->color.size() == m->v.size());
    for (std::size_t i = 0; i < m->v.size(); ++i) {
      CHECK(m->uv[i][0] == doctest::Approx(m->v[i].x / 30));
      CHECK(m->uv[i][1] == doctest::Approx(m->v[i].y / 30));
      CHECK(int(m->color[i].r) == doctest::Approx(m->v[i].x * 3).epsilon(0.03));
    }
  }
}

TEST_CASE("Mesh edits keep crisp edges") {
  // A box whose sides share no vertices: all twelve of its edges are sharp.
  const Mesh box = mesh::unwelded(mesh::box(Plane::worldXY(), 30, 30, 30, 1, 1, 1), 1);
  REQUIRE(box.v.size() == 24);
  REQUIRE(places(box) == 8);
  Document d;
  const ObjectId id = put(d, mesh::toShape(box));
  run(d, "Inset #" + std::to_string(id) + ".f1 enter 5 Faces=Each");
  const auto m = mesh::of(d.get(id)->shape);
  CHECK(m->f.size() == 10);
  CHECK(places(*m) == 12);
  // The eight box corners stay split three ways; the four new points inside the face are smooth.
  CHECK(m->v.size() == 28);
}

TEST_CASE("draft CURVEBOOLEAN DeleteInput=Used keeps the rest of each curve") {
  using namespace ak::draft;
  MemDb db;
  std::string log;
  Session s{db, [&](const std::string& m) { log += m + "\n"; }};
  s.pickRadius = 0.2;
  for (const char* line : {"RECTANG 0,0 10,10", "LINE -5,5 15,5 ;", "CURVEBOOLEAN ALL ; DeleteInput Used 5,2 ;"}) {
    s.script(line);
    INFO(line << "\n" << log);
    REQUIRE(!s.busy());
  }
  double total = 0;
  for (Id i : db.order()) total += length(*db.get(i));
  INFO(log);
  CHECK(total == doctest::Approx(30 + 20 + 10));
}

TEST_CASE("Every mesh edit of the list leaves a painted mesh painted") {
  const Mesh cube = [] {
    Mesh m = mesh::unwelded(mesh::box(Plane::worldXY(), 30, 30, 30, 2, 2, 2), 1);
    for (auto& p : m.v) m.uv.push_back({p.x / 30, p.y / 30}), m.color.push_back(Color{10, 200, 30, 255});
    return m;
  }();
  int ran = 0;
  for (const std::string& line : std::vector<std::string>{
           "Inset #1.f1 enter 2 Faces=Each", "ExtrudeSubD #1.f1 enter 4", "Bevel #1.e1 enter 2", "Slide #1.e1 enter 0.3",
           "InsertEdge #1.e1 0.5 Way=Loop BothSides=No", "SubDivide #1 enter", "DeleteFaces #1.f1 enter"}) {
    CAPTURE(line);
    Document d;
    REQUIRE(put(d, mesh::toShape(cube)) == 1);
    try {
      run(d, line);
    } catch (const GeometryError& e) {
      MESSAGE(line << ": " << e.what());
      continue;
    }
    ++ran;
    const auto m = mesh::of(d.get(1)->shape);
    CHECK(m->uv.size() == m->v.size());
    REQUIRE(m->color.size() == m->v.size());
    for (auto& c : m->color) CHECK(c == Color{10, 200, 30, 255});
    CHECK(int(m->v.size()) > places(*m));  // still split along its sharp edges
    if (line.rfind("DeleteFaces", 0) == 0) continue;
    // Fill closes an opening and keeps the paint.
    Mesh holed = mesh::withoutFaces(*m, {0});
    Document e;
    REQUIRE(put(e, mesh::toShape(holed)) == 1);
    run(e, "Fill #1 enter");
    const auto f = mesh::of(e.get(1)->shape);
    CHECK(f->uv.size() == f->v.size());
    CHECK(f->color.size() == f->v.size());
  }
  CHECK(ran == 7);
}

TEST_CASE("Taper keeps a text's data with its picture, and a clicked radius counts from the axis") {
  Document d;
  run(d, "Box 0,0 10,10 10");
  const ObjectId id = d.objectIds()[0];
  CommandSession k(d);
  k.start("Taper " + ref(id) + " enter 0,0,0 0,0,10");
  // 4 from the axis, though 4.7 from the end of the axis; then 2 from the axis.
  k.feedPoint({4, 0, 7.5});
  k.feedPoint({2, 0, 3});
  k.enter();
  CHECK(geom::boundingBox(d.get(id)->shape, true).max.x == doctest::Approx(10));
  CHECK(geom::volume(d.get(id)->shape) < 1000);
}

TEST_CASE("Array in Fill mode keeps filling the extent when the number changes at the end") {
  Document d;
  run(d, "Box 0,0 1,1 1");
  CommandSession k(d);
  k.start("ArrayLinear #1 enter 3 0,0,0 Mode=Fill 10,0,0");
  REQUIRE(k.setOption("Number", "6"));
  k.enter();
  double far = 0;
  for (auto i : d.objectIds()) far = std::max(far, geom::boundingBox(d.get(i)->shape, true).max.x);
  CHECK(d.objectCount() == 6);
  CHECK(far == doctest::Approx(11));
}

TEST_CASE("MoveUVN takes a curve") {
  Document d;
  run(d, "Line 0,0 10,0");
  const ObjectId id = d.objectIds()[0];
  run(d, "MoveUVN " + ref(id) + " 10,0 enter 0 0 3");
  CHECK(geom::boundingBox(d.get(id)->shape, true).size().length() > 10.1);
}

TEST_CASE("ArrayPolar keeps the typed step, and a rectangular Fill keeps its box, when the number changes") {
  Document d;
  run(d, "Box 10,0 11,1 1");
  CommandSession k(d);
  k.start("ArrayPolar #1 enter 0,0,0 3 StepAngle 30");
  REQUIRE(k.setOption("Items", "5"));
  k.enter();
  REQUIRE(d.objectCount() == 5);
  double left = 1e9;
  for (auto i : d.objectIds()) left = std::min(left, geom::centroid(d.get(i)->shape).x);
  CHECK(left == doctest::Approx(10.5 * std::cos(2.0943951) - 0.5 * std::sin(2.0943951)));  // the fifth is at 120 degrees

  Document r;
  run(r, "Box 0,0 1,1 1");
  CommandSession a(r);
  a.start("Array #1 enter 3 1 1 Mode=Fill 10 0 0");
  REQUIRE(a.setOption("XNumber", "4"));
  a.enter();
  CHECK(r.objectCount() == 4);
  double far = 0;
  for (auto i : r.objectIds()) far = std::max(far, geom::boundingBox(r.get(i)->shape, true).max.x);
  CHECK(far == doctest::Approx(10));
}

TEST_CASE("Two clicks at an angle prompt give an angle, not a distance") {
  Document d;
  run(d, "Box 10,0 12,2 2");
  CommandSession k(d);
  k.start("SoftTransform #1 enter Rotate 0,0,0 100000");
  k.feedPoint({250, 0, 0});
  k.feedPoint({0, 250, 0});
  CHECK(geom::centroid(d.get(1)->shape).y == doctest::Approx(11).epsilon(0.01));
  CHECK(geom::centroid(d.get(1)->shape).x == doctest::Approx(-1).epsilon(0.05));
}
