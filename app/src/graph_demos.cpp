// A node graph that shows data trees at work: a twisted surface lofted through rotated lines,
// divided into a grid of points with one branch per row, and curves run both ways.
#include "app.hpp"

namespace ak::app {

void App::loadTreeDemoGraph() {
  graph_.fromJson("");
  auto zs = graph_.addNode("Series", 0, 0);
  graph_.node(zs)->label = "Heights";
  graph_.setParam(zs, 1, 150.0);  // step
  graph_.setParam(zs, 2, 5.0);    // count
  auto angles = graph_.addNode("Series", 0, 140);
  graph_.node(angles)->label = "Twist";
  graph_.setParam(angles, 1, 22.5);
  graph_.setParam(angles, 2, 5.0);
  auto a = graph_.addNode("Point", 230, -40);
  graph_.setParam(a, 0, -300.0);
  graph_.connect(zs, 0, a, 2);
  auto b = graph_.addNode("Point", 230, 70);
  graph_.setParam(b, 0, 300.0);
  graph_.connect(zs, 0, b, 2);
  auto rect = graph_.addNode("Line", 460, 0);
  graph_.connect(a, 0, rect, 0);
  graph_.connect(b, 0, rect, 1);
  graph_.node(rect)->bake = false;
  auto rot = graph_.addNode("Rotate", 690, 40);
  graph_.connect(rect, 0, rot, 0);
  graph_.connect(angles, 0, rot, 2);
  graph_.node(rot)->bake = false;
  auto loft = graph_.addNode("Loft", 920, 40);
  graph_.connect(rot, 0, loft, 0);
  auto div = graph_.addNode("Divide Surface", 1150, 40);
  graph_.setParam(div, 1, 12.0);
  graph_.setParam(div, 2, 6.0);
  graph_.connect(loft, 0, div, 0);
  graph_.node(div)->bake = false;
  // One curve per branch (row), then Flip Matrix and curves the other way.
  auto rows = graph_.addNode("Interpolate", 1380, 0);
  graph_.connect(div, 0, rows, 0);
  auto flip = graph_.addNode("Flip Matrix", 1380, 120);
  graph_.connect(div, 0, flip, 0);
  graph_.node(flip)->bake = false;
  auto cols = graph_.addNode("Interpolate", 1610, 120);
  graph_.connect(flip, 0, cols, 0);
  graph_.node(loft)->bake = false;
  showNodes_ = true;
}

}  // namespace ak::app
