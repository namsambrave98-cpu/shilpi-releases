// NURBS fidelity: degree, weights, knots, periodic curves, rational surfaces, trimmed and
// joined breps survive .3dm and Akriti files exactly.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_SphericalSurface.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <cmath>
#include <doctest.h>
#include "test_tmp.hpp"

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;

ObjectId addShape(Document& d, const TopoDS_Shape& s) {
  Object o;
  o.shape = s;
  return d.add(o);
}

Handle(Geom_BSplineCurve) bsplineOf(const TopoDS_Shape& s) {
  TopExp_Explorer e(s, TopAbs_EDGE);
  if (!e.More()) return nullptr;
  double a, b;
  Handle(Geom_Curve) c = BRep_Tool::Curve(TopoDS::Edge(e.Current()), a, b);
  return Handle(Geom_BSplineCurve)::DownCast(c);
}

double maxGap(const TopoDS_Shape& s1, const TopoDS_Shape& s2) {
  BRepAdaptor_Curve a(TopoDS::Edge(TopExp_Explorer(s1, TopAbs_EDGE).Current()));
  BRepAdaptor_Curve b(TopoDS::Edge(TopExp_Explorer(s2, TopAbs_EDGE).Current()));
  double g = 0;
  for (int i = 0; i <= 100; ++i) {
    double ta = a.FirstParameter() + (a.LastParameter() - a.FirstParameter()) * i / 100;
    double tb = b.FirstParameter() + (b.LastParameter() - b.FirstParameter()) * i / 100;
    g = std::max(g, a.Value(ta).Distance(b.Value(tb)));
  }
  return g;
}

// Write `d` to a .3dm file and read it back.
Document through3dm(const Document& d, const std::string& name) {
  std::string p = std::string(AKRITI_TEST_TMP) + "/" + name + ".3dm";
  io::exportFile(d, p);
  Document e;
  io::importFile(e, p);
  return e;
}

// Accurate integration: the default one can be a tenth of a percent off on rational surfaces.
double volume(const TopoDS_Shape& s) {
  GProp_GProps g;
  BRepGProp::VolumeProperties(s, g, 1e-9);
  return g.Mass();
}
double area(const TopoDS_Shape& s) {
  GProp_GProps g;
  BRepGProp::SurfaceProperties(s, g, 1e-9);
  return g.Mass();
}
int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  int n = 0;
  for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n;
  return n;
}
}  // namespace

TEST_CASE("NURBS curves keep degree, weights and knots through .3dm") {
  if (!io::has3dmSupport()) return;
  Document d;
  // A rational degree-2 circle.
  Handle(Geom_Circle) circ = new Geom_Circle(gp_Ax2(gp_Pnt(5, 6, 7), gp_Dir(0, 0, 1)), 40);
  Handle(Geom_BSplineCurve) rc = GeomConvert::CurveToBSplineCurve(circ);
  auto c1 = addShape(d, BRepBuilderAPI_MakeEdge(rc).Edge());
  // Degree 5 with a double interior knot (a kink-free but less smooth join).
  TColgp_Array1OfPnt poles(1, 8);
  for (int i = 1; i <= 8; ++i) poles(i) = gp_Pnt(i * 10.0, std::sin(i) * 20, std::cos(i * 0.7) * 5);
  TColStd_Array1OfReal knots(1, 3);
  TColStd_Array1OfInteger mults(1, 3);
  knots(1) = 0, knots(2) = 0.4, knots(3) = 2.5;
  mults(1) = 6, mults(2) = 2, mults(3) = 6;
  Handle(Geom_BSplineCurve) c5 = new Geom_BSplineCurve(poles, knots, mults, 5);
  auto c2 = addShape(d, BRepBuilderAPI_MakeEdge(c5).Edge());

  Document e = through3dm(d, "curves");
  REQUIRE(e.objectCount() == 2);
  auto ids = e.objectIds();
  auto r1 = bsplineOf(e.get(ids[0])->shape), r2 = bsplineOf(e.get(ids[1])->shape);
  REQUIRE(!r1.IsNull());
  REQUIRE(!r2.IsNull());
  CHECK(r1->Degree() == 2);
  CHECK(r1->IsRational());
  CHECK(r1->NbPoles() == rc->NbPoles());
  for (int i = 1; i <= rc->NbPoles(); ++i) CHECK(r1->Weight(i) == doctest::Approx(rc->Weight(i)));
  CHECK(maxGap(d.get(c1)->shape, e.get(ids[0])->shape) < 1e-9);
  CHECK(r2->Degree() == 5);
  CHECK(r2->NbPoles() == 8);
  CHECK(r2->NbKnots() == 3);
  CHECK(r2->Multiplicity(2) == 2);
  CHECK(r2->Knot(2) == doctest::Approx(0.4));
  CHECK(maxGap(d.get(c2)->shape, e.get(ids[1])->shape) < 1e-9);
}

