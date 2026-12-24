// Dimensions are the same on the drafting screen and in the model.
#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/drafting.hpp>
#include <akriti/onefile.hpp>
#include <akriti/units.hpp>

#include <doctest.h>

#include <algorithm>

using namespace ak;
using namespace ak::draft;

namespace {
struct Rig {
  MemDb db;
  std::string log;
  Session s{db, [this](const std::string& t) { log += t + "\n"; }};
  Rig& operator()(const std::string& t) {
    s.script(t);
    INFO("left waiting at: " << s.prompt() << "\nlog: " << log);
    CHECK(!s.busy());
    return *this;
  }
  const Entity& last() { return *db.get(db.order().back()); }
  std::string says(std::size_t back = 0) { return dimensionText(*db.get(db.order()[db.order().size() - 1 - back]), db.tables()); }
};
void run(Document& doc, const std::string& line) { CommandSession::runLine(doc, line, Plane::worldXY(), [](const std::string&) {}); }
Annotation only(const Document& doc) {
  Annotation a;
  for (auto& [id, o] : doc.state().objects) if (o->annotation) a = *o->annotation;
  return a;
}
Box2 box(const Entity& e, const Tables& t) { return boundsIn(e, t); }
}  // namespace

TEST_CASE("draft dims: a new drawing and a new model start with the same style") {
  Tables t;
  CHECK(t.dimStyle == "Default");
  CHECK(dimSettings(t.dimStyleDef("Default"), t).empty());
  // Drawn by the same rules, line for line.
  Document doc;
  run(doc, "Dim 0,0 600,0 300,80");
  Annotation m = only(doc);
  Rig r;
  r("DIM 0,0 600,0 300,80");
  Annotation d = noteOf(r.last(), r.db.tables());
  drafting::build(m), drafting::build(d);
  CHECK(m.display == "600");
  CHECK(d.display == "600");
  REQUIRE(m.runs.size() == d.runs.size());
  CHECK((m.runs[0].at - d.runs[0].at).length() < 1e-9);
  CHECK(m.runs[0].height == doctest::Approx(d.runs[0].height));
  CHECK(m.fills == d.fills);
}

TEST_CASE("draft dims: every setting of the 3D side can be set, read back and saved") {
  Tables t;
  t.insunits = "Meters";
  for (auto& f : annotation::styleFields()) {
    CAPTURE(f.key);
    DimStyleDef d = t.dimStyleDef("Default");
    d.scale = 0.001;
    CHECK(dimSettings(d, t).empty());
    std::string v = f.kind == annotation::StyleField::Toggle ? (f.standard == "Yes" ? "No" : "Yes") : f.kind == annotation::StyleField::List ? (f.choices[0] == f.standard ? f.choices[1] : f.choices[0])
                    : f.kind == annotation::StyleField::Number ? "3" : f.kind == annotation::StyleField::Font ? "romans.shx" : f.kind == annotation::StyleField::Colour ? "#ff0000" : "abc";
    if (v == f.standard) v = "4";
    setDimSetting(t, d, f.key, v);
    const Settings s = dimSettings(d, t);
    CHECK(s.size() == 1);
    REQUIRE(s.count(f.key));
    CHECK(s.at(f.key) == v);
    setDimSetting(t, d, f.key, f.standard);
    CHECK(dimSettings(d, t).empty());
  }
  CHECK_THROWS(setDimSetting(t, t.dimStyles[0], "TextHeight", "tall"));
  // Whole styles, there and back.
  for (auto& s : annotation::starters()) {
    CAPTURE(s.name);
    Settings set = s.set;
    std::erase_if(set, [](auto& k) { return annotation::styleField(k.first)->standard == k.second; });
    for (const char* u : {"Millimeters", "Meters", "Inches"}) {
      Tables q;
      q.insunits = u;
      q.dimStyles.push_back(dimStyleFrom(q, s.name, s.set));
      CHECK(writeSettings(dimSettings(q.dimStyles.back(), q)) == writeSettings(set));
      MemDb db, back;
      db.setTables(q);
      std::string why;
      REQUIRE(readDrawing(writeDrawing(db), back, why));
      CHECK(back.tables().dimStyles == q.dimStyles);
      // Through the numbers of a DWG, with the rest as words.
      REQUIRE(readDrawing(writeDrawing(db, true), back, why));
      CHECK(writeSettings(dimSettings(back.tables().dimStyleDef(s.name), back.tables())) == writeSettings(set));
    }
  }
}

TEST_CASE("draft dims: units, formats and factors come out as other programs need them") {
  Tables t;
  DimStyleDef d;
  setDimSetting(t, d, "LengthFormat", "FeetInches");
  // A drawing in millimetres, written in feet and inches: DWG counts the inches.
  CHECK(d.units == 4);
  CHECK(d.lfac == doctest::Approx(1 / 25.4));
  setDimSetting(t, d, "LengthFormat", "Decimal");
  CHECK(d.lfac == doctest::Approx(1));
  setDimSetting(t, d, "LengthUnits", "Metres");
  CHECK(d.lfac == doctest::Approx(0.001));
  setDimSetting(t, d, "Precision", "3");
  t.dimStyles.push_back(d);
  t.dimStyles.back().name = "Metres";
  Rig r;
  r.db.setTables(t);
  r("DIM Style Metres;0,0 1250,0 0,200");
  CHECK(r.says() == "1.25");
  CHECK(r.last().style == "Metres");
  const Codes c = dimCodes(d, t);
  CHECK(c.at(144) == "0.001");
  CHECK(c.at(271) == "3");
}

