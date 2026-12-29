// Surface commands that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/tessellate.hpp>
#include <BRepTools.hxx>
#include <akriti/units.hpp>

#include <doctest.h>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <filesystem>

#include <string>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string ref(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("Surface commands show what they would make before the last answer, without making it") {
  Document d;
  auto c = run(d, "Circle 0,0 10")[0];
  auto path = run(d, "Line 0,0,0 0,0,50")[0];
  d.clearSelection();
  CommandSession s(d);
  auto shown = [&](const std::string& cmd, const std::vector<std::string>& answers, std::optional<Vec3> cursor) {
    d.clearSelection();
    s.start(cmd);
    for (auto& a : answers) s.feedText(a);
    const std::size_t before = d.objectCount();
    auto p = s.preview(cursor);
    CHECK(d.objectCount() == before);
    s.cancel();
    return p && !p->shapes.empty();
  };
  CHECK(shown("ExtrudeCrvToPoint", {ref(c), "enter"}, Vec3{0, 0, 20}));
  CHECK(shown("ExtrudeCrvTapered", {ref(c), "enter"}, std::nullopt));
  CHECK(shown("Ribbon", {ref(c)}, std::nullopt));
  CHECK(shown("Spiral", {"0,0,0", "0,0,50", "10", "20"}, std::nullopt));
  CHECK(shown("Catenary", {"0,0,0", "100,0,0"}, std::nullopt));
  (void)path;
}

TEST_CASE("Commands that change objects show the change before the last answer") {
  Document d;
  auto rect = run(d, "Rectangle 0,0 20,10")[0];
  auto box = run(d, "Box 40,0 60,20 20")[0];
  auto mesh = run(d, "MeshBox 80,0 90,10 10 XFaces=1 YFaces=1 ZFaces=1")[0];
  CommandSession s(d);
  auto shown = [&](const std::string& line, std::optional<Vec3> cursor) {
    d.clearSelection();
    s.start(line);
    const auto before = d.objectCount();
    const auto shape = d.get(rect)->shape;
    auto p = s.preview(cursor);
    CHECK(d.objectCount() == before);
    CHECK(d.get(rect)->shape.IsEqual(shape));
    s.cancel();
    return p && !p->shapes.empty();
  };
  CHECK(shown("FilletCorners " + ref(rect) + " enter", std::nullopt));
  CHECK(shown("Shell " + ref(box) + ".f1 enter", std::nullopt));
  CHECK(shown("OffsetMesh " + ref(mesh) + " enter", std::nullopt));
  CHECK(shown("MoveEdge " + ref(box) + ".e1 40,0", Vec3{35, -5, 0}));
}

TEST_CASE("Loft and Sweep1 can keep the seams and directions as drawn") {
  Document d;
  auto a = run(d, "Line 0,0,0 10,0,0")[0];
  auto b = run(d, "Line 10,10,0 0,10,0")[0];  // drawn the other way
  auto area = [&](const std::string& line) {
    d.clearSelection();
    return geom::area(d.get(run(d, line)[0])->shape);
  };
  const std::string both = ref(a) + " " + ref(b);
  const double flat = area("Loft " + both + " enter");
  CHECK(flat == doctest::Approx(100).epsilon(0.001));
  CHECK(area("Loft " + both + " enter Seams=AsDrawn") < 90);   // twisted, as the curves run
  CHECK(area("Loft " + both + " enter Seams=AsDrawn FlipCurve=2") == doctest::Approx(100).epsilon(0.001));
  CHECK_THROWS(run(d, "Loft " + both + " enter FlipCurve=3"));
}

