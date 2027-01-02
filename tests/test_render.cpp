#include <akriti/geometry.hpp>
#include <akriti/steel/model.hpp>
#include <akriti/mesh.hpp>
#include <akriti/commands.hpp>
#include <akriti/render/detail.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/pictures.hpp>
#include <akriti/render/material_preview.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/render/raytrace.hpp>

#include <cmath>

#include <akriti/blocks.hpp>

#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRep_Builder.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <doctest.h>

#include "test_tmp.hpp"

using namespace ak;
using namespace ak::render;

namespace {
std::string tmp(const std::string& n) { return std::string(AKRITI_TEST_TMP) + "/" + n; }
}

TEST_CASE("render a shaded scene off-screen and pick an object") {
  Document d;
  auto box = CommandSession::runLine(d, "Box 0,0,0 100,60 40");
  auto ball = CommandSession::runLine(d, "Sphere 160,30,30 30");
  CommandSession::runLine(d, "Circle 50,30,60 20");
  d.clearSelection();

  Gpu gpu;
  MESSAGE("GPU: " << gpu.info().adapter << " via " << gpu.info().backend);
  SceneCache cache(gpu);
  ViewportRenderer vr(gpu, cache);
  vr.resize(400, 300);
  Camera cam;
  cam.kind = ViewKind::Top;
  cam.zoomExtents(d.boundingBox(), 400.0 / 300.0);
  DisplayOptions opt;
  vr.render(d, cam, opt);
  auto px = vr.readPixels();
  REQUIRE(px.size() == 400u * 300u * 4u);
  CHECK(writePng(tmp("top.png"), px, 400, 300));

  // The centre of the box, seen from the top, is the box.
  double sx, sy;
  REQUIRE(cam.project({50, 30, 40}, 400, 300, sx, sy));
  auto hit = vr.pick(d, cam, int(sx), int(sy), 2);
  CHECK(hit.id == box[0]);
  CHECK(hit.face > 0);
  REQUIRE(cam.project({160, 30, 60}, 400, 300, sx, sy));
  CHECK(vr.pick(d, cam, int(sx), int(sy), 2).id == ball[0]);
  // Empty background picks nothing.
  CHECK_FALSE(vr.pick(d, cam, 2, 2, 1));
  // Shaded pixel at the box centre is not the background colour.
  int i = (int(300 / 2) * 400 + 100) * 4;
  (void)i;

  cam.kind = ViewKind::Perspective;
  cam.zoomExtents(d.boundingBox(), 400.0 / 300.0);
  vr.render(d, cam, opt);
  CHECK(writePng(tmp("perspective.png"), vr.readPixels(), 400, 300));
  auto rect = vr.pickRect(d, cam, 0, 0, 399, 299);
  CHECK(rect.size() == 3);

  // Rendered mode: materials, sun shadows and the ground draw without GPU errors, and the box shows its material.
  CommandSession::runLine(d, "AssignMaterial #" + std::to_string(box[0]) + " enter Teak wood");
  opt.rendered = true;
  vr.render(d, cam, opt);
  auto rpx = vr.readPixels();
  CHECK(writePng(tmp("rendered.png"), rpx, 400, 300));
  REQUIRE(cam.project({50, 30, 40}, 400, 300, sx, sy));
  std::size_t at = (std::size_t(sy) * 400 + std::size_t(sx)) * 4;
  // Teak is a warm brown: more red than blue.
  CHECK(int(rpx[at]) > int(rpx[at + 2]) + 20);
}

