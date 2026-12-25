// Materials, textures and mappings: nothing is lost, sizes are right in every unit, meshes and blocks take part.
#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/lighting.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/mesh.hpp>
#include <akriti/pictures.hpp>
#include <akriti/procedural.hpp>
#include <akriti/tessellate.hpp>
#include <akriti/units.hpp>

#include <doctest.h>

#ifdef AKRITI_TEST_OPENNURBS
#include "opennurbs_public.h"
#endif

#include "test_tmp.hpp"

#include <cstring>
#include <fstream>
#include <set>

using namespace ak;

namespace {
std::string said;
ObjectId run(Document& d, const std::string& line) {
  said.clear();
  CommandSession s(d, [](const std::string& m) { said += m + "\n"; });
  auto st = s.start(line);
  if (st == CommandSession::Status::Collecting) st = s.finishWithDefaults();
  INFO(line << "\n" << said);
  CHECK(st == CommandSession::Status::Done);
  return d.lastCreated().empty() ? kNoObject : d.lastCreated().back();
}
std::string ref(ObjectId id) { return "#" + std::to_string(id); }
std::string tmp(const std::string& n) { return std::string(AKRITI_TEST_TMP) + "/" + n; }
// A picture whose left half is one colour and whose right half another.
std::string halves(const std::string& name, Color a, Color b, int w = 8, int h = 4) {
  std::vector<std::uint8_t> px;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const Color& c = x < w / 2 ? a : b;
      px.insert(px.end(), {c.r, c.g, c.b, c.a});
    }
  const std::string bytes = pictures::png(w, h, px);
  std::ofstream(tmp(name), std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
  return tmp(name);
}
std::string make(Document& d, const std::string& name, Color c = {200, 40, 40}) {
  RenderMaterial m = newMaterial("Plastic");
  m.name = name, m.base = c;
  return addMaterial(d, m);
}
std::string pictureMaterial(Document& d, const std::string& name, const std::string& file) {
  RenderMaterial m = newMaterial("PBR");
  m.name = name;
  auto& t = m.slot(TexSlot::Color);
  t.pattern = TexturePattern::Image, t.image = keepPicture(d, file), t.projection = TexProjection::Channel, t.realSize = false;
  return addMaterial(d, m);
}
int blockOf(Document& d, ObjectId use) { return d.get(use)->block->block; }
void editMaterial(Document& d, const std::string& id, const std::function<void(RenderMaterial&)>& f) {
  d.editMaterials("Edit", [&](Document::State& s) {
    for (auto& m : s.materials)
      if (m->id == id) {
        RenderMaterial n = *m;
        f(n);
        m = std::make_shared<const RenderMaterial>(n);
      }
  });
}
}  // namespace

TEST_CASE("looks: unused materials are those that nothing uses") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100");
  const auto inBlock = make(d, "In a block"), onLayer = make(d, "On a layer"), ground = make(d, "Ground"), face = make(d, "Face"), one = make(d, "One"), two = make(d, "Two"), idle = make(d, "Idle");
  RenderMaterial pair = newMaterial("Blend");
  pair.name = "Mixed", pair.first = one, pair.second = two;
  const auto mixed = addMaterial(d, pair);
  assignMaterial(d, {a}, inBlock);
  run(d, "Block " + ref(a) + " enter 0,0,0 Part");
  assignMaterial(d, {b}, mixed), assignMaterial(d, {faceRef(b, 2)}, face);
  assignMaterialToLayer(d, d.addLayer("Empty", {}), onLayer);
  auto g = lighting::ground(d);
  g.on = true, g.material = ground;
  lighting::setGround(d, g);
  // The panorama picture is kept with the textures', and stays when materials go.
  auto s = lighting::surroundings(d);
  s.kind = lighting::Surroundings::Picture, s.picture = keepPicture(d, halves("panorama.png", {255, 0, 0}, {0, 0, 255}));
  lighting::setSurroundings(d, s);
  CHECK(deleteUnusedMaterials(d) == 1);
  CHECK_FALSE(documentMaterial(d, idle));
  for (auto& id : {inBlock, onLayer, ground, face, one, two, mixed}) CHECK(documentMaterial(d, id));
  deleteMaterial(d, face);
  CHECK(pictureBytes(d, s.picture));
  CHECK(d.get(b)->faceMaterials.empty());
}

TEST_CASE("looks: deleting and merging reaches the parts of blocks and the ground") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  const auto m1 = make(d, "Same"), m2 = make(d, "Same too");
  assignMaterial(d, {a}, m2);
  const auto use = run(d, "Block " + ref(a) + " enter 0,0,0 Part");
  auto g = lighting::ground(d);
  g.material = m2;
  lighting::setGround(d, g);
  CHECK(mergeIdenticalMaterials(d) == 1);
  auto part = [&] { return blocks::find(d, blockOf(d, use))->objects.front(); };
  CHECK(part()->material == m1);
  CHECK(lighting::ground(d).material == m1);
  deleteMaterial(d, m1);
  CHECK(part()->material.empty());
  CHECK(lighting::ground(d).material.empty());
}

TEST_CASE("looks: a material for the object leaves those of its single faces") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  const auto body = make(d, "Body"), face = make(d, "Face", {10, 200, 10});
  assignMaterial(d, {faceRef(a, 3)}, face);
  run(d, "RenderAssignMaterialToObjects " + ref(a) + " enter Body");
  CHECK(materialOfFace(d, *d.get(a), 3)->name == "Face");
  CHECK(said.find("1 face(s) keep") != std::string::npos);
  run(d, "MaterialByLayer " + ref(a) + " enter");
  CHECK(materialOfFace(d, *d.get(a), 3)->name == "Face");
  assignMaterial(d, {a}, body, OwnFaces::Remove);
  CHECK(materialOfFace(d, *d.get(a), 3)->name == "Body");
}

