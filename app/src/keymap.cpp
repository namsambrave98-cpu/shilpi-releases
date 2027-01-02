// Keys and typed app commands on the Model screen. The defaults follow Rhino's documented
// shortcuts; any of them can be changed in Help > Keyboard shortcuts (kept in the settings
// file). Commands that belong to the window rather than the model (New, Zoom, Paste ...)
// are listed here with the options they offer on the command line.
#include "app.hpp"
#include "scenes_panel.hpp"
#include "chord.hpp"
#include "materials_panel.hpp"
#include "layers_panel.hpp"
#include "layout_view.hpp"
#include "pushpull_ui.hpp"

#include <Standard_Failure.hxx>

#include <akriti/geometry.hpp>
#include <akriti/work.hpp>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace ak::app {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

struct NamedKey {
  const char* name;
  ImGuiKey key;
};
const std::vector<NamedKey>& namedKeys() {
  static const std::vector<NamedKey> k = [] {
    std::vector<NamedKey> v;
    static const char* letters[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};
    for (int i = 0; i < 26; ++i) v.push_back({letters[i], ImGuiKey(ImGuiKey_A + i)});
    static const char* digits[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    for (int i = 0; i < 10; ++i) v.push_back({digits[i], ImGuiKey(ImGuiKey_0 + i)});
    static const char* f[] = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"};
    for (int i = 0; i < 12; ++i) v.push_back({f[i], ImGuiKey(ImGuiKey_F1 + i)});
    v.push_back({"Home", ImGuiKey_Home});
    v.push_back({"End", ImGuiKey_End});
    v.push_back({"PageUp", ImGuiKey_PageUp});
    v.push_back({"PageDown", ImGuiKey_PageDown});
    v.push_back({"Insert", ImGuiKey_Insert});
    v.push_back({"Delete", ImGuiKey_Delete});
    v.push_back({"Tab", ImGuiKey_Tab});
    static const std::pair<const char*, ImGuiKey> marks[] = {{"Period", ImGuiKey_Period}, {"Comma", ImGuiKey_Comma}, {"Slash", ImGuiKey_Slash}, {"Backslash", ImGuiKey_Backslash}, {"Semicolon", ImGuiKey_Semicolon}, {"Quote", ImGuiKey_Apostrophe},
                                                             {"LeftBracket", ImGuiKey_LeftBracket}, {"RightBracket", ImGuiKey_RightBracket}, {"Minus", ImGuiKey_Minus}, {"Equals", ImGuiKey_Equal}, {"Backquote", ImGuiKey_GraveAccent}};
    for (auto& [n, key] : marks) v.push_back({n, key});
    return v;
  }();
  return k;
}

const std::vector<Shortcut>& defaultShortcuts() {
  static const std::vector<Shortcut> k = {
      {"F1", "Help", "Help on the running command, or the command list"},
      {"F2", "CommandHistory", "Command history window"},
      {"F3", "Properties", "Properties panel"},
      {"F4", "GumballAlignment Cycle", "Gumball alignment: CPlane, object, world, view"},
      {"F5", "SelectionFilterToggle", "Selection filter on or off"},
      {"F6", "Camera", "Show the perspective camera in the other views"},
      {"F7", "Grid", "Grid lines in the active view"},
      {"F8", "Ortho", "Ortho on or off"},
      {"F9", "Snap", "Grid snap on or off"},
      {"F10", "PointsOn", "Control points on"},
      {"F11", "PointsOff", "Control points off"},
      {"Ctrl+F1", "SetMaximizedViewport Top", "Top view, maximised"},
      {"Ctrl+F2", "SetMaximizedViewport Front", "Front view, maximised"},
      {"Ctrl+F3", "SetMaximizedViewport Right", "Right view, maximised"},
      {"Ctrl+F4", "SetMaximizedViewport Perspective", "Perspective view, maximised"},
      {"Home", "UndoView", "Previous view"},
      {"End", "RedoView", "Next view"},
      {"Shift+Home", "CPlane Undo", "Previous construction plane"},
      {"Shift+End", "CPlane Redo", "Next construction plane"},
      {"Ctrl+PageUp", "Pan In", "Camera ahead"},
      {"Ctrl+PageDown", "Pan Out", "Camera back"},
      {"Shift+PageUp", "ZoomLens In", "Longer lens"},
      {"Shift+PageDown", "ZoomLens Out", "Shorter lens"},
      {"Ctrl+Shift+PageUp", "TiltView Left", "Tilt the view left"},
      {"Ctrl+Shift+PageDown", "TiltView Right", "Tilt the view right"},
      {"Tab", "SubDDisplayToggle", "SubD objects smooth or flat (while drawing, Tab holds the direction)"},
      {"Ctrl+1", "AutoAlignCPlane Locked", "Hold the construction plane that follows the selection"},
      {"Ctrl+R", "AutoAlignCPlane Mode Cycle", "What the following construction plane lines up with"},
      {"Ctrl+Tab", "NextViewport", "Next viewport"},
      {"Ctrl+A", "SelAll", "Select everything"},
      {"Ctrl+B", "Block", "Make a block"},
      {"Ctrl+C", "CopyToClipboard", "Copy to the clipboard"},
      {"Ctrl+F", "FindText", "Find text"},
      {"Ctrl+G", "Group", "Group"},
      {"Ctrl+Shift+G", "Ungroup", "Ungroup"},
      {"Ctrl+H", "Hide", "Hide"},
      {"Ctrl+Alt+H", "Show", "Show everything hidden"},
      {"Ctrl+Shift+H", "ShowSelected", "Show some hidden objects"},
      {"Ctrl+I", "Insert", "Insert a block"},
      {"Ctrl+J", "Join", "Join"},
      {"Ctrl+L", "Lock", "Lock"},
      {"Ctrl+Alt+L", "Unlock", "Unlock everything"},
      {"Ctrl+Shift+L", "UnlockSelected", "Unlock some objects"},
      {"Ctrl+M", "MaxViewport", "Maximise or restore the active view"},
      {"Ctrl+N", "New", "New file"},
      {"Ctrl+O", "Open", "Open a file"},
      {"Ctrl+P", "Print", "Print"},
      {"Ctrl+Q", "Exit", "Close " AK_APP_NAME},
      {"Ctrl+S", "Save", "Save"},
      {"Ctrl+T", "Trim", "Trim"},
      {"Ctrl+Shift+S", "Split", "Split"},
      {"Ctrl+V", "Paste", "Paste"},
      {"Ctrl+W", "Zoom Window", "Zoom to a dragged rectangle"},
      {"Ctrl+Shift+E", "Zoom Extents", "Zoom to everything in the active view"},
      {"Ctrl+Alt+E", "Zoom All", "Zoom to everything in every view"},
      {"Ctrl+X", "Cut", "Cut to the clipboard"},
      {"Ctrl+Y", "Redo", "Redo"},
      {"Ctrl+Z", "Undo", "Undo"},
      {"Ctrl+Alt+W", "SetDisplayMode Wireframe", "Wireframe"},
      {"Ctrl+Alt+S", "SetDisplayMode Shaded", "Shaded"},
      {"Ctrl+Alt+R", "SetDisplayMode Rendered", "Rendered"},
      {"Ctrl+Alt+G", "SetDisplayMode Ghosted", "Ghosted"},
      {"Ctrl+Alt+X", "SetDisplayMode XRay", "X-ray"},
      {"Delete", "Delete", "Delete the selection"},
  };
  return k;
}

}  // namespace

