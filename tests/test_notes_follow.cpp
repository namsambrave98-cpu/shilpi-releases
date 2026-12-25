// Dimensions and hatches that follow what they were placed on, fields in text, and annotation faults put right.
#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/history.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>

#include <doctest.h>

#include "temp_file.hpp"

#include <TopExp_Explorer.hxx>

#include <fstream>
#include <sstream>

using namespace ak;

namespace {
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::vector<ObjectId> run(Document& d, const std::string& l) {
  d.clearSelection();
  return CommandSession::runLine(d, l);
}
ObjectId one(Document& d, const std::string& l) {
  auto v = run(d, l);
  REQUIRE(!v.empty());
  return v.back();
}
const Annotation& note(const Document& d, ObjectId id) { return *d.get(id)->annotation; }
std::string says(const Document& d, ObjectId id) { return note(d, id).display; }
const HatchFill& fill(const Document& d, ObjectId id) { return *d.get(id)->drafting->fill; }
double hatched(const Document& d, ObjectId id) { return geom::area(fill(d, id).region); }
struct Recording {
  Recording() { history::setRecording(true), history::setUpdating(true); }
  ~Recording() { history::setRecording(false); }
};
// A 1000 x 600 plate, an A3 page with one top detail at 1:10.
struct Sheet {
  Document d;
  ObjectId plate, detail;
  LayoutId page;
  Sheet() {
    plate = run(d, "Rectangle 0,0 1000,600")[0];
    run(d, "-Layout Plan A3 Landscape 1 FirstAngle");
    page = d.view().layout;
    detail = layouts::detailsOn(d, page)[0]->id;
    scale(10);
  }
  void scale(double k) {
    layouts::editDetail(d, detail, "x", [&](DetailView& v) { v.scale = k, v.display = "Hidden"; });
  }
};
}  // namespace

TEST_CASE("Dimensions follow the objects their points were placed on") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), other = one(d, "Rectangle 300,0 400,60");
  auto a = one(d, "Dim 0,0 100,0 50,-30"), b = one(d, "DimAligned 0,0 100,60 0,60"), across = one(d, "Dim 100,60 300,60 200,90");
  auto loose = one(d, "Dim 500,500 600,500 550,480");
  CHECK(note(d, a).ties.size() == 2);
  CHECK(note(d, loose).ties.empty());
  run(d, "Scale1D " + ref(r) + " enter 0,0 2 10,0");
  CHECK(says(d, a) == "200");
  CHECK(note(d, a).points[1].x == doctest::Approx(200));
  CHECK(says(d, b) == "208.8");
  CHECK(says(d, across) == "100");
  // One undo takes back both.
  run(d, "Undo");
  CHECK(says(d, a) == "100");
  // Moved along whole, a dimension keeps its look; only one side moved, its text stays in the middle.
  run(d, "Move " + ref(r) + " enter 0,0 10,20");
  CHECK(says(d, a) == "100");
  CHECK(note(d, a).points[2].y == doctest::Approx(-10));
  CHECK(says(d, across) == "190");
  // Moved by hand off its object, it stands alone.
  run(d, "Move " + ref(a) + " enter 0,0 5,5");
  CHECK(note(d, a).ties.empty());
  run(d, "Move " + ref(r) + " enter 0,0 50,0");
  CHECK(note(d, a).points[0].x == doctest::Approx(15));
  // Only its line moved up: the points still lie on the corners.
  run(d, "Undo");
  // A deleted object leaves the dimension as it was.
  run(d, "Delete " + ref(other));
  CHECK(says(d, across) == "190");
  CHECK(note(d, across).ties.size() == 1);
}

