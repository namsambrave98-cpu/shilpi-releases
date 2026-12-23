// Layout pages and details, and that what they print measures right.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <cmath>
#include <fstream>
#include <sstream>

using namespace ak;

namespace {
std::vector<ObjectId> run(Document& d, const std::string& l) { return CommandSession::runLine(d, l); }

struct Extent {
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  void add(const layouts::P2& p) { x0 = std::min(x0, p[0]), y0 = std::min(y0, p[1]), x1 = std::max(x1, p[0]), y1 = std::max(y1, p[1]); }
};
Extent extent(const layouts::Page& p, LayerId layer, layouts::Item::Kind k = layouts::Item::Stroke) {
  Extent e;
  for (auto& g : p.groups)
    for (auto& i : g.items)
      if (i.layer == layer && i.kind == k)
        for (auto& path : i.paths)
          for (auto& q : path) e.add(q);
  return e;
}
double length(const layouts::Page& p, LayerId layer) {
  double l = 0;
  for (auto& g : p.groups)
    for (auto& i : g.items)
      if (i.layer == layer && i.kind == layouts::Item::Stroke)
        for (auto& path : i.paths)
          for (std::size_t k = 1; k < path.size(); ++k) l += std::hypot(path[k][0] - path[k - 1][0], path[k][1] - path[k - 1][1]);
  return l;
}
// A 1000 x 600 x 200 box on "Part", an A3 page with one top detail at 1:10.
struct Sheet {
  Document d;
  LayerId part;
  ObjectId box, detail;
  LayoutId page;
  explicit Sheet(const char* mode = "Hidden") {
    part = layers::create(d, kNoLayer, "Part");
    d.setCurrentLayer(part);
    box = run(d, "Box 0,0,0 1000,600 200")[0];
    d.setCurrentLayer(d.state().layers[0].id);
    run(d, "-Layout Plan A3 Landscape 1 FirstAngle");
    page = d.view().layout;
    detail = layouts::detailsOn(d, page)[0]->id;
    layouts::editDetail(d, detail, "x", [&](DetailView& v) { v.scale = 10, v.display = mode; });
  }
};
}  // namespace

TEST_CASE("A new layout has its size, details and a usual scale") {
  Document d;
  run(d, "Box 0,0,0 1000,600 200");
  run(d, "-Layout Set A3 Landscape 4 ThirdAngle");
  auto& l = d.state().layouts[0];
  CHECK(l.width == 420);
  CHECK(l.height == 297);
  CHECK(layouts::pageSizeName(l.width, l.height) == "A3");
  auto dets = layouts::detailsOn(d, l.id);
  REQUIRE(dets.size() == 4);
  double s = 0;
  for (auto& o : dets)
    if (o->detail->kind != "Perspective") {
      if (s > 0) CHECK(o->detail->scale == s);
      s = o->detail->scale;
    }
  CHECK(s == layouts::niceScale(s));
  CHECK(s * 180 > 1000);
  run(d, "CopyLayout - -");
  CHECK(d.state().layouts.size() == 2);
  CHECK(layouts::detailsOn(d, d.state().layouts[1].id).size() == 4);
  run(d, "DeleteLayout Set");
  CHECK(d.state().layouts.size() == 1);
  CHECK(d.objectCount() == 5);
  d.undo();
  CHECK(d.objectCount() == 9);
  CHECK_THROWS(layouts::rename(d, d.state().layouts[1].id, "Set"));
}

TEST_CASE("A 1:10 detail prints a 1000 mm part 100 mm long") {
  for (const char* mode : {"Wireframe", "Hidden", "Technical"}) {
    CAPTURE(mode);
    Sheet s(mode);
    auto p = layouts::draw(s.d, s.page);
    auto e = extent(p, s.part);
    CHECK(e.x1 - e.x0 == doctest::Approx(100).epsilon(1e-6));
    CHECK(e.y1 - e.y0 == doctest::Approx(60).epsilon(1e-6));
    CHECK((e.x0 + e.x1) / 2 == doctest::Approx(210));
  }
}

