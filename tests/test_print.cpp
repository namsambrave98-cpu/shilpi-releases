#include <akriti/draft/engine.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/layouts.hpp>
#include <akriti/plotstyles.hpp>
#include <akriti/sheet_templates.hpp>

#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

using namespace ak;

namespace {
// A .ctb file as AutoCAD writes one, with the deflate stream left unpacked.
std::string ctb(const std::string& text) {
  std::string z = "\x78\x01";
  z += char(1);
  const auto n = std::uint16_t(text.size());
  auto u16 = [&](std::uint16_t v) { z += char(v & 0xFF), z += char(v >> 8); };
  u16(n), u16(std::uint16_t(~n));
  z += text;
  std::uint32_t a = 1, b = 0;
  for (unsigned char c : text) a = (a + c) % 65521, b = (b + a) % 65521;
  const std::uint32_t adler = (b << 16) | a;
  for (int i = 3; i >= 0; --i) z += char((adler >> (8 * i)) & 0xFF);
  std::string out = "PIAFILEVERSION_2.0,CTBVER1,compress\r\npmzlibcodec";
  auto u32 = [&](std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out += char((v >> (8 * i)) & 0xFF);
  };
  u32(adler), u32(std::uint32_t(text.size())), u32(std::uint32_t(z.size()));
  return out + z;
}
double length(const std::vector<layouts::P2>& p) {
  double s = 0;
  for (std::size_t i = 1; i < p.size(); ++i) s += std::hypot(p[i][0] - p[i - 1][0], p[i][1] - p[i - 1][1]);
  return s;
}
const layouts::Item* strokeOfLength(const layouts::Page& p, double mm) {
  for (auto& g : p.groups)
    for (auto& it : g.items)
      if (it.kind == layouts::Item::Stroke)
        for (auto& path : it.paths)
          for (std::size_t i = 1; i < path.size(); ++i)   // a border is one path: look at its sides
            if (std::abs(length(path) - mm) < 0.01 || std::abs(length({path[i - 1], path[i]}) - mm) < 0.01) return &it;
  return nullptr;
}
draft::Entity lineOf(double x0, double y0, double x1, double y1, int color) {
  draft::Entity e;
  e.type = draft::EType::Line;
  e.props.layer = "0", e.props.color = color;
  e.v = {{{x0, y0}}, {{x1, y1}}};
  return e;
}
}  // namespace

TEST_CASE("print: a plot style table says how each colour prints") {
  const std::string text =
      "description=\"test\ncustom_lineweight_table{\n 0=0.05\n 1=0.09\n 2=0.13\n 3=0.18\n}\n"
      "plot_style{\n 0{\n  name=\"Color_1\n  color=-1006632961\n  color_policy=2\n  screen=50\n  lineweight=3\n }\n"
      " 1{\n  name=\"Color_2\n  color=-1\n  color_policy=1\n  screen=100\n  lineweight=0\n }\n}\n";
  const auto t = plotstyles::parse(ctb(text), "test.ctb");
  CHECK(t.at(1).width == doctest::Approx(0.13));   // the third width of the table
  CHECK(t.at(1).screen == 50);
  CHECK(t.at(1).grayscale);
  CHECK(t.at(2).width < 0);                        // the object's own
  CHECK_THROWS(plotstyles::parse("not a table", "x"));
  CHECK(plotstyles::find("") == nullptr);
  const auto mono = plotstyles::find("monochrome");
  REQUIRE(mono);
  CHECK(plotstyles::printed(mono->at(1), 0xFF0000) == 0);
}