TEST_CASE("ExtendSrf, RebuildUV, WireCut, ExtractIsocurve and Section options") {
  Document d;
  auto plane = run(d, "Rectangle 0,0 10,10")[0];
  d.clearSelection();
  auto srfId = run(d, "PlanarSrf " + ref(plane) + " enter")[0];
  auto n = d.objectCount();
  auto part = run(d, "ExtendSrf 10,5 5 Merge=No");
  REQUIRE(d.objectCount() == n + 1);
  CHECK(geom::area(d.get(part.back())->shape) == doctest::Approx(50).epsilon(0.001));
  CHECK(geom::area(d.get(srfId)->shape) == doctest::Approx(100).epsilon(0.001));
  d.remove(part.back());
  run(d, "ExtendSrf 10,5 5 Type=Line");
  CHECK(geom::area(d.get(srfId)->shape) == doctest::Approx(150).epsilon(0.001));

  n = d.objectCount();
  d.clearSelection();
  run(d, "RebuildUV " + ref(srfId) + " enter 4 4 3 DeleteInput=No");
  CHECK(d.objectCount() == n + 1);

  auto box = run(d, "Box 40,0 60,20 20")[0];
  auto wire = run(d, "Line 50,-5 50,25")[0];
  n = d.objectCount();
  d.clearSelection();
  run(d, "WireCut " + ref(wire) + " " + ref(box) + " enter CPlaneNormal Yes DeleteInput=No");
  CHECK(d.objectCount() == n + 2);
  CHECK(std::abs(geom::volume(d.get(box)->shape)) == doctest::Approx(8000).epsilon(0.001));

  n = d.objectCount();
  run(d, "ExtractIsocurve " + ref(srfId) + " 5,5 Both ExtractAll=Yes");
  CHECK(d.objectCount() > n);

  auto block = run(d, "Box 80,0 120,20 20")[0];
  d.clearSelection();
  auto cut = run(d, "Section " + ref(block) + " enter 70,10 100,10 ExtendSection=No");
  REQUIRE(!cut.empty());
  double right = 0;
  for (auto id : cut) right = std::max(right, geom::boundingBox(d.get(id)->shape).max.x);
  CHECK(right == doctest::Approx(100).epsilon(0.001));
}

TEST_CASE("The first press of an option that starts at No turns it on") {
  Document d;
  auto r = run(d, "Rectangle 0,0 10,10")[0];
  d.clearSelection();
  auto face = run(d, "PlanarSrf " + ref(r) + " enter")[0];
  CommandSession s(d);
  d.clearSelection();
  s.start("ExtractIsocurve");
  s.feedText(ref(face));
  s.feedText("5,5");
  REQUIRE(!s.options().empty());
  s.pressOption("ExtractAll");
  for (auto& o : s.options())
    if (o.name == "ExtractAll") CHECK(o.value == "Yes");
}

TEST_CASE("ArcBlend ratio and join; FilletSrf without trimming") {
  Document d;
  auto a = run(d, "Line 0,0 10,0")[0];
  auto b = run(d, "Line 20,10 30,10")[0];
  d.clearSelection();
  auto even = run(d, "ArcBlend " + ref(a) + " " + ref(b));
  auto middle = [&](ObjectId id) {
    // The vertex where the two arcs meet, which is neither end.
    for (TopExp_Explorer v(d.get(id)->shape, TopAbs_VERTEX); v.More(); v.Next()) {
      const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
      if (std::abs(p.X() - 10) > 1e-6 && std::abs(p.X() - 20) > 1e-6) return double(p.X());
    }
    return 0.0;
  };
  CHECK(middle(even[0]) == doctest::Approx(15));
  d.clearSelection();
  auto uneven = run(d, "ArcBlend " + ref(a) + " " + ref(b) + " Ratio=2");
  CHECK(middle(uneven[0]) > 15.5);
  d.remove(even[0]);
  d.remove(uneven[0]);
  const auto n = d.objectCount();
  d.clearSelection();
  run(d, "ArcBlend " + ref(a) + " " + ref(b) + " Join=Yes Ratio=1");
  CHECK(d.objectCount() == n - 1);
}

TEST_CASE("Split a surface along its isocurves") {
  Document d;
  auto r = run(d, "Rectangle 0,0 10,20")[0];
  d.clearSelection();
  auto face = run(d, "PlanarSrf " + ref(r) + " enter")[0];
  const auto n = d.objectCount();
  d.clearSelection();
  auto pieces = run(d, "Split " + ref(face) + " enter Isocurve 4,10 Direction=Both Shrink=Yes enter");
  CHECK(d.objectCount() == n + 3);
  double all = 0;
  for (auto id : pieces) all += geom::area(d.get(id)->shape);
  CHECK(all == doctest::Approx(200).epsilon(0.001));
}

