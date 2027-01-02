// Drawing on paper: panels of lines, text and dimensions in mm, placed on a sheet with tables and
// a title block.
#pragma once

#include <akriti/layouts.hpp>

#include <string>
#include <vector>

namespace ak::steel::sheet {

enum Layer : int { kSeen = 1, kHidden, kDim, kText, kFrame, kAxis };
const char* layerName(int layer);

constexpr double kTextH = 2.5;
double textWidth(const std::string& s, double height = kTextH);

struct Point {
  double x = 0, y = 0;
};

// A piece of a sheet in its own mm, with the box it covers.
struct Panel {
  std::vector<layouts::Item> items;
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  bool empty() const { return x1 < x0; }
  double width() const { return empty() ? 0 : x1 - x0; }
  double height() const { return empty() ? 0 : y1 - y0; }
  void cover(double x, double y);
  void line(Point a, Point b, int layer);
  void poly(const std::vector<Point>& pts, int layer, bool closed = false);
  void circle(Point c, double r, int layer);
  void text(Point at, const std::string& s, int layer = kText, double height = kTextH, double angle = 0, int align = 0, bool bold = false);
  void arrow(Point tip, Point from, int layer = kDim);
  // A leader from `tip` to a note whose first line's baseline starts at `at`.
  void leader(Point tip, Point at, const std::string& note);
  // Weld symbol at the end of a leader: fillet triangle with its size, a ring for all round, a flag for site.
  void weld(Point tip, Point at, const std::string& size, int type, int other, bool around, bool site);
  // Dimension chains. `values` are what is written between consecutive places.
  void dimAcross(const std::vector<double>& xs, const std::vector<double>& values, double from, double at);
  void dimUp(const std::vector<double>& ys, const std::vector<double>& values, double from, double at);
  // Where a note of this size goes (the start of its baseline) so that its leader leaves the
  // view by the shortest way and neither runs over another note, leader or size.
  Point place(Point tip, double width, double below, double above, double viewWidth, double viewHeight);
  // The same, for a note that may point at any one of several places: the tip it chose is written back.
  Point placeAny(const std::vector<Point>& tips, Point& tip, double width, double below, double above, double viewWidth, double viewHeight);
  int crossed = 0;                     // notes that found no clean place
  void add(const Panel& other, double dx, double dy);
};

// A table with a heading row; its top left corner at 0, 0.
Panel table(const std::string& title, const std::vector<std::string>& columns, const std::vector<std::vector<std::string>>& rows);

struct TitleBlock {
  std::string project, title, name, mark, scale, size, revision, date, client;
};
// The sheet: border and title block, and the panels already placed in sheet mm.
layouts::Page page(double width, double height, const TitleBlock& block, const Panel& content);

}  // namespace ak::steel::sheet
