#include <akriti/commands.hpp>
#include <akriti/io.hpp>
#include <akriti/materials.hpp>
#include <akriti/procedural.hpp>

#include <doctest.h>

#include "test_tmp.hpp"

#include <fstream>
#include <set>

using namespace ak;

namespace {
ObjectId run(Document& d, const std::string& line) {
  auto r = CommandSession::runLine(d, line);
  return r.empty() ? kNoObject : r.back();
}
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::string tmp(const std::string& n) { return std::string(AKRITI_TEST_TMP) + "/" + n; }
std::string nameOf(const Document& d, ObjectId id) {
  auto m = materialOf(d, *d.get(id));
  return m ? m->name : "";
}
// The smallest PNG there is: one red pixel.
const unsigned char kPng[] = {0x89, 'P',  'N',  'G',  0x0d, 0x0a, 0x1a, 0x0a, 0,    0,    0,    0x0d, 'I',  'H',  'D',  'R',  0,    0,
                              0,    1,    0,    0,    0,    1,    8,    2,    0,    0,    0,    0x90, 0x77, 0x53, 0xde, 0,    0,    0,
                              0x0c, 'I',  'D',  'A',  'T',  8,    0xd7, 0x63, 0xf8, 0xcf, 0xc0, 0,    0,    3,    1,    1,    0,    0x18,
                              0xdd, 0x8d, 0xb0, 0,    0,    0,    0,    'I',  'E',  'N',  'D',  0xae, 0x42, 0x60, 0x82};
std::string redPng(const std::string& name) {
  std::ofstream f(tmp(name), std::ios::binary);
  f.write(reinterpret_cast<const char*>(kPng), sizeof kPng);
  return tmp(name);
}
}  // namespace

TEST_CASE("the material library is sound") {
  std::set<std::string> names;
  for (auto& m : materialLibrary()) {
    CHECK(names.insert(m.name).second);
    CHECK_FALSE(m.group.empty());
    CHECK(m.opacity > 0);
    CHECK(findMaterial(m.name) == &m);
    CHECK(materialFromText(materialToText(m)) == m);
  }
  CHECK(names.size() > 60);
  REQUIRE(findMaterial("teak"));
  CHECK(findMaterial("teak")->name == "Teak wood");
  REQUIRE(findMaterial("White marble"));
  CHECK(findMaterial("White marble")->slot(TexSlot::Color).pattern == TexturePattern::Marble);
}

TEST_CASE("materials by object, by layer and by face") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100");
  run(d, "AssignMaterial " + ref(a) + " enter White marble");
  CHECK(nameOf(d, a) == "White marble");
  CHECK(nameOf(d, b) == "");
  CHECK(d.state().materials.size() == 1);
  std::string layer = d.layer(d.get(b)->layer)->name;
  run(d, "RenderAssignMaterialToLayer " + layer + " Teak");
  CHECK(nameOf(d, a) == "White marble");  // its own wins
  CHECK(nameOf(d, b) == "Teak wood");
  run(d, "MaterialByLayer " + ref(a) + " enter");
  CHECK(nameOf(d, a) == "Teak wood");
  // One face of its own.
  assignMaterial(d, {faceRef(a, 2)}, ensureMaterial(d, "Brass"));
  auto o = d.get(a);
  CHECK(materialOfFace(d, *o, 2)->name == "Brass");
  CHECK(materialOfFace(d, *o, 1)->name == "Teak wood");
  // It stays on that face when the part is cut elsewhere.
  CHECK(materialUses(d, documentMaterial(d, "Brass")->id) == 1);
  run(d, "RenderAssignMaterialToLayer " + layer + " None");
  CHECK(nameOf(d, b) == "");
  run(d, "Undo");
  CHECK(nameOf(d, b) == "Teak wood");
  {
    auto teak = findMaterial("Teak wood")->base;
    run(d, "SelRenderColor " + std::to_string(teak.r) + "," + std::to_string(teak.g) + "," + std::to_string(teak.b));
    CHECK_FALSE(d.selection().empty());
    for (auto id : d.selection()) CHECK(materialOf(d, *d.get(id))->base == teak);
    CHECK_THROWS(run(d, "SelRenderColor teak"));
  }
  run(d, "SelMaterialName Teak*");
  CHECK(d.selection().size() == 2);
}

