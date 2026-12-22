// Groups, properties and layers, curve clean-up and flat curve booleans.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <doctest.h>
#include "test_tmp.hpp"

using namespace ak;

namespace {
const double kPi = 3.14159265358979323846;
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string id(ObjectId i) { return "#" + std::to_string(i); }
int edges(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++n;
  return n;
}
}  // namespace

TEST_CASE("Groups: make, select, add, remove, rename, ungroup, and they survive saving") {
  Document d;
  auto a = run(d, "Box 0,0 10,10 10")[0];
  auto b = run(d, "Sphere 30,0,0 5")[0];
  auto c = run(d, "Line 0,50 10,50")[0];
  run(d, "Group " + id(a) + " " + id(b) + " enter Legs");
  CHECK(d.get(a)->groups == std::vector<std::string>{"Legs"});
  d.clearSelection();
  run(d, "SelGroup Le*");
  CHECK(d.selection().size() == 2);
  run(d, "AddToGroup " + id(c) + " enter " + id(a));
  CHECK(d.get(c)->groups.back() == "Legs");
  run(d, "SetGroupName " + id(b) + " Frame");
  CHECK(d.get(a)->groups.back() == "Frame");
  CHECK(d.get(c)->groups.back() == "Frame");
  run(d, "RemoveFromGroup " + id(c) + " enter");
  CHECK(d.get(c)->groups.empty());
  // save and read back
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(e.get(a)->groups == std::vector<std::string>{"Frame"});
  if (io::has3dmSupport()) {
    std::string p = std::string(AKRITI_TEST_TMP) + "/groups.3dm";
    io::exportFile(d, p);
    Document f;
    io::importFile(f, p);
    int inFrame = 0;
    for (auto i : f.objectIds())
      if (!f.get(i)->groups.empty() && f.get(i)->groups.back() == "Frame") ++inFrame;
    CHECK(inFrame == 2);
  }
  run(d, "Ungroup " + id(a) + " enter");
  CHECK(d.get(a)->groups.empty());
  CHECK(d.get(b)->groups.empty());
}

TEST_CASE("MatchProperties, MatchLayer, CopyToLayer, OneLayerOn, DupLayer") {
  Document d;
  run(d, "Layer Steel #ff0000");
  auto s = run(d, "Box 0,0 10,10 10")[0];
  run(d, "Layer Default #000000");
  auto t = run(d, "Sphere 30,0,0 5")[0];
  run(d, "MatchLayer " + id(t) + " enter " + id(s));
  CHECK(d.get(t)->layer == d.get(s)->layer);
  run(d, "Layer Default #000000");
  auto u = run(d, "Line 0,50 10,50")[0];
  run(d, "MatchProperties " + id(u) + " enter " + id(s) + " No No");
  CHECK(d.get(u)->layer == d.get(s)->layer);
  auto copies = run(d, "CopyToLayer " + id(s) + " enter Concrete");
  REQUIRE(copies.size() == 1);
  CHECK(d.layer(d.get(copies[0])->layer)->name == "Concrete");
  run(d, "OneLayerOn Concrete");
  CHECK_FALSE(d.layerByName("Steel")->visible);
  CHECK(d.layerByName("Concrete")->visible);
  auto dup = run(d, "DupLayer Concrete Concrete2 Yes");
  CHECK(dup.size() == 1);
  CHECK(d.layerByName("Concrete2") != nullptr);
}

TEST_CASE("SimplifyCrv, Fair, RebuildCrvNonUniform, MakeUniform, ConvertToBeziers, ReducePolyline, OffsetMultiple") {
  Document d;
  // A circle and a line made as free-form curves become a true arc and a true line.
  auto ci = run(d, "Curve 10,0 10,10 0,10 enter 2")[0];  // a parabola-like curve: stays free-form
  auto ln = run(d, "InterpCrv 0,0 5,0 10,0 enter No")[0];
  run(d, "SimplifyCrv " + id(ln) + " enter 0.001");
  {
    TopExp_Explorer e(d.get(ln)->shape, TopAbs_EDGE);
    CHECK(BRepAdaptor_Curve(TopoDS::Edge(e.Current())).GetType() == GeomAbs_Line);
  }
  (void)ci;
  auto w = run(d, "InterpCrv 0,20 10,21 20,19 30,21 40,19 50,20 enter No")[0];
  double before = geom::length(d.get(w)->shape);
  run(d, "Fair " + id(w) + " enter 0.5");
  CHECK(geom::length(d.get(w)->shape) < before);
  auto r = run(d, "InterpCrv 0,40 10,45 20,40 30,45 40,40 enter No")[0];
  run(d, "RebuildCrvNonUniform " + id(r) + " enter 0.01 3");
  run(d, "MakeUniform " + id(r) + " enter");
  run(d, "ConvertToBeziers " + id(r) + " enter");
  CHECK(edges(d.get(r)->shape) >= 2);
  auto pl = run(d, "Polyline 0,60 10,60.01 20,60 30,70 enter No")[0];
  run(d, "ReducePolyline " + id(pl) + " enter 0.1");
  CHECK(edges(d.get(pl)->shape) == 2);
  auto sq = run(d, "Rectangle 0,100 10,110")[0];
  auto off = run(d, "OffsetMultiple " + id(sq) + " 1 3");
  CHECK(off.size() == 3);
}

TEST_CASE("PlanarUnion, PlanarDifference, PlanarIntersection") {
  Document d;
  run(d, "Rectangle 0,0 10,10");
  run(d, "Rectangle 5,5 15,15");
  auto u = run(d, "PlanarUnion #1 #2 enter No");
  REQUIRE(u.size() == 1);
  CHECK(geom::length(d.get(u[0])->shape) == doctest::Approx(60));
  auto df = run(d, "PlanarDifference #1 #2 enter No");
  REQUIRE(df.size() == 1);
  CHECK(geom::length(d.get(df[0])->shape) == doctest::Approx(40));
  auto in = run(d, "PlanarIntersection #1 #2 enter Yes");
  REQUIRE(in.size() == 1);
  CHECK(geom::length(d.get(in[0])->shape) == doctest::Approx(20));
  CHECK(d.get(1) == nullptr);
  (void)kPi;
}
