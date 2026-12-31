// Flat regions with holes: take shapes away from an outline and cut what is left into
// triangles. This is all the parts engine needs to draw a web or a flange with its
// notches and bolt holes straight from the numbers, without building an exact solid.
#pragma once

#include <array>
#include <vector>

namespace ak::parts {

struct P2 {
  double x = 0, y = 0;
  bool operator==(const P2&) const = default;
};
using Loop = std::vector<P2>;  // closed; no repeated last point

// One connected piece: an outer loop anticlockwise, its holes clockwise.
struct Piece {
  Loop outer;
  std::vector<Loop> holes;
  std::vector<int> round;  // for each hole: 1 when it is a drilled hole (drawn smooth)
};

double area(const Loop& l);  // positive when anticlockwise
bool inside(const Loop& l, const P2& p);
Loop circle(P2 centre, double radius, int sides);
// A slot: two half circles `length` apart (end to end = length + 2 * radius) along `angle` radians.
Loop slot(P2 centre, double radius, double length, double angle, int sides);
// Keeps the side of the line where a*x + b*y <= c.
Loop clipHalfPlane(const Loop& l, double a, double b, double c);

// `subject` minus all of `cutters` (notches and cuts) and `holes` (drilled, kept apart so that
// the many that touch nothing are placed without a boolean).
std::vector<Piece> subtract(const Loop& subject, const std::vector<Loop>& cutters, const std::vector<Loop>& holes);

struct Triangles {
  std::vector<P2> points;
  std::vector<std::array<int, 3>> tris;   // anticlockwise
  std::vector<std::vector<int>> loops;    // the boundary loops, as indices into points: outer first
};
Triangles triangulate(const Piece& piece);

}  // namespace ak::parts
