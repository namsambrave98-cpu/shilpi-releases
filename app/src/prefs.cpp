#include "prefs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace ak::app {

const char* const kDisplayModeNames[kDisplayModes] = {"Wireframe", "Shaded", "Rendered", "Ghosted"};

namespace {

#define FIELD(member) +[](Prefs& p, int) -> PrefValue { return &p.member; }
#define MODE(member) +[](Prefs& p, int m) -> PrefValue { return &p.mode[m].member; }

std::vector<PrefField> build() {
  std::vector<PrefField> all;
  const char* page = "";
  const char* section = "";
  auto add = [&](const char* key, const char* label, PrefValue (*at)(Prefs&, int)) -> PrefField& {
    PrefField f;
    f.key = key, f.page = page, f.section = section, f.label = label, f.at = at;
    all.push_back(std::move(f));
    return all.back();
  };
  auto flag = add;
  auto number = [&](const char* key, const char* label, PrefValue (*at)(Prefs&, int), double lo, double hi) -> PrefField& {
    auto& f = add(key, label, at);
    f.lo = lo, f.hi = hi;
    return f;
  };
  auto choice = [&](const char* key, const char* label, PrefValue (*at)(Prefs&, int), std::vector<const char*> c) -> PrefField& {
    auto& f = add(key, label, at);
    f.choices = std::move(c), f.lo = 0, f.hi = double(f.choices.size()) - 1;
    return f;
  };

  page = "General", section = "When a file is opened";
  add("general.startup", "Run these commands", FIELD(startupCommands)).lines = true;
  section = "Repeat";
  add("general.neverrepeat", "Never repeat these commands", FIELD(neverRepeat)).help = "Names with spaces between them. ? stands for one letter, * for any run of letters.";
  section = "Isocurves on new surfaces";
  flag("general.isocurves", "Show surface isocurves", FIELD(isocurvesShow));
  number("general.isodensity", "Isocurve density", FIELD(isocurveDensity), 1, 50);
  section = "Command options";
  flag("general.optionswindow", "Show the options of every command in a window too", FIELD(optionsInWindow));

  section = "Dimensions";
  flag("notes.tied", "New dimensions follow what they are placed on", FIELD(tieDimensions)).help = "Tied to the corner, edge or centre under each point. The DimensionsFollow command switches it too.";

  page = "Alerter", section = "";
  flag("alert.on", "Tell me when a long command ends", FIELD(alertOn));
  number("alert.seconds", "Seconds that count as long", FIELD(alertSeconds), 1, 86400);
  flag("alert.sound", "Play a sound", FIELD(alertSound));
  flag("alert.flash", "Flash the window on the taskbar", FIELD(alertFlash));
  add("alert.macro", "Then run this", FIELD(alertMacro)).help = "A command or a macro, as you would type it. Empty for none.";

  page = "Appearance", section = "Views";
  add("colour.background", "Background", FIELD(colBack));
  add("colour.gridmajor", "Major grid line", FIELD(colGridMajor));
  add("colour.gridminor", "Minor grid line", FIELD(colGridMinor));
  add("colour.axisx", "X axis line", FIELD(colAxisX));
  add("colour.axisy", "Y axis line", FIELD(colAxisY));
  add("colour.iconx", "World axes icon X", FIELD(colIconX));
  add("colour.icony", "World axes icon Y", FIELD(colIconY));
  add("colour.iconz", "World axes icon Z", FIELD(colIconZ));
  add("colour.layout", "Layout paper", FIELD(colLayout));
  section = "Objects";
  add("colour.selected", "Selected objects", FIELD(colSelected));
  add("colour.locked", "Locked objects", FIELD(colLocked));
  add("colour.newlayer", "New layer", FIELD(colNewLayer));
  section = "Cursor";
  add("colour.feedback", "Feedback lines", FIELD(colFeedback)).help = "The lines that follow the mouse while something is drawn or dragged.";
  add("colour.tracking", "Tracking lines", FIELD(colTracking));
  add("colour.crosshair", "Crosshair", FIELD(colCrosshair));

  page = "Display Modes";
  for (int m = 0; m < kDisplayModes; ++m) {
    const std::string at = std::string("mode.") + char(std::tolower((unsigned char)kDisplayModeNames[m][0])) + (kDisplayModeNames[m] + 1) + ".";
    auto in = [&](const char* sec) { section = sec; };
    auto put = [&](const char* k, const char* label, PrefValue (*ptr)(Prefs&, int)) -> PrefField& {
      auto& f = add("", label, ptr);
      f.key = at + k, f.mode = m;
      return f;
    };
    in("Background");
    auto& bg = put("background", "Fill", MODE(background));
    bg.choices = {"The application's colour", "One colour", "Two colours, top and bottom", "Four corner colours"}, bg.hi = 3;
    put("solid", "Colour", MODE(solid));
    put("top", "Top, or top left", MODE(top));
    put("bottom", "Bottom, or bottom left", MODE(bottom));
    put("topright", "Top right", MODE(topRight));
    put("bottomright", "Bottom right", MODE(bottomRight));
    in("Visibility");
    put("edges", "Surface edges", MODE(edges));
    put("smoothedges", "Smooth edges", MODE(smoothEdges)).help = "Edges where two faces run on into each other.";
    put("seams", "Seams", MODE(seams)).help = "The edge where a closed face, such as a cylinder's, meets itself.";
    put("meshwires", "Mesh wires", MODE(meshWires)).help = "The edges inside a mesh. Its sharp and open edges show with the surface edges.";
    put("isocurves", "Isocurves", MODE(isocurves));
    put("curves", "Curves", MODE(curves));
    put("points", "Points", MODE(points));
    put("annotations", "Text and dimensions", MODE(annotations));
    put("lights", "Lights", MODE(lights));
    put("clipping", "Clipping planes", MODE(clipping));
    put("grid", "Grid", MODE(grid));
    put("gridaxes", "Grid axes", MODE(gridAxes));
    in("Lines and points");
    auto& ew = put("edgewidth", "Edge width (pixels)", MODE(edgeWidth));
    ew.lo = 1, ew.hi = 12;
    auto& cw = put("curvewidth", "Curve width (pixels)", MODE(curveWidth));
    cw.lo = 1, cw.hi = 12;
    auto& ps = put("pointsize", "Point size (pixels)", MODE(pointSize));
    ps.lo = 2, ps.hi = 40;
    auto& ec = put("edgecolour", "Edge colour", MODE(edgeColour));
    ec.choices = {"One colour", "The object's colour"}, ec.hi = 1;
    put("edgesingle", "The one colour", MODE(edgeSingle));
    in("Naked edges");
    auto& nk = put("naked", "Open edges", MODE(naked));
    nk.choices = {"As the other edges", "Their own colour", "Hidden"}, nk.hi = 2;
    nk.help = "Edges that belong to one face only: the rim of a surface, or a gap in what should be closed. Edges with more than two faces show in orange.";
    put("nakedcolour", "Naked edge colour", MODE(nakedColour));
    auto& nw = put("nakedwidth", "Naked edge width (pixels)", MODE(nakedWidth));
    nw.lo = 1, nw.hi = 12;
    if (m != 0) {
      in("Outline");
      put("outline", "Outline forms", MODE(outline)).help = "A line where a round form turns away from the eye, which has no edge of its own.";
      put("outlinecolour", "Outline colour", MODE(outlineColour));
      auto& ow = put("outlinewidth", "Outline width (pixels)", MODE(outlineWidth));
      ow.lo = 1, ow.hi = 12;
    }
    if (m == 2) {
      in("Smoothness");
      auto& sm = put("smoothness", "Round forms", MODE(smoothness));
      sm.choices = {"As in Shaded", "Smooth", "Very smooth"}, sm.hi = 2;
      sm.help = "Smooth makes finer meshes while you work, finer the closer you look. Very smooth takes more memory.";
      put("still", "Even out a view that stands still", MODE(still)).help = "Lines, highlights and the edges of shadows lose their steps a moment after the view stops.";
    }
    if (m == 1 || m == 3) {
      in("Faces");
      auto& fc = put("faces", "Face colour", MODE(faces));
      fc.choices = {"The object's colour", "One colour"}, fc.hi = 1;
      put("facesingle", "The one colour", MODE(faceSingle));
    }
    if (m == 3) {
      auto& g = put("ghost", "How solid a face is (%)", MODE(ghost));
      g.lo = 5, g.hi = 95;
    }
  }

  page = "Snaps", section = "Object snaps";
  flag("snaps.parallelonly", "Project snaps only in parallel views", FIELD(projectParallelOnly)).help = "With Project on, perspective views then keep the true point.";
  flag("snaps.filtered", "Snap to objects the selection filter leaves out", FIELD(snapFiltered));
  flag("snaps.selectedonly", "Snap only to selected objects", FIELD(snapSelectedOnly));
  flag("snaps.highlight", "Highlight the object being snapped to", FIELD(snapHighlight));
  flag("snaps.apparent", "Apparent intersections", FIELD(snapApparent)).help = "Int also takes the place where two lines cross on screen without meeting in space.";
  section = "Construction planes";
  flag("snaps.universalcplane", "Universal: a construction plane set in one view is set in all", FIELD(universalCPlane));

  page = "Nudge", section = "Keys and direction";
  choice("nudge.keys", "Nudge with", FIELD(nudgeKeys), {"Alt + arrow keys", "Arrow keys"}).help = "With the arrows alone, Alt + arrows turn the view instead. PageUp and PageDown go along Z.";
  choice("nudge.along", "Move along", FIELD(nudgeAlong), {"Construction plane axes", "World axes", "View axes", "Surface UVN (control points)", "Control polygon (control points)"});

  page = "Structural", section = "Keys";
  choice("steel.letters", "In Structural, letters are", FIELD(steelLetters), {"Tekla shortcuts", "Typed commands"});

  page = "SmartTrack and Guides", section = "SmartTrack";
  section = "Looks";
  add("smart.coltanperp", "Tangent and perpendicular lines", FIELD(colTanPerp));
  add("smart.colpoint", "Tracked point", FIELD(colSmartPoint));
  add("smart.colactive", "Tracked point holding the cursor", FIELD(colSmartActive));
  add("smart.colguide", "Guides", FIELD(colGuide));

  page = "Cursor ToolTips", section = "Show beside the cursor";
  flag("tip.osnap", "Object snap name", FIELD(tipOsnap));
  flag("tip.distance", "Distance from the last point", FIELD(tipDistance));
  flag("tip.point", "Point on the construction plane", FIELD(tipPoint));
  flag("tip.relative", "Relative point and angle", FIELD(tipRelative));
  flag("tip.prompt", "Command prompt", FIELD(tipPrompt));
  flag("tip.quiet", "Autosuppress: only the most useful line", FIELD(tipQuiet));
  section = "Offset from the cursor (pixels)";
  number("tip.x", "X", FIELD(tipX), -300, 300);
  number("tip.y", "Y", FIELD(tipY), -300, 300);

  page = "Gumball", section = "Behaviour";
  section = "Colours";
  add("gumball.colx", "X axis", FIELD(colGbX));
  add("gumball.coly", "Y axis", FIELD(colGbY));
  add("gumball.colz", "Z axis", FIELD(colGbZ));
  add("gumball.colmenu", "Menu ball", FIELD(colGbMenu));
  section = "Sizes in pixels (0 turns a handle off)";
  number("gumball.tiplength", "Tip length", FIELD(gbTipLength), 4, 60);
  number("gumball.tipwidth", "Tip width", FIELD(gbTipWidth), 2, 60);
  number("gumball.scalesize", "Scale handle", FIELD(gbScaleSize), 0, 40);
  number("gumball.planeat", "Plane location", FIELD(gbPlaneAt), 8, 300);
  number("gumball.planesize", "Plane size", FIELD(gbPlaneSize), 0, 100);
  number("gumball.axiswidth", "Axis thickness", FIELD(gbAxisWidth), 0, 12);
  number("gumball.arcwidth", "Arc thickness", FIELD(gbArcWidth), 0, 12);
  number("gumball.menuat", "Menu ball location", FIELD(gbMenuAt), 8, 300);
  number("gumball.menusize", "Menu ball size", FIELD(gbMenuSize), 0, 40);
  number("gumball.extrudesize", "Extrude ball size", FIELD(gbExtrudeSize), 0, 40);

  page = "Mouse", section = "Selection box";
  choice("mouse.dragbox", "Method", FIELD(dragBox), {"Combo: left to right window, right to left crossing", "Always crossing", "Always window"});
  section = "Middle button";
  choice("mouse.middle", "A click", FIELD(middleButton), {"Opens the radial menu", "Pops up a toolbar", "Runs a macro", "Does nothing (drag only moves the view)"});
  add("mouse.middlebar", "Toolbar to pop up", FIELD(middleBar));
  add("mouse.middlemacro", "Macro to run", FIELD(middleMacro));
  section = "Moving the view";
  flag("mouse.swappanzoom", "Swap Shift (slide) and Ctrl (zoom) on the right button", FIELD(swapPanZoom));
  choice("mouse.wheel", "The wheel", FIELD(wheel), {"Zooms", "Slides the view", "Turns the view"});
  section = "Click and drag";
  number("mouse.dragat", "Object drag threshold (pixels)", FIELD(dragThreshold), 1, 100);
  number("mouse.pointdragat", "Control point drag threshold (pixels)", FIELD(pointDragThreshold), 1, 100);
  section = "Right button";
  flag("mouse.holdmenu", "Press and hold opens the view's menu", FIELD(holdMenu));
  number("mouse.holddelay", "Hold for (ms)", FIELD(holdDelay), 50, 5000);
  section = "Selecting";
  flag("mouse.subobjects", "Ctrl+Shift+click picks faces, edges and points", FIELD(subObjects));
  flag("mouse.pickwithpoints", "Objects with their points on can be picked", FIELD(pickWithPoints));
  flag("mouse.autopoints", "Turn points on when a curve, light or clipping plane is picked", FIELD(autoPoints));
  section = "Extra buttons";
  add("mouse.button4", "Button 4 runs", FIELD(button4));
  add("mouse.button5", "Button 5 runs", FIELD(button5));

  page = "Selection Menu", section = "";
  flag("menu.atcursor", "Open at the cursor", FIELD(menuAtCursor)).help = "Off: where it last was.";
  number("menu.x", "Offset across (pixels)", FIELD(menuX), -500, 500);
  number("menu.y", "Offset down (pixels)", FIELD(menuY), -500, 500);
  number("menu.count", "Objects shown", FIELD(menuCount), 2, 100);
  flag("menu.autoheight", "Grow to show all, up to the most below", FIELD(menuAutoHeight));
  number("menu.max", "Most objects shown", FIELD(menuMax), 2, 200);
  flag("menu.title", "Title bar and border", FIELD(menuTitle));
  choice("menu.text", "Each line says", FIELD(menuText), {"Name, or kind if it has none", "Kind and layer", "Kind only"});
  flag("menu.selectall", "Offer Select all", FIELD(menuSelectAll));
  flag("menu.highlight", "Highlight the object under the mouse", FIELD(menuHighlight));
  add("menu.colhighlight", "Highlight colour", FIELD(colMenuHighlight));

  page = "View", section = "Pan and zoom";
  number("view.panstep", "Arrow keys slide by (% of the view)", FIELD(panStep), 0.5, 100);
  flag("view.panreverse", "Reverse the arrow keys", FIELD(panReverse));
  flag("view.keepflat", "Always pan parallel views (Ctrl+Shift does not turn them)", FIELD(keepParallelFlat));
  number("view.zoomfactor", "Zoom step of one wheel notch", FIELD(zoomFactor), 0.2, 5).help = "Below 1 turns the wheel round.";
  section = "Named views";
  flag("view.namedcplane", "Restoring also sets the construction plane", FIELD(namedCPlane));
  flag("view.namedprojection", "Restoring also sets the projection", FIELD(namedProjection));
  section = "Turning";
  number("view.rotatestep", "Arrow keys turn by (degrees)", FIELD(rotateStep), 0.5, 90);
  flag("view.rotatereverse", "Reverse the arrow keys", FIELD(rotateReverse));
  section = "Viewports";
  flag("view.linked", "Linked: parallel views move and zoom together", FIELD(linkedViews));
  flag("view.clickmaximize", "One click on a view's title maximises it", FIELD(clickMaximize));
  number("view.lens", "Lens length when a view turns to perspective (mm)", FIELD(lens), 10, 500);

  page = "Files", section = "Pictures for materials";
  auto& tf = add("files.texturefolders", "Look in these folders", FIELD(textureFolders));
  tf.lines = true, tf.help = "One to a line. Used when a material's picture is not where it was.";
  return all;
}

#undef FIELD
#undef MODE

std::string lowered(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

std::string escaped(const std::string& s) {  // one line in the file
  std::string out;
  for (char c : s)
    if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c != '\r') out += c;
  return out;
}

std::string unescaped(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i)
    if (s[i] == '\\' && i + 1 < s.size()) out += s[++i] == 'n' ? '\n' : s[i];
    else out += s[i];
  return out;
}

}  // namespace

