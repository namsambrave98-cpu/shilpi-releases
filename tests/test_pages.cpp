// Title blocks, page text, projected details, imports and the files pages are printed to.
#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/sheets.hpp>
#include <akriti/units.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::string slurp(const std::string& path) {
  std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
std::string tmp(const std::string& name) { return std::string(AKRITI_TEST_TMP) + "/" + name; }

std::vector<layouts::Item> itemsOn(const layouts::Page& p, LayerId layer, layouts::Item::Kind k) {
  std::vector<layouts::Item> out;
  for (auto& g : p.groups)
    for (auto& i : g.items)
      if (i.kind == k && (layer == kNoLayer || i.layer == layer)) out.push_back(i);
  return out;
}
layouts::Rect box(const std::vector<layouts::Item>& items) {
  layouts::Rect r{1e300, 1e300, -1e300, -1e300};
  for (auto& i : items)
    for (auto& l : i.paths)
      for (auto& q : l) r = {std::min(r.x0, q[0]), std::min(r.y0, q[1]), std::max(r.x1, q[0]), std::max(r.y1, q[1])};
  return r;
}
bool says(const layouts::Page& p, const std::string& t) {
  for (auto& i : itemsOn(p, kNoLayer, layouts::Item::Text))
    if (i.text.find(t) != std::string::npos) return true;
  return false;
}
bool shows(const Document& d, LayoutId page, const std::string& t) {
  for (auto& o : layouts::objectsOn(d, page))
    if (o->annotation && o->annotation->display.find(t) != std::string::npos) return true;
  return false;
}
// A 1000 x 600 x 200 box on "Part" and a page "Plan" without details, which is open.
struct Model {
  Document d;
  LayerId part;
  ObjectId solid;
  LayoutId page;
  Model() {
    part = layers::create(d, kNoLayer, "Part");
    d.setCurrentLayer(part);
    solid = run(d, "Box 0,0,0 1000,600 200")[0];
    d.setCurrentLayer(d.state().layers[0].id);
    run(d, "-Layout Plan A3 Landscape 0 FirstAngle");
    page = d.view().layout;
  }
  const DetailView& view(ObjectId id) { return *d.get(id)->detail; }
};
}  // namespace

TEST_CASE("A title block that is a block prints its texts and its members' own layers") {
  Model m;
  auto thin = layers::create(m.d, kNoLayer, "Thin");
  layers::edit(m.d, "x", {thin}, [](Layer& l) { l.printWidth = 0.13; });
  m.d.setCurrentLayer(thin);
  auto line = run(m.d, "Line 10,10 200,10");
  m.d.setCurrentLayer(m.d.state().layers[0].id);
  auto words = run(m.d, "Text 100,20 \"DRAWING OFFICE\"");
  run(m.d, "Block " + ref(line[0]) + " " + ref(words[0]) + " enter 0,0,0 Title");
  auto p = layouts::draw(m.d, m.page);
  CHECK(says(p, "DRAWING OFFICE"));
  auto lines = itemsOn(p, thin, layouts::Item::Stroke);
  REQUIRE(lines.size() == 1);
  CHECK(lines[0].pen.width == doctest::Approx(0.13));
}

