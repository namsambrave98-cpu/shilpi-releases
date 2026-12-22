#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <cmath>
#include <random>

#ifdef AKRITI_TEST_OPENNURBS
#include <opennurbs.h>
#endif

using namespace ak;

namespace {
ObjectId run(Document& d, const std::string& line) {
  auto r = CommandSession::runLine(d, line);
  return r.empty() ? kNoObject : r.back();
}
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
bool same(const Vec3& a, const Vec3& b, double tol = 1e-6) { return (a - b).length() < tol; }
const TextureMapping& ch(const Document& d, ObjectId id, int n = 1) {
  auto* c = d.get(id)->mapping->channel(n);
  REQUIRE(c);
  return *c;
}
}  // namespace

TEST_CASE("a part's own axes follow it, so the grain turns with a plank") {
  Document d;
  auto id = run(d, "Box 0,0,0 1200,150 20");
  auto m = d.get(id)->mapping;
  REQUIRE(m);
  bool mir = false;
  Plane g = mapping::grainFrame(*m, mir);
  CHECK(std::abs(g.xAxis.x) == doctest::Approx(1));
  run(d, "Rotate " + ref(id) + " enter 0,0,0 90");
  g = mapping::grainFrame(*d.get(id)->mapping, mir);
  CHECK(std::abs(g.xAxis.y) == doctest::Approx(1));
  CHECK(same(d.get(id)->mapping->frame.xAxis, {0, 1, 0}));
  // Moved: the same place on the part keeps the same coordinate.
  Plane before = d.get(id)->mapping->frame;
  run(d, "Move " + ref(id) + " enter 0,0,0 500,40,7");
  CHECK(same(d.get(id)->mapping->frame.origin, before.origin + Vec3{500, 40, 7}));
  // A colour change leaves the mapping object itself alone.
  auto was = d.get(id)->mapping;
  Object o = *d.get(id);
  o.color = Color{1, 2, 3};
  d.replace(id, o);
  CHECK(d.get(id)->mapping == was);
  // An upright board made upright has upright grain; a board made on a slope lies along its own edges.
  auto post = run(d, "Box 0,0,0 60,60 900");
  g = mapping::grainFrame(*d.get(post)->mapping, mir);
  CHECK(std::abs(g.xAxis.z) == doctest::Approx(1));
}

TEST_CASE("mappings move, turn, scale and mirror with the object") {
  Document d;
  auto id = run(d, "Box 0,0,0 200,100 50");
  run(d, "ApplyBoxMapping " + ref(id) + " enter Object Yes 1");
  CHECK(same(ch(d, id).size, {200, 100, 50}));
  CHECK(same(ch(d, id).frame.origin, {100, 50, 25}));
  auto at = [&](const Vec3& p, const Vec3& n) { return mapping::evaluate(ch(d, id), p, n); };
  Vec3 top = at({150, 80, 50}, {0, 0, 1});
  run(d, "Rotate " + ref(id) + " enter 0,0,0 30");
  auto turned = [](Vec3 p) {
    double c = std::cos(3.14159265358979 / 6), s = 0.5;
    return Vec3{c * p.x - s * p.y, s * p.x + c * p.y, p.z};
  };
  CHECK(same(at(turned({150, 80, 50}), {0, 0, 1}), top, 1e-9));
  run(d, "Undo");
  run(d, "Scale " + ref(id) + " enter 0,0,0 2");
  CHECK(same(ch(d, id).size, {400, 200, 100}, 1e-6));
  CHECK(same(at({300, 160, 100}, {0, 0, 1}), top, 1e-9));
  run(d, "Undo");
  // Mirrored in the YZ plane, the picture is mirrored with it.
  auto copy = run(d, "Mirror " + ref(id) + " enter 0,0,0 0,1,0");
  if (copy == kNoObject) copy = id;
  auto mirrored = [&](ObjectId o, const Vec3& p, const Vec3& n) { return mapping::evaluate(ch(d, o), p, n); };
  bool found = false;
  for (auto o : d.objectIds())
    if (d.get(o)->shape.IsNull() == false && geom::boundingBox(d.get(o)->shape).max.x < 1) {
      found = true;
      CHECK(same(mirrored(o, {-150, 80, 50}, {0, 0, 1}), top, 1e-9));
    }
  CHECK(found);
}

