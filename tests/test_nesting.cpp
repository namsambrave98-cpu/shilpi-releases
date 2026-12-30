// Nesting parts on sheets: the optimiser itself, then NEST and NESTCHECK as they are typed.
#include <doctest.h>

#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/nesting.hpp>

#include "../core/src/nest_threads.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <new>
#include <set>
#include <stdexcept>
#include <thread>

using namespace ak;

namespace {

nest::Poly box(double w, double h, double x = 0, double y = 0) { return {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}; }

// A lock of hair: a curved strip that narrows to a point.
nest::Poly lock(double length, double width, double bend) {
  nest::Poly left, right;
  const int n = 24;
  for (int i = 0; i <= n; ++i) {
    const double t = double(i) / n, x = length * t, y = bend * std::sin(3.14159265 * t * 1.6), w = width * (1 - t) * 0.5 + 0.8;
    left.push_back({x, y + w});
    right.push_back({x, y - w});
  }
  left.insert(left.end(), right.rbegin(), right.rend());
  return left;
}

// A plate with a curved edge.
nest::Poly blob(double size, int kind) {
  nest::Poly p;
  for (int i = 0; i < 48; ++i) {
    const double t = 6.283185307179586 * i / 48;
    const double r = size * (1 + 0.28 * std::sin(2 * t + kind) + 0.16 * std::sin(3 * t + 2.1 * kind) + 0.05 * std::sin(7 * t));
    p.push_back({1.5 * r * std::cos(t), r * std::sin(t)});
  }
  return p;
}

// Full sheets, and of the last one the length used.
double reachOf(const nest::Result& r) { return r.sheets.empty() ? 0 : static_cast<double>(r.sheets.size()) - 1 + r.sheets.back().length / r.sheets.back().width; }

nest::Options quick(double w, double h) {
  nest::Options o;
  o.width = w;
  o.height = h;
  o.margin = 5;
  o.gap = 2;
  o.seconds = 1.5;
  o.threads = 2;
  return o;
}

struct Rig {
  draft::MemDb db;
  std::string log;
  draft::Session s{db, [this](const std::string& m) { log += m + "\n"; }};
  Rig() { s.pickRadius = 0.2; }
  Rig& operator()(const std::string& line) {
    s.script(line);
    INFO("left waiting at: " << s.prompt() << "\nlog: " << log);
    CHECK(!s.busy());
    if (s.busy()) s.escape();
    return *this;
  }
  bool said(const std::string& w) const { return log.find(w) != std::string::npos; }
};

}  // namespace

TEST_CASE("nesting: squares that exactly fill a sheet all go on it") {
  nest::Part p{box(98, 98), {}, 8};
  nest::Options o = quick(410, 208);
  o.margin = 4;
  o.gap = 2;
  o.tolerance = 0;
  o.seconds = 3;
  const auto r = nest::nest({p}, o);
  CHECK(r.missing() == 0);
  CHECK(r.placed() == 8);
  CHECK(nest::check({p}, r.placements, o).empty());
  CHECK(r.sheets.size() <= 2);
}

TEST_CASE("nesting: hair locks keep the gap, stay on the sheet and fill further sheets") {
  std::vector<nest::Part> parts{{lock(420, 60, 40), {}, 6}, {lock(300, 45, -35), {}, 8}, {lock(180, 35, 20), {}, 10}};
  nest::Options o = quick(900, 500);
  const auto r = nest::nest(parts, o);
  CHECK(r.missing() == 0);
  CHECK(r.placed() == 24);
  const auto clashes = nest::check(parts, r.placements, o);
  CHECK(clashes.empty());
  std::set<std::pair<int, int>> once;
  for (const auto& pl : r.placements) once.insert({pl.part, pl.copy});
  CHECK(once.size() == 24);
  CHECK(r.usage > 0.3);
}