Chord parseChord(const std::string& s) {
  Chord c;
  std::stringstream ss(s);
  std::string part;
  while (std::getline(ss, part, '+')) {
    std::string p = lower(part);
    if (p == "ctrl") c.ctrl = true;
    else if (p == "shift") c.shift = true;
    else if (p == "alt") c.alt = true;
    else
      for (auto& k : namedKeys())
        if (lower(k.name) == p) c.key = k.key;
  }
  return c;
}

bool Chord::pressed() const {
  const auto& io = ImGui::GetIO();
  return key != ImGuiKey_None && ctrl == io.KeyCtrl && shift == io.KeyShift && alt == io.KeyAlt && ImGui::IsKeyPressed(key, false);
}

std::string chordNow() {
  const auto& io = ImGui::GetIO();
  for (auto& k : namedKeys())
    if (ImGui::IsKeyPressed(k.key, false)) return std::string(io.KeyCtrl ? "Ctrl+" : "") + (io.KeyShift ? "Shift+" : "") + (io.KeyAlt ? "Alt+" : "") + k.name;
  return "";
}

const std::vector<Shortcut>& App::shortcuts() {
  if (shortcuts_.empty()) {
    shortcuts_ = defaultShortcuts();
    for (auto& [chord, cmd] : keyOverrides_) {
      bool found = false;
      for (auto& s : shortcuts_)
        if (lower(s.chord) == lower(chord)) s.command = cmd, s.about = "", found = true;
      if (!found) shortcuts_.push_back({chord, cmd, ""});
    }
  }
  return shortcuts_;
}

// ---- app commands -----------------------------------------------------------------------------

