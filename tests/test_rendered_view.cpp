// The Rendered view: edges in their colours, naked edges, finer meshes, and a still view that is evened out. And the
// way from one scene to the next.
#include "../app/src/scene_path.hpp"

#include <akriti/commands.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/render/viewport.hpp>

#include <doctest.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <thread>

#include "test_tmp.hpp"

using namespace ak;
using namespace ak::render;

namespace {
constexpr int W = 400, H = 300;
struct Stage {
  Document doc;
  Gpu gpu;
  SceneCache cache{gpu};
  ViewportRenderer vr{gpu, cache};
  Camera cam;
  DisplayOptions opt;
  explicit Stage(const std::vector<std::string>& lines) {
    for (auto& l : lines) REQUIRE(!CommandSession::runLine(doc, l).empty());
    doc.clearSelection();
    vr.resize(W, H);
    cam.kind = ViewKind::Perspective;
    cam.zoomExtents(doc.boundingBox(), double(W) / H);
    opt.rendered = opt.renderedEdges = true, opt.grid = opt.axes = false, opt.waitForTextures = true;
    opt.isocurves = false, opt.edgeColor = Color{0, 0, 0}, opt.edgesOwnColor = false;
  }
  int count(const char* name, const std::function<bool(int, int, int)>& is) {
    vr.render(doc, cam, opt);
    const auto px = vr.readPixels();
    CHECK(writePng(std::string(AKRITI_TEST_TMP) + "/" + name + ".png", px, W, H));
    int n = 0;
    for (std::size_t i = 0; i + 3 < px.size(); i += 4) n += is(px[i], px[i + 1], px[i + 2]);
    return n;
  }
};
bool dark(int r, int g, int b) { return r < 45 && g < 45 && b < 45; }
bool magenta(int r, int g, int b) { return r > 170 && g < 70 && b > 140; }
bool green(int r, int g, int b) { return g > 170 && r < 90 && b < 90; }
}  // namespace

TEST_CASE("Rendered shows edges in black or a colour, and none when they are off") {
  Stage s({"Box 0,0,0 100,60 40"});
  const int black = s.count("edges_black", dark);
  CHECK(black > 200);
  s.opt.edgeColor = Color{0, 220, 0};
  CHECK(s.count("edges_green", green) > 200);
  s.opt.edgeColor = Color{0, 0, 0}, s.opt.edgeWidth = 3;
  CHECK(s.count("edges_wide", dark) > black * 2);
  s.opt.edges = false;
  CHECK(s.count("edges_none", dark) < black / 10);
}

TEST_CASE("Naked edges have a colour of their own, or are hidden, and closed objects have none") {
  Stage s({"Plane 0,0,0 60,60", "Box 100,0,0 160,60 40"});
  CHECK(s.count("naked_as_others", magenta) == 0);
  s.opt.look.naked = 1;
  const int all = s.count("naked_magenta", magenta);
  CHECK(all > 150);
  CHECK(s.count("naked_magenta", dark) > 150);   // the box keeps its own
  s.opt.look.naked = 2;
  CHECK(s.count("naked_hidden", magenta) == 0);
  const int box = s.count("naked_hidden", dark);
  s.opt.look.naked = 0;
  CHECK(s.count("naked_as_others", dark) > box + 60);
  // In Shaded as well, when it is asked for.
  s.opt.rendered = false, s.opt.look.naked = 1;
  CHECK(s.count("naked_shaded", magenta) > 150);
}

TEST_CASE("Seams, smooth edges and outlines come and go on their own") {
  Stage s({"Cylinder 0,0,0 30 80"});
  s.cam.yawDeg = 0;   // the seam is in front
  auto line = [](int r, int g, int b) { return r < 110 && g < 110 && b < 110; };   // it may lie between two pixels
  const int with = s.count("seam", line);
  s.opt.look.seams = false;
  const int without = s.count("no_seam", line);
  CHECK(with > without + 60);
  s.opt.look.outline = true, s.opt.look.outlineColor = Color{0, 220, 0}, s.opt.look.outlineWidth = 2;
  CHECK(s.count("outline", green) > 200);
}

TEST_CASE("Rendered has finer meshes of its own, and Shaded keeps the usual ones") {
  Stage s({"Sphere 0,0,0 100"});
  s.opt.rendered = false;
  s.vr.render(s.doc, s.cam, s.opt);
  const auto shaded = s.vr.readPixels();
  s.opt.rendered = true, s.opt.edges = false, s.opt.groundPlane = false;
  s.vr.render(s.doc, s.cam, s.opt);
  const auto coarse = s.vr.readPixels();
  s.opt.fine = 1;
  s.vr.render(s.doc, s.cam, s.opt);
  const auto fine = s.vr.readPixels();
  CHECK(coarse != fine);

  // Much closer to what it should look like: the same from a mesh finer still.
  s.opt.fine = 2;
  s.vr.render(s.doc, s.cam, s.opt);
  const auto best = s.vr.readPixels();
  auto apart = [&](const std::vector<std::uint8_t>& px) {
    double sum = 0;
    for (std::size_t i = 0; i < px.size(); ++i) sum += std::pow(double(px[i]) - best[i], 2);
    return sum;
  };
  MESSAGE("off by " << apart(coarse) << ", now " << apart(fine));
  CHECK(apart(fine) < apart(coarse) / 2);

  s.opt = DisplayOptions{};
  s.opt.grid = s.opt.axes = false, s.opt.waitForTextures = true, s.opt.isocurves = false, s.opt.edgeColor = Color{0, 0, 0}, s.opt.renderedEdges = true;
  s.vr.render(s.doc, s.cam, s.opt);
  CHECK(s.vr.readPixels() == shaded);
}