TEST_CASE("Pages come from another file with their blocks, looks and scale") {
  Model m;
  m.d.setView({m.page, 0});
  auto words = run(m.d, "Text 100,20 \"OFFICE A\"");
  run(m.d, "Block " + ref(words[0]) + " enter 0,0,0 Title");
  auto det = layouts::addDetail(m.d, m.page, {20, 40, 220, 200}, "Top", 10);
  m.d.editState("x", [](Document::State& s) { s.linetypes.push_back({"Own dash", {3, 1, 1, 1}}); });
  layers::edit(m.d, "x", {m.part}, [](Layer& l) { l.linetype = "Own dash"; });
  layers::editOverride(m.d, {m.page, det}, {m.part}, [](LayerOverride& o) { o.printWidth = 0.5; });

  Document e;                                  // in metres, with another block of the same number
  run(e, "Units m No");
  auto other = run(e, "Text 5000,0,0 \"OFFICE B\"");
  run(e, "Block " + ref(other[0]) + " enter 5000,0,0 Mine");
  REQUIRE(e.state().blocks[0]->id == m.d.state().blocks[0]->id);
  REQUIRE(layouts::importFrom(e, m.d, {m.page}) == 1);
  const LayoutId id = e.state().layouts[0].id;
  auto p = layouts::draw(e, id);
  CHECK(says(p, "OFFICE A"));
  std::erase_if(p.groups, [](const layouts::Group& g) { return g.clip.has_value(); });   // what is on the page itself
  CHECK_FALSE(says(p, "OFFICE B"));
  CHECK(e.linetype("Own dash"));
  auto d = layouts::detailsOn(e, id)[0];
  CHECK(d->detail->scale == doctest::Approx(0.01));     // still 1:10
  CHECK(layouts::scaleText(*d->detail, 1000) == "1:10");
  CHECK(d->detail->target.x == doctest::Approx(0.5));
}

TEST_CASE("Texts on every page say that page's name, number and words") {
  Model m;
  run(m.d, "Text 20,20 \"%<PageName()>% %<PageNumber()>%/%<NumPages()>% %<LayoutUserText(Rev)>%\"");
  run(m.d, "CopyLayout Plan Second");
  const LayoutId second = m.d.state().layouts[1].id;
  CHECK(shows(m.d, m.page, "Plan 1/2"));
  CHECK(shows(m.d, second, "Second 2/2"));
  run(m.d, "LayoutUserText Second Rev B");
  CHECK(shows(m.d, second, "2/2 B"));
  CHECK(shows(m.d, m.page, "1/2 -"));
  layouts::move(m.d, second, -1);
  CHECK(shows(m.d, second, "Second 1/2"));
  CHECK(shows(m.d, m.page, "Plan 2/2"));
  run(m.d, "RenameLayout Second Roof");
  CHECK(shows(m.d, second, "Roof 1/2"));
  m.d.undo();
  CHECK(shows(m.d, second, "Second 1/2"));

  CHECK(layouts::userTextCsv(m.d) == "Layout,Key,Value\r\nSecond,Rev,B\r\n");
  CHECK(layouts::readUserTextCsv(m.d, "\xEF\xBB\xBFLayout,Key,Value\r\nPlan,Rev,\"C, \"\"late\"\"\"\r\n") == 1);
  CHECK(shows(m.d, m.page, "C, \"late\""));
  CHECK_THROWS(layouts::readUserTextCsv(m.d, "Layout,Key,Value\nNobody,Rev,1\n"));

  const std::string file = tmp("page_words.akr");
  io::exportFile(m.d, file);
  Document back;
  io::importFile(back, file);
  REQUIRE(back.state().layouts.size() == 2);
  CHECK(back.state().layouts[0].userText.at("Rev") == "B");
  CHECK(shows(back, back.state().layouts[0].id, "Second 1/2 B"));
  const std::string rhino = tmp("page_words.3dm");
  io::exportFile(m.d, rhino);
  Document r;
  io::importFile(r, rhino);
  REQUIRE(r.state().layouts.size() == 2);
  CHECK(r.state().layouts[0].userText.at("Rev") == "B");
}

TEST_CASE("The ready title block fills itself in") {
  Model m;
  layouts::addDetail(m.d, m.page, {20, 80, 220, 280}, "Top", 10);
  run(m.d, "TitleBlock Project \"Hall\"");
  auto made = run(m.d, "AddTitleBlock -");
  CHECK(made.size() > 10);
  auto p = layouts::draw(m.d, m.page);
  CHECK(says(p, "Hall"));
  CHECK(says(p, "Plan"));
  CHECK(says(p, "1:10"));
  CHECK(says(p, "1 OF 1"));
  run(m.d, "TitleBlock Project \"Bridge\"");
  CHECK(shows(m.d, m.page, "Bridge"));
  run(m.d, "LayoutUserText - Title \"Ground floor\"");
  CHECK(says(layouts::draw(m.d, m.page), "Ground floor"));
  for (auto id : made) {
    auto b = geom::boundingBox(m.d.get(id)->shape);
    if (b.valid()) CHECK(b.max.x <= 410.01);
  }
  run(m.d, "-Layout Tiny 40x40 Landscape 0 FirstAngle");
  CHECK_THROWS(run(m.d, "AddTitleBlock -"));
}