const std::vector<AppCommand>& App::appCommands() {
  using V = std::vector<std::string>;
  const V views{"Top", "Front", "Right", "Perspective", "Bottom", "Back", "Left"};
  const V sides{"Left", "Right", "Up", "Down"};
  static const std::vector<AppCommand> list = {
      {"PushPullMode", "SketchUp-style drawing and push/pull on the 3D screen, on or off", "", {}, ""},
      {"PushPullTool", "Start a tool of the Push Pull mode: Line, Rectangle, PushPull, Move and the rest", "", {}, ""},
      {"Sculpt", "Sculpt the selected mesh with brushes (ZBrush-style), or leave it; the work stays either way", "", {}, ""},
      {"SculptBrush", "Sculpt with a brush: Standard, Clay, Move, DamStandard and the rest", "", {}, ""},
      {"SculptDone", "Leave sculpting; the work stays", "", {}, ""},
      {"SculptCancel", "Put the mesh back as it was when sculpting was entered; Undo brings the work back", "", {}, ""},
      {"SculptSize", "Draw Size of the sculpt brush, in pixels", "", {}, ""},
      {"Sculptris", "Sculptris Pro: add and remove triangles under the brush", "", {}, ""},
      {"PolyFrame", "Show the faces of the sculpted mesh (Shift+F)", "", {}, ""},
      {"Polycount", "Raise or lower the sculpted mesh to a number of triangles", "", {}, ""},
      {"SDivLower", "Sculpt on the next coarser level (Shift+D)", "", {}, ""},
      {"SDivHigher", "Sculpt on the next finer level (D)", "", {}, ""},
      {"SDivLevel", "Sculpt on a level by its number, 1 is the coarsest", "", {}, ""},
      {"SDivDeleteLower", "Delete the levels below this one", "", {}, ""},
      {"SDivDeleteHigher", "Delete the levels above this one", "", {}, ""},
      {"SculptOffset", "Move the sculpted surface out, or in with a distance below zero", "", {}, ""},
      {"SculptThickness", "Give the sculpted surface a wall, or hollow a closed shape", "", {}, ""},
      {"SculptCut", "Cut the sculpted mesh with a flat plane and close the cut", "", {}, ""},
      {"SculptCapFlat", "Close the sculpted mesh's openings with flat faces", "", {}, ""},
      {"Materials", "Materials panel: make, edit and assign materials", "", {}, ""},
      {"MaterialLibrary", AK_APP_NAME "'s own materials", "", {}, ""},
      {"SnapToSubDObject", "Object snaps on SubD objects on or off", "", {}, ""},
      {"SubDFaceEdgeVertexToggle", "Ctrl+Shift+click picks faces, edges, points or all of them", "", {}, ""},
      {"GumballAutoReset", "Whether the gumball goes back to its own directions after a turn", "", {}, ""},
      {"GumballDynamicRelocate", "The next gumball drag moves the gumball alone", "", {}, ""},
      {"GumballScaleMode", "Typed sizes at the gumball's scale squares: a factor or a size", "Scale by", {"Relative", "Absolute"}, "Relative"},
      {"DragCopy", "Whether dragging objects leaves the originals", "", {}, ""},
      {"SwapView", "Two views change places", "", {}, ""},
      {"ShadeSelected", "Show the selected objects shaded in every view, or as the view does", "", {}, ""},
      {"BackgroundBitmap", "A picture behind a view that stays still", "Picture behind the view", {"Place", "Gray", "Remove"}, "Place"},
      {"Menus", "Show or hide the menus along the top", "", {}, ""},
      {"ToolbarReset", "Menus, toolbars and panels as they were at first", "", {}, ""},
      {"ToolbarLock", "Whether toolbars can be moved", "", {}, ""},
      {"ExportRuiFile", "Save the toolbars, with your changes, to a file for another computer", "", {}, ""},
      {"ImportToolbars", "Take the toolbars from a file that ExportRuiFile saved", "", {}, ""},
      {"AcadSchemes", "How closely curves are followed when saving DXF for AutoCAD", "Curves", {"Fine", "Default", "Coarse"}, "Default"},
      {"SelNamedViewWidget", "Show where each named view looks from; click one to go there", "", {}, ""},
      {"PopupToolbar", "A toolbar as a list at the cursor", "", {}, ""},
      {"Containers", "Show or hide the tools on the left and the panels on the right", "Show or hide", {"Left", "Right", "Show", "Hide"}, "Right"},
      {"Linetypes", "The linetypes: see them and give one to objects", "", {}, ""},
      {"ContentFilter", "Find materials in the library", "", {}, ""},
      {"DownloadLibraryTextures", "The library's textures come with " AK_APP_NAME, "", {}, ""},
      {"SelMappingWidget", "Handles of the texture mapping of the selection", "", {}, ""},
      {"DecimalPoint", "Decimal point or comma in dimensions", "Decimal mark", {"Point", "Comma"}, "Point"},
      {"LoadScript", "Run a Python file", "", {}, ""},
      {"RunScript", "Run a Python file", "", {}, ""},
      {"Run", "Open a file, folder or program", "", {}, ""},
      {"Reset", "Snaps, filters, gumball and toolbars as they were at first", "Put everything back as it was at first?", {"Yes", "No"}, "No"},
      {"MappingWidget", "Handles to move, turn and size the texture mapping of the selection", "", {}, ""},
      {"MappingWidgetOff", "Hide the texture mapping handles", "", {}, ""},
      {"UVEditor", "Move, turn and size the pieces of unwrapped textures", "", {}, ""},
      {"Libraries", "The library of ready materials", "", {"MaterialLibrary"}, ""},
      {"AnnotationStyles", "How dimensions and text look: fonts, arrows, units", "", {}, ""},
      {"BlockManager", "Blocks: insert, rename, edit, delete", "", {}, ""},
      {"Layout", "Make a new layout page", "", {}, ""},
      {"Layouts", "The Layouts panel", "", {}, ""},
      {"LayoutProperties", "Name, size, margins and text of the open layout", "", {}, ""},
      {"ImportLayout", "Bring layouts in from another file", "", {}, ""},
      {"NextPage", "Go to the next layout", "", {}, ""},
      {"PreviousPage", "Go to the layout before", "", {}, ""},
      {"Print", "Print layouts to a PDF", "", {}, ""},
      {"LayerStateManager", "Save and bring back sets of layer settings", "", {}, ""},
      {"PrintDisplay", "Show print colours and widths in the views", "Print display", {"On", "Off", "Toggle", "Color"}, "Toggle"},
      {"LinetypeDisplay", "Show dashed linetypes in the views", "", {}, ""},
      {"Zoom", "Zoom the active view", "Drag a window to zoom, or", {"All", "Extents", "Selected", "Window", "Target", "Factor", "In", "Out"}, "Window"},
      {"Pan", "Slide the active view", "Pan", {"Left", "Right", "Up", "Down", "In", "Out"}, ""},
      {"RotateView", "Turn the view", "Turn the view", sides, ""},
      {"RotateCamera", "Turn the camera", "Turn the camera", sides, ""},
      {"SetView", "Look from a standard side", "View", views, ""},
      {"Scene", "Keep how the model looks now, and go back to it", "Scene", {"Save", "Update", "Restore", "Next", "Previous", "Play", "Stop", "Rename", "Delete", "List"}, "Save"},
      {"Scenes", "Show the Scenes panel", "", {}, ""},
      {"NamedView", "Save and bring back views", "Named view", {"List", "Save", "Restore", "Delete"}, "List"},
      {"SetDisplayMode", "How the active view is drawn", "Display mode", {"Wireframe", "Shaded", "Rendered", "Ghosted", "XRay"}, "Shaded"},
      {"SetActiveViewport", "Make a view active", "View", {"Top", "Front", "Right", "Perspective"}, ""},
      {"SetMaximizedViewport", "Maximise a view", "View", {"Top", "Front", "Right", "Perspective"}, ""},
      {"GumballAlignment", "What the gumball lines up with", "Align the gumball to", {"CPlane", "Object", "World", "View", "Cycle"}, "Object"},
      {"SetSnap", "Grid snap on or off", "Grid snap", {"On", "Off", "Toggle"}, "Toggle"},
      {"SnapSize", "Grid snap spacing", "Grid snap spacing in mm", {}, "1"},
      {"OrthoAngle", "Angle that Ortho holds to", "Ortho angle in degrees", {}, "90"},
      {"NudgeStep", "How far Alt+arrow keys move objects", "Nudge step in mm", {}, "1"},
      {"ZoomLens", "Lens length of the perspective view", "Lens length in mm", {}, "50"},
      {"PerspectiveAngle", "Opening angle of the perspective view", "Angle in degrees", {}, "35"},
      {"Isometric", "Isometric view", "", {}, ""},
      {"Plan", "Look straight down on the construction plane", "", {}, ""},
      {"Parallel", "Parallel projection", "", {}, ""},
      {"Perspective", "Perspective projection", "", {}, ""},
      {"UndoView", "Previous view", "", {}, ""},
      {"RedoView", "Next view", "", {}, ""},
      {"ZoomNaked", "Zoom to open edges", "", {}, ""},
      {"MoveTargetToObjects", "Turn the view about the selection", "", {}, ""},
      {"MaxViewport", "Maximise or restore the active view", "", {}, ""},
      {"4View", "Back to four views", "", {}, ""},
      {"NextViewport", "Next view", "", {}, ""},
      {"PrevViewport", "Previous view window", "", {}, ""},
      {"LockViewport", "Hold the view still", "", {}, ""},
      {"SynchronizeViews", "Line up the parallel views", "", {}, ""},
      {"CopyCPlaneToAll", "Use this construction plane in every view", "", {}, ""},
      {"SynchronizeCPlanes", "Use this construction plane in every view", "", {}, ""},
      {"ToggleLeftSidebar", "Tools on the left on or off", "", {}, ""},
      {"ToggleRightSidebar", "Panels on the right on or off", "", {}, ""},
      {"Fullscreen", "Fill the screen", "", {}, ""},
      {"Grid", "Grid lines on or off", "", {}, ""},
      {"Shade", "Shading on or off in the active view", "", {}, ""},
      {"Camera", "Show the perspective camera in the other views", "", {}, ""},
      {"ShowDir", "Show directions", "", {}, ""},
      {"ShowDirOff", "Hide directions", "", {}, ""},
      {"ShowEnds", "Show curve ends", "", {}, ""},
      {"ShowEndsOff", "Hide curve ends", "", {}, ""},
      {"Ortho", "Ortho on or off", "", {}, ""},
      {"Planar", "Stay level with the last point, on or off", "", {}, ""},
      {"Osnap", "Object snaps on or off", "", {}, ""},
      {"DisableOsnap", "Object snaps on or off", "", {}, ""},
      {"Snap", "Grid snap on or off", "", {}, ""},
      {"SnapToOccluded", "Snap to points behind surfaces", "", {}, ""},
      {"Crosshair", "Crosshair across the view on or off", "", {}, ""},
      {"Gumball", "Gumball on or off", "", {}, ""},
      {"SelectionFilter", "Selection filter on or off", "", {}, ""},
      {"SelectionFilterToggle", "Selection filter on or off", "", {}, ""},
      {"SelectionFilterEnable", "Selection filter on or off", "", {}, ""},
      {"SelectionFilterEdges", "Edge picking on or off", "", {}, ""},
      {"SelectionFilterFaces", "Face picking on or off", "", {}, ""},
      {"ViewCaptureToFile", "Save a picture of the view: file.png or .jpg, 1920x1080, Transparent, NoGrid, NoAxes; of the page when a layout is open", "", {}, ""},
      {"SketchOnView", "Freeze the view and sketch over it", "", {}, ""},
      {"SketchBoard", "Go to the Sketch screen", "", {}, ""},
      {"CommandHistory", "Command history window", "", {}, ""},
      {"CommandList", "How many commands there are", "", {}, ""},
      {"Help", "Commands and keys", "", {}, ""},
      {"Repeat", "Run the last command again", "", {}, ""},
      {"SelWindow", "Pick what lies wholly inside a rectangle", "", {}, ""},
      {"SelCrossing", "Pick what a rectangle holds or touches", "", {}, ""},
      {"SelRectangular", "Pick with a rectangle", "Take what is", {"Window", "Crossing", "InvertWindow", "InvertCrossing"}, "Window"},
      {"SelCircular", "Pick with a circle", "Take what is", {"Window", "Crossing", "InvertWindow", "InvertCrossing"}, "Window"},
      {"SelFence", "Pick what a line crosses", "", {}, ""},
      {"Lasso", "Pick by drawing round things", "Take what is", {"Crossing", "Window", "InvertWindow", "InvertCrossing"}, "Crossing"},
      {"SelBrush", "Pick by painting over things", "Width of the brush in pixels", {}, "24"},
      {"SelBrushPoints", "Pick points by painting over them", "Width of the brush in pixels", {}, "24"},
      {"Sketch", "Draw a curve freehand, on a surface or the construction plane", "The curve is", {"Open", "Closed"}, "Open"},
      {"NamedSelections", "Keep selections and bring them back", "", {}, ""},
      {"PtOffSelected", "Hide the control points of the picked objects", "", {}, ""},
      {"HidePt", "Hide the picked control points", "", {}, ""},
      {"ShowPt", "Show hidden control points again", "", {}, ""},
      {"InvertPt", "Pick the other control points", "", {}, ""},
      {"SelConnected", "Also pick the control points beside the picked ones", "", {}, ""},
      {"SelControlPointRegion", "Pick every control point between the picked ones", "", {}, ""},
      {"DollyZoom", "Change the lens and keep the size of what is looked at", "Lens length in mm", {}, "50"},
      {"NextOrthoViewport", "Next parallel view", "", {}, ""},
      {"NextPerspectiveViewport", "Next perspective view", "", {}, ""},
      {"ZoomEnds", "Zoom to the ends of the selected curves, one after another", "", {}, ""},
      {"SetZoomExtentsBorder", "How much Zoom Extents leaves free", "Times the size of the model", {}, "1.1"},
      {"OrientCameraToSrf", "Look square onto the selected surface", "", {}, ""},
      {"ViewClippingSections", "Look square onto what a clipping plane cuts", "", {}, ""},
      {"CopyCPlaneSettingsToAll", "Show the grid in every view as in this one", "", {}, ""},
      {"SelControlPoint", "Pick every control point that shows", "", {}, ""},
      {"GradientView", "A backdrop that goes from dark to light", "", {}, ""},
      {"OpenURL", "Open a web page in your browser", "Address", {}, ""},
      {"FileExplorer", "Open the folder of this file", "", {}, ""},
      {"3View", "Three views", "", {}, ""},
      {"SplitViewportHorizontal", "Split the view: one above the other", "", {}, ""},
      {"SplitViewportVertical", "Split the view: side by side", "", {}, ""},
      {"NewViewport", "One more view beside the active one", "", {}, ""},
      {"NewFloatingViewport", "One more view in a window of its own", "", {}, ""},
      {"ToggleFloatingViewport", "Take the view into its own window, or back", "", {}, ""},
      {"CloseViewport", "Close the active view", "", {}, ""},
      {"NextViewportToTop", "Bring the next view window to the front", "", {}, ""},
      {"BringViewportToTop", "Bring the active view window to the front", "", {}, ""},
      {"PushViewportToBack", "Put the view window behind the others", "", {}, ""},
      {"ViewportProperties", "Lens, camera and target of the active view", "", {}, ""},
      {"CopyViewportToDetail", "A detail that shows what a view shows: the selected ones, or a new one", "Which view", {"Top", "Front", "Right", "Perspective"}, "Perspective"},
      {"CopyDetailToViewport", "Give the camera of a detail to a view of the model", "", {}, ""},
      {"TiltView", "Turn the picture about the line of sight", "Tilt", {"Left", "Right", "Level"}, ""},
      {"Turntable", "Keep the view turning", "Degrees a second", {}, "20"},
      {"WalkAbout", "Walk through the model with the arrow keys", "", {}, ""},
      {"ZoomNonManifold", "Zoom to edges with more than two faces", "", {}, ""},
      {"Zoom1To1", "Show things at their real size", "", {}, ""},
      {"Zoom1To1Calibrate", "Tell " AK_APP_NAME " how large the screen is", "Width of the " AK_APP_NAME " window in mm", {}, ""},
      {"Render", "Make a picture with real light and shadow", "", {}, ""},
      {"RenderPreview", "Make a quick picture", "", {}, ""},
      {"RenderArctic", "Make a picture with everything white", "", {}, ""},
      {"RenderWindow", "Make a picture of a part of the view", "", {}, ""},
      {"RenderPreviewWindow", "Make a quick picture of a part of the view", "", {}, ""},
      {"RenderInWindow", "Make a picture of a part of the view, in the view itself", "", {}, ""},
      {"RenderPreviewInWindow", "Make a quick picture of a part of the view, in the view itself", "", {}, ""},
      {"RenderBlowup", "Make a picture of a part of the view as large as a whole one", "", {}, ""},
      {"CloseRenderWindow", "Stop and close the picture", "", {}, ""},
      {"SaveRenderWindowAs", "Save the picture Render made", "", {}, ""},
      {"CopyRenderWindowToClipboard", "Copy the picture Render made", "", {}, ""},
      {"RenderOpenLastRendering", "Show the last picture Render made again", "", {}, ""},
      {"RenderOpenRenderImage", "Show a picture from a file in the Render window", "", {}, ""},
      {"Rendering", "Size and quality of pictures", "", {}, ""},
      {"Lights", "The lights of the model", "", {}, ""},
      {"BatchRenderNamedViews", "Make a picture of every named view", "", {}, ""},
      {"PlayAnimation", "Show the animation that was set up", "", {}, ""},
      {"RecordAnimation", "Make the pictures of the animation that was set up", "Pictures made as", {"View", "Render"}, "View"},
      {"ViewFirstFrame", "Go to the first picture of the animation", "", {}, ""},
      {"ViewLastFrame", "Go to the last picture of the animation", "", {}, ""},
      {"ViewNextFrame", "Go to the next picture of the animation", "", {}, ""},
      {"ViewPreviousFrame", "Go to the picture of the animation before", "", {}, ""},
      {"ViewFrameNumber", "Go to a picture of the animation", "Number of the picture", {}, "1"},
      {"SetSpotlightToView", "Put a spotlight where the camera is", "", {}, ""},
      {"SetViewToSpotlight", "Look out of a spotlight", "", {}, ""},
      {"EditLightByLooking", "Aim a light by looking out of it", "", {}, ""},
      {"ShowRenderMesh", "Show the mesh objects are drawn with", "", {}, ""},
      {"HideRenderMesh", "Hide the mesh objects are drawn with", "", {}, ""},
      {"ToggleRenderMesh", "Show or hide the mesh objects are drawn with", "", {}, ""},
      {"TriangulateRenderMeshes", "The meshes objects are drawn with are triangles", "", {}, ""},
      {"FlatShade", "Show every facet of the display", "", {}, ""},
      {"ShowZBuffer", "Show how far away things are", "", {}, ""},
      {"RefreshShade", "Make the pictures of the objects afresh", "", {}, ""},
      {"ClearAllMeshes", "Make the pictures of the objects afresh", "", {}, ""},
      {"ClearAnalysisMeshes", "Make the pictures of the objects afresh", "", {}, ""},
      {"ScreenCaptureToFile", "Save a picture of the whole window", "", {}, ""},
      {"ScreenCaptureToClipboard", "Copy a picture of the whole window", "", {}, ""},
      {"NamedCPlane", "Save and bring back construction planes", "Named construction plane", {"List", "Save", "Restore", "Delete"}, "List"},
      {"SaveClippingSectionCPlanes", "Keep a named construction plane for each clipping plane", "", {}, ""},
      {"SaveClippingSectionViews", "Keep a named view square to each clipping plane", "", {}, ""},
      {"MPlane", "A construction plane that moves with an object", "Construction plane of this view", {"Attach", "Detach"}, "Attach"},
      {"AutoAlignCPlane", "The construction plane follows what is selected", "", {}, ""},
      {"SmartTrack", "Lines through points you rest on hold the cursor", "", {}, ""},
      {"OrthoSnapToCPlaneZ", "Ortho also holds square to the construction plane", "", {}, ""},
      {"SnapToMeshes", "Object snaps on meshes on or off", "", {}, ""},
      {"SnapToMeshObject", "Object snaps on meshes on or off", "", {}, ""},
      {"CheckNewObjects", "Look over each new object for flaws", "", {}, ""},
      {"CullControlPolygon", "Hide control points that face away", "", {}, ""},
      {"SelectionFilterVertices", "Vertex picking on or off", "", {}, ""},
      {"DragStrength", "How far dragged objects go, in percent", "Percent of the mouse", {}, "100"},
      {"DragMode", "What dragged objects stay level with", "Drag level with", {"CPlane", "World", "View"}, "CPlane"},
      {"WindowLayout", "Bring back saved panels and views", "", {}, ""},
      {"SaveWindowLayout", "Keep the panels and views as they are now", "Name of the layout", {}, ""},
      {"DisplayCommandPrompt", "Command history above the prompt on or off", "", {}, ""},
      {"CommandPrompt", "Command history above the prompt on or off", "", {}, ""},
      {"Pause", "In a macro: wait for an answer", "", {}, ""},
      {"MultiPause", "In a macro: wait until the command ends", "", {}, ""},
      {"Enter", "In a macro: press Enter", "", {}, ""},
      {"EnterEnd", "In a macro: press Enter until the command ends", "", {}, ""},
      {"Cancel", "Stop the running command", "", {}, ""},
      {"Echo", "In a macro: show messages", "", {}, ""},
      {"NoEcho", "In a macro: keep messages back", "", {}, ""},
      {"SetRedrawOff", "In a macro: draw the views only at the end", "", {}, ""},
      {"SetRedrawOn", "In a macro: draw the views again", "", {}, ""},
      {"HighlightObjectLayers", "Say which layers the selected objects are on", "", {}, ""},
      {"ProjectOsnap", "Snaps go down onto the construction plane, on or off", "", {}, ""},
      {"SnapToLocked", "Snap to locked objects, on or off", "", {}, ""},
      {"ShowOsnap", "Object snap bar on or off", "", {}, ""},
      {"ViewportTabs", "Tabs under the views on or off", "", {}, ""},
      {"SetPlanar", "Stay level with the last point", "Planar", {"On", "Off", "Toggle"}, "Toggle"},
      {"SelectionFilterNone", "Clear the selection filter, so that everything can be picked", "", {}, ""},
      {"GumballReset", "Put a moved gumball back on its objects", "", {}, ""},
      {"GumballSettings", "Gumball options", "", {}, ""},
      {"Options", "Options for this file and for " AK_APP_NAME, "", {}, ""},
      {"OptionsPage", "Options for this file and for " AK_APP_NAME, "", {}, ""},
      {"NewWindow", "Another " AK_APP_NAME " window, for another file", "", {}, ""},
      {"ConnectAI", "Connect Claude, ChatGPT and other AI apps to " AK_APP_NAME, "", {}, ""},
      {"DocumentProperties", "Units, tolerance and other settings of this file", "", {}, ""},
      {"DocumentPropertiesPage", "Units, tolerance and other settings of this file", "", {}, ""},
      {"PropertiesPage", "Properties panel", "", {}, ""},
      {"DisplayProperties", "Display panel", "", {}, ""},
      {"DocumentText", "Keys and values kept with the file", "", {}, ""},
      {"Notes", "Notes kept with the file", "", {}, ""},
      {"MacroEditor", "Write and run lists of commands", "", {}, ""},
      {"Macros", "Write and run lists of commands", "", {}, ""},
      {"PopupMenu", "The round menu at the cursor", "", {}, ""},
      {"PopupPopular", "The commands you use most", "", {}, ""},
      {"ShowToolbar", "Bring a toolbar tab to the front", "Toolbar", {}, ""},
      {"Toolbar", "Bring a toolbar tab to the front", "Toolbar", {}, ""},
      {"Minimize", "Put the window away", "", {}, ""},
      {"Restore", "Window back to its size", "", {}, ""},
      {"EditPythonScript", "Python panel", "", {}, ""},
      {"AiAssistant", "The AI assistant beside the model: ask for things in your own words", "", {}, ""},
      {"AI", "The AI assistant beside the model", "", {}, ""},
      {"ScriptEditor", "Python panel", "", {}, ""},
      {"EditScript", "Python panel", "", {}, ""},
      {"RunPythonScript", "Run a Python file", "", {}, ""},
      {"SaveACopy", "Save under another name and go on in this file", "", {}, ""},
      {"SaveSmall", "Save", "", {}, ""},
      {"IncrementalSave", "Save as the next number: Chair 001, Chair 002", "", {}, ""},
      {"SaveAsTemplate", "New files start as this one", "", {}, ""},
      {"Revert", "Go back to the file as it was saved", "", {}, ""},
      {"Autosave", "Keep a copy of unsaved work", "Autosave", {"Now", "Recover", "Off", "5", "10", "20"}, "Now"},
      {"SetWorkingFolder", "The folder file names without one are in", "", {}, ""},
      {"OptionsExport", "Save " AK_APP_NAME "'s options as a file", "", {}, ""},
      {"OptionsImport", "Take options from a file", "", {}, ""},
      {"ImportRhinoShortcuts", "Bring in your keyboard shortcuts and aliases from Rhino", "", {}, ""},
      {"ReadCommandFile", "Run the commands in a text file", "", {}, ""},
      {"ViewCaptureToClipboard", "Copy a picture of the view", "", {}, ""},
      {"New", "New file", "", {}, ""},
      {"Open", "Open a file", "", {}, ""},
      {"Import", "Bring in a file", "", {}, ""},
      {"Save", "Save", "", {}, ""},
      {"SaveAs", "Save under another name", "", {}, ""},
      {"Export", "Export the selection, or everything", "", {}, ""},
      {"Exit", "Close " AK_APP_NAME, "", {}, ""},
      {"CopyToClipboard", "Copy the selection", "", {}, ""},
      {"Cut", "Cut the selection", "", {}, ""},
      {"Paste", "Paste what was copied", "", {}, ""},
      {"Properties", "Properties panel", "", {}, ""},
      {"Layer", "Layers panel", "", {}, ""},
      {"Grasshopper", "Run Grasshopper definitions through Rhino on this computer", "", {}, ""},
      {"KeyboardShortcuts", "The keys and what they do", "", {}, ""},
      {"PointsOn", "Control points on", "", {}, ""},
      {"SolidPtOn", "Corner points of solids and polysurfaces on, to drag", "", {}, ""},
      {"PointsOff", "Control points off", "", {}, ""},
      {"EditPtOn", "Edit points on: points on the curve itself", "", {}, ""},
      {"SelU", "Pick the whole U row of the picked control points", "", {}, ""},
      {"SelV", "Pick the whole V row of the picked control points", "", {}, ""},
      {"SelUV", "Pick both rows of the picked control points", "", {}, ""},
      {"NextU", "Pick the next control point in U", "", {}, ""},
      {"NextV", "Pick the next control point in V", "", {}, ""},
      {"PrevU", "Pick the control point before in U", "", {}, ""},
      {"PrevV", "Pick the control point before in V", "", {}, ""},
      {"AddNextU", "Also pick the next control point in U", "", {}, ""},
      {"AddNextV", "Also pick the next control point in V", "", {}, ""},
      {"AddPrevU", "Also pick the control point before in U", "", {}, ""},
      {"AddPrevV", "Also pick the control point before in V", "", {}, ""},
      {"Zebra", "Zebra stripes on surfaces", "", {}, ""},
      {"ZebraOff", "Zebra stripes off", "", {}, ""},
      {"EMap", "Environment map on surfaces", "", {}, ""},
      {"EMapOff", "Environment map off", "", {}, ""},
      {"CurvatureAnalysis", "Curvature colours on surfaces", "", {}, ""},
      {"CurvatureAnalysisOff", "Curvature colours off", "", {}, ""},
      {"DraftAngleAnalysis", "Draft angle colours", "", {}, ""},
      {"DraftAngleAnalysisOff", "Draft angle colours off", "", {}, ""},
      {"ShowEdges", "Show naked and non-manifold edges", "", {}, ""},
      {"ShowEdgesOff", "Hide naked edges", "", {}, ""},
      {"CurvatureGraph", "Curvature comb on curves", "", {}, ""},
      {"CurvatureGraphOff", "Curvature comb off", "", {}, ""},
  };
  return list;
}

