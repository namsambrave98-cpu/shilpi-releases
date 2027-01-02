// The less common tools, each run to its result.
#include <doctest.h>

#include <akriti/draft/display.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/constrain.hpp>
#include <akriti/draft/fields.hpp>
#include <akriti/draft/pdf.hpp>
#include <akriti/draft/sheetset.hpp>
#include <akriti/draft/spell.hpp>
#include <akriti/draft/text.hpp>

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
  std::vector<Entity> all(EType t) const { std::vector<Entity> o; for (Id i : db.order()) if (db.get(i)->type == t) o.push_back(*db.get(i)); return o; }
  int of(EType t) const { return int(all(t).size()); }
  bool said(const std::string& w) const { return log.find(w) != std::string::npos; }
};
double total(const std::vector<Entity>& es) { double n = 0; for (auto& e : es) n += length(e); return n; }
}  // namespace

TEST_CASE("draft EXTRIM") {
  Rig r;
  r("CIRCLE 0,0 10")("LINE -20,0 20,0 ;")("LINE 0,-5 0,5 ;")("LINE -30,30 30,30 ;")("EXTRIM 0,10 15,15");
  CHECK(total(r.all(EType::Line)) == doctest::Approx(20 + 10 + 60));
  r.db.undo();
  r("EXTRIM 0,10 1,1");
  CHECK(r.of(EType::Line) == 4);                           // two stubs, the short one untouched since nothing crosses it, the far one
  CHECK(total(r.all(EType::Line)) == doctest::Approx(20 + 10 + 60));
  Rig q;
  q("LINE 0,-50 0,50 ;")("CIRCLE 0,0 10")("XLINE H 3,3 ;")("EXTRIM 0,40 5,5");
  REQUIRE(q.of(EType::Arc) == 1);
  AT(pointAt(q.all(EType::Arc)[0], kPi), -10, 0);
  REQUIRE(q.of(EType::Ray) == 1);
  AT(q.all(EType::Ray)[0].p(0), 0, 3);
  CHECK(q.all(EType::Ray)[0].p(1).x < 0);
}

TEST_CASE("draft MOCORO, MSTRETCH, XPLODE") {
  Rig r;
  r("LINE 0,0 10,0 ;")("MOCORO 5,0 ; 0,0 M 5,5 R 90 S 2 C @0,0 U X");
  auto l = r.all(EType::Line);
  REQUIRE(l.size() == 2);                                  // Undo took back the scaling, the copy stays
  std::vector<double> len{length(l[0]), length(l[1])};
  std::sort(len.begin(), len.end());
  NEAR(len[0], 10);
  NEAR(len[1], 20);
  AT(l[0].p(0), 5, 5);
  Rig m;
  m("RECTANG 0,0 10,10")("RECTANG 20,0 30,10")("MSTRETCH 8,12 12,-2 28,12 32,-2 ; 0,0 5,0");
  for (auto& e : m.all(EType::Polyline)) NEAR(area(e), 150);
  Rig x;
  x("RECTANG 0,0 10,10")("XPLODE 5,0 ; C red;");
  CHECK(x.of(EType::Line) == 4);
  for (auto& e : x.all(EType::Line)) CHECK(e.props.color == 1);
}

TEST_CASE("draft CLOSELINE") {
  Rig r;
  r("LINE 0,0 10,0 ;")("LINE 12,3 12,20 ;")("CLOSELINE 9,0 12,4 ;");
  auto l = r.all(EType::Line);
  AT(l[0].p(1), 12, 0);
  AT(l[1].p(0), 12, 0);
  Rig q;                                                   // parallel lines get a round end
  q("LINE 0,0 10,0 ;")("LINE 0,4 8,4 ;")("CLOSELINE 9,0 7,4 ;");
  REQUIRE(q.of(EType::Arc) == 1);
  auto a = q.all(EType::Arc)[0];
  NEAR(a.radius, 2);
  AT(a.p(), 10, 2);
  AT(pointAt(a, (a.a0 + a.a1) / 2), 12, 2);
  AT(q.all(EType::Line)[1].p(1), 10, 4);
  Rig p;
  p("PLINE 0,0 10,0 10,10 ;")("CLOSELINE 5,0 10,5 ;");
  CHECK(isClosed(p.all(EType::Polyline)[0]));
}

