// The weekly tools: areas, double line styles, UCS, clipping, attached drawings, pictures, splines, dimension extras, checks.
#include <doctest.h>

#include <akriti/draft/dims.hpp>
#include <akriti/draft/display.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/geom2d.hpp>

using namespace ak::draft;
#define NEAR(a, b) CHECK((a) == doctest::Approx(b).epsilon(1e-7).scale(1))
#define AT(p, X, Y) do { P2 q_ = (p); NEAR(q_.x, X); NEAR(q_.y, Y); } while (0)

namespace {
struct Rig {
  MemDb db;
  std::string log;
  Session s{db, [this](const std::string& m) { log += m + "\n"; }};
  Rig() { s.pickRadius = 0.2; }
  Rig& operator()(const std::string& line) {
    s.script(line);
    INFO("left waiting at: " << s.prompt() << "\nlog: " << log);
    CHECK(!s.busy());
    if (s.busy()) s.escape();
    return *this;
  }
  std::size_t count() const { return db.order().size(); }
  const Entity& e(std::size_t i) const { return *db.get(db.order().at(i)); }
  const Entity& last() const { return *db.get(newest()); }
  Id newest() const { Id n = 0; for (Id i : db.order()) n = std::max(n, i); return n; }
  int of(EType t) const { int n = 0; for (Id i : db.order()) n += db.get(i)->type == t; return n; }
  bool said(const std::string& w) const { return log.find(w) != std::string::npos; }
};
}  // namespace

TEST_CASE("draft UNION, SUBTRACT, INTERSECT, REGION") {
  {
    Rig r;
    r("RECTANG 0,0 10,10")("RECTANG 5,5 15,15")("UNION ALL ;");
    CHECK(r.count() == 1);
    NEAR(area(r.last()), 175);
    CHECK(r.last().v.size() == 8);
  }
  {
    Rig r;
    r("RECTANG 0,0 10,10")("RECTANG 5,5 15,15")("INTERSECT ALL ;");
    CHECK(r.count() == 1);
    NEAR(area(r.last()), 25);
  }
  {
    Rig r;   // a hole: outline and hole keep together
    r("RECTANG 0,0 20,20")("CIRCLE 10,10 5")("SUBTRACT 0,10 ; 15,10 ;");
    CHECK(r.count() == 2);
    CHECK(!r.e(0).group.empty());
    CHECK(r.e(0).group == r.e(1).group);
    CHECK(r.said("Area = " + r.s.len(400 - 25 * kPi)));
    // and the pair is cut as one area
    r("RECTANG 10,-5 30,30")("INTERSECT ALL ;");
    CHECK(r.said("Area = " + r.s.len(200 - 12.5 * kPi)));
  }
  {
    Rig r;   // sharing an edge
    r("RECTANG 0,0 10,10")("RECTANG 10,0 20,10")("UNION ALL ;");
    CHECK(r.count() == 1);
    NEAR(area(r.last()), 200);
    CHECK(r.last().v.size() == 4);
  }
  {
    Rig r;   // the same edge in part, and one inside the other
    r("RECTANG 0,0 10,10")("RECTANG 10,2 20,5")("RECTANG 2,2 4,4")("UNION ALL ;");
    CHECK(r.count() == 1);
    NEAR(area(r.last()), 130);
  }
  {
    Rig r;   // two circles
    r("CIRCLE 0,0 5")("CIRCLE 5,0 5")("UNION ALL ;");
    INFO(r.log); INFO(writeDrawing(r.db));
    CHECK(r.count() == 1);
    const double lens = 2 * 25 * std::acos(0.5) - 2.5 * std::sqrt(75.0);
    NEAR(area(r.last()), 50 * kPi - lens);
  }
  {
    Rig r;
    r("LINE 0,0 10,0 10,10 0,10 C")("REGION ALL ;");
    CHECK(r.count() == 1);
    CHECK(r.last().type == EType::Polyline);
    NEAR(area(r.last()), 100);
    r("RECTANG 2,2 50,50")("SUBTRACT 0,5 ; 50,30 ;");
    NEAR(area(r.last()), 36);
  }
  {
    Rig r;   // nothing in common
    r("RECTANG 0,0 1,1")("RECTANG 5,5 6,6")("INTERSECT ALL ;");
    CHECK(r.count() == 2);
    CHECK(r.said("do not overlap"));
  }
}