const AppCommand* App::findAppCommand(const std::string& name) {
  std::string n = lower(name);
  for (auto& c : appCommands())
    if (lower(c.name) == n) return &c;
  return nullptr;
}

// Names that start with what was typed: model commands and app commands together, and only
// when there are none, names that contain it.
std::vector<std::string> App::completeCommand(const std::string& typed) {
  std::string t = lower(typed);
  std::vector<std::string> a, b;
  auto look = [&](const std::string& name) {
    std::string l = lower(name);
    if (l.rfind(t, 0) == 0) a.push_back(name);
    else if (l.find(t) != std::string::npos) b.push_back(name);
  };
  for (auto* c : CommandRegistry::instance().all()) look(c->name);
  for (auto& c : appCommands())
    if (!CommandRegistry::instance().find(c.name)) look(c.name);
  // Those used lately first, then the shortest.
  std::map<std::string, int> used;
  for (int i = std::max(0, int(history_.size()) - 60); i < int(history_.size()); ++i) used[history_[std::size_t(i)].substr(0, history_[std::size_t(i)].find(' '))] = i + 1;
  for (auto* r : {&a, &b})
    std::stable_sort(r->begin(), r->end(), [&](const std::string& x, const std::string& y) {
      const auto i = used.find(x), j = used.find(y);
      const int p = i == used.end() ? 0 : i->second, q = j == used.end() ? 0 : j->second;
      return p != q ? p > q : x.size() != y.size() ? x.size() < y.size() : x < y;
    });
  if (t.size() > 1 || a.empty()) a.insert(a.end(), b.begin(), b.end());
  if (auto k = aliasFor(typed)) a.insert(a.begin(), k->first);      // Enter runs the short name
  return a;
}

