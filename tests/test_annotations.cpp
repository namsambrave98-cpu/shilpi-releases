// Annotation styles, every kind of dimension, text, hatches, and what files keep of them.
#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/io.hpp>
#include <akriti/layouts.hpp>

#include <doctest.h>

#include <TopExp_Explorer.hxx>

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
int edges(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++n;
  return n;
}
}  // namespace

TEST_CASE("Lengths are written in millimetres, metres, fractions, feet and inches") {
  Annotation a;
  auto as = [&](double mm, std::initializer_list<std::pair<const char*, const char*>> set) {
    a.overrides.clear();
    for (auto& [k, v] : set) annotation::override_(a, k, v);
    return annotation::formatLength(a, mm);
  };
  CHECK(as(1250, {}) == "1250");
  CHECK(as(12.34, {}) == "12.3");
  CHECK(as(1250, {{"LengthUnits", "Metres"}, {"Precision", "3"}}) == "1.25");
  CHECK(as(1250, {{"LengthUnits", "Metres"}, {"Precision", "3"}, {"TrailingZeros", "Yes"}, {"ShowUnits", "Yes"}}) == "1.250 m");
  CHECK(as(500, {{"LengthUnits", "Metres"}, {"LeadingZero", "No"}}) == ".5");
  CHECK(as(500, {{"LengthUnits", "Metres"}, {"DecimalMark", "Comma"}}) == "0,5");
  CHECK(as(304.8 * 5 + 25.4 * 3.5, {{"LengthUnits", "Feet"}, {"LengthFormat", "FeetInches"}}) == "5'-3 1/2\"");
  CHECK(as(304.8 * 4, {{"LengthUnits", "Feet"}, {"LengthFormat", "FeetInches"}}) == "4'-0\"");
  CHECK(as(304.8 - 0.1, {{"LengthUnits", "Feet"}, {"LengthFormat", "FeetInches"}, {"Fraction", "1/8"}}) == "1'-0\"");  // rounds up into a foot
  CHECK(as(25.4 * 0.75, {{"LengthUnits", "Inches"}, {"LengthFormat", "Fractional"}}) == "3/4");
  CHECK(as(1237, {{"RoundTo", "5"}}) == "1235");
  CHECK(as(100, {{"LengthFactor", "10"}}) == "1000");
  a.overrides.clear();
  CHECK(annotation::formatAngle(a, 45.5) == "45.5\xC2\xB0");
  annotation::override_(a, "AngleFormat", "DegMinSec");
  CHECK(annotation::formatAngle(a, 45.5) == "45\xC2\xB0" "30'");
}

TEST_CASE("A style changes everything drawn with it; overrides stay") {
  Document d;
  auto a = one(d, "Dim 0,0 1000,0 500,-50"), b = one(d, "Dim 0,0 1000,0 500,-90");
  run(d, "AnnotationOverride " + ref(b) + " enter Precision 0");
  run(d, "AnnotationOverride " + ref(b) + " enter TextHeight 9");
  CHECK(note(d, b).height == doctest::Approx(9));
  run(d, "SetAnnotationStyle Default TextHeight 5");
  CHECK(note(d, a).height == doctest::Approx(5));
  CHECK(note(d, b).height == doctest::Approx(9));
  run(d, "NewAnnotationStyle \"Feet and inches 1:10\" Same");
  CHECK(d.state().annotationStyle == "Feet and inches 1:10");
  auto c = one(d, "Dim 0,0 1000,0 500,-130");
  CHECK(says(d, c) == "3'-3 3/8\"");
  CHECK(note(d, c).height == doctest::Approx(25));  // 2.5 mm at 1:10
  run(d, "MatchAnnotation " + ref(a) + " enter " + ref(c));
  CHECK(says(d, a) == "3'-3 3/8\"");
  run(d, "DimRemoveOverrides " + ref(b) + " enter");
  CHECK(note(d, b).overrides.empty());
  CHECK_THROWS(run(d, "SetAnnotationStyle Default TextHeight -1"));
  d.undo();
  CHECK(!note(d, b).overrides.empty());
}

TEST_CASE("Chains, baselines, rotated and ordinate dimensions") {
  Document d;
  auto v = run(d, "Dim Continue=Yes 0,0 100,0 50,-30 250,0 400,0 enter");
  REQUIRE(v.size() == 3);
  CHECK(says(d, v[0]) == "100");
  CHECK(says(d, v[1]) == "150");
  CHECK(says(d, v[2]) == "150");
  v = run(d, "Dim Baseline=Yes 0,0 100,0 50,-30 250,0 enter");
  REQUIRE(v.size() == 2);
  CHECK(says(d, v[1]) == "250");
  CHECK(note(d, v[1]).points[2].y == doctest::Approx(-38));
  CHECK(says(d, one(d, "Dim 0,0 30,40 Direction=Vertical 15,-30")) == "40");
  CHECK(says(d, one(d, "DimRotated 45 0,0 100,0 50,-30")) == "70.7");
  CHECK(says(d, one(d, "DimOrdinate 120,30 120,80")) == "120");
  CHECK(says(d, one(d, "DimOrdinate 120,30 200,30")) == "30");
  CHECK(says(d, one(d, "DimOrdinate Basepoint 20,0 120,30 120,80")) == "100");
  auto l = one(d, "Line 0,0 0,75");
  CHECK(says(d, one(d, "DimAligned Object " + ref(l) + " -20,30")) == "75");
}