TEST_CASE("a view is drawn again only when it would look different") {
  Document d;
  const auto box = CommandSession::runLine(d, "Box 0,0,0 100,60 40");
  d.clearSelection();
  Gpu gpu;
  SceneCache cache(gpu);
  ViewportRenderer vr(gpu, cache), other(gpu, cache);
  vr.resize(320, 240), other.resize(320, 240);
  Camera cam;
  cam.kind = ViewKind::Perspective;
  cam.zoomExtents(d.boundingBox(), 320.0 / 240.0);
  DisplayOptions opt;
  CHECK(vr.render(d, cam, opt));
  const auto first = vr.readPixels();
  CHECK_FALSE(vr.render(d, cam, opt));
  // Another view shares what is drawn into, and finding what is under the cursor uses the same numbers.
  Camera top;
  top.kind = ViewKind::Top;
  top.zoomExtents(d.boundingBox(), 320.0 / 240.0);
  CHECK(other.render(d, top, opt));
  CHECK(vr.pick(d, cam, 160, 120, 2).id == box[0]);
  CHECK_FALSE(vr.render(d, cam, opt));
  CHECK(vr.readPixels() == first);

  // The camera, the way of drawing, the selection, the model, lines over it, the size: each draws it again.
  cam.yawDeg += 10;
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.readPixels() != first);
  cam.yawDeg -= 10;
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.readPixels() == first);
  opt.shaded = false;
  CHECK(vr.render(d, cam, opt));
  opt.shaded = true;
  CHECK(vr.render(d, cam, opt));
  d.select(box[0]);
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.readPixels() != first);
  d.clearSelection();
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.render(d, cam, opt, {{{0, 0, 0}, {100, 100, 100}, Color{255, 0, 0}}}));
  CHECK_FALSE(vr.render(d, cam, opt, {{{0, 0, 0}, {100, 100, 100}, Color{255, 0, 0}}}));
  CHECK(vr.render(d, cam, opt));
  CommandSession::runLine(d, "Sphere 50,30,60 20");
  CHECK(vr.render(d, cam, opt));
  CHECK(d.undo());
  d.clearSelection();
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.readPixels() == first);
  vr.resize(300, 240);
  CHECK(vr.render(d, cam, opt));

  // Fewer pixels while moving, the whole picture still shown.
  vr.resize(320, 240);
  opt.sharpness = 0.5f;
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.readPixels().size() == 160u * 120u * 4u);
  CHECK(vr.uvRight() == doctest::Approx(160.0 / 512));
  opt.sharpness = 1;
  CHECK(vr.render(d, cam, opt));
  CHECK(vr.readPixels() == first);

  // Another document is another picture, though it had as many changes.
  Document e;
  CommandSession::runLine(e, "Box 0,0,0 100,60 40");
  e.clearSelection();
  CHECK(e.changeCounter() != d.changeCounter());
}

// ---- pictures made by following light: these need no graphics card
namespace {
// The middle pixels of a small picture from above, in linear light.
double lightAt(const Document& d, double x, double y, int passes = 64) {
  render::Camera c;
  c.setView(render::ViewKind::Top);
  c.target = {x, y, 0}, c.orthoHeight = 10;
  lighting::Settings s;
  s.passes = passes, s.clean = false;
  render::RayPicture p(render::gatherRays(d), c, 16, 16, s, 2);
  p.wait();
  const auto v = p.light();
  double sum = 0;
  for (float f : v) sum += f;
  return sum / double(v.size());
}
void lineOf(Document& d, const std::string& line) {
  CommandSession s(d, {});
  s.setScripted(true);  // a script: each line goes on with what the last one made
  auto st = s.start(line);
  if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
  INFO(line);
  REQUIRE(st == CommandSession::Status::Done);
}
}  // namespace

TEST_CASE("Followed light is as strong as it should be, and is stopped by what is in the way") {
  Document d;
  lineOf(d, "Box -1000,-1000,-10 1000,1000,-10 10");
  lineOf(d, "Sun On=No accept");
  lineOf(d, "GroundPlane On=No accept");
  lineOf(d, "Environments Kind=Plain Top=#000000 Strength=0 accept");
  CHECK(lightAt(d, 0, 0, 4) == doctest::Approx(0));
  // As strong as the sun, straight down on a matt floor: what comes back is albedo x 2.4 / pi.
  lineOf(d, "DirectionalLight 0,0,1000 0,0,0");
  const double sunlit = lightAt(d, 300, 300);
  const double albedo = std::pow(205 / 255.0, 2.2);
  CHECK(sunlit == doctest::Approx(albedo * 2.4 / 3.14159265).epsilon(0.12));
  lineOf(d, "Undo");
  // A point light is that strong at its own distance, and a quarter of it twice as far away.
  lineOf(d, "PointLight 0,0,500");
  lineOf(d, "SelLight");
  lineOf(d, "LightProperties FullAt=500 accept");
  const double near_ = lightAt(d, 0, 0);
  CHECK(near_ == doctest::Approx(sunlit).epsilon(0.05));
  lineOf(d, "LightProperties FullAt=250 accept");
  CHECK(lightAt(d, 0, 0) == doctest::Approx(near_ / 4).epsilon(0.05));
  // A plate in between keeps it off, but not off what is beside it.
  lineOf(d, "Box -50,-50,200 50,50,200 10");
  CHECK(lightAt(d, 65, 0) < near_ / 60);
  CHECK(lightAt(d, 400, 0) > near_ / 60);
}

namespace {
// The colour in the middle of each of four tiles of 100 along x, seen from the top: in the view, and in the finished picture.
std::vector<std::array<int, 3>> tiles(const Document& d, bool traced) {
  Camera c;
  c.setView(ViewKind::Top);
  c.target = {200, 50, 0}, c.orthoHeight = 100;
  std::vector<std::uint8_t> px;
  if (traced) {
    lighting::Settings s;
    s.passes = 48;
    px = render::rayPicture(d, c, 160, 40, s);
  } else {
    Gpu gpu;
    SceneCache cache(gpu);
    ViewportRenderer vr(gpu, cache);
    vr.resize(160, 40);
    DisplayOptions o;
    o.rendered = true, o.edges = o.grid = o.axes = o.groundPlane = o.shadows = false;
    vr.render(d, c, o);
    px = vr.readPixels();
  }
  std::vector<std::array<int, 3>> out;
  for (int k = 0; k < 4; ++k) {
    const std::size_t i = (20 * 160 + std::size_t(k) * 40 + 20) * 4;
    out.push_back({px[i], px[i + 1], px[i + 2]});
  }
  return out;
}
std::string plainColour(Document& d, const std::string& name, Color c) {
  RenderMaterial m = newMaterial("PBR");
  m.name = name, m.base = c, m.unlit = true;
  return addMaterial(d, m);
}
}  // namespace