TEST_CASE("draft MLINE with styles, MLSTYLE") {
  Rig r;
  r("MLINE S 200 J Z 0,0 1000,0 1000,1000 ;");
  CHECK(r.count() == 2);
  AT(r.e(0).p(0), 0, 100);
  AT(r.e(0).p(1), 900, 100);
  AT(r.e(1).p(1), 1100, -100);
  r("ERASE ALL ;")("MLSTYLE N Cavity;A 0.1 A -0.1 C 0.1 red;E X");
  CHECK(r.db.tables().mlineStyles.size() == 2);
  CHECK(sameName(r.db.tables().mlineStyle, "Cavity"));
  r("MLINE S 100 J Z 0,0 1000,0 ;");
  CHECK(r.count() == 6);           // four lines and two ends
  int red = 0;
  for (std::size_t i = 0; i < 6; ++i) red += r.e(i).props.color == 1;
  CHECK(red == 1);
  r("ERASE ALL ;")("MLINE ST STANDARD; J T 0,0 1000,0 ;");
  AT(r.e(0).p(0), 0, 0);
  AT(r.e(1).p(0), 0, -100);
}

TEST_CASE("draft UCS: typed points, angles, boxes and dimensions follow it") {
  Rig r;
  r("UCS 100,50 100,60");          // X runs up
  NEAR(r.db.tables().ucs.angle, kPi / 2);
  r("LINE 0,0 10,0 @5<90 ;");
  AT(r.e(0).p(0), 100, 50);
  AT(r.e(0).p(1), 100, 60);
  AT(r.e(1).p(1), 95, 60);
  r("LINE *1,2 *3,4 ;");
  AT(r.last().p(0), 1, 2);
  r("RECTANG 0,0 10,4");
  AT(r.last().p(2), 96, 60);
  AT(r.last().p(1), 100, 60);
  r("TEXT 0,0 2.5 0 hello;;");
  NEAR(r.last().rotation, kPi / 2);
  r("DIMLINEAR 0,0 10,3 5,20");
  NEAR(measured(r.last()), 10);
  r("DIMORDINATE 7,3 7,20");
  NEAR(measured(r.last()), 7);
  r("XLINE H 0,0 ;");
  NEAR(std::fabs((r.last().p(1) - r.last().p(0)).unit().y), 1);
  r("ID 5,6");
  CHECK(r.said("5"));
  r("UCS NA S Wall;")("UCS W");
  CHECK(r.db.tables().ucs.plain());
  r("UCS NA R Wall;");
  AT(r.db.tables().ucs.origin, 100, 50);
  r("UCS P");
  CHECK(r.db.tables().ucs.plain());
  r("LINE 0,0 10,10 ;")("UCS OB *1,1");
  NEAR(r.db.tables().ucs.angle, kPi / 4);
  r("UCS Z 45");
  NEAR(r.db.tables().ucs.angle, kPi / 2);
  r.db.undo();
  NEAR(r.db.tables().ucs.angle, kPi / 4);
}

TEST_CASE("draft XCLIP on blocks and pictures") {
  Rig r;
  r("LINE 0,0 10,0 ;")("CIRCLE 5,5 2")("BLOCK part;0,0 ALL ; D")("INSERT part;100,100 2 ; 90")("XCLIP ALL ; N R 90,100 100,110");
  const Entity e = r.last();
  REQUIRE(e.loops.size() == 1);
  auto c = clipPolygon(e, r.db.tables());
  REQUIRE(c.size() == 4);
  Box2 b;
  for (P2 p : c) b.add(p);
  AT(b.lo, 90, 100);
  AT(b.hi, 100, 110);
  AT(boundsIn(e, r.db.tables()).hi, 100, 110);
  r("MOVE ALL ; 0,0 5,0");
  Box2 m;
  for (P2 p : clipPolygon(r.last(), r.db.tables())) m.add(p);
  AT(m.lo, 95, 100);
  r("XCLIP ALL ; P");
  CHECK(r.count() == 2);
  NEAR(area(r.last()), 100);
  r("XCLIP ALL ; D");
  CHECK(r.e(0).loops.empty());
  r("XCLIP ALL ; N P 90,100 110,100 100,120 ;");
  CHECK(r.e(0).loops.at(0).size() == 3);
}