TEST_CASE("Angles: between lines, on arcs, and the side the location is on") {
  Document d;
  auto a = one(d, "Line 10,0 100,0"), b = one(d, "Line 0,10 0,100");
  CHECK(says(d, one(d, "DimAngle " + ref(a) + " " + ref(b) + " 30,30")) == "90\xC2\xB0");
  auto c = one(d, "Line 0,0 100,100");
  CHECK(says(d, one(d, "DimAngle " + ref(a) + " " + ref(c) + " 40,10")) == "45\xC2\xB0");
  CHECK(says(d, one(d, "DimAngle " + ref(a) + " " + ref(c) + " -10,30")) == "135\xC2\xB0");
  CHECK(says(d, one(d, "DimAngle Points 0,0 10,0 0,10 -20,-20")) == "270\xC2\xB0");
  auto box = one(d, "Box 200,0 300,100 50");
  int top = 0, side = 0, k = 0;
  for (TopExp_Explorer e(d.get(box)->shape, TopAbs_FACE); e.More(); e.Next()) {
    ++k;
    auto q = geom::boundingBox(e.Current(), true);
    if (q.min.z > 49) top = k;
    if (q.max.x < 201) side = k;
  }
  CHECK(says(d, one(d, "DimCreaseAngle " + ref(box) + ".f" + std::to_string(top) + " " + ref(box) + ".f" + std::to_string(side) + " 220,50,30")) == "90\xC2\xB0");
}

TEST_CASE("Areas, lengths and volumes follow what they measure") {
  Document d;
  auto r = one(d, "Rectangle 0,0 1000,500");
  auto a = one(d, "DimArea " + ref(r) + " enter Type=Text 100,100");
  CHECK(says(d, a) == "500000 mm\xC2\xB2");
  run(d, "AnnotationOverride " + ref(a) + " enter AreaUnits Metres");
  CHECK(says(d, a) == "0.5 m\xC2\xB2");
  auto l = one(d, "DimCurveLength " + ref(r) + " enter 0,0 -50,-50 enter");
  CHECK(says(d, l) == "3000");
  run(d, "Scale " + ref(r) + " enter 0,0 2");
  CHECK(says(d, a) == "2 m\xC2\xB2");
  CHECK(says(d, l) == "6000");
  auto b = one(d, "Box 0,0 100,100 100");
  auto v = one(d, "DimVolume " + ref(b) + " enter Type=Text 0,0");
  CHECK(says(d, v) == "1000000 mm\xC2\xB3");
  auto t = one(d, "Text 0,0 \"Total %<Area('" + ref(r) + "')>% on %<LayerName('" + ref(r) + "')>%\"");
  CHECK(says(d, t) == "Total 2000000 mm\xC2\xB2 on Default");
  run(d, "Scale " + ref(r) + " enter 0,0 0.5");
  CHECK(says(d, t) == "Total 500000 mm\xC2\xB2 on Default");
}

TEST_CASE("Tolerances, second units, replaced words and moved text") {
  Document d;
  auto a = one(d, "Dim 0,0 100,0 50,-30");
  auto set = [&](const std::string& k, const std::string& v) { run(d, "AnnotationOverride " + ref(a) + " enter " + k + " " + v); };
  set("Tolerance", "Symmetrical"), set("ToleranceUpper", "0.2");
  CHECK(says(d, a) == "100 \xC2\xB1" "0.2");
  set("Tolerance", "Limits"), set("ToleranceLower", "0.1");
  CHECK(says(d, a).find("100.2/99.9") != std::string::npos);
  CHECK(note(d, a).runs.size() == 2);
  set("Tolerance", "None"), set("Alternate", "Yes"), set("AltUnits", "Inches"), set("AltFormat", "Decimal");
  CHECK(says(d, a) == "100 [3.94]");
  run(d, "SetText " + ref(a) + " \"<> clear\"");
  CHECK(says(d, a) == "100 [3.94] clear");
  run(d, "DimMoveText " + ref(a) + " 150,-30");
  CHECK((note(d, a).textPoint - Vec3{150, -30, 0}).length() < 5);
  run(d, "DimRecenterText " + ref(a) + " enter");
  CHECK(note(d, a).textPoint.x == doctest::Approx(50));
  run(d, "SetText " + ref(a) + " \"see note\"");
  run(d, "SelDimTextOverride");
  CHECK(d.selection().count(a) == 1);
}

