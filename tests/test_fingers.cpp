#include "../app/src/fingers.hpp"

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