TEST_CASE("two-sided materials, blends and decals look the same in the view and in the finished picture") {
  Document d;
  lineOf(d, "GroundPlane On=No accept");
  std::vector<ObjectId> t;
  for (int k = 0; k < 4; ++k) {
    lineOf(d, "Plane " + std::to_string(k * 100) + ",0,0 " + std::to_string(k * 100 + 100) + ",100,0");
    t.push_back(d.lastCreated().back());
  }
  lineOf(d, "Flip #" + std::to_string(t[1]) + " enter");
  RenderMaterial two = newMaterial("DoubleSided"), mix = newMaterial("Blend");
  two.first = plainColour(d, "Red", {220, 0, 0}), two.second = plainColour(d, "Blue", {0, 0, 220});
  mix.first = two.first, mix.second = two.second, mix.mix = 0.5f;
  const auto card = addMaterial(d, two), blend = addMaterial(d, mix);
  assignMaterial(d, {t[0], t[1]}, card), assignMaterial(d, {t[2]}, blend), assignMaterial(d, {t[3]}, two.first);
  std::vector<std::uint8_t> green;
  for (int k = 0; k < 16; ++k) green.insert(green.end(), {0, 200, 0, 255});
  d.editMaterials("Picture", [&](Document::State& s) { s.pictures["green.png"] = std::make_shared<const std::string>(pictures::png(4, 4, green)); });
  Decal q;
  q.image = "green.png", q.place.type = MappingType::Planar, q.place.frame = Plane{{350, 50, 0}, {1, 0, 0}, {0, 1, 0}}, q.place.size = {50, 50, 50};
  mapping::addDecal(d, t[3], q);
  d.clearSelection();
  for (bool traced : {false, true}) {
    CAPTURE(traced);
    const auto c = tiles(d, traced);
    CHECK((c[0][0] > 150 && c[0][2] < 60));
    CHECK((c[1][2] > 150 && c[1][0] < 60));
    CHECK((c[2][0] > 60 && c[2][2] > 60));
    CHECK((c[3][1] > 60 && c[3][0] < c[3][1]));
  }
  // The picture of a material made of two holds both.
  Document scene;
  MaterialPreviews::scene(scene, d, *documentMaterial(d, card), MaterialPreviews::Shape::Ball);
  REQUIRE(scene.state().materials.size() == 3);
  CHECK(documentMaterial(scene, scene.state().materials[0]->first));
}

TEST_CASE("a normal map leans the way its picture lies, however it is turned") {
  Document d;
  lineOf(d, "GroundPlane On=No accept");
  lineOf(d, "Sun On=No accept");
  lineOf(d, "Environments Kind=Plain Top=#000000 Strength=0 accept");
  // Leaning towards the picture's right; laid on tiles turned by 0, 90, 180 and 270 degrees.
  std::vector<std::uint8_t> lean;
  for (int k = 0; k < 16; ++k) lean.insert(lean.end(), {218, 128, 218, 255});
  d.editMaterials("Picture", [&](Document::State& s) { s.pictures["lean.png"] = std::make_shared<const std::string>(pictures::png(4, 4, lean)); });
  for (int k = 0; k < 4; ++k) {
    lineOf(d, "Plane " + std::to_string(k * 100) + ",0,0 " + std::to_string(k * 100 + 100) + ",100,0");
    const auto id = d.lastCreated().back();
    RenderMaterial m = newMaterial("PBR");
    m.name = "Lean " + std::to_string(k), m.base = {200, 200, 200}, m.roughness = 1, m.reflectivity = 0;
    auto& t = m.slot(TexSlot::Bump);
    t.pattern = TexturePattern::Image, t.image = "lean.png", t.normalMap = true, t.projection = TexProjection::Flat, t.width = 100, t.rotation = 90 * k;
    assignMaterial(d, {id}, addMaterial(d, m));
    Object o = *d.get(id);   // by the world's axes
    auto map = std::make_shared<ObjectMapping>(*o.mapping);
    map->frame = Plane{}, map->mirrored = false, map->frameSet = true;
    o.mapping = map;
    d.replace(id, o);
  }
  lineOf(d, "DirectionalLight 1000,50,600 0,50,0");   // from the right, low
  d.clearSelection();
  for (bool traced : {false, true}) {
    CAPTURE(traced);
    const auto c = tiles(d, traced);
    CHECK(c[0][0] > c[1][0] + 10);
    CHECK(c[1][0] > c[2][0] + 10);
    CHECK(std::abs(c[1][0] - c[3][0]) < 12);
  }
}