TEST_CASE("Radius, angle and centre marks follow; copies follow the copied objects") {
  Document d;
  auto c = one(d, "Circle 0,0 25");
  auto r = one(d, "DimRadius " + ref(c) + " 60,40"), m = one(d, "Centermark " + ref(c) + " enter");
  CHECK(says(d, r) == "R25");
  run(d, "Scale " + ref(c) + " enter 0,0 2");
  CHECK(says(d, r) == "R50");
  run(d, "Move " + ref(c) + " enter 0,0 100,0");
  CHECK(note(d, r).points[0].x == doctest::Approx(100));
  CHECK(note(d, m).points[0].x == doctest::Approx(100));
  auto l1 = one(d, "Line 0,0 100,0"), l2 = one(d, "Line 0,0 0,100");
  auto g = one(d, "DimAngle " + ref(l1) + " " + ref(l2) + " 40,40");
  CHECK(says(d, g) == "90\xC2\xB0");
  run(d, "Rotate " + ref(l2) + " enter 0,0 -45");
  CHECK(says(d, g) == "45\xC2\xB0");
  // A copied pair: the copy of the dimension goes with the copy of the circle.
  auto made = run(d, "Copy " + ref(c) + " " + ref(r) + " enter 0,0 0,500 enter");
  REQUIRE(made.size() == 2);
  const ObjectId c2 = d.get(made[0])->annotation ? made[1] : made[0], r2 = c2 == made[0] ? made[1] : made[0];
  run(d, "Scale " + ref(c2) + " enter 100,500 0.5");
  CHECK(says(d, r2) == "R25");
  CHECK(says(d, r) == "R50");
}

TEST_CASE("Ties are kept in files, and can be switched off") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60");
  auto a = one(d, "Dim 0,0 100,0 50,-30");
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(note(e, a) == note(d, a));
  run(e, "Scale1D " + ref(r) + " enter 0,0 2 10,0");
  CHECK(says(e, a) == "200");
  annotation::setTying(false);
  auto b = one(d, "Dim 0,0 100,0 50,-50");
  annotation::setTying(true);
  CHECK(note(d, b).ties.empty());
}

TEST_CASE("Page numbers are those of the page the text lies on") {
  Document d;
  run(d, "-Layout One A4 Landscape 0 FirstAngle");
  auto t1 = one(d, "Text 10,10 \"%<PageNumber()>% of %<NumPages()>%: %<PageName()>%\"");
  run(d, "-Layout Two A3 Landscape 0 FirstAngle");
  auto t2 = one(d, "Text 10,10 \"%<PageNumber()>% %<PaperName()>%\"");
  CHECK(says(d, t1) == "1 of 2: One");
  CHECK(says(d, t2) == "2 A3");
  d.setView({});
  run(d, "Line 0,0 10,10");
  CHECK(says(d, t1) == "1 of 2: One");
  CHECK(says(d, t2) == "2 A3");
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(says(e, t1) == "1 of 2: One");
  CHECK(says(e, t2) == "2 A3");
}

TEST_CASE("A dimension on a page follows the scale of its detail and the model behind it") {
  Sheet s;
  auto a = one(s.d, "Dim 160,118.5 260,118.5 210,100");
  CHECK(says(s.d, a) == "1000");
  CHECK(note(s.d, a).through == s.detail);
  auto t = one(s.d, "Text 20,20 \"%<DetailScale('" + ref(s.detail) + "','1:#')>%\"");
  s.scale(20);
  CHECK(note(s.d, a).measureScale == doctest::Approx(20));
  CHECK(says(s.d, t) == "1:20");
}

TEST_CASE("ChangeSpace keeps the size letters have on paper and what a dimension says") {
  Sheet s;
  s.d.setView({s.page, s.detail});
  auto a = one(s.d, "Dim 0,0 1000,0 500,-150");
  annotation::setTying(true);
  run(s.d, "AnnotationOverride " + ref(a) + " enter ModelScale 10");
  CHECK(note(s.d, a).height == doctest::Approx(35));
  s.d.clearSelection();
  CommandSession::runLine(s.d, "ChangeSpace " + ref(a) + " enter enter");
  CHECK(s.d.get(a)->space == s.page);
  CHECK(note(s.d, a).height == doctest::Approx(3.5));
  CHECK(says(s.d, a) == "1000");
  CommandSession::runLine(s.d, "ChangeSpace " + ref(a) + " enter enter");
  CHECK(s.d.get(a)->space == 0);
  CHECK(note(s.d, a).height == doctest::Approx(35));
  CHECK(says(s.d, a) == "1000");
}

