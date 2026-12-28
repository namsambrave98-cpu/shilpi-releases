#include <doctest.h>

#include <akriti/draft/file.hpp>
#include <akriti/draft/shx.hpp>
#include <akriti/draft/text.hpp>

#include <cmath>

using namespace ak::draft;

namespace {
void u16(std::string& s, unsigned v) { s += char(v & 255), s += char(v >> 8 & 255); }
// A font file of our own making: shapes with a name and a pen program each.
std::string shapes(std::vector<std::pair<unsigned, std::vector<unsigned>>> all, unsigned above = 6) {
  all.insert(all.begin(), {0, {above, 2, 0, 0}});
  std::string s = "AutoCAD-86 shapes 1.0\r\n\x1a", body;
  u16(s, 0), u16(s, all.back().first), u16(s, unsigned(all.size()));
  for (auto& [n, p] : all) {
    std::string r = n ? "S" : "TEST";
    r += '\0';
    for (unsigned b : p) r += char(b);
    u16(s, n), u16(s, unsigned(r.size()));
    body += r;
  }
  return s + body + "EOF";
}
Entity mtext(const std::string& raw, double h = 10) {
  Entity e;
  e.type = EType::MText;
  e.v = {{P2{0, 0}}};
  e.height = h;
  e.raw = raw;
  e.text = plainText(raw, true);
  return e;
}
std::vector<TextLayout::Run> runs(const TextLayout& l) { std::vector<TextLayout::Run> o; for (auto& q : l.lines) for (auto& r : q.runs) o.push_back(r); return o; }
}  // namespace

TEST_CASE("shape fonts: letters, arcs and the way to the next letter come from the file") {
  // A: pen down, 6 up, 4 right; pen up, 2 right. O: a full circle of radius 3. D: a half circle by its bulge.
  auto f = ShxFile::parse(shapes({{'A', {1, 0x64, 0x40, 2, 0x20, 0}}, {'D', {12, 0, 6, 127, 0}}, {'O', {10, 3, 0x00, 0}}, {258, {0x10, 0}}}));
  REQUIRE(f);
  CHECK(f->above() == 6);
  ShxFile::Glyph g;
  REQUIRE(f->draw('A', 16, g));
  REQUIRE(g.strokes.size() == 1);
  CHECK(g.strokes[0].size() == 3);
  CHECK(dist(g.strokes[0].back(), {4, 6}) < 1e-9);
  CHECK(dist(g.advance, {6, 6}) < 1e-9);
  REQUIRE(f->draw('O', 32, g));
  double lo = 0, hi = 0;
  for (P2 p : g.strokes[0]) lo = std::min(lo, p.x), hi = std::max(hi, p.x);
  CHECK(lo == doctest::Approx(-6));
  CHECK(hi == doctest::Approx(0));
  CHECK(dist(g.advance, {0, 0}) < 1e-9);
  REQUIRE(f->draw('D', 32, g));
  CHECK(dist(g.advance, {0, 6}) < 1e-9);
  double far = 0;
  for (P2 p : g.strokes[0]) far = std::max(far, p.x);
  CHECK(far == doctest::Approx(3));                        // anticlockwise from bottom to top bows to the right
  CHECK(f->shapeOf(0xD8) == 258);                          // %%c
  CHECK(f->shapeOf('z') == 0);
}

TEST_CASE("shape fonts: broken files and shapes do no harm") {
  const std::string good = shapes({{'A', {1, 0x64, 0}}});
  for (std::size_t n = 0; n < good.size(); ++n) (void)ShxFile::parse(good.substr(0, n));
  for (std::size_t i = 24; i < good.size(); ++i) {
    std::string bad = good;
    bad[i] = char(0xFF);
    if (auto f = ShxFile::parse(bad)) { ShxFile::Glyph g; f->draw('A', 16, g); }
  }
  auto loop = ShxFile::parse(shapes({{'A', {7, 'A', 0}}}));  // draws itself for ever
  REQUIRE(loop);
  ShxFile::Glyph g;
  CHECK_FALSE(loop->draw('A', 16, g));
  auto font = shxFont(shapes({{'A', {0x60, 0}}, {'b', {7, 'b'}}}));
  REQUIRE(font);
  CHECK(font->advance('A') == doctest::Approx(1));
  CHECK(font->advance('b') == doctest::Approx(strokeFont().advance('b')));   // broken: drawn with Design Studio's own
  CHECK(font->advance('Q') == doctest::Approx(strokeFont().advance('Q')));   // not in it
}

TEST_CASE("formatted text: fonts, heights, colours and lines under words") {
  Tables t;
  auto L = layoutText(mtext("Big {\\H2x;\\C1;red} \\Lunder\\l end"), t);
  REQUIRE(L.lines.size() == 1);
  CHECK(encode(L.lines[0].s[0]) == "B");
  auto r = runs(L);
  REQUIRE(r.size() == 4);
  CHECK(r[0].height == 10);
  CHECK(r[0].color == -1);
  CHECK(r[1].height == 20);
  CHECK(r[1].color == 1);
  CHECK(r[2].color == -1);
  CHECK(r[1].x > r[0].x + r[0].w);
  REQUIRE(L.rules.size() == 1);
  CHECK(L.rules[0].a.x == doctest::Approx(r[2].x));
  CHECK(L.lines[0].y == doctest::Approx(-20));             // the tallest letter hangs from the top
  // The same words without codes are laid out as before.
  Entity plain = mtext("one two three");
  plain.boxWidth = 60;
  Entity coded = mtext("{one} two three");
  coded.boxWidth = 60;
  Entity bare = plain;
  bare.raw.clear();
  auto a = layoutText(bare, t), b = layoutText(coded, t);
  REQUIRE(a.lines.size() == b.lines.size());
  for (std::size_t i = 0; i < a.lines.size(); ++i) { CHECK(a.lines[i].s == b.lines[i].s); CHECK(a.lines[i].y == doctest::Approx(b.lines[i].y)); CHECK(a.lines[i].w == doctest::Approx(b.lines[i].w)); }
}

