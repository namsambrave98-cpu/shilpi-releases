// The Nesting screen's job: parts from a drawing by layer, every direction and edge, and what comes out.
#include <doctest.h>

#include <akriti/draft/file.hpp>
#include <akriti/draft/nest_job.hpp>

#include <cmath>
#include <set>

using namespace ak;
using namespace ak::draft;
namespace nj = ak::draft::nesting;

namespace {

Id add(MemDb& db, Entity e, const std::string& layer) {
  e.props.layer = layer;
  return db.add(std::move(e));
}
// An L-shaped part with a round hole, a slot, an etched line and a name, on the layers a laser shop uses.
void drawPart(MemDb& db, P2 at) {
  add(db, makePolyline({at, at + P2{300, 0}, at + P2{300, 100}, at + P2{120, 100}, at + P2{120, 250}, at + P2{0, 250}}, true), "Lasercut profiles");
  add(db, makeCircle(at + P2{60, 60}, 25), "lasercut slot holes");
  add(db, makeLine(at + P2{150, 50}, at + P2{260, 50}), "lasercut etching");
  add(db, makeText(at + P2{40, 150}, "HAIR-7 x3", 18), "lasercut etching");
  add(db, makePolyline({at + P2{-20, -20}, at + P2{340, -20}, at + P2{340, 280}, at + P2{-20, 280}}, true), "sheet");
}
void inside(const nj::Job& job, const nj::Layout& l) {
  const auto& s = job.set;
  const double right = s.uniformEdge ? s.left : s.right, top = s.uniformEdge ? s.left : s.top, bottom = s.uniformEdge ? s.left : s.bottom;
  for (const auto& sheet : l.sheets)
    for (const auto& p : sheet.parts)
      for (const auto& v : job.parts[p.part].outline) {
        const P2 w = p.m(P2{v.x, v.y});
        CHECK(w.x >= s.left - 0.2);
        CHECK(w.y >= bottom - 0.2);
        CHECK(w.x <= sheet.length - right + 0.2);
        CHECK(w.y <= sheet.width - top + 0.2);
      }
}

}  // namespace

TEST_CASE("nest job: parts from a drawing by layer") {
  MemDb db;
  drawPart(db, {1000, 2000});
  std::map<std::string, nj::Use> use;
  for (const auto& l : nj::layersOf(db, db.order())) use[l.name] = l.use;
  CHECK(use["Lasercut profiles"] == nj::Use::Cut);
  CHECK(use["lasercut slot holes"] == nj::Use::Cut);
  CHECK(use["lasercut etching"] == nj::Use::Attach);
  CHECK(use["sheet"] == nj::Use::Ignore);
  nj::Job job;
  const auto got = nj::addParts(job, db, db.order(), use, "file");
  REQUIRE(job.parts.size() == 1);
  CHECK(got.pieces == 3);
  const nj::Part& p = job.parts[0];
  CHECK(p.name == "HAIR-7");
  CHECK(p.quantity == 3);
  CHECK(p.holes.size() == 1);
  CHECK(p.objects.size() == 4);
  CHECK(p.width() == doctest::Approx(300).epsilon(0.001));
  CHECK(p.height() == doctest::Approx(250).epsilon(0.001));
  CHECK(p.pierces() == 2);
}

