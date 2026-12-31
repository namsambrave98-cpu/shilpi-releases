// Akriti core: how things print. Linetypes, print colours and widths, section styles,
// and the per-layout and per-detail settings a layer can have.
//
// Widths are millimetres of pen on paper: 0 means the document's default width and
// kNoPrint means the object is seen on screen but not printed. Linetype lengths are
// millimetres on paper too, so a dash measures the same on every detail whatever its scale.
#pragma once

#include <akriti/maybe.hpp>
#include <akriti/types.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ak {

using LayoutId = std::uint32_t;                 // 0 = model space
constexpr LayerId kNoLayer = 0xFFFFFFFFu;       // "no parent"
constexpr double kNoPrint = -1.0;
constexpr double kHairline = 0.0001;            // the thinnest line the printer can make
constexpr const char* kContinuous = "Continuous";

// Dash, gap, dash, gap ... in mm; a dash of 0 is a dot. Empty = a continuous line.
struct Linetype {
  std::string name;
  std::vector<double> dashes;
  bool operator==(const Linetype&) const = default;
  double length() const;
};
// Continuous, Border, Center, DashDot, Dashed, Dots, Hidden, with Rhino's lengths
// (the values published in openNURBS), so a .3dm looks the same in both.
const std::vector<Linetype>& standardLinetypes();
// "5,2,0,2" to dashes; throws GeometryError-like std::runtime_error on a bad pattern.
std::vector<double> parseDashes(const std::string& text);
std::string dashesText(const std::vector<double>& dashes);
// Cut a path (points with running length) into the pieces a pattern draws. `scale` multiplies the pattern.
std::vector<std::vector<Vec3>> dashPath(const std::vector<Vec3>& path, const std::vector<double>& dashes, double scale);

// One family of parallel lines in a hatch, mm at scale 1.
struct HatchLine {
  double angleDeg = 0;
  double baseX = 0, baseY = 0;
  double offsetX = 0, offsetY = 3.175;          // from one line to the next, in the line's own axes
  std::vector<double> dashes;
  bool operator==(const HatchLine&) const = default;
};
struct HatchPattern {
  std::string name;
  bool solid = false;
  std::vector<HatchLine> lines;
  bool operator==(const HatchPattern&) const = default;
};
// Solid, Hatch1 .. Hatch3, HatchDash, Grid, Grid60, Plus, Squares, and some drafting ones of our own.
const std::vector<HatchPattern>& standardHatches();

// How an object looks where a clipping plane cuts it (Rhino 8's section style).
struct SectionStyle {
  enum class Background { None, Viewport, Color };
  std::string hatch;                            // pattern name; empty = none
  double hatchScale = 1;
  double hatchAngle = 0;                        // degrees
  std::optional<Color> hatchColor;              // empty = by object
  Background background = Background::Viewport;
  std::optional<Color> backgroundColor;         // for Background::Color; empty = by object
  bool boundary = true;                         // draw the cut's outline
  double boundaryWidthScale = 3;                // times the object's own width
  std::optional<Color> boundaryColor;           // empty = by object
  std::string boundaryLinetype;                 // empty = by layer
  bool fillOpen = false;                        // fill closed cuts of open objects too
  bool operator==(const SectionStyle&) const = default;
};

// What a layout or a detail changes about a layer. Empty = as the layer has it.
struct LayerOverride {
  std::optional<bool> visible;
  std::optional<Color> color;
  std::optional<Color> printColor;
  std::optional<double> printWidth;
  bool empty() const { return !visible && !color && !printColor && !printWidth; }
  bool operator==(const LayerOverride&) const = default;
};
using LayerOverrides = std::map<LayerId, LayerOverride>;

// An object's own print settings; whatever is empty comes from its layer.
struct PlotAttributes {
  std::string linetype;                         // empty = by layer
  double linetypeScale = 1;
  bool printColorByDisplay = false;             // print in the display colour
  std::optional<Color> printColor;              // empty = by layer (unless by display)
  std::optional<double> printWidth;             // empty = by layer
  bool sectionByPlane = false;                  // use the clipping plane's own style
  Maybe<SectionStyle> section;                  // empty = by layer (unless by plane)
  std::string display;                          // shown this way in every view: Wireframe, Shaded, Ghosted, Rendered; empty = as the view
  int drawOrder = 0;                            // flat things: higher is drawn over lower
  bool operator==(const PlotAttributes&) const = default;
};

// The widths offered in lists: Default, Hairline, the usual pens in mm, No Print.
const std::vector<double>& standardPrintWidths();
std::string printWidthText(double w);           // "Default", "Hairline", "0.25", "No Print"
std::optional<double> parsePrintWidth(const std::string& s);

// Where something is looked at from: a model view, a layout page, or the model
// through a detail on a page.
struct ViewContext {
  LayoutId layout = 0;
  std::uint64_t detail = 0;
  int pane = -1;                    // which of the four model views; -1 = not said. Only clipping planes ask
  // The space whose objects are seen: 0 for the model, else a layout's page.
  LayoutId space() const { return detail ? 0 : layout; }
  bool operator==(const ViewContext&) const = default;
};

}  // namespace ak