TEST_CASE("BlendCrv takes a continuity for each end, up to G3") {
  Document d;
  auto a = run(d, "Circle 0,0 10")[0];
  d.clearSelection();
  auto arc = run(d, "Arc 0,0 10,0 0,10")[0];
  d.remove(a);
  auto other = run(d, "Line 0,30 -20,30")[0];
  auto blend = [&](const std::string& options) {
    d.clearSelection();
    const auto id = run(d, "BlendCrv " + ref(arc) + " " + ref(other) + " " + options)[0];
    const TopoDS_Edge e = TopoDS::Edge(TopExp_Explorer(d.get(id)->shape, TopAbs_EDGE).Current());
    BRepAdaptor_Curve c(e);
    gp_Pnt p;
    gp_Vec d1, d2;
    c.D2(c.FirstParameter(), p, d1, d2);
    const double k = d1.Crossed(d2).Magnitude() / std::pow(d1.Magnitude(), 3);
    const int degree = c.Degree();
    d.remove(id);
    return std::pair<double, int>{k, degree};
  };
  CHECK(blend("Curvature 1").first == doctest::Approx(0.1).epsilon(0.001));
  CHECK(blend("G3 1").first == doctest::Approx(0.1).epsilon(0.001));
  CHECK(blend("G3 1").second == 7);
  CHECK(blend("Position 1").second == 1);
  CHECK(blend("Curvature 1 SecondEnd=Position").second == 3);

  // G3 at the arc's end: the third derivative by length is the circle's, straight back along the tangent.
  d.clearSelection();
  const auto id = run(d, "BlendCrv " + ref(arc) + " " + ref(other) + " G3 1")[0];
  BRepAdaptor_Curve c(TopoDS::Edge(TopExp_Explorer(d.get(id)->shape, TopAbs_EDGE).Current()));
  for (double u : {c.FirstParameter(), c.LastParameter()}) {
    gp_Pnt p;
    gp_Vec d1, d2, d3;
    c.D3(u, p, d1, d2, d3);
    const double v = d1.Magnitude();
    const gp_Vec t = d1 / v, k = (d2 - t * d2.Dot(t)) / (v * v);
    const double dv = d2.Dot(t), ddv = d3.Dot(t) + (d2.Dot(d2) - dv * dv) / v;
    const gp_Vec j = (d3 - k * (3 * v * dv) - t * ddv) / (v * v * v);
    const bool onArc = k.Magnitude() > 0.05;
    CHECK(j.Magnitude() == doctest::Approx(onArc ? 0.01 : 0.0).epsilon(0.001));
  }
}

TEST_CASE("UnrollSrf keeps the faces of a box or a capped cylinder joined, without overlaps") {
  Document d;
  auto box = run(d, "Box 0,0 10,20 30")[0];
  d.clearSelection();
  auto flat = run(d, "UnrollSrf " + ref(box) + " enter");
  double area = 0;
  int faces = 0;
  for (auto id : flat) {
    area += geom::area(d.get(id)->shape);
    CHECK(geom::boundingBox(d.get(id)->shape).size().z < 1e-6);
    for (TopExp_Explorer f(d.get(id)->shape, TopAbs_FACE); f.More(); f.Next()) ++faces;
  }
  CHECK(flat.size() == 1);
  CHECK(faces == 6);
  CHECK(area == doctest::Approx(2 * (10 * 20 + 10 * 30 + 20 * 30)).epsilon(0.001));
  // Joined: the outline is one net, so fewer edges than six loose rectangles.
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(d.get(flat[0])->shape, TopAbs_EDGE, edges);
  CHECK(edges.Extent() == 19);
  d.clearSelection();
  CHECK(run(d, "UnrollSrf " + ref(box) + " enter Explode=Yes").size() == 6);
  auto tube = run(d, "Cylinder 50,0 5 20")[0];
  d.clearSelection();
  double round = 0;
  for (auto id : run(d, "UnrollSrf " + ref(tube) + " enter Explode=No")) round += geom::area(d.get(id)->shape);
  CHECK(round == doctest::Approx(2 * 3.14159265 * 5 * 25).epsilon(0.001));
}

TEST_CASE("Sweep1 of a section that stands off the rail, with no open ends to cap, does not crash") {
  Document d;
  auto rail = run(d, "Arc 0,0,0 10,0,10 20,0,0")[0];  // centre, start, end: most of a turn about 0,0,0
  auto section = run(d, "Circle 0,0,0 1")[0];         // at the centre of the arc
  d.clearSelection();
  CHECK(run(d, "Sweep1 " + ref(rail) + " " + ref(section) + " enter Yes").size() == 1);
}

TEST_CASE("Extend can grow an arc to a point, or add the new piece as its own curve") {
  auto length = [](const Document& d, ObjectId id) {
    GProp_GProps g;
    BRepGProp::LinearProperties(d.get(id)->shape, g);
    return g.Mass();
  };
  Document d;
  auto line = run(d, "Line 0,0 10,0")[0];
  d.clearSelection();
  run(d, "Extend 10,0 Type=Arc 15,5");  // leaves along the line, a quarter circle of radius 5
  CHECK(length(d, line) == doctest::Approx(10 + 2.5 * 3.14159265).epsilon(1e-6));
  auto other = run(d, "Line 0,20 10,20")[0];
  d.clearSelection();
  run(d, "Extend 0,20 Join=No 4");
  CHECK(length(d, other) == doctest::Approx(10));
  REQUIRE(d.objectCount() == 3);
  CHECK(length(d, d.objectIds().back()) == doctest::Approx(4));
}