TEST_CASE("Fields: sums, units, letters and what is not known") {
  Document d;
  auto r = one(d, "Rectangle 0,0 2000,1000");
  auto say = [&](const std::string& f) {
    Object o;
    Annotation a;
    a.kind = "Text", a.points = {{0, 0, 0}}, a.text = "%<" + f + ">%";
    annotation::resolve(d, a);
    drafting::build(a);
    return a.display;
  };
  const std::string area = "Area(\"" + ref(r) + "\"";
  CHECK(say("2*3+1") == "7");
  CHECK(say("(1+2)*3/2") == "4.5");
  CHECK(say(area + ")") == "2000000 mm\xC2\xB2");
  CHECK(say(area + ")*2") == "4000000 mm\xC2\xB2");
  CHECK(say(area + ",\"Meters\")") == "2 m\xC2\xB2");
  CHECK(say("CurveLength(\"" + ref(r) + "\")/2") == "3000");
  CHECK(say("ModelUnits().upper()") == "MM");
  CHECK(say("round(10/3, 2)") == "3.33");
  CHECK(say("Nonsense(1)") == "####");
  CHECK(say("2*") == "####");
  CHECK(say("1/0") == "####");
  CHECK(say("ObjectLayer(\"" + ref(r) + "\")") == d.layerPath(d.get(r)->layer));
  for (auto& f : annotation::fieldList()) CHECK(annotation::hasFields(annotation::fieldCode(f, r)));
}

TEST_CASE("A note whose object was deleted says so") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), q = one(d, "Rectangle 200,0 300,60");
  auto a = one(d, "DimArea " + ref(r) + " " + ref(q) + " enter 50,30 150,100 enter");
  CHECK(says(d, a) == "12000 mm\xC2\xB2");
  run(d, "Delete " + ref(q));
  CHECK(says(d, a) == "####");
  run(d, "Undo");
  CHECK(says(d, a) == "12000 mm\xC2\xB2");
}

TEST_CASE("Hatches follow their outline, with and without history") {
  Document d;
  auto o = one(d, "Rectangle 0,0 100,100"), i = one(d, "Rectangle 20,20 80,80"), away = one(d, "Rectangle 500,0 600,100");
  auto made = run(d, "Hatch " + ref(o) + " " + ref(i) + " " + ref(away) + " enter Pattern=Grid Background=Yes enter");
  REQUIRE(made.size() == 2);
  const ObjectId h = hatched(d, made[0]) < 9000 ? made[0] : made[1], far = h == made[0] ? made[1] : made[0];
  REQUIRE(fill(d, h).source);
  CHECK(fill(d, h).source->ids.size() == 2);
  CHECK(fill(d, far).source->ids == std::vector<ObjectId>{away});
  CHECK(hatched(d, h) == doctest::Approx(6400));
  auto area = one(d, "DimArea " + ref(h) + " enter 90,50 150,120 enter");
  run(d, "Scale1D " + ref(o) + " enter 0,0 2 10,0");
  CHECK(hatched(d, h) == doctest::Approx(16400));
  CHECK(says(d, area) == "16400 mm\xC2\xB2");
  CHECK(hatched(d, far) == doctest::Approx(10000));
  // Hatch and outline moved together stay together.
  run(d, "Move " + ref(o) + " " + ref(i) + " " + ref(h) + " enter 0,0 0,300");
  CHECK(fill(d, h).source);
  CHECK(geom::boundingBox(fill(d, h).region, true).min.y == doctest::Approx(300));
  run(d, "Move " + ref(i) + " enter 0,0 5,0");
  CHECK(hatched(d, h) == doctest::Approx(16400));
  // The hatch alone moved away no longer follows.
  run(d, "Move " + ref(far) + " enter 0,0 0,-300");
  CHECK_FALSE(fill(d, far).source);

  Recording on;
  Document e;
  auto r = one(e, "Rectangle 0,0 100,60"), k = one(e, "Hatch " + ref(r) + " enter Pattern=Grid enter");
  REQUIRE(e.get(k)->history);
  run(e, "Move " + ref(r) + " enter 0,0 50,0");
  CHECK(geom::boundingBox(fill(e, k).region, true).min.x == doctest::Approx(50));
  run(e, "HatchScale " + ref(k) + " enter 3");
  CHECK(e.get(k)->history);
  run(e, "Move " + ref(r) + " enter 0,0 50,0");
  CHECK(fill(e, k).scale == doctest::Approx(3));
  CHECK(geom::boundingBox(fill(e, k).region, true).min.x == doctest::Approx(100));
}

