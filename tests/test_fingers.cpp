#include "../app/src/fingers.hpp"
#include "../app/src/pen_pressure.hpp"

#include <doctest.h>

#include <string>
#include <vector>

using ak::app::Fingers;

TEST_CASE("fingers: one drags, a tap clicks, a long press is the other button, two slide and zoom") {
  std::vector<std::string> got;
  Fingers f;
  int wheel = 0;
  f.move = [&](int, int) {};
  f.button = [&](Fingers::Button b, bool down, int x, int y) { got.push_back(std::string(b == Fingers::Button::Left ? "L" : b == Fingers::Button::Right ? "R" : "M") + (down ? "+" : "-") + std::to_string(x) + "," + std::to_string(y)); };
  f.wheel = [&](int s) { wheel += s; };
  using V = std::vector<std::string>;

  f.down(1, 100, 100, 0), f.drag(1, 103, 101), f.up(1, 103, 101, 0.1);
  CHECK(got == V{"L+100,100", "L-100,100"});
  got.clear();
  f.down(1, 100, 100, 1), f.up(1, 101, 100, 2);
  CHECK(got == V{"R+100,100", "R-100,100"});
  got.clear();
  // A drag starts where the finger came down, not where it was first seen to move.
  f.down(1, 100, 100, 3), f.drag(1, 120, 130), f.drag(1, 200, 200), f.up(1, 210, 205, 4);
  CHECK(got == V{"L+100,100", "L-210,205"});
  got.clear();
  // Two fingers sliding together: no click and no box is left behind.
  f.down(1, 100, 100, 5), f.down(2, 200, 100, 5.05);
  f.drag(1, 140, 100), f.drag(2, 240, 100), f.up(1, 140, 100, 6), f.drag(2, 300, 100), f.up(2, 300, 100, 6.1);
  REQUIRE(got.size() == 2);
  CHECK(got[0] == "M+150,100");
  CHECK(got[1].substr(0, 2) == "M-");
  got.clear();
  wheel = 0;
  // Apart: closer.
  f.down(1, 100, 100, 7), f.down(2, 200, 100, 7);
  f.drag(1, 50, 100), f.drag(2, 250, 100), f.up(1, 50, 100, 8), f.up(2, 250, 100, 8);
  CHECK(wheel > 600);
  CHECK(wheel < 1000);
  got.clear();
  // Every button that went down comes up, also when the system takes the fingers away.
  f.down(1, 0, 0, 9), f.drag(1, 50, 50), f.cancel(1);
  CHECK(got.size() == 2);
  f.down(1, 0, 0, 10), f.up(1, 0, 0, 10.1);
  CHECK(got.size() == 4);
}

TEST_CASE("pen: pressure becomes strength, evenly along a stroke, and a mouse beside a tablet is a mouse") {
  using namespace ak::app;
  for (float soft : {0.0f, 50.0f, 100.0f}) {
    CHECK(penStrength(1, soft) == doctest::Approx(1));
    CHECK(penStrength(0, soft) == doctest::Approx(0.02));
    for (float p = 0.1f; p < 1; p += 0.1f) CHECK(penStrength(p, soft) > penStrength(p - 0.1f, soft));
  }
  CHECK(penStrength(0.3f, 100) > penStrength(0.3f, 50));
  CHECK(penStrength(0.3f, 50) > penStrength(0.3f, 0));

  // Four stamps due in one frame while the press goes from 0.2 to 0.6: even steps, not one jump.
  PenStroke k;
  k.begin(0.2f);
  k.read(0.6f);
  CHECK(k.step(1.0f / 4) == doctest::Approx(0.3));
  CHECK(k.step(1.0f / 3) == doctest::Approx(0.4));
  CHECK(k.step(1.0f / 2) == doctest::Approx(0.5));
  CHECK(k.step(1) == doctest::Approx(0.6));
  k.read(0.1f);
  CHECK(k.most == doctest::Approx(0.6));

  TabletPen t;
  t.press(1000);
  CHECK(!t.stroke);                  // nothing heard of a pen
  t.packet(0, false, true, 2000);    // it hovers
  t.press(2010);
  CHECK(t.stroke);
  t.packet(0.4f, false, true, 2020);
  CHECK(t.pressure == doctest::Approx(0.4));
  t.press(9000);                     // it lies on the tablet while the mouse is used
  CHECK(!t.stroke);
  t.packet(0.4f, true, false, 9100);
  CHECK(t.pressure == 0);
  t.press(9110);
  CHECK(!t.stroke);
}
