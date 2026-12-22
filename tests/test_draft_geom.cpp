#include <doctest/doctest.h>

#include <akriti/draft/geom2d.hpp>

using namespace ak::draft;
#define NEAR(a, b) CHECK((a) == doctest::Approx(b).epsilon(1e-7).scale(1))
#define AT(p, X, Y) do { P2 q_ = (p); NEAR(q_.x, X); NEAR(q_.y, Y); } while (0)

TEST_CASE("draft: arcs, circles and three points") {
  auto c = circle3({1, 0}, {0, 1}, {-1, 0});
  REQUIRE(c);
  AT(c->p(), 0, 0);
  NEAR(c->radius, 1);
  auto a = arc3({1, 0}, {0, 1}, {-1, 0});
  NEAR(length(*a), kPi);
  auto b = arc3({1, 0}, {0, -1}, {-1, 0});
  AT(pointAt(*b, (b->a0 + b->a1) / 2), 0, -1);
  CHECK(!circle3({0, 0}, {1, 1}, {2, 2}));
}

TEST_CASE("draft: polyline with a bulge, length and area") {
  Entity e = makePolyline({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true);
  NEAR(area(e), 100);
  NEAR(length(e), 40);
  e.v[1].bulge = 1;  // half circle outwards on the right side
  NEAR(area(e), 100 + kPi * 25 / 2);
  AT(pointAt(e, 1.5), 15, 5);
  auto b = bounds(e);
  NEAR(b.hi.x, 15);
  Entity r = reversed(e);
  NEAR(area(r), area(e));
  NEAR(length(r), length(e));
}

TEST_CASE("draft: spline passes its points; area of a round one") {
  std::vector<P2> q{{0, 0}, {3, 4}, {7, 1}, {10, 5}};
  Entity s = splineThrough(q);
  CHECK(s.knots.size() == s.v.size() + 4);
  for (auto p : q) CHECK(distanceTo(s, p) < 0.02);
  for (auto p : q) CHECK(dist(pointAt(s, closest(s, p)), p) < 1e-7);
  std::vector<P2> ring;
  for (int i = 0; i < 24; ++i) ring.push_back(polar({}, i * kPi / 12, 10));
  Entity k = splineThrough(ring, true);
  CHECK(isClosed(k));
  CHECK(area(k) == doctest::Approx(kPi * 100).epsilon(1e-4));
  Entity el;
  el.type = EType::Ellipse;
  el.v = {{{0, 0}}};
  el.major = {5, 0};
  el.ratio = 0.4;
  CHECK(area(el) == doctest::Approx(kPi * 10).epsilon(1e-6));
}

TEST_CASE("draft: intersections, with extensions") {
  auto h = intersect(makeLine({0, 0}, {10, 0}), makeLine({5, -5}, {5, 5}));
  REQUIRE(h.size() == 1);
  AT(h[0].p, 5, 0);
  CHECK(intersect(makeLine({0, 0}, {4, 0}), makeLine({5, -5}, {5, 5})).empty());
  CHECK(intersect(makeLine({0, 0}, {4, 0}), makeLine({5, -5}, {5, 5}), true).size() == 1);
  CHECK(intersect(makeCircle({0, 0}, 5), makeLine({-10, 3}, {10, 3})).size() == 2);
  CHECK(intersect(makeCircle({0, 0}, 5), makeLine({-10, 5}, {10, 5})).size() == 1);
  CHECK(intersect(makeCircle({0, 0}, 5), makeCircle({6, 0}, 5)).size() == 2);
  Entity el;
  el.type = EType::Ellipse;
  el.v = {{{0, 0}}};
  el.major = {5, 0};
  el.ratio = 0.5;
  auto x = intersect(el, makeLine({-10, 1}, {10, 1}));
  REQUIRE(x.size() == 2);
  NEAR(std::fabs(x[0].p.x), 5 * std::sqrt(1 - 1 / 6.25));
}

TEST_CASE("draft: trim") {
  Entity l = makeLine({0, 0}, {10, 0}), c1 = makeLine({3, -1}, {3, 1}), c2 = makeLine({7, -1}, {7, 1});
  auto r = trimAt(l, {5, 0}, {&c1, &c2});
  REQUIRE(r);
  REQUIRE(r->size() == 2);
  AT((*r)[0].p(1), 3, 0);
  AT((*r)[1].p(0), 7, 0);
  auto e = trimAt(l, {9, 0}, {&c1, &c2});
  REQUIRE(e->size() == 1);
  AT((*e)[0].p(1), 7, 0);
  CHECK(!trimAt(l, {5, 0}, {}));
  Entity c = makeCircle({0, 0}, 5), v = makeLine({0, -9}, {0, 9});
  auto k = trimAt(c, {5, 0}, {&v});
  REQUIRE(k->size() == 1);
  CHECK((*k)[0].type == EType::Arc);
  AT(pointAt((*k)[0], ((*k)[0].a0 + (*k)[0].a1) / 2), -5, 0);
  Entity box = makePolyline({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true), cut = makeLine({-1, 5}, {11, 5});
  auto b = trimAt(box, {5, 10}, {&cut});
  REQUIRE(b->size() == 1);
  CHECK(!(*b)[0].closed);
  NEAR(length((*b)[0]), 20);
  auto b2 = trimAt(box, {5, 0}, {&cut});
  NEAR(length((*b2)[0]), 20);
  AT(pointAt((*b2)[0], 1.5), 5, 10);
  Entity s = splineThrough({{0, 0}, {5, 5}, {10, 0}, {15, 5}}), w = makeLine({7, -10}, {7, 10});
  auto t = trimAt(s, {12, 2}, {&w});
  REQUIRE(t->size() == 1);
  double ts = range((*t)[0]).hi;
  NEAR(pointAt((*t)[0], ts).x, 7);
  CHECK(dist(pointAt((*t)[0], ts / 2), pointAt(s, ts / 2)) < 1e-9);
  // a part of a line between edge extensions
  Entity shortCut = makeLine({5, 2}, {5, 4});
  CHECK(!trimAt(l, {8, 0}, {&shortCut}));
  CHECK(trimAt(l, {8, 0}, {&shortCut}, true));
}

TEST_CASE("draft: trim a xline into rays and a closed spline") {
  Entity x;
  x.type = EType::XLine;
  x.v = {{{0, 0}}, {{1, 0}}};
  Entity a = makeLine({2, -1}, {2, 1}), b = makeLine({6, -1}, {6, 1});
  auto r = trimAt(x, {4, 0}, {&a, &b});
  REQUIRE(r->size() == 2);
  CHECK((*r)[0].type == EType::Ray);
  AT((*r)[1].p(0), 6, 0);
  auto m = trimAt(x, {9, 0}, {&a, &b});
  REQUIRE(m->size() == 1);
  std::vector<P2> ring;
  for (int i = 0; i < 12; ++i) ring.push_back(polar({}, i * kPi / 6, 10));
  Entity k = splineThrough(ring, true), v = makeLine({3, -20}, {3, 20});
  auto t = trimAt(k, {-10, 0}, {&v});   // keeps the part through the start point
  REQUIRE(t->size() == 1);
  Range g = range((*t)[0]);
  NEAR(pointAt((*t)[0], g.lo).x, 3);
  NEAR(pointAt((*t)[0], g.hi).x, 3);
  CHECK(distanceTo((*t)[0], {10, 0}) < 0.05);
  CHECK(distanceTo((*t)[0], {-10, 0}) > 5);
}

TEST_CASE("draft: extend") {
  Entity l = makeLine({0, 0}, {4, 0}), w = makeLine({9, -5}, {9, 5});
  auto r = extendTo(l, {3.9, 0}, {&w});
  REQUIRE(r);
  AT(r->p(1), 9, 0);
  CHECK(!extendTo(l, {0.1, 0}, {&w}));
  Entity a = makeArc({0, 0}, 5, 0, kPi / 2), v = makeLine({-3, 0}, {-3, 9});
  auto k = extendTo(a, {0, 5}, {&v});
  REQUIRE(k);
  AT(pointAt(*k, k->a1), -3, 4);
  Entity p = makePolyline({{0, 0}, {4, 0}, {4, 4}}, false), h = makeLine({0, 9}, {9, 9});
  auto q = extendTo(p, {4, 4}, {&h});
  AT(q->v[2].p, 4, 9);
}

TEST_CASE("draft: offset") {
  auto l = offset(makeLine({0, 0}, {10, 0}), 2, {5, 5});
  AT(l[0].p(0), 0, 2);
  CHECK(offset(makeCircle({0, 0}, 5), 2, {9, 0})[0].radius == 7);
  CHECK(offset(makeCircle({0, 0}, 5), 2, {1, 0})[0].radius == 3);
  CHECK(offset(makeCircle({0, 0}, 5), 6, {1, 0}).empty());
  Entity b = makePolyline({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true);
  auto in = offset(b, 2, {5, 5}), out = offset(b, 2, {15, 5});
  REQUIRE(in.size() == 1);
  NEAR(area(in[0]), 36);
  NEAR(area(out[0]), 196);
  CHECK(offset(b, 6, {5, 5}).empty());
  auto corner = offset(b, 1, {12, 12});
  NEAR(area(corner[0]), 144);
  // An L: the concave corner stays sharp, a short leg disappears.
  Entity z = makePolyline({{0, 0}, {10, 0}, {10, 1}, {20, 1}}, false);
  auto zo = offset(z, 3, {0, 5});
  REQUIRE(zo.size() == 1);
  CHECK(bounds(zo[0]).hi.y == doctest::Approx(4));
  Entity e;
  e.type = EType::Ellipse;
  e.v = {{{0, 0}}};
  e.major = {10, 0};
  e.ratio = 0.5;
  auto eo = offset(e, 1, {20, 0});
  REQUIRE(eo.size() == 1);
  CHECK(bounds(eo[0]).hi.x == doctest::Approx(11).epsilon(1e-3));
}

TEST_CASE("draft: fillet") {
  auto r = fillet(makeLine({0, 0}, {10, 0}), {8, 0}, makeLine({10, 0}, {10, 10}), {10, 2}, 2, true);
  REQUIRE(r);
  AT(r->first.p(1), 8, 0);
  AT(r->second.p(0), 10, 2);
  AT(r->arc->p(), 8, 2);
  NEAR(length(*r->arc), kPi);
  // Picking right next to the corner keeps the same side.
  auto n = fillet(makeLine({0, 0}, {10, 0}), {9.9, 0}, makeLine({10, 0}, {10, 10}), {10, 0.1}, 2, true);
  AT(n->first.p(0), 0, 0);
  AT(n->first.p(1), 8, 0);
  AT(n->second.p(1), 10, 10);
  auto z = fillet(makeLine({0, 0}, {7, 0}), {5, 0}, makeLine({10, 3}, {10, 10}), {10, 5}, 0, true);
  REQUIRE(z);
  AT(z->first.p(1), 10, 0);
  AT(z->second.p(0), 10, 0);
  CHECK(!z->arc);
  // Crossing lines: the picked halves stay.
  auto x = fillet(makeLine({-10, 0}, {10, 0}), {-5, 0}, makeLine({0, -10}, {0, 10}), {0, 5}, 1, true);
  AT(x->first.p(0), -10, 0);
  AT(x->first.p(1), -1, 0);
  AT(x->second.p(0), 0, 1);
  AT(x->second.p(1), 0, 10);
  auto p = fillet(makeLine({0, 0}, {10, 0}), {9, 0}, makeLine({0, 4}, {8, 4}), {7, 4}, 1, true);
  REQUIRE(p);
  NEAR(p->arc->radius, 2);
  AT(p->second.p(1), 10, 4);
  AT(pointAt(*p->arc, (p->arc->a0 + p->arc->a1) / 2), 12, 2);
  auto a = fillet(makeLine({0, 0}, {10, 0}), {2, 0}, makeCircle({20, 0}, 5), {16, 3}, 3, true);
  REQUIRE(a);
  NEAR(dist(a->arc->p(), {20, 0}), 8);
}

TEST_CASE("draft: chamfer, polyline corners, explode and join") {
  auto r = chamfer(makeLine({0, 0}, {10, 0}), {5, 0}, makeLine({10, 0}, {10, 10}), {10, 5}, 2, 3, true);
  AT(r->arc->p(0), 8, 0);
  AT(r->arc->p(1), 10, 3);
  Entity b = makePolyline({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true);
  int n = 0;
  Entity f = filletPolyline(b, 2, &n);
  CHECK(n == 4);
  NEAR(area(f), 100 - (4 - kPi) * 4);
  auto parts = explode(f);
  CHECK(parts.size() == 8);
  std::vector<int> used;
  auto j = join(parts, 1e-6, &used);
  REQUIRE(j.size() == 1);
  CHECK(j[0].closed);
  NEAR(area(j[0]), area(f));
  auto one = join({makeLine({0, 0}, {1, 0}), makeLine({3, 0}, {5, 0})}, 1e-6);
  REQUIRE(one.size() == 1);
  NEAR(length(one[0]), 5);
}

TEST_CASE("draft: stretch, select and transform") {
  Entity b = makePolyline({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true);
  std::vector<P2> w{{8, -1}, {11, -1}, {11, 11}, {8, 11}};
  CHECK(crossed(b, w));
  CHECK(!windowed(b, w));
  CHECK(stretch(b, {w}, {5, 0}));
  NEAR(area(b), 150);
  CHECK(windowed(b, {{-1, -1}, {16, -1}, {16, 11}, {-1, 11}}));
  CHECK(!crossed(makeCircle({0, 0}, 10), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}));
  CHECK(fenced(b, {{5, 5}, {5, 20}}));
  Entity a = makeArc({0, 0}, 5, 0, kPi / 2);
  transform(a, Xform::mirror({0, 0}, {0, 1}));
  AT(pointAt(a, a.a0), 0, 5);
  AT(pointAt(a, a.a1), -5, 0);
  Entity c = makeCircle({1, 1}, 2);
  transform(c, Xform::scale({0, 0}, 2, 1));
  CHECK(c.type == EType::Ellipse);
  NEAR(c.major.len(), 4);
  NEAR(c.ratio, 0.5);
  AT(c.p(), 2, 1);
  Entity t = makeText({5, 0}, "ab", 2);
  transform(t, Xform::mirror({0, 0}, {0, 1}));
  NEAR(std::cos(t.rotation), 1);
}

TEST_CASE("draft: snaps and grips") {
  std::vector<SnapPoint> s;
  staticSnaps(makePolyline({{0, 0}, {9, 0}, {0, 9}}, true), SnapGeoCenter, s);
  REQUIRE(s.size() == 1);
  AT(s[0].p, 3, 3);
  s.clear();
  relativeSnaps(makeCircle({0, 0}, 3), SnapTangent, {0, 3}, P2{5, 0}, s);
  REQUIRE(s.size() == 2);
  NEAR((s[0].p - P2{5, 0}).dot(s[0].p), 0);
  s.clear();
  relativeSnaps(makeLine({0, 0}, {10, 0}), SnapPerpendicular, {4, 0}, P2{4, 7}, s);
  AT(s[0].p, 4, 0);
  Entity l = makeLine({0, 0}, {10, 0});
  moveGrip(l, 2, {5, 5});
  AT(l.p(0), 0, 5);
  Entity b = makePolyline({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true);
  moveGrip(b, 4, {5, -2});
  NEAR(area(b), 120);
}