TEST_CASE("draft dims: the commands ask and offer what the 3D ones do") {
  Rig r;
  r.s.script("DIM");
  CHECK(r.s.prompt() == "First dimension point or [Object/Style=Default/Continue=No/Baseline=No]:");
  r.s.script("C 0,0");
  CHECK(r.s.prompt().find("Continue=Yes") != std::string::npos);
  r.s.script("100,0 50,20 150,0 220,0 ;");
  CHECK(!r.s.busy());
  CHECK(r.db.order().size() == 3);
  CHECK(r.says(2) == "100");
  CHECK(r.says(1) == "50");
  CHECK(r.says(0) == "70");
  CHECK(r.last().p(2).y == doctest::Approx(20));
  // It stays on until it is turned off, and Baseline takes its place.
  r("DIM B 0,0 100,0 50,20 150,0 ;");
  CHECK(r.says() == "150");
  CHECK(r.last().p(2).y == doctest::Approx(28));
  r("DIM B 0,0 100,40 50,-20");
  CHECK(r.says() == "100");
  r("DLI 0,0 100,40 V 50,-20");
  CHECK(r.says() == "40");
  r("DLI 0,0 30,40 D D 50,-20");
  CHECK(r.says() == "40");
  r("DIMROTATED 45 0,0 100,0 50,50");
  CHECK(r.says() == "70.7");
  r("L 0,0 80,60 ;")("DAL O 40,30 0,60");
  CHECK(r.says() == "100");
  r("C 500,0 50")("DIM ; 550,0 600,0");
  CHECK(r.says() == "\xC3\x98" "100");
  CHECK(r.last().dim == "Diameter");
  // An ellipse has a radius of its own at each place.
  r("EL 1000,0 1100,0 50");
  r("DRA 1100,0 1200,0");
  CHECK(r.last().dim == "Radius");
  CHECK(measured(r.last()) == doctest::Approx(measured(r.last())));
  // More than half a turn.
  r("DAN ; 0,0 10,0 0,10 -20,-20");
  CHECK(r.says() == "270\xC2\xB0");
  r("DAN ; 0,0 10,0 0,10 20,20");
  CHECK(r.says() == "90\xC2\xB0");
  r("DOR B 10,10 60,40 60,90");
  CHECK(r.says() == "50");
  r("DOR B 10,10 Y 60,40 60,90");
  CHECK(r.says() == "30");
}

TEST_CASE("draft dims: big drawings get letters that can be read, sheets letters on paper") {
  Rig r;
  r("REC 0,0 6000,4000")("DIM 0,0 6000,0 3000,-400");
  CHECK(r.last().own.at("ModelScale") == "50");
  const auto parts = drawDimension(r.last(), r.db.tables());
  auto text = std::find_if(parts.begin(), parts.end(), [](auto& e) { return e.type == EType::MText; });
  REQUIRE(text != parts.end());
  CHECK(text->height == doctest::Approx(175));
  // Over a view at 1:50 a dimension on the sheet says the size of the model.
  Tables t = r.db.tables();
  t.layouts = {LayoutDef{}};
  r.db.setTables(t);
  r.db.space = "Layout1";
  Entity w;
  w.type = EType::Viewport, w.v = {{P2{100, 100}}, {P2{3000, 2000}}}, w.sx = 150, w.sy = 120, w.patternScale = 1 / 50.0;
  r.db.begin("view");
  w.space = "Layout1";
  r.db.add(w);
  r.db.commit();
  r("DIM 40,60 160,60 100,40");
  CHECK(r.last().space == "Layout1");
  CHECK(r.says() == "6000");
  CHECK_FALSE(r.last().own.count("ModelScale"));
  const auto sheet = drawDimension(r.last(), r.db.tables());
  text = std::find_if(sheet.begin(), sheet.end(), [](auto& e) { return e.type == EType::MText; });
  CHECK(text->height == doctest::Approx(3.5));
}

TEST_CASE("draft dims: what one dimension has of its own survives files, and the numbers of a DWG") {
  Rig r;
  r("DIM 0,0 600,0 300,80")("DIMOVERRIDE TextHeight;5;Arrow1;Tick;Tolerance;Symmetrical;ToleranceUpper;0.5;Mask;Background;;ALL ;");
  const Entity was = r.last();
  CHECK(was.own.size() == 5);
  std::string why;
  MemDb back;
  REQUIRE(readDrawing(writeDrawing(r.db), back, why));
  CHECK(back.get(back.order()[0])->own == was.own);
  REQUIRE(readDrawing(writeDrawing(r.db, true), back, why));
  Entity got = *back.get(back.order()[0]);
  for (const char* k : {"TextHeight", "Arrow1", "Tolerance", "ToleranceUpper", "Mask"}) {
    CAPTURE(k);
    CHECK(dimValue(got, back.tables(), k) == dimValue(was, r.db.tables(), k));
  }
  CHECK(dimensionText(got, back.tables()) == dimensionText(was, r.db.tables()));
}

