// Scenes: what they keep, what they bring back, and how they get on with named views.
#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/io.hpp>
#include <akriti/scenes.hpp>
#include <akriti/units.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
const std::string kCam = "Perspective 30 20 500 300 35 10 20 30 0 0";
scenes::Scene now(Document& d, const std::string& name, const std::string& camera = kCam) {
  scenes::Scene s;
  s.name = name, s.camera = camera;
  scenes::take(d, s);
  return s;
}
}

TEST_CASE("A scene brings back what was hidden, the layers, the cuts and the sun, in one step") {
  Document d;
  const auto a = run(d, "Box 0,0,0 10,10 10")[0], b = run(d, "Sphere 40,0,0 5")[0];
  const auto cut = run(d, "ClippingPlane -60,-60,8 100,60,8")[0];
  const auto screws = d.addLayer("Screws"), frame = d.addLayer("Frame");
  d.setNote("render.sun", R"({"on":true,"azimuth":120})");
  run(d, "Hide #" + std::to_string(b) + " enter");
  auto first = now(d, "Front");
  first.about = "Without the ball";
  scenes::put(d, first);

  // Everything is changed...
  run(d, "Show");
  run(d, "Hide #" + std::to_string(a) + " enter");
  run(d, "DisableClippingPlane #" + std::to_string(cut) + " enter");
  d.editState("Layers", [&](Document::State& st) {
    for (auto& l : st.layers)
      if (l.id == screws) l.visible = false;
  });
  d.setNote("render.sun", R"({"on":false})");
  const auto later = run(d, "Box 100,0,0 110,10 10")[0];

  // ...and comes back with one step, that one Undo takes away.
  const auto s = scenes::get(d, "Front");
  REQUIRE(s);
  CHECK(s->about == "Without the ball");
  CHECK(scenes::apply(d, *s));
  CHECK(!d.get(a)->hidden);
  CHECK(d.get(b)->hidden);
  CHECK(!d.get(later)->hidden);
  CHECK(clip::isEnabled(*d.get(cut)));
  for (auto& l : d.state().layers) CHECK(l.visible);
  CHECK(d.state().notes.at("render.sun") == R"({"on":true,"azimuth":120})");
  CHECK_FALSE(scenes::apply(d, *s));   // nothing left to do
  d.undo();
  CHECK(d.get(a)->hidden);
  CHECK(!d.get(b)->hidden);
  CHECK(!clip::isEnabled(*d.get(cut)));
  CHECK(d.state().notes.at("render.sun") == R"({"on":false})");

  // Only what it is told to.
  auto only = *s;
  only.keep = scenes::kCamera | scenes::kSections;
  CHECK(scenes::apply(d, only));
  CHECK(d.get(a)->hidden);
  CHECK(clip::isEnabled(*d.get(cut)));
  (void)frame;
}

TEST_CASE("A scene with the current layer off makes another one current") {
  Document d;
  const auto one = d.addLayer("One"), two = d.addLayer("Two");
  d.setCurrentLayer(one);
  d.editState("Layers", [&](Document::State& st) {
    for (auto& l : st.layers)
      if (l.id == two) l.visible = false;
  });
  scenes::put(d, now(d, "Two is off"));
  d.editState("Layers", [&](Document::State& st) {
    for (auto& l : st.layers) l.visible = true;
  });
  d.setCurrentLayer(two);
  CHECK(scenes::apply(d, *scenes::get(d, "Two is off")));
  CHECK(d.state().currentLayer != two);
  for (auto& l : d.state().layers) CHECK(l.visible == (l.id != two));
}

