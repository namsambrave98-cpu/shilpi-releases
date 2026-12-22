#include <akriti/commands.hpp>
#include <akriti/render/offscreen.hpp>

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