TEST_CASE("Several pages move together") {
  Document d;
  for (const char* n : {"A", "B", "C", "D"}) run(d, std::string("-Layout ") + n + " A4 Landscape 0 FirstAngle");
  auto order = [&] {
    std::string s;
    for (auto& l : d.state().layouts) s += l.name;
    return s;
  };
  auto id = [&](const char* n) { return layouts::byName(d, n)->id; };
  layouts::move(d, {id("A"), id("B")}, 1);
  CHECK(order() == "CABD");
  layouts::move(d, {id("A"), id("B")}, 5);
  CHECK(order() == "CDAB");
  layouts::move(d, {id("C"), id("D")}, -1);
  CHECK(order() == "CDAB");
  layouts::move(d, {id("D"), id("B")}, -1);
  CHECK(order() == "DCBA");
}

TEST_CASE("A projected detail stands beside the first, in line and at its scale") {
  Model m;
  auto top = layouts::addDetail(m.d, m.page, {100, 120, 220, 200}, "Front", 10);
  // First angle: the view from the left stands on the right, the one from above stands below.
  auto right = run(m.d, "FromDetail " + ref(top) + " 300,160 FirstAngle");
  REQUIRE(right.size() == 1);
  CHECK(m.view(right[0]).kind == "Left");
  auto below = run(m.d, "FromDetail " + ref(top) + " 160,60 FirstAngle");
  CHECK(m.view(below[0]).kind == "Top");
  auto third = run(m.d, "FromDetail " + ref(top) + " 300,160 ThirdAngle");
  CHECK(m.view(third[0]).kind == "Right");
  for (auto id : {right[0], below[0], third[0]}) {
    CHECK(m.view(id).scale == 10);
    CHECK_FALSE(m.view(id).locked);
  }
  // In line: a corner of the box is as high on the page in both.
  double x0, y0, x1, y1;
  REQUIRE(layouts::toPage(*m.d.get(top), {0, 0, 200}, x0, y0));
  REQUIRE(layouts::toPage(*m.d.get(right[0]), {0, 0, 200}, x1, y1));
  CHECK(y0 == doctest::Approx(y1));
  REQUIRE(layouts::toPage(*m.d.get(below[0]), {0, 0, 200}, x1, y1));
  CHECK(x0 == doctest::Approx(x1));
  auto f = layouts::frameOf(*m.d.get(right[0]));
  CHECK(f.x0 > 220);
  CHECK(f.width() > 60);                       // the box is 600 deep
  CHECK_THROWS(run(m.d, "FromDetail " + ref(top) + " 160,160 FirstAngle"));
}

TEST_CASE("A view goes into a detail at a usual scale") {
  Model m;
  DetailView v;
  layouts::setView(v, "Top");
  v.target = {500, 300, 0};
  auto d = layouts::addViewDetail(m.d, m.page, v, 3000, 2000);
  CHECK(m.view(d).scale == layouts::niceScale(m.view(d).scale));
  auto f = layouts::frameOf(*m.d.get(d));
  CHECK(f.width() * m.view(d).scale >= 3000 - 1e-6);
  CHECK(f.width() * m.view(d).scale < 3000 * 2.01);
  auto other = layouts::addDetail(m.d, m.page, {10, 10, 210, 210}, "Front");
  layouts::setDetailView(m.d, other, v, 2000, 2000);      // 2000 mm into 200
  CHECK(m.view(other).scale == 10);
  CHECK(m.view(other).kind == "Top");
  run(m.d, "DetailLock " + ref(other) + " enter");
  CHECK_THROWS(layouts::setDetailView(m.d, other, v, 100, 100));
  CHECK_THROWS(run(m.d, "DetailScale " + ref(other) + " enter 1 20"));
  CHECK(m.view(other).scale == 10);
  CHECK_THROWS(run(m.d, "Rotate " + ref(other) + " enter 100,100 30"));   // frames stay upright
}