TEST_CASE("Periodic curves stay periodic through .3dm and " AK_APP_NAME " files") {
  Handle(TColgp_HArray1OfPnt) pts = new TColgp_HArray1OfPnt(1, 6);
  for (int i = 1; i <= 6; ++i) pts->SetValue(i, gp_Pnt(30 * std::cos(i), 20 * std::sin(i), i % 2 ? 3 : -3));
  GeomAPI_Interpolate in(pts, true, 1e-9);
  in.Perform();
  Handle(Geom_BSplineCurve) per = in.Curve();
  REQUIRE(per->IsPeriodic());
  Document d;
  auto id = addShape(d, BRepBuilderAPI_MakeEdge(per).Edge());
  Document a;
  io::fromAkrString(a, io::toAkrString(d));
  auto ra = bsplineOf(a.get(id)->shape);
  REQUIRE(!ra.IsNull());
  CHECK(ra->IsPeriodic());
  if (!io::has3dmSupport()) return;
  Document e = through3dm(d, "periodic");
  auto r = bsplineOf(e.get(e.objectIds()[0])->shape);
  REQUIRE(!r.IsNull());
  CHECK(r->IsPeriodic());
  CHECK(r->NbPoles() == per->NbPoles());
  CHECK(r->Degree() == per->Degree());
  CHECK(maxGap(d.get(id)->shape, e.get(e.objectIds()[0])->shape) < 1e-8);
}

TEST_CASE("Rational surfaces, trimmed faces and joined solids through .3dm") {
  if (!io::has3dmSupport()) return;
  Document d;
  // A rational NURBS sphere patch.
  Handle(Geom_SphericalSurface) sph = new Geom_SphericalSurface(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), 25);
  Handle(Geom_BSplineSurface) bs = GeomConvert::SurfaceToBSplineSurface(sph);
  auto s1 = addShape(d, BRepBuilderAPI_MakeFace(bs, 1e-7).Face());
  // A flat surface with a round hole, a box and a sphere solid.
  CommandSession::runLine(d, "Rectangle 100,0 160,50");
  CommandSession::runLine(d, "Circle 130,25 10");
  auto planar = CommandSession::runLine(d, "PlanarSrf #2 #3 enter")[0];
  auto box = CommandSession::runLine(d, "Box 200,0,0 240,30,20 20")[0];
  auto ball = CommandSession::runLine(d, "Sphere 300,0,0 15")[0];
  CommandSession::runLine(d, "FilletEdge #" + std::to_string(box) + " enter 3");
  Document e = through3dm(d, "breps");
  // Match objects by their place.
  auto find = [&](const Document& doc, double x) -> ObjectPtr {
    for (auto i : doc.objectIds()) {
      auto o = doc.get(i);
      if (o->kind() == GeomKind::Curve) continue;
      BBox b = geom::boundingBox(o->shape);
      if (b.min.x <= x && b.max.x >= x) return o;
    }
    return nullptr;
  };
  auto sphereSrf = find(e, 0), flat = find(e, 101), solidBox = find(e, 220), solidBall = find(e, 300);
  REQUIRE(sphereSrf);
  REQUIRE(flat);
  REQUIRE(solidBox);
  REQUIRE(solidBall);
  CHECK(area(sphereSrf->shape) == doctest::Approx(4 * kPi * 25 * 25).epsilon(1e-6));
  CHECK(area(d.get(s1)->shape) == doctest::Approx(4 * kPi * 25 * 25).epsilon(1e-6));
  CHECK(area(flat->shape) == doctest::Approx(60 * 50 - kPi * 100).epsilon(1e-6));
  CHECK(count(flat->shape, TopAbs_WIRE) == 2);
  CHECK(solidBox->kind() == GeomKind::Solid);
  CHECK(volume(solidBox->shape) == doctest::Approx(volume(d.get(box)->shape)).epsilon(1e-6));
  CHECK(count(solidBox->shape, TopAbs_FACE) == count(d.get(box)->shape, TopAbs_FACE));
  CHECK(BRepCheck_Analyzer(solidBox->shape).IsValid());
  CHECK(solidBall->kind() == GeomKind::Solid);
  CHECK(volume(solidBall->shape) == doctest::Approx(4.0 / 3 * kPi * 15 * 15 * 15).epsilon(1e-6));
  CHECK(BRepCheck_Analyzer(solidBall->shape).IsValid());
}