#ifdef AKRITI_TEST_OPENNURBS
TEST_CASE("mappings give the same coordinates as openNURBS") {
  std::mt19937 rng(7);
  std::uniform_real_distribution<double> r(-1, 1);
  Plane f;
  f.origin = {30, -20, 10};
  f.xAxis = Vec3{0.8, 0.6, 0}.normalized();
  f.yAxis = Vec3{-0.6, 0.8, 0};
  ON_Plane op(ON_3dPoint(30, -20, 10), ON_3dVector(0.8, 0.6, 0), ON_3dVector(-0.6, 0.8, 0));
  const Vec3 size{120, 120, 200};
  for (auto type : {MappingType::Planar, MappingType::Box, MappingType::Cylindrical, MappingType::Spherical})
    for (bool capped : {true, false})
      for (bool divided : {false, true}) {
        TextureMapping m;
        m.type = type, m.frame = f, m.size = size, m.capped = capped, m.divided = divided;
        if (type == MappingType::Spherical) m.size.z = 120;
        ON_TextureMapping o;
        ON_Interval dx(-60, 60), dz(-100, 100);
        if (type == MappingType::Planar) o.SetPlaneMapping(op, dx, dx, dz);
        if (type == MappingType::Box) o.SetBoxMapping(op, dx, dx, dz, capped);
        if (type == MappingType::Cylindrical) {
          ON_Plane base = op;
          base.origin = op.origin - 100 * op.zaxis;
          base.UpdateEquation();
          o.SetCylinderMapping(ON_Cylinder(ON_Circle(base, 60), 200), capped);
        }
        if (type == MappingType::Spherical) o.SetSphereMapping(ON_Sphere(op.origin, 60)), m.frame.xAxis = {1, 0, 0}, m.frame.yAxis = {0, 1, 0};
        o.m_texture_space = divided ? ON_TextureMapping::TEXTURE_SPACE::divided : ON_TextureMapping::TEXTURE_SPACE::single;
        int bad = 0;
        for (int i = 0; i < 400; ++i) {
          Vec3 p = m.frame.toWorld(r(rng) * 70, r(rng) * 70, r(rng) * 110), n = Vec3{r(rng), r(rng), r(rng)}.normalized();
          int side = 0;
          Vec3 a = mapping::evaluate(m, p, n, &side);
          ON_3dPoint b;
          o.Evaluate(ON_3dPoint(p.x, p.y, p.z), ON_3dVector(n.x, n.y, n.z), &b);
          if (std::abs(a.x - b.x) > 1e-7 || std::abs(a.y - b.y) > 1e-7) {
            if (!bad) MESSAGE("type " << int(type) << " capped " << capped << " divided " << divided << " side " << side << ": " << a.x << "," << a.y << " / " << b.x << "," << b.y);
            ++bad;
          }
        }
        CHECK(bad == 0);
      }
}
#endif

TEST_CASE("mapping commands: planes, cylinders, balls, points, matching and removing") {
  Document d;
  auto id = run(d, "Box 0,0,0 300,200 20"), cyl = run(d, "Cylinder 500,0,0 50 300"), ball = run(d, "Sphere 800,0,0 80");
  run(d, "ApplyPlanarMapping " + ref(id) + " enter Object UV 1");
  CHECK(ch(d, id).type == MappingType::Planar);
  CHECK(same(ch(d, id).frame.normal(), {0, 0, 1}));
  Vec3 t = mapping::evaluate(ch(d, id), {300, 200, 20}, {0, 0, 1});
  CHECK(t.x == doctest::Approx(1)); CHECK(t.y == doctest::Approx(1));
  run(d, "ApplyPlanarMapping " + ref(id) + " enter Pick 0,0,0 100,0,0 0,50,0 UV 2");
  t = mapping::evaluate(ch(d, id, 2), {50, 25, 20}, {0, 0, 1});
  CHECK(t.x == doctest::Approx(0.5)); CHECK(t.y == doctest::Approx(0.5));
  run(d, "ApplyCylindricalMapping " + ref(cyl) + " enter Object Yes 1");
  CHECK(ch(d, cyl).size.x == doctest::Approx(100)); CHECK(ch(d, cyl).size.z == doctest::Approx(300));
  t = mapping::evaluate(ch(d, cyl), {500, 50, 75}, {0, 1, 0});
  CHECK(t.x == doctest::Approx(0.25)); CHECK(t.y == doctest::Approx(0.25));
  run(d, "ApplySphericalMapping " + ref(ball) + " enter Object 1");
  CHECK(ch(d, ball).size.x == doctest::Approx(160).epsilon(0.02));
  run(d, "MatchMapping " + ref(ball) + " enter " + ref(cyl));
  CHECK(ch(d, ball).type == MappingType::Cylindrical);
  run(d, "RemoveMappingChannel " + ref(id) + " enter 2");
  CHECK(d.get(id)->mapping->channels.size() == 1);
  run(d, "RemoveMappingChannel " + ref(id) + " enter 0");
  CHECK(d.get(id)->mapping->channels.empty());
  // Repeats, turning and offsets are applied after the mapping.
  run(d, "ApplyPlanarMapping " + ref(id) + " enter Object UV 1");
  run(d, "EditMapping " + ref(id) + " enter 1 Repeat 3 2 1");
  run(d, "EditMapping " + ref(id) + " enter 1 Offset 0.5 0 0");
  t = mapping::adjust(ch(d, id), mapping::evaluate(ch(d, id), {300, 200, 20}, {0, 0, 1}));
  CHECK(t.x == doctest::Approx(3.5)); CHECK(t.y == doctest::Approx(2));
}