// Lines the window itself answers. `ask`: with no option given, offer them on the command line.
bool App::windowCommand(const std::string& line, bool ask) {
  std::string head = line.substr(0, line.find(' '));
  // With nothing selected these ask for their objects, as commands of the model do, instead of only saying so.
  static const std::set<std::string> forObjects{"curvaturegraph", "showdir", "showends", "cut", "copytoclipboard", "movetargettoobjects", "mappingwidget", "zoomends", "editlightbylooking"};
  if (ask && head == line && doc_.selection().empty() && subSel_.empty() && cpSel_.empty() && forObjects.count(lower(head))) {
    wantPoints_ = line;
    focusInput_ = true;
    return true;
  }
  if (ask && head == line)
    if (auto* c = findAppCommand(head); c && !c->ask.empty()) {
      asking_ = *c;
      if (c->name == "Zoom") zoomWindow_ = true;
      focusInput_ = true;
      return true;
    }
  try {
    return steelCommand(line) || ppCommand(line) || lastCommand(line) || renderCommand(line) || extraCommand(line) || moreCommand(line) || blockCommand(line) || notesCommand(line) || materialsUi_->command(line) || layoutCommand(line) || pointsCommand(line) || displayModeCommand(line) || viewCommand(line);
  } catch (const work::Cancelled&) {
    print(head + " cancelled");
  } catch (const std::exception& e) {
    print(head + ": " + e.what());
  } catch (const Standard_Failure&) {   // no std::exception: unseen, it would end the program
    print(head + ": the shape does not allow it");
  }
  return true;
}

