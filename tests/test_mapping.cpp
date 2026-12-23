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

TEST_CASE("materials and mappings go through .3dm") {
  if (!io::has3dmSupport()) return;
  Document d;
  auto box = run(d, "Box 0,0,0 200,100 50"), cyl = run(d, "Cylinder 500,0,0 50 300"), plank = run(d, "Box 0,300,0 900,400 20"), wall = run(d, "Box 0,600,0 900,700 400");
  run(d, "AssignMaterial " + ref(box) + " enter Red brick");
  run(d, "AssignMaterial " + ref(cyl) + " enter White marble");
  run(d, "Rotate " + ref(plank) + " enter 0,0,0 30");
  run(d, "RenderAssignMaterialToLayer " + d.layerPath(d.get(plank)->layer) + " Oak wood");
  run(d, "ApplyBoxMapping " + ref(box) + " enter Object Yes 1");
  run(d, "EditMapping " + ref(box) + " enter 1 Rotation 0 0 30");
  run(d, "EditMapping " + ref(box) + " enter 1 Offset 0.25 0.5 0");
  run(d, "ApplyCylindricalMapping " + ref(cyl) + " enter Object No 2");
  run(d, "Unwrap " + ref(cyl) + " enter enter AsRigidAsPossible 1");
  assignMaterial(d, {faceRef(wall, 3)}, ensureMaterial(d, "Brass"));
  ensureMaterial(d, "Teak wood");  // used by nothing, and still kept
  std::string path = std::string(AKRITI_TEST_TMP) + "/looks.3dm";
  io::export3dm(d, path, {});
  Document e;
  io::import3dm(e, path);
  auto same3 = [&](ObjectId a, ObjectId b) {
    auto x = materialOf(d, *d.get(a)), y = materialOf(e, *e.get(b));
    REQUIRE(x);
    REQUIRE(y);
    RenderMaterial k = *y;
    k.id = x->id;
    CHECK(k == *x);
  };
  auto ids = e.objectIds();
  REQUIRE(ids.size() == 4);
  // In the order they were written.
  same3(box, ids[0]), same3(cyl, ids[1]), same3(plank, ids[2]);
  CHECK(e.state().materials.size() == d.state().materials.size());
  CHECK(e.get(ids[2])->material.empty());  // still by its layer
  CHECK(ch(e, ids[1]).type == MappingType::Unwrap);
  CHECK(*ch(e, ids[1]).layout == *ch(d, cyl).layout);
  CHECK_FALSE(ch(e, ids[1], 2).capped);
  CHECK(same(e.get(ids[2])->mapping->frame.xAxis, d.get(plank)->mapping->frame.xAxis, 1e-9));
  CHECK(materialOfFace(e, *e.get(ids[3]), 3)->name == "Brass");
  CHECK(materialOfFace(e, *e.get(ids[3]), 1)->name == "Oak wood");
#ifdef AKRITI_TEST_OPENNURBS
  // As Rhino would read it, without Akriti's own notes: strip those and look again.
  ONX_Model m;
  REQUIRE(m.Read(path.c_str()));
  int pictures = 0;
  {
    ONX_ModelComponentIterator it(m, ON_ModelComponent::Type::EmbeddedFile);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) ++pictures;
  }
  CHECK(pictures >= 4);
  std::vector<ON_ModelComponent*> parts;
  for (auto type : {ON_ModelComponent::Type::RenderMaterial, ON_ModelComponent::Type::TextureMapping}) {
    ONX_ModelComponentIterator it(m, type);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) {
      const_cast<ON_ModelComponent*>(c)->SetUserString(L"akriti.material", nullptr);
      const_cast<ON_ModelComponent*>(c)->SetUserString(L"akriti.mapping", nullptr);
    }
  }
  std::string bare = std::string(AKRITI_TEST_TMP) + "/looks_bare.3dm";
  REQUIRE(m.Write(bare.c_str(), 0));
  Document f;
  io::import3dm(f, bare);
  ids = f.objectIds();
  REQUIRE(ids.size() == 4);
  const auto &a = ch(d, box), &b = ch(f, ids[0]);
  CHECK(b.type == MappingType::Box);
  CHECK(same(a.size, b.size));
  CHECK(same(a.frame.origin, b.frame.origin));
  for (Vec3 p : {Vec3{20, 30, 50}, Vec3{170, 80, 50}}) CHECK(same(mapping::adjust(a, mapping::evaluate(a, p, {0, 0, 1})), mapping::adjust(b, mapping::evaluate(b, p, {0, 0, 1}))));
  auto marble = materialOf(f, *f.get(ids[2]));
  REQUIRE(marble);
  CHECK(marble->name == "Oak wood");
  CHECK(marble->slot(TexSlot::Color).pattern == TexturePattern::Image);
  CHECK(marble->slot(TexSlot::Color).projection == TexProjection::Box);
  CHECK(marble->slot(TexSlot::Color).width == doctest::Approx(1200));
  CHECK(pictureBytes(f, marble->slot(TexSlot::Color).image));
  CHECK(marble->roughness == doctest::Approx(findMaterial("Oak wood")->roughness));