TEST_CASE("Scenes have an order, a pace and names of their own") {
  Document d;
  CHECK(scenes::names(d).empty());
  CHECK(scenes::beside(d, "", 1).empty());
  for (int i = 0; i < 3; ++i) {
    const auto n = scenes::freeName(d);
    CHECK(n == "Scene " + std::to_string(i + 1));
    scenes::put(d, now(d, n));
  }
  scenes::put(d, now(d, "Between"), "Scene 1");
  using L = std::vector<std::string>;
  CHECK(scenes::names(d) == L{"Scene 1", "Between", "Scene 2", "Scene 3"});
  scenes::move(d, "Scene 3", 0);
  CHECK(scenes::names(d) == L{"Scene 3", "Scene 1", "Between", "Scene 2"});
  scenes::move(d, "Scene 3", 99);
  CHECK(scenes::names(d) == L{"Scene 1", "Between", "Scene 2", "Scene 3"});
  scenes::rename(d, "Between", "From above");
  CHECK(scenes::names(d) == L{"Scene 1", "From above", "Scene 2", "Scene 3"});
  CHECK_THROWS(scenes::rename(d, "Scene 1", "Scene 2"));
  CHECK_THROWS(scenes::rename(d, "Scene 1", ""));
  CHECK_THROWS(scenes::rename(d, "Nowhere", "Somewhere"));

  CHECK(scenes::beside(d, "Scene 3", 1) == "Scene 1");
  CHECK(scenes::beside(d, "Scene 1", -1) == "Scene 3");
  auto skip = *scenes::get(d, "From above");
  skip.play = false;
  scenes::put(d, skip);
  CHECK(scenes::beside(d, "Scene 1", 1, true) == "Scene 2");
  CHECK(scenes::beside(d, "Scene 1", 1) == "From above");

  CHECK(scenes::remove(d, "Scene 2"));
  CHECK_FALSE(scenes::remove(d, "Scene 2"));
  CHECK(scenes::names(d) == L{"Scene 1", "From above", "Scene 3"});
  d.undo();
  CHECK(scenes::names(d).size() == 4);

  CHECK(scenes::pace(d) == scenes::Pace{});
  scenes::setPace(d, {0, 5});
  CHECK(scenes::pace(d) == scenes::Pace{0, 5});
  CHECK(scenes::names(d).size() == 4);
}

TEST_CASE("Named views are scenes with only a camera, and scenes are named views") {
  Document d;
  d.setNote("view:Old", kCam);
  d.setNote("viewplane:Old", "0 0 0 1 0 0 0 1 0");
  auto s = scenes::get(d, "Old");
  REQUIRE(s);
  CHECK(s->keep == scenes::kCamera);
  CHECK(s->camera == kCam);
  CHECK(s->layers.empty());
  CHECK_FALSE(scenes::apply(d, *s));
  scenes::put(d, now(d, "New"));
  CHECK(d.state().notes.at("view:New") == kCam);
  CHECK(scenes::names(d).size() == 2);
  scenes::remove(d, "Old");
  CHECK(!d.state().notes.count("viewplane:Old"));
}

TEST_CASE("Scenes are kept in the file, picture and all") {
  Document d;
  run(d, "Box 0,0,0 10,10 10");
  std::string picture;
  for (int i = 0; i < 1000; ++i) picture += char(i * 7 % 256);
  for (std::size_t n : {std::size_t(1), std::size_t(2), std::size_t(3), picture.size()}) {
    auto s = now(d, "Bytes " + std::to_string(n));
    s.picture = picture.substr(0, n), s.keep = scenes::kCamera | scenes::kLook, s.look.mode = "Rendered", s.look.grid = false, s.play = false;
    s.plane = "1 2 3 1 0 0 0 1 0";
    scenes::put(d, s);
  }
  const std::string path = std::string(AKRITI_TEST_TMP) + "/scenes.akr";
  io::saveAkr(d, path);
  Document e;
  io::loadAkr(e, path);
  REQUIRE(scenes::names(e) == scenes::names(d));
  for (auto& n : scenes::names(d)) CHECK(*scenes::get(e, n) == *scenes::get(d, n));
}

TEST_CASE("What a scene brings back is said in words") {
  CHECK(scenes::keepText(scenes::kCamera | scenes::kSun) == "Camera,Sun");
  CHECK(scenes::keepFrom("camera, sun") == unsigned(scenes::kCamera | scenes::kSun));
  CHECK(scenes::keepFrom("All") == unsigned(scenes::kAll));
  CHECK(!scenes::keepFrom("camera moon"));
  CHECK(scenes::keepFrom(scenes::keepText(scenes::kAll)) == unsigned(scenes::kAll));
}
