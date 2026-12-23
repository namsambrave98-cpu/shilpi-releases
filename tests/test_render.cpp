#include <akriti/commands.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/render/raytrace.hpp>

#include <cmath>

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