TEST_CASE("nesting: a job of many parts is complete and clear, turned freely, by steps and face down") {
  std::vector<nest::Part> parts;
  for (int i = 0; i < 12; ++i) parts.push_back({lock(260 + 15 * i, 30 + 2 * (i % 5), 60 - 11 * i), {}, 5});
  parts.push_back({box(150, 120), {box(110, 80, 20, 20)}, 4});
  parts.push_back({box(3000, 20), {}, 1});      // longer than the sheet
  nest::Options o = quick(1000, 600);
  o.seconds = 3;
  for (int kind = 0; kind < 3; ++kind) {
    CAPTURE(kind);
    for (auto& p : parts) {
      p.mayMirror = kind == 2;
      p.angles = kind == 1 ? std::vector<double>{0, 1.5707963267948966, 3.1415926535897931} : std::vector<double>{};
    }
    const auto r = nest::nest(parts, o);
    CHECK(r.placed() == 64);
    CHECK(r.missing() == 1);
    CHECK(nest::check(parts, r.placements, o).empty());
    std::set<std::pair<int, int>> once;
    for (const auto& pl : r.placements) {
      once.insert({pl.part, pl.copy});
      if (kind == 1) CHECK(std::min({std::abs(std::remainder(pl.angle, 6.283185307179586)), std::abs(std::remainder(pl.angle - 1.5707963267948966, 6.283185307179586)), std::abs(std::remainder(pl.angle - 3.1415926535897931, 6.283185307179586))}) < 1e-6);
      if (kind != 2) CHECK(!pl.mirrored);
    }
    CHECK(once.size() == 64);
    CHECK(r.usage > 0.3);
  }
  // Told to stop, it ends at once and accounts for every part.
  std::atomic<bool> stop{true};
  o.stop = &stop;
  const auto r = nest::nest(parts, o);
  CHECK(r.placed() + r.missing() == 65);
}

TEST_CASE("nesting: more threads than sheets work together, and the last sheet is pushed to one end") {
  std::vector<nest::Part> parts;
  for (int i = 0; i < 90; ++i) {
    nest::Part p;
    p.outline = lock(180 + 7 * (i % 23), 24 + i % 17, 6 + 3 * (i % 11));
    parts.push_back(p);
  }
  nest::Options o = quick(1000, 500);
  o.threads = 8;
  o.seconds = 6;
  const nest::Result r = nest::nest(parts, o);
  CHECK(r.missing() == 0);
  CHECK(r.placed() == 90);
  CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
  std::set<std::pair<int, int>> once;
  for (const auto& p : r.placements) CHECK(once.insert({p.part, p.copy}).second);
  // What reaches along the last sheet is not much more than its parts need.
  REQUIRE(!r.sheets.empty());
  const nest::SheetUse& last = r.sheets.back();
  CHECK(last.length < std::max(0.6 * o.width, 2.2 * last.partArea / o.height));
}

TEST_CASE("nesting: small parts go into the hole of a large one") {
  nest::Part ring{box(300, 300), {box(220, 220, 40, 40)}, 1};
  nest::Part small{box(60, 60), {}, 6};
  nest::Options o = quick(320, 320);
  o.seconds = 3;
  auto r = nest::nest({ring, small}, o);
  CHECK(r.placed() == 7);
  CHECK(r.sheets.size() == 1);
  CHECK(nest::check({ring, small}, r.placements, o).empty());
  // Without that, they need another sheet.
  o.partInPart = false;
  r = nest::nest({ring, small}, o);
  CHECK(r.sheets.size() > 1);
}

TEST_CASE("nesting: turning is limited to what is allowed, and what cannot fit is reported") {
  nest::Part strip{box(500, 40), {}, 3};
  strip.angles = {0, 3.14159265358979323846};
  nest::Part huge{box(2000, 2000), {}, 2};
  nest::Options o = quick(600, 300);
  const auto r = nest::nest({strip, huge}, o);
  CHECK(r.placed() == 3);
  CHECK(r.unplaced[1] == 2);
  for (const auto& p : r.placements) CHECK(std::abs(std::sin(p.angle)) < 1e-9);
}

TEST_CASE("nesting: a roll comes out no longer than it needs to be") {
  nest::Part p{box(100, 50), {}, 8};
  nest::Options o = quick(0, 210);
  o.seconds = 2;
  const auto r = nest::nest({p}, o);
  REQUIRE(r.sheets.size() == 1);
  CHECK(r.placed() == 8);
  CHECK(r.sheets[0].length < 450);
  CHECK(nest::check({p}, r.placements, o).empty());
}