TEST_CASE("ExtrudeCrvTapered leans the walls of an open curve") {
  Document d;
  auto line = run(d, "Line 0,0 10,0")[0];
  d.clearSelection();
  auto wall = run(d, "ExtrudeCrvTapered " + ref(line) + " enter 10 10")[0];
  const double lean = 10 * std::tan(10 * 3.14159265358979 / 180);
  CHECK(geom::area(d.get(wall)->shape) == doctest::Approx(10 * std::hypot(10.0, lean)).epsilon(1e-6));
  const double y0 = geom::boundingBox(d.get(wall)->shape).center().y;
  d.clearSelection();
  auto other = run(d, "ExtrudeCrvTapered " + ref(line) + " enter 10 10 FlipAngle=Yes")[0];
  CHECK(geom::boundingBox(d.get(other)->shape).center().y == doctest::Approx(-y0).epsilon(1e-6));
}

TEST_CASE("Dir turns a surface's directions round") {
  Document d;
  auto rect = run(d, "Rectangle 0,0 20,10")[0];
  d.clearSelection();
  auto s = run(d, "PlanarSrf " + ref(rect) + " enter")[0];
  auto up = [&] {
    BRepAdaptor_Surface a(TopoDS::Face(TopExp_Explorer(d.get(s)->shape, TopAbs_FACE).Current()));
    gp_Pnt p;
    gp_Vec u, v;
    a.D1((a.FirstUParameter() + a.LastUParameter()) / 2, (a.FirstVParameter() + a.LastVParameter()) / 2, p, u, v);
    gp_Vec n = u.Crossed(v);
    if (TopExp_Explorer(d.get(s)->shape, TopAbs_FACE).Current().Orientation() == TopAbs_REVERSED) n.Reverse();
    return n.Z() > 0;
  };
  const bool was = up();
  d.clearSelection();
  run(d, "Dir " + ref(s) + " enter No ReverseU=Yes");
  CHECK(up() != was);
  CHECK(geom::area(d.get(s)->shape) == doctest::Approx(200));
  d.clearSelection();
  run(d, "Dir " + ref(s) + " enter No SwapUV=Yes");
  CHECK(up() == was);
}

TEST_CASE("Inserting a file made in another unit keeps its real size") {
  const std::string file = (std::filesystem::temp_directory_path() / "design-studio-unit-part.akr").string();
  {
    Document part;  // millimetres
    run(part, "Box 0,0 1000,500 200");
    io::exportFile(part, file);
  }
  Document d;
  units::change(d, LengthUnit::Metre, false);
  run(d, "Insert \"" + file + "\" 0,0 As=Objects");
  REQUIRE(d.objectCount() == 1);
  const BBox b = geom::boundingBox(d.get(d.objectIds()[0])->shape);
  CHECK(b.size().x == doctest::Approx(1).epsilon(1e-6));
  CHECK(b.size().y == doctest::Approx(0.5).epsilon(1e-6));
  std::filesystem::remove(file);
}

TEST_CASE("SplitFace can cut a face along its own lines") {
  Document d;
  auto box = run(d, "Box 0,0 10,10 10")[0];
  auto faces = [&] {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(box)->shape, TopAbs_FACE, m);
    return m.Extent();
  };
  int top = 0;
  {
    int i = 1;
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(box)->shape, TopAbs_FACE, m);
    for (; i <= m.Extent(); ++i)
      if (geom::boundingBox(m(i)).min.z > 9) top = i;
  }
  REQUIRE(top > 0);
  d.clearSelection();
  run(d, "SplitFace " + ref(box) + ".f" + std::to_string(top) + " Isocurve 3,5,10 enter");
  CHECK(faces() == 7);
  CHECK(geom::volume(d.get(box)->shape) == doctest::Approx(1000));
  CHECK(BRepCheck_Analyzer(d.get(box)->shape).IsValid());
}

TEST_CASE("Flow takes its base and target as lines given by points") {
  Document d;
  auto box = run(d, "Box 0,0 1,1 1")[0];
  d.clearSelection();
  run(d, "Flow " + ref(box) + " enter Line 0,0 10,0 0,5 0,15 Copy=No enter");
  REQUIRE(d.objectCount() == 1);
  const BBox b = geom::boundingBox(d.get(d.objectIds()[0])->shape);
  // Along the line turns from x to y, starting at (0,5).
  CHECK(b.min.y == doctest::Approx(5).epsilon(1e-6));
  CHECK(b.max.y == doctest::Approx(6).epsilon(1e-6));
  CHECK(b.min.x == doctest::Approx(-1).epsilon(1e-6));
  CHECK(geom::volume(d.get(d.objectIds()[0])->shape) == doctest::Approx(1));
}