TEST_CASE("NURBS edit commands keep the curve exact") {
  Document d;
  // A degree-3 curve through five points.
  auto crv = CommandSession::runLine(d, "Curve 0,0 10,10 20,0 30,10 40,0 enter")[0];
  auto before = bsplineOf(d.get(crv)->shape);
  REQUIRE(!before.IsNull());
  const int poles = before->NbPoles();
  TopoDS_Shape orig = d.get(crv)->shape;

  SUBCASE("InsertControlPoint adds one point and leaves the others where they are") {
    CommandSession::runLine(d, "InsertControlPoint #" + std::to_string(crv) + " 15,5");
    auto after = bsplineOf(d.get(crv)->shape);
    REQUIRE(after->NbPoles() == poles + 1);
    int kept = 0;
    for (int i = 1; i <= poles; ++i)
      for (int j = 1; j <= poles + 1; ++j) kept += before->Pole(i).Distance(after->Pole(j)) < 1e-12;
    CHECK(kept == poles);
  }
  SUBCASE("InsertKink puts a full knot and keeps the shape") {
    CommandSession::runLine(d, "InsertKink #" + std::to_string(crv) + " 20,0");
    auto after = bsplineOf(d.get(crv)->shape);
    int full = 0;
    for (int i = 2; i < after->NbKnots(); ++i) full += after->Multiplicity(i) == after->Degree();
    CHECK(full == 1);
    CHECK(maxGap(orig, d.get(crv)->shape) < 1e-9);
  }
  SUBCASE("Weight makes the curve rational and pulls it towards that point") {
    Vec3 p = ak::Vec3{before->Pole(3).X(), before->Pole(3).Y(), before->Pole(3).Z()};
    char buf[96];
    std::snprintf(buf, sizeof buf, "Weight #%d %g,%g,%g 5", int(crv), p.x, p.y, p.z);
    CommandSession::runLine(d, buf);
    auto after = bsplineOf(d.get(crv)->shape);
    CHECK(after->IsRational());
    CHECK(after->Weight(3) == doctest::Approx(5));
    // Survives a .3dm round trip.
    std::string path = AKRITI_TEST_TMP + "/weight.3dm";
    io::export3dm(d, path, {});
    Document back;
    io::import3dm(back, path);
    Handle(Geom_BSplineCurve) r;
    for (auto id : back.objectIds())
      if (back.get(id)->kind() == GeomKind::Curve) r = bsplineOf(back.get(id)->shape);
    REQUIRE(!r.IsNull());
    CHECK(r->IsRational());
    double w = 0;
    for (int i = 1; i <= r->NbPoles(); ++i) w = std::max(w, r->Weight(i) / r->Weight(1));
    CHECK(w == doctest::Approx(5));
  }
  SUBCASE("RemoveControlPoint takes one out") {
    CommandSession::runLine(d, "InsertControlPoint #" + std::to_string(crv) + " 15,5");
    auto p = bsplineOf(d.get(crv)->shape)->Pole(3);
    char buf[96];
    std::snprintf(buf, sizeof buf, "RemoveControlPoint #%d %g,%g,%g", int(crv), p.X(), p.Y(), p.Z());
    CommandSession::runLine(d, buf);
    CHECK(bsplineOf(d.get(crv)->shape)->NbPoles() == poles);
  }
  SUBCASE("Smooth keeps the ends and evens the middle") {
    CommandSession::runLine(d, "Smooth #" + std::to_string(crv) + " enter 1 5");
    auto after = bsplineOf(d.get(crv)->shape);
    CHECK(after->Pole(1).Distance(before->Pole(1)) < 1e-12);
    CHECK(after->Pole(poles).Distance(before->Pole(poles)) < 1e-12);
    double spread0 = 0, spread1 = 0;
    for (int i = 1; i <= poles; ++i) spread0 = std::max(spread0, std::abs(before->Pole(i).Y() - 5)), spread1 = std::max(spread1, std::abs(after->Pole(i).Y() - 5));
    CHECK(spread1 <= spread0);
  }
  SUBCASE("Check and List describe it") {
    std::vector<std::string> out;
    CommandSession::runLine(d, "List #" + std::to_string(crv) + " enter", Plane::worldXY(), [&](const std::string& s) { out.push_back(s); });
    CommandSession::runLine(d, "Check #" + std::to_string(crv) + " enter", Plane::worldXY(), [&](const std::string& s) { out.push_back(s); });
    std::string all;
    for (auto& s : out) all += s + "\n";
    CHECK(all.find("degree 3") != std::string::npos);
    CHECK(all.find("non-rational") != std::string::npos);
    CHECK(all.find("valid") != std::string::npos);
  }
}

TEST_CASE("Check and List on solids, SetPt") {
  Document d;
  auto box = CommandSession::runLine(d, "Box 0,0,0 10,10,0 10")[0];
  std::vector<std::string> out;
  auto sink = [&](const std::string& s) { out.push_back(s); };
  CommandSession::runLine(d, "Check #" + std::to_string(box) + " enter", Plane::worldXY(), sink);
  CommandSession::runLine(d, "List #" + std::to_string(box) + " enter", Plane::worldXY(), sink);
  std::string all;
  for (auto& s : out) all += s + "\n";
  CHECK(all.find("solid: valid") != std::string::npos);
  CHECK(all.find("0 naked edges") != std::string::npos);
  CHECK(all.find("plane") != std::string::npos);
  auto b0 = geom::boundingBox(d.get(box)->shape);
  CommandSession::runLine(d, "SetPt #" + std::to_string(box) + " enter X=Yes Z=No 100,0,0");
  auto b = geom::boundingBox(d.get(box)->shape);
  CHECK(b.center().x == doctest::Approx(100));
  CHECK(b.center().y == doctest::Approx(b0.center().y));
  CHECK(b.center().z == doctest::Approx(b0.center().z));
  d.selectOnly({});
  CommandSession::runLine(d, "SelBadObjects");
  CHECK(d.selection().empty());
}