// The answer to a window command's options ("Zoom", then "Extents").
void App::answerAsking(const std::string& text) {
  AppCommand c = *asking_;
  if (c.name == "Zoom All") {   // every view shows everything already; Selected narrows it
    asking_.reset();
    const std::string word = lower(text);
    if (word.empty() || std::string("extents").rfind(word, 0) == 0) return;
    if (std::string("selected").rfind(word, 0) == 0) return void(windowCommand("Zoom All Selected", false));
    input_ = text;
    return submitInput();
  }
  if (c.name == "Units" || c.name.rfind("Units ", 0) == 0) {
    // Enter alone leaves it to the window; a word that is no answer is the next command.
    const std::string word = lower(text);
    const bool first = c.name == "Units";
    if (first && word.empty()) return void(asking_.reset());
    if (first ? !unitFromName(word).has_value() : !(word.empty() || std::string("yes").rfind(word, 0) == 0 || std::string("no").rfind(word, 0) == 0)) {
      asking_.reset();
      showUnits_ = false;
      input_ = text;
      return submitInput();
    }
    if (first) {
      unitsTo_ = *unitFromName(word);
      asking_ = AppCommand{"Units " + word, "", "Scale the model, keeping every size? (Yes/No)", {"Yes", "No"}, "Yes"};
      return;
    }
  }
  std::string t = text.empty() ? c.def : text;
  if (t.empty() && dragsView()) return void(asking_.reset());   // Enter after dragging the view
  if (t.empty()) return print("Choose one of the options, or Esc to stop");
  if (!c.options.empty()) {
    std::string first = lower(t.substr(0, t.find(' ')));
    bool ok = false;
    for (auto& o : c.options)
      if (lower(o).rfind(first, 0) == 0) {
        t = o + (t.find(' ') == std::string::npos ? "" : t.substr(t.find(' ')));
        ok = true;
        break;
      }
    // Zoom takes a typed factor straight away.
    if (!ok && c.name == "Zoom" && std::atof(first.c_str()) > 0) t = "Factor " + first, ok = true;
    if (!ok) return print("Choose one of the options, or Esc to stop");
    std::string l = lower(t);
    if (c.name == "Zoom" && l == "all") {
      zoomWindow_ = false;
      print("Zoom All");
      windowCommand("Zoom All", false);
      asking_ = AppCommand{"Zoom All", "", "Extents or Selected", {"Extents", "Selected"}, "Extents"};
      return;
    }
    if (c.name == "Zoom" && l == "factor") {
      asking_ = AppCommand{"Zoom Factor", "", "Zoom factor", {}, "2"};
      return;
    }
    if (c.name == "Scene" && t.find(' ') == std::string::npos && (l == "save" || l == "restore" || l == "rename" || l == "delete" || l == "update")) {
      asking_ = AppCommand{"Scene " + t, "", l == "rename" ? "Its new name" : "Name of the scene", {}, l == "save" ? scenes::freeName(doc_) : l == "rename" ? "" : scenes_->current};
      return;
    }
    if ((c.name == "NamedCPlane" || c.name == "NamedView") && t.find(' ') == std::string::npos && l != "list") {
      asking_ = AppCommand{c.name + " " + t, "", c.name == "NamedView" ? "Name of the view" : "Name of the construction plane", {}, ""};
      return;
    }
  }
  asking_.reset();
  if (!(c.name == "Zoom" && lower(t) == "window")) zoomWindow_ = false;
  print(c.name + " " + t);
  windowCommand(c.name + " " + t, false);
}