TEST_CASE("nest job: every direction, uneven edges, the drawing and the reports") {
  MemDb db;
  drawPart(db, {0, 0});
  std::map<std::string, nj::Use> use;
  for (const auto& l : nj::layersOf(db, db.order())) use[l.name] = l.use;
  nj::Job job;
  nj::addParts(job, db, db.order(), use, "file");
  job.parts[0].quantity = 9;
  job.parts.push_back(nj::ringPart("washer", 40, 20, 12));
  job.sheets.push_back({"small", 1200, 700, 10});
  job.set.uniformEdge = false;
  job.set.left = 30, job.set.right = 8, job.set.top = 12, job.set.bottom = 40;
  job.set.runSeconds = 2;
  for (int direction : {0, 90, 180, 270}) {
    CAPTURE(direction);
    job.set.direction = direction;
    int heard = 0;
    const nj::Layout l = nj::run(job, nullptr, [&](const nj::Layout&) { ++heard; });
    CHECK(heard > 0);
    CHECK(l.placed == 21);
    CHECK(nj::clashes(job, l) == 0);
    inside(job, l);
    CHECK(l.util > 0.2);
    CHECK(l.util <= 1);
  }
  job.set.direction = 0;
  job.set.costPerM2 = 1000;
  const nj::Layout l = nj::run(job, nullptr);
  nj::DrawOptions o;
  o.statistics = true;
  o.labels = true;
  MemDb out;
  nj::layoutDrawing(job, l, o, out);
  int profiles = 0, etched = 0, sheets = 0;
  for (Id i : out.order()) {
    const Entity& e = *out.get(i);
    profiles += e.props.layer == "Lasercut profiles";
    etched += e.props.layer == "lasercut etching";
    sheets += e.props.layer == "sheet" && e.type == EType::Polyline;
  }
  CHECK(profiles == 9);
  CHECK(etched == 18);
  CHECK(sheets == static_cast<int>(l.sheets.size()));
  CHECK(nj::partDataCsv(job).find("HAIR-7,300,250,") != std::string::npos);
  CHECK(nj::summaryCsv(job, l).find("Parts Nested,21 of 21") != std::string::npos);
  CHECK(nj::summaryCsv(job, l).find("Estimated Material Cost") != std::string::npos);
  CHECK(nj::reportHtml(job, l, false, "t", "now").find("Sheet Requirements") != std::string::npos);
  CHECK(nj::reportHtml(job, l, true, "t", "now").find("<svg") != std::string::npos);

  job.set.mode = nest::Mode::Surfaces;
  const std::string text = nj::writeJob(job);
  nj::Job back;
  std::string why;
  REQUIRE(nj::readJob(text, back, why));
  REQUIRE(back.parts.size() == 2);
  CHECK(back.parts[0].objects.size() == job.parts[0].objects.size());
  CHECK(back.parts[0].objects[0].props.layer == "Lasercut profiles");
  CHECK(back.set.left == 30);
  CHECK(back.set.mode == nest::Mode::Surfaces);
  CHECK(back.sheets[0].quantity == 10);
  CHECK_FALSE(nj::readJob("{}", back, why));
  CHECK_FALSE(nj::readJob("nonsense", back, why));
}

TEST_CASE("nest job: a table of parts and sheets, turning and priorities") {
  nj::Job job;
  std::string notes;
  nj::addCsv(job,
             "Type,Name,Quantity,Rotation,Tilt,CanMirror,Priority,IsSheet,Value1,Value2\n"
             "Rectangle,\"Plate, A\",4,0,0,1,0,0,200,100\n"
             "Circle,Disc,2,-1,0,0,4,0,50\n"
             "Ring,Ring,1,90,0,0,2,0,60,30\n"
             "Rectangle,S,7,0,0,0,2,1,2000,1000\n"
             "Banana,x,1\n",
             {}, notes);
  REQUIRE(job.parts.size() == 3);
  REQUIRE(job.sheets.size() == 1);
  CHECK(job.parts[0].name == "Plate, A");
  CHECK(job.parts[0].rotation == 0);
  CHECK(job.parts[0].mirror);
  CHECK(job.parts[0].priority == 0);
  CHECK(job.parts[1].rotation == -1);
  CHECK(job.sheets[0].quantity == 7);
  CHECK(job.totalQuantity() == 7);
  CHECK(notes.find("Line 6") != std::string::npos);
  CHECK(nj::cannotRun(job).empty());
  nj::turnPart(job.parts[0], 90);
  CHECK(job.parts[0].width() == doctest::Approx(100));
  CHECK(job.parts[0].height() == doctest::Approx(200));
  job.set.left = 600;
  CHECK_FALSE(nj::cannotRun(job).empty());
}

