// Solid commands that the handover list marked High.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <TopAbs.hxx>
#include <TopExp_Explorer.hxx>

#include <string>

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;
ObjectId one(Document& d, const std::string& l) {
  d.clearSelection();
  return CommandSession::runLine(d, l).at(0);
}
double volume(Document& d, const std::string& l) { return geom::volume(d.get(one(d, l))->shape); }
Vec3 size(Document& d, const std::string& l) { return geom::boundingBox(d.get(one(d, l))->shape, true).size(); }
}  // namespace

TEST_CASE("Box: Enter for the height takes the width; Vertical, EdgeMidpoint and Cube") {
  Document d;
  CHECK(volume(d, "Box 0,0 30,20 enter") == doctest::Approx(30 * 20 * 20));
  CHECK(volume(d, "Box 0,0 30,20 50") == doctest::Approx(30 * 20 * 50));
  CHECK(volume(d, "Box 0,0 30,20 enter") == doctest::Approx(30 * 20 * 20));   // not the 50 before
  CHECK(volume(d, "Box 0,0 40 enter 5") == doctest::Approx(40 * 40 * 5));     // Enter at Width: the length
  // Upright: a 10 long edge, 4 high, 3 thick.
  CHECK((size(d, "Box Vertical 0,0 10,0 4 3") - Vec3{10, 3, 4}).length() < 1e-6);
  CHECK((size(d, "Box Vertical 0,0 10,0 4 enter") - Vec3{10, 4, 4}).length() < 1e-6);
  // The middle of the first edge and one end of it: the edge is twice as long.
  CHECK((size(d, "Box EdgeMidpoint 0,0 5,0 6 2") - Vec3{10, 6, 2}).length() < 1e-6);
  CHECK((size(d, "Box Cube 0,0 7,3") - Vec3{7, 7, 7}).length() < 1e-6);
  CHECK((size(d, "Box Diagonal Cube 0,0,0 2,3,9") - Vec3{9, 9, 9}).length() < 1e-6);
}

TEST_CASE("Box shows its base while the height is still to come") {
  Document d;
  CommandSession s(d);
  s.start("Box"), s.feedText("0,0"), s.feedText("30,20");
  auto p = s.preview(std::nullopt);
  REQUIRE(p);
  REQUIRE(p->shapes.size() == 1);
  s.cancel();
  s.start("Cylinder"), s.feedText("0,0");
  p = s.preview(Vec3{5, 0, 0});
  REQUIRE(p);
  REQUIRE(p->shapes.size() == 1);
  CHECK(geom::length(p->shapes[0]) == doctest::Approx(2 * kPi * 5).epsilon(1e-6));
  s.cancel();
}

TEST_CASE("Round solids can stand upright or go around a curve") {
  Document d;
  // Upright: the axis lies level.
  CHECK((size(d, "Cylinder Vertical 0,0,0 5 20") - Vec3{10, 20, 10}).length() < 1e-3);
  CHECK((size(d, "Cylinder Vertical 0,0,0 0,5,0 20") - Vec3{20, 10, 10}).length() < 1e-3);
  one(d, "Line 0,0,50 30,0,50");
  CHECK((size(d, "Cylinder AroundCurve 10,0,50 4 25") - Vec3{25, 8, 8}).length() < 1e-3);
  CHECK(volume(d, "Torus Vertical 0,0 10 2") == doctest::Approx(2 * kPi * kPi * 10 * 4).epsilon(1e-6));
}

TEST_CASE("TruncatedCone asks the height before the top radius, as Rhino does") {
  Document d;
  CHECK(volume(d, "TruncatedCone 0,0,0 10 12 5") == doctest::Approx(kPi * 12 / 3 * (100 + 50 + 25)).epsilon(1e-6));
  CHECK(volume(d, "TruncatedCone 0,0,0 10 12 TopDiameter 10") == doctest::Approx(kPi * 12 / 3 * (100 + 50 + 25)).epsilon(1e-6));
}

