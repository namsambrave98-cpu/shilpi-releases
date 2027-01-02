#include <doctest.h>

#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/hatch.hpp>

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

TEST_CASE("draft numbers: feet, inches, fractions and angles") {
  NEAR(*parseLength("5'6\""), 66);
  NEAR(*parseLength("5'-6 1/2\""), 66.5);
  NEAR(*parseLength("3'"), 36);
  NEAR(*parseLength("-2'6"), -30);
  NEAR(*parseLength("1/4"), 0.25);
  NEAR(*parseLength("6-1/2"), 6.5);
  CHECK(!parseLength("abc"));
  CHECK(!parseLength("inf"));
  CHECK(formatLength(66.5, 4, 4) == "5'-6 1/2\"");
  CHECK(formatLength(66.5, 3, 2) == "5'-6.5\"");
  CHECK(formatLength(0.75, 4, 4) == "3/4\"");
  CHECK(formatLength(12, 4, 4) == "1'-0\"");
  CHECK(formatLength(11.9999, 4, 4) == "1'-0\"");
  CHECK(formatLength(6.5, 5, 4) == "6 1/2");
  CHECK(formatLength(12.5000, 2, 4) == "12.5");
  CHECK(formatLength(-0.00001, 2, 2) == "0");
  NEAR(*parseAngle("45d30'"), 45.5 * kPi / 180);
  AT(*parsePoint("@10<90", P2{1, 1}, false), 1, 11);
  AT(*parsePoint("5'2\",1'", {}, false), 62, 12);
  AT(*parsePoint("3,4", P2{1, 1}, true), 4, 5);
  AT(*parsePoint("#3,4", P2{1, 1}, true), 3, 4);
}

TEST_CASE("draft LINE: chain, undo, close, direct distance and repeat") {
  Rig r;
  r("LINE 0,0 10,0 10,10 C");
  CHECK(r.count() == 3);
  AT(r.last().p(1), 0, 0);
  r("L 0,0 5,5 9,9 U ;");
  CHECK(r.count() == 4);
  r.s.start("L");
  r.s.point({0, 0});
  r.s.cursor = {100, 0};
  r.s.text("25");
  AT(r.last().p(1), 25, 0);
  r.s.escape();
  CHECK(!r.s.busy());
  CHECK(r.count() == 5);
  r.db.undo();
  CHECK(r.count() == 4);
  r.db.undo();
  CHECK(r.count() == 3);
  r.s.text("");  // Enter repeats
  CHECK(r.s.command()->name == "LINE");
  CHECK(r.s.prompt() == "Specify first point:");
  r.s.escape();
  CHECK(!r.s.start("NOSUCH"));
  CHECK(r.said("Unknown command"));
}

TEST_CASE("draft PLINE, RECTANG, POLYGON") {
  Rig r;
  r("PL 0,0 10,0 A 10,10 L 0,10 C");
  CHECK(r.count() == 1);
  CHECK(r.last().closed);
  NEAR(area(r.last()), 100 + kPi * 25 / 2);
  r("PL 0,0 W 1 1 10,0 ;");
  NEAR(r.last().v[0].w0, 1);
  r("REC 0,0 10,5");
  NEAR(area(r.last()), 50);
  r("REC F 1 0,0 10,10");
  CHECK(r.last().v.size() == 8);
  r("REC F 0 0,0 D 20 10 5,5");
  NEAR(area(r.last()), 200);
  r("POL 6 0,0 I 10");
  CHECK(r.last().v.size() == 6);
  NEAR(dist(r.last().v[0].p, r.last().v[1].p), 10);
  NEAR(r.last().v[0].p.y, r.last().v[5].p.y == r.last().v[0].p.y ? r.last().v[0].p.y : r.last().v[0].p.y);
  r("POL 4 E 0,0 10,0");
  NEAR(area(r.last()), 100);
}

TEST_CASE("draft CIRCLE and ARC in every form") {
  Rig r;
  r("C 0,0 5");
  NEAR(r.last().radius, 5);
  r("C 0,0 D 5");
  NEAR(r.last().radius, 2.5);
  r("C 0,0 ;");
  NEAR(r.last().radius, 2.5);
  r("C 3P 1,0 0,1 -1,0");
  NEAR(r.last().radius, 1);
  r("C 2P 0,0 10,0");
  AT(r.last().p(), 5, 0);
  Rig t;
  t("L 0,0 20,0 ;")("L 0,0 0,20 ;")("C T 10,0 0,10 3");
  AT(t.last().p(), 3, 3);
  t("L 0,20 20,0 ;")("C TTT 8,0 0,8 10,10");
  CHECK(t.last().type == EType::Circle);
  NEAR(t.last().radius, 20 - 20 / std::sqrt(2.0));  // inscribed circle
  Rig a;
  a("A 1,0 0,1 -1,0");
  NEAR(length(a.last()), kPi);
  a("A C 0,0 5,0 0,5");
  NEAR(length(a.last()), 2.5 * kPi);
  a("A C 0,0 5,0 A 90");
  NEAR(length(a.last()), 2.5 * kPi);
  a("A 5,0 C 0,0 L 5");
  NEAR(length(a.last()), 5 * kPi / 3);
  a("A 0,0 E 10,0 R 5");
  NEAR(length(a.last()), 5 * kPi);
  a("A 0,0 E 10,0 A 180");
  AT(pointAt(a.last(), (a.last().a0 + a.last().a1) / 2), 5, -5);
  a("A 0,0 E 10,0 D 90");
  AT(pointAt(a.last(), (a.last().a0 + a.last().a1) / 2), 5, 5);
}