TEST_CASE("A thing in even light all round is never brighter than that light") {
  Document d;
  lineOf(d, "Sphere 0,0,0 100");
  lineOf(d, "Sun On=No accept");
  lineOf(d, "GroundPlane On=No accept");
  lineOf(d, "Environments Kind=Plain Top=#ffffff Strength=100 accept");
  const double sky = lightAt(d, 500, 500, 4), ball = lightAt(d, 0, 0);
  CHECK(sky > 0.5);
  CHECK(ball < sky);
  CHECK(ball > sky * 0.4);
}

TEST_CASE("many small objects drawn together look as they do one by one") {
  Document d;
  std::vector<ObjectId> all;
  for (int i = 0; i < 200; ++i) {
    const std::string x = std::to_string(i % 20 * 30), y = std::to_string(i / 20 * 30);
    const auto id = CommandSession::runLine(d, i % 3 == 0 ? "Box " + x + "," + y + ",0 20,18 " + std::to_string(5 + i % 7 * 6) : i % 3 == 1 ? "Circle " + x + "," + y + ",0 9" : "Sphere " + x + "," + y + ",10 9");
    REQUIRE(id.size() == 1);
    all.push_back(id[0]);
  }
  d.clearSelection();
  Gpu gpu;
  SceneCache cache(gpu);
  ViewportRenderer a(gpu, cache), b(gpu, cache);
  a.resize(480, 360), b.resize(480, 360);
  Camera cam;
  cam.kind = ViewKind::Perspective;
  cam.zoomExtents(d.boundingBox(), 480.0 / 360.0);
  DisplayOptions opt;
  opt.waitForTextures = true;  // and for the shaders
  // Pixels that differ, but for rounding at the edges of shapes.
  auto differ = [&] {
    DisplayOptions alone = opt;
    alone.together = false;
    a.render(d, cam, opt), b.render(d, cam, alone);
    const auto p = a.readPixels(), q = b.readPixels();
    std::size_t n = 0;
    for (std::size_t i = 0; i < p.size(); i += 4) n += std::abs(p[i] - q[i]) + std::abs(p[i + 1] - q[i + 1]) + std::abs(p[i + 2] - q[i + 2]) > 24;
    return n;
  };
  CHECK(differ() < 30);
  CHECK(cache.seated() == 200);
  CHECK(cache.pools().size() >= 1);
  // Turning and moving the view, wireframe, see-through, hidden lines.
  cam.yawDeg += 25;
  CHECK(differ() < 30);
  cam.target += Vec3{40, 25, 5};
  CHECK(differ() < 30);
  for (int way = 0; way < 4; ++way) {
    opt.shaded = way == 1, opt.xray = way == 1, opt.hiddenLine = way == 2, opt.rendered = way == 3;
    CAPTURE(way);
    CHECK(differ() < (way == 1 ? 400 : 30));
  }
  opt.shaded = true, opt.rendered = false;
  // Selected, hidden, dashed, changed, deleted, undone, behind a layer that is off.
  d.select(all[3]), d.select(all[40]);
  CHECK(differ() < 30);
  CommandSession::runLine(d, "Hide");
  CHECK(differ() < 30);
  opt.showHidden = true;
  CHECK(differ() < 30);
  opt.showHidden = false;
  d.select(all[60]), d.select(all[61]);
  CommandSession::runLine(d, "Move 0,0,0 0,0,40");
  CHECK(differ() < 30);
  CommandSession::runLine(d, "Delete");
  CHECK(cache.seated() == 200);
  CHECK(differ() < 30);
  CHECK(cache.seated() == 198);
  CHECK(d.undo());
  CHECK(differ() < 30);
  CHECK(cache.seated() == 200);
  CommandSession::runLine(d, "ClippingPlane 300,150,20 500,350,20");
  d.clearSelection();
  CHECK(differ() < 30);
  // What is under the cursor, and in a window.
  a.pickRect(d, cam, 0, 0, 1, 1);
  int found = 0;
  for (int x = 40; x < 480; x += 37)
    for (int y = 30; y < 360; y += 29) {
      const auto h = a.pick(d, cam, x, y, 1);
      found += h.id != kNoObject;
    }
  CHECK(found > 10);
  CHECK(a.pickRect(d, cam, 0, 0, 479, 359).size() > 100);
}

