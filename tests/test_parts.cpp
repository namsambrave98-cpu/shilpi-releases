// The parts engine: sections by name, the flat boolean, and light and exact shapes that
// agree with each other.
#include <akriti/parts/light.hpp>
#include <akriti/parts/part.hpp>
#include <akriti/parts/region.hpp>
#include <akriti/parts/section.hpp>
#include <akriti/parts/solid.hpp>

#include <BRepCheck_Analyzer.hxx>

#include <cmath>
#include <doctest.h>

using namespace ak;
using namespace ak::parts;

namespace {
const double kPi = 3.14159265358979323846;

// The volume inside a closed mesh.
double meshVolume(const Mesh& m) {
  double v = 0;
  for (auto& f : m.f) {
    v += m.v[f.a].dot(m.v[f.b].cross(m.v[f.c])) / 6;
    if (f.quad()) v += m.v[f.a].dot(m.v[f.c].cross(m.v[f.d])) / 6;
  }
  return v;
}
double regionArea(const std::vector<Piece>& pieces) {
  double a = 0;
  for (auto& p : pieces) {
    a += area(p.outer);
    for (auto& h : p.holes) a += area(h);
  }
  return a;
}
double triArea(const std::vector<Piece>& pieces) {
  double a = 0;
  for (auto& p : pieces) {
    const Triangles t = triangulate(p);
    for (auto& f : t.tris) {
      const P2 &x = t.points[f[0]], &y = t.points[f[1]], &z = t.points[f[2]];
      const double s = ((y.x - x.x) * (z.y - x.y) - (y.y - x.y) * (z.x - x.x)) / 2;
      CHECK(s > 0);
      a += s;
    }
  }
  return a;
}
Part member(const std::string& profile, double length) {
  Part p;
  auto s = Catalogue::instance().find(profile);
  REQUIRE(s);
  p.section = *s;
  p.length = length;
  p.material = "E250BR";
  return p;
}
}  // namespace

TEST_CASE("sections are found by name, however it is typed") {
  auto& c = Catalogue::instance();
  CHECK(c.size() > 1000);
  for (const char* n : {"ISMB300", "ismb 300", "MB300", "ISMC200", "ISA50X50X6", "isa 50x50x6", "IPE300", "HEA300", "UPN200", "W10*33",
                        "ISHB150", "CHS114.3*3.2"}) {
    CAPTURE(n);
    CHECK(c.find(n));
  }
  const auto b = c.find("ISMB300");
  REQUIRE(b);
  CHECK(b->h == 300);
  CHECK(b->b == 140);
  CHECK(b->tw == doctest::Approx(7.7));
  CHECK(massPerMetre(*b) == doctest::Approx(46.02));
}

TEST_CASE("parametric names") {
  struct Good {
    const char* name;
    parts::Shape shape;
    double h, b;
  };
  for (const Good g : {Good{"PL10*200", parts::Shape::Flat, 200, 10}, {"FL200*10", parts::Shape::Flat, 200, 10}, {"PL12", parts::Shape::Flat, 100, 12},
                       {"D20", parts::Shape::Rod, 20, 20}, {"ROD16", parts::Shape::Rod, 16, 16}, {"PD114.3*5", parts::Shape::Pipe, 114.3, 114.3},
                       {"CHS60.3x3.2", parts::Shape::Pipe, 60.3, 60.3}, {"P100*5", parts::Shape::Box, 100, 100}, {"P150*100*6", parts::Shape::Box, 150, 100},
                       {"RHS200*100*8", parts::Shape::Box, 200, 100}, {"L100*100*10", parts::Shape::Angle, 100, 100}, {"L150*75*10", parts::Shape::Angle, 150, 75},
                       {"U200*75*6*11", parts::Shape::Channel, 200, 75}, {"T100*100*8*10", parts::Shape::Tee, 100, 100},
                       {"Z200*60*2", parts::Shape::Zed, 200, 60}, {"CC200*60*20*2", parts::Shape::Lipped, 200, 60},
                       {"HI400-10-15*200", parts::Shape::I, 400, 200}, {"HI400-10-12*200-15*250", parts::Shape::I, 400, 200},
                       {"HK400-10-12*300-250", parts::Shape::Box, 400, 300}, {"I400*200*8*12", parts::Shape::I, 400, 200}}) {
    CAPTURE(g.name);
    const auto s = parametric(g.name);
    REQUIRE(s);
    CHECK(s->shape == g.shape);
    CHECK(s->h == doctest::Approx(g.h));
    CHECK(s->b == doctest::Approx(g.b));
    CHECK(sectionArea(*s) > 0);
  }
  for (const char* bad : {"", "PL", "XYZ", "P10*8", "PD10*6", "HI400-10", "HI10-10-15*200", "L10*10*20", "D", "D-5", "PL10*", "200*10",
                          "ISMB", "U200*75", "PL10*200*5*6"}) {
    CAPTURE(bad);
    CHECK_FALSE(parametric(bad));
  }
}