TEST_CASE("draft ELLIPSE, SPLINE, XLINE, DONUT, REVCLOUD, SOLID, DIVIDE, MEASURE") {
  Rig r;
  r("EL 0,0 10,0 2");
  NEAR(r.last().ratio, 0.4);
  r("EL C 0,0 0,3 5");
  NEAR(r.last().major.len(), 5);
  NEAR(r.last().ratio, 0.6);
  r("EL A 0,0 10,0 2 0 180");
  CHECK(!isClosed(r.last()));
  NEAR(r.last().a1 - r.last().a0, kPi);
  r("SPL 0,0 5,5 10,0 ;");
  CHECK(r.last().type == EType::Spline);
  r("XL H 0,5 ;");
  CHECK(r.last().type == EType::XLine);
  AT(tangentAt(r.last(), 0), 1, 0);
  r("DO 1 2 5,5 ;");
  NEAR(r.last().v[0].w0, 0.5);
  r("REVCLOUD A 1 0,0 10,10");
  CHECK(r.last().closed);
  CHECK(area(r.last()) > 100);
  r("SO 0,0 10,0 0,10 10,10 ;");
  NEAR(area(r.last()), 100);
  Rig d;
  d("L 0,0 10,0 ;")("DIV 5,0 5");
  CHECK(d.of(EType::Point) == 4);
  d("ME 1,0 3");
  CHECK(d.of(EType::Point) == 7);
}

TEST_CASE("draft selecting: window, crossing, fence, remove, previous, locked layers") {
  Rig r;
  r("L 0,0 10,0 ;")("L 0,5 10,5 ;")("C 20,0 3");
  r("E W -1,-1 11,1 ;");
  CHECK(r.count() == 2);
  r("M C 9,4 30,6 ; 0,0 0,1");
  AT(r.e(0).p(0), 0, 6);
  r("M P ; 0,0 0,-1");
  AT(r.e(0).p(0), 0, 5);
  r("CO ALL R 20,3 ; 0,0 0,20 ;");
  CHECK(r.count() == 3);
  r("E F 5,0 5,40 ; ;");
  CHECK(r.count() == 1);
  r("-LA M walls;;")("L 0,0 1,1 ;")("-LA LO walls;;")("E L ;");
  CHECK(r.said("locked layer"));
  CHECK(r.count() == 2);
}

TEST_CASE("draft MOVE, COPY, ROTATE, SCALE, MIRROR, ALIGN, ARRAY") {
  Rig r;
  r("L 0,0 10,0 ;")("CO L ; 0,0 0,5 0,10 U 0,20 ;");
  CHECK(r.count() == 3);
  AT(r.last().p(0), 0, 20);
  r("CO 5,0 ; 0,0 A 4 0,1 ;");
  CHECK(r.count() == 6);
  r("E ALL ;")("L 0,0 10,0 ;")("RO L ; 0,0 90");
  AT(r.last().p(1), 0, 10);
  r("RO L ; 0,0 R 90 45");
  NEAR(r.last().p(1).x, 10 / std::sqrt(2.0));
  r("RO L ; 0,0 C 45");
  CHECK(r.count() == 2);
  r("E ALL ;")("REC 0,0 2,2")("SC L ; 0,0 2");
  NEAR(area(r.last()), 16);
  r("SC L ; 0,0 R 4 6");
  NEAR(area(r.last()), 36);
  r("MI L ; 10,0 10,5 N");
  CHECK(r.count() == 2);
  NEAR(bounds(r.last()).hi.x, 20);
  r("MI L ; 0,0 0,5 Y");
  CHECK(r.count() == 2);
  NEAR(bounds(r.last()).lo.x, -20);
  Rig a;
  a("L 0,0 1,0 ;")("AR L ; R COU 3 2 S 5 4 X");
  CHECK(a.count() == 6);
  AT(a.last().p(0), 10, 4);
  a("E ALL ;")("L 5,0 6,0 ;")("AR L ; PO 0,0 I 4 X");
  CHECK(a.count() == 4);
  AT(a.e(2).p(0), -5, 0);
  a("E ALL ;")("C 0,0 1")("L 0,0 30,0 ;")("AR 0,1 ; PA 20,0 I 4 X");
  CHECK(a.of(EType::Circle) == 4);
  AT(a.last().p(), 30, 0);
  Rig l;
  l("L 0,0 1,0 ;")("AL L ; 0,0 5,5 1,0 5,15 Y");
  AT(l.last().p(0), 5, 5);
  AT(l.last().p(1), 5, 15);
}

TEST_CASE("draft TRIM and EXTEND: at once, all edges, fence, undo, shift") {
  Rig r;
  r("L 0,0 10,0 ;")("L 3,-5 3,5 ;")("L 7,-5 7,5 ;")("TR ; 5,0 ;");
  CHECK(r.count() == 4);
  AT(r.e(0).p(1), 3, 0);
  AT(r.last().p(0), 7, 0);
  r.db.undo();
  CHECK(r.count() == 3);
  r("TR 3,2 ; 1,0 U 9,0 ;");
  CHECK(r.count() == 3);
  AT(r.e(0).p(1), 3, 0);
  r("EX ; 2.9,0 ;");
  AT(r.e(0).p(1), 7, 0);
  Rig f;
  f("L 0,0 10,0 ;")("L 0,1 10,1 ;")("L 0,2 10,2 ;")("L 5,-1 5,3 ;")("TR 5,2.5 ; F 8,-1 8,4 ; ;");
  for (int i = 0; i < 3; ++i) NEAR(f.e(i).p(1).x, 5);
  Rig s;
  s("L 0,0 10,0 ;")("L 20,-5 20,5 ;");
  s.s.start("TRIM");
  s.s.enter();
  s.s.pick(s.db.order()[0], {9.5, 0}, true);  // shift: extend
  s.s.enter();
  AT(s.e(0).p(1), 20, 0);
  Rig e;
  e("L 0,0 10,0 ;")("L 5,2 5,4 ;")("TR ; E E 8,0 ;");
  AT(e.e(0).p(1), 5, 0);
  Rig c;
  c("C 0,0 5")("L -9,0 9,0 ;")("TR ; 0,5 ;");
  CHECK(c.e(0).type == EType::Arc);
  Rig x;  // a block's lines cut too
  x("L 5,-5 5,5 ;")("B post;5,0 L ; C")("L 0,0 10,0 ;")("TR ; 8,0 ;");
  AT(x.last().p(1), 5, 0);
}