TEST_CASE("draft attached drawings: attach, bind, detach") {
  Rig r;
  MemDb other;
  Tables o = other.tables();
  LayerDef w;
  w.name = "Walls";
  w.color = 3;
  o.layers.push_back(w);
  Entity l = makeLine({0, 0}, {50, 0});
  l.props.layer = "Walls";
  Tables t = r.db.tables();
  BlockDef b;
  b.name = "plan";
  b.path = "plan.dwg";
  t.blocks["plan"] = std::make_shared<const BlockDef>(b);
  attachDrawing(t, "plan", o, {l});
  r.db.setTables(t);
  r("INSERT plan;10,10 1 ; 0");
  CHECK(r.db.tables().layer("plan|Walls") != nullptr);
  INFO(r.log); INFO(r.db.tables().block("plan")->entities.size()); INFO(r.last().sx); NEAR(r.db.box(r.db.order()[0]).hi.x, 60);
  r("-XREF ?");
  CHECK(r.said("plan.dwg"));
  r("-XREF Unload plan;");
  CHECK(r.db.tables().block("plan")->unloaded);
  r.db.undo();
  CHECK(!r.db.tables().block("plan")->unloaded);
  Rig q;
  q.db.setTables(r.db.tables());
  q("INSERT plan;0,0 1 ; 0")("-XREF Bind plan;");
  CHECK(q.db.tables().block("plan")->path.empty());
  CHECK(q.db.tables().layer("plan$0$Walls") != nullptr);
  CHECK(q.db.tables().block("plan")->entities.at(0).props.layer == "plan$0$Walls");
  r("-XREF Detach plan;");
  CHECK(r.count() == 0);
  CHECK(r.db.tables().block("plan") == nullptr);
  CHECK(r.db.tables().layer("plan|Walls") == nullptr);
}

TEST_CASE("draft attached drawing in other units comes in at its real size") {
  auto width = [](const char* theirs, const char* ours, const char* line) {
    Rig r;
    Tables t = r.db.tables(), o;
    t.insunits = ours;
    o.insunits = theirs;
    attachDrawing(t, "plan", o, {makeLine({0, 0}, {10, 0})});
    r.db.setTables(t);
    r(line);
    const Box2 b = r.db.box(r.db.order().at(0));
    return b.hi.x - b.lo.x;
  };
  NEAR(width("Inches", "Millimeters", "INSERT plan;0,0 1 ; 0"), 254);
  NEAR(width("Inches", "Millimeters", "INSERT plan;0,0 2 ; 0"), 508);
  NEAR(width("Millimeters", "Meters", "INSERT plan;0,0 1 ; 0"), 0.01);
  NEAR(width("Millimeters", "Millimeters", "INSERT plan;0,0 1 ; 0"), 10);
  NEAR(width("Unitless", "Millimeters", "INSERT plan;0,0 1 ; 0"), 10);      // no unit known: the numbers as they are
}

TEST_CASE("draft SPLINEDIT") {
  Rig r;
  r("SPLINE 0,0 10,5 20,0 30,5 ;");
  const double L = length(r.last());
  r("SPLINEDIT 10,5 E A 15,2.5 X ;");
  CHECK(r.last().v.size() == 7);
  NEAR(length(r.last()), L);         // a new vertex keeps the shape
  AT(pointAt(r.last(), closest(r.last(), {10, 5})), 10, 5);
  r("SPLINEDIT 10,5 R ;");
  AT(pointAt(r.last(), range(r.last()).lo), 30, 5);
  r("ERASE ALL ;")("SPLINE 0,0 10,5 20,0 30,5 ;")("SPLINEDIT 10,5 F M 20,0 20,-8 X ;");
  CHECK(distanceTo(r.last(), {20, -8}) < 1e-7);
  for (P2 f : r.last().fit) CHECK(distanceTo(r.last(), f) < 1e-7);
  r("SPLINEDIT 0,0 F D 10,5 X ;");
  CHECK(r.last().fit.size() == 3);
  r("SPLINEDIT 0,0 C ;");
  CHECK(isClosed(r.last()));
  r("SPLINEDIT 0,0 O ;");
  CHECK(!isClosed(r.last()));
  r("SPLINEDIT 0,0 P 20");
  CHECK(r.last().type == EType::Polyline);
  r("ERASE ALL ;")("SPLINE 0,0 10,5 20,0 ;")("LINE 20,0 40,0 ;")("SPLINEDIT 0,0 J ALL ; ;");
  CHECK(r.count() == 1);
  CHECK(distanceTo(r.last(), {40, 0}) < 1e-7);
  r("SPLINEDIT 0,0 E M 40,0 45,3 X ;");
  CHECK(distanceTo(r.last(), {45, 3}) < 1e-7);
}