TEST_CASE("print: the 2D drawing plots at true size, with plot styles and cut marks") {
  draft::MemDb db;
  db.begin("draw");
  db.add(lineOf(0, 0, 100, 0, 1));
  draft::PlotJob j;
  j.width = 420, j.height = 297, j.scale = 1;
  const auto page = draft::plotPage(db, j);
  CHECK(page.width == doctest::Approx(420));
  CHECK(page.height == doctest::Approx(297));
  const auto* red = strokeOfLength(page, 100);
  REQUIRE(red);
  CHECK(red->pen.color.r == 255);
  j.plotStyles = "monochrome";
  const auto black = draft::plotPage(db, j);
  const auto* line = strokeOfLength(black, 100);
  REQUIRE(line);
  CHECK(line->pen.color.r == 0);
  j.cutMarks = true, j.bleed = 3;
  const auto marked = draft::plotPage(db, j);
  REQUIRE(marked.trim);
  CHECK(marked.trim->width() == doctest::Approx(420));
  CHECK(marked.width > 430);
  CHECK(strokeOfLength(marked, 100));              // the drawing itself keeps its size
  const std::string pdf = draft::plotPdf(db, j);
  CHECK(pdf.find("/TrimBox") != std::string::npos);
  CHECK(pdf.find("/PickTrayByPDFSize true") != std::string::npos);
}

TEST_CASE("print: sheet templates make true-size sheets in 2D and 3D, in every size") {
  const double sizes[][2] = {{297, 210}, {210, 297}, {420, 297}, {841, 594}, {1189, 841}};
  for (const char* name : {"Engineering", "Engineering strip", "Plain border"}) {
    const auto t = sheets::templates::find(name);
    for (auto& s : sizes) {
      const auto p = sheets::templates::place(t, s[0], s[1]);
      CHECK(p.left >= 0);
      CHECK(p.right <= s[0]);
      CHECK(p.top <= s[1]);
      CHECK(p.right > p.left);
      CHECK(p.top > p.bottom);
      for (auto& e : p.elements) {
        CHECK(e.x0 >= -0.01);
        CHECK(e.x0 <= s[0] + 0.01);
        CHECK(e.y0 >= -0.01);
        CHECK(e.y0 <= s[1] + 0.01);
      }
    }
    Document doc;
    const LayoutId id = sheets::templates::newPage(doc, t, 841, 594, "");
    const auto page = layouts::draw(doc, id);
    CHECK(page.width == doctest::Approx(841));
    CHECK(page.height == doctest::Approx(594));
    CHECK(strokeOfLength(page, 574));              // the top of the border, 10 mm in from each side
    const std::string pdf = layouts::pdf(doc, {page});
    CHECK(pdf.find("/MediaBox [0 0 2383.9370 1683.7795]") != std::string::npos);

    draft::MemDb db;
    const std::string sheet = sheets::templates::newSheet(db, t, 594, 420, "", -1, true, {{"Project", "Hall"}});
    CHECK_FALSE(db.orderOf(sheet).empty());
    draft::PlotJob j;
    j.space = sheet, j.width = 594, j.height = 420, j.margin = 0;
    const auto two = draft::plotPage(db, j);
    CHECK(two.width == doctest::Approx(594));
    CHECK(strokeOfLength(two, 574));
  }
  CHECK_THROWS(sheets::templates::find("no such template"));
  CHECK_THROWS(sheets::templates::parse("{}"));
  CHECK_THROWS(sheets::templates::place(sheets::templates::find("Engineering"), 25, 25));
}

TEST_CASE("print: the printer test sheet has lines of known length") {
  const auto p = layouts::testSheet(297, 420);
  CHECK(p.width == 297);
  CHECK(strokeOfLength(p, 200));
}

TEST_CASE("print: the drawing bleeds past the cut, and a width of 0 in a table stays thin") {
  draft::MemDb db;
  db.begin("draw");
  auto e = lineOf(-50, 100, 500, 100, 7);
  e.space = "Layout1";
  db.add(e);
  draft::PlotJob j;
  j.space = "Layout1", j.width = 420, j.height = 297, j.cutMarks = true, j.bleed = 3;
  const auto p = draft::plotPage(db, j);
  REQUIRE(p.trim);
  double least = 1e9, most = -1e9;
  for (auto& g : p.groups) {
    if (!g.clip) continue;
    least = std::min(least, g.clip->x0), most = std::max(most, g.clip->x1);
  }
  CHECK(least == doctest::Approx(p.trim->x0 - 3));
  CHECK(most == doctest::Approx(p.trim->x1 + 3));

  const std::string text = "custom_lineweight_table{\n 0=0\n}\nplot_style{\n 0{\n  color=-1\n  lineweight=1\n }\n}\n";
  CHECK(plotstyles::parse(ctb(text), "thin.ctb").at(1).width == doctest::Approx(0.001));
}