TEST_CASE("looks: SynchronizeRenderColors changes the colour and nothing else") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100"), c = run(d, "Box 400,0,0 500,100 100");
  RenderMaterial glass = newMaterial("Glass");
  glass.name = "Pane";
  const auto id = addMaterial(d, glass);
  assignMaterial(d, {a, b}, id);
  Object o = *d.get(a);
  o.color = Color{10, 120, 30};
  d.replace(a, o);
  run(d, "SynchronizeRenderColors " + ref(a) + " " + ref(c) + " enter");
  auto m = materialOf(d, *d.get(a));
  REQUIRE(m);
  CHECK(m->type == "Glass");
  CHECK(m->opacity == glass.opacity);
  CHECK(m->base == Color{10, 120, 30});
  CHECK(materialOf(d, *d.get(b))->base == glass.base);   // shared it, and was not asked for
  CHECK(d.get(c)->material.empty());                     // had none: its layer has one now
  REQUIRE(materialOf(d, *d.get(c)));
}

TEST_CASE("looks: another type keeps what fits and says what does not") {
  RenderMaterial m = newMaterial("PBR");
  m.roughness = 0.2f, m.clearcoat = 0.7f, m.base = {1, 2, 3};
  m.slot(TexSlot::Roughness).pattern = TexturePattern::Noise, m.slot(TexSlot::Emission).pattern = TexturePattern::Noise;
  auto lost = changeMaterialType(m, "Paint");
  CHECK(m.roughness == 0.2f);
  CHECK(m.clearcoat == 0.7f);
  CHECK(m.base == Color{1, 2, 3});
  CHECK(m.slot(TexSlot::Roughness).used());
  REQUIRE(lost.size() == 1);
  CHECK(lost[0] == "emission texture");
  CHECK(changeMaterialType(m, "PBR").empty());
}

TEST_CASE("looks: textures are the size they say in files that are not in millimetres") {
  Document d;
  units::change(d, LengthUnit::Metre, false);
  const auto id = ensureMaterial(d, "Oak wood");
  const auto& t = documentMaterial(d, id)->slot(TexSlot::Color);
  double w, h, m[6];
  repeatSize(t, 1024, 1024, w, h);
  textureMatrix(t, w, h, m, units::mm(d));
  CHECK(std::hypot(m[0], m[1]) * 1.2 == doctest::Approx(1));   // 1200 mm of grain is 1.2 m
  // A size typed is in the file's unit.
  run(d, "SetMaterialTexture \"Oak wood\" Color Brick 0.5 0");
  CHECK(documentMaterial(d, id)->slot(TexSlot::Color).width == doctest::Approx(500));
  // Another unit, the same size.
  units::change(d, LengthUnit::Centimetre, true);
  CHECK(documentMaterial(d, id)->slot(TexSlot::Color).width == doctest::Approx(500));
  // Files from before took the numbers as units of the model: what was made to look right still does.
  std::string text = io::toAkrString(d);
  const auto at = text.find("\"textureSizes\"");
  REQUIRE(at != std::string::npos);
  text.replace(at, 14, "\"textureSizez\"");
  Document old;
  io::fromAkrString(old, text);
  CHECK(documentMaterial(old, id)->slot(TexSlot::Color).width == doctest::Approx(5000));
  io::fromAkrString(old, io::toAkrString(d));
  CHECK(documentMaterial(old, id)->slot(TexSlot::Color).width == doctest::Approx(500));
}

TEST_CASE("looks: RefreshAllTextures reads what was painted since") {
  Document d;
  const std::string file = halves("paint.png", {255, 0, 0}, {0, 255, 0});
  const auto id = pictureMaterial(d, "Painted", file);
  const std::string name = documentMaterial(d, id)->slot(TexSlot::Color).image;
  const auto was = *pictureBytes(d, name);
  CHECK(refreshPictures(d).same == 1);
  halves("paint.png", {0, 0, 255}, {0, 255, 0});
  // The way there is kept in the file.
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  run(e, "RefreshAllTextures");
  CHECK(said.find("1 picture(s) had changed") != std::string::npos);
  CHECK(*pictureBytes(e, name) != was);
  run(e, "ReplacePicture " + name + " " + halves("other.png", {9, 9, 9}, {8, 8, 8}));
  CHECK(documentMaterial(e, id)->slot(TexSlot::Color).image == "other.png");
}

TEST_CASE("looks: values typed for roughness and its texture mean what they say") {
  Document d;
  const auto id = make(d, "Dark", {40, 20, 10});
  run(d, "SetMaterial Dark Roughness 25%");
  CHECK(documentMaterial(d, id)->roughness == doctest::Approx(0.25));
  run(d, "SetMaterialTexture Dark Roughness Noise 100 0");
  CHECK(documentMaterial(d, id)->slot(TexSlot::Roughness).a == Color{255, 255, 255});
  CHECK(documentMaterial(d, id)->slot(TexSlot::Roughness).b == Color{0, 0, 0});
}