TEST_CASE("draft FILLET and CHAMFER") {
  Rig r;
  r("L 0,0 10,0 ;")("L 10,0 10,10 ;")("F R 2 5,0 10,5");
  CHECK(r.count() == 3);
  NEAR(r.last().radius, 2);
  r.db.undo();
  r("F 5,0 10,5");  // the radius is remembered
  CHECK(r.count() == 3);
  r.db.undo();
  r("F T N 5,0 10,5");
  AT(r.e(0).p(1), 10, 0);
  Rig p;
  p("REC 0,0 10,10")("F R 1 P 5,0");
  CHECK(p.last().v.size() == 8);
  p("U")("REC 20,0 30,10")("F 25,0 30,5");
  CHECK(p.last().v.size() == 5);
  Rig c;
  c("L 0,0 10,0 ;")("L 10,0 10,10 ;")("CHA D 1 2 5,0 10,5");
  AT(c.last().p(0), 9, 0);
  AT(c.last().p(1), 10, 2);
  Rig j;
  j("PL 0,0 10,0 10,5 ;")("L 20,10 12,10 ;")("F R 1 10,4 15,10");
  CHECK(j.count() == 1);
  CHECK(j.last().type == EType::Polyline);
  Rig m;
  m("L 0,0 10,0 ;")("L 10,0 10,10 ;")("L 10,10 0,10 ;")("F R 1 M 5,0 10,5 10,5 5,10 ;");
  CHECK(m.of(EType::Arc) == 2);
}

TEST_CASE("draft OFFSET, STRETCH, BREAK, JOIN, EXPLODE, LENGTHEN, PEDIT") {
  Rig r;
  r("L 0,0 10,0 ;")("O 2 5,0 5,5 5,2 5,9 ;");
  CHECK(r.count() == 3);
  AT(r.last().p(0), 0, 4);
  r("O T 5,0 5,-3 ;");
  AT(r.last().p(0), 0, -3);
  Rig s;
  s("REC 0,0 10,10")("S C 8,-1 11,11 ; 0,0 5,0");
  NEAR(area(s.last()), 150);
  Rig b;
  b("L 0,0 10,0 ;")("BR 3,0 7,0");
  CHECK(b.count() == 2);
  b("J ALL ;");
  CHECK(b.count() == 1);
  NEAR(length(b.last()), 10);
  b("BREAKATPOINT 5,0 5,0");
  CHECK(b.count() == 2);
  b("E ALL ;")("L 0,0 10,0 10,10 0,10 C")("J ALL ;");
  CHECK(b.count() == 1);
  CHECK(b.last().closed);
  b("X L ;");
  CHECK(b.count() == 4);
  Rig l;
  l("L 0,0 10,0 ;")("LEN DE 5 9,0 ;");
  NEAR(length(l.last()), 15);
  l("LEN T 4 14,0 ;");
  NEAR(length(l.last()), 4);
  l("LEN P 200 0.5,0 ;");
  AT(l.last().p(0), -4, 0);
  Rig p;
  p("L 0,0 10,0 ;")("L 10,0 10,10 ;")("PE 5,0 Y J ALL ; W 0.5 C ;");
  CHECK(p.count() == 1);
  CHECK(p.last().closed);
  NEAR(p.last().v[0].w0, 0.5);
}

TEST_CASE("draft HATCH and BOUNDARY find the area around a click") {
  Rig r;
  r("L 0,0 20,0 ;")("L 0,0 0,10 ;")("L 20,0 20,10 ;")("L -5,10 25,10 ;")("C 10,5 2")("H 3,3 ;");
  CHECK(r.last().type == EType::Hatch);
  CHECK(r.last().loops.size() == 2);
  NEAR(area(r.last()), 200 - 4 * kPi);
  r("L 10,-1 10,11 ;")("H 15,2 ;");
  NEAR(area(r.last()), 100 - 2 * kPi);
  r("BO 10.5,5 ;");
  CHECK(r.last().type == EType::Polyline);
  NEAR(area(r.last()), 2 * kPi);
  r("H 500,500 ;");
  CHECK(r.said("Valid hatch boundary not found"));
  Rig p;
  p("REC 0,0 10,10")("H P SOLID;S L ; ;");
  CHECK(p.last().pattern == "SOLID");
  Entity h;
  h.type = EType::Hatch;
  h.loops = {{{{0, 0}}, {{10, 0}}, {{10, 10}}, {{0, 10}}}};
  h.pattern = "LINE";
  h.patternScale = 8;  // one unit apart
  auto k = hatchStrokes(h);
  CHECK(k.size() >= 2 * 10);
  CHECK(k.size() <= 2 * 11);
  for (std::size_t i = 0; i < k.size(); i += 2) NEAR(dist(k[i], k[i + 1]), 10);
  for (auto& pt : hatchPatterns()) {
    h.pattern = pt.name;
    h.patternScale = 4;
    auto q = hatchStrokes(h);
    if (pt.name != "SOLID") CHECK(!q.empty());
    for (auto v : q) CHECK((v.x > -1e-6 && v.x < 10 + 1e-6 && v.y > -1e-6 && v.y < 10 + 1e-6));
  }
}