TEST_CASE("Tube: a second wall outside the first, its diameter, or a wall thickness") {
  Document d;
  CHECK(volume(d, "Tube 0,0 10 12 5") == doctest::Approx(kPi * (144 - 100) * 5).epsilon(1e-6));
  CHECK(volume(d, "Tube 0,0 10 SecondDiameter 16 5") == doctest::Approx(kPi * (100 - 64) * 5).epsilon(1e-6));
  CHECK(volume(d, "Tube 0,0 10 WallThickness 3 5") == doctest::Approx(kPi * (100 - 49) * 5).epsilon(1e-6));
}

TEST_CASE("Sphere through four points, or fitted to points") {
  Document d;
  auto s = one(d, "Sphere 4Point 15,5,0 5,15,0 5,5,10 -5,5,0");
  auto box = geom::boundingBox(d.get(s)->shape);
  CHECK((box.center() - Vec3{5, 5, 0}).length() < 1e-6);
  CHECK(box.size().x == doctest::Approx(20));
  d.clearSelection();
  auto pts = CommandSession::runLine(d, "Points 10,0,0 -10,0,0 0,10,0 0,0,10 0,0,-10 enter");
  std::string line = "Sphere FitPoints";
  for (auto id : pts) line += " #" + std::to_string(id);
  CHECK(volume(d, line + " enter") == doctest::Approx(4.0 / 3 * kPi * 1000).epsilon(1e-6));
  CHECK_THROWS(one(d, "Sphere 4Point 0,0 10,0 0,10 10,10"));
}

TEST_CASE("Ellipsoid by Diameter, Corner and FromFoci") {
  Document d;
  CHECK((size(d, "Ellipsoid 0,0 20 10 5") - Vec3{40, 20, 10}).length() < 0.05);
  CHECK((size(d, "Ellipsoid Diameter 0,0 0,40 10 5") - Vec3{20, 40, 10}).length() < 0.05);
  CHECK((size(d, "Ellipsoid Corner 0,0 40,20 5") - Vec3{40, 20, 10}).length() < 0.05);
  // Foci 8 apart and a point 3 out from the middle: radii 5 and 3, round about the line through them.
  CHECK((size(d, "Ellipsoid FromFoci -4,0 4,0 0,3") - Vec3{10, 6, 6}).length() < 0.05);
}

TEST_CASE("Pyramid: the old line, Circumscribed, Edge, Star and Solid=No") {
  Document d;
  CHECK(volume(d, "Pyramid 0,0 10 4 15") == doctest::Approx(200.0 * 15 / 3));
  CHECK(volume(d, "Pyramid Circumscribed=Yes 0,0 10 4 15") == doctest::Approx(400.0 * 15 / 3));
  CHECK(volume(d, "Pyramid Edge 0,0 10,0 4 15") == doctest::Approx(100.0 * 15 / 3));
  CHECK(volume(d, "Pyramid Star 0,0 10 5 5 12") > 0);
  d.clearSelection();
  CommandSession s(d);
  s.start("Pyramid Solid=No 0,0 10 4 15");
  REQUIRE(s.status() == CommandSession::Status::Done);
  int faces = 0;
  for (TopExp_Explorer f(d.get(s.lastCreated().at(0))->shape, TopAbs_FACE); f.More(); f.Next()) ++faces;
  CHECK(faces == 4);
}

TEST_CASE("RoundHole: several places, Diameter and a drill tip; MakeHole both sides") {
  Document d;
  auto slab = one(d, "Box 0,0 100,50 20");
  auto now = [&] { return geom::volume(d.get(slab)->shape); };
  d.clearSelection();
  CommandSession::runLine(d, "RoundHole " + std::string("#") + std::to_string(slab) + " 20,25,20 5 0 50,25,20 80,25,20 enter");
  CHECK(now() == doctest::Approx(100000 - 3 * kPi * 25 * 20).epsilon(1e-6));
  d.clearSelection();
  CommandSession::runLine(d, "Undo");
  CHECK(now() == doctest::Approx(100000));
  d.clearSelection();
  CommandSession s(d);
  s.start("RoundHole #" + std::to_string(slab) + " 20,25,20 Diameter=Yes DrillPointAngle=90 10 8");
  if (s.status() != CommandSession::Status::Done) s.enter();
  REQUIRE(s.status() == CommandSession::Status::Done);
  // A drill 10 across with a 90 degree tip: the cylinder and a cone 5 deep under it.
  CHECK(now() == doctest::Approx(100000 - kPi * 25 * 8 - kPi * 25 * 5 / 3).epsilon(1e-6));
  Document e;
  auto block = one(e, "Box 0,0 40,40 20");
  auto ring = one(e, "Circle 20,20,10 5");
  e.clearSelection();
  CommandSession t(e);
  t.start("MakeHole #" + std::to_string(ring) + " enter #" + std::to_string(block) + " BothSides=Yes DeleteInput=Yes 4");
  REQUIRE(t.status() == CommandSession::Status::Done);
  CHECK(geom::volume(e.get(block)->shape) == doctest::Approx(32000 - kPi * 25 * 8).epsilon(1e-6));
  CHECK_FALSE(e.get(ring));
}