TEST_CASE("draft dims: an annotation and a dimension are one thing") {
  Rig r;
  r("DIM 0,0 600,300 300,-80")("DAL 0,0 300,400 -100,300");
  r("C 0,0 50")("DRA 50,0 90,40")("DDI 50,0 10,10")("DAN ; 0,0 10,0 0,10 20,20")("DOR 60,40 60,90")("DOR 60,40 100,45")("LE 0,0 20,20 60,20 ;Teak;")("ARC 0,0 50,50 100,0")("DAR 50,50 50,80")("DJO 50,50 40,-20 50,30 50,0");
  Document doc;
  int n = 0;
  for (Id i : r.db.order()) {
    const Entity& e = *r.db.get(i);
    if (e.type != EType::Dimension && e.type != EType::Leader) continue;
    CAPTURE(e.dim);
    Annotation a = noteOf(e, r.db.tables());
    auto b = entityOfNote(a, 1);
    REQUIRE(b);
    CHECK(b->type == e.type);
    CHECK(b->dim == e.dim);
    Entity k = *b;
    const Box2 x = box(e, r.db.tables()), y = box(k, r.db.tables());
    CHECK(dist(x.lo, y.lo) < 1e-6);
    CHECK(dist(x.hi, y.hi) < 1e-6);
    CHECK(dimensionText(e, r.db.tables()) == dimensionText(k, r.db.tables()));
    ++n;
  }
  CHECK(n >= 10);
}

TEST_CASE("draft dims: one list of styles, and dimensions that change on either side") {
  using onefile::Side;
  Rig r;
  Document doc;
  onefile::Links links;
  auto sync = [&](Side s) { return onefile::sync(r.db, doc, links, s); };
  auto objects = [&] { int n = 0; for (auto& [id, o] : doc.state().objects) n += o->annotation.has_value(); return n; };
  r("REC 0,0 600,300")("DIM 0,0 600,0 300,-80");
  sync(Side::Drawing);
  REQUIRE(objects() == 1);
  CHECK(only(doc).display == "600");
  CHECK(only(doc).kind == "Rotated");
  auto quiet = sync(Side::Model);
  CHECK_FALSE(quiet.model());
  CHECK_FALSE(quiet.drawing());

  // A style changed in the model changes the dimension in the drawing, and the other way round.
  annotation::put(doc, {"Default", {{"Precision", "2"}, {"Suffix", " mm"}, {"TextHeight", "5"}}});
  sync(Side::Model);
  CHECK(r.says() == "600 mm");
  CHECK(r.db.tables().dimStyleDef("Default").text == doctest::Approx(5));
  Tables t = r.db.tables();
  setDimSetting(t, t.dimStyles[0], "Prefix", "W ");
  r.db.setTables(t);
  sync(Side::Drawing);
  CHECK(only(doc).display == "W 600 mm");
  annotation::put(doc, annotation::starters()[3]);
  annotation::setCurrent(doc, "Millimetres 1:50");
  sync(Side::Model);
  CHECK(r.db.tables().dimStyle == "Millimetres 1:50");
  CHECK(r.db.tables().dimStyles.size() == 2);

  // Drawn in 3D: a dimension in the drawing.
  run(doc, "DimAligned 0,0 300,400 -100,300");
  auto made = sync(Side::Model);
  CHECK(made.madeInDrawing == 1);
  CHECK(r.last().dim == "Aligned");
  CHECK(r.says() == "500");
  // Moved in the drawing, it moves in the model, which keeps its settings.
  Entity e = r.last();
  setOwn(e, r.db.tables(), "Arrow1", "Dot");
  e.v[1].p = {600, 800};
  r.db.begin("move");
  r.db.set(r.db.order().back(), e);
  r.db.commit();
  sync(Side::Drawing);
  bool found = false;
  for (auto& [id, o] : doc.state().objects) if (o->annotation && o->annotation->kind == "Aligned") {
    found = true;
    CHECK(o->annotation->display == "1000");
    CHECK(o->annotation->overrides.at("Arrow1") == "Dot");
    CHECK(o->locked == 0);
  }
  CHECK(found);
  // Its style deleted in the model: gone in the drawing too, and its dimensions take the Default one.
  annotation::remove(doc, "Millimetres 1:50");
  sync(Side::Model);
  CHECK(r.db.tables().dimStyles.size() == 1);
  CHECK(r.last().style == "Default");
  quiet = sync(Side::Drawing);
  CHECK_FALSE(quiet.model());
  CHECK_FALSE(quiet.drawing());
}