TEST_CASE("Hatches of clicked areas follow the curves round them") {
  Document d;
  run(d, "Rectangle 0,0 100,100");
  auto l = one(d, "Line -10,50 110,50");
  auto h = one(d, "Hatch Boundary 10,75 enter Pattern=Solid enter");
  REQUIRE(fill(d, h).source);
  CHECK(hatched(d, h) == doctest::Approx(5000));
  run(d, "Move " + ref(l) + " enter 0,0 0,20");
  CHECK(hatched(d, h) == doctest::Approx(3000));
}

TEST_CASE("Words and settings given to a dimension by hand survive its history") {
  Recording on;
  Document d;
  auto r = one(d, "Line 0,0 100,0");
  auto a = one(d, "Dim Object " + ref(r) + " 50,-30");
  REQUIRE(d.get(a)->history);
  run(d, "SetText " + ref(a) + " \"<> clear\"");
  run(d, "AnnotationOverride " + ref(a) + " enter TextHeight 7");
  REQUIRE(d.get(a)->history);
  run(d, "Scale1D " + ref(r) + " enter 0,0 2 10,0");
  CHECK(says(d, a) == "200 clear");
  CHECK(annotation::number(note(d, a), "TextHeight") == 7);
}

TEST_CASE("HatchEdit changes only what was changed; gradients and outlines") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), q = one(d, "Rectangle 200,0 300,60");
  auto h = one(d, "Hatch " + ref(r) + " enter Pattern=Grid Scale=2 enter"), k = one(d, "Hatch " + ref(q) + " enter Pattern=Solid Background=Yes Scale=5 enter");
  run(d, "HatchEdit " + ref(h) + " " + ref(k) + " enter Rotation=30 enter");
  CHECK(fill(d, h).angle == 30);
  CHECK(fill(d, k).angle == 30);
  CHECK(fill(d, k).scale == 5);
  CHECK(d.get(k)->drafting->hatch == "Solid");
  CHECK(d.get(h)->drafting->hatch == "Grid");
  CHECK(fill(d, k).background);
  CHECK_FALSE(fill(d, h).background);

  auto g = one(d, "Hatch " + ref(r) + " enter Rotation=0 Gradient=Linear Colours=\"#000000 #ffffff\" enter");
  REQUIRE(fill(d, g).gradient);
  const auto& c = *fill(d, g).gradient;
  CHECK(annotation::fieldList().size() > 10);
  CHECK(c.from.x == doctest::Approx(0));
  CHECK(c.to.x == doctest::Approx(100));
  CHECK(int(hatching::colourAt(c, {50, 10, 0}).r) == doctest::Approx(128).epsilon(0.02));
  double area = 0;
  for (auto& s : hatching::shades(fill(d, g))) area += (s.at[2] - s.at[0]).cross(s.at[3] - s.at[1]).length() / 2;
  CHECK(area == doctest::Approx(6000).epsilon(1e-6));
  run(d, "Move " + ref(r) + " " + ref(g) + " enter 0,0 10,0");
  CHECK(fill(d, g).gradient->from.x == doctest::Approx(10));
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(fill(e, g).gradient == fill(d, g).gradient);
  CHECK(fill(e, g).source == fill(d, g).source);
  CHECK_THROWS(run(d, "Hatch " + ref(r) + " enter Gradient=Radial Colours=#000000 enter"));
}