TEST_CASE("draft DIMBREAK, DIMJOGGED, DIMOVERRIDE, MLEADERSTYLE") {
  Rig r;
  r("DIMLINEAR 0,0 100,0 50,20")("LINE 30,-10 30,40 ;");
  auto lines = [&](const Entity& d) { int n = 0; for (auto& q : drawDimension(d, r.db.tables())) n += q.type == EType::Line; return n; };
  const int whole = lines(r.e(0));
  r("DIMBREAK 70,20 A");
  CHECK(r.e(0).fit.size() == 2);
  CHECK(lines(r.e(0)) == whole + 1);
  r("MOVE 70,20 ; 0,0 0,100");
  CHECK(lines(r.e(0)) == whole + 1);          // the gap goes with it
  r("DIMBREAK 70,120 R");
  CHECK(lines(r.e(0)) == whole);
  r("DIMBREAK 70,120 M 60,120 70,120");
  CHECK(lines(r.e(0)) == whole + 1);
  r("ERASE ALL ;")("ARC C 0,0 500,0 A 20")("DIMJOGGED 500,0 400,60 450,40 430,48");
  CHECK(r.last().dim == "Jogged");
  NEAR(measured(r.last()), 500);
  CHECK(dimensionText(r.last(), r.db.tables()) == "R500");
  CHECK(drawDimension(r.last(), r.db.tables()).size() >= 5);
  const std::string was = r.last().style;
  r("DIMOVERRIDE DIMTXT;7;DIMDEC;2;;ALL ;");
  CHECK(r.last().style == was);
  CHECK(r.last().own.at("TextHeight") == "7");
  CHECK(r.last().own.at("Precision") == "2");
  NEAR(r.db.tables().dimStyleDef(was).text, 3.5);
  r("DIMOVERRIDE Clear;ALL ;");
  CHECK_FALSE(r.last().own.count("TextHeight"));
  CHECK(r.last().style == was);
  r("MLEADERSTYLE N Notes;T 5 Y D X")("MLEADER 0,0 10,10 ; hello;");
  CHECK(r.last().style == "Notes");
  NEAR(r.db.tables().dimStyleDef("Notes").text, 5);
  r("MLEADERSTYLE F")("MLEADER 0,0 10,10 ; hello;");
  CHECK(r.last().style == was);
}

TEST_CASE("draft GRADIENT, LIMITS, VIEW, LAYERSTATE, AUDIT, attributes") {
  Rig r;
  r("RECTANG 0,0 10,10")("GRADIENT P S red; 0,0,255; 45 5,5 ;");
  auto g = gradient(r.last());
  REQUIRE(g);
  CHECK(g->name == "SPHERICAL");
  CHECK(g->from == 0xFF0000);
  CHECK(g->to == 0x0000FF);
  NEAR(r.last().patternAngle, kPi / 4);
  r("RECTANG 20,0 30,10")("HATCH 25,5 ;");
  CHECK(!gradient(r.last()));
  r("LIMITS 0,0 1000,500");
  AT(r.db.tables().limHi, 1000, 500);
  r("-VIEW S one; ");
  REQUIRE(r.s.requests.size() == 1);
  CHECK(r.s.requests[0].what == "viewsave");
  r.s.requests.clear();
  r("LAYERSTATE S before;");
  Tables t = r.db.tables();
  t.layers[0].color = 5;
  t.layers[0].locked = true;
  r.db.setTables(t);
  r("LAYERSTATE R before;");
  CHECK(r.db.tables().layers[0].color == 7);
  CHECK(!r.db.tables().layers[0].locked);
  // errors, put in behind the commands' back
  const auto n = r.count();
  Entity bad = makeLine({0, 0}, {1e300, 0});
  r.db.add(bad);
  bad = makeLine({0, 0}, {5, 0});
  bad.props.layer = "gone";
  const Id lost = r.db.add(bad);
  bad = Entity{};
  bad.type = EType::Insert;
  bad.block = "nothing";
  bad.v = {{{0, 0}}};
  r.db.add(bad);
  r("AUDIT N");
  CHECK(r.count() == n + 3);
  r("AUDIT Y");
  CHECK(r.said("Total errors found 3, fixed 3"));
  CHECK(r.count() == n + 1);
  CHECK(r.db.get(lost)->props.layer == "0");
  r("AUDIT Y");
  CHECK(r.said("Total errors found 0"));
}

