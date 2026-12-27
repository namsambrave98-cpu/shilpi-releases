// The icons: small pictures made on the processor, once for each size and theme, and kept in the texture that
// holds the letters. An icon then costs one rectangle to draw, however fine its drawing is.
//
// There are six styles to choose from. Five are drawn from one set of paths (icon_paths.cpp) in the hand of the Sketch
// screen: one even line with round ends, small rings for the points a user gives. The sixth, Shapes, has
//   models   (icon_models.cpp): real geometry seen by one camera under one light, for what makes or changes a shape;
//   letters  (icon_letters.cpp): a drafting sheet with fine lines, square grips and slim arrowheads, for the rest.
// Tools without a newer drawing use the older line drawings of icons3d.cpp and draft/icons.cpp in the pen of the style.
// Colours mean the same in all of them: grey is what is there, blue is what the tool makes, red is what it takes away.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ak::app::art {

struct V3 { double x = 0, y = 0, z = 0; };
struct Rgb3 { double r = 0, g = 0, b = 0; };

enum class Tone { Old, New, Cut };
enum class Line { Pick, Edge, NewEdge, Accent, Cut };

struct Palette {
  Rgb3 old[3], made[3], cut3[3];               // dark, middle, light
  Rgb3 edge, newEdge, pick, accent, cut, back; // outlines; the curves and points a user gives; behind a grip
  Rgb3 paleInk, paleNew, paleCut;              // the tint of a closed shape in a letter drawing
  bool dark = false;
  Rgb3 line(Line k) const;
  Rgb3 shade(Tone t, double s) const;          // 0 dark .. 1 light
};
const Palette& palette(bool dark);

using Surface = std::function<V3(double, double)>;
using Curve = std::function<V3(double)>;
using Band = std::function<Rgb3(double u, double v, double shade, const Palette&)>;

struct SurfaceLook {
  Tone t = Tone::New;
  int nu = 10, nv = 6;                         // facets
  const char* edges = "0123";                  // which borders are drawn: v=0, u=1, v=1, u=0
  int iu = 0, iv = 0;                          // lines on it, that many cells each way
  bool dash = false;
  double see = 1;                              // 0 lets all behind it through
  Band band;                                   // own colours
};

// What stands in the drawing, in the order it is painted.
class Model {
 public:
  Model& surf(Surface f, SurfaceLook k = {});
  Model& curve(Curve f, Line k = Line::Pick, double w = 1, bool dash = false, int n = 24);
  Model& path(std::vector<V3> p, Line k = Line::Pick, double w = 1, bool dash = false);
  Model& points(std::vector<V3> p, Line k = Line::Pick);
  Model& arrow(V3 a, V3 b, Line k = Line::Accent, double w = 1, bool both = false);
  Model& bow(Curve f, Line k = Line::Accent, double w = 1, bool both = false);   // a curved arrow
  Model& tube(Curve f, double width, Tone t = Tone::New, int n = 28);            // a round bar along a curve
  Model& mark(char what, Line k = Line::Accent);                                 // + - x in the top right corner
  Model& letters(std::string s);                                                 // a letter drawing on top
  Model& fit(double x0, double y0, double x1, double y1);                        // in this part of the 24 by 24 sheet
  Model& reach(std::vector<V3> p);                                               // counts for the size, is not drawn

  struct Item {
    enum Kind { Surf, Path, Points, Arrow, Bow, Tube, Mark, Letters } kind;
    Surface f{};
    SurfaceLook look{};
    std::vector<V3> p{};
    Line line = Line::Pick;
    double w = 1;
    bool dash = false, both = false;
    char what = 0;
    std::string text{};
  };
  std::vector<Item> items;
  std::vector<V3> extra;
  double box[4] = {0, 0, 24, 24};
};

V3 project(V3 p);                              // across, down, away
constexpr double kAz = 0.52359877559829887, kEl = 0.6108652381981;

enum class Style { Line, Colour, Soft, Shade, Solid, Shapes };
constexpr int kStyles = 6;
const char* styleName(Style s);
const char* styleTip(Style s);

const std::function<Model()>* model(const std::string& name);   // icon_models.cpp
const char* letters(const std::string& name);                   // icon_letters.cpp
const char* paths(const std::string& name);                     // icon_paths.cpp
std::string draftDrawing(const std::string& name);              // the drawing that a Draft icon uses: "PLINE" has "Polyline"

struct Ask {
  std::string name;
  int px = 24;
  bool dark = false;
  Style style = Style::Shade;
  std::uint32_t accent = 0;                    // 0xRRGGBB in place of the blue; 0 keeps it
  const char* old = nullptr;                   // a drawing in the letters of draft/icons.cpp, where there is no newer one
};
bool drawn(const std::string& name);
std::vector<std::uint32_t> picture(const Ask& a);               // RGBA, px by px; empty without a drawing

}  // namespace ak::app::art