const std::vector<PrefField>& prefFields() {
  static const std::vector<PrefField> all = build();
  return all;
}

std::string prefText(const Prefs& p, const PrefField& f) {
  const PrefValue v = f.of(const_cast<Prefs&>(p));
  char b[64];
  if (auto* x = std::get_if<bool*>(&v)) return **x ? "1" : "0";
  if (auto* x = std::get_if<int*>(&v)) return std::to_string(**x);
  if (auto* x = std::get_if<double*>(&v)) {  // short where that reads back the same
    std::snprintf(b, sizeof b, "%.15g", **x);
    if (std::strtod(b, nullptr) != **x) std::snprintf(b, sizeof b, "%.17g", **x);
    return b;
  }
  if (auto* x = std::get_if<Rgb*>(&v)) return std::snprintf(b, sizeof b, "%d,%d,%d", (*x)->r, (*x)->g, (*x)->b), std::string(b);
  return escaped(**std::get_if<std::string*>(&v));
}

bool setPrefText(Prefs& p, const PrefField& f, const std::string& text) {
  const PrefValue v = f.of(p);
  if (auto* x = std::get_if<bool*>(&v)) {
    const std::string t = lowered(text);
    if (t != "0" && t != "1" && t != "yes" && t != "no") return false;
    **x = t == "1" || t == "yes";
    return true;
  }
  if (auto* x = std::get_if<Rgb*>(&v)) {
    Rgb c;
    if (std::sscanf(text.c_str(), "%d,%d,%d", &c.r, &c.g, &c.b) != 3) return false;
    if (std::min({c.r, c.g, c.b}) < 0 || std::max({c.r, c.g, c.b}) > 255) return false;
    **x = c;
    return true;
  }
  if (auto* x = std::get_if<std::string*>(&v)) return **x = unescaped(text), true;
  char* end = nullptr;
  const double d = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end || !std::isfinite(d) || d < f.lo || d > f.hi) return false;
  if (auto* x = std::get_if<int*>(&v)) **x = int(std::lround(d));
  else **std::get_if<double*>(&v) = d;
  return true;
}