TEST_CASE("looks: parts of a block take the material of its use") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100");
  make(d, "Red"), make(d, "Fixed", {1, 1, 200});
  run(d, "RenderAssignMaterialToObjects " + ref(b) + " enter Fixed");
  const auto use = run(d, "Block " + ref(a) + " " + ref(b) + " enter 0,0,0 Pair");
  run(d, "RenderAssignMaterialToObjects " + ref(use) + " enter Red");
  CHECK(said.find("MaterialByParent") != std::string::npos);   // nothing would show, and that is said
  // One part by its parent, the other as it was.
  blocks::edit(d, blockOf(d, use), [](BlockDef& q) {
    Object n = *q.objects[0];
    n.material = kMaterialByParent;
    q.objects[0] = std::make_shared<const Object>(n);
  });
  auto shown = blocks::drawn(d, *d.get(use));
  REQUIRE(shown.size() == 2);
  REQUIRE(materialOf(d, *shown[0]));
  CHECK(materialOf(d, *shown[0])->name == "Red");
  CHECK(materialOf(d, *shown[1])->name == "Fixed");
  run(d, "Explode " + ref(use) + " enter");
  std::set<std::string> names;
  for (auto id : d.objectIds()) names.insert(materialOf(d, *d.get(id)) ? materialOf(d, *d.get(id))->name : "-");
  CHECK(names == std::set<std::string>{"Red", "Fixed"});
}

TEST_CASE("looks: a real size on the coordinates a mesh brings") {
  Document d;
  Mesh m = mesh::plane(Plane{}, 300, 200, 3, 2);
  m.uv.clear();
  for (auto& p : m.v) m.uv.push_back({p.x / 300, p.y / 200});
  const auto s = mesh::toShape(m);
  const auto shown = tessellate(s);
  const auto uv = mapping::surfaceCoordinates(s, shown);
  double worst = 0;
  for (std::size_t i = 0; i < shown.positions.size() / 3; ++i) worst = std::max(worst, std::abs(uv.mm[i * 2] - double(uv.uv[i * 2]) * 300) + std::abs(uv.mm[i * 2 + 1] - double(uv.uv[i * 2 + 1]) * 200));
  CHECK(worst < 1e-2);
}

TEST_CASE("looks: a stretched part keeps its unwrapped texture at real size") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  run(d, "Unwrap " + ref(a) + " enter enter AsRigidAsPossible 1");
  const double was = d.get(a)->mapping->channel(1)->layout->mmPerUnit;
  run(d, "Scale1D " + ref(a) + " enter 0,0,0 0,0,100 0,0,200");
  const double now = d.get(a)->mapping->channel(1)->layout->mmPerUnit;
  CHECK(geom::boundingBox(d.get(a)->shape).max.z == doctest::Approx(200));
  CHECK(now == doctest::Approx(was * std::sqrt((4 * 200 * 100 + 2 * 1e4) / 6e4)).epsilon(0.02));
  // The net still covers each face from corner to corner.
  const auto shape = d.get(a)->shape;
  const auto shown = tessellate(shape);
  const auto uv = mapping::coordinates(shape, *d.get(a)->mapping->channel(1), shown);
  std::set<std::pair<int, int>> places;
  for (std::size_t i = 0; i + 1 < uv.size(); i += 2) places.insert({int(uv[i] * 1000), int(uv[i + 1] * 1000)});
  CHECK(places.size() == uv.size() / 2);
}

TEST_CASE("looks: a mapping is fitted again, evened out and renumbered") {
  Document d;
  auto a = run(d, "Box 0,0,0 200,100 50");
  const auto id = pictureMaterial(d, "Wide", halves("wide.png", {1, 1, 1}, {2, 2, 2}));   // 8 x 4
  assignMaterial(d, {a}, id);
  run(d, "ApplyPlanarMapping " + ref(a) + " enter World UV 1");
  auto size = [&](int ch = 1) { return d.get(a)->mapping->channel(ch)->size; };
  run(d, "EditMapping " + ref(a) + " enter 1 EqualSize");
  CHECK(size().y == doctest::Approx(200));
  run(d, "EditMapping " + ref(a) + " enter 1 PictureShape");
  CHECK(size().y == doctest::Approx(100));
  run(d, "EditMapping " + ref(a) + " enter 1 Size 30 20 10");
  run(d, "EditMapping " + ref(a) + " enter 1 Fit");
  CHECK(size().x == doctest::Approx(200));
  run(d, "EditMapping " + ref(a) + " enter 1 Channel 5 0 0");
  CHECK_FALSE(d.get(a)->mapping->channel(1));
  CHECK(size(5).x == doctest::Approx(200));
}

TEST_CASE("looks: every mapping works on meshes too") {
  Document d;
  auto ball = run(d, "MeshSphere 0,0,0 100");
  REQUIRE(mesh::isMesh(d.get(ball)->shape));
  auto type = [&](int ch = 1) { return d.get(ball)->mapping->channel(ch)->type; };
  run(d, "ApplyBoxMapping " + ref(ball) + " enter Object Yes 1");
  CHECK(type() == MappingType::Box);
  run(d, "ApplyCylindricalMapping " + ref(ball) + " enter World Yes 2");
  CHECK(type(2) == MappingType::Cylindrical);
  run(d, "EditMapping " + ref(ball) + " enter 1 Offset 0.25 0 0");
  CHECK(d.get(ball)->mapping->channel(1)->offset.x == doctest::Approx(0.25));
  run(d, "BakeMapping " + ref(ball) + " enter 2");
  CHECK(type(2) == MappingType::Unwrap);
  // What was baked is what was there.
  const auto shape = d.get(ball)->shape;
  const auto shown = tessellate(shape);
  TextureMapping was = *d.get(ball)->mapping->channel(1);
  run(d, "BakeMapping " + ref(ball) + " enter 1");
  const auto x = mapping::coordinates(shape, was, shown), y = mapping::coordinates(shape, *d.get(ball)->mapping->channel(1), shown);
  REQUIRE(x.size() == y.size());
  double worst = 0;
  for (std::size_t i = 0; i < x.size(); ++i) worst = std::max(worst, double(std::abs(x[i] - y[i])));
  CHECK(worst < 1e-5);
}