TEST_CASE("notches and holes are taken out of a flat outline") {
  const Loop rect{{0, 0}, {1000, 0}, {1000, 200}, {0, 200}};
  SUBCASE("holes clear of everything") {
    std::vector<Loop> holes;
    for (double x : {50.0, 120.0, 880.0, 950.0})
      for (double y : {50.0, 150.0}) holes.push_back(circle({x, y}, 11, 16));
    const auto p = subtract(rect, {}, holes);
    REQUIRE(p.size() == 1);
    CHECK(p[0].holes.size() == 8);
    const double hole = std::fabs(area(holes[0]));
    CHECK(regionArea(p) == doctest::Approx(200000 - 8 * hole));
    CHECK(triArea(p) == doctest::Approx(200000 - 8 * hole));
  }
  SUBCASE("a notch at a corner, a notch in the middle, a hole on the edge") {
    const Loop corner{{900, 150}, {1100, 150}, {1100, 300}, {900, 300}};
    const Loop middle{{400, -10}, {450, -10}, {450, 60}, {400, 60}};
    const auto p = subtract(rect, {corner, middle}, {circle({0, 100}, 20, 32)});
    REQUIRE(p.size() == 1);
    const double half = std::fabs(area(circle({0, 100}, 20, 32))) / 2;
    CHECK(regionArea(p) == doctest::Approx(200000 - 100 * 50 - 50 * 60 - half));
    CHECK(triArea(p) == doctest::Approx(regionArea(p)));
  }
  SUBCASE("a cut right across makes two pieces, each with its holes") {
    const Loop across{{500, -10}, {520, -10}, {520, 210}, {500, 210}};
    const auto p = subtract(rect, {across}, {circle({100, 100}, 10, 12), circle({800, 100}, 10, 12)});
    REQUIRE(p.size() == 2);
    CHECK(p[0].holes.size() == 1);
    CHECK(p[1].holes.size() == 1);
    CHECK(triArea(p) == doctest::Approx(regionArea(p)));
  }
  SUBCASE("many holes in rows triangulate exactly") {
    std::vector<Loop> holes;
    for (int i = 0; i < 20; ++i)
      for (int j = 0; j < 4; ++j) holes.push_back(circle({30.0 + i * 47, 30.0 + j * 45}, 11, 12));
    const auto p = subtract(rect, {}, holes);
    REQUIRE(p.size() == 1);
    CHECK(p[0].holes.size() == 80);
    CHECK(triArea(p) == doctest::Approx(regionArea(p)));
  }
  SUBCASE("overlapping holes and a hole partly inside a notch") {
    const Loop notch{{0, 120}, {100, 120}, {100, 200}, {0, 200}};
    const auto p = subtract(rect, {notch}, {circle({100, 160}, 15, 16), circle({500, 100}, 20, 16), circle({515, 100}, 20, 16)});
    REQUIRE(p.size() == 1);
    CHECK(p[0].holes.size() == 1);
    CHECK(triArea(p) == doctest::Approx(regionArea(p)));
    CHECK(regionArea(p) < 200000 - 8000);
  }
}