TEST_CASE("formatted text: fractions, tolerances and paragraphs") {
  Tables t;
  auto L = layoutText(mtext("4{\\S1/2;} mm"), t);
  auto r = runs(L);
  REQUIRE(r.size() == 4);
  CHECK(r[1].height == doctest::Approx(7));
  CHECK(r[1].y > r[2].y);                                  // 1 over 2
  CHECK(L.rules.size() == 1);
  CHECK(mtext("4{\\S1/2;} mm").text == "4 1/2 mm");
  auto tol = runs(layoutText(mtext("10\\S+0.1^ -0.2;"), t));
  REQUIRE(tol.size() == 3);
  CHECK(encode(tol[2].s[0]) == "-");
  // The middle and a tab stop.
  Entity e = mtext("\\pqc;mid\\P\\pql,t50;a\tb");
  e.boxWidth = 200;
  L = layoutText(e, t);
  REQUIRE(L.lines.size() == 2);
  CHECK(L.lines[0].x + L.lines[0].w / 2 == doctest::Approx(100));
  r = runs(L);
  CHECK(r.back().x == doctest::Approx(50));
  CHECK(r.back().y == doctest::Approx(-10 - 10 * 5. / 3));
  // Single lines take the old marks for a line under them.
  Entity s;
  s.type = EType::Text;
  s.v = {{P2{0, 0}}};
  s.attach = 0;
  s.raw = "%%uTITLE%%u x", s.text = plainText(s.raw, false);
  L = layoutText(s, t);
  CHECK(L.rules.size() == 1);
  CHECK(L.lines[0].y == 0);
}

TEST_CASE("formatted text: other words keep the formatting around them") {
  Entity e = mtext("{\\fArial|b1;Shelf 18} mm \\S1/2; thick");
  changeWords(e, "Shelf 25 mm 1/2 thick");
  CHECK(e.raw == "{\\fArial|b1;Shelf 25} mm \\S1/2; thick");
  changeWords(e, "Shelf 25 mm 3/4 thick");                  // the fraction goes, the bold words stay
  CHECK(plainText(e.raw, true) == e.text);
  CHECK(e.raw.find("{\\fArial|b1;Shelf 25}") == 0);
  changeWords(e, "Shelf 25 mm 3/4 thicker");
  CHECK(e.raw.find("{\\fArial|b1;Shelf 25}") == 0);
  changeWords(e, "Door {A}");
  CHECK(e.text == "Door {A}");
  CHECK((e.raw.empty() || plainText(e.raw, true) == e.text));
  typeWords(e, "see \\C1;red; \\S1/2;");
  CHECK(e.text == "see red; 1/2");
  typeWords(e, "C:\\Cabinet\\Shelf");
  CHECK(e.text == "C:\\Cabinet\\Shelf");
}

TEST_CASE("formatted text: any codes at all") {
  Tables t;
  unsigned seed = 7;
  const std::string parts[] = {"\\H", "2x;", "\\S", "/", "^", "#", ";", "{", "}", "a", " ", "\\P", "\\pi-3,l3,t3,c9;", "\t", "\\T2;", "\\W0;", "\\C300;", "\\c-1;", "%%u", "%%", "\\U+00B0", "\\", "\xC3\x98", "\\f|;", "\\fNo such|i1;", "^I", "\\N", "\\pqj;", "wide "};
  for (int i = 0; i < 4000; ++i) {
    std::string s;
    for (int k = 0; k < 12; ++k) { seed = seed * 1103515245 + 12345; s += parts[(seed >> 16) % std::size(parts)]; }
    Entity e = mtext(s);
    e.boxWidth = i % 3 ? 40 : 0;
    e.attach = 1 + i % 9;
    const auto L = layoutText(e, t);
    REQUIRE(!L.lines.empty());
    REQUIRE(std::isfinite(L.box.hi.x + L.box.lo.x + L.box.hi.y + L.box.lo.y));
    Entity k = e;
    changeWords(k, "a" + e.text);
    REQUIRE((k.raw.empty() || plainText(k.raw, true) == k.text));
  }
}

TEST_CASE("formatted text: signs and lines typed with %% in a single line text") {
  Entity e;
  e.type = EType::Text;
  typeWords(e, "\xC3\x98" "12 at 45%%d");
  CHECK(e.text == "\xC3\x98" "12 at 45\xC2\xB0");
  CHECK(e.raw.empty());
  Entity u;
  u.type = EType::Text;
  typeWords(u, "%%uPlan%%u view");
  CHECK(u.text == "Plan view");
  CHECK(u.raw == "%%uPlan%%u view");
}

TEST_CASE("draft PURGE keeps what only a sheet uses") {
  MemDb db;
  Tables t;
  for (const char* n : {"OnSheet", "Spare"}) { LayerDef l; l.name = n; t.layers.push_back(l); }
  LayoutDef sheet;
  sheet.name = "A3";
  t.layouts.push_back(sheet);
  db.setTables(t);
  Entity e = makeLine({0, 0}, {1, 0});
  e.props.layer = "OnSheet";
  db.space = "A3";
  db.add(e);
  db.space = "";
  Tables k = db.tables();
  const auto gone = dropUnused(k, db, "layer");
  REQUIRE(gone.size() == 1);
  CHECK(gone[0].second == "Spare");
}