TEST_CASE("draft text: TEXTFIT, TEXTMASK, TXTEXP, ARCTEXT") {
  Rig r;
  r("DT 0,0 5 0 Hello;;")("TEXTFIT 1,1 100,0 ;");
  Box2 b = boundsIn(r.all(EType::Text)[0], r.db.tables());
  CHECK(b.hi.x == doctest::Approx(100).epsilon(1e-3));
  r("LINE -10,2 120,2 ;")("DRAWORDER 50,2 ; B")("TEXTMASK .5 ALL ;");
  CHECK(r.of(EType::Wipeout) == 1);
  auto order = r.db.order();
  REQUIRE(order.size() == 3);
  CHECK(r.db.get(order[1])->type == EType::Wipeout);
  CHECK(r.db.get(order[2])->type == EType::Text);
  r("TEXTUNMASK ALL ;");
  CHECK(r.of(EType::Wipeout) == 0);
  CHECK(r.all(EType::Text)[0].group.empty());
  r("ERASE 50,2 ;")("TXTEXP ALL ;");
  CHECK(r.of(EType::Text) == 0);
  Box2 k;
  for (Id i : r.db.order()) k.add(r.db.box(i));
  CHECK(k.hi.x == doctest::Approx(100).epsilon(0.05));
  Rig a;
  a("CIRCLE 0,0 50")("ARCTEXT 50,0 AROUND;5 2 O");
  auto t = a.all(EType::Text);
  REQUIRE(t.size() == 6);
  CHECK(t[0].text == "A");
  CHECK(t[0].p().x < 0);                                   // reads left to right over the top
  CHECK(t[5].p().x > 0);
  for (auto& e : t) CHECK(std::fabs(e.p().len() - 52) < 0.2);
}

TEST_CASE("draft SUPERHATCH fills an area with blocks and cuts them at its edge") {
  Rig r;
  r("CIRCLE 0,0 1")("BLOCK dot;0,0 ALL ; D")("RECTANG 10,10 20,15")("SUPERHATCH B dot;1 0 11,11 ;");
  auto in = r.all(EType::Insert);
  CHECK(in.size() == 15);                                  // five across, three up, the top row cut
  int cut = 0;
  for (auto& e : in) {
    cut += !e.loops.empty();
    const Box2 b = boundsIn(e, r.db.tables());
    CHECK(b.hi.y < 15 + 1e-6);
    CHECK(b.hi.x < 20 + 1e-6);
  }
  CHECK(cut >= 5);
  r("ERASE L ;")("CIRCLE 100,100 10")("CIRCLE 100,100 3")("SUPERHATCH W 100,107 ;");
  REQUIRE(r.of(EType::Wipeout) == 1);
  Entity rim = r.all(EType::Wipeout)[0];
  rim.type = EType::Polyline;
  rim.closed = true;
  CHECK(area(rim) == doctest::Approx(kPi * 91).epsilon(0.01));
}

TEST_CASE("draft lists: AREATABLE, DATAEXTRACTION, RAPIDDIST") {
  Rig r;
  r("RECTANG 0,0 10,10")("CIRCLE 30,5 5")("AREATABLE Y Y 5,5 O 35,5 ; 0,-20");
  CHECK(r.said("Total area = 178.5398"));
  bool sum = false, one = false;
  for (auto& e : r.all(EType::Text)) sum |= e.text == "178.5398", one |= e.text == "100";
  CHECK(sum);
  CHECK(one);
  CHECK(r.of(EType::MText) == 2);
  r("DATAEXTRACTION E F");
  REQUIRE(!r.s.requests.empty());
  CHECK(r.s.requests.back().what == "savelist");
  CHECK(r.s.requests.back().arg.find("Circle\t0\t1\t31.4159\t78.5398") != std::string::npos);
  r("RAPIDDIST 15,5 ;");
  CHECK(r.said("Distances: 15"));                          // the gap between the rectangle and the circle
  r("CIRCLE 100,100 1")("BLOCK dot;100,100 L ; D")("INSERT dot;60,0 1 ; 0")("DATAEXTRACTION B T 0,-60");
  bool dot = false;
  for (auto& e : r.all(EType::Text)) dot |= e.text == "dot";
  CHECK(dot);
}

TEST_CASE("draft TOLERANCE and VIEWPORTS") {
  Rig r;
  r("TOLERANCE PO D0.2;A;B;; 0,0");
  CHECK(r.of(EType::MText) == 3);
  CHECK(r.all(EType::MText)[0].text == "\xC3\x98" "0.2");
  CHECK(r.of(EType::Polyline) == 4);
  Tables t = r.db.tables();
  t.layouts = {LayoutDef{}};
  r.db.setTables(t);
  r.db.space = r.db.tables().layouts[0].name;
  r("VIEWPORTS 3 H 0,0 200,100");
  auto v = r.all(EType::Viewport);
  REQUIRE(v.size() == 3);
  NEAR(v[0].sx, 200);
  NEAR(v[1].sx, 100);
}