TEST_CASE("Insert takes its scale from a picked point") {
  Document d;
  auto box = run(d, "Box 0,0 1,1 1")[0];
  d.clearSelection();
  run(d, "Block " + ref(box) + " enter 0,0,0 Part");
  d.clearSelection();
  run(d, "Insert Part PickScale=Yes 20,0 23,0");
  double largest = 0;
  for (auto id : d.objectIds()) largest = std::max(largest, geom::boundingBox(d.get(id)->shape).size().x);
  CHECK(largest == doctest::Approx(3).epsilon(1e-6));
}

TEST_CASE("PushPull can go along a picked direction") {
  Document d;
  auto box = run(d, "Box 0,0 10,10 10")[0];
  int top = 0;
  {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(d.get(box)->shape, TopAbs_FACE, m);
    for (int i = 1; i <= m.Extent(); ++i)
      if (geom::boundingBox(m(i)).min.z > 9) top = i;
  }
  REQUIRE(top > 0);
  d.clearSelection();
  run(d, "PushPull " + ref(box) + ".f" + std::to_string(top) + " Direction=Yes 0,0,0 1,0,1 10");
  REQUIRE(d.objectCount() == 1);
  const auto shape = d.get(d.objectIds()[0])->shape;
  const double rise = 10 / std::sqrt(2.0);
  CHECK(geom::volume(shape) == doctest::Approx(1000 + 100 * rise).epsilon(1e-6));
  CHECK(geom::boundingBox(shape).max.x == doctest::Approx(10 + rise).epsilon(1e-6));
  CHECK(BRepCheck_Analyzer(shape).IsValid());
}

TEST_CASE("UnrollSrf with Labels numbers each edge and its flat copy alike") {
  Document d;
  auto box = run(d, "Box 0,0 10,10 10")[0];
  d.clearSelection();
  run(d, "UnrollSrf " + ref(box) + " enter Labels=Yes enter");
  std::map<std::string, std::vector<Vec3>> dots;
  for (auto id : d.objectIds())
    if (auto o = d.get(id); o->annotation && o->annotation->kind == "Dot") dots[o->annotation->text].push_back(o->annotation->points[0]);
  CHECK(dots.size() == 12);   // the twelve edges of a box
  for (auto& [number, at] : dots) {
    int model = 0, flat = 0;
    for (auto& p : at) (p.x > 15 ? flat : model) += 1;
    CHECK(model == 1);
    CHECK(flat >= 1);
    CHECK(flat <= 2);   // twice where the flat piece was cut along that edge
  }
}

TEST_CASE("Sweep1 can come to a point at the end of the rail") {
  Document d;
  auto rail = run(d, "Line 0,0,0 0,0,10")[0];
  auto circle = run(d, "Circle 0,0,0 3")[0];
  d.clearSelection();
  auto made = run(d, "Sweep1 " + ref(rail) + " " + ref(circle) + " enter Point=Yes 0,0,10 enter");
  REQUIRE(made.size() == 1);
  const auto shape = d.get(made[0])->shape;
  CHECK(geom::volume(shape) == doctest::Approx(M_PI * 9 * 10 / 3).epsilon(1e-3));
  CHECK(geom::boundingBox(shape).max.z == doctest::Approx(10).epsilon(1e-6));
  CHECK(BRepCheck_Analyzer(shape).IsValid());
}

TEST_CASE("WireCut with a line through two points keeps the picked piece") {
  Document d;
  auto box = run(d, "Box 0,0 10,10 5")[0];
  d.clearSelection();
  run(d, "WireCut Line 7,-1 7,11 " + ref(box) + " enter CurveNormal Pick 9,5,2");
  REQUIRE(d.objectCount() == 1);
  const auto shape = d.get(d.objectIds()[0])->shape;
  CHECK(geom::volume(shape) == doctest::Approx(150).epsilon(1e-6));
  CHECK(geom::boundingBox(shape).min.x == doctest::Approx(7).epsilon(1e-6));
}

TEST_CASE("ChamferSrf takes a second distance for the second surface") {
  Document e;
  auto f = run(e, "Plane -50,0 50,100")[0];
  auto w = run(e, "SrfPt 0,0,-50 0,100,-50 0,100,50 0,0,50")[0];
  auto out = run(e, "ChamferSrf 30,50,0 0,50,30 5 SecondDistance=10");
  REQUIRE(out.size() == 1);
  CHECK(geom::boundingBox(e.get(f)->shape, true).min.x == doctest::Approx(5).epsilon(0.01));
  CHECK(geom::boundingBox(e.get(w)->shape, true).min.z == doctest::Approx(10).epsilon(0.01));
  CHECK(geom::area(e.get(out[0])->shape) == doctest::Approx(100 * std::sqrt(125.0)).epsilon(0.01));
}