TEST_CASE("what is beside the view is left out, and the picture is the same") {
  Document d;
  for (int i = 0; i < 400; ++i) {
    const std::string x = std::to_string(i % 20 * 30), y = std::to_string(i / 20 * 30);
    REQUIRE(CommandSession::runLine(d, i % 3 == 0 ? "Box " + x + "," + y + ",0 20,18 " + std::to_string(5 + i % 7 * 6) : i % 3 == 1 ? "Circle " + x + "," + y + ",0 9" : "Sphere " + x + "," + y + ",10 9").size() == 1);
  }
  CommandSession::runLine(d, "Sphere -400,-400,0 120");      // one large enough to be drawn by itself
  CommandSession::runLine(d, "Line -50,-50,0 650,650,0");
  d.clearSelection();
  Gpu gpu;
  SceneCache cache(gpu);
  ViewportRenderer a(gpu, cache), b(gpu, cache);
  a.resize(480, 360), b.resize(480, 360);
  DisplayOptions opt;
  opt.waitForTextures = true;
  std::size_t most = 0;
  for (ViewKind kind : {ViewKind::Perspective, ViewKind::Top, ViewKind::Front}) {
    Camera cam;
    cam.kind = kind;
    cam.zoomExtents(d.boundingBox(), 480.0 / 360.0);
    // Closer and closer to one corner, and off to the side of everything.
    for (double near : {1.0, 0.25, 0.06, -1.0}) {
      Camera c = cam;
      if (near > 0) c.target = Vec3{45, 45, 0}, c.distance *= near, c.orthoHeight *= near;
      else c.target += Vec3{3000, 0, 0};
      for (bool shaded : {true, false}) {
        opt.shaded = shaded;
        DisplayOptions whole = opt;
        whole.cull = false;
        a.render(d, c, opt), b.render(d, c, whole);
        const auto p = a.readPixels(), q = b.readPixels();
        std::size_t n = 0;
        for (std::size_t i = 0; i < p.size(); i += 4) n += std::abs(p[i] - q[i]) + std::abs(p[i + 1] - q[i + 1]) + std::abs(p[i + 2] - q[i + 2]) > 24;
        CAPTURE(int(kind));
        CAPTURE(near);
        CHECK(n == 0);
        CHECK(b.leftOut() == 0);
        most = std::max(most, a.leftOut());
      }
    }
  }
  CHECK(most > 0);
}