TEST_CASE("draft BATTMAN and ATTSYNC bring placed blocks up to date") {
  Rig r;
  r("LINE 0,0 10,0 ;")("ATTDEF NO;Number;1;0,2 2.5 0")("BLOCK door;0,0 ALL ; D")("INSERT door;100,0 1 ; 0 D7;");
  REQUIRE(r.last().attribs.size() == 1);
  CHECK(r.last().attribs[0].value == "D7");
  r("BATTMAN 105,0 NO;T NUMBER;done;");
  CHECK(r.last().attribs[0].tag == "NUMBER");
  CHECK(r.last().attribs[0].value == "D7");
  r("BATTMAN 105,0 NUMBER;H 5 done;");
  NEAR(r.last().attribs[0].height, 5);
  r("BATTMAN 105,0 NUMBER;R");
  CHECK(r.last().attribs.empty());
}

TEST_CASE("draft: the selection filter limits what is picked") {
  Rig r;
  r("LINE 0,0 10,0 ;")("CIRCLE 5,5 2")("TEXT 0,8 1 0 hi;;");
  r.s.kinds = {EType::Circle};
  CHECK(r.s.pickAt({5, 0}, 0.2) == 0);
  CHECK(r.s.pickAt({7, 5}, 0.2) == r.db.order()[1]);
  CHECK(r.s.pickWindow({{-1, -1}, {20, -1}, {20, 20}, {-1, 20}}, false).size() == 1);
  r.s.kinds.clear();
  CHECK(r.s.pickWindow({{-1, -1}, {20, -1}, {20, 20}, {-1, 20}}, false).size() == 3);
}

TEST_CASE("draft files: the new things survive a save") {
  Rig r;
  r("UCS 10,20 11,21")("UCS NA S Turned;")("LIMITS *0,0 *900,600")("MLSTYLE N Wide; A 0 X")("LAYERSTATE S s1;");
  r("DIMLINEAR 0,0 100,0 50,20")("LINE 30,-10 30,40 ;")("DIMBREAK 70,20 A")("RECTANG 0,-50 9,-40")("GRADIENT 5,-45 ;");
  CHECK(r.e(1).fit.size() == 2);
  const std::string a = writeDrawing(r.db);
  MemDb q;
  std::string why;
  REQUIRE(readDrawing(a, q, why));
  const std::string b = writeDrawing(q);
  CHECK(b.substr(b.find("\nE\t")) == a.substr(a.find("\nE\t")));
  MemDb again;
  REQUIRE(readDrawing(b, again, why));
  CHECK(writeDrawing(again) == b);
  CHECK(q.tables().ucss.size() == 1);
  NEAR(q.tables().ucs.angle, kPi / 4);
  NEAR(q.tables().limHi.x, 900);
  CHECK(q.tables().mlineStyles.size() == 2);
  CHECK(q.tables().layerStates.size() == 1);
}

TEST_CASE("draft pictures keep their place among the fills and lines of a block") {
  Rig r;
  r("RECTANG 0,0 100,60")("H P SOLID;5,5 ;");
  Entity k;
  k.type = EType::Image;
  k.text = "nowhere.png";
  k.v = {{{10, 10}}, {{50, 10}}, {{10, 50}}};
  r.db.add(k);
  r("CIRCLE 30,30 5")("BLOCK part;0,0 ALL ; D")("INSERT part;100,100 2 ; 90");
  const Entity* in = &r.last();
  std::vector<Piece> ps;
  std::vector<Picture> pics;
  DisplayOptions o;
  o.plotting = true;
  display(*in, r.db.tables(), o, ps, &pics);
  REQUIRE(pics.size() == 1);
  CHECK(pics[0].after > 0);                                // the fill lies under it
  CHECK(pics[0].after < ps.size());                        // the circle over it
}