TEST_CASE("draft AUTOLAYER, SETVAR, ALIASEDIT, BSAVE") {
  Rig r;
  r("AUTOLAYER ON")("DLI 0,0 10,0 5,5")("LINE 0,0 10,0 ;")("DT 0,0 5 0 x;;");
  CHECK(r.all(EType::Dimension)[0].props.layer == "Dimensions");
  CHECK(r.all(EType::Text)[0].props.layer == "Text");
  CHECK(r.all(EType::Line)[0].props.layer == "0");
  r("AUTOLAYER A LINE;Lines;OF")("LINE 0,0 10,0 ;");
  CHECK(r.all(EType::Line)[1].props.layer == "0");
  r("SETVAR LTSCALE;2.5");
  NEAR(r.db.tables().ltscale, 2.5);
  r("TEXTSIZE 7");                                         // the name on its own
  NEAR(r.db.tables().textHeight, 7);
  r("SETVAR LUPREC;99");
  CHECK(r.said("That is not a value it takes"));
  r("SETVAR ?;");
  CHECK(r.said("FILLETRAD"));
  for (auto& v : variables()) { INFO(v.name); CHECK(v.set(r.s, v.get(r.s))); }   // each takes its own value back
  r("ALIASEDIT A QQ;CIRCLE;;")("QQ 0,0 3");
  CHECK(r.of(EType::Circle) == 1);
  r("ALIASEDIT R QQ;;");
  CHECK(!Commands::instance().find("QQ"));
  Rig b;
  b("LINE 0,0 10,0 ;")("BLOCK k;0,0 ALL ; D")("INSERT k;0,0 1 ; 0")("REFEDIT 5,0")("CIRCLE 5,5 1")("REFSET A 6,5 ;")("BSAVE");
  CHECK(b.db.tables().block("k")->entities.size() == 2);
  b("REFCLOSE D");
  CHECK(b.db.tables().block("k")->entities.size() == 2);
}

TEST_CASE("draft ACTRECORD plays back the same") {
  Rig r;
  r("ACTRECORD");
  r.s.text("LINE");
  r.s.point({1, 2});
  r.s.text("@10,0");
  r.s.enter();
  r("CIRCLE 5,5 3");
  r.s.text("ERASE");
  r.s.window({{0, 0}, {20, 0}, {20, 3}, {0, 3}}, true);
  r.s.enter();
  r("ARS");
  REQUIRE(!r.s.requests.empty());
  const std::string all = r.s.requests.back().arg;
  CHECK(all.find("ARS") == std::string::npos);              // stopping is no step, by its short form either
  Rig q;
  INFO(all);
  q(all);
  CHECK(q.db.order().size() == r.db.order().size());
  CHECK(q.of(EType::Circle) == r.of(EType::Circle));
}

TEST_CASE("draft COMPARE shows what differs between two drawings") {
  Rig a, b;
  for (Rig* r : {&a, &b}) {
    (*r)("LINE 0,0 100,0 ;")("CIRCLE 50,50 10")("LINE 200,0 200,5 ;")("BLOCK door;200,0 200,2 ; D")("INSERT door;0,80 1 1 0");
  }
  MemDb same;
  auto n = compareDrawings(same, a.db, b.db);
  CHECK(n.first == 0);
  CHECK(n.second == 0);
  CHECK(std::all_of(same.order().begin(), same.order().end(), [&](Id i) { return same.get(i)->props.layer == "Same"; }));
  a("CIRCLE 20,20 3");
  b("ERASE 50,60 ;")("CIRCLE 50,50 12")("-LAYER M Wall;;")("LINE 80,0 80,3 ;");
  const auto before = a.db.order().size();
  MemDb out;
  n = compareDrawings(out, a.db, b.db);
  CHECK(n.first == 2);                                     // the small circle and the old size of the big one
  CHECK(n.second == 2);
  CHECK(a.db.order().size() == before);
  int only = 0, other = 0, box = 0;
  for (Id i : out.order()) {
    const auto& e = *out.get(i);
    CHECK(e.props.color == kByLayer);
    only += e.props.layer == "Only in this", other += e.props.layer == "Only in the other", box += e.props.layer == "Differences";
  }
  CHECK(only == 2);
  CHECK(other == 2);
  CHECK(box == 3);                                         // both sizes of the circle share one box
  // The same block name with other contents.
  Rig c, d;
  c("LINE 0,0 10,0 ;")("BLOCK b;0,0 5,0 ; D")("INSERT b;0,0 1 1 0");
  d("LINE 0,0 20,0 ;")("BLOCK b;0,0 5,0 ; D")("INSERT b;0,0 1 1 0");
  MemDb o2;
  n = compareDrawings(o2, c.db, d.db);
  CHECK(n.first == 1);
  CHECK(n.second == 1);
  for (auto& [name, def] : o2.tables().blocks) for (auto& e : def->entities) CHECK(e.props.color == kByBlock);
  c("-LAYER M Old;;")("CIRCLE 0,50 5")("-LAYER S 0;OFF Old;;");
  MemDb o3;
  CHECK(compareDrawings(o3, c.db, d.db).first == 1);       // what is switched off doesn't count
  std::vector<double> w;
  for (Id i : o2.order()) if (o2.get(i)->type == EType::Insert) w.push_back(o2.box(i).hi.x - o2.box(i).lo.x);
  std::sort(w.begin(), w.end());
  REQUIRE(w.size() == 2);
  NEAR(w[0], 10);
  NEAR(w[1], 20);
}