TEST_CASE("Patch can leave a surface edge tangent to its face") {
  double flat = 0, tangent = 0;
  for (bool smooth : {false, true}) {
    Document d;
    auto cone = run(d, "TruncatedCone 0,0,0 10 10 5")[0];
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(d.get(cone)->shape, TopAbs_FACE, faces);
    TopoDS_Shape side;
    for (int i = 1; i <= faces.Extent(); ++i)
      if (BRepAdaptor_Surface(TopoDS::Face(faces(i))).GetType() == GeomAbs_Cone) side = faces(i);
    REQUIRE(!side.IsNull());
    Object o = *d.get(cone);
    o.shape = side, o.names = {};
    d.replace(cone, o);
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(side, TopAbs_EDGE, edges);
    int top = 0;
    for (int i = 1; i <= edges.Extent(); ++i)
      if (const BBox b = geom::boundingBox(edges(i), true); b.min.z > 9 && b.size().x > 9) top = i;
    REQUIRE(top > 0);
    d.clearSelection();
    auto made = run(d, "Patch " + ref(cone) + ".e" + std::to_string(top) + " enter " + (smooth ? "Tangent=Yes " : "") + "10 Yes");
    REQUIRE(made.size() == 1);
    (smooth ? tangent : flat) = geom::boundingBox(d.get(made[0])->shape, true).max.z;
  }
  CHECK(flat == doctest::Approx(10).epsilon(1e-3));
  CHECK(tangent > 10.5);
}

TEST_CASE("Trim can cut with a line drawn there and then") {
  Document d;
  auto a = run(d, "Line 0,0 10,0")[0];
  auto b = run(d, "Line 0,5 10,5")[0];
  d.clearSelection();
  run(d, "Trim Line 4,-2 4,8 8,0 8,5 enter");
  CHECK(d.objectCount() == 2);
  double total = 0;
  for (auto id : d.objectIds()) total += geom::length(d.get(id)->shape);
  CHECK(total == doctest::Approx(8));
  (void)a, (void)b;
}

TEST_CASE("Insert lets you say what happens when the block's name is taken") {
  const auto dir = std::filesystem::temp_directory_path();
  const std::string file = (dir / "clash-part.akr").string();
  auto save = [&](double size) {
    Document part;
    run(part, "Box 0,0 " + std::to_string(size) + "," + std::to_string(size) + " 1");
    io::exportFile(part, file);
  };
  Document d;
  save(2);
  run(d, "Insert \"" + file + "\" 0,0");
  save(5);
  run(d, "Insert \"" + file + "\" IfNameTaken=Keep 10,0");
  CHECK(d.state().blocks.size() == 1);
  run(d, "Insert \"" + file + "\" IfNameTaken=Replace 20,0");
  CHECK(d.state().blocks.size() == 1);
  double widest = 0;
  for (auto id : d.objectIds()) widest = std::max(widest, geom::boundingBox(d.get(id)->shape).size().x);
  CHECK(widest == doctest::Approx(5));
  save(7);
  run(d, "Insert \"" + file + "\" 30,0");   // the choice is not kept: Rename again
  run(d, "Insert \"" + file + "\" 40,0");
  CHECK(d.state().blocks.size() == 3);
  std::filesystem::remove(file);
}

TEST_CASE("FlowAlongSrf takes a flat base drawn by two corners") {
  Document d;
  auto box = run(d, "Box 1,1 2,2 1")[0];
  auto to = run(d, "Plane 20,0 30,10")[0];
  d.clearSelection();
  run(d, "FlowAlongSrf " + ref(box) + " enter Plane=Yes 0,0 10,10 " + ref(to) + " enter");
  REQUIRE(d.objectCount() == 2);   // the box went across; the plane stays
  const BBox b = geom::boundingBox(d.get(box) ? d.get(box)->shape : d.get(d.objectIds().back())->shape);
  CHECK(b.size().x == doctest::Approx(1).epsilon(1e-3));
  CHECK(b.min.x == doctest::Approx(21).epsilon(1e-3));
  CHECK(b.min.y == doctest::Approx(1).epsilon(1e-3));
}