TEST_CASE("looks: meshes are unwrapped, alone and together") {
  Document d;
  auto box = run(d, "MeshBox 0,0,0 100,60 40"), ball = run(d, "MeshSphere 300,0,0 50");
  run(d, "Unwrap " + ref(box) + " enter enter AsRigidAsPossible 1");
  auto l = d.get(box)->mapping->channel(1)->layout;
  REQUIRE(l);
  CHECK(l->faces.size() == 6);   // one piece a side
  auto q = unwrap::quality(d.get(box)->shape, *l);
  CHECK(q.stretch < 1.001);
  CHECK(q.coverage > 0.3);
  for (auto& f : l->faces)
    for (float v : f.uv) CHECK((v >= 0 && v <= 1));
  run(d, "Unwrap " + ref(box) + " " + ref(ball) + " enter enter AsRigidAsPossible 1 Together");
  auto a = d.get(box)->mapping->channel(1)->layout, b = d.get(ball)->mapping->channel(1)->layout;
  CHECK(a->mmPerUnit == doctest::Approx(b->mmPerUnit));
  CHECK(unwrap::quality(d.get(ball)->shape, *b).stretch < 1.6);
  // No piece of one lies on a piece of the other.
  auto boxes = [](const UvLayout& u) {
    std::vector<std::array<float, 4>> out;
    for (auto& f : u.faces) {
      std::array<float, 4> r{9, 9, -9, -9};
      for (std::size_t i = 0; i + 1 < f.uv.size(); i += 2) r = {std::min(r[0], f.uv[i]), std::min(r[1], f.uv[i + 1]), std::max(r[2], f.uv[i]), std::max(r[3], f.uv[i + 1])};
      out.push_back(r);
    }
    return out;
  };
  bool over = false;
  for (auto& p : boxes(*a))
    for (auto& r : boxes(*b)) over = over || (p[0] < r[2] && r[0] < p[2] && p[1] < r[3] && r[1] < p[3]);
  CHECK_FALSE(over);
  // Both survive the file.
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  CHECK(*e.get(ball)->mapping->channel(1)->layout == *b);
  run(d, "ExtractUVMesh " + ref(ball) + " enter 1 RealSize");
}

TEST_CASE("looks: points of a layout are moved and pinned, and the rest relaxes") {
  Document d;
  auto ball = run(d, "MeshSphere 0,0,0 50");
  run(d, "Unwrap " + ref(ball) + " enter enter Conformal 1");
  UvLayout l = *d.get(ball)->mapping->channel(1)->layout;
  const auto shape = d.get(ball)->shape;
  const auto p = unwrap::points(l);
  CHECK(p.at.size() < 3000);
  const double before = unwrap::quality(shape, l).stretch;
  // Pull one point far away: badly stretched, until it is let go.
  UvLayout pulled = l;
  unwrap::movePoints(pulled, p, {5}, [](float& u, float&) { u += 0.1f; });
  CHECK(unwrap::quality(shape, pulled).stretch > before);
  const int island = p.island[5];
  unwrap::relax(shape, pulled, {}, {island});
  CHECK(unwrap::quality(shape, pulled).stretch < before * 1.3);
  UvLayout held = l;
  std::set<int> pins;
  for (std::size_t k = 0; k < p.at.size() && pins.size() < 2; ++k)
    if (p.island[k] == island) pins.insert(int(k));
  unwrap::relax(shape, held, pins, {island});
  const auto q = unwrap::points(held);
  for (int k : pins) CHECK(std::abs(q.at[std::size_t(k)][0] - p.at[std::size_t(k)][0]) < 1e-5);
  for (std::size_t i = 0; i < l.faces.size(); ++i)
    if (l.faces[i].island != island) CHECK(l.faces[i].uv == held.faces[i].uv);
}

TEST_CASE("looks: a mesh with coordinates can lay its texture on a surface, across a seam too") {
  Document d;
  auto cyl = run(d, "Cylinder 0,0,0 50 200");
  run(d, "Unwrap " + ref(cyl) + " enter enter AsRigidAsPossible 1");
  const auto shape = d.get(cyl)->shape;
  const auto& own = *d.get(cyl)->mapping->channel(1);
  TextureMapping by;
  by.type = MappingType::Custom, by.custom = mapping::asMesh(shape, own);
  const auto shown = tessellate(shape);
  const auto x = mapping::coordinates(shape, own, shown), y = mapping::coordinates(shape, by, shown);
  REQUIRE(x.size() == y.size());
  double worst = 0;
  for (std::size_t i = 0; i < x.size(); ++i) worst = std::max(worst, double(std::abs(x[i] - y[i])));
  CHECK(worst < 0.01);
  // Matched to another shape, the net is held close, not dealt out by number.
  auto bx = run(d, "Box 200,0,0 300,100 100");
  run(d, "MatchMapping " + ref(bx) + " enter " + ref(cyl));
  CHECK(d.get(bx)->mapping->channel(1)->type == MappingType::Custom);
}

