#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <Geom_BezierCurve.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <gp_Vec.hxx>
#include <TopoDS_Edge.hxx>

#include <doctest.h>

#include "test_tmp.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <vector>

using namespace ak;

namespace {
std::string tmp(const std::string& name) { return std::string(AKRITI_TEST_TMP) + "/" + name; }
std::string slurp(const std::string& p) {
  std::ifstream f(p);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
Document sample() {
  Document d;
  d.addLayer("Panels", Color{200, 120, 40});
  CommandSession::runLine(d, "Layer Panels");
  CommandSession::runLine(d, "Box 0,0,0 300,200 18");
  CommandSession::runLine(d, "Cylinder 150,100,-1 10 20");
  auto ids = d.objectIds();
  CommandSession::runLine(d, "BooleanDifference #" + std::to_string(ids[0]) + " enter #" + std::to_string(ids[1]));
  CommandSession::runLine(d, "Layer Curves #ff0000");
  CommandSession::runLine(d, "Circle 400,100 50");
  CommandSession::runLine(d, "InterpCrv 0,300 100,350 200,300 300,380");
  CommandSession::runLine(d, "Sphere 500,500,50 40");
  Object o = *d.get(d.objectIds()[0]);
  o.userText["ProductCode"] = "P-102";
  o.name = "Side panel";
  d.replace(o.id, o);
  return d;
}
}  // namespace

TEST_CASE("native .akr round trip keeps geometry, names, layers and components") {
  Document d = sample();
  io::saveAkr(d, tmp("sample.akr"));
  Document e;
  io::loadAkr(e, tmp("sample.akr"));
  CHECK(e.objectCount() == d.objectCount());
  CHECK(e.state().layers.size() == d.state().layers.size());
  auto a = d.get(d.objectIds()[0]);
  auto b = e.get(a->id);
  REQUIRE(b);
  CHECK(b->name == "Side panel");
  CHECK(b->userText.at("ProductCode") == "P-102");
  CHECK(b->names == a->names);
  CHECK(geom::volume(b->shape) == doctest::Approx(geom::volume(a->shape)));
}

TEST_CASE("STEP and IGES round trip") {
  Document d = sample();
  io::exportFile(d, tmp("sample.step"));
  Document e;
  auto r = io::importFile(e, tmp("sample.step"));
  CHECK(r.objects == int(d.objectCount()));
  double v1 = 0, v2 = 0;
  for (auto id : d.objectIds()) v1 += geom::volume(d.get(id)->shape);
  for (auto id : e.objectIds()) v2 += geom::volume(e.get(id)->shape);
  CHECK(v2 == doctest::Approx(v1).epsilon(1e-6));

  io::exportFile(d, tmp("sample.igs"));
  Document f;
  CHECK(io::importFile(f, tmp("sample.igs")).objects > 0);
}

TEST_CASE("STL, DXF and SVG writers produce files") {
  Document d = sample();
  io::exportFile(d, tmp("sample.stl"));
  CHECK(slurp(tmp("sample.stl")).size() > 1000);
  io::exportFile(d, tmp("sample.dxf"));
  auto dxf = slurp(tmp("sample.dxf"));
  CHECK(dxf.find("CIRCLE") != std::string::npos);
  CHECK(dxf.find("Curves") != std::string::npos);
  io::exportFile(d, tmp("sample.svg"));
  CHECK(slurp(tmp("sample.svg")).find("<svg") == 0);
}

TEST_CASE("An S-shaped curve goes to DXF as an S, not as its chord") {
  // Its middle lies on the straight line between its ends, which once passed it for straight.
  TColgp_Array1OfPnt pole(1, 4);
  pole(1) = gp_Pnt(0, 0, 0), pole(2) = gp_Pnt(100, 100, 0), pole(3) = gp_Pnt(200, -100, 0), pole(4) = gp_Pnt(300, 0, 0);
  const Handle(Geom_BezierCurve) curve = new Geom_BezierCurve(pole);
  Document d;
  Object o;
  o.shape = BRepBuilderAPI_MakeEdge(curve).Edge();
  {
    Transaction tx(d, "add");
    d.add(o);
  }
  io::exportFile(d, tmp("ess.dxf"));
  // the corners of the polyline as written, and how far the curve strays from the sides between them
  std::istringstream file(slurp(tmp("ess.dxf")));
  std::vector<gp_Pnt> corner;
  bool vertex = false;
  for (std::string code, value; std::getline(file, code) && std::getline(file, value);) {
    const int group = std::stoi(code);
    if (group == 0) vertex = value.find("VERTEX") == 0;
    else if (vertex && group == 10) corner.push_back(gp_Pnt(std::stod(value), 0, 0));
    else if (vertex && group == 20) corner.back().SetY(std::stod(value));
  }
  REQUIRE(corner.size() > 2);
  double worst = 0;
  for (int i = 0; i <= 200; ++i) {
    const gp_Pnt p = curve->Value(i / 200.0);
    double nearest = 1e9;
    for (std::size_t k = 0; k + 1 < corner.size(); ++k) {
      const gp_Vec side(corner[k], corner[k + 1]), to(corner[k], p);
      const double t = std::clamp(to.Dot(side) / std::max(side.SquareMagnitude(), 1e-12), 0.0, 1.0);
      nearest = std::min(nearest, p.Distance(corner[k].Translated(side * t)));
    }
    worst = std::max(worst, nearest);
  }
  CHECK(worst < 0.05);
}

TEST_CASE("DXF layer colours map to the nearest AutoCAD colour index") {
  // aciColor once used a shift past a 32-bit long (Windows): an ARM64 trap, and unreliable on x64.
  Document d;
  d.addLayer("Red", Color{230, 20, 20});
  d.addLayer("Blue", Color{10, 10, 240});
  d.addLayer("Grey", Color{130, 130, 128});
  CommandSession::runLine(d, "Layer Red");
  CommandSession::runLine(d, "Line 0,0 10,0");
  io::exportFile(d, tmp("colours.dxf"));
  auto dxf = slurp(tmp("colours.dxf"));
  auto colourOf = [&](const std::string& layer) {
    auto at = dxf.find("LAYER\n2\n" + layer + "\n");
    REQUIRE(at != std::string::npos);
    auto c = dxf.find("\n62\n", at);
    REQUIRE(c != std::string::npos);
    return std::stoi(dxf.substr(c + 4, dxf.find('\n', c + 4) - (c + 4)));
  };
  CHECK(colourOf("Red") == 1);
  CHECK(colourOf("Blue") == 5);
  CHECK(colourOf("Grey") == 8);
}

TEST_CASE(".3dm round trip through openNURBS") {
  if (!io::has3dmSupport()) return;
  Document d = sample();
  io::exportFile(d, tmp("sample.3dm"));
  Document e;
  auto r = io::importFile(e, tmp("sample.3dm"));
  INFO(r.summary());
  for (auto& w : r.warnings) MESSAGE(w);
  CHECK(r.objects == int(d.objectCount()));
  CHECK(r.skipped == 0);
  // Solids stay solids with the same volume; curves keep their length.
  double v1 = 0, v2 = 0, l1 = 0, l2 = 0;
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    if (o->kind() == GeomKind::Solid) v1 += geom::volume(o->shape);
    if (o->kind() == GeomKind::Curve) l1 += geom::length(o->shape);
  }
  int solids = 0;
  for (auto id : e.objectIds()) {
    auto o = e.get(id);
    if (o->kind() == GeomKind::Solid) v2 += geom::volume(o->shape), ++solids;
    if (o->kind() == GeomKind::Curve) l2 += geom::length(o->shape);
  }
  CHECK(solids == 2);
  INFO("volumes ", v1, " ", v2);
  CHECK(v2 == doctest::Approx(v1).epsilon(1e-5));
  CHECK(l2 == doctest::Approx(l1).epsilon(1e-6));
  // Names, layers and user text come back.
  bool found = false;
  for (auto id : e.objectIds())
    if (e.get(id)->name == "Side panel") {
      found = true;
      CHECK(e.get(id)->userText.at("ProductCode") == "P-102");
      CHECK(e.layer(e.get(id)->layer)->name == "Panels");
    }
  CHECK(found);
}