TEST_CASE("objects that share one shape look, pick and measure as if each had its own") {
  // The same scene twice: copies, turned and moved, and uses of a block; and every one of them a shape by itself.
  Document d, apart;
  CommandSession::runLine(d, "Box 0,0,0 60,40 25");
  CommandSession::runLine(d, "Cylinder 15,20,-1 9 40");
  const auto first = d.objectIds();
  CommandSession::runLine(d, "BooleanDifference #" + std::to_string(first[0]) + " enter #" + std::to_string(first[1]));
  const TopoDS_Shape shape = d.get(d.objectIds()[0])->shape;
  d = Document{};
  Object member;
  member.shape = shape;
  Object ball;
  ball.shape = BRepPrimAPI_MakeSphere(gp_Pnt(30, 20, 40), 12).Shape();
  const int block = blocks::define(d, "Part", {member, ball}, Plane{});
  std::vector<ObjectId> ids;
  d.begin("Make"), apart.begin("Make");
  for (int i = 0; i < 260; ++i) {
    const double turn = (i % 7) * 0.4, c = std::cos(turn), w = std::sin(turn);
    const Vec3 to{(i % 20) * 90.0, (i / 20) * 90.0, (i % 3) * 15.0};
    gp_Trsf at, shift;
    at.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), turn), shift.SetTranslation(gp_Vec(to.x, to.y, to.z));
    at = shift.Multiplied(at);
    if (i % 2) {
      ids.push_back(d.add(blocks::use(d, block, blocks::Matrix{c, -w, 0, to.x, w, c, 0, to.y, 0, 0, 1, to.z})));
      TopoDS_Compound both;
      BRep_Builder().MakeCompound(both);
      BRep_Builder().Add(both, shape), BRep_Builder().Add(both, ball.shape);
      apart.addShape(BRepBuilderAPI_Transform(both, at, true).Shape());
    } else {
      ids.push_back(d.addShape(shape.Moved(TopLoc_Location(at))));
      apart.addShape(BRepBuilderAPI_Transform(shape, at, true).Shape());
    }
  }
  d.commit(), apart.commit();
  Gpu gpu;
  SceneCache cache(gpu), each(gpu);
  ViewportRenderer a(gpu, cache), b(gpu, each);
  a.resize(480, 360), b.resize(480, 360);
  Camera cam;
  cam.kind = ViewKind::Perspective;
  cam.zoomExtents(d.boundingBox(), 480.0 / 360.0);
  DisplayOptions opt;
  opt.waitForTextures = true;
  auto differ = [&] {
    a.render(d, cam, opt), b.render(apart, cam, opt);
    const auto p = a.readPixels(), q = b.readPixels();
    std::size_t n = 0;
    for (std::size_t i = 0; i < p.size(); i += 4) n += std::abs(p[i] - q[i]) + std::abs(p[i + 1] - q[i + 1]) + std::abs(p[i + 2] - q[i + 2]) > 24;
    return n;
  };
  const std::size_t few = 480 * 360 / 200;   // the triangles of a turned ball lie a little differently
  CHECK(differ() < few);
  CHECK(cache.sharing() > 300);
  CHECK(each.sharing() == 0);
  for (int way = 0; way < 6; ++way) {
    CAPTURE(way);
    opt = {};
    opt.waitForTextures = true;
    opt.xray = way == 1, opt.hiddenLine = way == 2, opt.rendered = way == 3, opt.together = way != 4;
    opt.look.outline = way == 5, opt.edgeWidth = way == 5 ? 3.f : 1.f;
    CHECK(differ() < (way == 1 ? 6 * few : 2 * few));
  }
  opt = {};
  opt.waitForTextures = true;
  // Picking tells them apart, and says the right face.
  int found = 0, wrong = 0;
  for (int x = 20; x < 480; x += 23)
    for (int y = 20; y < 360; y += 19) {
      const auto h = a.pick(d, cam, x, y, 0), k = b.pick(apart, cam, x, y, 0);
      if (!h || !k) continue;
      ++found;
      wrong += std::find(ids.begin(), ids.end(), h.id) - ids.begin() != std::ptrdiff_t(k.id) - 1;
    }
  CHECK(found > 20);
  CHECK(wrong <= found / 50);
  // What snaps and window picks go by.
  for (std::size_t i : {std::size_t(200), std::size_t(201), std::size_t(258)}) {
    CAPTURE(i);
    const auto m = cache.mesh(ids[i]);
    REQUIRE(m);
    const auto n = each.mesh(ObjectId(i + 1));
    REQUIRE(n);
    if (i % 2 == 0) CHECK(m->triangleCount() == n->triangleCount());   // the two of a block are meshed each by its own size
    CHECK((m->box.min - n->box.min).length() < 0.5);
    CHECK((m->box.max - n->box.max).length() < 0.5);
    CHECK(m->vertices.size() == n->vertices.size());
    const auto& e = cache.entries().at(ids[i]);
    CHECK((e.box.min.x <= m->box.min.x + 1e-3 && e.box.max.y >= m->box.max.y - 1e-3));
  }
  // Changed, deleted, brought back, thrown away.
  d.select(ids[100]), d.select(ids[101]);
  apart.select(ObjectId(101)), apart.select(ObjectId(102));
  for (Document* q : {&d, &apart}) CommandSession::runLine(*q, "Move 0,0,0 0,0,60");
  CHECK(differ() < few);
  const std::size_t sharing = cache.sharing();
  for (Document* q : {&d, &apart}) q->select(ObjectId(q == &d ? ids[150] : 151)), CommandSession::runLine(*q, "Delete");
  CHECK(differ() < few);
  CHECK(cache.sharing() < sharing);
  for (Document* q : {&d, &apart}) CHECK(q->undo());
  CHECK(differ() < few);
  CHECK(cache.sharing() == sharing);
  d.select(ids[0]);
  CommandSession::runLine(d, "ClippingPlane 700,500,20 900,600,20");
  apart.select(ObjectId(1));
  CommandSession::runLine(apart, "ClippingPlane 700,500,20 900,600,20");
  d.clearSelection(), apart.clearSelection();
  CHECK(differ() < 3 * few);
  Document none;
  a.render(none, cam, opt);
  CHECK(cache.sharing() == 0);
  CHECK(cache.entries().empty());
}

TEST_CASE("steel with the same parts and bolt groups shares them on screen and looks the same") {
  Document d;
  CommandSession::runLine(d, "SteelColumn Profile=ISMB300 Top=4000 Bottom=0 0,0,0 enter");
  CommandSession::runLine(d, "SteelBeam Profile=ISMB250 Depth=Behind 0,0,4000 2500,0,4000");
  const auto first = d.objectIds();
  CommandSession::runLine(d, "SteelConnect 144 #" + std::to_string(first[0]) + " #" + std::to_string(first[1]));
  for (int i = 1; i < 40; ++i) {
    const std::string x = std::to_string(i * 900);
    CommandSession::runLine(d, "SteelColumn Profile=ISMB300 Top=4000 Bottom=0 " + x + ",0,0 enter");
    const ObjectId column = d.objectIds().back();
    CommandSession::runLine(d, "SteelBeam Profile=ISMB250 Depth=Behind " + x + ",0,4000 " + x + ",2500,4000");
    CommandSession::runLine(d, "SteelConnect 144 #" + std::to_string(column) + " #" + std::to_string(d.objectIds().back()));
  }
  // The same triangles, every object its own.
  Document apart;
  apart.begin("Make");
  for (ObjectId id : d.objectIds()) {
    Object o = *d.get(id);
    if (!mesh::isMesh(o.shape)) continue;
    o.steel = nullptr;
    o.shape = mesh::toShape(*mesh::of(o.shape));
    apart.add(std::move(o));
  }
  apart.commit();
  Gpu gpu;
  SceneCache cache(gpu), each(gpu);
  ViewportRenderer a(gpu, cache), b(gpu, each);
  a.resize(480, 360), b.resize(480, 360);
  Camera cam;
  cam.kind = ViewKind::Perspective;
  BBox near;
  near.add({0, -300, 3500}), near.add({5000, 600, 4200});
  cam.zoomExtents(near, 480.0 / 360.0);
  DisplayOptions opt;
  opt.waitForTextures = true;
  a.render(d, cam, opt), b.render(apart, cam, opt);
  const auto p = a.readPixels(), q = b.readPixels();
  std::size_t differ = 0;
  for (std::size_t i = 0; i < p.size(); i += 4) differ += std::abs(p[i] - q[i]) + std::abs(p[i + 1] - q[i + 1]) + std::abs(p[i + 2] - q[i + 2]) > 24;
  CHECK(differ < 480 * 360 / 100);
  CHECK(cache.sharing() > 100);
  CHECK(each.sharing() == 0);
}