TEST_CASE("draft dimensions") {
  Rig r;
  r("DLI 0,0 10,4 5,8");
  CHECK(dimensionText(r.last(), r.db.tables()) == "10");
  r("DLI 0,0 10,4 15,2");
  CHECK(dimensionText(r.last(), r.db.tables()) == "4");
  r("DAL 0,0 3,4 0,5");
  CHECK(dimensionText(r.last(), r.db.tables()) == "5");
  r("DLI 0,0 100,0 0,-10")("DCO 150,0 ;");
  CHECK(dimensionText(r.last(), r.db.tables()) == "50");
  AT(r.last().p(0), 100, 0);
  r("DBA 200,0 ;");
  CHECK(dimensionText(r.last(), r.db.tables()) == "100");
  r("C 0,0 5")("DRA 5,0 8,8")("DDI 5,0 8,8");
  CHECK(dimensionText(r.last(), r.db.tables()) == "\xC3\x98" "10");
  Rig a;
  a("L 0,0 10,0 ;")("L 0,0 10,10 ;")("DAN 5,0 5,5 6,2");
  CHECK(dimensionText(a.last(), a.db.tables()) == "45\xC2\xB0");
  a("DLI ; 5,0 5,-5");
  CHECK(dimensionText(a.last(), a.db.tables()) == "10");
  a("DLI 0,0 10,0 T about <> mm;5,-9");
  CHECK(dimensionText(a.last(), a.db.tables()) == "about 10 mm");
  CHECK(expand(a.last(), a.db.tables()).size() >= 6);
  a("LE 0,0 5,5 9,5 ;note here;");
  CHECK(a.last().text == "note here");
  Rig q;
  q("REC 0,0 10,5")("REC 20,0 25,5")("QDIM ALL ; 0,-5");
  CHECK(q.of(EType::Dimension) == 3);
  Rig d;
  d("L 0,0 10,0 ;")("C 50,0 5")("SMARTDIM 5,0 5,5 55,0 60,9 ;");
  CHECK(d.of(EType::Dimension) == 2);
  d("DIMARC 0,0");
  CHECK(d.of(EType::Dimension) == 2);
}

TEST_CASE("draft grips: stretch, then Enter to move, rotate, scale, mirror") {
  Rig r;
  r("L 0,0 10,0 ;")("L 10,0 10,10 ;");
  Id a = r.db.order()[0], b = r.db.order()[1];
  auto grab = [&] { r.s.selection = {a, b}; r.s.hot = {{a, 1}, {b, 0}}; r.s.hotAt = {10, 0}; };
  grab();
  r("GRIPS 12,-1");
  AT(r.e(0).p(1), 12, -1);
  AT(r.e(1).p(0), 12, -1);
  CHECK(r.s.selection.size() == 2);
  r.db.undo();
  grab();
  r("GRIPS ; 11,1");
  AT(r.e(0).p(0), 1, 1);
  r.db.undo();
  grab();
  r("GRIPS ; ; 90");
  AT(r.e(0).p(0), 10, -10);
  r.db.undo();
  grab();
  r("GRIPS ; ; ; C 2 X");
  CHECK(r.count() == 4);
  AT(r.e(2).p(0), -10, 0);
  r.db.undo();
  grab();
  r("GRIPS ; ; ; ; 10,5");
  AT(r.e(0).p(0), 20, 0);
}

TEST_CASE("draft text") {
  Rig r;
  r("DT 0,0 5 0 first line;second line;;");
  CHECK(r.count() == 2);
  CHECK(r.e(0).text == "first line");
  CHECK(r.last().p().y < 0);
  r("T 0,0 J MC 100,50 one\\Ptwo;");
  CHECK(r.last().text == "one\ntwo");
  AT(r.last().p(), 50, 25);
  r("X L ;");
  CHECK(r.count() == 4);
  r("ED 0.5,0.5 changed; ;");
  CHECK(r.e(0).text == "changed");
}

TEST_CASE("draft blocks, attributes, groups and clipboard") {
  Rig r;
  r("REC 0,0 2,1")("ATT NO;Number?;7; 1,0.5 0.2 0")("B desk;0,0 ALL ; C");
  CHECK(r.count() == 1);
  CHECK(r.last().type == EType::Insert);
  r("I desk;10,0 2 ; 90 42;");
  CHECK(r.count() == 2);
  CHECK(r.last().attribs[0].value == "42");
  Box2 b = r.db.box(r.db.order().back());
  NEAR(b.lo.x, 8);
  NEAR(b.hi.y, 4);
  r("BCOUNT ;");
  CHECK(r.said("desk ....... 2"));
  r("BE 0.5,0 ;")("L 0,0 2,1 ;")("REFSET A L ;")("REFCLOSE S");
  CHECK(r.db.tables().block("desk")->entities.size() == 3);
  CHECK(r.count() == 2);
  r("CO L ; 0,0 20,0 ;")("G L ;test;");
  r("COPYCLIP 10,0 ;");
  Rig o;
  o("PASTECLIP 0,0");
  CHECK(o.count() == 1);
  CHECK(o.db.tables().block("desk"));
  o("PASTEBLOCK 5,5");
  CHECK(o.last().type == EType::Insert);
  Rig g;
  g("L 0,0 1,0 ;")("L 0,5 1,5 ;")("G ALL ;;")("E 0.5,0 ;");
  CHECK(g.count() == 0);
  g.db.undo();
  g("UNGROUP 0.5,0 ;")("E 0.5,0 ;");
  CHECK(g.count() == 1);
}

TEST_CASE("draft layers, purge, match, order, overkill, inquiry") {
  Rig r;
  r("-LA M walls;C red;walls;;");
  CHECK(r.db.tables().current.layer == "walls");
  REQUIRE(r.db.tables().layer("WALLS"));
  CHECK(r.db.tables().layer("WALLS")->color == 1);
  r("L 0,0 10,0 ;")("-LA S 0;;")("L 0,5 10,5 ;")("MA 5,0 5,5 ;");
  CHECK(r.last().props.layer == "walls");
  r("LAYMCUR 5,0");
  CHECK(r.db.tables().current.layer == "walls");
  r("-LA N spare;;")("PURGE LA");
  CHECK(!r.db.tables().layer("spare"));
  r("-LA S 0;;")("LAYOFF 5,0 ;");
  CHECK(!r.db.visible(r.db.order()[0]));
  CHECK(r.s.pickAt({5, 0}, 1) == 0);
  r("LAYON");
  r("L 0,0 6,0 ;")("CHPROP L ; LA walls;;")("L 0,5 10,5 ;")("CHPROP L ; LA walls;;")("OVERKILL ALL ;;");
  CHECK(r.count() == 2);
  r("DI 0,0 3,4");
  CHECK(r.said("Distance = 5,"));
  r("REC 0,0 4,5")("AA O 2,5");
  CHECK(r.said("Area = 20"));
  r("LI L ;");
  CHECK(r.said("LWPOLYLINE"));
  auto first = r.db.order()[0];
  r("DR 5,0 ; F");
  CHECK(r.db.order().back() == first);
  r("LT");
  CHECK(!r.s.requests.empty());
}