TEST_CASE("Dimensions through a detail follow its scale") {
  Model m;
  auto det = layouts::addDetail(m.d, m.page, {100, 100, 300, 250}, "Top", 10);
  double x0, y0, x1, y1;
  layouts::toPage(*m.d.get(det), {0, 0, 0}, x0, y0), layouts::toPage(*m.d.get(det), {1000, 0, 0}, x1, y1);
  auto at = [](double x, double y) { return std::to_string(x) + "," + std::to_string(y); };
  auto dim = run(m.d, "Dim " + at(x0, y0) + " " + at(x1, y1) + " " + at(200, y0 - 10));
  REQUIRE(m.d.get(dim[0])->annotation->display.find("1000") != std::string::npos);
  run(m.d, "DetailScale " + ref(det) + " enter 1 20");
  auto a = *m.d.get(dim[0])->annotation;
  CHECK(a.display.find("1000") != std::string::npos);
  layouts::toPage(*m.d.get(det), {1000, 0, 0}, x1, y1);
  CHECK(a.points[1].x == doctest::Approx(x1));
  CHECK(a.points[1].y == doctest::Approx(y1));
  m.d.undo();
  CHECK(m.d.get(dim[0])->annotation->points[1].x == doctest::Approx(250));
}

TEST_CASE("Scales are read as people write them") {
  CHECK(layouts::readScale("1:50") == 50);
  CHECK(layouts::readScale("2:1") == 0.5);
  CHECK(layouts::readScale("20") == 20);
  CHECK(layouts::readScale("1/4\"=1'-0\"") == doctest::Approx(48));
  CHECK(layouts::readScale("1/4=1'") == doctest::Approx(48));
  CHECK(layouts::readScale("1 1/2\" = 1'-0\"") == doctest::Approx(8));
  CHECK(layouts::readScale("1\"=20'") == doctest::Approx(240));
  for (auto& s : layouts::imperialScales()) CHECK(layouts::readScale(s.name) == doctest::Approx(s.ratio));
  for (auto& s : layouts::metricScales()) CHECK(layouts::readScale(s.name) == doctest::Approx(s.ratio));
  for (const char* bad : {"", "big", "0:5", "1:0", "1/0\"=1'", "-3"}) CHECK(layouts::readScale(bad) == 0);
  Model m;
  auto d = run(m.d, "Detail Scale=1:25 20,20 220,220 Top");
  REQUIRE(d.size() == 1);
  CHECK(m.view(d[0]).scale == 25);
  auto c = run(m.d, "Detail Center=Yes 200,150 250,180 Front");
  auto f = layouts::frameOf(*m.d.get(c[0]));
  CHECK(f.x0 == doctest::Approx(150));
  CHECK(f.y1 == doctest::Approx(180));
  run(m.d, "DetailDrawingScale " + ref(c[0]) + " enter 1:40");
  CHECK(m.view(c[0]).scale == 40);
}