TEST_CASE("Points go from the page to the model and back") {
  Sheet s;
  auto o = s.d.get(s.detail);
  Vec3 m = layouts::toModel(*o, 160, 148.5);
  CHECK(m.x == doctest::Approx(0).epsilon(1e-6));
  double x, y;
  REQUIRE(layouts::toPage(*o, {1000, 0, 0}, x, y));
  CHECK(x == doctest::Approx(260));
  for (auto dir : {Vec3{1, 2, -1}, Vec3{0, 0, -1}, Vec3{-1, 0.2, 0.5}}) {
    DetailView v;
    layouts::setDirection(v, dir, {0.3, 1, 0.2}, true);
    auto a = layouts::axesOf(v);
    CHECK((a.dir - dir.normalized()).length() < 1e-9);
    CHECK(std::abs(a.right.dot(Vec3{0.3, 1, 0.2})) < 1e-9);   // the wanted up has no part sideways
  }
}

TEST_CASE("Hidden edges are left out, or dashed in Technical") {
  // From above, the lower box shows only where the upper one does not cover it.
  Document d;
  auto low = layers::create(d, kNoLayer, "Low"), up = layers::create(d, kNoLayer, "Up");
  d.setCurrentLayer(low);
  run(d, "Box 0,0,0 100,100 10");
  run(d, "Line 0,50,-5 200,50,-5");
  d.setCurrentLayer(up);
  run(d, "Box 20,20,50 80,80 10");
  d.setCurrentLayer(d.state().layers[0].id);
  run(d, "-Layout P A4 Landscape 1 FirstAngle");
  auto det = layouts::detailsOn(d, d.view().layout)[0]->id;
  layouts::editDetail(d, det, "x", [](DetailView& v) { v.scale = 1, v.display = "Hidden"; });
  auto p = layouts::draw(d, d.view().layout);
  CHECK(length(p, up) == doctest::Approx(240));
  CHECK(length(p, low) == doctest::Approx(400 + 100).epsilon(0.005));   // its outline, and half of the line below it
  layouts::editDetail(d, det, "x", [](DetailView& v) { v.display = "Technical"; });
  p = layouts::draw(d, d.view().layout);
  bool dashed = false;
  for (auto& g : p.groups)
    for (auto& i : g.items) dashed |= !i.dashes.empty();
  CHECK(dashed);
}

TEST_CASE("Print widths, linetypes and per-detail settings reach the page") {
  Sheet s;
  layers::edit(s.d, "x", {s.part}, [](Layer& l) { l.printWidth = 0.7, l.linetype = "Dashed", l.printColor = Color{10, 20, 30}; });
  auto find = [&] {
    auto p = layouts::draw(s.d, s.page);
    for (auto& g : p.groups)
      for (auto& i : g.items)
        if (i.layer == s.part) return i;
    return layouts::Item{};
  };
  auto i = find();
  CHECK(i.pen.width == doctest::Approx(0.7));
  CHECK(i.dashes == std::vector<double>{5, 5});
  CHECK(i.pen.color == Color{10, 20, 30});
  layers::editOverride(s.d, {s.page, s.detail}, {s.part}, [](LayerOverride& o) { o.printWidth = 0.35, o.printColor = Color{200, 0, 0}; });
  i = find();
  CHECK(i.pen.width == doctest::Approx(0.35));
  CHECK(i.pen.color == Color{200, 0, 0});
  layers::editOverride(s.d, {s.page, s.detail}, {s.part}, [](LayerOverride& o) { o.visible = false; });
  CHECK(find().paths.empty());
  layers::editOverride(s.d, {s.page, s.detail}, {s.part}, [](LayerOverride& o) { o = {}; });
  s.d.setView({s.page, s.detail});
  run(s.d, "HideInDetail #" + std::to_string(s.box) + " enter");
  CHECK(find().paths.empty());
  run(s.d, "ShowInDetail");
  CHECK(!find().paths.empty());
  layers::edit(s.d, "x", {s.part}, [](Layer& l) { l.printWidth = kNoPrint; });
  CHECK(find().paths.empty());
}