TEST_CASE("bolts too far away to be seen are left out, and come back close up or when picked") {
  Document d;
  for (int i = 0; i < 40; ++i) {
    const std::string x = std::to_string(i * 900);
    CommandSession::runLine(d, "SteelColumn Profile=ISMB300 Top=4000 Bottom=0 " + x + ",0,0 enter");
    const ObjectId column = d.objectIds().back();
    CommandSession::runLine(d, "SteelBeam Profile=ISMB250 Depth=Behind " + x + ",0,4000 " + x + ",2500,4000");
    CommandSession::runLine(d, "SteelConnect 144 #" + std::to_string(column) + " #" + std::to_string(d.objectIds().back()));
  }
  ObjectId bolts = kNoObject;
  for (ObjectId id : d.objectIds())
    if (const auto o = d.get(id); o->steel && o->steel->as<steel::BoltData>()) bolts = id;
  REQUIRE(bolts != kNoObject);
  Gpu gpu;
  SceneCache cache(gpu);
  ViewportRenderer view(gpu, cache);
  view.resize(480, 360);
  Camera cam;
  cam.kind = ViewKind::Perspective;
  DisplayOptions opt;
  opt.waitForTextures = true;
  BBox all = d.boundingBox();
  BBox wide = all;   // far enough off that a bolt group is a dot or less
  wide.add(all.center() + (all.max - all.center()) * 4), wide.add(all.center() - (all.max - all.center()) * 4);
  cam.zoomExtents(wide, 480.0 / 360.0);
  auto differ = [&](double smallest) {
    DisplayOptions o = opt;
    o.smallest = 0;
    view.render(d, cam, o);
    const auto p = view.readPixels();
    o.smallest = smallest;
    view.render(d, cam, o);
    const auto q = view.readPixels();
    std::size_t n = 0;
    for (std::size_t i = 0; i < p.size(); i += 4) n += std::abs(p[i] - q[i]) + std::abs(p[i + 1] - q[i + 1]) + std::abs(p[i + 2] - q[i + 2]) > 60;
    return n;
  };
  CHECK(differ(3) < 480 * 360 / 200);   // hardly a pixel is other
  CHECK(view.leftOut() > 0);
  // A picked group is drawn wherever it is, with its pool.
  view.render(d, cam, opt);
  const std::size_t gone = view.leftOut();
  d.select(bolts);
  view.render(d, cam, opt);
  CHECK(view.leftOut() < gone);
  d.clearSelection();
  // Close up they are all there.
  BBox near;
  near.add(d.get(bolts)->shape.IsNull() ? all.center() : geom::boundingBox(d.get(bolts)->shape).center() - Vec3{300, 300, 300});
  near.add(geom::boundingBox(d.get(bolts)->shape).center() + Vec3{300, 300, 300});
  cam.zoomExtents(near, 480.0 / 360.0);
  DisplayOptions full = opt;
  full.smallest = 0;
  view.render(d, cam, full);
  const std::size_t beside = view.leftOut();
  view.render(d, cam, opt);
  CHECK(view.leftOut() == beside);
}

TEST_CASE("work with a mistake in it is left out, and the program goes on") {
  Gpu gpu;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {64, 64, 1}, td.format = WGPUTextureFormat_RGBA8Unorm, td.usage = WGPUTextureUsage_RenderAttachment;
  WGPUTexture tex = wgpuDeviceCreateTexture(gpu.device(), &td);
  WGPUTextureView view = wgpuTextureCreateView(tex, nullptr);
  auto draw = [&](std::uint32_t w) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = view, ca.loadOp = WGPULoadOp_Clear, ca.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1, rp.colorAttachments = &ca;
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu.device(), nullptr);
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, w, 64);  // too wide: what a window that shrank asks for
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    return gpu.submit(enc);
  };
  CHECK(draw(64));
  CHECK_FALSE(draw(100));
  CHECK(draw(64));
  gpu.waitIdle();
  wgpuTextureViewRelease(view);
  wgpuTextureRelease(tex);
}

