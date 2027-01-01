#include <akriti/draft/db.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/io.hpp>
#include <akriti/onefile.hpp>
#include <akriti/geometry.hpp>
#include <doctest.h>

#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <filesystem>
#include <fstream>

using namespace ak;
using draft::Entity;
using draft::EType;
using draft::MemDb;
using onefile::Side;

namespace {
draft::Id put(MemDb& db, Entity e) {
  db.begin("test");
  const auto id = db.add(std::move(e));
  db.commit();
  return id;
}
void change(MemDb& db, draft::Id id, const Entity& e) {
  db.begin("test");
  db.set(id, e);
  db.commit();
}
ObjectId objectOf(const onefile::Links& l, draft::Id e) {
  for (auto& i : l.items)
    if (i.ent == e) return i.obj;
  return kNoObject;
}
}  // namespace

TEST_CASE("one file: what is drafted is in the model and follows both ways") {
  MemDb db;
  Document doc;
  onefile::Links links;
  const auto line = put(db, draft::makeLine({0, 0}, {10, 0}));
  const auto circle = put(db, draft::makeCircle({5, 5}, 2));
  const auto arc = put(db, draft::makeArc({0, 0}, 3, 0.2, 2.5));
  Entity pl = draft::makePolyline({{0, 0}, {4, 0}, {4, 4}, {0, 4}}, true);
  pl.v[1].bulge = 0.5;
  pl.v[2].bulge = -0.25;
  const auto poly = put(db, pl);
  Entity el;
  el.type = EType::Ellipse, el.v = {{{1, 1}}}, el.major = {3, 1}, el.ratio = 0.4, el.a0 = 0.3, el.a1 = 4;
  const auto ellipse = put(db, el);
  const auto spline = put(db, draft::splineThrough({{0, 0}, {2, 3}, {5, 1}, {8, 4}}));
  auto r = onefile::sync(db, doc, links, Side::Drawing);
  CHECK(r.madeInModel == 6);
  CHECK(doc.objectCount() == 6);
  CHECK(onefile::modelOnly(doc, links).empty());

  // Every one reads back as the entity it came from.
  for (auto id : {line, circle, arc, poly, ellipse, spline}) {
    const Entity& was = *db.get(id);
    const auto back = onefile::entityOf(*doc.get(objectOf(links, id)), 1);
    REQUIRE(back);
    CHECK(back->type == was.type);
    INFO("type " << int(was.type));
    CHECK(back->closed == was.closed);
    const auto a = onefile::shapeOf(was, db.tables(), 1), b = onefile::shapeOf(*back, db.tables(), 1);
    const auto ba = geom::boundingBox(a), bb = geom::boundingBox(b);
    CHECK((ba.min - bb.min).length() < 1e-5);
    CHECK((ba.max - bb.max).length() < 1e-5);
    if (was.type == EType::Polyline) {
      REQUIRE(back->v.size() == was.v.size());
      for (std::size_t i = 0; i < was.v.size(); ++i) {
        CHECK(draft::dist(back->v[i].p, was.v[i].p) < 1e-9);
        CHECK(back->v[i].bulge == doctest::Approx(was.v[i].bulge));
      }
    }
  }

  // Nothing changed: nothing happens.
  r = onefile::sync(db, doc, links, Side::Model);
  CHECK_FALSE(r.model());
  CHECK_FALSE(r.drawing());

  // Moved in the model.
  const ObjectId lineObj = objectOf(links, line);
  {
    Object o = *doc.get(lineObj);
    o.shape = geom::line({0, 5, 0}, {10, 5, 0}).shape;
    o.name = "rail";
    doc.replace(lineObj, o);
  }
  r = onefile::sync(db, doc, links, Side::Model);
  CHECK(r.changedInDrawing == 1);
  CHECK(db.get(line)->p(0).y == doctest::Approx(5));

  // Changed in the drawing: the object keeps what only the model knows.
  Entity moved = *db.get(line);
  moved.v[1].p = {20, 5};
  change(db, line, moved);
  r = onefile::sync(db, doc, links, Side::Drawing);
  CHECK(r.changedInModel == 1);
  CHECK(doc.get(lineObj)->name == "rail");
  CHECK(geom::boundingBox(doc.get(lineObj)->shape).max.x == doctest::Approx(20));

  // Deleted on each side.
  db.begin("erase");
  db.erase(circle);
  db.commit();
  r = onefile::sync(db, doc, links, Side::Drawing);
  CHECK(r.removedInModel == 1);
  CHECK(doc.objectCount() == 5);
  doc.remove(lineObj);
  r = onefile::sync(db, doc, links, Side::Model);
  CHECK(r.removedInDrawing == 1);
  CHECK(db.get(line) == nullptr);

  // Undo on the drafting side brings it back to both.
  CHECK(db.undo());
  r = onefile::sync(db, doc, links, Side::Drawing);
  CHECK(r.madeInModel == 1);
}