TEST_CASE("draft CLOSELINE makes one line of two behind each other, a missed pick asks again") {
  Rig r;
  r("LINE 0,0 40,0 ;")("LINE 60,0 100,0 ;")("CLOSELINE 30,20 30,0 70,0 ;");
  CHECK(r.said("Nothing there"));
  auto l = r.all(EType::Line);
  REQUIRE(l.size() == 1);
  NEAR(length(l[0]), 100);
}

TEST_CASE("draft PDF pages: names, placing over and as objects") {
  auto p = pdfPage("a/plan.PDF|3");
  REQUIRE(p);
  CHECK(p->first == "a/plan.PDF");
  CHECK(p->second == 3);
  CHECK(pdfPage("a/plan.pdf")->second == 1);
  CHECK(!pdfPage("a/plan.dwg"));
  CHECK(pdfPath("x.pdf", 1) == "x.pdf");
  CHECK(pdfPath("x.pdf", 2) == "x.pdf|2");
  // What the reader gives: inches, and texts with the length they have on the page.
  auto page = [] {
    auto c = std::make_shared<Clipboard>();
    MemDb q;
    std::string why;
    REQUIRE(readDrawing("AKRITI-DRAWING\t1\nT\tPDF_Dash1\t0.1,-0.05\tDashes\nL\tPDF_Text\t7\t-\tContinuous\t-3\t1\t0\t0\t1\t0\t\n"
                        "E\tLINE\tv=0,0;4,0\tlt=PDF_Dash1\nE\tTEXT\tla=PDF_Text\tv=1,1\ttx=Kitchen\tht=0.1\tat=0\tbw=0.7\n", q, why));
    settlePdf(q);
    c->tables = q.tables();
    for (Id i : q.order()) c->entities.push_back(*q.get(i));
    return c;
  };
  Rig r;
  r.s.brought = page();
  r("-PDFIMPORT 100,50 ; 90");
  REQUIRE(r.of(EType::Line) == 1);
  AT(r.all(EType::Line)[0].p(0), 100, 50);
  AT(r.all(EType::Line)[0].p(1), 100, 50 + 4 * 25.4);
  CHECK(r.db.tables().linetype("PDF_Dash1"));
  NEAR(r.all(EType::Line)[0].props.ltscale * r.db.tables().ltscale, 25.4);
  REQUIRE(r.of(EType::Text) == 1);
  const Entity t = r.all(EType::Text)[0];
  NEAR(t.height, 2.54);
  const Box2 b = layoutText(t, r.db.tables()).box;
  CHECK(b.hi.x - b.lo.x == doctest::Approx(0.7 * 25.4).epsilon(0.01));
  CHECK(!r.s.brought);
  r.db.undo();
  CHECK(r.db.order().empty());
  // Two points of the page that lie 2 units apart are 1000 apart in truth.
  r.s.brought = page();
  r("-PDFIMPORT 0,0 R 0,0 2,0 1000 0");
  NEAR(length(r.all(EType::Line)[0]), 4 * 25.4 * 500);
  // Attached: a block that points at the file.
  Tables q = r.db.tables();
  BlockDef k;
  k.name = "plan", k.path = "plan.pdf|2", k.entities = {makeLine({0, 0}, {1, 0})};
  q.blocks["plan"] = std::make_shared<const BlockDef>(k);
  r.db.setTables(q);
  r.s.str["pdfname"] = "plan";
  r("PDFATTACH 10,10 2 0");
  REQUIRE(r.of(EType::Insert) == 1);
  NEAR(r.all(EType::Insert)[0].sx, 2);
  MemDb back;
  std::string why;
  REQUIRE(readDrawing(writeDrawing(r.db), back, why));
  CHECK(back.tables().block("plan")->path == "plan.pdf|2");
}