TEST_CASE("nesting: the sheet sizes in stock are chosen to use the least, or cost the least") {
  nest::Part p{box(180, 180), {}, 9};
  p.angles = {0};
  nest::Options o = quick(0, 0);
  o.gap = 2;
  // Four go on the large one, one on the small one: two large and one small beat three large.
  o.stock = {{400, 400}, {200, 200}};
  auto r = nest::nest({p}, o);
  CHECK(r.missing() == 0);
  REQUIRE(r.sheets.size() == 3);
  int large = 0, small = 0;
  for (const auto& u : r.sheets) {
    (u.stock == 0 ? large : small)++;
    CHECK(u.width == o.stock[static_cast<std::size_t>(u.stock)].width);
    CHECK(u.height == o.stock[static_cast<std::size_t>(u.stock)].height);
  }
  CHECK(large == 2);
  CHECK(small == 1);
  CHECK(nest::check({p}, r.placements, o, r.sheets).empty());
  // The small sheet taken for a large one hides nothing, but the other way round shows.
  auto wrong = r.sheets;
  for (auto& u : wrong) u.width = u.height = 200;
  CHECK(nest::check({p}, r.placements, o, wrong).size() == 6);
  // Small sheets that cost next to nothing are used instead, as far as there are any.
  o.stock = {{400, 400, 0, 100}, {200, 200, 3, 1}};
  r = nest::nest({p}, o);
  CHECK(r.missing() == 0);
  large = small = 0;
  for (const auto& u : r.sheets) (u.stock == 0 ? large : small)++;
  CHECK(large == 2);
  CHECK(small <= 3);
  CHECK(nest::check({p}, r.placements, o, r.sheets).empty());
}

TEST_CASE("nesting: when the stock runs out, the parts that matter least are left out") {
  std::vector<nest::Part> parts{{lock(260, 40, 40), {}, 20}, {lock(240, 36, -35), {}, 20}, {lock(200, 45, 20), {}, 20}};
  parts[1].priority = 5;
  nest::Options o = quick(0, 0);
  o.stock = {{600, 400, 1}, {500, 300, 1}};
  const auto r = nest::nest(parts, o);
  CHECK(r.sheets.size() == 2);
  CHECK(r.placed() + r.missing() == 60);
  CHECK(r.missing() > 0);
  CHECK(r.unplaced[1] == 0);
  CHECK(r.unplaced[0] + r.unplaced[2] == r.missing());
  CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
  // A part that only the scarce large sheet takes has it before the many that go anywhere.
  std::vector<nest::Part> mix{{box(90, 90), {}, 30}, {box(500, 300), {}, 1}};
  o.stock = {{520, 320, 1}, {300, 300, 0}};
  const auto q = nest::nest(mix, o);
  CHECK(q.missing() == 0);
  CHECK(nest::check(mix, q.placements, o, q.sheets).empty());
}

TEST_CASE("nesting: better layouts are shown as they are found, and stopping keeps the best") {
  std::vector<nest::Part> parts;
  for (int i = 0; i < 10; ++i) parts.push_back({lock(260 + 15 * i, 30 + 2 * (i % 5), 60 - 11 * i), {}, 6});
  for (int kind = 0; kind < 3; ++kind) {
    CAPTURE(kind);
    nest::Options o = quick(kind == 2 ? 0 : 700, 500);
    if (kind == 1) o.stock = {{700, 500}, {500, 500}};
    o.seconds = 60;                             // far more than it gets
    std::atomic<bool> stop{false};
    o.stop = &stop;
    const auto t0 = std::chrono::steady_clock::now();
    const auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    const auto me = std::this_thread::get_id();
    int shown = 0;
    double asked = 0, area = 0;
    o.better = [&](const nest::Result& r) {
      ++shown;
      CHECK(std::this_thread::get_id() == me);
      CHECK(r.missing() == 0);
      CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
      double a = 0;
      for (const auto& u : r.sheets) a += u.width * u.height;
      if (shown > 1) CHECK(a <= area * 1.000001);
      area = a;
    };
    o.progress = [&](double) {
      if (since() > 1.2 && !stop) stop = true, asked = since();
    };
    const auto r = nest::nest(parts, o);
    CHECK(since() - asked < 1.5);
    CHECK(shown > 0);
    CHECK(r.missing() == 0);
    CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
    double a = 0;
    for (const auto& u : r.sheets) a += u.width * u.height;
    CHECK(a <= area * 1.000001);
  }
}