TEST_CASE("Sections print with their hatch and a thick outline") {
  Sheet s;
  layers::edit(s.d, "x", {s.part}, [](Layer& l) {
    SectionStyle st;
    st.hatch = "Hatch1", st.boundaryWidthScale = 4;
    l.section = st, l.printWidth = 0.25;
  });
  s.d.setView({});
  run(s.d, "ClippingPlane -100,-100,100 1200,800,100");
  auto p = layouts::draw(s.d, s.page);
  double thick = 0, hatch = 0;
  for (auto& g : p.groups)
    for (auto& i : g.items)
      if (i.layer == s.part && i.kind == layouts::Item::Stroke) {
        double l = 0;
        for (auto& q : i.paths)
          for (std::size_t k = 1; k < q.size(); ++k) l += std::hypot(q[k][0] - q[k - 1][0], q[k][1] - q[k - 1][1]);
        if (i.pen.width > 0.9) thick += l;
        else hatch += l;
      }
  CHECK(thick == doctest::Approx(320));                      // round the 100 x 60 cut
  CHECK(hatch > 100 * 60 / 3.175);                           // lines 3.175 mm apart on paper, whatever the scale
  CHECK(hatch < 100 * 60 / 3.175 * 1.2 + 640);
}

TEST_CASE("Dimensions on a page read model lengths; ChangeSpace keeps things in place") {
  Sheet s;
  auto dim = run(s.d, "Dim 160,118.5 260,118.5 210,100");
  REQUIRE(dim.size() == 1);
  CHECK(s.d.get(dim[0])->space == s.page);
  CHECK(s.d.get(dim[0])->annotation->display.find("1000") != std::string::npos);
  s.d.setView({s.page, s.detail});
  run(s.d, "ChangeSpace #" + std::to_string(s.box) + " enter enter");
  auto o = s.d.get(s.box);
  CHECK(o->space == s.page);
  auto b = geom::boundingBox(o->shape);
  CHECK(b.max.x - b.min.x == doctest::Approx(100).epsilon(1e-6));
  CHECK((b.max.x + b.min.x) / 2 == doctest::Approx(210).epsilon(1e-6));
  CHECK(s.d.view().detail == 0);
  run(s.d, "ChangeSpace #" + std::to_string(s.box) + " enter enter");
  b = geom::boundingBox(s.d.get(s.box)->shape);
  CHECK(s.d.get(s.box)->space == 0);
  CHECK(b.max.x == doctest::Approx(1000).epsilon(1e-6));
  CHECK(b.max.z == doctest::Approx(200).epsilon(1e-6));
}

TEST_CASE("Layouts come across from another file") {
  Sheet s;
  Document e;
  run(e, "-Layout Plan A4 Portrait 0 FirstAngle");
  CHECK(layouts::importFrom(e, s.d, {s.page}) == 1);
  REQUIRE(e.state().layouts.size() == 2);
  CHECK(e.state().layouts[1].name == "Plan 2");
  CHECK(layouts::detailsOn(e, e.state().layouts[1].id).size() == 1);
}

TEST_CASE("The PDF has every page at its exact size") {
  Sheet s;
  run(s.d, "-Layout Small 100x50 Landscape 0 FirstAngle");
  run(s.d, "Text 50,25 \"Size \xC3\x98 12\" 5");
  std::string path = std::string(AKRITI_TEST_TMP) + "/layouts.pdf";
  run(s.d, "-Print " + path + " * PrintColor");
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  std::string pdf = ss.str();
  CHECK(pdf.find("/MediaBox [0 0 1190.5512 841.8898]") != std::string::npos);
  CHECK(pdf.find("/MediaBox [0 0 283.4646 141.7323]") != std::string::npos);
  CHECK(pdf.find("/Count 2") != std::string::npos);
}