TEST_CASE("draft SPLINEDIT asks before it bends a polyline") {
  Rig r;
  r("PLINE 0,0 10,0 10,10 ;")("SPLINEDIT 5,0 N ;");
  CHECK(r.last().type == EType::Polyline);
  r("SPLINEDIT 5,0 Y ;");
  CHECK(r.last().type == EType::Spline);
}

TEST_CASE("draft hatches follow the objects around them") {
  auto size = [](const Rig& r) { for (Id i : r.db.order()) if (r.db.get(i)->type == EType::Hatch) return area(*r.db.get(i)); return -1.0; };
  auto tied = [](const Rig& r) { for (Id i : r.db.order()) if (r.db.get(i)->type == EType::Hatch) return r.db.get(i)->sources.size(); return std::size_t(99); };
  Rig r;
  r("RECTANG 0,0 100,60")("CIRCLE 50,30 10")("H P SOLID;5,5 ;");
  const double hole = kPi * 100;
  NEAR(size(r), 6000 - hole);
  CHECK(tied(r) == 2);
  r("STRETCH C 110,70 90,-10 ; 0,0 20,0");                 // the rectangle grows
  CHECK(size(r) == doctest::Approx(7200 - hole).epsilon(1e-6));
  r("SCALE 60,30 ; 50,30 2");                              // so does the hole
  CHECK(size(r) == doctest::Approx(7200 - 4 * hole).epsilon(1e-6));
  r.s.escape();
  r.db.undo();
  CHECK(size(r) == doctest::Approx(7200 - hole).epsilon(1e-6));
  CHECK(tied(r) == 2);
  // Everything together, and a copy of it.
  r("MOVE ALL ; 0,0 1000,0");
  CHECK(tied(r) == 2);
  r("COPY ALL ; 0,0 0,500 ;")("ERASE 1000,0 ;");
  int free = 0, held = 0;
  for (Id i : r.db.order()) if (auto* e = r.db.get(i); e->type == EType::Hatch) (e->sources.empty() ? free : held)++;
  CHECK(free == 1);                                        // its edge is gone
  CHECK(held == 1);                                        // the copy belongs to the copied rectangle
  r("STRETCH C 1130,570 1110,490 ; 0,0 10,0");
  bool grown = false;
  for (Id i : r.db.order()) if (auto* e = r.db.get(i); e->type == EType::Hatch && !e->sources.empty()) grown = std::fabs(area(*e) - (7800 - hole)) < 1;
  CHECK(grown);

  // Lines that run past each other: the picked point tells which part.
  Rig q;
  q("LINE -5,0 50,0 ;")("LINE 0,-5 0,50 ;")("LINE -5,20 50,20 ;")("LINE 30,-5 30,50 ;")("H P SOLID;5,5 ;");
  NEAR(size(q), 600);
  CHECK(tied(q) == 4);
  q("MOVE 30,40 ; 0,0 10,0");
  NEAR(size(q), 800);
  // Moved away alone, it lets go. So it does when told to.
  q("MOVE 15,10 ; 0,0 100,0");
  CHECK(tied(q) == 0);
  // Kept in a file, also for objects that have no handle yet.
  std::string why;
  MemDb back;
  CHECK(readDrawing(writeDrawing(r.db), back, why));
  int kept = 0;
  for (Id i : back.order()) if (back.get(i)->type == EType::Hatch) { kept += int(back.get(i)->sources.size()); for (Id k : back.get(i)->sources) CHECK(back.get(k)->type != EType::Hatch); }
  CHECK(kept == 2);
  r("ERASE ALL ;")("RECTANG 0,0 10,10")("H A N 5,5 ;");
  CHECK(tied(r) == 0);
  r("-HATCHEDIT 5,5 A;;;;");
  CHECK(tied(r) == 1);
}

