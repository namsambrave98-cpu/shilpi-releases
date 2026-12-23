// Lights, the sun, and animations.
#include "doctest.h"

#include "temp_file.hpp"

#include <akriti/animation.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/lighting.hpp>

#include <cmath>

using namespace ak;

namespace {
struct Bench {
  Document doc;
  std::string said;
  CommandSession s{doc, [this](const std::string& m) { said += m + "\n"; }};
  ObjectId run(const std::string& line) {
    said.clear();
    auto st = s.start(line);
    if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
    INFO(line << "\n" << said);
    CHECK(st == CommandSession::Status::Done);
    return doc.lastCreated().empty() ? kNoObject : doc.lastCreated().back();
  }
};
std::string id(ObjectId i) { return "#" + std::to_string(i); }
}  // namespace

TEST_CASE("A light keeps its place and direction however it is moved, and is saved") {
  Bench b;
  const auto l = b.run("Spotlight 0,0,0 500 0,0,2000");
  auto s = lighting::read(*b.doc.get(l));
  REQUIRE(s);
  CHECK((s->at - Vec3{0, 0, 2000}).length() < 1e-6);
  CHECK((s->dir - Vec3{0, 0, -1}).length() < 1e-9);
  CHECK(s->cosRim == doctest::Approx(std::cos(std::atan2(500, 2000))));
  CHECK(b.doc.get(l)->kind() == GeomKind::Light);
  const auto& p = *b.doc.get(l)->light;
  CHECK(lighting::strengthAt(p, *s, {0, 0, 0}) == doctest::Approx(1));
  CHECK(lighting::strengthAt(p, *s, {600, 0, 0}) == 0);
  b.run("Rotate3D " + id(l) + " enter 0,0,0 0,1,0 90");
  s = lighting::read(*b.doc.get(l));
  CHECK((s->dir - Vec3{-1, 0, 0}).length() < 1e-6);
  const auto q = b.run("RectangularLight 0,0,1000 400,200,1000 Down");
  b.run("LightProperties " + id(q) + " enter Power=40 Color=2700 accept");
  CHECK(b.doc.get(q)->light->power == 40);
  CHECK(b.doc.get(q)->light->color.r > b.doc.get(q)->light->color.b);
  b.run("PointLight 1,2,3");
  b.run("LinearLight 0,0,0 100,0,0");
  b.run("DirectionalLight 0,0,100 0,0,0");
  b.run("SelLight");
  CHECK(b.doc.selection().size() == 5);
  const std::string f = tempFile("lights.akr");
  io::saveAkr(b.doc, f);
  Document d;
  io::loadAkr(d, f);
  CHECK(lighting::lights(d).size() == 5);
  const auto r = lighting::read(*d.get(q));
  REQUIRE(r);
  CHECK(r->u.length() == doctest::Approx(200));
  CHECK(r->v.length() == doctest::Approx(100));
  CHECK((r->at - Vec3{200, 100, 1000}).length() < 1e-6);
}

TEST_CASE("The sun stands where it should") {
  lighting::Sun s;
  s.byHand = false;
  double az, al;
  // Greenwich at noon UTC on the June solstice: near due south, 90 - 51.48 + 23.44 high.
  s.latitude = 51.48, s.longitude = 0, s.zone = 0, s.year = 2026, s.month = 6, s.day = 21, s.hours = 12.03;
  lighting::solarPosition(s, az, al);
  CHECK(al == doctest::Approx(61.96).epsilon(0.002));
  CHECK(az == doctest::Approx(180).epsilon(0.006));
  // On the equator at the equinox it goes almost overhead, and rises in the east.
  s.latitude = 0, s.month = 3, s.day = 20, s.hours = 12.12;
  lighting::solarPosition(s, az, al);
  CHECK(al > 89);
  s.hours = 7;
  lighting::solarPosition(s, az, al);
  CHECK(az == doctest::Approx(90).epsilon(0.01));
  CHECK(lighting::towards(s).x > 0.9);
  s.hours = 0;
  CHECK(lighting::sunColor(s).x == 0);
  // The first settings look as Rendered views always did.
  Document d;
  const Vec3 t = lighting::towards(lighting::sun(d));
  CHECK((t - Vec3{-0.45, -0.55, 0.70}.normalized()).length() < 1e-3);
  Bench b;
  b.run("Sun By=Time Day=2026-12-21 Hour=9 accept");
  CHECK(lighting::sun(b.doc).month == 12);
  b.run("GroundPlane On=No accept");
  CHECK(!lighting::ground(b.doc).on);
  b.run("Environments Kind=Sky Strength=80 accept");
  CHECK(lighting::surroundings(b.doc).kind == lighting::Surroundings::Sky);
  b.run("Undo");
  b.run("RenderSettings Width=800 Height=600 Passes=20 accept");
  CHECK(lighting::settings(b.doc).width == 800);
}