TEST_CASE("the light shape of a plain member holds its section times its length") {
  for (const char* n : {"ISMB300", "ISMC200", "ISA75X75X8", "P100*5", "PL10*200", "T100*100*8*10", "CC200*60*20*2", "Z200*60*2"}) {
    CAPTURE(n);
    Part p = member(n, 2000);
    const Mesh m = lightMesh(p);
    REQUIRE(!m.f.empty());
    double plates = 0;
    for (auto& s : slabsOf(p.section)) plates += s.width * s.thick;
    CHECK(meshVolume(m) == doctest::Approx(plates * 2000).epsilon(1e-6));
    BBox b;
    for (auto& v : m.v) b.add(v);
    CHECK(b.size().x == doctest::Approx(2000));
    CHECK(b.size().y == doctest::Approx(p.section.h));
    // The exact solid agrees to within the radii the light shape leaves out.
    CHECK(exactVolume(p) == doctest::Approx(sectionArea(p.section) * 2000).epsilon(0.03));
  }
  Part pipe = member("CHS114.3*3.2", 1000);
  CHECK(meshVolume(lightMesh(pipe)) == doctest::Approx(kPi / 4 * (114.3 * 114.3 - 107.9 * 107.9) * 1000).epsilon(0.04));
  CHECK(exactVolume(pipe) == doctest::Approx(kPi / 4 * (114.3 * 114.3 - 107.9 * 107.9) * 1000).epsilon(0.001));
}

TEST_CASE("holes, a sloped end and a notch: light and exact agree") {
  Part p = member("ISMB300", 3000);
  // Four bolt holes through the web.
  for (double x : {50.0, 120.0})
    for (double y : {-40.0, 40.0}) p.holes.push_back({{x, y, 0}, {0, 0, 1}, 22});
  // Two through the top flange.
  for (double z : {-45.0, 45.0}) p.holes.push_back({{2900, 150, z}, {0, 1, 0}, 18, 0, {1, 0, 0}, -30, 30});
  // The far end cut at a slope, 30 degrees about the z axis.
  Cut c;
  c.kind = Cut::Plane, c.point = {2950, 0, 0}, c.normal = Vec3{std::cos(kPi / 6), std::sin(kPi / 6), 0};
  p.cuts.push_back(c);
  // A notch at the near top corner, seen from the side.
  Cut n;
  n.kind = Cut::Prism, n.dir = {0, 0, 1};
  n.outline = {{-10, 110, 0}, {90, 110, 0}, {90, 200, 0}, {-10, 200, 0}};
  p.cuts.push_back(n);
  const double light = meshVolume(lightMesh(p)), exact = exactVolume(p);
  Part plain = p;
  plain.section.r1 = plain.section.r2 = 0, plain.section.slope = 90;
  CHECK(light == doctest::Approx(exactVolume(plain)).epsilon(0.002));
  CHECK(light == doctest::Approx(exact).epsilon(0.03));
  CHECK(BRepCheck_Analyzer(exactSolid(p)).IsValid());
}

TEST_CASE("a fitting can make a member longer") {
  Part p = member("ISMB200", 1000);
  Cut c;
  c.kind = Cut::Plane, c.fitting = true, c.atEnd = 1, c.point = {1200, 0, 0}, c.normal = {1, 0, 0};
  p.cuts.push_back(c);
  BBox b;
  const Mesh m = lightMesh(p);
  for (auto& v : m.v) b.add(v);
  CHECK(b.max.x == doctest::Approx(1200));
  double plates = 0;
  for (auto& s : slabsOf(p.section)) plates += s.width * s.thick;
  CHECK(meshVolume(m) == doctest::Approx(plates * 1200));
}

TEST_CASE("a plate with holes and a slot") {
  Part p;
  p.form = Part::Plate;
  p.thickness = 10;
  p.outline = {{0, 0, 0}, {300, 0, 0}, {300, 150, 0}, {0, 150, 0}};
  p.holes.push_back({{40, 40, 0}, {0, 0, 1}, 22});
  p.holes.push_back({{200, 75, 0}, {0, 0, 1}, 22, 18, {1, 0, 0}});
  const double hole = kPi * 121, slotted = hole + 22 * 18;
  CHECK(meshVolume(lightMesh(p)) == doctest::Approx((300 * 150 - hole - slotted) * 10).epsilon(0.003));
  CHECK(exactVolume(p) == doctest::Approx((300 * 150 - hole - slotted) * 10).epsilon(1e-6));
}

TEST_CASE("equal parts have equal keys") {
  Part a = member("ISMB250", 4000), b = member("ISMB 250", 4000);
  CHECK(geometryKey(a) == geometryKey(b));
  b.holes.push_back({{100, 0, 0}, {0, 0, 1}, 18});
  CHECK(geometryKey(a) != geometryKey(b));
}