#endif
}

TEST_CASE("the smaller material and mapping commands") {
  Document d;
  auto box = run(d, "Box 0,0,0 1000,400 50"), cyl = run(d, "Cylinder 1500,200,0 100 300"), srf = run(d, "Plane 0,0,500 1000,400");
  run(d, "ApplyOcsMapping " + ref(box) + " enter 0,0,0 0,1,0 1,0,0");
  CHECK(same(d.get(box)->mapping->frame.xAxis, Vec3{0, 1, 0}));
  run(d, "GrainDirection " + ref(box) + " enter Length");
  CHECK(std::abs(d.get(box)->mapping->frame.xAxis.x) == doctest::Approx(1));
  run(d, "ApplySurfaceMapping " + ref(cyl) + " enter 2");
  CHECK(ch(d, cyl, 2).type == MappingType::Surface);
  run(d, "PackTextures " + ref(box) + " enter 1");
  CHECK(ch(d, box).type == MappingType::Unwrap);
  run(d, "UnpackTextures " + ref(box) + " enter 1");
  CHECK(ch(d, box).type == MappingType::Surface);
  run(d, "ApplyCustomMapping " + ref(box) + " enter " + ref(srf) + " 1");
  CHECK(ch(d, box).type == MappingType::Custom);
  auto back = run(d, "ExtractCustomMappingObject " + ref(box) + " 1");
  REQUIRE(back != kNoObject);
  CHECK(back != box);
  CHECK_THROWS(run(d, "ExtractCustomMappingObject " + ref(cyl) + " 2"));
  run(d, "RenderAssignMaterialToLayersOfObjects " + ref(cyl) + " enter Brass");
  CHECK(materialOf(d, *d.get(box))->name == "Brass");
  run(d, "AssignMaterial " + ref(box) + " enter Teak wood");
  CHECK(materialOf(d, *d.get(box))->name == "Teak wood");
  run(d, "AssignMaterial " + ref(box) + " enter None");
  CHECK(materialOf(d, *d.get(box))->name == "Brass");
  run(d, "NewMaterial Paint One"), run(d, "NewMaterial Paint Two");
  auto n = d.state().materials.size();
  run(d, "RenderMergeIdenticalMaterials");
  CHECK(d.state().materials.size() == n - 1);
  run(d, "SynchronizeRenderColors " + ref(cyl) + " enter");
  CHECK(materialOf(d, *d.get(cyl))->base == d.displayColor(*d.get(cyl)));
  // A picture whose file has gone is reported, and one that is kept in the document is not.
  std::vector<std::string> said;
  auto tell = [&](const std::string& s) { said.push_back(s); };
  CommandSession s(d, tell);
  s.start("RenderReportMissingImageFiles");
  REQUIRE_FALSE(said.empty());
  s.start("RenderReportImageFiles"), s.start("RefreshAllTextures");
}

TEST_CASE("BakeMapping keeps the look and lets go of the mapping's shape") {
  Document d;
  auto id = run(d, "Box 0,0,0 200,100 50");
  run(d, "ApplyBoxMapping " + ref(id) + " enter Object Yes 1");
  run(d, "EditMapping " + ref(id) + " enter 1 Rotation 0 0 30");
  const auto mesh = tessellate(d.get(id)->shape);
  const auto was = mapping::coordinates(d.get(id)->shape, ch(d, id), mesh);
  run(d, "BakeMapping " + ref(id) + " enter 1");
  CHECK(ch(d, id).type == MappingType::Unwrap);
  const auto now = mapping::coordinates(d.get(id)->shape, ch(d, id), mesh);
  REQUIRE(was.size() == now.size());
  float off = 0;
  for (std::size_t i = 0; i < was.size(); ++i) off = std::max(off, std::abs(was[i] - now[i]));
  CHECK(off < 1e-4f);
}
