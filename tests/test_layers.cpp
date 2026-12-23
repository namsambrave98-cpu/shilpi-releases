// Layers as a tree with everything they carry, linetypes, section styles and layer states,
// and all of it through .akr and .3dm.
#include <akriti/materials.hpp>
#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/sections.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <cmath>

using namespace ak;

namespace {
std::string tmp(const std::string& n) { return std::string(AKRITI_TEST_TMP) + "/" + n; }
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }
LayerId id(const Document& d, const std::string& path) {
  for (auto& l : d.state().layers)
    if (d.layerPath(l.id) == path) return l.id;
  FAIL("no layer " << path);
  return kNoLayer;
}
const Layer& at(const Document& d, const std::string& path) { return *d.layer(id(d, path)); }

// A document that uses every layer setting, a page and two details.
Document full() {
  Document d;
  auto walls = layers::create(d, kNoLayer, "Walls", Color{200, 60, 40});
  auto glass = layers::create(d, walls, "Glass", Color{60, 120, 220});
  auto steel = layers::create(d, kNoLayer, "Steel", Color{90, 90, 90});
  layers::create(d, kNoLayer, "Glass", Color{1, 2, 3});   // the same name at another level
  d.editState("types", [](Document::State& s) {
    s.linetypes.push_back({"Long break", {12, 3, 0, 3}});
    s.linetypeScale = 2.5;
    s.defaultPrintWidth = 0.18;
  });
  layers::edit(d, "set", {steel}, [](Layer& l) {
    l.linetype = "Center", l.printColor = Color{10, 20, 30}, l.printWidth = 0.7;
    l.material = "Brushed steel", l.newDetailOn = false, l.expanded = false;
    SectionStyle s;
    s.hatch = "Steel", s.hatchScale = 1.5, s.hatchAngle = 30, s.hatchColor = Color{255, 0, 0};
    s.background = SectionStyle::Background::Color, s.backgroundColor = Color{250, 240, 200};
    s.boundaryWidthScale = 2, s.boundaryLinetype = "Dashed", s.fillOpen = true;
    l.section = s;
  });
  layers::edit(d, "set", {glass}, [](Layer& l) { l.linetype = "Long break", l.printWidth = kNoPrint, l.modelOn = false; });
  d.setCurrentLayer(steel);
  auto a = run(d, "Box 0,0,0 100,60 40")[0];
  d.setCurrentLayer(walls);
  auto b = run(d, "Box 200,0,0 300,60 40")[0];
  Object o = *d.get(b);
  o.plot.linetype = "Hidden", o.plot.linetypeScale = 2, o.plot.printColor = Color{0, 0, 200}, o.plot.printWidth = 0.5;
  o.plot.sectionByPlane = true;
  d.replace(b, o);
  auto c = run(d, "ClippingPlane -50,-50,20 400,100,20")[0];
  layers::saveState(d, "Everything on");
  layouts::NewLayout w;
  w.name = "Sheet A", w.details = 2;
  auto page = layouts::create(d, w);
  auto dets = layouts::detailsOn(d, page);
  layouts::editDetail(d, dets[0]->id, "e", [&](DetailView& v) {
    v.scale = 5, v.locked = true, v.display = "Hidden", v.title = "Plan", v.target = {120, 30, 0};
    v.hidden.insert(a);
    v.clipping = std::set<ObjectId>{};
    v.layers[walls].color = Color{0, 0, 0};
    v.layers[steel].visible = false;
  });
  layouts::editDetail(d, dets[1]->id, "e", [&](DetailView& v) { layouts::setDirection(v, {1, 1, -1}, {0, 0, 1}, true), v.scale = 20; });
  layers::editOverride(d, {page, 0}, {walls}, [](LayerOverride& x) { x.printWidth = 1.0, x.printColor = Color{9, 9, 9}; });
  layers::setVisible(d, {steel}, true);
  (void)c;
  return d;
}
void checkSame(const Document& a, const Document& b, bool through3dm) {
  for (auto& l : a.state().layers) {
    std::string path = a.layerPath(l.id);
    CAPTURE(path);
    const Layer& m = at(b, path);
    CHECK(m.color == l.color);
    CHECK(m.visible == l.visible);
    CHECK(m.locked == l.locked);
    CHECK(m.expanded == l.expanded);
    CHECK(m.linetype == l.linetype);
    CHECK(m.printColor == l.printColor);
    CHECK(m.printWidth == doctest::Approx(l.printWidth));
    auto look = [](const Document& d, const std::string& m) { auto k = documentMaterial(d, m); return k ? k->name : m; };
    CHECK(look(b, m.material) == look(a, l.material));
    CHECK(m.modelOn == l.modelOn);
    CHECK(m.newDetailOn == l.newDetailOn);
    REQUIRE(bool(m.section) == bool(l.section));
    if (l.section) {
      CHECK(m.section->hatch == l.section->hatch);
      CHECK(m.section->hatchScale == doctest::Approx(l.section->hatchScale));
      CHECK(m.section->hatchAngle == doctest::Approx(l.section->hatchAngle));
      CHECK(m.section->hatchColor == l.section->hatchColor);
      CHECK(m.section->background == l.section->background);
      CHECK(m.section->backgroundColor == l.section->backgroundColor);
      CHECK(m.section->boundaryLinetype == l.section->boundaryLinetype);
      CHECK(m.section->boundaryWidthScale == doctest::Approx(l.section->boundaryWidthScale));
      CHECK(m.section->fillOpen == l.section->fillOpen);
    }
  }
  CHECK(b.layerPath(b.state().currentLayer) == a.layerPath(a.state().currentLayer));
  CHECK(b.linetype("Long break")->dashes == std::vector<double>{12, 3, 0, 3});
  CHECK(b.state().linetypeScale == doctest::Approx(2.5));
  CHECK(b.state().defaultPrintWidth == doctest::Approx(0.18));
  REQUIRE(b.state().layerStates.size() == 1);
  CHECK(b.state().layerStates[0].name == "Everything on");
  CHECK(b.objectCount() == a.objectCount());

  REQUIRE(b.state().layouts.size() == 1);
  const Layout &pa = a.state().layouts[0], &pb = b.state().layouts[0];
  CHECK(pb.name == pa.name);
  CHECK(pb.width == doctest::Approx(pa.width));
  LayerId wb = id(b, "Walls"), sb = id(b, "Steel");
  REQUIRE(pb.layers.count(wb) == 1);
  CHECK(*pb.layers.at(wb).printWidth == doctest::Approx(1));
  CHECK(*pb.layers.at(wb).printColor == Color{9, 9, 9});
  auto da = layouts::detailsOn(a, pa.id), db = layouts::detailsOn(b, pb.id);
  REQUIRE(db.size() == 2);
  for (int i = 0; i < 2; ++i) {
    CAPTURE(i);
    const DetailView &x = *da[i]->detail, &y = *db[i]->detail;
    auto fa = layouts::frameOf(*da[i]), fb = layouts::frameOf(*db[i]);
    CHECK(fb.x0 == doctest::Approx(fa.x0));
    CHECK(fb.y1 == doctest::Approx(fa.y1));
    CHECK(y.scale == doctest::Approx(x.scale));
    CHECK(y.isParallel() == x.isParallel());
    CHECK(y.locked == x.locked);
    CHECK(y.title == x.title);
    CHECK(y.display == x.display);
    // The same model point lands on the same place of the page.
    double ux, uy, vx, vy;
    layouts::toPage(*da[i], {100, 60, 40}, ux, uy);
    layouts::toPage(*db[i], {100, 60, 40}, vx, vy);
    CHECK(vx == doctest::Approx(ux).epsilon(1e-6));
    CHECK(vy == doctest::Approx(uy).epsilon(1e-6));
  }
  const DetailView& plan = *db[0]->detail;
  CHECK(plan.hidden.size() == 1);
  REQUIRE(plan.clipping.has_value());
  CHECK(plan.clipping->empty());
  CHECK(!plan.layers.at(sb).visible.value());
  CHECK(plan.layers.at(wb).color == Color{0, 0, 0});
  CHECK(!db[1]->detail->clipping);
  CHECK(clip::active(b).size() == 1);
  CHECK(clip::active(b)[0].normal.z == doctest::Approx(clip::active(a)[0].normal.z));
  CHECK(clip::active(b)[0].origin.z == doctest::Approx(20));
  CHECK(clip::active(b, 4, {pb.id, db[0]->id}).empty());
  int marked = 0;
  for (auto& [oid, o] : b.state().objects)
    if (o->plot.sectionByPlane) {
      ++marked;
      CHECK(o->plot.linetype == "Hidden");
      CHECK(o->plot.linetypeScale == doctest::Approx(2));
      CHECK(o->plot.printColor == Color{0, 0, 200});
      CHECK(*o->plot.printWidth == doctest::Approx(0.5));
    }
  CHECK(marked == 1);
  (void)through3dm;
}
}  // namespace