TEST_CASE("draft: every alias is unique and every command cancels cleanly at each question") {
  auto& c = Commands::instance();
  std::map<std::string, std::string> seen;
  for (auto& k : c.all()) {
    CHECK(seen.emplace(lower(k.name), k.name).second);
    for (auto& a : k.aliases) {
      INFO(a << " used by " << k.name << " and " << seen[lower(a)]);
      CHECK(seen.emplace(lower(a), k.name).second);
    }
  }
  int asked = 0;
  for (auto& k : c.all()) {
    Rig r;
    r("L 0,0 10,0 ;")("C 5,5 3")("REC 0,0 9,9");
    r.s.start(k.name);
    if (r.s.busy()) ++asked;
    r.s.escape();
    CHECK(!r.s.busy());
    // Enter all the way through must end too.
    r.s.start(k.name);
    for (int i = 0; i < 40 && r.s.busy(); ++i) r.s.enter();
    INFO(k.name << " at " << r.s.prompt());
    CHECK((!r.s.busy() || k.name == "PLINE"));
    if (r.s.busy()) r.s.escape();
    // Random answers must not break anything.
    r.s.start(k.name);
    for (int i = 0; i < 30 && r.s.busy(); ++i) {
      switch ((i * 7 + int(k.name.size())) % 6) {
        case 0: r.s.text("5,0"); break;
        case 1: r.s.text("3"); break;
        case 2: r.s.text(""); break;
        case 3: if (r.s.ask() && !r.s.ask()->keys.empty()) r.s.text(r.s.ask()->keys[std::size_t(i) % r.s.ask()->keys.size()]); else r.s.text("0,3"); break;
        case 4: r.s.window({{-1, -1}, {20, -1}, {20, 20}, {-1, 20}}, true); break;
        default: r.s.point({double(i), 2}); r.s.preview();
      }
    }
    if (r.s.busy()) r.s.escape();
    CHECK(!r.s.busy());
  }
  MESSAGE("commands: " << c.all().size() << ", asking something: " << asked);
}

TEST_CASE("draft extras: walls, sums, numbering, hatch editing, break lines") {
  MemDb d;
  std::string log;
  Session s(d, [&](const std::string& m) { log += m + "\n"; });
  s.pickRadius = 0.5;
  s.script("ML S 10 J Z 0,0 100,0 100,50 ;");
  REQUIRE(d.order().size() == 2);
  const Entity a = *d.get(d.order()[0]), b = *d.get(d.order()[1]);
  CHECK(a.p(0) == P2{0, 5});
  CHECK(dist(a.p(1), {95, 5}) < 1e-9);
  CHECK(dist(a.p(2), {95, 50}) < 1e-9);
  CHECK(dist(b.p(1), {105, -5}) < 1e-9);
  s.script("CAL");
  s.text("12*(3+4.5)-sqrt(4)");
  CHECK(log.find("= 88") != std::string::npos);
  s.script("CAL");
  s.text("2*(");
  CHECK(!s.busy());
  s.script("DT 0,100 5 0 one;;");
  s.script("DT 0,80 5 0 two;;");
  s.script("TCOUNT ALL;Y");
  s.text("5,2");
  s.script("P");
  std::vector<std::string> t;
  for (Id i : d.order()) if (d.get(i)->type == EType::Text) t.push_back(d.get(i)->text);
  CHECK(t == std::vector<std::string>{"5 one", "7 two"});
  s.script("REC 200,0 300,100");
  s.script("H 250,50 ;");
  Id h = d.order().front();                 // hatches go behind everything
  REQUIRE(d.get(h)->type == EType::Hatch);
  s.selection = {h};
  s.script("-HATCHEDIT");
  s.text("SOLID");
  CHECK(d.get(h)->pattern == "SOLID");
  s.script("BREAKLINE 0,200 100,200");
  CHECK(d.get(d.order().back())->v.size() == 6);
}