TEST_CASE("draft VPCLIP: a viewport of any outline") {
  Rig r;
  Tables t = r.db.tables();
  t.layouts = {LayoutDef{}};
  r.db.setTables(t);
  r("LINE 0,0 100,0 ;")("LINE 50,-50 50,50 ;");
  r.db.space = r.db.tables().layouts[0].name;
  r("MVIEW 0,0 200,100");
  auto shows = [&](P2 p) { auto e = r.all(EType::Viewport)[0]; return e.p(1) + (p - e.p()) / e.patternScale; };
  const P2 was = shows({120, 60});
  r("CIRCLE 120,60 30")("VPCLIP 150,60");
  auto v = r.all(EType::Viewport)[0];
  REQUIRE(v.loops.size() == 1);
  CHECK(r.of(EType::Circle) == 0);
  NEAR(v.sx, 60);
  NEAR(v.p().x, 120);
  NEAR(shows({120, 60}).x, was.x);                         // the model did not move
  NEAR(shows({120, 60}).y, was.y);
  for (P2 p : viewportOutline(v)) NEAR(dist(p, {120, 60}), 30);
  MemDb back;
  std::string why;
  REQUIRE(readDrawing(writeDrawing(r.db), back, why));
  bool kept = false;
  for (Id i : back.orderOf(r.db.space)) kept |= back.get(i)->loops.size() == 1;
  CHECK(kept);
  r("VPCLIP D");
  CHECK(r.all(EType::Viewport)[0].loops.empty());
  r("VPCLIP P 100,40 140,40 140,60 120,60 120,80 100,80 ;");
  v = r.all(EType::Viewport)[0];
  REQUIRE(v.loops.size() == 1);
  CHECK(v.loops[0].size() == 6);
  auto g = grips(v);
  REQUIRE(g.size() == 7);
  moveGrip(v, 1, {80, 40});
  NEAR(v.sx, 60);
  NEAR(viewportOutline(v)[0].x, 80);
  Entity turned = v;
  transform(turned, Xform::rotate({100, 60}, kPi / 2));
  NEAR(turned.sx, v.sy);
  NEAR(turned.p(1).x, v.p(1).x);
  r("MOVE L ; 0,0 10,0");
  NEAR(r.all(EType::Viewport)[0].p().x, 130);
  PlotJob j;
  j.space = r.db.space;
  CHECK(!plotPdf(r.db, j).empty());
  r("VPCLIP P 100,40 140,40 ;");
  CHECK(r.said("no area"));
  r("LINE 0,-50 10,-50 ;")("VPCLIP 5,-50");
  CHECK(r.said("Pick a closed shape"));
  r("MVIEW 300,0 400,50");
  CHECK(r.of(EType::Viewport) == 2);
  r("CIRCLE 350,25 20")("VPCLIP 300,20 370,25");
  CHECK(r.all(EType::Viewport)[1].loops.size() == 1);
  CHECK(r.of(EType::Circle) == 0);
}

TEST_CASE("draft FIELD: texts that work themselves out") {
  Rig r;
  r("REC 0,0 2000,1000")("-FIELD A M 1000,0 ; 0,-100");
  REQUIRE(r.of(EType::Text) == 1);
  CHECK(r.all(EType::Text)[0].text == "2.00 m\xC2\xB2");
  CHECK(r.all(EType::Text)[0].field == "%<Area m2:2>%");
  r("SCALE 1000,0 ; 0,0 2");
  CHECK(r.all(EType::Text)[0].text == "8.00 m\xC2\xB2");
  r.db.undo();
  CHECK(r.all(EType::Text)[0].text == "2.00 m\xC2\xB2");
  r("COPY 1000,0 0,-100 ; 0,0 5000,0 ;");                  // both: the copy measures the copy
  r("SCALE 6000,0 ; 5000,0 3");
  CHECK(r.all(EType::Text)[0].text == "2.00 m\xC2\xB2");
  CHECK(r.all(EType::Text)[1].text == "18.00 m\xC2\xB2");
  auto kept = [&] {
    MemDb b;
    std::string why;
    REQUIRE(readDrawing(writeDrawing(r.db), b, why));
    std::string all;
    for (Id i : b.order()) if (auto* e = b.get(i); e->type == EType::Text) all += e->text + "|" + e->field + "|" + std::to_string(e->sources.size()) + ";";
    return all;
  };
  CHECK(kept() == "2.00 m\xC2\xB2|%<Area m2:2>%|1;18.00 m\xC2\xB2|%<Area m2:2>%|1;");
  r("ERASE 1000,0 ;");
  CHECK(r.all(EType::Text)[0].text == "####");
  r("ERASE ALL ;");
  // Typed by hand, mixed with words, several at once.
  r("CIRCLE 0,0 10")("LINE 100,0 130,0 ;")("-FIELD W Total: %<Length :1>% on %<Layer @1>%;10,0 115,0 ; 0,50");
  CHECK(r.all(EType::Text)[0].text == "Total: 92.8 on 0");
  r("TEXTEDIT 1,51 plain;;");
  CHECK(r.all(EType::Text)[0].text == "plain");
  CHECK(r.all(EType::Text)[0].field.empty());
  r.db.file = "/x/Kitchen plan.dwg";
  r("DT 0,80 2.5 0 %<File>% %<Date yyyy>% %<Nonsense>%;;");
  CHECK(r.all(EType::Text)[1].text == "Kitchen plan " + dateText("yyyy") + " ####");
  r.db.file = "/x/Other.dwg";
  CHECK(r.db.updateFields(true));
  CHECK(r.all(EType::Text)[1].text.rfind("Other ", 0) == 0);
  // A title block whose attribute gives the sheet's name.
  Tables t = r.db.tables();
  t.layouts = {LayoutDef{}, LayoutDef{}};
  t.layouts[1].name = "Section A";
  r.db.setTables(t);
  r("ATTDEF SHEET;Sheet;%<Sheet>% %<SheetNumber>%/%<Sheets>%;0,0 5 0");
  r("BLOCK title;0,0 L ; D");
  r.db.space = "Section A";
  r("INSERT title;0,0 1 ; 0 ;");
  REQUIRE(r.of(EType::Insert) == 1);
  CHECK(r.all(EType::Insert)[0].attribs[0].value == "Section A 2/2");
  r("LAYOUT R ;Section B;");
  bool renamed = false;
  for (auto& l : r.db.tables().layouts) for (Id i : r.db.orderOf(l.name)) if (auto* e = r.db.get(i); e->type == EType::Insert) renamed |= e->attribs[0].value == "Section B 2/2";
  CHECK(renamed);
  r.db.space.clear();
  CHECK(dateText("d/M").find('/') != std::string::npos);
}