TEST_CASE("nesting: the way of searching follows the shapes, and falls back where it cannot be used") {
  std::vector<nest::Part> strips, plates;
  for (int i = 0; i < 60; ++i) strips.push_back({lock(300 + 9 * i, 28 + i % 9, 60 - 2 * i), {}, 1});
  for (int i = 0; i < 60; ++i) plates.push_back({blob(120 + 3 * i, i), {}, 1});
  nest::Options o = quick(1500, 1000);
  o.seconds = 60;
  CHECK(nest::modeFor(strips, o) == nest::Mode::Ribbons);
  CHECK(nest::modeFor(plates, o) == nest::Mode::Surfaces);
  o.mode = nest::Mode::Surfaces;
  CHECK(nest::modeFor(strips, o) == nest::Mode::Surfaces);
  o.mode = nest::Mode::General;
  CHECK(nest::modeFor(strips, o) == nest::Mode::General);
  // A grain direction, turning over, two sheet sizes or a roll are for the general search, whatever is asked for.
  o.mode = nest::Mode::Ribbons;
  strips[7].angles = {0};
  CHECK(nest::modeFor(strips, o) == nest::Mode::General);
  strips[7].angles.clear();
  strips[7].mayMirror = true;
  CHECK(nest::modeFor(strips, o) == nest::Mode::General);
  strips[7].mayMirror = false;
  CHECK(nest::modeFor(strips, o) == nest::Mode::Ribbons);
  o.stock = {{1500, 1000}, {1000, 500}};
  CHECK(nest::modeFor(strips, o) == nest::Mode::General);
  o.stock.clear();
  o.width = 0;
  CHECK(nest::modeFor(strips, o) == nest::Mode::General);
}

TEST_CASE("nesting: ribbons and surfaces are complete and clear, at any size of sheet, and never worse than what they began with") {
  for (int kind = 0; kind < 4; ++kind) {
    CAPTURE(kind);
    const bool ribbons = kind % 2 == 0;
    const double k = kind < 2 ? 1 : 0.12;       // the same job on sheets the size of a page
    std::vector<nest::Part> parts;
    for (int i = 0; i < 30; ++i) parts.push_back({ribbons ? lock(420 + 21 * i, 40 + i % 13, 80 - 6 * i) : blob(110 + 5 * i, i), {}, 2});
    parts.push_back({box(4000, 30), {}, 1});    // longer than the sheet
    for (auto& p : parts)
      for (auto& q : p.outline) q.x *= k, q.y *= k;
    nest::Options o = quick(1500 * k, 1000 * k);
    o.gap *= k, o.margin *= k;
    o.seconds = 6;
    o.mode = ribbons ? nest::Mode::Ribbons : nest::Mode::Surfaces;
    REQUIRE(nest::modeFor(parts, o) == o.mode);
    double least = 1e300;
    o.better = [&](const nest::Result& r) {
      CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
      least = std::min(least, reachOf(r));
    };
    const nest::Result r = nest::nest(parts, o);
    CHECK(r.placed() == 60);
    CHECK(r.unplaced.back() == 1);
    CHECK(r.missing() == 1);
    CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
    CHECK(reachOf(r) <= least * 1.000001);
    std::set<std::pair<int, int>> once;
    for (const auto& p : r.placements) CHECK(once.insert({p.part, p.copy}).second);
  }
}

TEST_CASE("nesting: ribbons end at once when told to, and with too few sheets use those there are") {
  std::vector<nest::Part> parts;
  for (int i = 0; i < 60; ++i) parts.push_back({lock(420 + 11 * i, 40 + i % 13, 80 - 3 * i), {}, 1});
  nest::Options o = quick(1500, 1000);
  o.mode = nest::Mode::Ribbons;
  o.seconds = 60;
  std::atomic<bool> stop{false};
  o.stop = &stop;
  const auto t0 = std::chrono::steady_clock::now();
  const auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
  double asked = 0;
  o.progress = [&](double) {
    if (since() > 9 && !stop) stop = true, asked = since();         // well after the first layout
  };
  auto r = nest::nest(parts, o);
  CHECK(asked > 0);
  CHECK(since() - asked < 1.5);
  CHECK(r.missing() == 0);
  CHECK(nest::check(parts, r.placements, o, r.sheets).empty());

  o.stop = nullptr;
  o.progress = {};
  o.seconds = 4;
  o.stock = {{1500, 1000, 1}};
  r = nest::nest(parts, o);
  CHECK(r.sheets.size() == 1);
  CHECK(r.placed() > 10);
  CHECK(r.placed() + r.missing() == 60);
  CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
}