TEST_CASE("draft HATCH shows the area under the cursor and changes what it has filled") {
  Rig r;
  auto areas = [&](const Entity& h) { double a = area(h); return a; };
  r("RECTANG 0,0 10,10")("RECTANG 10,0 16,10")("CIRCLE 5,5 3")("CIRCLE 5,5 1");
  auto& s = r.s;
  s.script("HATCH");
  s.cursor = {1, 1};
  auto see = s.preview();
  REQUIRE(!see.empty());
  CHECK(see[0].type == EType::Hatch);
  NEAR(area(see[0]), 100 - 9 * kPi);
  CHECK(see[0].pattern == "ANSI31");
  s.cursor = {40, 40};
  CHECK(s.preview().empty());
  // Nested islands: the smaller circle is filled again.
  s.script("I N");
  s.cursor = {1, 1};
  NEAR(area(s.preview().at(0)), 100 - 9 * kPi + kPi);
  s.script("I I");
  NEAR(area(s.preview().at(0)), 100);
  s.script("I O 1,1 12,1");
  CHECK(r.of(EType::Hatch) == 1);
  Id h = 0;
  for (Id i : r.db.order()) if (r.db.get(i)->type == EType::Hatch) h = i;
  NEAR(areas(*r.db.get(h)), 100 - 9 * kPi + 60);
  // Both areas change with the settings while the command runs.
  s.script("P User;0 2 Y");
  CHECK(r.db.get(h)->patternLines.size() == 2);
  NEAR(r.db.get(h)->patternLines[0].step.y, 2);
  s.script("O 1,1 BA 10,20,30;T 50 CO red;");
  NEAR(r.db.get(h)->patternLines[0].origin.x, 1);
  CHECK(background(*r.db.get(h)) == std::optional<std::uint32_t>(0x0A141E));
  CHECK(r.db.get(h)->props.transparency == 50);
  CHECK(r.db.get(h)->props.color == 1);
  s.script("U");
  NEAR(areas(*r.db.get(h)), 100 - 9 * kPi);
  s.script("12,1 ;");
  CHECK(!s.busy());
  // It follows both outlines.
  CHECK(r.db.get(h)->sources.size() == 3);
  r("STRETCH C 17,11 15,-1 ; 0,0 4,0");
  NEAR(areas(*r.db.get(h)), 100 - 9 * kPi + 100);
  // Kept in a file.
  std::string why;
  MemDb back;
  CHECK(readDrawing(writeDrawing(r.db), back, why));
  for (Id i : back.order()) if (auto* e = back.get(i); e->type == EType::Hatch) { CHECK(e->own == r.db.get(h)->own); CHECK(e->props == r.db.get(h)->props); CHECK(e->patternLines == r.db.get(h)->patternLines); }
  // Edited afterwards; what new hatches look like stays as it was.
  s.selection = {h};
  s.script("HATCHEDIT P BRICK;1 45");
  CHECK(r.db.get(h)->pattern == "BRICK");
  s.script("BA None;R 12,1 ;");
  CHECK(!background(*r.db.get(h)));
  NEAR(areas(*r.db.get(h)), 100 - 9 * kPi);
  CHECK(s.str["hpkind"] == "lines");
  CHECK(!s.str.count("hpmade"));
}

TEST_CASE("draft HATCH closes gaps, and shows open ends") {
  Rig r;
  r("LINE 0,0 10,0 10,10 0,10 0,0.5 ;");
  r("HATCH 5,5 ;");
  CHECK(r.said("Valid hatch boundary not found. The red circles"));
  CHECK(r.of(EType::Hatch) == 0);
  r("HATCH GA 1 5,5 ;");
  REQUIRE(r.of(EType::Hatch) == 1);
  for (Id i : r.db.order()) if (auto* e = r.db.get(i); e->type == EType::Hatch) NEAR(area(*e), 100);
  // A line that stops short of another one.
  Rig q;
  q("LINE 0,0 10,0 10,10 0,10 0,0 ;")("LINE 5,0.4 5,10 ;")("HATCH GA 0.5 2,5 ;");
  for (Id i : q.db.order()) if (auto* e = q.db.get(i); e->type == EType::Hatch) NEAR(area(*e), 50);
  CHECK(q.of(EType::Hatch) == 1);
  // The scale suits a room, until one is typed.
  Rig w;
  Tables t = w.db.tables();
  t.metric = true;
  w.db.setTables(t);
  w("RECTANG 0,0 5000,4000")("HATCH 5,5 ;");
  for (Id i : w.db.order()) if (auto* e = w.db.get(i); e->type == EType::Hatch) CHECK(e->patternScale == 50);
  w("ERASE L ;")("HATCH P ANSI31;20 0 5,5 ;");
  for (Id i : w.db.order()) if (auto* e = w.db.get(i); e->type == EType::Hatch) CHECK(e->patternScale == 20);
}