TEST_CASE("Sublayers follow the layers above them") {
  Document d;
  auto a = layers::create(d, kNoLayer, "A"), b = layers::create(d, a, "B"), c = layers::create(d, b, "C");
  CHECK(d.layerPath(c) == "A::B::C");
  layers::setVisible(d, {a}, false);
  CHECK(!d.layerVisible(c));
  CHECK(d.layer(c)->visible);        // its own switch stays
  layers::setVisible(d, {a}, true);
  CHECK(d.layerVisible(c));
  layers::setLocked(d, {b}, true);
  CHECK(d.layerLocked(c));
  CHECK(!d.layerLocked(a));
  CHECK_THROWS(layers::move(d, {a}, c));   // not under itself
  layers::move(d, {c}, kNoLayer);
  CHECK(d.layerPath(c) == "C");
  CHECK(!d.layerLocked(c));
  d.undo();
  CHECK(d.layerPath(c) == "A::B::C");
  CHECK_THROWS(layers::rename(d, a, ""));
  auto a2 = layers::create(d, kNoLayer, "A2");
  CHECK_THROWS(layers::rename(d, a2, "A"));
}

TEST_CASE("Deleting layers takes what is on them; the current one stays") {
  Document d;
  auto a = layers::create(d, kNoLayer, "A"), b = layers::create(d, a, "B");
  d.setCurrentLayer(b);
  run(d, "Box 0,0,0 10,10 10");
  CHECK_THROWS(layers::remove(d, {a}));   // the current layer is below it
  CHECK_THROWS(layers::setVisible(d, {b}, false));
  d.setCurrentLayer(d.state().layers[0].id);
  layers::remove(d, {a});
  CHECK(d.objectCount() == 0);
  CHECK(!d.layer(b));
  d.undo();
  CHECK(d.objectCount() == 1);
  CHECK(d.layer(b));
}

