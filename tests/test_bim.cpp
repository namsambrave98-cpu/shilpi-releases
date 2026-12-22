#include <akriti/bim.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <fstream>
#include <sstream>

using namespace ak;

TEST_CASE("IFC GlobalIds are 22 characters from the IFC alphabet") {
  auto g = bim::compressGuid(0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull);
  CHECK(g == "3$$$$$$$$$$$$$$$$$$$$$");
  CHECK(bim::compressGuid(0, 0) == "0000000000000000000000");
  CHECK(bim::compressGuid(0, 1).back() == '1');
}

TEST_CASE("levels, walls, slabs and columns") {
  Document d;
  CHECK(bim::levels(d).front().name == "Ground floor");
  auto w = CommandSession::runLine(d, "Wall 0,0 4000,0 4000,3000 enter 230 3000");
  REQUIRE(w.size() == 1);
  auto wo = d.get(w[0]);
  CHECK(wo->bim->ifcClass == "IfcWall");
  CHECK(wo->kind() == GeomKind::Solid);
  double v = geom::volume(wo->shape);
  CHECK(v == doctest::Approx((4115.0 * 230 + 3115.0 * 230 - 230.0 * 230) * 3000).epsilon(1e-6));
  CommandSession::runLine(d, "AddLevel \"First floor\" 3000");
  CHECK(bim::currentLevel(d) == "First floor");
  auto col = CommandSession::runLine(d, "Column 500,500 300 300 2800");
  CHECK(geom::boundingBox(d.get(col[0])->shape).min.z == doctest::Approx(3000));
  CHECK(d.get(col[0])->bim->level == "First floor");
  auto outline = CommandSession::runLine(d, "Rectangle 0,0 4000,3000");
  auto slab = CommandSession::runLine(d, "Slab #" + std::to_string(outline[0]) + " 150");
  auto bb = geom::boundingBox(d.get(slab[0])->shape);
  CHECK(bb.max.z == doctest::Approx(3000));
  CHECK(bb.min.z == doctest::Approx(2850));
  CHECK(bim::levels(d).size() == 2);
}

TEST_CASE("IFC export writes the spatial structure and elements") {
  Document d;
  CommandSession::runLine(d, "Wall 0,0 4000,0 enter 230 3000");
  CommandSession::runLine(d, "AddLevel \"First floor\" 3000");
  auto c = CommandSession::runLine(d, "Column 500,500 300 300 2800");
  CommandSession::runLine(d, "Material #" + std::to_string(c[0]) + " enter Concrete");
  CommandSession::runLine(d, "Box 1000,1000,3000 1600,1600,3000 700");  // unclassified: a proxy on the current level
  d.clearSelection();
  std::string p = std::string(AKRITI_TEST_TMP) + "/model.ifc";
  io::exportFile(d, p);
  std::ifstream f(p);
  std::stringstream ss;
  ss << f.rdbuf();
  std::string t = ss.str();
  CHECK(t.rfind("ISO-10303-21;", 0) == 0);
  CHECK(t.find("FILE_SCHEMA(('IFC4'))") != std::string::npos);
  CHECK(t.find("IFCWALL(") != std::string::npos);
  CHECK(t.find("IFCCOLUMN(") != std::string::npos);
  CHECK(t.find("IFCBUILDINGELEMENTPROXY(") != std::string::npos);
  CHECK(t.find("IFCBUILDINGSTOREY(") != std::string::npos);
  CHECK(t.find("'First floor'") != std::string::npos);
  CHECK(t.find("IFCMATERIAL('Concrete'") != std::string::npos);
  CHECK(t.find("END-ISO-10303-21;") != std::string::npos);
}