TEST_CASE("Patterns that begin with a gap, or have two together, are drawn as they are") {
  std::istringstream in("*Test, x\n0, 0,0, 0,10, -5,3,-1,-1\n0, 0,5, 0,10\n");
  auto p = hatching::readPatterns(in, 1);
  REQUIRE(p.size() == 1);
  REQUIRE(p[0].lines.size() == 2);
  CHECK(p[0].lines[0].dashes == std::vector<double>{3, 7});
  CHECK(p[0].lines[0].baseX == doctest::Approx(5));
  CHECK(p[0].lines[1].dashes.empty());
}

TEST_CASE("The scale taken for a large model gives way to the style's") {
  Document d;
  run(d, "Rectangle 0,0 8000,6000");
  auto a = one(d, "Dim 0,0 8000,0 4000,-600"), t = one(d, "Text 100,100 Room");
  const double k = annotation::number(note(d, a), "ModelScale");
  CHECK(k > 10);
  CHECK(note(d, t).height == doctest::Approx(note(d, a).height));
  run(d, "DimRemoveOverrides " + ref(a) + " enter");
  CHECK(annotation::number(note(d, a), "ModelScale") == k);
  run(d, "SetAnnotationStyle Current ModelScale 20");
  CHECK(annotation::number(note(d, a), "ModelScale") == 20);
  // A height asked for by hand is that height in the model.
  auto big = one(d, "Text TextHeight=200 100,900 Hall");
  CHECK(note(d, big).height == doctest::Approx(200 * 20));
}

TEST_CASE("Text faults: backslashes, style names, finding words, dots, layers of dimensions") {
  Document d;
  auto t = one(d, "Text 0,0 \"C:\\\\new\\nline\"");
  CHECK(note(d, t).text == "C:\\new\nline");
  CHECK_THROWS(run(d, "SetAnnotationStyle Defualt TextHeight 5"));
  run(d, "SetAnnotationStyle default TextHeight 5");
  CHECK(annotation::styles(d).size() == 1);

  auto r = one(d, "Rectangle 0,0 100,60");
  auto a = one(d, "Dim 0,0 100,0 50,-30");
  auto w = one(d, "Text 0,200 \"100 of %<Area('" + ref(r) + "')*100>% 1000\"");
  run(d, "FindText WholeWord=Yes Replace=Yes With=7 100");
  CHECK(note(d, a).text == "<>");
  CHECK(note(d, w).text == "7 of %<Area('" + ref(r) + "')*100>% 1000");

  auto dot = one(d, "Dot A1 5,5");
  run(d, "DimRemoveOverrides " + ref(dot) + " enter");
  CHECK(annotation::number(note(d, dot), "TextHeight") == 14);
  run(d, "MatchAnnotation " + ref(t) + " enter " + ref(dot));
  CHECK(annotation::number(note(d, t), "TextHeight") == 5);

  run(d, "SetDimensionLayer Sizes");
  layers::rename(d, d.layerByName("Sizes")->id, "Measures");
  auto b = one(d, "Dim 0,0 100,0 50,-60");
  CHECK(d.layerPath(d.get(b)->layer) == "Measures");
}