TEST_CASE("draft SPELL") {
  Speller k;
  k.load("kitchen\nplatform\nwall\npanel\npaneling\nthe\nplywood\nIndia\nreceive\ncan't\nform\r\n");
  CHECK(k.knows("KITCHEN"));
  CHECK(k.knows("wall's"));
  CHECK(k.knows("India"));
  CHECK(!k.knows("india"));
  CHECK(k.guesses("PLTFORM")[0] == "PLATFORM");
  CHECK(k.guesses("Recieve")[0] == "Receive");
  CHECK(k.guesses("wallpanel")[0] == "wall panel");
  auto bad = [&](const char* t) { std::string o; for (auto& m : misspelt(t, k)) o += m.word + "@" + std::to_string(m.at) + " "; return o; };
  CHECK(bad("the kitchn, 12mm plywod M10x30 A_xyz plan.dwg SS MDF can't") == "kitchn@4 plywod@17 ");
  CHECK(bad("WALL\nPANNEL 5'-6\"") == "PANNEL@5 ");
  auto& book = Speller::instance();
  book.load("kitchen\nplatform\nwall\npanel\n");
  Rig r;
  r("DT 0,0 5 0 KITCHEN PLTFORM;pannel pannel xylo;;")("SPELL ;;C;panel;D;");
  CHECK(r.all(EType::Text)[0].text == "KITCHEN PLATFORM");
  CHECK(r.all(EType::Text)[1].text == "panel panel xylo");
  CHECK(r.said("3 word(s) changed"));
  CHECK(book.learnt.count("xylo"));
  book.learnt.clear();
}