TEST_CASE("Only what is selected prints, also inside a detail") {
  Model m;
  m.d.setView({});
  auto b = run(m.d, "Box 2000,0,0 2500,500 100")[0];
  layers::edit(m.d, "x", {m.part}, [](Layer& l) { l.printColor = Color{1, 2, 3}; });
  auto det = layouts::addDetail(m.d, m.page, {20, 20, 400, 200}, "Top", 10);
  layouts::PrintOptions o;
  o.onlySelected = true;
  m.d.selectOnly({m.solid});
  CHECK(box(itemsOn(layouts::draw(m.d, m.page, o), m.part, layouts::Item::Stroke)).width() == doctest::Approx(100));
  CHECK(itemsOn(layouts::draw(m.d, m.page, o), m.d.get(b)->layer, layouts::Item::Stroke).empty());
  m.d.setView({m.page, 0});
  m.d.selectOnly({det});
  auto p = layouts::draw(m.d, m.page, o);
  CHECK(!itemsOn(p, m.part, layouts::Item::Stroke).empty());
  CHECK(!itemsOn(p, m.d.get(b)->layer, layouts::Item::Stroke).empty());
}

TEST_CASE("Drawing sheets of files in inches come out true, and print beside layouts") {
  Document d;
  run(d, "Units in No");
  run(d, "Box 0,0,0 40,20 10");                // about a metre long
  run(d, "Sheet A3 Top");
  auto s = sheets::load(d);
  REQUIRE(s.size() == 1);
  auto pages = sheets::pages(d, s);
  const double real = s[0].views[0].scale * 25.4;          // mm of model for one of paper
  CHECK(real == doctest::Approx(std::round(real * 100) / 100));
  CHECK(real >= 1);
  auto dr = sheets::draw(d, s[0]);
  bool inches = false;
  for (auto& t : dr.texts) inches |= t.text.find("DIMENSIONS IN INCHES") != std::string::npos;
  CHECK(inches);
  double longest = 0;
  for (auto& l : dr.lines)
    if (std::abs(std::hypot(l.x1 - l.x0, l.y1 - l.y0) - 1016 / real) < 1e-6) longest = 1016 / real;
  CHECK(longest > 0);
  // The same model in mm keeps the drawing as it is.
  Document mm;
  units::copyInMm(d, mm);
  CHECK(sheets::load(mm)[0].views[0].scale == doctest::Approx(real));

  run(d, "-Layout Page A4 Landscape 0 FirstAngle");
  const std::string both = tmp("both.pdf"), only = tmp("only_sheets.pdf");
  io::exportFile(d, both);
  CHECK(slurp(both).find("/Count 2") != std::string::npos);
  run(d, "ExportPDF " + only);
  CHECK(slurp(only).find("/Count 1") != std::string::npos);
}

TEST_CASE("Long names on a sheet stay inside their cell; other scripts are drawn") {
  Document d;
  run(d, "Box 0,0,0 40,20 10");
  run(d, "Sheet A4 Top");
  run(d, "TitleBlock Company \"\xE0\xA4\xB9\xE0\xA4\xBE\xE0\xA4\xB2 a very long name of an office that would run far out of the title block on both sides, and then a good deal further than that\"");
  auto dr = sheets::draw(d, sheets::load(d)[0]);
  double h = 0;
  for (auto& t : dr.texts)
    if (t.text.find("very long") != std::string::npos) h = t.height;
  CHECK(h > 0);
  CHECK(h < 3.5);
  CHECK(!sheets::titleValue(d, "Date").empty());        // the day it was made, kept
  const std::string path = tmp("\xE0\xA4\xB9 sheet.pdf");
  sheets::exportPdf(d, sheets::load(d), path);
  CHECK(slurp(path).find("(? ") == std::string::npos);
  CHECK(slurp(path).rfind("%PDF-", 0) == 0);
}

