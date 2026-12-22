#include <akriti/document.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

using namespace ak;

TEST_CASE("objects are added, replaced and removed with undo") {
  Document d;
  auto b = geom::box({0, 0, 0}, {10, 20, 30});
  ObjectId id = d.addShape(b.shape, b.names);
  CHECK(d.objectCount() == 1);
  CHECK(d.get(id)->kind() == GeomKind::Solid);
  CHECK(d.canUndo());

  auto moved = geom::move(b, {5, 0, 0});
  d.replaceShape(id, moved.shape, moved.names);
  CHECK(geom::boundingBox(d.get(id)->shape).min.x == doctest::Approx(5));

  CHECK(d.undo());
  CHECK(geom::boundingBox(d.get(id)->shape).min.x == doctest::Approx(0));
  CHECK(d.redo());
  CHECK(geom::boundingBox(d.get(id)->shape).min.x == doctest::Approx(5));

  d.remove(id);
  CHECK(d.objectCount() == 0);
  d.undo();
  CHECK(d.objectCount() == 1);
}

TEST_CASE("a transaction is one undo step and rollback restores state") {
  Document d;
  {
    Transaction tx(d, "Two boxes");
    d.addShape(geom::box({0, 0, 0}, {1, 1, 1}).shape);
    d.addShape(geom::box({2, 0, 0}, {3, 1, 1}).shape);
  }
  CHECK(d.objectCount() == 2);
  CHECK(d.undoLabel() == "Two boxes");
  d.undo();
  CHECK(d.objectCount() == 0);

  d.begin("Will fail");
  d.addShape(geom::box({0, 0, 0}, {1, 1, 1}).shape);
  d.rollback();
  CHECK(d.objectCount() == 0);
}

TEST_CASE("layers and display colour") {
  Document d;
  LayerId red = d.addLayer("Cut", Color{255, 0, 0});
  d.setCurrentLayer(red);
  ObjectId id = d.addShape(geom::box({0, 0, 0}, {1, 1, 1}).shape);
  CHECK(d.get(id)->layer == red);
  CHECK(d.displayColor(*d.get(id)) == Color{255, 0, 0});
  Layer l = *d.layer(red);
  l.visible = false;
  d.setLayer(l);
  CHECK_FALSE(d.isVisible(*d.get(id)));
  CHECK(d.summary().find("1 solid") != std::string::npos);
}

TEST_CASE("snapshots share geometry instead of copying it") {
  Document d;
  ObjectId id = d.addShape(geom::sphere({0, 0, 0}, 5).shape);
  auto before = d.get(id);
  d.addShape(geom::sphere({20, 0, 0}, 5).shape);
  // The first object is the very same immutable record after an unrelated change.
  CHECK(d.get(id).get() == before.get());
}