TEST_CASE("Notes and hatches brought to another file measure what came with them, not what has the same number there") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), q = one(d, "Rectangle 0,100 50,150");
  auto a = one(d, "DimArea " + ref(r) + " enter 50,30 150,100 enter"), b = one(d, "DimArea " + ref(q) + " enter 20,120 150,200 enter");
  auto w = one(d, "Text 0,-50 \"%<Area('" + ref(q) + "')>%\""), h = one(d, "Hatch " + ref(r) + " enter Pattern=Grid enter");
  Document e;
  for (int i = 0; i < 20; ++i) run(e, "Circle 0,0 " + std::to_string(i + 1));
  std::vector<ObjectId> made;
  {
    Transaction tx(e, "Paste");
    for (auto id : {r, a, b, w, h}) made.push_back(e.add(*d.get(id)));
  }
  CHECK(says(e, made[1]) == "6000 mm\xC2\xB2");
  CHECK(note(e, made[1]).refs == std::vector<ObjectId>{made[0]});
  CHECK(note(e, made[2]).refs.empty());
  CHECK(says(e, made[2]) == "2500 mm\xC2\xB2");
  CHECK(says(e, made[3]) == "2500 mm\xC2\xB2");
  CHECK_FALSE(annotation::hasFields(note(e, made[3]).text));
  run(e, "Scale1D " + ref(made[0]) + " enter 0,0 2 10,0");
  CHECK(says(e, made[1]) == "12000 mm\xC2\xB2");
  CHECK(hatched(e, made[4]) == doctest::Approx(12000));
}

TEST_CASE("Grips move one point of a dimension, a leader, a text or a hatch") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60");
  auto a = one(d, "Dim 0,0 100,0 50,-30"), l = one(d, "Leader 0,0 20,20 60,20 enter Note"), t = one(d, "Text 0,100 \"one two three four\"");
  auto h = one(d, "Hatch " + ref(r) + " enter Pattern=Grid enter"), c = one(d, "Circle 300,0 20");
  auto drag = [&](ObjectId id, int i, const Vec3& to) {
    Object o = *d.get(id);
    annotation::moveGrips(d, o, {i}, [&](const Vec3&) { return to; });
    d.replace(id, o);
  };
  CHECK(annotation::grips(*d.get(c)).empty());
  REQUIRE(annotation::grips(*d.get(a)).size() == 4);
  // From one corner to another: it measures from there, and follows it.
  drag(a, 1, {0, 60, 0});
  CHECK(note(d, a).ties.size() == 2);
  drag(a, 1, {100, 60, 0});
  drag(a, 2, {50, 90, 0});
  CHECK(says(d, a) == "100");
  CHECK(note(d, a).points[2].y == doctest::Approx(90));
  CHECK(note(d, a).ties.size() == 2);
  drag(a, 3, {80, 95, 0});
  REQUIRE(note(d, a).textAt);
  CHECK(note(d, a).textAt->x == doctest::Approx(80));
  drag(l, 1, {25, 40, 0});
  CHECK(note(d, l).points[1].y == doctest::Approx(40));
  const auto lines = note(d, t).runs.size();
  drag(t, 1, {15, 100, 0});
  CHECK(note(d, t).runs.size() > lines);
  // The corner of a hatch.
  REQUIRE(annotation::grips(*d.get(h)).size() == 4);
  int k = 0;
  for (int i = 0; i < 4; ++i)
    if (auto p = annotation::grips(*d.get(h))[std::size_t(i)]; p.x > 99 && p.y > 59) k = i;
  drag(h, k, {200, 60, 0});
  CHECK(hatched(d, h) == doctest::Approx(9000));
  CHECK_FALSE(fill(d, h).source);
}

TEST_CASE("Fields are put into text by name; a style is made from one note") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), t = one(d, "Text 0,100 Area:");
  run(d, "InsertField " + ref(t) + " Area " + ref(r));
  CHECK(says(d, t) == "Area: 6000 mm\xC2\xB2");
  auto a = one(d, "Dim 0,0 100,0 50,-30"), b = one(d, "Dim 0,0 0,60 -30,30");
  run(d, "AnnotationOverride " + ref(a) + " enter TextHeight 6");
  run(d, "UpdateAnnotationStyle " + ref(a));
  CHECK(note(d, a).overrides.empty());
  CHECK(annotation::number(note(d, b), "TextHeight") == 6);
  run(d, "AnnotationOverride " + ref(a) + " enter TextHeight 9");
  run(d, "SaveAnnotationStyle " + ref(a) + " Large");
  CHECK(note(d, a).style == "Large");
  CHECK(annotation::number(note(d, a), "TextHeight") == 9);
  CHECK(annotation::number(note(d, b), "TextHeight") == 6);
}