TEST_CASE("one file: solids and tilted curves stay in the model, height and units are kept") {
  MemDb db;
  Document doc;
  onefile::Links links;
  draft::Tables t = db.tables();
  t.insunits = "Inches";
  db.setTables(t);
  Entity high = draft::makeLine({0, 0}, {2, 0});
  high.lift = 3;
  db.asGiven = true;
  const auto id = put(db, high);
  db.asGiven = false;
  doc.addShape(geom::line({0, 0, 0}, {0, 10, 10}).shape);
  auto r = onefile::sync(db, doc, links, Side::Drawing);
  CHECK(r.madeInModel == 1);
  CHECK(r.madeInDrawing == 0);
  CHECK(onefile::modelOnly(doc, links).size() == 1);
  const auto box = geom::boundingBox(doc.get(objectOf(links, id))->shape);
  CHECK(box.max.x == doctest::Approx(50.8));
  CHECK(box.max.z == doctest::Approx(76.2));

  const ObjectId flat = doc.addShape(geom::circle(Plane{{25.4, 0, 50.8}, {1, 0, 0}, {0, 1, 0}}, 25.4).shape);
  r = onefile::sync(db, doc, links, Side::Model);
  CHECK(r.madeInDrawing == 1);
  const auto& order = db.orderOf("");
  const Entity& c = *db.get(order.back());
  CHECK(c.type == EType::Circle);
  CHECK(c.radius == doctest::Approx(1));
  CHECK(c.lift == doctest::Approx(2));
  // Tilted out of the flat: it leaves the drawing and stays in the model.
  {
    Object o = *doc.get(flat);
    o.shape = geom::circle(Plane::worldXZ(), 10).shape;
    doc.replace(flat, o);
  }
  r = onefile::sync(db, doc, links, Side::Model);
  CHECK(r.removedInDrawing == 1);
  CHECK(doc.get(flat));
  CHECK(onefile::modelOnly(doc, links).size() == 2);
}

TEST_CASE("one file: text is shown in the model and layers go by name") {
  MemDb db;
  Document doc;
  onefile::Links links;
  draft::Tables t = db.tables();
  draft::LayerDef wood;
  wood.name = "Wood", wood.color = 1;
  t.layers.push_back(wood);
  db.setTables(t);
  Entity text = draft::makeText({0, 0}, "Rack", 5);
  text.props.layer = "Wood";
  const auto id = put(db, text);
  auto r = onefile::sync(db, doc, links, Side::Drawing);
  CHECK(r.madeInModel == 1);
  const ObjectPtr o = doc.get(objectOf(links, id));
  REQUIRE(o);
  CHECK(o->locked);
  const Layer* l = doc.layerByName("Wood");
  REQUIRE(l);
  CHECK(o->layer == l->id);
  CHECK(l->color == Color{255, 0, 0});
  // A layer hidden in the model is off in the drawing.
  Layer off = *l;
  off.visible = false;
  doc.setLayer(off);
  onefile::sync(db, doc, links, Side::Model);
  CHECK_FALSE(db.tables().layer("Wood")->on);
}

TEST_CASE("one file: kept in one .akr with its links") {
  MemDb db;
  Document doc;
  onefile::Links links;
  put(db, draft::makeLine({0, 0}, {10, 0}));
  put(db, draft::makeText({0, 2}, "Rack", 2));
  doc.addShape(geom::line({0, 0, 0}, {0, 10, 10}).shape);
  onefile::sync(db, doc, links, Side::Drawing);
  const std::string akr = io::toAkrString(doc, {{"drawing", draft::writeDrawing(db)}, {"links", onefile::writeLinks(links, db)}});

  Document doc2;
  MemDb db2;
  std::map<std::string, std::string> extras;
  io::fromAkrString(doc2, akr, &extras);
  std::string why;
  REQUIRE(draft::readDrawing(extras["drawing"], db2, why));
  onefile::Links links2;
  onefile::readLinks(links2, extras["links"], db2, doc2);
  CHECK(links2.items.size() == 2);
  const auto r = onefile::sync(db2, doc2, links2, Side::Drawing);
  CHECK_FALSE(r.model());
  CHECK_FALSE(r.drawing());
  CHECK(doc2.objectCount() == 3);
  CHECK(db2.size() == 2);
}

TEST_CASE("one file: the .3dm the 3D side saves keeps everything, for Rhino 7 and for coming back") {
  if (!io::has3dmSupport()) return;
  const auto path = (std::filesystem::temp_directory_path() / "akriti-test-onefile.3dm").string();
  Document doc;
  MemDb db;
  onefile::Links links;
  put(db, draft::makeLine({0, 0}, {10, 0}));
  put(db, draft::makeCircle({5, 5}, 2));
  onefile::sync(db, doc, links, Side::Drawing);
  Object box;
  box.shape = BRepPrimAPI_MakeBox(4.0, 5.0, 6.0).Shape();
  box.hidden = true;
  doc.add(std::move(box));
  const std::size_t count = doc.objectCount();
  const std::string kept = io::toAkrString(doc, {{"drawing", draft::writeDrawing(db)}});
  io::save3dm(doc, path, {{"doc", kept}, {"drawingName", "plan.dwg"}});

  // Rhino 7 reads file version 70 and older: it stands in the first 32 bytes.
  std::ifstream f(path, std::ios::binary);
  char head[32] = {};
  f.read(head, sizeof head);
  CHECK(std::string(head, sizeof head) == "3D Geometry File Format       70");
  f.close();

  auto extras = io::read3dmExtras(path);
  CHECK(extras["drawingName"] == "plan.dwg");
  CHECK(extras["doc"] == kept);
  Document plain;   // what another program sees: every object, the hidden one too
  io::import3dm(plain, path);
  CHECK(plain.objectCount() == count);

  // Saved again by something else, the geometry is what counts.
  io::export3dm(plain, path, {});
  CHECK(io::read3dmExtras(path).empty());
  std::filesystem::remove(path);
}