TEST_CASE("Text: alignment, lines, wrapping, scaling, mirroring, letters as solids") {
  Document d;
  auto t = one(d, "Text 100,50 \"First\\nSecond line\"");
  CHECK(note(d, t).runs.size() == 2);
  auto b = annotation::textBox(note(d, t));
  CHECK(b[0].x == doctest::Approx(100));
  CHECK(b[0].y == doctest::Approx(50));
  auto r = one(d, "Text Horizontal=Right 100,50 Right");
  CHECK(annotation::textBox(note(d, r))[1].x == doctest::Approx(100));
  run(d, "Scale " + ref(t) + " enter 100,50 2");
  CHECK(note(d, t).height == doctest::Approx(7));
  auto m = one(d, "Mirror " + ref(t) + " enter 0,0 0,10");
  CHECK(annotation::textBox(note(d, m))[1].x == doctest::Approx(-100));  // to the left of the mirror, still readable
  CHECK(note(d, m).textDir.x == doctest::Approx(1));
  auto w = one(d, "Text WrapWidth=40 0,0 \"a long note that has to go over several lines\"");
  CHECK(note(d, w).runs.size() > 2);
  CHECK(annotation::textBox(note(d, w))[1].x < 40.01);
  auto s = run(d, "TextObject TextHeight=20 Thickness=3 Output=Solids 0,0 Bo");
  REQUIRE(s.size() == 2);
  CHECK(d.get(s[0])->kind() == GeomKind::Solid);
  CHECK(geom::boundingBox(d.get(s[0])->shape, true).size().y == doctest::Approx(20).epsilon(0.02));
  CHECK(geom::volume(d.get(s[1])->shape) < 0.8 * 3 * geom::boundingBox(d.get(s[1])->shape, true).size().x * 20);  // the hole in the o
  auto x = run(d, "Explode " + ref(one(d, "Dim 0,0 100,0 50,-30")) + " enter");
  CHECK(x.size() == 6);  // three lines, two arrowheads, the figure
}

TEST_CASE("Hatches: areas picked inside, holes in holes, following transforms, editing") {
  Document d;
  auto o = one(d, "Rectangle 0,0 100,100"), i = one(d, "Rectangle 20,20 80,80"), k = one(d, "Rectangle 40,40 60,60");
  auto all = ref(o) + " " + ref(i) + " " + ref(k);
  auto h = run(d, "Hatch " + all + " enter Pattern=Solid enter");
  double area = 0;
  for (auto id : h) area += geom::area(d.get(id)->shape);
  CHECK(area == doctest::Approx(10000 - 3600 + 400));
  run(d, "Line -10,50 110,50");
  auto p = run(d, "Hatch Boundary 10,75 enter Pattern=Solid enter");
  REQUIRE(p.size() == 1);
  CHECK(geom::area(d.get(p[0])->shape) == doctest::Approx(3200));
  CHECK_THROWS(run(d, "Hatch Boundary 500,500 enter Pattern=Solid enter"));
  auto g = one(d, "Hatch " + ref(k) + " enter Pattern=Grid Rotation=0 enter");
  int before = edges(d.get(g)->shape);
  run(d, "HatchScale " + ref(g) + " enter 0.5");
  CHECK(edges(d.get(g)->shape) > before * 1.7);
  run(d, "Scale1D " + ref(g) + " enter 40,40 2 50,40");
  auto box = geom::boundingBox(d.get(g)->shape, true);
  CHECK(box.size().x == doctest::Approx(40).epsilon(0.1));
  CHECK(geom::area(d.get(g)->drafting->fill->region) == doctest::Approx(800));
  run(d, "HatchEdit " + ref(g) + " enter Pattern=Solid enter");
  CHECK(geom::area(d.get(g)->shape) == doctest::Approx(800));
  CHECK_THROWS(run(d, "HatchScale " + ref(p[0]) + " enter 0"));
}