TEST_CASE("Layer states bring settings back") {
  Document d;
  auto a = layers::create(d, kNoLayer, "A", Color{1, 1, 1});
  layers::saveState(d, "before");
  layers::edit(d, "x", {a}, [](Layer& l) { l.color = Color{200, 0, 0}, l.printWidth = 1, l.visible = false; });
  layers::Restore only;
  only.color = false;
  layers::restoreState(d, "before", only);
  CHECK(d.layer(a)->color == Color{200, 0, 0});
  CHECK(d.layer(a)->printWidth == 0);
  CHECK(d.layer(a)->visible);
  layers::restoreState(d, "before");
  CHECK(d.layer(a)->color == Color{1, 1, 1});
}

TEST_CASE("Dashes measure right along a line") {
  auto pieces = dashPath({{0, 0, 0}, {20, 0, 0}, {20, 20, 0}}, {5, 3}, 1);
  REQUIRE(pieces.size() == 5);
  double on = 0;
  for (auto& p : pieces)
    for (std::size_t i = 1; i < p.size(); ++i) on += (p[i] - p[i - 1]).length();
  CHECK(on == doctest::Approx(25));
  CHECK(pieces[2].size() == 3);      // the third dash turns the corner: 16 to 21
  CHECK(parseDashes("5,2,0,2") == std::vector<double>{5, 2, 0, 2});
  CHECK_THROWS(parseDashes("5,-x"));
  CHECK(parsePrintWidth("no print") == kNoPrint);
  CHECK(parsePrintWidth("0.35") == 0.35);
}

TEST_CASE("Section cuts give the region and hatch lines inside it") {
  Document d;
  run(d, "Box 0,0,0 100,60 40");
  run(d, "ClippingPlane -50,-50,20 200,200,20");
  auto cuts = sections::cuts(d, {});
  REQUIRE(cuts.size() == 1);
  CHECK(geom::area(cuts[0].region) == doctest::Approx(6000));
  auto loops = sections::loops(cuts[0].region, cuts[0].frame, 0.01);
  HatchPattern h{"t", false, {{0, 0, 0, 0, 10, {}}}};
  double len = 0;
  auto lines = sections::hatchLines(loops, h, 1, 0);
  for (auto& l : lines) len += std::hypot(l[2] - l[0], l[3] - l[1]);
  CHECK(lines.size() >= 5);
  CHECK(len == doctest::Approx(lines.size() * 100.0));
}

TEST_CASE("Every layer, page and detail setting comes back from .akr") {
  Document d = full(), e;
  io::saveAkr(d, tmp("layers.akr"));
  io::loadAkr(e, tmp("layers.akr"));
  checkSame(d, e, false);
}

TEST_CASE("Every layer, page and detail setting comes back from .3dm") {
  if (!io::has3dmSupport()) return;
  Document d = full(), e;
  io::exportFile(d, tmp("layers.3dm"));
  io::import3dm(e, tmp("layers.3dm"));
  checkSame(d, e, true);
}