TEST_CASE("Pipe: two radii and a wall; RailRevolve takes Enter for the axis") {
  forgetRememberedOptions();
  Document d;
  auto line = one(d, "Line 0,0 100,0");
  const std::string rail = "#" + std::to_string(line);
  auto made = [&](const std::string& l) {
    d.clearSelection();
    CommandSession s(d);
    s.start(l);
    REQUIRE(s.status() == CommandSession::Status::Done);
    return geom::volume(d.get(s.lastCreated().at(0))->shape);
  };
  CHECK(made("Pipe " + rail + " enter Cap=Flat EndRadius=10 5") == doctest::Approx(kPi * 100 / 3 * (25 + 50 + 100)).epsilon(1e-3));
  CHECK(made("Pipe " + rail + " enter EndRadius=0 WallThickness=1 5") == doctest::Approx(kPi * (25 - 16) * 100).epsilon(1e-3));
  Document e;
  auto profile = one(e, "Line 10,0,0 10,0,5");
  auto ring = one(e, "Circle 0,0 10");
  auto wall = one(e, "RailRevolve #" + std::to_string(profile) + " #" + std::to_string(ring) + " 0,0 enter");
  CHECK(geom::area(e.get(wall)->shape) == doctest::Approx(2 * kPi * 10 * 5).epsilon(1e-6));
  forgetRememberedOptions();
}

TEST_CASE("MoveFace from and to points; ExtrudeCrv along a Direction") {
  forgetRememberedOptions();
  Document d;
  auto box = one(d, "Box 0,0 10,10 10");
  int top = 0;
  {
    int n = 0;
    for (TopExp_Explorer f(d.get(box)->shape, TopAbs_FACE); f.More(); f.Next()) {
      ++n;
      if (geom::boundingBox(f.Current(), true).min.z > 9.9) top = n;
    }
  }
  REQUIRE(top > 0);
  d.clearSelection();
  CommandSession s(d);
  s.start("MoveFace #" + std::to_string(box) + ".f" + std::to_string(top) + " Points 0,0,0 3,4,5");
  REQUIRE(s.status() == CommandSession::Status::Done);
  CHECK(geom::volume(d.get(box)->shape) == doctest::Approx(1500));
  auto circle = one(d, "Circle 40,0 5");
  d.clearSelection();
  s.start("ExtrudeCrv #" + std::to_string(circle) + " enter Direction 0,0,0 10,0,10 Solid=No 10");
  REQUIRE(s.status() == CommandSession::Status::Done);
  const auto bb = geom::boundingBox(d.get(s.lastCreated().at(0))->shape, true);
  CHECK(bb.max.z == doctest::Approx(10 / std::sqrt(2.0)).epsilon(1e-4));
  forgetRememberedOptions();
}

TEST_CASE("Round solids take a circumference or an area, and a torus a tube diameter or a fixed hole") {
  Document d;
  auto volume = [&](const std::string& line) {
    d.clearSelection();
    return geom::volume(d.get(CommandSession::runLine(d, line).at(0))->shape);
  };
  const double pi = 3.14159265358979323846;
  CHECK(volume("Cylinder 0,0,0 Circumference 62.8318530718 10") == doctest::Approx(pi * 100 * 10));
  CHECK(volume("Cylinder 0,0,0 Area 50 10") == doctest::Approx(500));
  CHECK(volume("Torus 0,0,0 20 TubeDiameter 6") == doctest::Approx(2 * pi * pi * 20 * 9));
  CHECK(volume("Torus 0,0,0 20 FixInnerDimension=Yes 3") == doctest::Approx(2 * pi * pi * 23 * 9));
}