TEST_CASE("looks: an unwrap stays with its faces when others come") {
  Document d;
  auto bx = run(d, "Box 0,0,0 100,100 100");
  run(d, "Unwrap " + ref(bx) + " enter enter AsRigidAsPossible 1");
  const auto was = *d.get(bx)->mapping->channel(1)->layout;
  const auto names = d.get(bx)->names.faces;
  auto cut = run(d, "Cylinder 50,50,-10 20 200");
  run(d, "BooleanDifference " + ref(bx) + " enter " + ref(cut) + " enter");
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    if (!o->mapping || !o->mapping->channel(1)) continue;
    const auto& l = *o->mapping->channel(1)->layout;
    REQUIRE(l.faces.size() == o->names.faces.size());
    int kept = 0;
    for (std::size_t i = 0; i < l.faces.size(); ++i)
      for (std::size_t k = 0; k < names.size(); ++k)
        if (o->names.faces[i] == names[k]) {
          CHECK(l.faces[i] == was.faces[k]);
          ++kept;
        }
    CHECK(kept >= 4);
  }
}

TEST_CASE("looks: decals are kept, follow the object and go into files") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  Decal q;
  q.image = keepPicture(d, halves("sign.png", {255, 0, 0}, {0, 0, 255}));
  q.place.type = MappingType::Planar, q.place.frame = Plane{{50, 50, 100}, {1, 0, 0}, {0, 1, 0}}, q.place.size = {40, 20, 20};
  q.transparency = 0.25, q.side = Decal::Forward;
  mapping::addDecal(d, a, q);
  run(d, "Move " + ref(a) + " enter 0,0,0 10,0,0");
  CHECK((*d.get(a)->decals)[0].place.frame.origin.x == doctest::Approx(60));
  const auto u = mapping::evaluate(mapping::decalMapping((*d.get(a)->decals)[0]), {80, 60, 100}, {0, 0, 1});
  CHECK(u.x == doctest::Approx(1));
  CHECK(u.y == doctest::Approx(1));
  dropUnusedPictures(d);
  CHECK(pictureBytes(d, q.image));
  Document e;
  io::fromAkrString(e, io::toAkrString(d));
  REQUIRE(e.get(a)->decals);
  CHECK((*e.get(a)->decals)[0].transparency == 0.25);
  CHECK((*e.get(a)->decals)[0].side == Decal::Forward);
}

TEST_CASE("looks: a material made of two goes into a file whole") {
  Document d;
  RenderMaterial two = newMaterial("DoubleSided");
  two.name = "Card", two.first = make(d, "Front"), two.second = pictureMaterial(d, "Back", halves("back.png", {1, 2, 3}, {4, 5, 6}));
  const auto id = addMaterial(d, two);
  saveMaterialFile(d, *documentMaterial(d, id), tmp("card.akm"));
  Document e;
  auto m = documentMaterial(e, addMaterial(e, loadMaterialFile(e, tmp("card.akm"))));
  REQUIRE(m);
  REQUIRE(documentMaterial(e, m->second));
  CHECK(documentMaterial(e, m->second)->name == "Back");
  CHECK(pictureBytes(e, documentMaterial(e, m->second)->slot(TexSlot::Color).image));
}

TEST_CASE("looks: decal, pair and picture set commands") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), t = run(d, "Cylinder 300,0,0 50 200");
  const auto sign = halves("sign.png", {255, 0, 0}, {0, 0, 255});
  run(d, "ApplyDecal " + ref(a) + " enter " + sign + " Planar 10,10,100 50,10,100 10,30,100 25% Forward");
  REQUIRE(d.get(a)->decals);
  const auto& q = (*d.get(a)->decals)[0];
  CHECK((q.place.size - Vec3{40, 20, 20}).length() < 1e-9);
  CHECK(q.transparency == doctest::Approx(0.25));
  CHECK(q.side == Decal::Forward);
  run(d, "ApplyDecal " + ref(t) + " enter " + sign + " Cylindrical 300,0,50 350,0,50 300,0,150 120");
  const auto m = mapping::decalMapping((*d.get(t)->decals)[0]);
  const double k = 60 * 3.14159265358979 / 180;   // half way round it
  const auto u = mapping::evaluate(m, {300 + 50 * std::cos(k), 50 * std::sin(k), 100}, {std::cos(k), std::sin(k), 0});
  const auto w = mapping::adjust(m, u);
  CHECK(w.x == doctest::Approx(0.5));
  CHECK(w.y == doctest::Approx(0.5));
  run(d, "EditDecal " + ref(a) + " enter 1 Transparency 50%");
  CHECK((*d.get(a)->decals)[0].transparency == doctest::Approx(0.5));
  run(d, "RemoveDecal " + ref(a) + " enter 0");
  CHECK_FALSE(d.get(a)->decals);
  make(d, "Front"), make(d, "Back");
  run(d, "DoubleSidedMaterial Front Back Card");
  CHECK(documentMaterial(d, "Card")->isDoubleSided());
  run(d, "BlendMaterials Front Back 30% Noise Worn");
  CHECK(documentMaterial(d, "Worn")->mix == doctest::Approx(0.3));
  CHECK(documentMaterial(d, "Worn")->slot(TexSlot::Opacity).pattern == TexturePattern::Noise);
  run(d, "SetTextureOption Worn Opacity Gamma 2.2");
  CHECK(documentMaterial(d, "Worn")->slot(TexSlot::Opacity).gamma == doctest::Approx(2.2));
  // A set as they are downloaded.
  const std::string all = halves("Old_Oak_BaseColor_2K.png", {90, 60, 30}, {80, 50, 20}) + "|" + halves("Old_Oak_Roughness_2K.png", {90, 90, 90}, {80, 80, 80}) + "|" + halves("Old_Oak_NormalGL_2K.png", {128, 128, 255}, {128, 128, 255}) + "|" +
                          halves("Old_Oak_AO_2K.png", {90, 90, 90}, {80, 80, 80});
  run(d, "MaterialFromPictures \"" + all + "\" 800");
  auto oak = documentMaterial(d, "Old_Oak");
  REQUIRE(oak);
  CHECK(oak->slot(TexSlot::Color).used());
  CHECK(oak->slot(TexSlot::Color).width == doctest::Approx(800));
  CHECK(oak->slot(TexSlot::Roughness).used());
  CHECK(oak->slot(TexSlot::Bump).normalMap);
  CHECK(said.find("Not used") != std::string::npos);
}