TEST_CASE("Finer meshes are made beside the window, and arrive") {
  Stage s({"Torus 0,0,0 100 30"});
  s.opt.waitForTextures = false, s.opt.fine = 1;
  s.vr.render(s.doc, s.cam, s.opt);
  int frames = 0;
  bool asked = false;
  auto rest = [] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); };
  for (; s.vr.warming() && frames < 600; ++frames) rest();
  for (; (s.vr.render(s.doc, s.cam, s.opt) || s.vr.refining()) && frames < 600; ++frames) asked = asked || s.vr.refining(), rest();
  CHECK(asked);
  CHECK(frames < 600);
  const auto later = s.vr.readPixels();
  Stage t({"Torus 0,0,0 100 30"});
  t.opt.fine = 1;
  t.vr.render(t.doc, t.cam, t.opt);
  CHECK(t.vr.readPixels() == later);
  // Changed while one is being made: the new shape is what shows.
  s.cam.distance /= 6;
  s.vr.render(s.doc, s.cam, s.opt);
  CommandSession::runLine(s.doc, "Sphere 0,0,0 60");
  s.doc.undo();
  for (frames = 0; (s.vr.render(s.doc, s.cam, s.opt) || s.vr.refining()) && frames < 600; ++frames) rest();
  CHECK(frames < 600);
}

TEST_CASE("A still Rendered view is evened out, then left alone") {
  Stage s({"Box 0,0,0 100,60 40", "Sphere 160,30,30 30"});
  s.opt.refine = 15;
  CHECK(s.vr.render(s.doc, s.cam, s.opt));
  const auto first = s.vr.readPixels();
  int more = 0;
  for (; s.vr.refining() && more < 50; ++more) CHECK(s.vr.render(s.doc, s.cam, s.opt));
  CHECK(more == 15);
  CHECK_FALSE(s.vr.render(s.doc, s.cam, s.opt));
  const auto last = s.vr.readPixels();
  CHECK(writePng(std::string(AKRITI_TEST_TMP) + "/evened.png", last, W, H));
  // The same picture, only calmer: no part of it lighter or darker as a whole.
  double off = 0;
  for (std::size_t i = 0; i < first.size(); ++i) off += int(last[i]) - int(first[i]);
  CHECK(std::abs(off / double(first.size())) < 1.0);
  CHECK(first != last);
  // Moving starts over, with one plain picture.
  s.cam.yawDeg += 5;
  CHECK(s.vr.render(s.doc, s.cam, s.opt));
  s.cam.yawDeg -= 5;
  CHECK(s.vr.render(s.doc, s.cam, s.opt));
  CHECK(s.vr.readPixels() == first);
  // Shaded is drawn once.
  s.opt.rendered = false, s.opt.refine = 0;
  CHECK(s.vr.render(s.doc, s.cam, s.opt));
  CHECK_FALSE(s.vr.refining());
  CHECK_FALSE(s.vr.render(s.doc, s.cam, s.opt));
}

TEST_CASE("The way from one scene to the next starts and ends where it should, without jumps") {
  Camera a, b;
  a.kind = ViewKind::Perspective, a.yawDeg = 170, a.pitchDeg = 10, a.distance = 100;
  b = a;
  b.yawDeg = -170, b.pitchDeg = 40, b.distance = 10000, b.target = {500, 0, 0};
  for (const bool flat : {false, true}) {
    CAPTURE(flat);
    if (flat) b.setView(ViewKind::Top), b.orthoHeight = 300;
    CHECK(app::cameraBetween(a, b, 0) == a);
    CHECK(app::cameraBetween(a, b, 1) == b);
    Vec3 last = a.forward();
    for (int i = 1; i < 60; ++i) {
      const Vec3 now = app::cameraBetween(a, b, i / 60.0).forward();
      CHECK(last.dot(now) > 0.99);
      last = now;
    }
    CHECK(last.dot(b.forward()) > 0.999);
  }
  // The short way round.
  Camera half = a;
  half.yawDeg = -170;
  CHECK(std::abs(std::remainder(app::cameraBetween(a, half, 0.5).yawDeg - 180, 360)) < 1e-9);
}