void readPrefs(Prefs& p, const std::map<std::string, std::string>& values) {
  for (auto& f : prefFields())
    if (auto it = values.find(f.key); it != values.end()) setPrefText(p, f, it->second);
  // Written before Rendered showed edges: its isocurves were on and did nothing then.
  if (!values.count("mode.rendered.meshwires")) p.mode[2].isocurves = false;
}

void writePrefs(const Prefs& p, std::map<std::string, std::string>& values) {
  for (auto& f : prefFields()) values[f.key] = prefText(p, f);
}

void resetPrefs(Prefs& p, const std::string& page) {
  const Prefs fresh;
  for (auto& f : prefFields())
    if (page.empty() || page == f.page) setPrefText(p, f, prefText(fresh, f));
}

bool wildcardMatch(const std::string& pattern, const std::string& text) {
  const std::string p = lowered(pattern), t = lowered(text);
  std::size_t i = 0, j = 0, star = std::string::npos, from = 0;
  while (j < t.size()) {
    if (i < p.size() && (p[i] == '?' || p[i] == t[j])) ++i, ++j;
    else if (i < p.size() && p[i] == '*') star = i++, from = j;
    else if (star != std::string::npos) i = star + 1, j = ++from;
    else return false;
  }
  while (i < p.size() && p[i] == '*') ++i;
  return i == p.size();
}

bool listed(const std::string& names, const std::string& name) {
  std::istringstream in(names);
  for (std::string one; in >> one;)
    if (wildcardMatch(one, name)) return true;
  return false;
}

}  // namespace ak::app