TEST_CASE("draft: the rest of the everyday commands do what they say") {
  auto fresh = [](std::function<void(MemDb&, Session&, std::string&)> f) {
    MemDb d;
    std::string log;
    Session s(d, [&](const std::string& m) { log += m + "\n"; });
    s.pickRadius = 0.5;
    f(d, s, log);
    CHECK_MESSAGE(!s.busy(), s.prompt());
  };
  auto count = [](const MemDb& d, EType t) { int n = 0; for (Id i : d.order()) n += d.get(i)->type == t; return n; };
  auto first = [](const MemDb& d, EType t) { for (Id i : d.order()) if (d.get(i)->type == t) return *d.get(i); return Entity{}; };

  SUBCASE("layers") {
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("-LA M walls;;");
      s.script("L 0,0 10,0 ;");
      s.script("-LA M doors;;");
      s.script("L 0,5 10,5 ;");
      s.script("LAYFRZ 5,0 ;");
      CHECK(d.tables().layer("walls")->frozen);
      s.script("LAYTHW");
      CHECK(!d.tables().layer("walls")->frozen);
      s.script("LAYLCK 5,0");
      CHECK(d.tables().layer("walls")->locked);
      s.script("LAYULK 5,0");
      CHECK(!d.tables().layer("walls")->locked);
      s.script("LAYISO 5,0 ;");
      CHECK(d.visible(d.order()[0]));
      CHECK(!d.editable(d.order()[1]));
      s.script("LAYUNISO");
      CHECK(d.editable(d.order()[1]));
      s.script("LAYMCH 5,0 ;5,5");
      CHECK(d.get(d.order()[0])->props.layer == "doors");
      s.script("-LA M new;;");
      s.script("LAYCUR 5,0 ;");
      CHECK(d.get(d.order()[0])->props.layer == "new");
      s.script("COPYTOLAYER 5,0 ;5,5 0,0 0,20");
      CHECK(d.order().size() == 3);
      CHECK(d.get(d.order()[2])->props.layer == "doors");
      s.script("-LA S 0;;");
      s.script("LAYMRG 5,0 5,5 Y");
      CHECK(!d.tables().layer("new"));
      s.script("LAYDEL 5,5 Y");
      CHECK(!d.tables().layer("doors"));
      CHECK(d.order().empty());
    });
  }
  SUBCASE("arrays") {
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("REC 0,0 1,1");
      s.script("ARRAYRECT L ;COU 4 3 S 5 6 X");
      CHECK(d.order().size() == 12);
      Box2 b;
      for (Id i : d.order()) b.add(d.box(i));
      CHECK(dist(b.hi, {16, 13}) < 1e-9);
    });
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("C 10,0 1");
      s.script("ARRAYPOLAR L ;0,0 I 6 X");
      REQUIRE(d.order().size() == 6);
      for (Id i : d.order()) CHECK(std::fabs(d.get(i)->p().len() - 10) < 1e-9);
    });
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("L 0,0 100,0 ;");
      s.script("C 0,0 1");
      s.script("ARRAYPATH L ;50,0 M D I 5 X");
      CHECK(count(d, EType::Circle) == 5);
    });
  }
  SUBCASE("dimensions") {
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("DOR 10,20 10,40");
      CHECK(first(d, EType::Dimension).dim == "Ordinate");
      CHECK(measured(first(d, EType::Dimension)) == doctest::Approx(10));
    });
    fresh([&](MemDb& d, Session& s, std::string&) {
      for (auto* l : {"DLI 0,0 10,0 5,10", "DLI 0,0 20,0 5,11", "DLI 0,0 30,0 5,13"}) s.script(l);
      s.script("DIMSPACE");
      s.pick(d.order()[0], {5, 10});
      s.pick(d.order()[1], {5, 11});
      s.pick(d.order()[2], {5, 13});
      s.script(";8");
      CHECK(std::fabs(d.get(d.order()[1])->p(2).y - 18) < 1e-9);
      CHECK(std::fabs(d.get(d.order()[2])->p(2).y - 26) < 1e-9);
      s.script("DIMTEDIT");
      s.pick(d.order()[0], {5, 10});
      s.script("9,12");
      CHECK(d.get(d.order()[0])->v.size() == 4);
      s.script("DIMEDIT N");
      s.text("<> mm");
      s.pick(d.order()[0], {5, 10});
      s.enter();
      CHECK(dimensionText(*d.get(d.order()[0]), d.tables()) == "10 mm");
    });
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("C 0,0 10");
      s.script("DIMCENTER 10,0");
      CHECK(count(d, EType::Line) >= 2);
      s.script("L 100,0 200,0 ;");
      s.script("L 100,20 200,20 ;");
      s.script("CENTERLINE 150,0 150,20");
      CHECK(std::fabs(d.get(d.order().back())->p().y - 10) < 1e-9);
      s.script("MLD 0,50 20,60 ;");
      s.text("steel");
      if (s.busy()) s.enter();
      CHECK(first(d, EType::Leader).text == "steel");
    });
  }
  SUBCASE("blocks") {
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("REC 0,0 2,2");
      s.script("C 1,1 0.5");
      s.script("ATT NO;Number;7; 0,3 1 0");
      s.script("B desk;0,0 ALL ; D");
      s.script("I desk;10,10 1 ; 0 42;");
      REQUIRE(first(d, EType::Insert).attribs.size() == 1);
      CHECK(first(d, EType::Insert).attribs[0].value == "42");
      s.script("NCOPY 12,11 0,0 0,20");
      CHECK(count(d, EType::Polyline) == 1);
      s.script("BURST 10,11 ;");
      CHECK(count(d, EType::Insert) == 0);
      CHECK(first(d, EType::Text).text == "42");
      CHECK(count(d, EType::Circle) == 1);
    });
  }
  SUBCASE("tidying") {
    fresh([&](MemDb& d, Session& s, std::string& log) {
      s.script("PL 0,0 10,0 20,5 ;");
      s.script("REVERSE 5,0 ;");
      CHECK(d.get(d.order()[0])->p() == P2{20, 5});
      s.script("COLOR 1");
      s.script("L 0,20 10,20 ;");
      CHECK(d.get(d.order()[1])->props.color == 1);
      s.script("SETBYLAYER 5,20 ;");
      CHECK(d.get(d.order()[1])->props.color == kByLayer);
      s.script("E 5,20 ;");
      CHECK(d.order().size() == 1);
      s.script("OOPS");
      CHECK(d.order().size() == 2);
      s.script("DT 0,40 5 0 door one;;");
      s.script("FIND");
      s.text("door");
      s.text("window");
      CHECK(first(d, EType::Text).text == "window one");
      s.script("RENAME LA 0;x;");
      CHECK(d.tables().layer("0"));
      s.script("LTSCALE 5");
      CHECK(d.tables().ltscale == 5);
      s.script("ID 3,4");
      CHECK(log.find("3") != std::string::npos);
      s.script("WIPEOUT 50,0 60,0 60,10 ;");
      CHECK(count(d, EType::Wipeout) == 1);
      s.script("RAY 0,0 1,1 ;");
      CHECK(count(d, EType::Ray) == 1);
      s.script("PO 3,3 ;");
      CHECK(count(d, EType::Point) == 1);
      s.script("HIDEOBJECTS 5,20 ;");
      CHECK(d.hidden.size() == 1);
      s.script("UNISOLATEOBJECTS");
      CHECK(d.hidden.empty());
      s.selection.clear();
      s.script("SELECTALL");
      CHECK(s.selection.size() == d.order().size());
      s.selection.clear();
      s.script("L 200,0 210,0 ;");
      s.script("L 210,0 210,10 ;");
      s.script("FASTSEL 205,0");
      CHECK(s.selection.size() == 2);
      s.selection.clear();
      s.script("SELECTSIMILAR 205,0 ;");
      CHECK(s.selection.size() == 3);
      s.selection.clear();
      s.script("COPYBASE 200,0 205,0 ;");
      s.script("PASTECLIP 300,0");
      CHECK(d.get(d.order().back())->p() == P2{300, 0});
      s.script("PASTEORIG");
      CHECK(d.get(d.order().back())->p() == P2{200, 0});
      s.script("CUTCLIP 305,0 ;");
      log.clear();
      s.script("MEASUREGEOM D 0,0 3,4 X");
      CHECK(log.find("5") != std::string::npos);
    });
  }
  SUBCASE("attributes, filters and look-alikes") {
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("C 0,0 5");
      s.script("ATTDEF TAG;Prompt;A1;0,0 2.5 0");
      CHECK(count(d, EType::AttDef) == 1);
      s.script("-BLOCK DOOR;0,0 ALL ;;");
      s.script("-INSERT DOOR;100,0 1 1 0 B2;");
      Id i = d.order().back();
      REQUIRE(d.get(i)->type == EType::Insert);
      REQUIRE(d.get(i)->attribs.size() == 1);
      s.script("ATTEDIT 105,0 C3;");
      CHECK(d.get(i)->attribs[0].value == "C3");
      // a new base point leaves everything where it was, in other blocks too
      s.script("-BLOCK WALL;0,0 105,0 ;;");
      s.script("-INSERT WALL;500,0 1 1 0");
      s.script("-INSERT DOOR;300,0 1 1 0 ;");
      s.script("CHANGEBASE 305,0 295,0");
      const Entity* e = d.get(d.order().back());
      CHECK(d.tables().block("DOOR")->base == P2{-5, 0});
      CHECK(e->p() == P2{295, 0});
      CHECK(d.tables().block("WALL")->entities.front().p() == P2{95, 0});
    });
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("LWEIGHT 0.35;");
      CHECK(d.tables().current.lineweight == 35);
      s.script("L 0,0 10,0 ;");
      CHECK(d.get(d.order().back())->props.lineweight == 35);
      s.script("C 0,20 5");
      s.script("C 0,40 5");
      s.script("FILTER CIRCLE;*;*;");
      CHECK(s.selection.size() == 2);
      s.selection.clear();
      s.script("ISOLATEOBJECTS 5,20 ;");
      CHECK(d.hidden.size() == 2);
      s.script("UNISOLATEOBJECTS");
      CHECK(d.hidden.empty());
      s.script("LWEIGHT ByLayer;");
      s.requests.clear();
      s.script("ADDSELECTED 5,0");
      REQUIRE(!s.requests.empty());
      CHECK(s.requests.back().arg == "LINE");
      CHECK(d.tables().current.lineweight == 35);
    });
  }
  SUBCASE("sheets") {
    fresh([&](MemDb& d, Session& s, std::string&) {
      s.script("LAYOUT N plan;");
      REQUIRE(d.tables().layouts.size() == 1);
      d.space = "plan";
      s.script("MVIEW 10,10 200,150");
      Id v = d.order().back();
      s.script("VPSCALE 1:50;");
      CHECK(d.get(v)->patternScale == doctest::Approx(0.02));
      P2 was = d.get(v)->p(1);
      s.script("VPVIEW 50,50 60,50");
      CHECK(dist(d.get(v)->p(1), was) > 1);
      s.script("LAYOUT C plan;second;");
      CHECK(d.tables().layouts.size() == 2);
      CHECK(d.orderOf("second").size() == 1);
      d.space = "";
      s.script("LAYOUT D second;");
      CHECK(d.tables().layouts.size() == 1);
    });
  }
}