TEST_CASE("draft constraints: rules and named sizes") {
  auto line = [](Rig& r, int i) { return r.all(EType::Line).at(std::size_t(i)); };
  {
    Rig r;                                                 // level and upright, one line at a time
    r("LINE 0,0 100,5 ;")("GCHORIZONTAL 50,2.5");
    NEAR(line(r, 0).p(0).y, line(r, 0).p(1).y);
    NEAR(length(line(r, 0)), std::hypot(100, 5));
    r("LINE 200,0 210,80 ;")("GCPERPENDICULAR 50,2.5 205,40");
    NEAR(line(r, 1).p(0).x, line(r, 1).p(1).x);
    NEAR(length(line(r, 1)), std::hypot(10, 80));
    r("GCCOINCIDENT 99,2.5 205,1");                        // the second object comes to the first
    NEAR(dist(line(r, 0).p(1), line(r, 1).p(0)), 0);
    NEAR(length(line(r, 1)), std::hypot(10, 80));
    CHECK(r.db.tables().constraints.size() == 3);
    r("ROTATE L ; 0,0 30");                                // what the rules forbid is put right
    NEAR(line(r, 0).p(0).y, line(r, 0).p(1).y);
    NEAR(line(r, 1).p(0).x, line(r, 1).p(1).x);
    NEAR(dist(line(r, 0).p(1), line(r, 1).p(0)), 0);
    r.db.undo();
    r("ERASE L ;");
    CHECK(r.db.tables().constraints.size() == 1);
    CHECK(r.said("2 constraints removed"));
    r.db.undo();
    CHECK(r.db.tables().constraints.size() == 3);
  }
  {
    Rig r;                                                 // a cabinet front that follows its width
    r("REC 0,0 600,720")("AUTOCONSTRAIN ALL ;");
    CHECK(r.db.tables().constraints.size() == 4);
    r("-PARAMETERS N width;600;")("DCLINEAR 0,0 600,0 300,-50 width;")("DCLINEAR 600,0 600,720 700,300 h = width*1.2;");
    REQUIRE(r.db.tables().constraints.size() == 6);
    CHECK(r.db.tables().constraints[5].name == "h");
    r("-PARAMETERS E width;900;");
    auto p = r.all(EType::Polyline).at(0);
    NEAR(p.p(0).x, 0); NEAR(p.p(0).y, 0);
    NEAR(p.p(1).x, 900); NEAR(p.p(1).y, 0);
    NEAR(p.p(2).x, 900); NEAR(p.p(2).y, 1080);
    NEAR(p.p(3).x, 0); NEAR(p.p(3).y, 1080);
    r("-PARAMETERS R width;w;");
    CHECK(r.db.tables().constraints[5].worth == "w*1.2");
    r("-PARAMETERS E w;h/2;");
    CHECK(r.said("depends on itself"));
    r("-PARAMETERS D w;");
    CHECK(r.said("does not work out"));
    r("-PARAMETERS E w;-5;");
    CHECK(r.said("more than 0"));
    NEAR(r.all(EType::Polyline).at(0).p(1).x, 900);
    r("CAL w/3;");
    CHECK(r.said("= 300"));
    // Copies keep the rules among themselves, with names of their own.
    r("COPY 450,0 ; 0,0 2000,0 ;");
    CHECK(r.db.tables().constraints.size() == 12);
    MemDb b;
    std::string why;
    REQUIRE(readDrawing(writeDrawing(r.db), b, why));
    CHECK(b.tables().constraints.size() == 12);
    CHECK(b.tables().parameters == r.db.tables().parameters);
    for (std::size_t i = 0; i < b.tables().constraints.size(); ++i) for (auto& q : offBy(b.tables().constraints[i], [&](Id k) { return b.get(k); })) CHECK(std::fabs(q) < 1e-6);
    r("-PARAMETERS E w;600;");
    NEAR(r.all(EType::Polyline).at(1).p(1).x - r.all(EType::Polyline).at(1).p(0).x, 600);
    r("DELCONSTRAINT 300,0 ;");
    CHECK(r.db.tables().constraints.size() == 6);
  }
  {
    Rig r;                                                 // circles, touching, the same, mirrored
    r("CIRCLE 0,0 10")("CIRCLE 50,3 20")("GCEQUAL 10,0 70,3");
    NEAR(r.all(EType::Circle).at(1).radius, 10);
    r("GCTANGENT 10,0 60,3");
    NEAR(dist(r.all(EType::Circle).at(0).p(), r.all(EType::Circle).at(1).p()), 20);
    NEAR(r.all(EType::Circle).at(0).p().x, 0);
    r("DCRADIUS 10,0 30,30 25;");
    NEAR(r.all(EType::Circle).at(1).radius, 25);
    NEAR(dist(r.all(EType::Circle).at(0).p(), r.all(EType::Circle).at(1).p()), 50);
    auto low = r.all(EType::Circle).at(0).p() - P2{0, 25};
    r("DCRADIUS " + std::to_string(low.x) + "," + std::to_string(low.y) + " 30,30 7;");
    CHECK(r.said("does not go together"));
    NEAR(r.all(EType::Circle).at(0).radius, 25);
    Rig m;
    m("LINE 0,-100 0,100 ;")("CIRCLE 50,0 10")("CIRCLE -30,20 10")("GCSYMMETRIC 60,0 -20,20 0,50");
    NEAR(m.all(EType::Circle).at(1).p().x, -50);
    NEAR(m.all(EType::Circle).at(1).p().y, 0);
    m("GCFIX O 0,60")("MOVE 60,0 ; 0,0 10,5");
    NEAR(m.all(EType::Circle).at(1).p().x, -60);
    NEAR(m.all(EType::Circle).at(1).p().y, 5);
    m("GCCONCENTRIC 70,5 -50,5");
    NEAR(m.all(EType::Circle).at(1).p().x, 0);               // both on the line, the only way to do both
  }
  {
    Rig r;                                                 // an angle, a point on a line, a cut corner
    r("LINE 0,0 100,0 ;")("LINE 0,0 80,60 ;")("AUTOCONSTRAIN ALL ;")("DCANGULAR 50,0 40,30 60,20 30;");
    NEAR((line(r, 1).p(1) - line(r, 1).p(0)).angle(), kPi / 6);
    NEAR(length(line(r, 1)), 100);
    r("CIRCLE 50,40 5")("GCCOINCIDENT O 45,40 O 30,0");
    CHECK(r.said("has to be a point"));
    r("FILLET R 10 20,0 30,17.3");
    CHECK(r.of(EType::Arc) == 1);
    CHECK(r.said("removed with what it was about"));
    CHECK(r.db.tables().constraints.size() == 2);           // level and the angle are still so
  }
}

TEST_CASE("draft: a corner dragged by hand keeps its place, the rest follows") {
  Rig r;
  r("LINE 0,0 100,0 100,60 0,60 C")("AUTOCONSTRAIN ALL ;");
  CHECK(r.db.tables().constraints.size() == 8);
  r("STRETCH C 90,50 110,70 ; 100,60 130,80");
  INFO(r.log);
  auto l = r.all(EType::Line);
  for (auto& e : l) CHECK(((std::fabs(e.p(0).x - e.p(1).x) < 1e-6) != (std::fabs(e.p(0).y - e.p(1).y) < 1e-6)));
  NEAR(l.at(1).p(1).x, 130);
  NEAR(l.at(1).p(1).y, 80);
  NEAR(l.at(0).p(0).x, 0);
  NEAR(l.at(0).p(0).y, 0);
  CHECK(r.db.tables().constraints.size() == 8);
  r("ZOOM 0.7x");
  REQUIRE(!r.s.requests.empty());
  CHECK(r.s.requests.back().what == "zoomscale");
  // Many tied objects still go quickly: a row of 20 squares.
  Rig m;
  m("REC 0,0 50,50")("AUTOCONSTRAIN ALL ;");
  for (int i = 1; i < 20; ++i) m("REC " + std::to_string(i * 60) + ",0 " + std::to_string(i * 60 + 50) + ",50");
  m("AUTOCONSTRAIN ALL ;");
  CHECK(m.db.tables().constraints.size() == 80);
}