TEST_CASE("A perspective inside a room leaves out what is behind the eye") {
  Document d;
  auto back = layers::create(d, kNoLayer, "Back"), front = layers::create(d, kNoLayer, "Front");
  d.setCurrentLayer(front);
  run(d, "Box -100,900,-100 100,1100 200");
  d.setCurrentLayer(back);
  run(d, "Box -100,-3000,-100 100,-2500 200");          // behind the eye
  run(d, "Box -400,-2000,-300 400,3000 10");            // a floor that runs past it
  d.setCurrentLayer(d.state().layers[0].id);
  run(d, "-Layout P A4 Landscape 0 FirstAngle");
  const LayoutId page = d.view().layout;
  auto det = layouts::addDetail(d, page, {20, 20, 270, 190}, "Perspective");
  layouts::editDetail(d, det, "x", [](DetailView& v) {
    layouts::setDirection(v, {0, 1, 0}, {0, 0, 1}, false);
    v.target = {0, 1000, 0}, v.distance = 1000, v.fov = 50, v.display = "Hidden";
  });
  auto p = layouts::draw(d, page);
  CHECK(!itemsOn(p, front, layouts::Item::Stroke).empty());
  // The floor lies below the eye, so nothing of that layer is drawn above the middle of the frame.
  auto b = box(itemsOn(p, back, layouts::Item::Stroke));
  CHECK(b.y1 < 105.001);
  CHECK(layouts::notes({p}) == "");
}

TEST_CASE("What a plane leaves whole covers the cut behind it") {
  Model m;
  m.d.setView({});
  layers::edit(m.d, "x", {m.part}, [](Layer& l) {
    SectionStyle st;
    st.hatch = "Solid";
    l.section = st;
  });
  auto bolt = run(m.d, "Box 400,200,0 600,400 300")[0];
  auto plane = run(m.d, "ClippingPlane -100,-100,100 1200,800,100");
  REQUIRE(plane.size() == 1);
  auto det = layouts::addDetail(m.d, m.page, {20, 20, 220, 200}, "Top", 10);
  layouts::editDetail(m.d, det, "x", [](DetailView& v) { v.display = "Hidden"; });
  auto covers = [&] {
    bool found = false;
    for (auto& i : itemsOn(layouts::draw(m.d, m.page), kNoLayer, layouts::Item::Fill)) found |= i.nonzero && std::abs(box({i}).width() - 20) < 0.01;
    return found;
  };
  CHECK_FALSE(covers());
  Object c = *m.d.get(plane[0]);
  c.clip = ClipOptions{};
  c.clip->cuts = ClipOptions::Cuts::Exclude, c.clip->objects = {bolt};
  m.d.replace(plane[0], c);
  CHECK(covers());
}

TEST_CASE("Pages are written as SVG and as pictures, one file for each") {
  Model m;
  layers::edit(m.d, "x", {m.part}, [](Layer& l) { l.printWidth = 2, l.printColor = Color{200, 0, 0}; });
  auto det = layouts::addDetail(m.d, m.page, {100, 100, 300, 250}, "Top", 10);
  layouts::editDetail(m.d, det, "x", [](DetailView& v) { v.display = "Wireframe"; });
  run(m.d, "Text 200,50 \"A & B\"");
  const layouts::Page p = layouts::draw(m.d, m.page);
  const std::string svg = layouts::svg(m.d, p);
  CHECK(svg.find("width=\"420mm\" height=\"297mm\"") != std::string::npos);
  CHECK(svg.find("data-layer=\"Part\"") != std::string::npos);
  CHECK(svg.find("stroke-width=\"2\"") != std::string::npos);
  CHECK(svg.find("A &amp; B") != std::string::npos);

  const layouts::Picture pic = layouts::picture(p, 25.4);           // a pixel for every mm
  REQUIRE(pic.width == 420);
  REQUIRE(pic.height == 297);
  auto px = [&](int x, int y) { return &pic.rgb[(std::size_t(y) * 420 + std::size_t(x)) * 3]; };
  auto b = box(itemsOn(p, m.part, layouts::Item::Stroke));
  const std::uint8_t* on = px(int(b.x0), 297 - int(b.cy()));
  CHECK(on[0] > 180);
  CHECK(on[1] < 60);
  CHECK(px(int(b.cx()) + 7, 297 - int(b.cy()) - 7)[1] == 255);      // inside the box, away from its lines
  CHECK_THROWS(layouts::picture(p, 1e6));

  run(m.d, "-Layout \"Sect: A\" A4 Portrait 0 FirstAngle");
  const auto files = layouts::exportPages(m.d, {p, layouts::draw(m.d, m.d.view().layout)}, tmp("Set.png"), [] { layouts::PrintOptions o; o.dpi = 72; return o; }());
  REQUIRE(files.size() == 2);
  CHECK(files[0] == tmp("Set 1 Plan.png"));
  CHECK(files[1] == tmp("Set 2 Sect- A.png"));
  const std::string png = slurp(files[1]);
  REQUIRE(png.size() > 40);
  CHECK(png.substr(1, 3) == "PNG");
  CHECK(png.find("pHYs") != std::string::npos);
  CHECK(int((unsigned char)png[18]) * 256 + int((unsigned char)png[19]) == 595);
  CHECK_THROWS(layouts::exportPages(m.d, {p}, tmp("Set.doc")));

  run(m.d, "-Print " + tmp("One.pdf") + " 1-2 PrintColor OnePerLayout");
  CHECK(std::filesystem::exists(tmp("One 1 Plan.pdf")));
  run(m.d, "-Print " + tmp("Two.svg") + " Plan BlackOnly");
  CHECK(slurp(tmp("Two.svg")).find("#c80000") == std::string::npos);
  CHECK_THROWS(run(m.d, "-Print " + tmp("Three.pdf") + " 1-9"));
}