TEST_CASE("Words of one text can look different; fractions can be stacked") {
  Document d;
  auto t = one(d, "Text 0,0 \"plain <b>bold</b> <i>lean</i> 5[[1/2]] <u>under</u>\"");
  const auto& n = note(d, t);
  CHECK(says(d, t) == "plain bold lean 5 1/2 under");
  int bold = 0, lean = 0, small = 0;
  for (auto& r : n.runs) bold += r.look == 1, lean += r.look == 2, small += r.height < n.height * 0.9;
  CHECK(bold == 1);
  CHECK(lean == 1);
  CHECK(small == 2);
  CHECK_FALSE(annotation::plainFont(n));
  // Lines: one between the figures, one under the last word.
  int lines = 0;
  for (TopExp_Explorer e(d.get(t)->shape, TopAbs_EDGE); e.More(); e.Next()) ++lines;
  CHECK(lines == 2);
  run(d, "AnnotationOverride " + ref(t) + " enter WrapWidth 30");
  CHECK(says(d, t).find('\n') != std::string::npos);
  CHECK(note(d, t).runs[0].at.x == doctest::Approx(0));

  auto a = one(d, "Dim 0,0 133.35,0 60,-30");
  for (auto* s : {"LengthUnits Inches", "LengthFormat Fractional"}) run(d, "AnnotationOverride " + ref(a) + " enter " + s);
  CHECK(says(d, a) == "5 1/4");
  CHECK(note(d, a).runs.size() == 1);
  run(d, "AnnotationOverride " + ref(a) + " enter StackFractions Yes");
  CHECK(says(d, a) == "5 1/4");
  CHECK(note(d, a).runs.size() == 3);
  // The second unit has the tolerance as well.
  auto b = one(d, "Dim 0,0 254,0 60,-60");
  for (auto* s : {"Tolerance Symmetrical", "ToleranceUpper 2.54", "Alternate Yes", "AltUnits Inches", "AltFormat Decimal"}) run(d, "AnnotationOverride " + ref(b) + " enter " + s);
  CHECK(says(d, b) == "254 \xC2\xB1" "2.54 [10 \xC2\xB1" "0.1]");
}

TEST_CASE("Letters are turned round for whoever stands behind them, or towards the view") {
  Document d;
  auto t = one(d, "Text 0,0 \"one\\ntwo words\"");
  const auto& n = note(d, t);
  auto b = annotation::turnedOver(n);
  REQUIRE(b);
  CHECK(b->plane.normal().z == doctest::Approx(-1));
  CHECK(b->runs[0].dir.x == doctest::Approx(-1));
  const auto p = annotation::textBox(n), q = annotation::textBox(*b);
  CHECK(std::min(q[0].x, q[1].x) == doctest::Approx(std::min(p[0].x, p[1].x)));
  CHECK(std::max(q[0].x, q[1].x) == doctest::Approx(std::max(p[0].x, p[1].x)));
  auto u = annotation::turnedOver(n, true);
  REQUIRE(u);
  CHECK(u->plane.normal().z == doctest::Approx(-1));
  CHECK(u->runs[0].at.y < u->runs[1].at.y);
  CHECK_FALSE(annotation::facing(n, {0, 1, 0}, {0, 0, 1}));
  run(d, "AnnotationOverride " + ref(t) + " enter FaceView Yes");
  auto f = annotation::facing(note(d, t), {0, 1, 0}, {0, 0, 1});
  REQUIRE(f);
  CHECK(f->runs[1].dir.y == doctest::Approx(1));
  CHECK(annotation::textBox(*f)[0].x == doctest::Approx(0));
  run(d, "AnnotationOverride " + ref(t) + " enter ReadsFromBehind No");
  CHECK_FALSE(annotation::turnedOver(note(d, t)));
}