TEST_CASE("looks: more kinds of picture files") {
  auto le = [](std::string& s, std::uint32_t v, int n) { for (int i = 0; i < n; ++i) s += char(v >> (8 * i)); };
  // TIFF: 2 x 1, red and green, plain.
  std::string t = "II";
  le(t, 42, 2), le(t, 8, 4), le(t, 9, 2);
  auto tag = [&](std::uint32_t id, std::uint32_t type, std::uint32_t n, std::uint32_t v) { le(t, id, 2), le(t, type, 2), le(t, n, 4), le(t, v, 4); };
  tag(256, 4, 1, 2), tag(257, 4, 1, 1), tag(258, 3, 3, 122), tag(259, 3, 1, 1), tag(262, 3, 1, 2), tag(273, 4, 1, 128), tag(277, 3, 1, 3), tag(278, 4, 1, 1), tag(279, 4, 1, 6);
  le(t, 0, 4);
  REQUIRE(t.size() == 122);
  le(t, 8, 2), le(t, 8, 2), le(t, 8, 2), t += std::string("\xff\x00\x00\x00\xff\x00", 6);
  auto p = pictures::decode(t);
  REQUIRE(p);
  CHECK(p->width == 2);
  CHECK(p->rgba == std::vector<std::uint8_t>{255, 0, 0, 255, 0, 255, 0, 255});
  // DDS: 1 x 1, blue, green, red, alpha.
  std::string s = "DDS ";
  for (std::uint32_t v : {124u, 0x100fu, 1u, 1u, 4u, 0u, 0u}) le(s, v, 4);
  s += std::string(44, '\0');
  for (std::uint32_t v : {32u, 0x41u, 0u, 32u, 0xff0000u, 0xff00u, 0xffu, 0xff000000u, 0x1000u, 0u, 0u, 0u, 0u}) le(s, v, 4);
  REQUIRE(s.size() == 128);
  s += std::string("\x0a\x14\x1e\x80", 4);
  p = pictures::decode(s);
  REQUIRE(p);
  CHECK(p->rgba == std::vector<std::uint8_t>{30, 20, 10, 128});
  // Radiance: brighter than white stays so.
  std::string h = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n";
  h += std::string("\x80\x40\x20\x82", 4);
  p = pictures::decode(h);
  REQUIRE(p);
  REQUIRE(p->light.size() == 3);
  CHECK(p->light[0] == doctest::Approx(2).epsilon(0.02));
  std::string why;
  CHECK_FALSE(pictures::decode("not a picture", &why));
  CHECK_FALSE(why.empty());
  CHECK_FALSE(pictures::decode(t.substr(0, 100)));   // cut short: said, not read past the end
}

TEST_CASE("looks: the adjustments of a texture") {
  TextureMap2D t;
  std::vector<std::uint8_t> px{255, 255, 255, 255, 100, 50, 25, 255};
  CHECK(pictures::adjustKey(t).empty());
  t.mask = true;
  auto q = px;
  pictures::adjust(t, q);
  CHECK(q[3] == 0);
  CHECK(q[7] == 255);
  t = {}, t.saturation = 0, q = px;
  pictures::adjust(t, q);
  CHECK(q[4] == q[5]);
  t = {}, t.multiply = 0.5, q = px;
  pictures::adjust(t, q);
  CHECK(int(q[4]) == doctest::Approx(50).epsilon(0.05));
  t = {}, t.low = 0.5, q = px;
  pictures::adjust(t, q);
  CHECK(q[6] == 128);
}

#ifdef AKRITI_TEST_OPENNURBS
namespace {
// The file as Rhino would save it: without our own notes, unless `keep`, and with a change made in it.
void through(const std::string& from, const std::string& to, bool keep, const std::function<void(ONX_Model&)>& change = {}) {
  ONX_Model m;
  REQUIRE(m.Read(from.c_str()));
  if (!keep)
    for (auto type : {ON_ModelComponent::Type::RenderMaterial, ON_ModelComponent::Type::TextureMapping}) {
      ONX_ModelComponentIterator it(m, type);
      for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const_cast<ON_ModelComponent*>(c)->SetUserString(L"akriti.material", nullptr);
        const_cast<ON_ModelComponent*>(c)->SetUserString(L"akriti.mapping", nullptr);
      }
    }
  if (change) change(m);
  REQUIRE(m.Write(to.c_str(), 0));
}
template <class F>
void eachMaterial(ONX_Model& m, F&& f) {
  ONX_ModelComponentIterator it(m, ON_ModelComponent::Type::RenderMaterial);
  for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) f(*const_cast<ON_Material*>(ON_Material::Cast(c)));
}
template <class F>
void eachObject(ONX_Model& m, F&& f) {
  ONX_ModelComponentIterator it(m, ON_ModelComponent::Type::ModelGeometry);
  for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) {
    auto* g = const_cast<ON_ModelGeometryComponent*>(ON_ModelGeometryComponent::Cast(c));
    f(*g->ExclusiveAttributes(), g->ExclusiveGeometry());
  }
}
}  // namespace

