// Text, dimensions, leaders, hatches and styles through Rhino's .3dm.
#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/io.hpp>

#include <doctest.h>
#include "temp_file.hpp"

#include <cstdlib>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) {
  d.clearSelection();
  return CommandSession::runLine(d, l);
}
Document through(const Document& d, const std::string& name) {
  io::exportFile(d, name);
  Document e;
  auto rep = io::importFile(e, name);
  for (auto& w : rep.warnings) MESSAGE(w);
  CHECK(rep.skipped == 0);
  return e;
}
std::vector<ObjectPtr> notes(const Document& d) {
  std::vector<ObjectPtr> v;
  for (auto& [id, o] : d.state().objects)
    if (o->annotation) v.push_back(o);
  return v;
}
void sketch(Document& d) {
  run(d, "Rectangle 0,0 100,50");
  run(d, "Circle 30,25 15");
  run(d, "Dim 0,0 100,0 50,-15");
  run(d, "Dim 100,0 100,50 115,10");
  run(d, "DimAligned 0,0 100,50 40,40");
  run(d, "DimRotated 30 0,0 100,0 50,-30");
  run(d, "DimRadius #2 60,40");
  run(d, "DimDiameter #2 70,30");
  run(d, "DimAngle Points 0,0 30,0 30,30 25,8");
  run(d, "DimOrdinate 100,50 110,80");
  run(d, "Centermark #2 enter");
  run(d, "Leader 20,20 40,70 60,70 enter \"18 mm ply\\nboth sides\"");
  run(d, "Text 10,60 \"Shelf\\nsecond line\" Bold=Yes Horizontal=Right");
  run(d, "Dot A1 130,60");
}
}  // namespace

TEST_CASE(".3dm: every kind of note comes back as it was") {
  if (!io::has3dmSupport()) return;
  Document d;
  sketch(d);
  auto e = through(d, tempFile("akriti_notes.3dm"));
  auto a = notes(d), b = notes(e);
  REQUIRE(a.size() == 12);
  REQUIRE(b.size() == a.size());
  for (std::size_t i = 0; i < a.size(); ++i) {
    auto &x = *a[i]->annotation, &y = *b[i]->annotation;
    CAPTURE(x.kind);
    CHECK(x.kind == y.kind);
    CHECK(x.text == y.text);
    CHECK(x.display == y.display);
    CHECK(x.overrides == y.overrides);
    REQUIRE(x.points.size() == y.points.size());
    for (std::size_t k = 0; k < x.points.size(); ++k) CHECK((x.points[k] - y.points[k]).length() < 1e-6);
    CHECK(geom::length(a[i]->shape) == doctest::Approx(geom::length(b[i]->shape)));
  }
}

static void plain(const char* on) {
#ifdef _WIN32
  _putenv_s("AKRITI_3DM_PLAIN", on);
#else
  if (*on) setenv("AKRITI_3DM_PLAIN", on, 1);
  else unsetenv("AKRITI_3DM_PLAIN");
#endif
}

TEST_CASE(".3dm: without " AK_APP_NAME "'s own hints the notes still say the same") {
  if (!io::has3dmSupport()) return;
  Document d;
  sketch(d);
  io::exportFile(d, tempFile("akriti_notes2.3dm"));
  plain("1");
  Document e;
  io::importFile(e, tempFile("akriti_notes2.3dm"));
  plain("");
  auto a = notes(d), b = notes(e);
  REQUIRE(b.size() == a.size());
  for (std::size_t i = 0; i < a.size(); ++i) {
    auto &x = *a[i]->annotation, &y = *b[i]->annotation;
    CAPTURE(x.kind);
    CHECK(x.kind == y.kind);
    CHECK(x.display == y.display);
    CHECK(annotation::value(x, "Bold") == annotation::value(y, "Bold"));
    CHECK(annotation::value(x, "Font") == annotation::value(y, "Font"));
    CHECK(annotation::value(x, "HorizontalAlign") == annotation::value(y, "HorizontalAlign"));
    CHECK(geom::length(a[i]->shape) == doctest::Approx(geom::length(b[i]->shape)).epsilon(1e-3));
  }
}

TEST_CASE(".3dm: styles, feet and inches, overrides, measured areas and fields") {
  if (!io::has3dmSupport()) return;
  Document d;
  run(d, "Rectangle 0,0 3048,1524");
  run(d, "NewAnnotationStyle \"Feet and inches 1:10\" Kitchen");
  run(d, "SetCurrentAnnotationStyle Kitchen");
  run(d, "Dim 0,0 3048,0 1000,-300");
  run(d, "AnnotationOverride #2 enter Arrow1 OpenTriangle");
  run(d, "DimArea #1 enter 500,500 900,2000");
  run(d, "Text 0,2500 \"On %<LayerName('#1')>%\"");
  auto e = through(d, tempFile("akriti_notes3.3dm"));
  auto b = notes(e);
  REQUIRE(b.size() == 3);
  CHECK(b[0]->annotation->style == "Kitchen");
  CHECK(e.state().annotationStyle == "Kitchen");
  CHECK(annotation::settings(e, "Kitchen") == annotation::settings(d, "Kitchen"));
  CHECK(b[0]->annotation->display == "10'-0\"");
  CHECK(annotation::value(*b[0]->annotation, "Arrow1") == "OpenTriangle");
  CHECK(b[1]->annotation->kind == "Area");
  CHECK(b[1]->annotation->display == notes(d)[1]->annotation->display);
  REQUIRE(b[1]->annotation->refs.size() == 1);
  CHECK(b[2]->annotation->display == "On Default");
}

