// Settings that the Options window adds beyond the older ones: one struct with the values,
// and one table that says where each is shown, what it may be and how it is kept in the
// settings file. The defaults are how the program behaved before the setting existed.
// No window or graphics code here, so the rules are tested on their own.
#pragma once

#include <map>
#include <string>
#include <variant>
#include <vector>

namespace ak::app {

struct Rgb {
  int r = 0, g = 0, b = 0;
  bool operator==(const Rgb&) const = default;
};

// How one display mode draws. Index: Wireframe, Shaded, Rendered, Ghosted.
struct ModeStyle {
  int background = 0;  // the application's colour, one colour, top to bottom, four corners
  Rgb solid{199, 201, 204}, top{155, 157, 159}, bottom{239, 241, 245}, topRight{155, 157, 159}, bottomRight{239, 241, 245};
  bool edges = true, isocurves = true, curves = true, points = true, annotations = true, lights = true, clipping = true;
  bool grid = true, gridAxes = true;
  double edgeWidth = 1, curveWidth = 1, pointSize = 8;
  int edgeColour = 0;  // one colour, or the object's own
  Rgb edgeSingle{20, 20, 24};
  bool smoothEdges = true, seams = true, meshWires = true;   // edges between faces that run on, of a face that closes, inside meshes
  int naked = 0;       // open edges: as the others, their own colour and width, hidden
  Rgb nakedColour{230, 0, 200};
  double nakedWidth = 2;
  bool outline = false;  // where a form turns away from the eye
  Rgb outlineColour{20, 20, 24};
  double outlineWidth = 1.5;
  int smoothness = 1;  // Rendered: as Shaded, smooth, very smooth
  bool still = true;   // Rendered: a view that stands still is evened out
  int faces = 0;       // each object's colour, or one colour
  Rgb faceSingle{205, 205, 200};
  double ghost = 35;   // Ghosted: how solid a face is, percent
  bool operator==(const ModeStyle&) const = default;
};
inline constexpr int kDisplayModes = 4;
inline ModeStyle wireStyle() {  // wireframe edges are in each object's colour
  ModeStyle m;
  m.edgeColour = 1;
  return m;
}
inline ModeStyle renderedStyle() {  // the wires of meshes and isocurves would cover the materials
  ModeStyle m;
  m.meshWires = m.isocurves = false;
  return m;
}
extern const char* const kDisplayModeNames[kDisplayModes];

struct Prefs {
  // General
  std::string startupCommands;    // one to a line, run when a file is opened
  std::string neverRepeat;        // names; ? is one letter, * any run of them
  bool isocurvesShow = false;     // surfaces that a command makes get isocurves
  int isocurveDensity = 1;
  bool optionsInWindow = false;   // command options in a floating window too
  // Alerter
  bool alertOn = false;
  double alertSeconds = 10;
  bool alertSound = true, alertFlash = true;
  std::string alertMacro;
  // Appearance
  Rgb colBack{199, 201, 204}, colGridMajor{107, 107, 107}, colGridMinor{158, 158, 158};
  Rgb colAxisX{178, 38, 38}, colAxisY{38, 140, 38};
  Rgb colIconX{190, 40, 40}, colIconY{30, 140, 50}, colIconZ{40, 70, 190};
  Rgb colLayout{255, 255, 255}, colSelected{240, 170, 20}, colLocked{160, 160, 160}, colNewLayer{0, 0, 0};
  Rgb colFeedback{220, 60, 40}, colTracking{40, 110, 225}, colCrosshair{40, 40, 40};
  ModeStyle mode[kDisplayModes] = {wireStyle(), {}, renderedStyle(), {}};
  // Modeling aids: snaps
  bool projectParallelOnly = false, snapFiltered = true, snapSelectedOnly = false, snapHighlight = false;
  bool snapApparent = false, universalCPlane = false;
  // Nudge
  int nudgeKeys = 0;       // Alt+arrows, or the arrows alone
  int nudgeAlong = 0;      // construction plane, world, view, surface UVN, control polygon
  // Structural
  int steelLetters = 0;    // letters on that screen: Tekla shortcuts, or typed commands
  // SmartTrack and guides
  Rgb colTanPerp{190, 90, 190}, colSmartPoint{130, 130, 130}, colSmartActive{40, 110, 225}, colGuide{40, 150, 170};
  // Cursor tooltips
  bool tipOsnap = true, tipDistance = false, tipPoint = false, tipRelative = false, tipPrompt = false, tipQuiet = false;
  int tipX = 12, tipY = 7;   // of the text beside the cursor
  // Gumball
  Rgb colGbX{220, 50, 50}, colGbY{40, 170, 60}, colGbZ{50, 90, 220}, colGbMenu{240, 240, 240};
  double gbTipLength = 11, gbTipWidth = 10, gbScaleSize = 8, gbPlaneAt = 32, gbPlaneSize = 13;
  double gbAxisWidth = 2.5, gbArcWidth = 2, gbMenuAt = 87, gbMenuSize = 10, gbExtrudeSize = 9;
  // Mouse
  int dragBox = 0;         // by direction, always crossing, always window
  int middleButton = 0;    // radial menu, a toolbar, a macro, turn and slide the view
  std::string middleBar, middleMacro, button4, button5;
  bool swapPanZoom = false;
  int wheel = 0;           // zoom, pan, rotate
  double dragThreshold = 4, pointDragThreshold = 4;
  bool holdMenu = false;
  double holdDelay = 500;
  bool subObjects = true, pickWithPoints = true, autoPoints = false;
  // Selection menu
  bool menuAtCursor = true, menuAutoHeight = true, menuTitle = false, menuSelectAll = false, menuHighlight = true;
  int menuX = 10, menuY = 6, menuCount = 10, menuMax = 20;  // offset, rows shown, most offered
  int menuText = 0;        // name or kind, kind and layer, kind only
  Rgb colMenuHighlight{230, 30, 160};
  // View
  double panStep = 5;      // percent of the view's height per arrow key
  bool panReverse = false, keepParallelFlat = false;
  double zoomFactor = 1.0 / 0.85;  // one wheel notch; below 1 turns the wheel round
  bool namedCPlane = false, namedProjection = true;
  double rotateStep = 6;
  bool rotateReverse = false, linkedViews = false, clickMaximize = false;
  double lens = 38;
  bool tieDimensions = true;
  // Files
  std::string textureFolders;  // one to a line: where a picture that is not at its place is looked for

