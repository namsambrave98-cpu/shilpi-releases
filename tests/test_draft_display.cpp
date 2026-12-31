#include <doctest.h>

#include <akriti/draft/display.hpp>
#include <akriti/draft/geom2d.hpp>

using namespace ak::draft;

TEST_CASE("draft display: filled pieces cover letters, holes and turned shapes exactly") {
  auto area = [](const std::vector<std::array<P2, 4>>& q) {
    double a = 0;
    for (auto& p : q) for (int i = 0; i < 4; ++i) a += p[i].cross(p[(i + 1) % 4]) / 2;
    return a;
  };
  std::vector<P2> big{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, hole{{3, 3}, {5, 2}, {7, 5}, {4, 8}};
  Entity h = makePolyline(hole, true);
  CHECK(area(fillPieces({big}, false)) == doctest::Approx(100));
  CHECK(fillPieces({big}, false).size() == 1);
  CHECK(area(fillPieces({big, hole}, false)) == doctest::Approx(100 - ak::draft::area(h)));
  CHECK(area(fillPieces({big, hole}, true)) == doctest::Approx(100));  // same turn: letters overlap
  auto c = flatten(makeCircle({0, 0}, 5), 0.001);
  c.pop_back();
  CHECK(area(fillPieces({c}, false)) == doctest::Approx(25 * kPi).epsilon(0.001));
}

TEST_CASE("draft display: dashes start and end with a line, and add up") {
  double on = 0;
  int n = 0;
  P2 first{-1, 0}, last{-1, 0};
  dashed({{0, 0}, {60, 0}, {60, 41}}, {10, -5}, 1, 0.1, [&](P2 a, P2 b) { on += dist(a, b); if (!n++) first = a; last = b; });
  CHECK(first.x == 0);
  CHECK(last.y == doctest::Approx(41));
  CHECK(on == doctest::Approx(101 - 5 * 6));
  n = 0;
  dashed({{0, 0}, {60, 0}}, {10, -5}, 0.001, 0.1, [&](P2, P2) { ++n; });
  CHECK(n == 1);  // too fine to see: a full line
}

TEST_CASE("draft text: plain words from formatted text, wrapping and justification") {
  CHECK(plainText("{\\fArial|b1|i0;Hall}\\P12\\S1#2; %%c20 %%p1", true) == "Hall\n12 1/2 \xC3\x98" "20 \xC2\xB1" "1");
  CHECK(plainText("90%%d \\U+20B9", false) == "90\xC2\xB0 \xE2\x82\xB9");
  CHECK(plainText(rawText("a\\b {c}\nd", true), true) == "a\\b {c}\nd");
  Tables t;
  t.textStyles[0].font = "txt.shx";
  Entity m;
  m.type = EType::MText;
  m.v = {{{0, 0}}};
  m.height = 1;
  m.text = "one two three four five";
  CHECK(layoutText(m, t).lines.size() == 1);
  m.boxWidth = 8;
  auto l = layoutText(m, t);
  CHECK(l.lines.size() > 1);
  for (auto& k : l.lines) CHECK(k.w <= 8 + 1);
  m.boxWidth = 0;
  m.attach = 5;
  auto b = boundsIn(m, t);
  CHECK(b.center().x == doctest::Approx(0).scale(1).epsilon(1e-6));
  for (int c = 33; c < 127; ++c) CHECK_MESSAGE(&strokeFont().strokes(char32_t(c), 1) != &strokeFont().strokes(0x25A1, 1), char(c));
  std::vector<Piece> out;
  DisplayOptions o;
  o.pixel = 0.05;
  display(m, t, o, out);
  CHECK(out.size() > 50);
}

TEST_CASE("draft drawing in memory: undo holds only what changed, spaces keep apart") {
  MemDb d;
  Id a = d.add(makeLine({0, 0}, {1, 0}));
  d.begin("one");
  Id b = d.add(makeLine({0, 1}, {1, 1}));
  d.set(a, makeLine({0, 0}, {2, 0}));
  d.commit();
  d.begin("two");
  d.erase(a);
  CHECK(d.order().size() == 1);
  d.commit();
  d.begin("nothing");
  d.commit();
  CHECK(d.undoLabel() == "two");
  CHECK(d.undo());
  CHECK(d.order() == std::vector<Id>{a, b});
  CHECK(d.undo());
  CHECK(d.get(a)->p(1).x == 1);
  CHECK(!d.get(b));
  CHECK(!d.undo());
  CHECK(d.redo());
  CHECK(d.redo());
  CHECK(d.order() == std::vector<Id>{b});
  d.begin("bad");
  d.erase(b);
  d.add(makeCircle({0, 0}, 1));
  d.rollback();
  CHECK(d.order() == std::vector<Id>{b});
  d.space = "Layout1";
  Id p = d.add(makeCircle({0, 0}, 1));
  CHECK(d.order() == std::vector<Id>{p});
  d.space = "";
  CHECK(d.order() == std::vector<Id>{b});
}

TEST_CASE("drafting screen: only what changed in the list of pieces is sent again") {
  using ak::draft::Span;
  using Runs = std::vector<std::pair<std::size_t, std::size_t>>;
  const std::vector<Span> was = {{1, 1, 0, 3}, {2, 1, 3, 2}, {3, 1, 5, 4}, {4, 1, 9, 0}, {5, 1, 9, 1}};
  CHECK(changedRuns(was, was).empty());
  CHECK(changedRuns({}, was) == Runs{{0, 10}});
  auto now = was;
  now[1].rev = 2;                                                    // one changed, as long as before
  CHECK(changedRuns(was, now) == Runs{{3, 2}});
  now = was;
  now.push_back({6, 1, 10, 5});                                      // a new one at the end
  CHECK(changedRuns(was, now) == Runs{{10, 5}});
  now = {{1, 1, 0, 3}, {3, 1, 3, 4}, {4, 1, 7, 0}, {5, 1, 7, 1}};    // one gone: all after it moved
  CHECK(changedRuns(was, now) == Runs{{3, 5}});
  now = was;
  now.erase(now.begin() + 3);                                        // gone, but it drew nothing
  CHECK(changedRuns(was, now).empty());
}