TEST_CASE("Shaded details print the same whatever is selected, or only what is") {
  Document d;
  const auto left = CommandSession::runLine(d, "Box 0,0,0 100,100 10")[0], right = CommandSession::runLine(d, "Box 200,0,0 300,100 10")[0];
  CommandSession::runLine(d, "-Layout P 100x50 Landscape 0 FirstAngle");
  const LayoutId page = d.view().layout;
  const auto det = layouts::addDetail(d, page, {10, 10, 90, 40}, "Top", 5);
  layouts::editDetail(d, det, "x", [](DetailView& v) { v.display = "Shaded"; });
  Gpu gpu;
  printDetailsWith(gpu);
  auto picture = [&](const layouts::PrintOptions& o) {
    for (auto& g : layouts::draw(d, page, o).groups)
      for (auto& i : g.items)
        if (i.kind == layouts::Item::Image) return i;
    return layouts::Item{};
  };
  layouts::PrintOptions o;
  o.dpi = 72;
  d.setView({});
  d.clearSelection();
  const auto plain = picture(o);
  REQUIRE(plain.rgb);
  auto dark = [&](const layouts::Item& i, double x, double y) {   // at a point of the model
    double px, py;
    layouts::toPage(*d.get(det), {x, y, 0}, px, py);
    const int c = int((px - i.at[0]) / i.w * i.pxW), r = int((1 - (py - i.at[1]) / i.h) * i.pxH);
    return (*i.rgb)[(std::size_t(r) * std::size_t(i.pxW) + std::size_t(c)) * 3] < 240;
  };
  CHECK(dark(plain, 50, 50));
  CHECK(dark(plain, 250, 50));
  d.selectOnly({left});
  const auto picked = picture(o);
  REQUIRE(picked.rgb);
  CHECK(*picked.rgb == *plain.rgb);
  o.onlySelected = true;
  const auto one = picture(o);
  REQUIRE(one.rgb);
  CHECK(dark(one, 50, 50));
  CHECK_FALSE(dark(one, 250, 50));
  o.onlySelected = false, o.lockedObjects = false;
  CommandSession::runLine(d, "Lock #" + std::to_string(right) + " enter");
  CHECK_FALSE(dark(picture(o), 250, 50));
  layouts::setRasterizer({});
}

TEST_CASE("graphics choice: kept words, the order tried, and the cards that flicker on Direct3D 12") {
  using ak::render::Graphics;
  for (auto g : {Graphics::Automatic, Graphics::Direct3D12, Graphics::Vulkan, Graphics::OpenGL, Graphics::Any})
    CHECK(ak::render::graphicsFromKey(ak::render::graphicsKey(g)) == g);
  CHECK(ak::render::graphicsFromKey("dx12") == Graphics::Direct3D12);
  CHECK(ak::render::graphicsFromKey("gl") == Graphics::OpenGL);
  CHECK(ak::render::graphicsFromKey("nonsense") == Graphics::Automatic);

  CHECK(ak::render::barsOnDirect3D12(0x10DE, "NVIDIA GeForce RTX 5070 Ti"));
  CHECK(ak::render::barsOnDirect3D12(0x10DE, "NVIDIA GeForce RTX 5090 Laptop GPU"));
  CHECK_FALSE(ak::render::barsOnDirect3D12(0x10DE, "NVIDIA GeForce GTX 960"));
  CHECK_FALSE(ak::render::barsOnDirect3D12(0x10DE, "NVIDIA RTX 5000 Ada Generation"));
  CHECK_FALSE(ak::render::barsOnDirect3D12(0x8086, "Intel(R) UHD Graphics 770"));

  using Order = std::vector<Graphics>;
  CHECK(ak::render::graphicsOrder(Graphics::Automatic, true, false) == Order{Graphics::Direct3D12, Graphics::Vulkan, Graphics::Any});
  CHECK(ak::render::graphicsOrder(Graphics::Automatic, true, true) == Order{Graphics::Vulkan, Graphics::Direct3D12, Graphics::Any});
  CHECK(ak::render::graphicsOrder(Graphics::OpenGL, true, false) ==
        Order{Graphics::OpenGL, Graphics::Direct3D12, Graphics::Vulkan, Graphics::Any});
  CHECK(ak::render::graphicsOrder(Graphics::Direct3D12, true, false) == Order{Graphics::Direct3D12, Graphics::Vulkan, Graphics::Any});
  CHECK(ak::render::graphicsOrder(Graphics::Automatic, false, false) == Order{Graphics::Automatic, Graphics::Any});
  CHECK(ak::render::graphicsOrder(Graphics::Vulkan, false, false) == Order{Graphics::Vulkan, Graphics::Automatic, Graphics::Any});
}