  bool operator==(const Prefs&) const = default;
};

using PrefValue = std::variant<bool*, int*, double*, Rgb*, std::string*>;

struct PrefField {
  std::string key;                    // in the settings file
  const char* page;                   // the page of the Options window
  const char* section;                // a heading on it, or ""
  const char* label;
  const char* help = "";
  double lo = 0, hi = 0;              // numbers
  std::vector<const char*> choices;   // int shown as a list
  bool lines = false;                 // text of several lines
  int mode = -1;                      // a display mode's setting
  PrefValue (*at)(Prefs&, int mode) = nullptr;
  PrefValue of(Prefs& p) const { return at(p, mode); }
};

const std::vector<PrefField>& prefFields();
std::string prefText(const Prefs& p, const PrefField& f);
bool setPrefText(Prefs& p, const PrefField& f, const std::string& text);  // false: not a value it can take
void readPrefs(Prefs& p, const std::map<std::string, std::string>& values);
void writePrefs(const Prefs& p, std::map<std::string, std::string>& values);
void resetPrefs(Prefs& p, const std::string& page);                        // "" = every page
bool wildcardMatch(const std::string& pattern, const std::string& text);    // ? and *, any case
bool listed(const std::string& names, const std::string& name);             // one of the patterns in `names` fits

}  // namespace ak::app
