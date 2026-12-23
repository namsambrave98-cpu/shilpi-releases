#include <akriti/document.hpp>
#include <akriti/geometry.hpp>

#include <doctest.h>

#include <map>
#include <set>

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

TEST_CASE("the map of objects works like std::map, and its copies stay as they were") {
  using M = PieceMap<ObjectId, std::shared_ptr<int>>;
  M m;
  std::map<ObjectId, std::shared_ptr<int>> s;
  std::vector<std::pair<M, std::map<ObjectId, std::shared_ptr<int>>>> kept;
  auto same = [](const M& a, const std::map<ObjectId, std::shared_ptr<int>>& b) {
    if (a.size() != b.size() || a.empty() != b.empty()) return false;
    auto i = b.begin();
    for (auto& [id, v] : a)
      if (i == b.end() || i->first != id || i++->second != v) return false;
    return i == b.end();
  };
  unsigned r = 7;
  auto next = [&](unsigned n) { return r = r * 1664525u + 1013904223u, (r >> 8) % n; };
  for (int step = 0; step < 20000; ++step) {
    const ObjectId id = step < 3000 ? ObjectId(step + 1) : ObjectId(next(9000));  // one after the other at first
    if (step > 3000 && next(3) == 0) {
      CHECK(m.erase(id) == s.erase(id));
    } else {
      auto v = std::make_shared<int>(step);
      m.set(id, v), s[id] = v;
    }
    if (step % 1500 == 0) kept.push_back({m, s});
    const ObjectId ask = next(9000);
    REQUIRE((m.get(ask) != nullptr) == (s.count(ask) > 0));
    if (auto i = m.find(ask); i != m.end()) REQUIRE(i->second == s[ask]);
  }
  CHECK(same(m, s));
  for (auto& [a, b] : kept) CHECK(same(a, b));
  // Differences between any two of them.
  for (auto& [a, b] : kept) {
    std::set<ObjectId> found, right;
    m.differences(a, [&](ObjectId id, const std::shared_ptr<int>* x, const std::shared_ptr<int>* y) {
      CHECK((x != nullptr) == (s.count(id) > 0));
      CHECK((y != nullptr) == (b.count(id) > 0));
      found.insert(id);
    });
    for (auto& [id, v] : s) if (!b.count(id) || b[id] != v) right.insert(id);
    for (auto& [id, v] : b) if (!s.count(id)) right.insert(id);
    CHECK(found == right);
  }
  // Changing it while walking over it: the walk goes over what was there.
  std::size_t n = 0;
  const std::size_t was = m.size();
  for (auto& [id, v] : m) ++n, m.erase(id), m.set(id + 100000, v);
  CHECK(n == was);
  CHECK(m.size() == was);
  // Backwards.
  auto i = kept[1].first.end();
  auto j = kept[1].second.end();
  while (j != kept[1].second.begin()) REQUIRE((--i)->first == (--j)->first);
  M none;
  CHECK(none.begin() == none.end());
  CHECK(none.find(3) == none.end());
  CHECK(none.erase(3) == 0);
  m.clear();
  CHECK(m.begin() == m.end());
}

TEST_CASE("the measures of an object are worked out once and follow its shape") {
  Document d;
  auto b = geom::box({0, 0, 0}, {10, 20, 30});
  const ObjectId id = d.addShape(b.shape, b.names);
  CHECK(measure::faces(*d.get(id)) == 6);
  CHECK_FALSE(measure::known(*d.get(id)));
  CHECK(measure::volume(*d.get(id)) == doctest::Approx(6000));
  CHECK(measure::area(*d.get(id)) == doctest::Approx(2200));
  CHECK(measure::known(*d.get(id)));
  CHECK(measure::describe(*d.get(id)) == geom::describe(b.shape));
  // A new name keeps them; a new shape does not.
  Object o = *d.get(id);
  o.name = "block";
  d.replace(id, o);
  CHECK(measure::known(*d.get(id)));
  auto moved = geom::move(b, {5, 0, 0});
  d.replaceShape(id, moved.shape, moved.names);
  CHECK_FALSE(measure::known(*d.get(id)));
  CHECK(measure::box(*d.get(id)).min.x == doctest::Approx(5));
  CHECK(d.boundingBox().max.x == doctest::Approx(15));
  CHECK(d.undo());
  CHECK(d.boundingBox().max.x == doctest::Approx(10));
  CHECK(d.summary() == "1 solid on 1 layer");
  d.remove(id);
  CHECK(d.summary() == "empty on 1 layer");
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