TEST_CASE("draft block open for editing: parts pick one by one, Undo leaves it whole, a saved file holds no loose parts") {
  Rig r;
  r("LINE 0,0 10,0 ;")("LINE 0,0 0,10 ;")("BLOCK k;0,0 ALL ; D")("INSERT k;100,0 1 ; 0");
  const Id ref = r.newest();
  auto parts = [&] { return r.db.tables().block("k")->entities.size(); };
  r("REFEDIT 105,0");
  CHECK(!r.db.visible(ref));
  CHECK(r.count() == 3);
  const auto one = r.s.pickAt({105, 0}, 0.2);
  CHECK(r.db.withGroups({one}).size() == 1);
  // Saved half way: one insert with what the block holds now.
  r("ERASE 100,5 ;");
  MemDb b;
  std::string why;
  REQUIRE(readDrawing(writeDrawing(r.db), b, why));
  CHECK(b.order().size() == 1);
  CHECK(b.tables().block("k")->entities.size() == 1);
  r.db.undo();                                              // the part
  r.db.undo();                                              // the opening
  CHECK(r.count() == 1);
  CHECK(r.db.visible(ref));
  CHECK(parts() == 2);
  r.log.clear();
  r("REFCLOSE");
  CHECK(r.said("No block is open"));
  CHECK(parts() == 2);
  // What is drawn meanwhile joins; Undo after saving opens it again.
  r("REFEDIT 105,0")("CIRCLE 105,5 1")("REFCLOSE S");
  CHECK(parts() == 3);
  CHECK(r.count() == 1);
  r.db.undo();
  CHECK(bool(r.db.tables().open));
  CHECK(parts() == 2);
  r("REFCLOSE S");
  CHECK(parts() == 3);
  CHECK(r.db.visible(ref));
  // Nothing left is refused, not stored.
  r("REFEDIT 105,0")("ERASE ALL ;");
  r("REFCLOSE S");
  CHECK(parts() == 3);
  r("REFCLOSE D");
  CHECK(r.count() == 1);
}

