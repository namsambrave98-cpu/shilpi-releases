#include <doctest.h>

#include <akriti/draft/engine.hpp>
#include <akriti/draft/file.hpp>

using namespace ak::draft;

TEST_CASE("draft files: a drawing written and read back is the same drawing") {
  MemDb a;
  std::string log;
  Session s(a, [&](const std::string& m) { log += m + "\n"; });
  s.pickRadius = 0.2;
  Tables first = a.tables();
  first.linetypes = standardLinetypes(true);
  a.setTables(first);
  for (auto* l : {"-LA M walls;C 30;walls;L DASHED;walls;;", "L 0,0 10,0 10.123456789012,5.1 ;", "PL 0,0 W 1 2 10,0 A 10,10 L 0,10 C", "C 5,5 2", "A 0,0 1,1 2,0", "EL 0,0 10,0 2", "SPL 0,0 5,5 10,0 ;", "REC 40,0 50,10", "H 45,5 ;",
                  "DT 0,-5 1 30 tab\tand \\ slash;;", "DLI 0,0 10,0 5,-3", "LE 0,0 5,5 9,5 note;", "ATT NO;Number?;7; 41,1 1 0", "B desk;40,0 W 39,-1 51,11 ; D", "I desk;100,0 2 ; 30 42;", "XL H 0,0 ;", "SO 0,0 1,0 0,1 1,1 ;"})
    s.script(l);
  CHECK_MESSAGE(!s.busy(), s.prompt());
  Tables t = a.tables();
  t.layouts = {LayoutDef{}};
  a.setTables(t);
  a.space = "Layout1";
  s.script("MVIEW 10,10 200,200");
  a.space = "";
  std::string text = writeDrawing(a), why;
  MemDb b;
  REQUIRE(readDrawing(text, b, why));
  CHECK(why == "");
  REQUIRE(b.orderOf("").size() == a.orderOf("").size());
  for (std::size_t i = 0; i < a.orderOf("").size(); ++i) CHECK(*a.get(a.orderOf("")[i]) == *b.get(b.orderOf("")[i]));
  CHECK(b.orderOf("Layout1").size() == 1);
  CHECK(b.tables().blocks.size() == 1);
  CHECK(*b.tables().block("desk") == *a.tables().block("desk"));
  CHECK(b.tables().layers == a.tables().layers);
  CHECK(writeDrawing(b) == text);
}

TEST_CASE("draft: what lies near a point is found through every change") {
  MemDb a;
  Session s(a, [](const std::string&) {});
  for (int i = 0; i < 50; ++i) s.script("L " + std::to_string(i * 10) + ",0 " + std::to_string(i * 10) + ",5 ;");
  auto near = [&](double x) { Box2 b; b.add(P2{x, 2}); return a.inBox(b.grown(1)).size(); };
  CHECK(near(100) == 1);
  CHECK(near(105) == 0);
  s.script("L 105,0 105,5 ;");
  CHECK(near(105) == 1);
  CHECK(a.undo());
  CHECK(near(105) == 0);
  a.begin("x");
  Entity e = *a.get(a.order()[0]);
  for (auto& v : e.v) v.p.x = 105;
  const Id id = a.add(e);
  CHECK(near(105) == 1);
  CHECK(near(105) == 1);
  a.erase(id);
  CHECK(near(105) == 0);
  CHECK(near(105) == 0);
  a.commit();
  a.space = "Layout1";
  CHECK(near(100) == 0);
  a.space = "";
  CHECK(near(100) == 1);
}

TEST_CASE("draft files: damaged text is refused or skipped, never trusted") {
  MemDb d;
  std::string why;
  CHECK(!readDrawing("hello", d, why));
  std::string h = "AKRITI-DRAWING\t1\n";
  for (auto* bad : {"E\tLINE\tv=1,2\n", "E\tCIRCLE\tv=0,0\tr=-1\n", "E\tNOPE\tv=0,0\n", "E\n", "E\tSPLINE\tv=0,0;1,1;2,2\tkn=0,1\n", "E\tHATCH\tv=\n", "A\tx\n", "B\n/B\n/B\n", "E\tCIRCLE\tv=nan,inf\tr=nan\n", "L\nT\nS\nD\nP\nU\n", "\t\t\t\n"}) {
    INFO(bad);
    CHECK(readDrawing(h + bad, d, why));
    CHECK(d.size() == 0);
  }
  // Cut anywhere, it still opens or says no.
  Session s(d);
  s.script("REC 0,0 10,10");
  s.script("H P SOLID;5,5 ;");
  std::string t = writeDrawing(d);
  for (std::size_t n = 0; n < t.size(); n += 13) { MemDb q; readDrawing(t.substr(0, n), q, why); }
}

TEST_CASE("draft plot: a PDF with one page per sheet") {
  MemDb d;
  Session s(d);
  s.script("REC 0,0 1000,500");
  s.script("DT 10,10 50 0 Hello;;");
  Tables t = d.tables();
  t.layouts = {LayoutDef{}};
  d.setTables(t);
  PlotJob j;
  std::string pdf = plotPdf(d, j);
  CHECK(pdf.rfind("%PDF-1.", 0) == 0);          // 1.6 when the sheet has layers to switch
  CHECK(pdf.find("/MediaBox [0 0 1190.5512 841.8898]") != std::string::npos);
  CHECK(pdf.size() > 600);
  PlotJob k = j;
  k.space = "Layout1";
  CHECK(plotPdf(d, {j, k}).find("/Count 2") != std::string::npos);
}