TEST_CASE("FilletSrf can join the result, and FlowAlongSrf can keep heights upright") {
  Document e;
  run(e, "Plane -50,0 50,100");
  run(e, "SrfPt 0,0,-50 0,100,-50 0,100,50 0,0,50");
  run(e, "FilletSrf 30,50,0 0,50,30 5 Join=Yes");
  REQUIRE(e.objectCount() == 1);
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(e.get(e.objectIds()[0])->shape, TopAbs_FACE, faces);
  CHECK(faces.Extent() == 3);

  Document d;
  auto pin = run(d, "Line 5,5,0 5,5,2")[0];
  auto base = run(d, "Plane 0,0 10,10")[0];
  auto slope = run(d, "SrfPt 20,0,0 30,0,10 30,10,10 20,10,0")[0];
  d.clearSelection();
  run(d, "FlowAlongSrf " + ref(pin) + " enter " + ref(base) + " " + ref(slope) + " ConstrainNormal=Yes Copy=No enter");
  const BBox b = geom::boundingBox(d.get(pin)->shape, true);
  CHECK(b.size().x == doctest::Approx(0).epsilon(1e-3));
  CHECK(b.size().z == doctest::Approx(2).epsilon(1e-3));
}

TEST_CASE("Display quality: jagged, normal, smooth and custom, for the file or one object") {
  Document d;
  auto ball = run(d, "Sphere 0,0,0 10")[0];
  auto triangles = [&](const std::string& quality) {
    const auto s = d.get(ball)->shape;
    BRepTools::Clean(s);
    return tessellate(s, displayQuality(quality)).triangleCount();
  };
  const auto jagged = triangles("Jagged"), normal = triangles("Normal"), smooth = triangles("Smooth");
  CHECK(jagged * 2 < normal);
  CHECK(normal * 3 < smooth);
  CHECK(triangles("Custom 40 5") < normal);
  CHECK(triangles("") == normal);   // nothing chosen draws as before

  run(d, "DisplayQuality Smooth");
  CHECK(d.state().notes.at("displayquality") == "Smooth");
  run(d, "DisplayQuality Custom Angle=5 Distance=0.02");
  CHECK(d.state().notes.at("displayquality") == "Custom 5 0.02");
  d.clearSelection();
  run(d, "ObjectDisplayQuality " + ref(ball) + " enter Jagged");
  CHECK(d.get(ball)->displayQuality == "Jagged");

  for (const char* ext : {"akr", "3dm"}) {
    const std::string file = (std::filesystem::temp_directory_path() / ("quality." + std::string(ext))).string();
    io::exportFile(d, file);
    Document back;
    io::importFile(back, file);
    REQUIRE(back.objectCount() == 1);
    CHECK(back.get(back.objectIds()[0])->displayQuality == "Jagged");
    std::filesystem::remove(file);
    if (std::string(ext) == "akr") CHECK(back.state().notes.at("displayquality") == "Custom 5 0.02");
  }
  d.clearSelection();
  run(d, "ObjectDisplayQuality " + ref(ball) + " enter File");
  CHECK(d.get(ball)->displayQuality.empty());
}

TEST_CASE("Loft can blend into the surface whose edge it starts from") {
  // A sloped surface, and a loft from its top edge to a line further on.
  double angle[2] = {0, 0};
  int k = 0;
  for (const char* match : {"", "Match=Tangency "}) {
    Document d;
    auto slope = run(d, "SrfPt 0,0,0 10,0,0 10,10,5 0,10,5")[0];
    auto line = run(d, "Line 0,20,5 10,20,5")[0];
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(d.get(slope)->shape, TopAbs_EDGE, edges);
    int top = 0;
    for (int i = 1; i <= edges.Extent(); ++i)
      if (const BBox b = geom::boundingBox(edges(i), true); b.min.y > 9.9) top = i;
    REQUIRE(top > 0);
    d.clearSelection();
    auto made = run(d, "Loft " + ref(slope) + ".e" + std::to_string(top) + " " + ref(line) + " enter " + match + "enter");
    REQUIRE(made.size() == 1);
    TopExp_Explorer f(d.get(made[0])->shape, TopAbs_FACE);
    BRepAdaptor_Surface s(TopoDS::Face(f.Current()));
    // The normal of the loft where it starts, against that of the slope.
    double best = 1e300;
    gp_Vec normal;
    for (int i = 0; i <= 1; ++i)
      for (int j = 0; j <= 1; ++j) {
        const double u = i ? s.LastUParameter() : s.FirstUParameter(), v = j ? s.LastVParameter() : s.FirstVParameter();
        gp_Pnt p;
        gp_Vec du, dv;
        s.D1(u, v, p, du, dv);
        if (const double away = std::abs(p.Y() - 10); away < best) best = away, normal = du.Crossed(dv);
      }
    const double c = std::abs(normal.Dot(gp_Vec(0, -5, 10))) / (normal.Magnitude() * std::sqrt(125.0));
    angle[k++] = std::acos(std::min(1.0, c)) * 180 / M_PI;
  }
  CHECK(angle[0] > 20);    // position only: a crease
  CHECK(angle[1] < 0.1);   // tangent
}