TEST_CASE(".3dm: hatches keep their outline, holes, pattern, scale and colour behind") {
  if (!io::has3dmSupport()) return;
  Document d;
  run(d, "Rectangle 0,0 100,50");
  run(d, "Circle 30,25 15");
  run(d, "Hatch #1 #2 enter Pattern=Grid Rotation=10 Scale=2 Background=Yes BackgroundColour=#ffe0a0 enter");
  run(d, "Circle 200,25 15");
  run(d, "Hatch #4 enter Pattern=Solid enter");
  auto e = through(d, tempFile("akriti_hatch.3dm"));
  std::vector<ObjectPtr> a, b;
  for (auto& [id, o] : d.state().objects)
    if (hatching::isHatch(*o)) a.push_back(o);
  for (auto& [id, o] : e.state().objects)
    if (hatching::isHatch(*o)) b.push_back(o);
  REQUIRE(a.size() == 2);
  REQUIRE(b.size() == 2);
  for (int i = 0; i < 2; ++i) {
    auto &x = *a[std::size_t(i)]->drafting, &y = *b[std::size_t(i)]->drafting;
    CHECK(x.hatch == y.hatch);
    CHECK(x.fill->scale == doctest::Approx(y.fill->scale));
    CHECK(x.fill->angle == doctest::Approx(y.fill->angle));
    CHECK(x.fill->background == y.fill->background);
    CHECK(geom::area(x.fill->region) == doctest::Approx(geom::area(y.fill->region)));
    CHECK(geom::length(a[std::size_t(i)]->shape) == doctest::Approx(geom::length(b[std::size_t(i)]->shape)));
  }
}

TEST_CASE(".3dm: a table goes out as lines and texts, arrowheads on a curve stay") {
  if (!io::has3dmSupport()) return;
  Document d;
  run(d, "Table 0,0 \"Part|Size\\nSide|600\"");
  run(d, "Line 0,50 100,50");
  run(d, "Arrowhead #2 enter End enter");
  auto e = through(d, tempFile("akriti_table.3dm"));
  int texts = 0, arrows = 0;
  for (auto& [id, o] : e.state().objects) texts += o->annotation && o->annotation->kind == "Text", arrows += o->drafting && o->drafting->arrows;
  CHECK(texts == 4);
  CHECK(arrows == 1);
}

TEST_CASE(".3dm: gradients, dot sizes, and what dimensions and hatches follow") {
  if (!io::has3dmSupport()) return;
  Document d;
  auto r = run(d, "Rectangle 0,0 100,50")[0];
  run(d, "Hatch #1 enter Gradient=Linear Colours=\"#102030 #ff8000 #ffffff\" Repeat=3 Rotation=0 enter");
  run(d, "Hatch #1 enter Pattern=Grid Outline=Yes enter");
  run(d, "Dim 0,0 100,0 50,-15");
  run(d, "Dot TextHeight=20 A1 130,60");
  auto e = through(d, tempFile("akriti_follow.3dm"));
  ObjectPtr shaded, grid, dim, dot, box;
  for (auto& [id, o] : e.state().objects) {
    if (hatching::isHatch(*o)) (o->drafting->fill->gradient ? shaded : grid) = o;
    else if (o->annotation) (o->annotation->kind == "Dot" ? dot : dim) = o;
    else box = o;
  }
  REQUIRE((shaded && grid && dim && dot && box));
  const auto &g = *shaded->drafting->fill->gradient, &was = *d.get(2)->drafting->fill->gradient;
  CHECK(g.kind == HatchGradient::Linear);
  CHECK(g.stops == was.stops);
  CHECK(g.repeat == 3);
  CHECK_FALSE(g.reflect);
  CHECK((g.to - was.to).length() < 1e-6);
  CHECK(grid->drafting->fill->border);
  CHECK(annotation::number(*dot->annotation, "TextHeight") == 20);
  CHECK(dim->annotation->ties.size() == 2);
  run(e, "Scale1D #" + std::to_string(box->id) + " enter 0,0 2 10,0");
  CHECK(e.get(dim->id)->annotation->display == "200");
  CHECK(geom::area(e.get(grid->id)->drafting->fill->region) == doctest::Approx(10000));
  CHECK(e.get(shaded->id)->drafting->fill->gradient->to.x == doctest::Approx(200));
  (void)r;
}

TEST_CASE(".3dm: words that look different and stacked figures, also without " AK_APP_NAME "'s own hints") {
  if (!io::has3dmSupport()) return;
  Document d;
  const std::string words = "plain <b>bold</b> and [[1/2]] <i>lean</i>\nnext <u>line</u>";
  run(d, "Text 0,0 \"plain <b>bold</b> and [[1/2]] <i>lean</i>\\nnext <u>line</u>\"");
  run(d, "Text 0,50 \"all alike\"");
  for (bool bare : {false, true}) {
    if (bare) plain("1");
    auto e = through(d, tempFile("akriti_rich.3dm"));
    plain("");
    auto v = notes(e);
    REQUIRE(v.size() == 2);
    CHECK(v[0]->annotation->text == words);
    CHECK(v[1]->annotation->text == "all alike");
  }
}