TEST_CASE("Leaders, tables, dots, centre marks, clouds and arrowheads") {
  Document d;
  auto l = one(d, "Leader 0,0 20,20 60,20 enter \"18 mm ply\"");
  CHECK(note(d, l).fills.size() == 1);
  CHECK(note(d, l).runs[0].at.x > 60);
  auto t = one(d, "Table 0,0 \"Part|Size|No\\nSide|600|2\\nShelf|564|4\"");
  CHECK(note(d, t).runs.size() == 9);
  CHECK(edges(d.get(t)->shape) == 4 + 4);
  auto dot = one(d, "Dot A1 5,5");
  CHECK(says(d, dot) == "A1");
  CHECK(d.get(one(d, "ConvertDots " + ref(dot) + " enter"))->annotation->kind == "Text");
  auto c = one(d, "Circle 0,0 25");
  CHECK(edges(d.get(one(d, "Centermark " + ref(c) + " enter"))->shape) == 6);
  auto r = one(d, "RevCloud ArcLength=10 0,0 100,0 100,50 0,50 enter");
  CHECK(edges(d.get(r)->shape) == 30);
  auto box = geom::boundingBox(d.get(r)->shape, true);
  CHECK(box.min.x < -1);
  CHECK(box.max.y > 51);
  auto line = one(d, "Line 0,0 100,0");
  run(d, "Arrowhead " + ref(line) + " Position=Both Size=5 enter");
  CHECK(drafting::curveArrows(*d.get(line)).size() == 2);
  run(d, "SelDimCentermark");
  CHECK(d.selection().size() == 1);
  run(d, "FindText ply");
  CHECK(d.selection() == std::set<ObjectId>{l});
}

TEST_CASE(AK_APP_NAME " files keep styles, overrides, moved text, hatches and arrowheads; old files open as they looked") {
  Document d;
  run(d, "NewAnnotationStyle \"Millimetres 1:10\" Plans");
  auto a = one(d, "Dim 0,0 1000,0 500,-100");
  run(d, "AnnotationOverride " + ref(a) + " enter Suffix \" mm\"");
  run(d, "DimMoveText " + ref(a) + " 700,-150");
  auto r = one(d, "Rectangle 0,0 100,60"), h = one(d, "Hatch " + ref(r) + " enter Pattern=Grid Background=Yes BackgroundColour=#ffeecc enter");
  auto l = one(d, "Line 0,0 50,50");
  run(d, "Arrowhead " + ref(l) + " enter");
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(e.state().annotationStyle == "Plans");
  CHECK(note(e, a) == note(d, a));
  CHECK(says(e, a) == "1000 mm");
  REQUIRE(e.get(h)->drafting->fill);
  CHECK(e.get(h)->drafting->fill->background == Color::fromHex("#ffeecc"));
  CHECK(geom::area(e.get(h)->drafting->fill->region) == doctest::Approx(6000));
  run(e, "Move " + ref(h) + " enter 0,0 10,0");
  CHECK(geom::boundingBox(e.get(h)->drafting->fill->region, true).min.x == doctest::Approx(10));
  CHECK(e.get(l)->drafting->arrows == d.get(l)->drafting->arrows);
}

TEST_CASE("Styles are copied, text is resized, dimensions get a layer, and notes are selected by kind") {
  Document d;
  run(d, "NewAnnotationStyle \"Feet and inches 1:10\" Feet");
  run(d, "DupAnnotationStyle Feet Kitchen");
  run(d, "SetCurrentAnnotationStyle Kitchen");
  run(d, "SetDimensionLayer Sizes");
  auto a = one(d, "Dim 0,0 2438.4,0 1200,-200");
  CHECK(says(d, a) == "8'-0\"");
  CHECK(note(d, a).style == "Kitchen");
  CHECK(d.layerPath(d.get(a)->layer) == "Sizes");
  run(d, "SetDimensionLayer Current");
  auto b = one(d, "DimOrdinate 0,0 100,50 100,200");
  CHECK(d.layerPath(d.get(b)->layer) != "Sizes");
  const double before = annotation::number(note(d, a), "TextHeight");
  run(d, "ScaleTextHeight " + ref(a) + " enter 2");
  CHECK(annotation::number(note(d, a), "TextHeight") == doctest::Approx(before * 2));
  auto dot = one(d, "Dot A1 5,5");
  auto picked = [&](const std::string& l) { return run(d, l), d.selection(); };
  CHECK(picked("SelDimOverride") == std::set<ObjectId>{a});
  CHECK(picked("SelDimOrdinate") == std::set<ObjectId>{b});
  CHECK(picked("SelDot") == std::set<ObjectId>{dot});
  CHECK(picked("SelAnnotationStyle Kitchen").count(a));
  CHECK(picked("SelAnnotationStyle Feet").empty());
}

TEST_CASE("An annotation style can copy another and scale all its sizes") {
  Document d;
  auto run = [&](const std::string& l) { return CommandSession::runLine(d, l); };
  run("DupAnnotationStyle Default Big");
  run("SetAnnotationStyle Big TextHeight 4");
  run("DupAnnotationStyle Default Other");
  run("SetAnnotationStyle Other CopyFrom Big");
  run("SetAnnotationStyle Other ScaleSizes 2");
  const auto* s = annotation::find(d, "Other");
  REQUIRE(s);
  CHECK(std::stod(s->set.at("TextHeight")) == doctest::Approx(8));
}