TEST_CASE("Sweep2 and NetworkSrf can blend into a surface at their edge") {
  for (const std::string cmd : {"Sweep2", "NetworkSrf"}) {
    CAPTURE(cmd);
    Document d;
    auto slope = run(d, "SrfPt 0,0,0 10,0,0 10,10,5 0,10,5")[0];
    auto far = run(d, "Line 0,20,5 10,20,5")[0];
    auto left = run(d, "Line 0,10,5 0,20,5")[0];
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(d.get(slope)->shape, TopAbs_EDGE, edges);
    int top = 0;
    for (int i = 1; i <= edges.Extent(); ++i)
      if (const BBox b = geom::boundingBox(edges(i), true); b.min.y > 9.9) top = i;
    REQUIRE(top > 0);
    const std::string edge = ref(slope) + ".e" + std::to_string(top);
    std::vector<ObjectId> made;
    d.clearSelection();
    if (cmd == "Sweep2") {
      made = run(d, "Sweep2 " + edge + " " + ref(far) + " " + ref(left) + " enter Match=Tangency enter");
    } else {
      auto right = run(d, "Line 10,10,5 10,20,5")[0];
      d.clearSelection();
      made = run(d, "NetworkSrf " + edge + " " + ref(far) + " " + ref(left) + " " + ref(right) + " Match=Tangency enter");
    }
    REQUIRE(made.size() == 1);
    TopExp_Explorer f(d.get(made[0])->shape, TopAbs_FACE);
    int checked = 0;
    for (TopExp_Explorer e(f.Current(), TopAbs_EDGE); e.More(); e.Next())
      if (const BBox b = geom::boundingBox(e.Current(), true); b.max.y < 10.01) {
        const auto k = nurbs::edgeContinuity(e.Current(), f.Current(), edges(top), TopExp_Explorer(d.get(slope)->shape, TopAbs_FACE).Current());
        CHECK(k.distance < 0.001);
        CHECK(k.angle < 0.1);
        ++checked;
      }
    CHECK(checked == 1);
  }
}

TEST_CASE("UnrollSrf lays curves and points on the surface flat with it") {
  Document d;
  CommandSession::runLine(d, "Circle 0,0,0 10");
  CommandSession::runLine(d, "ExtrudeCrv #1 enter 20 Solid=No");
  const ObjectId wall = d.objectIds().back();
  CommandSession::runLine(d, "Circle 0,0,10 10");
  const ObjectId ring = d.objectIds().back();
  CommandSession::runLine(d, "Point 0,10,5");
  const ObjectId dot = d.objectIds().back();
  CommandSession::runLine(d, "Line 100,0,0 110,0,0");
  const ObjectId away = d.objectIds().back();
  const auto n = "#" + std::to_string(wall);
  std::string said;
  const auto made = CommandSession::runLine(d, "UnrollSrf Curves=Yes " + n + " enter #" + std::to_string(ring) + " #" + std::to_string(dot) + " #" + std::to_string(away) + " enter",
                                            Plane::worldXY(), [&](const std::string& s) { said += s + "\n"; });
  double length = 0;
  int points = 0;
  for (auto id : made) {
    const auto o = d.get(id);
    if (o->kind() == GeomKind::Curve) {
      length += geom::length(o->shape);
      CHECK(geom::boundingBox(o->shape).size().z < 1e-6);
    }
    points += o->kind() == GeomKind::Point;
  }
  CHECK(length == doctest::Approx(2 * 3.14159265358979323846 * 10).epsilon(1e-3));
  CHECK(points == 1);
  CHECK(said.find("stayed behind") != std::string::npos);
}

TEST_CASE("Patch starts from a surface and takes more samples") {
  Document d;
  CommandSession::runLine(d, "Circle 0,0,0 10");
  CommandSession::runLine(d, "SrfPt -10,-10,2 10,-10,2 10,10,2 -10,10,2");
  const auto made = CommandSession::runLine(d, "Patch #1 enter 10 Yes StartingSurface=Yes Samples=30 #2");
  REQUIRE(made.size() == 1);
  CHECK(geom::area(d.get(made.at(0))->shape) == doctest::Approx(3.14159265358979 * 100).epsilon(1e-2));
}