TEST_CASE("Animations give a camera or a sun for each picture") {
  Bench b;
  b.run("SetTurntableAnimation 4");
  auto a = animation::get(b.doc);
  CHECK(animation::frame(b.doc, a, 1).turn == doctest::Approx(90));
  const auto c = b.run("Line 0,0,0 1000,0,0"), t = b.run("Line 0,500,0 1000,500,0");
  b.run("SetPathAnimation " + id(c) + " " + id(t) + " 11");
  a = animation::get(b.doc);
  const auto f = animation::frame(b.doc, a, 5);
  CHECK((*f.eye - Vec3{500, 0, 0}).length() < 1e-6);
  CHECK((*f.target - Vec3{500, 500, 0}).length() < 1e-6);
  b.run("SetFlythroughAnimation " + id(c) + " 10");
  a = animation::get(b.doc);
  for (int i : {0, 9}) CHECK((*animation::frame(b.doc, a, i).target - *animation::frame(b.doc, a, i).eye).normalized().x == doctest::Approx(1));
  b.run("SetOneDaySunAnimation 2026-06-21 6 18 60");
  a = animation::get(b.doc);
  CHECK(a.frames == 13);
  CHECK(animation::frame(b.doc, a, 6).label == "2026-06-21 12:00");
  b.run("SetSeasonalSunAnimation 2026-01-01 2026-12-31 12 30");
  a = animation::get(b.doc);
  CHECK(animation::frame(b.doc, a, a.frames - 1).label == "2026-12-31 12:00");
}

TEST_CASE("Lights and the sun go through a Rhino file") {
  if (!io::has3dmSupport()) return;
  Bench b;
  b.run("Box 0,0,0 100,100,0 100");
  b.run("Spotlight 0,0,0 500 0,0,2000");
  b.run("PointLight 1,2,3");
  b.run("LinearLight 0,0,0 100,0,50");
  const auto r = b.run("RectangularLight 0,0,1000 400,200,1000 Down");
  b.run("DirectionalLight 0,0,100 50,0,0");
  b.run("LightProperties " + id(r) + " enter Power=40 Color=#ff8800 FullAt=700 Shadow=50 accept");
  b.run("Sun On=Yes By=Time Day=2026-12-21 Hour=9.5 Latitude=11 Longitude=77 Zone=5.5 North=20 accept");
  b.run("GroundPlane On=Yes Automatic=No Height=-30 ShadowOnly=Yes accept");
  REQUIRE(lighting::ground(b.doc).height == -30);
  const std::string f = tempFile("lights.3dm");
  io::export3dm(b.doc, f, {});
  Document d;
  io::import3dm(d, f);
  REQUIRE(lighting::lights(d).size() == 5);
  auto want = lighting::lights(b.doc), got = lighting::lights(d);
  for (auto& o : want) {
    const auto s = lighting::read(*o);
    bool found = false;
    for (auto& q : got) {
      if (q->light->kind != o->light->kind) continue;
      const auto t = lighting::read(*q);
      found = true;
      CHECK((t->at - s->at).length() < 1e-6);
      CHECK((t->dir - s->dir).length() < 1e-6);
      CHECK((t->u - s->u).length() < 1e-6);
      CHECK(t->cosRim == doctest::Approx(s->cosRim));
      CHECK(t->cosFull == doctest::Approx(s->cosFull).epsilon(0.001));
      CHECK(q->light->reach == doctest::Approx(o->light->reach));
      CHECK(q->light->power == doctest::Approx(o->light->power));
      CHECK(q->light->color == o->light->color);
      CHECK(q->light->shadow == doctest::Approx(o->light->shadow));
      CHECK(q->name == o->name);
    }
    CHECK(found);
  }
  const auto s = lighting::sun(b.doc), t = lighting::sun(d);
  CHECK((lighting::towards(s) - lighting::towards(t)).length() < 1e-3);
  CHECK(t.latitude == doctest::Approx(11));
  CHECK(lighting::ground(d).height == doctest::Approx(-30));
  CHECK(lighting::ground(d).shadowOnly);
}