// ---- keyboard ----------------------------------------------------------------------------------

void App::runShortcut(const std::string& command) {
  const bool busy = session_.status() == CommandSession::Status::Collecting;
  std::string head = lower(command.substr(0, command.find(' ')));
  if (busy) {
    // While a command runs, Ctrl+Z takes back its last point; view and snap keys still work.
    if (head == "undo") {
      if (!session_.takeBack()) print("Nothing to take back at this prompt (Esc ends the command)");
      return;
    }
    if (runInside(command)) return;
    session_.cancel();
    dropPicked();
  }
  asking_.reset();
  zoomWindow_ = false;
  if (sculptIntercept(command)) return void(history_.push_back(command));
  // A bare name asks for its options, whether it came from a menu, a key or a button; what starts with a drag just starts.
  static const std::set<std::string> go{"selrectangular", "selcircular", "lasso", "selbrush", "selbrushpoints", "sketch", "turntable", "backgroundbitmap", "printdisplay"};
  // A right click runs these again, as it does when they are typed.
  static const std::set<std::string> again{"pointson", "editpton", "solidpton", "curvaturegraph", "render", "renderpreview", "showdir", "lasso", "selcircular", "selfence", "selbrush"};
  if (again.count(head)) remember(command);
  if (windowCommand(command, !go.count(head))) {
    history_.push_back(command);
    return;
  }
  if (!CommandRegistry::instance().find(command.substr(0, command.find(' ')))) {
    print(command + " is not in " AK_APP_NAME "'s 3D side yet");
    return;
  }
  if (command.find(' ') == std::string::npos) startCommand(command);
  else runCommandLine(command);
}

void App::handleKeys() {
  ImGuiIO& io = ImGui::GetIO();
  // The Layers and Layouts panels have the keys while in front: F2 renames there, Delete deletes layers.
  if (layersUi_->takesKeys() || layoutsUi_->takesKeys() || takingKey_) return;
  // Esc shuts an open menu or list before it means anything else.
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ImGui::GetCurrentContext()->OpenPopupStack.Size > 0) {
    ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->OpenPopupStack.Size - 1, true);
    return;
  }
  // A tap of Alt (down and up again quickly) turns a drag into a copy.
  const bool altPressed = ImGui::IsKeyPressed(ImGuiKey_LeftAlt, false) || ImGui::IsKeyPressed(ImGuiKey_RightAlt, false);
  const bool altReleased = ImGui::IsKeyReleased(ImGuiKey_LeftAlt) || ImGui::IsKeyReleased(ImGuiKey_RightAlt);
  if (altPressed) altDownAt_ = ImGui::GetTime();
  altTapped_ = altReleased && ImGui::GetTime() - altDownAt_ < 0.4;
  // A tap of Ctrl with nothing else pressed remembers a point for SmartTrack.
  const bool ctrlPressed = ImGui::IsKeyPressed(ImGuiKey_LeftCtrl, false) || ImGui::IsKeyPressed(ImGuiKey_RightCtrl, false);
  const bool ctrlReleased = ImGui::IsKeyReleased(ImGuiKey_LeftCtrl) || ImGui::IsKeyReleased(ImGuiKey_RightCtrl);
  if (ctrlPressed) ctrlDownAt_ = ImGui::GetTime(), ctrlClean_ = true;
  if (ctrlClean_ && io.KeyCtrl) {
    bool other = ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2) || io.KeyShift || io.KeyAlt;
    for (int key = ImGuiKey_NamedKey_BEGIN; key <= ImGuiKey_KeypadEqual && !other; ++key)
      other = key != ImGuiKey_LeftCtrl && key != ImGuiKey_RightCtrl && ImGui::IsKeyDown(ImGuiKey(key));
    if (other) ctrlClean_ = false;
  }
  ctrlTapped_ = ctrlReleased && ctrlClean_ && ImGui::GetTime() - ctrlDownAt_ < 0.35;
  // A gumball or objects being dragged take what is typed.
  if (gumballDragKeys() || objectDragKeys()) return;
  gumballTypeAhead();

  // Typing goes to the command line unless another box has the keys.
  const bool otherBox = io.WantTextInput && !cmdActive_;
  const bool cmdFree = !otherBox && input_.empty();

  if (persona_ == Persona::Structural && steelKeyPress(otherBox, cmdFree)) return;
  sculptEsc_ = sculpting() && sculptHolds();   // Esc lets go of what is under way before it leaves the sculpt
  sculptKeys(cmdFree);  // before the command line's box sees the letters
  ppKeys(cmdFree);


  auto pressed = [&](const Shortcut& s) {
    Chord c = parseChord(s.chord);
    if (c.key == ImGuiKey_None || c.ctrl != io.KeyCtrl || c.shift != io.KeyShift || c.alt != io.KeyAlt) return false;
    bool function = c.key >= ImGuiKey_F1 && c.key <= ImGuiKey_F12;
    if (otherBox && !function) return false;
    // With text on the command line these keys edit it.
    bool edits = c.key == ImGuiKey_Delete || c.key == ImGuiKey_Home || c.key == ImGuiKey_End ||
                 (c.ctrl && !c.shift && !c.alt &&
                  (c.key == ImGuiKey_A || c.key == ImGuiKey_C || c.key == ImGuiKey_V || c.key == ImGuiKey_X ||
                   c.key == ImGuiKey_Z || c.key == ImGuiKey_Y));
    if (edits && !cmdFree) return false;
    if (c.key == ImGuiKey_Tab && !c.ctrl && !c.alt && (!cmdFree || pointWanted() || session_.status() == CommandSession::Status::Collecting)) return false;
    if (c.key == ImGuiKey_Delete && doc_.selection().empty() && subSel_.empty() && cpSel_.empty()) return false;
    return ImGui::IsKeyPressed(c.key, false);
  };
  bool took = false;
  for (auto& s : shortcuts())
    if (!took && !s.command.empty() && pressed(s)) {
      took = true;
      shortcutTaken_ = io.KeyCtrl;  // else Ctrl+V pastes text into the command line as well as objects
      if (pp_ && pp_->switched) ppSwitch(), pp_->switched = false;  // that Ctrl was for the shortcut
      runMacro(s.command);
      // Nothing selected: all of them, without asking, so that a stray Tab leaves no command waiting.
      if (lower(s.command) == "subddisplaytoggle" && session_.status() == CommandSession::Status::Collecting) session_.enter();
      break;
    }

  if (cmdFree && !radialOpen_) {
    // Tab: hold the direction from the last point; again for a circle; again to let go.
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !io.KeyCtrl && !io.KeyAlt && pointWanted()) pressTab();
    // Arrow keys turn a perspective view and slide a parallel one; with Alt they nudge objects.
    double x = 0, y = 0, z = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) x = -1;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) x = 1;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) y = 1;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) y = -1;
    if (!took && ImGui::IsKeyPressed(ImGuiKey_PageUp)) z = 1;
    if (!took && ImGui::IsKeyPressed(ImGuiKey_PageDown)) z = -1;
    if (walking_ && !io.KeyAlt) x = y = z = 0;  // WalkAbout has the arrows (extra_commands.cpp)
    if (pushPulling() && !io.KeyAlt && !io.KeyCtrl) x = y = 0;  // Push Pull locks a direction with them
    if (x != 0 || y != 0 || z != 0) {
      ViewPanel& v = views_[activeView_];
      // Arrows alone nudge where that is chosen and something is there to move; Alt then turns the view.
      const bool picked = !doc_.selection().empty() || !cpSel_.empty() || !subSel_.empty();
      const bool nudging = prefs_.nudgeKeys == 1 && picked ? !io.KeyAlt : prefs_.nudgeKeys == 0 && io.KeyAlt;
      if (nudging) {
        if (session_.status() != CommandSession::Status::Collecting) nudge(x, y, z);
      } else if (!v.locked) {
        if (ImGui::GetTime() - v.lastWheelSave > 0.8) saveView(v);
        v.lastWheelSave = ImGui::GetTime();
        double h = std::max(1.f, v.size.y);
        const double slide = h * prefs_.panStep / 100 * (prefs_.panReverse ? -1 : 1);
        const double turn = prefs_.rotateStep / 0.4 * (prefs_.rotateReverse ? -1 : 1);  // orbit() takes pixels of 0.4 degrees
        if (z != 0) v.cam.zoom(z > 0 ? 1 / prefs_.zoomFactor : prefs_.zoomFactor);
        else if (v.cam.kind == render::ViewKind::Perspective && !io.KeyShift) orbitView(v, x * turn, y * turn);
        else v.cam.pan(-x * slide, y * slide, h);
      }
    }
  }

  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (objDrag_.armed) {
      objDrag_ = ObjDrag{};
      dragButton_ = -1;
      dragging_ = false;
    } else if (gumball_.active >= 0) {
      gumball_.active = Gumball::None;
    } else if (shape_.kind != ShapePick::None) {
      shape_ = ShapePick{};
    } else if (asking_ || zoomWindow_) {
      asking_.reset();
      zoomWindow_ = false;
    } else if (session_.status() == CommandSession::Status::Collecting) {
      session_.cancel();
    } else if (!wantPoints_.empty()) {
      wantPoints_.clear();
      doc_.clearSelection();
    } else if (!otherBox) {
      if (!cpSel_.empty()) cpSel_.clear();
      else if (!pointsOn_.empty()) pointsCommand("PointsOff");
      subSel_.clear();
      doc_.clearSelection();
      if (sculpting() && input_.empty() && !sculptEsc_) sculptLeave(true);
    }
    input_.clear();
  }

  // The command line takes the keys whenever nothing else needs them, as in Rhino. The keys go
  // by what has them at this moment, so nothing typed quickly after a click or Enter is lost.
  const bool popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  if (!popup && !ImGui::IsAnyItemActive() && !gumball_.typedOpen && !layersUi_->inFront() && !layoutsUi_->inFront()) {
    std::string typed;
    if (!io.KeyCtrl)
      for (ImWchar c : io.InputQueueCharacters) appendUtf8(typed, c);
    io.InputQueueCharacters.resize(0);
    feedTyped(typed);
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) enterAt_ = ImGui::GetFrameCount(), submitInput();
    focusInput_ = true;
    cursorToEnd_ = true;
  }
}