namespace {
double areaOf(const nest::Poly& p) {
  double a = 0;
  for (std::size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
  return std::abs(a) / 2;
}
bool isIn(const nest::Poly& p, P2 q) {
  bool in = false;
  for (std::size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
    if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < p[i].x + (q.y - p[i].y) / (p[j].y - p[i].y) * (p[j].x - p[i].x)) in = !in;
  return in;
}
// A strip 40 wide around a middle line of two straight legs joined by a bend of `degrees` (radius 90 in the middle).
nj::Part strip(const std::string& name, double leg, double other, double degrees, bool slots = false) {
  std::vector<P2> left, right;
  const double turn = degrees * kPi / 180;
  left.push_back({0, 20}), right.push_back({0, -20});
  if (slots)
    for (double x = 200; x < leg - 100; x += 150)
      for (P2 q : {P2{x, -20}, P2{x, 0}, P2{x + 6, 0}, P2{x + 6, -20}}) right.push_back(q);
  for (int i = 0; i <= 24; ++i) {
    const double a = turn * i / 24;
    left.push_back(P2{leg, 90} + P2{std::sin(a), -std::cos(a)} * 70), right.push_back(P2{leg, 90} + P2{std::sin(a), -std::cos(a)} * 110);
  }
  const P2 way{std::cos(turn), std::sin(turn)};
  left.push_back(left.back() + way * other), right.push_back(right.back() + way * other);
  std::vector<P2> all = right;
  all.insert(all.end(), left.rbegin(), left.rend());
  nj::Part p;
  p.name = name;
  for (P2 q : all) p.outline.push_back({q.x, q.y});
  Entity cut = makePolyline(all, true), mark = makeLine({100, -5}, {100, 5}), words = makeText({150, -9}, name, 18);
  cut.props.layer = "Lasercut profiles", mark.props.layer = words.props.layer = "lasercut etching";
  p.objects = {cut, mark, words};
  return p;
}
}  // namespace

TEST_CASE("nest job: strongly bent strips are cut in two") {
  nj::Job job;
  job.parts = {strip("STRIP-6", 520, 480, 170), strip("STRIP-5a", 500, 470, 160), strip("FRAME-1", 800, 700, 170, true),
               strip("STRIP-1", 700, 600, 4),   strip("STRIP-2", 250, 220, 170),  strip("STRIP-7", 510, 480, 165)};
  job.parts[5].quantity = 3;
  const nj::Job whole = job;
  const auto got = nj::splitBent(job, {.most = 2});
  REQUIRE(got.size() == 4);
  REQUIRE(job.parts.size() == 8);
  std::set<std::string> names;
  for (const auto& p : job.parts) names.insert(p.name);
  // One name ends in a letter already. Three copies would be more cuts than asked for; the slotted, the straight and the short one stay whole.
  CHECK(names == std::set<std::string>{"STRIP-6a", "STRIP-6b", "STRIP-5a1", "STRIP-5a2", "FRAME-1", "STRIP-1", "STRIP-2", "STRIP-7"});
  for (const auto& g : got) CHECK(g.run >= 400);
  for (int i = 0; i < 2; ++i) {
    const nj::Part &a = job.parts[2 * i], &b = job.parts[2 * i + 1];
    CHECK(areaOf(a.outline) + areaOf(b.outline) == doctest::Approx(areaOf(whole.parts[i].outline)).epsilon(1e-6));
    int marks = 0;
    for (const nj::Part* p : {&a, &b}) {
      int cut = 0;
      for (const Entity& e : p->objects) {
        if (e.type == EType::Text) {
          CHECK(e.text == p->name);
          CHECK(e.props.layer == "lasercut etching");
          CHECK(isIn(p->outline, e.p()));
        } else if (e.closed) {
          ++cut;
          CHECK(e.props.layer == "Lasercut profiles");
          CHECK(e.v.size() == p->outline.size());
        } else {
          ++marks;
          CHECK(isIn(p->outline, (e.p(0) + e.p(1)) / 2));
        }
      }
      CHECK(cut == 1);
    }
    CHECK(marks == 1);                          // the etched line went with one of them
  }
  // With more cuts allowed the three copies are cut too. The pieces are too short to be cut again.
  CHECK(nj::splitBent(job, {.most = 3}).size() == 2);
  CHECK(job.totalQuantity() == whole.totalQuantity() + 5);
  CHECK(nj::splitBent(job, {.most = 100}).empty());
  nj::Job some = whole;
  CHECK(nj::splitBent(some, {.most = 100, .only = {1, 3}}).size() == 2);
  CHECK(some.parts[0].name == "STRIP-6");
}