TEST_CASE("make, change, merge and delete materials") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  run(d, "NewMaterial Glass Window");
  run(d, "SetMaterial Window Transparency 60%");
  CHECK(documentMaterial(d, "window")->opacity == doctest::Approx(0.4f));
  run(d, "SetMaterial Window Color 10,20,30");
  CHECK(documentMaterial(d, "Window")->base == Color{10, 20, 30});
  run(d, "SetMaterialTexture Window Color Brick 230 75");
  auto& t = documentMaterial(d, "Window")->slot(TexSlot::Color);
  CHECK(t.pattern == TexturePattern::Brick);
  double w, h;
  repeatSize(t, 0, 0, w, h);
  CHECK(w == doctest::Approx(960)); CHECK(h == doctest::Approx(680));  // four by eight bricks with 10 mm joints
  RenderMaterial twin = *documentMaterial(d, "Window");
  twin.id.clear(), twin.name = "Twin";
  auto tid = addMaterial(d, twin);
  assignMaterial(d, {a}, tid);
  CHECK(mergeIdenticalMaterials(d) == 1);
  CHECK(nameOf(d, a) == "Window");
  CHECK_THROWS(run(d, "AssignMaterial " + ref(a) + " enter Nosuchthing"));
  run(d, "DeleteMaterial Window");
  CHECK(nameOf(d, a) == "");
  run(d, "Undo");
  CHECK(nameOf(d, a) == "Window");
}

TEST_CASE("materials, pictures and patterns survive files") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100");
  std::string png = redPng("red one.png");
  run(d, "AssignTexture " + ref(a) + " enter \"" + png + "\" 250");
  auto m = materialOf(d, *d.get(a));
  REQUIRE(m);
  CHECK(m->slot(TexSlot::Color).width == doctest::Approx(250));
  CHECK(picturesUsed(d).size() == 1);
  assignMaterial(d, {faceRef(b, 3)}, ensureMaterial(d, "Oak"));
  io::saveAkr(d, tmp("materials.akr"));
  std::remove(png.c_str());  // the picture travels in the document
  Document e;
  io::loadAkr(e, tmp("materials.akr"));
  CHECK(e.state().materials.size() == d.state().materials.size());
  CHECK(*materialOf(e, *e.get(a)) == *m);
  auto bytes = pictureBytes(e, m->slot(TexSlot::Color).image);
  REQUIRE(bytes);
  CHECK(bytes->size() == sizeof kPng);
  CHECK(materialOfFace(e, *e.get(b), 3)->name == "Oak wood");
  // One material as a file of its own.
  saveMaterialFile(e, *materialOf(e, *e.get(a)), tmp("red.akm"));
  Document f;
  auto r = loadMaterialFile(f, tmp("red.akm"));
  CHECK(r.name == m->name);
  CHECK(pictureBytes(f, r.slot(TexSlot::Color).image));
}

TEST_CASE("documents from before the material table open with their materials") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  Object o = *d.get(a);
  o.userText[kMaterialKey] = "Oak wood";
  d.replace(a, o);
  CHECK(nameOf(d, a) == "Oak wood");
  upgradeOldMaterials(d);
  CHECK(nameOf(d, a) == "Oak wood");
  CHECK_FALSE(d.get(a)->material.empty());
  CHECK_FALSE(d.get(a)->userText.count(kMaterialKey));
}

TEST_CASE("patterns repeat without a line") {
  for (int k = 1; k < int(TexturePattern::Image); ++k) {
    TextureMap2D t;
    t.pattern = TexturePattern(k);
    t.width = 600;
    if (t.pattern == TexturePattern::Tiles) t.joint = 3;
    PatternImage p = makePattern(t, 128);
    REQUIRE(p.rgba.size() == std::size_t(p.width) * p.height * 4 * p.layers);
    if (t.pattern == TexturePattern::Gradient) continue;
    // The step over the edge is like the steps inside.
    auto col = [&](int x0, int x1) {
      double s = 0;
      for (int y = 0; y < p.height; ++y) s += std::abs(int(p.rgba[(y * p.width + x0) * 4]) - int(p.rgba[(y * p.width + x1) * 4]));
      return s;
    };
    double inside = 0;
    for (int x = 0; x + 1 < p.width; ++x) inside = std::max(inside, col(x, x + 1));
    INFO(patternName(t.pattern));
    CHECK(col(p.width - 1, 0) <= inside * 1.05 + 1);
  }
}