TEST_CASE("Hatches are matched; patterns are chosen from a file, renamed and deleted") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), q = one(d, "Rectangle 200,0 300,60");
  const std::string f = tempFile("akriti_patterns.pat");
  std::ofstream(f) << "*One, x\n0, 0,0, 0,10\n*Two, y\n90, 0,0, 0,5\n";
  run(d, "ImportHatchPatterns \"" + f + "\" Millimetres two");
  CHECK(d.hatch("Two"));
  CHECK_FALSE(d.hatch("One"));
  auto h = one(d, "Hatch " + ref(r) + " enter Pattern=Two Scale=2 enter"), k = one(d, "Hatch " + ref(q) + " enter Pattern=Solid enter");
  run(d, "MatchHatch " + ref(k) + " enter " + ref(h));
  CHECK(d.get(k)->drafting->hatch == "Two");
  CHECK(fill(d, k).scale == 2);
  run(d, "RenameHatchPattern Two Boards");
  CHECK(d.get(k)->drafting->hatch == "Boards");
  CHECK_THROWS(run(d, "DeleteHatchPattern Boards"));
  // The same name again from a file: what is drawn with it is drawn again.
  std::ofstream(f) << "*Boards, y\n90, 0,0, 0,20\n";
  const double before = geom::length(d.get(h)->shape);
  run(d, "ImportHatchPatterns \"" + f + "\" Millimetres");
  CHECK(geom::length(d.get(h)->shape) < before * 0.5);
  run(d, "HatchEdit " + ref(h) + " " + ref(k) + " enter Pattern=Solid enter");
  run(d, "DeleteHatchPattern Boards");
  CHECK_FALSE(d.hatch("Boards"));
}

TEST_CASE("Text is turned as it is placed; clouds have the number of arcs asked for") {
  Document d;
  auto t = one(d, "Text Rotation=90 0,0 Up");
  CHECK(note(d, t).runs[0].dir.y == doctest::Approx(1));
  auto c = one(d, "RevCloud Divide=12 0,0 100,0 100,50 0,50 enter");
  int n = 0;
  for (TopExp_Explorer e(d.get(c)->shape, TopAbs_EDGE); e.More(); e.Next()) ++n;
  CHECK(n == 12);
  auto o = run(d, "TextObject Output=Curves 0,0 I");
  REQUIRE(!o.empty());
  CHECK(d.get(o[0])->userText.at("Text") == "I");
}

TEST_CASE("A copy of a hatch or a dimension put elsewhere stands alone") {
  Document d;
  auto r = one(d, "Rectangle 0,0 100,60"), h = one(d, "Hatch " + ref(r) + " enter Pattern=Grid enter"), a = one(d, "Dim 0,0 100,0 50,-30");
  auto h2 = one(d, "Copy " + ref(h) + " enter 0,0 0,500 enter"), a2 = one(d, "Copy " + ref(a) + " enter 0,0 0,500 enter");
  CHECK_FALSE(fill(d, h2).source);
  CHECK(note(d, a2).ties.empty());
  run(d, "Move " + ref(r) + " enter 0,0 10,0");
  CHECK(geom::boundingBox(fill(d, h).region, true).min.x == doctest::Approx(10));
  CHECK(geom::boundingBox(fill(d, h2).region, true).min.y == doctest::Approx(500));
  CHECK(note(d, a2).points[0].x == doctest::Approx(0));
  // With its outline it follows the copy of that.
  auto v = run(d, "Copy " + ref(r) + " " + ref(h) + " enter 0,0 0,-500 enter");
  REQUIRE(v.size() == 2);
  const ObjectId h3 = hatching::isHatch(*d.get(v[0])) ? v[0] : v[1], r3 = h3 == v[0] ? v[1] : v[0];
  REQUIRE(fill(d, h3).source);
  CHECK(fill(d, h3).source->ids == std::vector<ObjectId>{r3});
}