TEST_CASE("A cylinder can point any way, curves divide by straight distance, a fit can keep the old surface") {
  Document d;
  auto run = [&](const std::string& l) {
    d.clearSelection();
    return CommandSession::runLine(d, l);
  };
  const auto cyl = run("Cylinder 0,0,0 2 Direction 10,0,10");
  CHECK(geom::volume(d.get(cyl.at(0))->shape) == doctest::Approx(3.14159265358979 * 4 * std::sqrt(200.0)));
  const BBox b = geom::boundingBox(d.get(cyl.at(0))->shape);
  CHECK(b.max.x == doctest::Approx(10 + std::sqrt(2.0)).epsilon(0.001));
  const ObjectId arc = run("Circle 100,0 10").at(0);
  const auto marks = run("Divide #" + std::to_string(arc) + " enter Length Chord=Yes 10");
  REQUIRE(marks.size() >= 6);
  const Vec3 p0 = geom::boundingBox(d.get(marks[0])->shape).center(), p1 = geom::boundingBox(d.get(marks[1])->shape).center();
  CHECK((p1 - p0).length() == doctest::Approx(10).epsilon(1e-4));
}

TEST_CASE("A round solid's base can be fitted to points") {
  Document d;
  std::string ids;
  for (const char* at : {"Point 10,0,0", "Point 0,10,0", "Point -10,0,0", "Point 0,-10,0"}) {
    d.clearSelection();
    ids += "#" + std::to_string(CommandSession::runLine(d, at).at(0)) + " ";
  }
  d.clearSelection();
  const auto made = CommandSession::runLine(d, "Cylinder FitPoints " + ids + "enter 20");
  REQUIRE(made.size() == 1);
  CHECK(geom::volume(d.get(made[0])->shape) == doctest::Approx(3.14159265358979 * 100 * 20).epsilon(1e-4));
}
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <BRepTools.hxx>
#include <BndLib_AddSurface.hxx>
#include <Geom_BSplineSurface.hxx>
#include <cstdio>
TEST_CASE("zz look at the ellipsoid") {
  Document d;
  const auto sh = d.get(one(d, "Ellipsoid 0,0 20 10 5"))->shape;
  auto say = [](const char* w, const Bnd_Box& b) { double q[6]; b.Get(q[0], q[1], q[2], q[3], q[4], q[5]); printf("LOOK %s %.5f %.5f %.5f  %.5f %.5f %.5f\n", w, q[0], q[1], q[2], q[3], q[4], q[5]); };
  Bnd_Box a, b; BRepBndLib::AddOptimal(sh, a, false, false); say("shape", a); BRepBndLib::Add(sh, b, false); say("plain", b);
  for (TopExp_Explorer x(sh, TopAbs_FACE); x.More(); x.Next()) {
    const TopoDS_Face f = TopoDS::Face(x.Current());
    BRepAdaptor_Surface s(f, false); double u0, u1, v0, v1; BRepTools::UVBounds(f, u0, u1, v0, v1);
    printf("LOOK type %d uv %.5f %.5f %.5f %.5f first %.5f %.5f %.5f %.5f uper %d natural %d\n", int(s.GetType()), u0, u1, v0, v1, s.FirstUParameter(), s.LastUParameter(), s.FirstVParameter(), s.LastVParameter(), s.IsUPeriodic(), BRep_Tool::NaturalRestriction(f));
    Bnd_Box c; BndLib_AddSurface::AddOptimal(s, u0, u1, v0, v1, 0, c); say("surface", c);
    for (int k = 0; k <= 8; ++k) { gp_Pnt p = s.Value(u0 + (u1 - u0) * k / 8, (v0 + v1) / 2); printf("LOOK at %d %.5f %.5f %.5f\n", k, p.X(), p.Y(), p.Z()); }
    if (auto bs = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f)); !bs.IsNull()) printf("LOOK bs deg %d %d poles %d %d rat %d %d\n", bs->UDegree(), bs->VDegree(), bs->NbUPoles(), bs->NbVPoles(), bs->IsURational(), bs->IsVRational());
  }
}