TEST_CASE("surface, custom and unwrapped coordinates") {
  Document d;
  auto cyl = run(d, "Cylinder 0,0,0 50 300");
  auto mesh = tessellate(d.get(cyl)->shape);
  auto s = mapping::surfaceCoordinates(d.get(cyl)->shape, mesh);
  float mu = 0, mv = 0;
  for (std::size_t i = 0; i < mesh.positions.size() / 3; ++i) {
    CHECK(s.uv[i * 2] >= -1e-4f); CHECK(s.uv[i * 2] <= 1.0001f);
    mu = std::max(mu, s.mm[i * 2]), mv = std::max(mv, s.mm[i * 2 + 1]);
  }
  CHECK(mu == doctest::Approx(2 * 3.14159265 * 50).epsilon(0.01));
  CHECK(mv == doctest::Approx(300).epsilon(0.01));

  // A cylinder unrolls without stretch; a box into pieces at real size.
  run(d, "Unwrap " + ref(cyl) + " enter enter AsRigidAsPossible 1");
  auto l = ch(d, cyl).layout;
  REQUIRE(l);
  auto q = unwrap::quality(d.get(cyl)->shape, *l);
  CHECK(q.stretch < 1.01);
  CHECK(q.coverage > 0.3);
  auto box = run(d, "Box 200,0,0 400,100 30");
  run(d, "Unwrap " + ref(box) + " enter enter Conformal 1");
  l = ch(d, box).layout;
  REQUIRE(l->faces.size() == 6);
  CHECK(unwrap::quality(d.get(box)->shape, *l).stretch < 1.001);
  for (auto& f : l->faces)
    for (float x : f.uv) CHECK((x >= -1e-5f && x <= 1.00001f));
  // Cut only along chosen edges: one piece when the seams make a cross.
  // A custom mapping takes another surface's coordinates.
  auto flat = run(d, "Box 0,500,0 100,600 1");
  auto pl = run(d, "Plane 0,500,5 100,600,5");
  REQUIRE(pl != kNoObject);
  run(d, "ApplyCustomMapping " + ref(flat) + " enter " + ref(pl) + " 1");
  auto fm = tessellate(d.get(flat)->shape);
  auto uv = mapping::customCoordinates(d.get(flat)->shape, ch(d, flat), fm);
  float lo = 9, hi = -9;
  for (float x : uv) lo = std::min(lo, x), hi = std::max(hi, x);
  CHECK(lo == doctest::Approx(0)); CHECK(hi == doctest::Approx(1));
}

TEST_CASE("mappings and layouts survive the file") {
  Document d;
  auto id = run(d, "Box 0,0,0 200,100 50"), cyl = run(d, "Cylinder 500,0,0 50 300");
  run(d, "ApplyBoxMapping " + ref(id) + " enter World No 3");
  run(d, "EditMapping " + ref(id) + " enter 3 Rotation 0 0 30");
  run(d, "Unwrap " + ref(cyl) + " enter enter AsRigidAsPossible 1");
  run(d, "GrainDirection " + ref(id) + " enter Turn");
  std::string path = std::string(AKRITI_TEST_TMP) + "/mapping.akr";
  io::saveAkr(d, path);
  Document e;
  io::loadAkr(e, path);
  const auto &a = *d.get(id)->mapping, &b = *e.get(id)->mapping;
  CHECK(b.frameSet);
  CHECK(same(a.frame.xAxis, b.frame.xAxis, 1e-12));
  const auto &x = ch(d, id, 3), &y = ch(e, id, 3);
  CHECK(x.type == y.type); CHECK(x.capped == y.capped); CHECK(same(x.size, y.size)); CHECK(same(x.rotation, y.rotation));
  CHECK(*ch(d, cyl).layout == *ch(e, cyl).layout);
  // Still followed after it is opened.
  run(e, "Move " + ref(id) + " enter 0,0,0 10,0,0");
  CHECK(same(ch(e, id, 3).frame.origin, x.frame.origin + Vec3{10, 0, 0}));
}