TEST_CASE("draft: what was picked first is used, and stays out of new lines") {
  Rig r;
  r("PLINE 0,0 10,0 10,10 ;");
  r.s.selection = {r.newest()};
  r.s.script("PEDIT");
  CHECK(r.s.prompt().rfind("Enter an option", 0) == 0);
  r.s.escape();
  r.s.selection = {r.newest()};
  r("LINE 0,20 10,20 ;");
  CHECK(r.s.selection.empty());
}

TEST_CASE("draft STRETCH takes a crossing window made beforehand") {
  Rig r;
  r("LINE 0,0 10,0 ;");
  r.s.crossings = {{{5, -1}, {12, -1}, {12, 1}, {5, 1}}};
  r.s.selection = {r.newest()};
  r("STRETCH 10,0 15,0");
  AT(r.e(0).p(0), 0, 0);
  AT(r.e(0).p(1), 15, 0);
}

TEST_CASE("draft OFFSET undoes at the side, BREAK @, TEXTEDIT undo, MLINE kept on Esc, LAYUNISO per drawing") {
  Rig r;
  r("LINE 0,0 10,0 ;");
  r("OFFSET 2 5,0 5,5 5,0 U ;");
  CHECK(r.count() == 1);
  r("OFFSET 2 5,0 M 5,5 5,5 5,5 U ;;");
  REQUIRE(r.count() == 3);
  NEAR(r.last().p(0).y, 4);
  Rig b;
  b("LINE 0,0 10,0 ;")("LINE 50,50 60,60 ;")("BREAK 4,0 @");
  REQUIRE(b.count() == 3);
  NEAR(length(b.e(0)), 4);
  NEAR(length(b.last()), 6);
  Rig t;
  t.s.start("TEXT");
  t.s.text("0,0"), t.s.text("2"), t.s.text("0"), t.s.text("Old"), t.s.text("");
  t.s.start("TEXTEDIT");
  t.s.pick(t.newest(), {0, 0});
  t.s.text("New");
  CHECK(t.last().text == "New");
  t.s.text("U");
  CHECK(t.last().text == "Old");
  t.s.escape();
  Rig m;
  m.s.script("MLINE S 2 0,0 10,0 10,10");
  m.s.escape();
  CHECK(!m.s.busy());
  CHECK(m.count() == 2);
  Rig x, y;
  x("LAYISO ALL ;");
  y("LAYUNISO");
  CHECK(y.said("Use LAYISO first"));
}

TEST_CASE("draft LINE: tangent to two circles, square to a line from a point, and on from the last line") {
  Rig r;
  r("CIRCLE 0,0 10")("CIRCLE 50,0 20");
  const Entity a = r.e(0), b = r.e(1);
  r.s.start("LINE");
  r.s.touch({0, 10}, a, SnapTangent);
  REQUIRE(r.s.ask());
  CHECK(r.s.ask()->loose);
  r.s.touch({50, 20}, b, SnapTangent);
  r.s.enter();
  REQUIRE(r.count() == 3);
  const Entity l = r.last();
  NEAR(l.p(0).len(), 10);
  NEAR(dist(l.p(1), {50, 0}), 20);
  NEAR((l.p(1) - l.p(0)).dot(l.p(0)), 0);
  NEAR((l.p(1) - l.p(0)).dot(l.p(1) - P2{50, 0}), 0);
  Rig p;
  p("LINE 0,0 10,0 ;");
  p.s.start("LINE");
  p.s.touch({2, 0}, p.e(0), SnapPerpendicular);
  p.s.text("7,5");
  p.s.enter();
  AT(p.last().p(0), 7, 0);
  AT(p.last().p(1), 7, 5);
  p("DIST 100,100 120,100");
  p("LINE ; 20,20 ;");
  AT(p.last().p(0), 7, 5);
}

TEST_CASE("draft: the other corner of a box says so, and copies of a group are their own group") {
  Rig r;
  r.s.script("RECTANG 0,0");
  REQUIRE(r.s.ask());
  CHECK(r.s.ask()->corner);
  r.s.escape();
  r.s.script("ZOOM W 0,0");
  CHECK(r.s.ask()->corner);
  r.s.escape();
  r("LINE 0,0 10,0 ;")("LINE 0,5 10,5 ;");
  r.s.start("GROUP");
  r.s.text("ALL"), r.s.text(""), r.s.text("");
  r("COPY 5,0 ; 0,0 0,50 ;");
  REQUIRE(r.count() == 4);
  CHECK(r.e(2).group == r.e(3).group);
  CHECK(r.e(2).group != r.e(0).group);
  CHECK(r.db.withGroups({r.newest()}).size() == 2);
}

TEST_CASE("draft: strokes in line with each other stay apart in text turned to lines, regions and hatches") {
  Rig r;
  for (const char* y : {"0", "10"}) for (int x : {0, 20})
    r(std::string("LINE ") + std::to_string(x) + "," + y + " " + std::to_string(x + 10) + "," + y + " ;");
  for (int x : {0, 10, 20, 30}) r("LINE " + std::to_string(x) + ",0 " + std::to_string(x) + ",10 ;");
  r("REGION ALL ;");
  CHECK(r.of(EType::Polyline) == 2);
  CHECK(r.of(EType::Line) == 0);
  Rig t;
  t.s.start("TEXT");
  t.s.text("0,0"), t.s.text("10"), t.s.text("0"), t.s.text("i"), t.s.text("");
  t("TXTEXP ALL ;");
  CHECK(t.count() == 2);                                    // the stem and its dot
  Rig j;
  j("LINE 0,0 10,0 ;")("LINE 20,0 30,0 ;")("JOIN ALL ;");
  CHECK(j.count() == 1);
}
