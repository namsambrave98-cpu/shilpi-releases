// Akriti drafting: 2D entities as a draughtsman (and DWG) thinks of them.
//
// A line, an arc or a polyline keeps its own definition here (end points,
// bulges, widths, text, style names) so editing, grips and DWG files stay
// exact. The kernel shape used by the 3D personas is derived from it.
// This folder uses no geometry kernel, window system or GPU header.
#pragma once

#include <akriti/draft/sparse.hpp>

#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ak::draft {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTol = 1e-9;

struct P2 {
  double x = 0, y = 0;
  P2 operator+(P2 o) const { return {x + o.x, y + o.y}; }
  P2 operator-(P2 o) const { return {x - o.x, y - o.y}; }
  P2 operator*(double s) const { return {x * s, y * s}; }
  P2 operator/(double s) const { return {x / s, y / s}; }
  P2 operator-() const { return {-x, -y}; }
  bool operator==(const P2&) const = default;
  double dot(P2 o) const { return x * o.x + y * o.y; }
  double cross(P2 o) const { return x * o.y - y * o.x; }
  double len() const { return std::hypot(x, y); }
  P2 unit() const { double l = len(); return l > 0 ? *this / l : P2{}; }
  P2 perp() const { return {-y, x}; }  // 90 degrees anticlockwise
  double angle() const { return std::atan2(y, x); }
};
inline double dist(P2 a, P2 b) { return (a - b).len(); }
inline P2 polar(P2 o, double ang, double d) { return {o.x + d * std::cos(ang), o.y + d * std::sin(ang)}; }
// Angle into [0, 2 pi).
inline double norm2pi(double a) {
  a = std::fmod(a, 2 * kPi);
  if (a < 0) a += 2 * kPi;
  return a >= 2 * kPi - 1e-12 ? 0.0 : a;
}

struct Box2 {
  P2 lo{1e300, 1e300}, hi{-1e300, -1e300};
  bool valid() const { return lo.x <= hi.x; }
  void add(P2 p) {
    lo = {std::fmin(lo.x, p.x), std::fmin(lo.y, p.y)};
    hi = {std::fmax(hi.x, p.x), std::fmax(hi.y, p.y)};
  }
  void add(const Box2& b) { if (b.valid()) { add(b.lo); add(b.hi); } }
  bool contains(P2 p) const { return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y; }
  bool contains(const Box2& b) const { return b.valid() && contains(b.lo) && contains(b.hi); }
  bool overlaps(const Box2& b) const { return valid() && b.valid() && lo.x <= b.hi.x && b.lo.x <= hi.x && lo.y <= b.hi.y && b.lo.y <= hi.y; }
  Box2 grown(double d) const { return {{lo.x - d, lo.y - d}, {hi.x + d, hi.y + d}}; }
  P2 center() const { return (lo + hi) * 0.5; }
};

// Rotation, scale, mirror and move as one 2x3 matrix.
struct Xform {
  double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;  // x' = a x + c y + tx, y' = b x + d y + ty
  P2 operator()(P2 p) const { return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty}; }
  P2 dir(P2 v) const { return {a * v.x + c * v.y, b * v.x + d * v.y}; }
  double det() const { return a * d - b * c; }
  double scale() const { return std::sqrt(std::fabs(det())); }
  bool mirrored() const { return det() < 0; }
  // True when circles stay circles.
  bool uniform() const { return std::fabs(a * c + b * d) < 1e-9 * (1 + scale() * scale()) && std::fabs(std::hypot(a, b) - std::hypot(c, d)) < 1e-9 * (1 + scale()); }
  Xform operator*(const Xform& o) const {  // this after o
    return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.tx + c * o.ty + tx, b * o.tx + d * o.ty + ty};
  }
  static Xform move(P2 v) { return {1, 0, 0, 1, v.x, v.y}; }
  static Xform rotate(P2 o, double ang);
  static Xform scale(P2 o, double sx, double sy);
  static Xform mirror(P2 p, P2 q);
};

enum class EType { Point, Line, XLine, Ray, Circle, Arc, Ellipse, Polyline, Spline, Solid, Text, MText, Dimension, Leader, Hatch, Insert, AttDef, Wipeout, Viewport, Image };
const char* typeName(EType t);                       // "LINE", "LWPOLYLINE" ... as LIST shows it
std::optional<EType> typeFromName(const std::string& s);

constexpr int kByBlock = 0, kByLayer = 256;          // colour index values with a meaning
constexpr int kLwByLayer = -1, kLwByBlock = -2, kLwDefault = -3;

struct Props {
  std::string layer = "0";
  int color = kByLayer;                              // colour index 1..255, or ByLayer / ByBlock
  std::optional<std::uint32_t> trueColor;            // 0xRRGGBB, wins over the index
  std::string linetype = "ByLayer";
  double ltscale = 1;
  int lineweight = kLwByLayer;                       // hundredths of a millimetre
  int transparency = -1;                             // percent, -1 = the layer's
  bool operator==(const Props&) const = default;
};

struct Vertex {
  P2 p;
  double bulge = 0;                                  // tan(quarter of the arc's angle) to the next vertex
  double w0 = 0, w1 = 0;                             // width at the start and end of the segment
  bool operator==(const Vertex&) const = default;
};