TEST_CASE("looks: unwrapped parts come back from Rhino with their pictures in place") {
  Document d;
  auto cyl = run(d, "Cylinder 0,0,0 50 200");   // no material at all: its mapping counts all the same
  run(d, "Unwrap " + ref(cyl) + " enter enter AsRigidAsPossible 1");
  io::export3dm(d, tmp("unwrap.3dm"), {});
  Document e;
  io::import3dm(e, tmp("unwrap.3dm"));
  REQUIRE(e.get(e.objectIds()[0])->mapping->channel(1));
  CHECK(e.get(e.objectIds()[0])->mapping->channel(1)->type == MappingType::Unwrap);
  // As Rhino's own would be: only the mesh with the coordinates is there.
  through(tmp("unwrap.3dm"), tmp("unwrap2.3dm"), false);
  Document f;
  io::import3dm(f, tmp("unwrap2.3dm"));
  auto o = f.get(f.objectIds()[0]);
  const TextureMapping* c = o->mapping->channel(1);
  REQUIRE(c);
  CHECK(c->type == MappingType::Custom);
  const auto shown = tessellate(o->shape);
  const auto x = mapping::coordinates(o->shape, *c, shown), y = mapping::coordinates(d.get(cyl)->shape, *d.get(cyl)->mapping->channel(1), tessellate(d.get(cyl)->shape));
  REQUIRE(x.size() == y.size());
  double worst = 0;
  for (std::size_t i = 0; i < x.size(); ++i) worst = std::max(worst, double(std::abs(x[i] - y[i])));
  CHECK(worst < 0.01);
  // Moved in Rhino: the exact form goes along.
  through(tmp("unwrap.3dm"), tmp("unwrap3.3dm"), true, [](ONX_Model& m) {
    eachObject(m, [](ON_3dmObjectAttributes& a, ON_Geometry* g) {
      const ON_Xform by = ON_Xform::TranslationTransformation(ON_3dVector(500, 0, 0));
      g->Transform(by), a.Transform(by);
    });
  });
  Document k;
  io::import3dm(k, tmp("unwrap3.3dm"));
  CHECK(k.get(k.objectIds()[0])->mapping->channel(1)->type == MappingType::Unwrap);
}

TEST_CASE("looks: what was changed in Rhino wins") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100");
  RenderMaterial m = newMaterial("PBR");
  m.name = "Lacquered", m.clearcoat = 0.3f, m.emission = {255, 128, 0}, m.emissionStrength = 4, m.anisotropy = 0.5f, m.subsurface = 0.25f, m.specularTint = 0.75f;
  assignMaterial(d, {a}, addMaterial(d, m));
  run(d, "ApplyBoxMapping " + ref(a) + " enter Object Yes 1");
  io::export3dm(d, tmp("edit.3dm"), {});
  through(tmp("edit.3dm"), tmp("edit2.3dm"), true, [](ONX_Model& x) {
    eachMaterial(x, [](ON_Material& q) { q.PhysicallyBased()->SetClearcoat(0.9); });
    ONX_ModelComponentIterator it(x, ON_ModelComponent::Type::TextureMapping);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent())
      if (auto* t = const_cast<ON_TextureMapping*>(ON_TextureMapping::Cast(c)); t->m_type == ON_TextureMapping::TYPE::box_mapping) t->m_uvw[0][3] = 0.125;
  });
  Document e;
  io::import3dm(e, tmp("edit2.3dm"));
  auto o = e.get(e.objectIds()[0]);
  auto r = materialOf(e, *o);
  REQUIRE(r);
  CHECK(r->clearcoat == doctest::Approx(0.9));
  CHECK(r->anisotropy == doctest::Approx(0.5));
  CHECK(r->subsurface == doctest::Approx(0.25));
  CHECK(r->specularTint == doctest::Approx(0.75));
  CHECK(r->emissionStrength == doctest::Approx(4).epsilon(0.02));
  CHECK(int(r->emission.g) == doctest::Approx(128).epsilon(0.02));
  CHECK(o->mapping->channel(1)->offset.x == doctest::Approx(0.125));
  // Nothing changed: exactly as it was.
  through(tmp("edit.3dm"), tmp("edit3.3dm"), true);
  Document f;
  io::import3dm(f, tmp("edit3.3dm"));
  RenderMaterial k = *materialOf(f, *f.get(f.objectIds()[0]));
  m.id = k.id;
  CHECK(k == m);
}