void App::appendUtf8(std::string& to, unsigned c) {
  if (c < 32 || c == 127 || c >= 0x10000) return;
  if (c < 0x80) to += char(c);
  else if (c < 0x800) (to += char(0xC0 | (c >> 6))) += char(0x80 | (c & 0x3F));
  else ((to += char(0xE0 | (c >> 12))) += char(0x80 | ((c >> 6) & 0x3F))) += char(0x80 | (c & 0x3F));
}

// Characters typed while the command box could not take them itself, in their order.
void App::feedTyped(const std::string& text) {
  for (char c : text) {
    if (c == ' ' && spaceSubmits()) submitInput();
    else input_ += c;
  }
}

// Does Space end what is typed, as Enter does? Not inside free text, and not after a window
// command that takes words of its own ("NamedView Save front elevation").
bool App::spaceSubmits() const {
  if (asking_) return asking_->options.empty() ? asking_->name.rfind("NamedView", 0) != 0 && asking_->name.rfind("Scene ", 0) != 0 : input_.find(' ') == std::string::npos;
  if (session_.status() == CommandSession::Status::Collecting) {
    if (session_.wantsOptionText()) return false;
    auto* in = session_.currentInput();
    return !in || in->kind != InputKind::Text;
  }
  if (input_.empty()) return true;
  // These take a word or a number after them: SculptBrush Clay.
  static const std::set<std::string> withWord{"sculptbrush", "sculptsize", "brushfalloff", "automask", "planeoffset", "savebrush", "loadbrush", "deletebrush", "pushpulltool"};
  if (withWord.count(lower(input_))) return false;
  if (input_.find(' ') != std::string::npos) return false;
  // GrasshopperSet, GrasshopperOpen and the like take words on the same line.
  if (auto* c = CommandRegistry::instance().find(input_)) return c->group != "Grasshopper" || c->name == "Grasshopper";
  if (findAppCommand(input_) || aliasFor(input_)) return true;
  // A partly typed name: Space takes the suggestion, as Enter does.
  for (const std::string& name : const_cast<App*>(this)->completeCommand(input_))
    return name.size() >= input_.size() && lower(name).rfind(lower(input_), 0) == 0;
  return false;
}

// ---- windows: help, history, shortcuts --------------------------------------------------------

void App::helpWindow() {
  if (!showHelp_) return;
  ImGui::SetNextWindowSize({620 * ImGui::GetFontSize() / 13.0f, 460 * ImGui::GetFontSize() / 13.0f}, ImGuiCond_Appearing);
  if (ImGui::Begin("Help", &showHelp_, ImGuiWindowFlags_NoCollapse)) {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find", "Find a command", &helpFind_);
    ImGui::BeginChild("list");
    std::string f = lower(helpFind_);
    if (ImGui::BeginTable("cmds", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
      ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch, 0.28f);
      ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch, 0.52f);
      ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 0.20f);
      ImGui::TableHeadersRow();
      auto row = [&](const std::string& name, const std::string& help) {
        if (!f.empty() && lower(name).find(f) == std::string::npos && lower(help).find(f) == std::string::npos) return;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) startCommand(name);
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", help.c_str());
        ImGui::TableNextColumn();
        for (auto& s : shortcuts())
          if (lower(s.command) == lower(name)) ImGui::TextUnformatted(s.chord.c_str());
      };
      for (auto* c : CommandRegistry::instance().all()) row(c->name, c->help);
      for (auto& c : appCommands())
        if (!CommandRegistry::instance().find(c.name)) row(c.name, c.help);
      ImGui::EndTable();
    }
    ImGui::EndChild();
  }
  ImGui::End();
}

void App::historyWindow() {
  if (!showHistory_) return;
  ImGui::SetNextWindowSize({620 * ImGui::GetFontSize() / 13.0f, 400 * ImGui::GetFontSize() / 13.0f}, ImGuiCond_Appearing);
  if (ImGui::Begin("Command history", &showHistory_, ImGuiWindowFlags_NoCollapse)) {
    std::string all;
    for (auto& l : log_) all += l + "\n";
    if (ImGui::Button("Copy all")) ImGui::SetClipboardText(all.c_str());
    ImGui::InputTextMultiline("##h", &all, {-1, -1}, ImGuiInputTextFlags_ReadOnly);
  }
  ImGui::End();
}

}  // namespace ak::app