TEST_CASE("nesting: an error on any thread reaches the caller, and the next nest is as good as ever") {
  // On a thread of its own such an error would end the program.
  for (int bad = 0; bad < 5; ++bad) {
    CAPTURE(bad);
    std::atomic<int> ended{0};
    std::atomic<bool> failed{false};
    CHECK_THROWS_AS(nest::onThreads(5, [&](std::size_t i) {
      if (static_cast<int>(i) == bad) throw std::bad_alloc();
      while (!failed) std::this_thread::yield();
      ++ended;
    }, &failed), std::bad_alloc);
    CHECK(ended == 4);
  }
  std::vector<nest::Part> parts;
  for (int i = 0; i < 60; ++i) parts.push_back({lock(420 + 11 * i, 40 + i % 13, 80 - 3 * i), {}, 1});
  for (const nest::Mode mode : {nest::Mode::General, nest::Mode::Ribbons, nest::Mode::Surfaces}) {
    CAPTURE(static_cast<int>(mode));
    nest::Options o = quick(1500, 1000);
    o.threads = 4;
    o.mode = mode;
    o.seconds = 60;                             // it must not go on to the end
    const auto t0 = std::chrono::steady_clock::now();
    const auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    o.progress = [&](double) {
      if (since() > 1) throw std::runtime_error("no more room");
    };
    CHECK_THROWS_AS(nest::nest(parts, o), std::runtime_error);
    CHECK(since() < 5);
    o.progress = {};
    o.seconds = 2;
    const auto r = nest::nest(parts, o);
    CHECK(r.missing() == 0);
    CHECK(nest::check(parts, r.placements, o, r.sheets).empty());
  }
}

TEST_CASE("draft NEST: holes, marks and names travel with their part") {
  Rig r;
  r("RECTANG 0,0 200,100")("CIRCLE 50,50 20")("LINE 100,20 150,20 ;")("TEXT 120,60 10 0 Bracket x3;;")("CIRCLE 400,50 30");
  const std::size_t before = r.db.order().size();
  CHECK(before == 5);
  r("NEST ALL ; Sheet 1000,500;Time 1 Go");
  INFO(r.log);
  CHECK(r.said("4 pieces on 1 sheet."));
  // Three brackets, each with outline, hole, score line and name (without the "x3"), one disc, the sheet and its label.
  int names = 0, groups = 0;
  std::set<std::string> g;
  for (draft::Id i : r.db.order()) {
    const draft::Entity& e = *r.db.get(i);
    if (!e.group.empty()) g.insert(e.group), ++groups;
    if (e.type == draft::EType::Text && e.text == "Bracket" && !e.group.empty()) ++names;
  }
  CHECK(names == 3);
  CHECK(g.size() == 4);
  CHECK(groups == 3 * 4 + 1 + 1);               // the disc gets a written name of its own
  r.log.clear();
  r("NESTCHECK ;");
  INFO(r.log);
  CHECK(r.said("4 pieces checked: all clear."));
  // Push one piece on top of another: the check says so.
  draft::Id first = 0, second = 0;
  for (draft::Id i : r.db.order()) {
    const draft::Entity& e = *r.db.get(i);
    if (e.group.empty() || e.type != draft::EType::Polyline) continue;
    if (!first) first = i;
    else if (e.group != r.db.get(first)->group) { second = i; break; }
  }
  REQUIRE(second);
  const draft::P2 d = draft::bounds(*r.db.get(second)).center() - draft::bounds(*r.db.get(first)).center();
  r.db.begin("move");
  for (draft::Id i : r.db.order())
    if (r.db.get(i)->group == r.db.get(first)->group) {
      draft::Entity e = *r.db.get(i);
      draft::transform(e, draft::Xform::move(d + draft::P2{3, 3}));
      r.db.set(i, e);
    }
  r.db.commit();
  r.log.clear();
  r("NESTCHECK ;");
  INFO(r.log);
  CHECK(r.said("closer than the gap or overlap"));
}

TEST_CASE("draft NEST: outlines made of lines and arcs, and objects on no part") {
  Rig r;
  r("LINE 0,0 100,0 100,80 0,80 C")("LINE 500,0 600,0 ;")("NEST ALL ; Sheet 600,400;Copies 2 Time 1 Go");
  INFO(r.log);
  CHECK(r.said("2 pieces on 1 sheet."));
  CHECK(r.said("1 objects lie on no part"));
}

TEST_CASE("draft NEST: smooth spline outlines, as hair locks are drawn, keep their gap") {
  Rig r;
  r("SPLINE 0,0 120,45 260,10 400,60 260,45 120,75 C ;");
  INFO(r.log);
  REQUIRE(r.db.order().size() == 1);
  r("NEST ALL ; Sheet 1000,600;Copies 8 Time 2 Go");
  INFO(r.log);
  CHECK(r.said("8 pieces on 1 sheet."));
  r.log.clear();
  r("NESTCHECK ;");
  INFO(r.log);
  CHECK(r.said("8 pieces checked: all clear."));
}