TEST_CASE("Print settings are kept by name, and a page can go on smaller paper") {
  Model m;
  layouts::PrintOptions o;
  o.color = layouts::ColorMode::Black, o.dpi = 600, o.defaultWidth = 0.35, o.linetypes = false, o.bottom = "%<PageName()>% checked";
  layouts::saveSetup(m.d, "Check print", &o);
  CHECK(layouts::setups(m.d) == std::vector<std::string>{"Check print"});
  auto r = layouts::setup(m.d, "Check print");
  CHECK(r.color == layouts::ColorMode::Black);
  CHECK(r.dpi == 600);
  CHECK(r.defaultWidth == 0.35);
  CHECK_FALSE(r.linetypes);
  auto p = layouts::draw(m.d, m.page, r);
  CHECK(says(p, "Plan checked"));
  auto s = layouts::onPaper(p, 297, 210, 5);
  CHECK(s.width == 297);
  auto was = itemsOn(p, kNoLayer, layouts::Item::Text)[0], now = itemsOn(s, kNoLayer, layouts::Item::Text)[0];
  CHECK(now.height / was.height == doctest::Approx(200.0 / 297).epsilon(0.02));
  layouts::saveSetup(m.d, "Check print", nullptr);
  CHECK(layouts::setups(m.d).empty());
  CHECK_THROWS(layouts::setup(m.d, "Check print"));
}

TEST_CASE("Very large pages say so in the PDF; larger ones are refused") {
  Document d;
  run(d, "-Layout Long 12000x500 Landscape 0 FirstAngle");
  auto pdf = layouts::pdf(d, {layouts::draw(d, d.view().layout)});
  CHECK(pdf.find("/UserUnit 3") != std::string::npos);
  CHECK_THROWS(run(d, "-LayoutProperties - 30000x500"));
  run(d, "-LayoutProperties - 17x11in");
  CHECK(d.state().layouts[0].width == doctest::Approx(431.8));
}

TEST_CASE("Hiding in the other details, and copies through a detail") {
  Model m;
  auto a = layouts::addDetail(m.d, m.page, {20, 20, 200, 200}, "Top", 10), b = layouts::addDetail(m.d, m.page, {210, 20, 400, 200}, "Front", 10);
  m.d.setView({m.page, a});
  run(m.d, "HideInOtherDetails " + ref(m.solid) + " enter");
  CHECK(m.view(a).hidden.empty());
  CHECK(m.view(b).hidden.count(m.solid) == 1);
  m.d.setView({m.page, a});
  const auto n = m.d.objectCount();
  run(m.d, "ChangeSpace " + ref(m.solid) + " enter enter Yes");
  CHECK(m.d.objectCount() == n + 1);
  CHECK(m.d.get(m.solid)->space == 0);
}