struct Attrib {
  std::string tag, value;
  P2 pos;
  double height = 2.5, rotation = 0;
  std::string field;                                 // when it works itself out: the wording, value holds the result
  bool operator==(const Attrib&) const = default;
};

// One family of parallel strokes in a hatch pattern.
struct HatchLine {
  double angle = 0;                                  // degrees
  P2 origin;
  P2 step;                                           // to the next line: along it, across it
  std::vector<double> dashes;
  bool operator==(const HatchLine&) const = default;
};

struct Entity {
  EType type = EType::Line;
  Props props;
  // Points. Point, Text, MText, Insert, Circle, Arc, Ellipse: v[0] is the position or centre.
  // Line: two ends. XLine, Ray: base and a second point. Solid: 3 or 4 corners.
  // Spline: control points. Leader: arrow first. Dimension: see dim.
  std::vector<Vertex> v;
  bool closed = false;
  double radius = 0;                                 // Circle, Arc
  double a0 = 0, a1 = 2 * kPi;                       // Arc: angles. Ellipse: eccentric angles. Anticlockwise.
  P2 major{1, 0};                                    // Ellipse: centre to the end of the long axis
  double ratio = 1;                                  // Ellipse: short axis / long axis
  int degree = 3;                                    // Spline
  SparseList<double> knots, weights;
  SparseList<P2> fit;                                // Spline fit points, when it was drawn that way
  // Text and MText
  std::string text;                                  // Dimension: override text, "" or "<>" = measured value
  std::string style = "Standard";                    // text or dimension style
  double height = 2.5;
  double rotation = 0;                               // radians. Also Insert and rotated dimensions
  double widthFactor = 1;
  double boxWidth = 0;                               // MText wrap width, 0 = none
  int attach = 1;                                    // 1..9 top-left to bottom-right (MText); Text: 0 = left on the baseline
  // Hatch
  std::string pattern = "SOLID";
  double patternScale = 1, patternAngle = 0;         // a gradient: its name and colours are in `block`, see Gradient
  SparseList<std::vector<Vertex>> loops;             // Insert: loops[0] clips it, in the block's own coordinates
  SparseList<HatchLine> patternLines;                // a pattern that came with a file, already scaled and turned
  SparseList<std::uint64_t> sources;                 // the objects around it, when it follows them; fit[0] is the point picked inside. {0} = some that are not shown
  // Insert
  SparseText block;                                  // AttDef: the prompt
  double sx = 1, sy = 1;
  SparseList<Attrib> attribs;                        // AttDef: one, tag and default
  // Dimension: "Linear", "Aligned", "Radius", "Diameter", "Angular", "Ordinate", "ArcLength"
  SparseText dim;
  SparseMap<std::string, std::string> own;           // Dimension, Leader: settings of this one, over its style's. See note.hpp
  SparseText space;                                  // "" = model, else the layout it lies on
  SparseText field;                                  // Text and MText that work themselves out: the wording, with %<...>%. See fields.hpp
  SparseText raw;                                    // Text and MText from a file: with its formatting codes
  SparseText handle;                                 // from a DWG or DXF, so saving keeps what Akriti doesn't show
  // Viewport: loops[0] its outline when it is no rectangle, as fractions of sx and sy from the centre;
  //   v[0] centre on paper, sx by sy its size, v[1] model point in the middle, patternScale paper mm per unit,
  //   rotation how far the model is turned in it, closed = its view is locked.
  // Image: v = lower left, lower right and upper left corner of the whole picture, text = its file,
  //   loops[0] the part shown, as fractions of the width and height.
  // Wipeout, Image: closed = without its edge.
  double lift = 0;                                   // from a file: how high it lies there. Drawn flat; FLATTEN sets it to 0
  SparseText group;                                  // objects with the same name here select together

  bool operator==(const Entity&) const = default;
  P2 p(std::size_t i = 0) const { return i < v.size() ? v[i].p : P2{}; }
  bool fielded() const { if (!field.empty()) return true; for (auto& a : attribs) if (!a.field.empty()) return true; return false; }
  bool isCurve() const { return type >= EType::Line && type <= EType::Spline; }
};

Entity makeLine(P2 a, P2 b);
Entity makeCircle(P2 c, double r);
Entity makeArc(P2 c, double r, double a0, double a1);
Entity makePolyline(const std::vector<P2>& pts, bool closed);
Entity makeText(P2 at, const std::string& s, double h, double rot = 0);
// Arc through three points; nullopt when they are in line.
std::optional<Entity> arc3(P2 a, P2 b, P2 c);
std::optional<Entity> circle3(P2 a, P2 b, P2 c);
// Smooth curve through points (a clamped cubic, chord-length parameters).
Entity splineThrough(const std::vector<P2>& pts, bool closed = false);

void transform(Entity& e, const Xform& m);

// Two colours running into each other across a hatch. Kept in Entity::block as "LINEAR|colour|colour|shift".
struct Gradient {
  std::string name = "LINEAR";                       // LINEAR, CYLINDER, INVCYLINDER, SPHERICAL, INVSPHERICAL, HEMISPHERICAL, INVHEMISPHERICAL, CURVED, INVCURVED
  std::uint32_t from = 0x0000FF, to = 0xFFFF00;      // 0xRRGGBB
  double shift = 0;
  std::string text() const;
};
std::optional<Gradient> gradient(const Entity& hatch);

}  // namespace ak::draft