TEST_CASE("looks: cut-outs, normal maps, sizes and by parent go through .3dm") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100");
  RenderMaterial m = newMaterial("PBR");
  m.name = "Leaf";
  auto& t = m.slot(TexSlot::Color);
  t.pattern = TexturePattern::Image, t.image = keepPicture(d, halves("leaf.png", {0, 200, 0, 0}, {0, 200, 0, 255})), t.useAlpha = true;
  t.projection = TexProjection::Channel, t.realSize = true, t.width = 50, t.mirror = true;
  auto& n = m.slot(TexSlot::Bump);
  n = t, n.useAlpha = false, n.mirror = false, n.normalMap = true, n.image = keepPicture(d, halves("normals.png", {128, 128, 255}, {150, 110, 250}));
  assignMaterial(d, {a}, addMaterial(d, m));
  run(d, "ApplyPlanarMapping " + ref(a) + " enter World UV 1");
  const auto use = run(d, "Block " + ref(b) + " enter 0,0,0 Part");
  run(d, "MaterialByParent " + ref(use) + " enter");
  make(d, "Red");
  run(d, "RenderAssignMaterialToObjects " + ref(use) + " enter Red");
  io::export3dm(d, tmp("cut.3dm"), {});
  through(tmp("cut.3dm"), tmp("cut2.3dm"), false);
  Document e;
  io::import3dm(e, tmp("cut2.3dm"));
  bool leaf = false, block = false;
  for (auto id : e.objectIds()) {
    auto o = e.get(id);
    if (o->block) {
      block = true;
      REQUIRE(materialOf(e, *o));
      CHECK(materialOf(e, *o)->name == "Red");
      CHECK(blocks::find(e, o->block->block)->objects[0]->material == kMaterialByParent);
      auto shown = blocks::drawn(e, *o);
      CHECK(materialOf(e, *shown[0])->name == "Red");
      continue;
    }
    leaf = true;
    auto r = materialOf(e, *o);
    REQUIRE(r);
    CHECK(r->slot(TexSlot::Color).useAlpha);
    CHECK(r->slot(TexSlot::Bump).normalMap);
    // 50 mm on a mapping 100 wide: twice across it. The picture written holds both turns of the mirrored one.
    CHECK(r->slot(TexSlot::Color).repeatU == doctest::Approx(1));
    CHECK(r->slot(TexSlot::Bump).repeatU == doctest::Approx(2));
    int w = 0, h = 0;
    REQUIRE(pictures::size(*pictureBytes(e, r->slot(TexSlot::Color).image), w, h));
    CHECK(w == 16);
  }
  CHECK(leaf);
  CHECK(block);
}

TEST_CASE("looks: Rhino's world textures stay with the world, whatever mapping or turn the part has") {
  Document d;
  auto a = run(d, "Box 0,0,0 300,100 50");
  run(d, "Rotate " + ref(a) + " enter 0,0,0 30");
  RenderMaterial m = newMaterial("PBR");
  m.name = "Checks";
  auto& t = m.slot(TexSlot::Color);
  t.pattern = TexturePattern::Image, t.image = keepPicture(d, halves("checks.png", {0, 0, 0}, {255, 255, 255})), t.width = 100, t.channel = 7;
  assignMaterial(d, {a}, addMaterial(d, m));
  run(d, "ApplyBoxMapping " + ref(a) + " enter Object Yes 1");
  io::export3dm(d, tmp("world.3dm"), {});
  // Rhino's file has no axes of the part's own.
  through(tmp("world.3dm"), tmp("world2.3dm"), false, [](ONX_Model& x) {
    eachObject(x, [](ON_3dmObjectAttributes& q, ON_Geometry*) { q.m_rendering_attributes.DeleteMappingChannel(ON_UniversalRenderEngineId, ON_ObjectRenderingAttributes::OCSMappingChannelId()); });
  });
  Document e;
  io::import3dm(e, tmp("world2.3dm"));
  auto o = e.get(e.objectIds()[0]);
  const auto& q = materialOf(e, *o)->slot(TexSlot::Color);
  CHECK(q.projection == TexProjection::Box);
  CHECK(q.width == doctest::Approx(100));
  CHECK(o->mapping->channel(1));
  CHECK_FALSE(o->mapping->channel(q.channel));   // so nothing but the axes is asked
  CHECK((o->mapping->frame.xAxis - Vec3{1, 0, 0}).length() < 1e-9);
}

TEST_CASE("looks: by layer stays by layer, decals and pairs come back from .3dm") {
  Document d;
  auto a = run(d, "Box 0,0,0 100,100 100"), b = run(d, "Box 200,0,0 300,100 100");
  run(d, "RenderAssignMaterialToLayer " + d.layerPath(d.get(a)->layer) + " \"Red brick\"");
  run(d, "ApplyBoxMapping " + ref(a) + " enter Object Yes 1");
  RenderMaterial two = newMaterial("DoubleSided");
  two.name = "Card", two.first = make(d, "Front"), two.second = make(d, "Back", {0, 0, 200});
  assignMaterial(d, {b}, addMaterial(d, two));
  Decal q;
  q.image = keepPicture(d, halves("sign.png", {255, 0, 0}, {0, 0, 255}));
  q.place.type = MappingType::Planar, q.place.frame = Plane{{250, 50, 100}, {1, 0, 0}, {0, 1, 0}}, q.place.size = {40, 20, 20}, q.transparency = 0.25;
  mapping::addDecal(d, b, q);
  io::export3dm(d, tmp("more.3dm"), {});
  Document e;
  io::import3dm(e, tmp("more.3dm"));
  auto ids = e.objectIds();
  REQUIRE(ids.size() == 2);
  CHECK(e.get(ids[0])->material.empty());
  auto card = materialOf(e, *e.get(ids[1]));
  REQUIRE(card);
  CHECK(card->isDoubleSided());
  REQUIRE(documentMaterial(e, card->second));
  CHECK(documentMaterial(e, card->second)->name == "Back");
  through(tmp("more.3dm"), tmp("more2.3dm"), false);
  Document f;
  io::import3dm(f, tmp("more2.3dm"));
  ids = f.objectIds();
  CHECK(f.get(ids[0])->material.empty());
  auto all = f.get(ids[1])->decals;
  REQUIRE(all);
  REQUIRE(all->size() == 1);
  CHECK((*all)[0].transparency == doctest::Approx(0.25));
  CHECK(((*all)[0].place.frame.origin - q.place.frame.origin).length() < 1e-6);
  CHECK(((*all)[0].place.size - q.place.size).length() < 1e-6);
  CHECK(pictureBytes(f, (*all)[0].image));
}
#endif