TEST_CASE("one file: letters are kept once, also after the file is opened again") {
  MemDb db;
  Document doc;
  onefile::Links links;
  const auto a = put(db, draft::makeText({0, 0}, "HH", 5));
  const auto b = put(db, draft::makeText({100, 40}, "H", 5));
  Entity turned = draft::makeText({0, 80}, "H", 5);
  turned.rotation = 0.6;
  const auto c = put(db, turned);
  onefile::sync(db, doc, links, Side::Drawing);
  auto edges = [](const Document& d, ObjectId id) {
    std::vector<TopoDS_Edge> out;
    for (TopExp_Explorer e(d.get(id)->shape, TopAbs_EDGE); e.More(); e.Next()) out.push_back(TopoDS::Edge(e.Current()));
    return out;
  };
  // Every letter stands where the drawing says: its ends moved by exactly the difference of the two places.
  auto check = [&](const Document& d, const onefile::Links& l) {
    const auto first = edges(d, objectOf(l, a)), second = edges(d, objectOf(l, b)), third = edges(d, objectOf(l, c));
    REQUIRE(!second.empty());
    REQUIRE(first.size() == 2 * second.size());
    REQUIRE(third.size() == second.size());
    const double mm = onefile::modelPerUnit(db, d);
    for (std::size_t i = 0; i < second.size(); ++i) {
      CHECK(first[i].IsPartner(second[i]));                  // one letter, twice
      CHECK(first[i + second.size()].IsPartner(second[i]));
      CHECK_FALSE(third[i].IsPartner(second[i]));            // turned is another
      const gp_Pnt p = BRep_Tool::Pnt(TopExp::FirstVertex(first[i])), q = BRep_Tool::Pnt(TopExp::FirstVertex(second[i]));
      CHECK(q.X() - p.X() == doctest::Approx(100 * mm));
      CHECK(q.Y() - p.Y() == doctest::Approx(40 * mm));
    }
  };
  check(doc, links);

  const std::string akr = io::toAkrString(doc, {{"drawing", draft::writeDrawing(db)}, {"links", onefile::writeLinks(links, db)}});
  Document doc2;
  MemDb db2;
  std::map<std::string, std::string> extras;
  io::fromAkrString(doc2, akr, &extras);
  std::string why;
  REQUIRE(draft::readDrawing(extras["drawing"], db2, why));
  onefile::Links links2;
  onefile::readLinks(links2, extras["links"], db2, doc2);
  REQUIRE(links2.items.size() == 3);
  CHECK_FALSE(doc2.canUndo());
  const auto x = edges(doc2, links2.items[0].obj), y = edges(doc2, links2.items[1].obj);
  CHECK(x[0].IsPartner(y[0]));
  const auto r = onefile::sync(db2, doc2, links2, Side::Drawing);
  CHECK_FALSE(r.model());
  CHECK_FALSE(r.drawing());
}

TEST_CASE("a second save writes what changed and reads back the same") {
  Document d;
  for (int i = 0; i < 20; ++i) d.addShape(BRepPrimAPI_MakeBox(gp_Pnt(i * 100.0, 0, 0), 40, 50, 60).Shape());
  const std::string first = io::toAkrString(d);
  CHECK(io::toAkrString(d) == first);
  // One object changes its shape, one only its name, one goes, one comes.
  const auto ids = d.objectIds();
  d.begin("Change");
  Object moved = *d.get(ids[3]);
  moved.shape = BRepPrimAPI_MakeBox(gp_Pnt(0, 900, 0), 10, 10, 10).Shape();
  d.replace(ids[3], moved);
  Object named = *d.get(ids[4]);
  named.name = "renamed";
  d.replace(ids[4], named);
  d.remove(ids[5]);
  d.addShape(BRepPrimAPI_MakeBox(gp_Pnt(0, 1800, 0), 5, 5, 5).Shape());
  d.commit();
  const std::string second = io::toAkrString(d);
  CHECK(second != first);
  Document back;
  io::fromAkrString(back, second);
  REQUIRE(back.objectIds() == d.objectIds());
  for (ObjectId id : d.objectIds()) {
    CHECK(back.get(id)->name == d.get(id)->name);
    const BBox a = geom::boundingBox(back.get(id)->shape), b = geom::boundingBox(d.get(id)->shape);
    CHECK((a.min - b.min).length() < 1e-6);
    CHECK((a.max - b.max).length() < 1e-6);
  }
  CHECK(d.undo());
  CHECK(io::toAkrString(d) == first);
}