TEST_CASE("draft sheet set: a list that keeps its order, numbers and fields") {
  SheetSet s;
  s.path = "/job/Sample.aksheets";
  s.name = "Sample\thouse";
  s.about = "Woodwork";
  s.base = "/job/start.dwg";
  s.put({"A-101", "Ground floor", "/job/plans/ground.dwg", "Layout1", "Plans", true});
  s.put({"D-9", "Handrail", "/other/rail.dwg", "Layout1", "Details", false});
  CHECK(s.nextNumber("Plans") == "A-102");
  CHECK(s.nextNumber("Details") == "D-10");
  CHECK(s.nextNumber("New") == "D-10");
  s.put({s.nextNumber("Plans"), "First floor", "/job/plans/ground.dwg", "First", "Plans", true});
  REQUIRE(s.sheets.size() == 3);
  CHECK(s.sheets[1].title == "First floor");                // with its group
  CHECK(s.groups() == std::vector<std::string>{"Plans", "Details"});
  CHECK(s.move(0, 1));
  CHECK(!s.move(1, 1));                                     // the last of its group stays there
  CHECK(!s.move(0, -1));
  CHECK(s.sheets[0].title == "First floor");
  const std::string t = s.write();
  CHECK(t.find("plans/ground.dwg") != std::string::npos);
  CHECK(t.find("/job/plans") == std::string::npos);         // the folder can move as a whole
  SheetSet q;
  std::string why;
  REQUIRE(q.read(t, "/moved/Sample.aksheets", why));
  CHECK(q.name == "Sample house");
  CHECK(q.base == "/moved/start.dwg");
  REQUIRE(q.sheets.size() == 3);
  CHECK(q.sheets[0].file == "/moved/plans/ground.dwg");
  CHECK(!q.sheets[2].plot);
  CHECK(!q.read("something", "x", why));
  CHECK(q.list(false) == "No.\tTitle\nA-102\tFirst floor\nA-101\tGround floor\nD-9\tHandrail\n");

  // Texts on a sheet that say what the set says.
  SheetSet::current() = q;
  Rig r;
  Tables tb = r.db.tables();
  LayoutDef l;
  l.name = "First";
  tb.layouts = {l};
  r.db.setTables(tb);
  r.db.file = "/moved/plans/ground.dwg";
  r.db.space = "First";
  Entity e;
  e.type = EType::Text;
  e.v = {{0, 0}};
  e.field = "%<SetNumber>% %<SetTitle>%, %<SetName>%, %<SetCount>% sheets";
  e.text = "old";
  const Id id = r.db.add(e);
  r.db.updateFields(false);
  CHECK(r.db.get(id)->text == "A-102 First floor, Sample house, 3 sheets");
  SheetSet::current() = {};
  r.db.updateFields(true);
  CHECK(r.db.get(id)->text == "A-102 First floor, Sample house, 3 sheets");   // stays without the set

  PdfBook b;
  PlotJob j;
  j.space = "First";
  b.add(r.db, j, "A-102  First floor");
  b.add(r.db, j, "\xE0\xAE\x85");
  const std::string pdf = b.finish();
  CHECK(pdf.find("/Type /Outlines") != std::string::npos);
  CHECK(pdf.find("FEFF0B85") != std::string::npos);
  CHECK(pdf.find("/Count 2") != std::string::npos);
}

TEST_CASE("draft FLATTEN brings objects down to the paper") {
  Rig r;
  MemDb q;
  std::string why;
  r("LINE 0,0 10,0 ;")("CIRCLE 5,5 2");
  std::string t = writeDrawing(r.db);
  t.replace(t.find("\tv="), 3, "\thz=12.5\tv=");
  REQUIRE(readDrawing(t, r.db, why));
  CHECK(r.all(EType::Line)[0].lift == 12.5);
  CHECK(writeDrawing(r.db).find("hz=12.5") != std::string::npos);
  r("COPY 5,0 ; 0,0 0,20;");
  CHECK(r.all(EType::Line)[1].lift == 0);                   // a new object lies flat
  r("FLATTEN ALL ;");
  CHECK(r.said("1 object brought down to the paper, from up to 12.5"));
  CHECK(r.said("2 objects lie flat already"));
  CHECK(r.all(EType::Line)[0].lift == 0);
  r.db.undo();
  CHECK(r.all(EType::Line)[0].lift == 12.5);
}
