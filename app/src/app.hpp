// The Akriti desktop shell: personas, viewports, command line, panels.
// Kept thin on purpose: all modelling lives in akriti_core, so this layer can
// later be replaced (for example by Qt 6 or a touch UI) without touching geometry.
#pragma once

#include "beside.hpp"
#include "glass.hpp"
#include "toolbars.hpp"
#include "chord.hpp"
#include "draft/ui.hpp"
#include "gh_panel.hpp"
#include "node_editor.hpp"
#include "prefs.hpp"
#include "update_ui.hpp"
#include "snaps.hpp"

#include <akriti/graph.hpp>

#include <akriti/animation.hpp>
#include <akriti/commands.hpp>
#include <akriti/cursor.hpp>
#include <akriti/tracking.hpp>
#include <akriti/document.hpp>
#include <akriti/onefile.hpp>
#include <akriti/sheets.hpp>
#include <akriti/subd.hpp>
#include <akriti/scenes.hpp>
#include <akriti/render/viewport.hpp>

#include <TopoDS_Edge.hxx>
#include <gp_Trsf.hxx>

#include <imgui.h>

#include <array>
#include <map>
#include <set>
#include <deque>
#include <filesystem>
#include <optional>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

namespace ak::py {
class ScriptHost;
}

namespace ak::link {
class BimSync;
}

namespace ak::app {

class SketchScreen;
class LapinScreen;
class BimAddon;
class BimLibrary;

// Screen sizes below are for a 100% display; on a 200% one (a Surface) they double.
inline float uiPx() { return ImGui::GetFontSize() / 17.0f; }
// A setting's colour, for drawing over a view and for the renderer.
inline ImU32 ink(const Rgb& c, int alpha = 255) { return IM_COL32(c.r, c.g, c.b, alpha); }
inline Color asColor(const Rgb& c) { return {std::uint8_t(c.r), std::uint8_t(c.g), std::uint8_t(c.b)}; }
void selectWholeOnDoubleClick();  // after a text box: a double click takes 3.5, not only the 5

struct ViewPanel {
  std::string title;
  render::Camera cam;
  render::DisplayOptions opt;
  std::unique_ptr<render::ViewportRenderer> vr;
  ImVec2 pos{0, 0}, size{0, 0};
  int seenFrame = -1;                        // the last frame it was on screen
  ImVec2 titleSize{0, 0};                    // the corner its title takes
  ImGuiID canvasId = 0;                      // the item that takes its clicks
  bool fitPending = true;
  bool locked = false;                       // LockViewport: no orbit, pan or zoom
  std::vector<render::Camera> camUndo, camRedo;  // UndoView / RedoView
  std::optional<Plane> planeSeen;            // CPlane Undo / Redo: the plane at the last picture, and those before and after
  std::vector<std::optional<Plane>> planeUndo, planeRedo;
  render::Camera camBefore;                  // where it looked from at the last picture, and when that last changed
  double movedAt = -10;
  double lastWheelSave = -10;                // when a wheel zoom last saved the view
  // Screen quads of the text drawn last frame, for picking text objects.
  struct TextBox {
    ObjectId id;
    ImVec2 q[4];
  };
  std::vector<TextBox> textBoxes;
};

// The gumball (gumball.cpp): arrows move along an axis, arcs rotate about it, squares
// on the shafts scale, quarter squares move in a plane, dots past the tips extrude and
// the centre square moves freely on the construction plane.
struct Gumball {
  enum Handle { None = -1, MoveX, MoveY, MoveZ, RotX, RotY, RotZ, Free, ScaleX, ScaleY, ScaleZ, PlaneX, PlaneY, PlaneZ,
                ExtX, ExtY, ExtZ, Menu, Cut };
  int hover = None;
  int active = None;
  int view = -1;
  Vec3 centre;
  Vec3 axes[3];
  double size = 0;            // handle length in mm at the centre
  Vec3 anchor;                // where the drag started (model)
  double anchorParam = 0;     // along the axis, or angle in degrees
  Vec3 delta;                 // current move or extrusion
  double angle = 0;           // current rotation, degrees
  double turnTotal = 0, turnSeen = 0;  // a turn drag so far, past a half turn too, and the last pointer angle
  double factor = 1;          // current scale
  bool uniform = false;       // Shift-drag on a scale square: all three axes
  bool copy = false;          // Alt tapped while dragging: change a copy
  std::set<ObjectId> placedFor;   // the selection a moved gumball belongs to
  Vec3 placed;                // where Ctrl-drag put it
  int relocating = 0;         // this drag moves (1) or turns (2) the gumball alone
  bool ctrlAtPress = false, shiftAtPress = false, altAtPress = false;
  std::string typing;         // typed while dragging
  std::optional<double> fixed;  // ...and entered: the distance, angle step or factor held to
  int pending = None;         // a click that asks for a value, once it cannot be a double click
  double pendingAt = 0;
  bool typedCopy = false;     // Alt+click: the typed change goes to a copy
  bool menu = false;          // open the gumball menu at the next chance
  double half[3] = {0, 0, 0}; // half sizes of what it is on, along its axes
  std::set<ObjectId> framedFor;  // the frame below was worked out for these...
  std::uint64_t framedAt = ~std::uint64_t(0);  // ...at this state of the model
  int framedAlign = -1;
  Vec3 frameAxes[3], frameCentre, frameHalf;
  bool frameOwn = false;      // the frame is the object's own, not the view's
  bool canCut = false;        // a flat curve beside solids: the cut handle
  Vec3 cutDir;
  double hoverSince = 0;
  std::set<ObjectId> turnedFor;   // GumballAutoReset off: these keep the directions a turn left
  Vec3 turned[3];
  bool parts = false;         // on picked faces, edges or points, not whole objects
  bool extrudes = true;       // something here can be pulled out by the dot (not only solids)
  bool dragged = false;       // the mouse moved while pressed (else: typed value)
  ImVec2 pressAt{0, 0};
  std::vector<ObjectId> ids;
  std::set<ObjectId> skip;    // not snapped to while its own parts are dragged
  BBox box;
  // typed value after a click on a handle
  bool typedOpen = false;
  bool typedHasKeys = false;  // its box has the keys; until then they are put there for it
  bool typedEnter = false;    // Enter came before the box was up
  int typedHandle = None;
  bool typedUniform = false;
  std::string typed;
  ImVec2 typedAt{0, 0};
};

enum class GumballAlign { CPlane, World, Object, View };

// Which of the gumball's handles show (GumballSettings).
struct GumballHandles {
  bool move = true, rotate = true, scale = true, plane = true, extrude = true, cut = true, menu = true;
};

// Which kinds of object a click or a window can pick, like Rhino's selection filter.
struct SelectionFilter {
  bool on = true;  // off: everything can be picked
  bool points = true, curves = true, surfaces = true, polysurfaces = true, meshes = true, annotations = true;
  bool blocks = true, hatches = true, lights = true, subds = true, clouds = true;
  bool edges = true, faces = true, vertices = true;  // sub-objects for commands that take them
};

class AiScreen;

class LayersPanel;
class ReversePanel;
class MaterialsPanel;
struct RenderTools;  // render_tools.hpp
struct ScenesState;  // scenes_panel.hpp
struct SculptState;  // sculpt_state.hpp
class ScreenPicture;
struct PushPullState;  // pushpull_ui.hpp
struct PpInference;
enum class PpTool;
class LayoutsUi;
class PropertiesUi;
// A key and the command it runs; "Ctrl+Shift+E", "Zoom Extents".

// A command answered by the window (New, Zoom, Paste ...) and what it offers on the command line.
struct AppCommand {
  std::string name, help;
  std::string ask;                   // prompt when options are wanted; empty = runs at once
  std::vector<std::string> options;  // clickable; empty with `ask` set = a typed value
  std::string def;                   // what Enter picks
};

const std::vector<std::string>& fontFamilies();  // for lists of fonts (annotation_panel.cpp)

// The Structural screen's own keys: {chord, command line}.

class App {
  friend class AiScreen;  // ai_screen.hpp: AI apps and the AI tab
  friend class LayoutsUi;  // layout_view.cpp draws the page through the same views
  friend class PropertiesUi;  // properties_panel.cpp: the Properties pages

 public:
  App(render::Gpu& gpu, GLFWwindow* window);
  ~App();

  // Build the UI and render the viewports for one frame. Viewport textures are
  // drawn into before ImGui renders.
  void frame();
  bool quitRequested() const { return quit_; }
  // A file to write beside the window; false where that will not do. Called from the thread that heavy work runs on.
  bool takeBeside(const std::string& what, std::function<std::string()> fn);
  bool quitAsked() const;  // the question about unsaved work is up, or the program is about to end
  void goodbye();          // the last thing before the program ends
  // Keep copies of what is not saved; false when there was nothing. `mark` goes into their names,
  // `models` says whether every changed model has its copy.
  bool rescue(const std::string& mark = {}, bool* model = nullptr);
  void forceStop(const std::string& what);  // keep the model as it was before the step under way, and start again
  void recover();                           // Autosave Recover
  bool sketching() const { return sketchOn_; }
  void requestQuit();  // asks about unsaved work first
  void restartToUpdate();          // the same, then the downloaded setup runs
  Updates& updates() { return updates_; }
  void pumpAi();        // every turn of the main loop, also while minimised
  // Start-up is over: get the shaders the views have not needed yet ready meanwhile.
  void warmUp();
  bool warming() const;
  std::string lastCommand() const { return session_.command() ? session_.command()->name : ""; }
  bool resting() const;  // the screen has nothing to animate, so the next frame can wait for input
  void openFile(const std::string& path, bool importing = false);
  // Run fully typed command lines separated by ';' (start-up scripts, demos).
  void runCommands(const std::string& list, bool more = false);
  void setPersonaByName(const std::string& name);
  void loadDemoGraph();
  void loadTreeDemoGraph();  // graph_demos.cpp
  void print(const std::string& line);
  void bimAgain();  // hand Lapin this file's BIM model again at the next look (bim_make_ui.cpp); the file is not changed by it
  std::string title() const;

 private:
  void noticeActivity();
  int drawn_ = 0;
  ObjectId cageShown_ = kNoObject;
  double lastActive_ = 0;
  std::uint64_t lastSeen_ = 0;
  // layout
  // the frame round the views (shell.cpp)
  void menuBar();
  // toolbars that can be moved and changed (toolbars_ui.cpp)
  BarLayout bars_[6];                                 // of the 3D, BIM and Structural screens: classic, then with names
  bool named_ = true;                                 // the ribbon with names; off, the classic toolbars
  std::string barsSaved_[6];                          // as they stand in their files
  int barSet() const;
  static BarLayout standardOf(int set);
  BarLayout& bars();
  const BarLayout& bars() const;
  void loadBars();
  void saveBars();
  bool editingBars() const;
  enum class Face { Icon, Tile, Row };                 // the picture alone, its name below, its name beside
  bool toolButton(const Tool& t, ImVec2 size, Face face = Face::Icon, const std::string& name = {}, float icon = 0);
  void runTool(const std::string& line);
  void barButton(const std::string& bar, int index, ImVec2 size, Face face = Face::Icon, float icon = 0);
  bool relatives(const Tool& t, const std::string& bar);   // in an open popup: a list with names
  void namedLayout(bool on);
  // the named layout (ribbon_ui.cpp)
  void ribbon(const std::string& bar, ImVec2 pos, ImVec2 size);
  void namedSide(const std::string& bar, ImVec2 pos, ImVec2 size);
  void toolList(const std::string& bar, const std::vector<int>& which);
  void barButtons(const std::string& bar, ImVec2 room, float size, bool upright);
  void barStrip(int group, ImVec2 pos, float width, bool gear);
  void barContextMenu();
  void toolbarTicks();
  void newBar();
  ImVec4 dockedBars(ImVec4 at, float rightW);         // gives what is left
  void floatingBars();
  void dragBars();
  struct BarSlot { ImVec4 box; std::string bar; int index; };
  struct BarArea { ImVec4 box; std::string bar; };
  struct BarTab { ImVec4 box; int group, index; };
  struct BarPlace { ImVec4 box; int group, count; };
  std::vector<BarSlot> slots_;                        // where everything stands in this frame
  std::vector<BarArea> areas_;
  std::vector<BarTab> tabs_;
  std::vector<BarPlace> strips_;
  ImVec4 barsView_{0, 0, 0, 0};
  struct BarDrag { int group = -1; std::string bar; ImVec2 from{0, 0}; bool on = false, floats = false; } movingBar_;   // no bar: the whole group
  struct ToolDrag { Tool tool; std::string bar; int index = -1; ImVec2 from{0, 0}; bool on = false; } toolDrag_;      // no bar: from the list of commands
  bool barsMoved_ = false;                            // put the floating ones where the layout says
  std::string barMenu_, editBar_;
  int editTool_ = -1;
  bool barsPage_ = false;                             // the Toolbars page of the options is open
  // options (options.cpp)
  static std::string optionsPageFor(const std::string& word);
  void optionsAt(const std::string& page);
  void optionsWindow();
  // The unit of the file, model and drawing together. askUnits opens the small window for it.
  void changeUnits(LengthUnit to, bool keepSize);
  void askUnits(std::optional<LengthUnit> to = {});
  void unitsWindow();
  bool showUnits_ = false, unitsScale_ = true;
  LengthUnit unitsTo_ = LengthUnit::Millimetre;
  void toolbarsPage(float k);
  void keysPage(float k);
  void aliasesPage(float k);
  void commandField(const char* id, std::string& text, float width);
  std::string optionsPage_ = "Units", optionsFind_, keyFind_, keyNew_, keyCommand_, aliasNew_, aliasCommand_, commandFind_;
  std::string optionsShown_;
  int optionsDraft_ = 0;
  bool takingKey_ = false;                            // the next keys pressed are for the keys page
  ImVec4 optionsBox_{0, 0, 0, 0};
  std::map<std::string, std::string> aliases_;        // the user's own: short name to command, empty turns one off
  std::optional<std::pair<std::string, std::string>> aliasFor(const std::string& typed) const;
  void runMacro(const std::string& text);
  // Shortcuts and short names from Rhino (rhino_import.cpp)
  struct RhinoRow {
    bool key = true, take = true;
    std::string name, line, now, missing;
  };
  struct {
    bool show = false, fresh = true;
    std::string from;
    std::vector<RhinoRow> rows;
    std::vector<std::string> unread;
    int same = 0;
  } rhino_;
  std::vector<std::pair<std::string, std::string>> rhinos_;   // those on this computer: name and settings file
  int knownCommand(const std::string& name) const;            // 0 no, 1 yes, 2 yes and it asks for nothing
  bool readRhino(const std::string& path, const std::string& from = "");
  void importRhino(const std::string& path);
  void importRhinoFile();
  void takeRhino();
  void rhinoWindow();
  int iconInk_ = 0;                                   // blue, orange or grey
  std::string graphicsKey_;                           // Options > View > Graphics, read when first shown
  int iconStyle_ = 3;                                 // of the six in icon_art.hpp
  void iconLook() const;
  ImU32 iconAccent() const;
  double uiSize_ = 100;                               // percent; from the next start
  void viewportTabs(const ImVec2& pos, const ImVec2& size);
  void viewportTitle(ViewPanel& v, int index, ImVec2 p0);
  void drawAxisIcon(const ViewPanel& v, ImDrawList* dl, ImVec2 corner) const;
  void snapBar(const ImVec2& pos, const ImVec2& size);
  void displayPanel();
  void edgeControls(ModeStyle& style);
  void scenesPanel();                        // scenes_panel.cpp
  void scenesMenu();
  void applyTheme(bool light);
  void changeTheme(bool light);
  void baseTheme(bool light);
  int look_ = 0;                                      // plain, or one of the glasses (glass.hpp)
  bool motion_ = true;                                // icons grow under the mouse, screens fade (motion.hpp)
  Look lookShown_ = Look::Plain;
  bool lapinOn() const;
  std::optional<bool> themeDue_;
  bool menuCommand(const char* label, const char* command, bool on = false, bool enabled = true);
  std::string shortcutFor(const std::string& command);
  void sidePanel(const ImVec2& pos, const ImVec2& size);
  struct PanelStack { std::vector<std::string> panels; int open = 0; };
  static std::vector<PanelStack> usualStacks();
  std::vector<PanelStack> stacks_ = usualStacks();    // always two; one may be empty
  double panelSplit_ = 0.45;                          // height of the upper one
  std::string panelDrag_;
  int dxfScheme_ = 0;                                 // 0 default, 1 fine, 2 coarse
  int skpBits_ = 127;                                 // what a SketchUp import takes, one bit per box of its window
  std::string skpAsking_;                             // the file that window is about
  bool viewWidgets_ = false;                          // the cameras of the named views are drawn
  std::string viewWidgetHot_;                         // the one under the mouse
  int viewWidgetIn_ = -1;
  void namedViewWidgets(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph);
  const std::vector<std::string>& panelNames() const;
  bool panelShown(const std::string& name) const;
  void showPanel(const std::string& name);
  void panelBody(const std::string& name);
  float snapsWide_ = 0, filterWide_ = 0;
  void commandArea(const ImVec2& pos, const ImVec2& size);
  void statusBar(const ImVec2& pos, const ImVec2& size);
  void viewportArea(const ImVec2& pos, const ImVec2& size);
  void viewport(ViewPanel& v, int index);
  void radialMenu();
  void sheetsPanel();
  void sheetPreview(const ImVec2& pos, const ImVec2& size);
  void applyCPlaneChange();
  void applyCPlaneChange(CommandSession& from);
  // What may be used while a command runs without ending it: the view, the snaps and filters, the
  // clipboard copy, the construction plane and selecting. True when the line was one of those.
  bool runInside(const std::string& line);
  void clippingProperties(ObjectId id);                     // clip_ui.cpp
  void drawClipping(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph);
  void drawAnnotations(ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph);
  ObjectId textHit(const ViewPanel& v, ImVec2 m) const;
  void gumballUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void gumballDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                   std::uint32_t ph);
  void layOver(const ViewPanel& v, ImDrawList* dl, const std::vector<render::OverlayLine>& lines, ImVec2 p0, ImVec2 avail);
  void measureAll();               // volume and area of what is selected
  // On slow graphics a moving view is drawn with fewer pixels, and sharp again as soon as it stands still.
  struct Smooth {
    int level = 0, run = 0;        // pixels left out; pictures in this movement
    double pace = 0, before = 0;   // seconds a picture, now and before the last step down
    bool gaveUp = false;           // fewer pixels did not help: the time goes elsewhere
    bool moved = false, drew = false;
    void picture(double interval);
    float sharpness(ViewPanel& v, double now);
  } smooth_;
  std::vector<render::OverlayLine> gumballPreview(int index);
  std::set<ObjectId> gumballKey() const;
  void gumballPlace(const ViewPanel& v);
  void gumballCopyParts(const std::function<Vec3(const Vec3&)>& f, const std::optional<gp_Trsf>& rigid);
  void gumballApply(int handle, double value, const Vec3& delta, bool uniform);
  void gumballTypedInput();
  void gumballMenu();
  // SmartTrack's and the gumball's settings, by the names they are kept under.
  void modelAidSettings(const std::function<void(const char*, bool&)>& flag, const std::function<void(const char*, double&)>& number);
  void gumballFrame(const ViewPanel& v, Vec3& centre, Vec3 (&axes)[3]);  // where the alignment puts it
  void gumballBegin(int handle, ImVec2 mouse, int view);
  bool gumballDragKeys();
  bool objectDragKeys();              // true while a drag takes the typing
  void gumballExtrude(const Vec3& delta, bool both, bool open, bool copy);
  void gumballCut(double distance, bool both, bool boss);
  bool extrudeSolidFaces(const Vec3& delta);
  void gumballLoftTurn(double degrees, const Vec3& axis);
  // selection tools (select_tools.cpp)
  bool selectable(const Object& o) const;
  bool showHiddenNow() const;

  // ---- the cursor: snaps, drawing aids, crosshair, dragging, clipboard (cursor_aids.cpp)
  struct ObjDrag {
    bool armed = false, active = false;  // pressed on an object; moved far enough to drag it
    bool copy = false, lift = false;     // Alt tapped; Ctrl held
    int view = -1;
    ObjectId hit = kNoObject;
    Vec3 base, delta;
    std::vector<ObjectId> ids;
    std::optional<double> length, angle;   // typed while dragging
    std::string typing;
  };
  struct AidsKey {  // while this stays the same, the aids set for one point stay
    const void* command = nullptr;
    const void* input = nullptr;
    std::optional<Vec3> last;
    std::size_t pending = 0;
    bool drag = false;
    bool operator==(const AidsKey&) const = default;
  };
  struct ClipItem {
    Object object;
    Layer layer;
  };
  bool pointWanted() const;
  std::optional<Vec3> trackBase() const;
  void trackCursor(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  bool typedConstraint(const std::string& text);
  bool acceptHeldPoint();
  void pressTab();
  void watchAids();
  std::string aidsText() const;
  void drawCursor(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale, std::uint32_t pw,
                  std::uint32_t ph, bool hovered);
  void addMoved(std::vector<render::OverlayLine>& out, const std::vector<ObjectId>& ids,
                const std::function<Vec3(const Vec3&)>& map, Color c) const;
  // command_options.cpp: options at a prompt, their window, and live previews
  // annotation_draw.cpp: letters, arrowheads, masks and dots over a view. `proj`: model to screen.
  using Projector = std::function<bool(const Vec3&, ImVec2&)>;
  void drawAnnotation(ViewPanel& v, ImDrawList* dl, ObjectId id, const Annotation& a, const Color& c, const Projector& proj) const;
  void drawCurveArrows(const Object& o, ImDrawList* dl, const Color& c, const Projector& proj) const;
  void drawHatchBackgrounds(ImDrawList* dl, const std::vector<ObjectId>& ids, const Projector& proj) const;
  // annotation_panel.cpp
  void annotationProperties();
  void stylesWindow();
  bool notesCommand(const std::string& line);
  bool showStyles_ = false;
  // block_panel.cpp
  void blockWindows();
  bool blockCommand(const std::string& line);
  void blockProperties(const Object& o);
  bool showBlocks_ = false, askInsert_ = false;
  bool optionRow();
  std::string promptText() const;                        // true when an option was clicked
  void optionWindow();
  bool optionWidget(const OptionSpec& o, float width);
  std::vector<render::OverlayLine> commandPreview() const;
  void drawPreviewLabel(const ViewPanel& v, ImDrawList* dl) const;
  void tellView(const ViewPanel& v);       // what the command may ask about the view
  std::optional<Vec3> nearestOnShape(const ViewPanel& v, const TopoDS_Shape& s, double mx, double my, std::uint32_t pw,
                                     std::uint32_t ph) const;
  mutable int previewFrame_ = -1;
  mutable std::string previewKey_;                    // what the kept preview answers
  mutable std::string previewQuestion_;               // the answers and options it belongs to
  mutable double previewCost_ = 0, previewMoved_ = 0;  // seconds it took; when the mouse last moved
  mutable std::vector<render::OverlayLine> previewKept_;
  mutable CommandPreview previewNow_;
  std::map<std::string, std::string> optionEdit_;  // text being typed in the option window
  void armObjectDrag(ViewPanel& v, int index, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  void startObjectDrag();
  void updateObjectDrag();
  void finishObjectDrag();
  bool moveObjects(const std::vector<ObjectId>& ids, const Vec3& delta, bool copy, bool say);
  void nudge(double right, double up, double out);
  void moveControlPointsBy(const Vec3& delta, bool say);  // points_edit.cpp
  void pickSubObject(const render::PickHit& hit);
  // Ctrl+Shift+drag: the faces (or, with faces filtered off, edges or vertices) in the box are added to the picked parts.
  void pickSubObjectsIn(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph, bool crossing);
  void feedSubObjects();
  // The mesh vertex nearest the cursor, as a reference; kNoObject when none is close.
  ObjectId meshVertexAt(const ViewPanel& v, ObjectId id, double mx, double my, std::uint32_t pw, std::uint32_t ph, double reach) const;
  void drawSubObjects(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph);
  void copyToClipboard();
  void pasteFromClipboard();
  void zoomToRect(ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph);
  cursor::Aids aids_;
  AidsKey aidsKey_;
  bool SnapSettings::*oneShot_ = nullptr;  // a snap used for one point only
  cursor::Track hoverTrack_;
  ObjDrag objDrag_;
  std::vector<ClipItem> clipboard_;
  std::string clipText_;   // what this window last put on, or took from, the system clipboard
  void takeSystemClipboard();
  Document::State clipFrom_;               // the document it was copied from: blocks and layers
  std::optional<Vec3> pickPoint(const ViewPanel& v, const render::PickHit& hit, double mx, double my, double pw, double ph) const;
  // The object under the cursor that passes a filter, and the place on it (prompts with InputSpec::onPick).
  std::optional<std::pair<ObjectId, Vec3>> pickFor(const ViewPanel& v, const std::function<bool(const Object&)>& wanted, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  // What was clicked or boxed goes to the command that asks for objects, or with `off` comes off its list.
  // The selection shows it.
  bool giveObjects(const std::vector<ObjectId>& ids, bool off);
  void sayPick(const ViewPanel& v, ObjectId ref, const render::PickHit& hit, double mx, double my, double pw, double ph);
  bool anyMesh_ = false;                    // is there a mesh in the model?
  std::vector<ObjectId> subSel_;           // picked faces and edges (Ctrl+Shift+click)
  double nudgeStep_[3] = {1, 0.1, 10};     // mm: alone, with Ctrl, with Shift
  bool crosshair_ = true;
  bool scripted_ = false;                  // running lines from a script: never stop to ask
  bool showCamera_ = false;                // F6
  bool altTapped_ = false;
  double altDownAt_ = -10;
  bool ctrlTapped_ = false, ctrlClean_ = false;     // Ctrl pressed and let go on its own
  double ctrlDownAt_ = -10;
  bool zoomWindow_ = false;                // the next left drag is a zoom rectangle
  bool zoomDragging_ = false;

  // ---- keys and window commands (keymap.cpp)
  const std::vector<Shortcut>& shortcuts();
  static const std::vector<AppCommand>& appCommands();
  static const AppCommand* findAppCommand(const std::string& name);
  std::vector<std::string> completeCommand(const std::string& typed);
  bool windowCommand(const std::string& line, bool ask);
  void answerAsking(const std::string& text);
  void runShortcut(const std::string& command);
  bool spaceSubmits() const;
  void remember(const std::string& line);
  void filterSelAll();
  void repeatLast();
  std::string lastRun_;                     // the command Space and Enter repeat
  void feedTyped(const std::string& text);
  static void appendUtf8(std::string& to, unsigned c);
  void helpWindow();
  void historyWindow();
  std::vector<Shortcut> shortcuts_;
  std::map<std::string, std::string> keyOverrides_;
  std::optional<AppCommand> asking_;       // a window command waiting for one of its options
  bool cmdActive_ = false;                 // the command line has the keys
  bool shortcutTaken_ = false;             // a shortcut used this frame's keys; the box must not too
  bool cursorToEnd_ = false;               // put the text cursor after what is typed
  bool spaceEnter_ = false;                // Space pressed as Enter
  bool showHelp_ = false, showHistory_ = false;
  std::string helpFind_;
  static constexpr int kMaterialsTab = 100;  // a number of its own, so the others keep theirs
  int showSideTab_ = -1;                   // bring this side panel tab to the front once
  std::vector<ObjectId> rectSelect(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw,
                                   std::uint32_t ph, bool crossing) const;
  std::vector<ObjectId> withGroups(const std::vector<ObjectId>& ids) const;  // add the rest of each outermost group
  ObjectId filteredPick(const ViewPanel& v, double x, double y, std::uint32_t pw, std::uint32_t ph) const;
  void selectionFilterPopup();
  void applyFilterChange();
  void loadPrefs();
  void savePrefs() const;
  std::map<std::string, std::string> prefValues() const;          // everything kept in the settings file
  void useValues(const std::map<std::string, std::string>& s);

  // ---- the settings of the Options pages (prefs.hpp; options_pages.cpp, prefs_app.cpp)
  Prefs prefs_;
  std::map<std::string, std::string> startValues_;                 // as a new installation has them
  bool prefPage(const std::string& page, float k);                 // the page's fields; true: one changed
  bool prefWidget(const PrefField& f, float k);
  void displayModePage(float k);
  void advancedPage(float k);
  void aliasButtons();
  void prefsChanged();                                             // hand settings to where they act
  void prefsFrame();                                               // once a frame
  int displayModeOf(const render::DisplayOptions& o) const;        // 0 wireframe, 1 shaded, 2 rendered, 3 ghosted
  const ModeStyle& styleOf(const ViewPanel& v) const { return prefs_.mode[displayModeOf(v.opt)]; }
  render::DisplayOptions styled(const ViewPanel& v) const;         // the view's options with its display mode's
  void styleBackground(ViewPanel& v);
  void drawBackground(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, ImVec2 size) const;
  void orbitView(ViewPanel& v, double dx, double dy);
  void drawTips(const ViewPanel& v, ImDrawList* dl, ImVec2 mouse);
  void alertAfter(double seconds);
  void moveControlPointsAlong(double right, double up, double out, double step);
  bool startupDue_ = false;
  std::vector<ObjectId> isoSeen_;
  std::set<ObjectId> autoOn_;                                      // points turned on by being picked
  std::array<bool, 12> wasPerspective_{};
  std::array<render::Camera, 12> linkSeen_{};
  int menuWanted_ = -1;                                            // a held right button asks for this view's menu
  ImVec2 pickMenuAt_{-1, -1};                                      // where the selection menu last was
  std::string prefFind_, advancedEdit_, advancedText_;
  bool advancedChanged_ = false;
  int modeShown_ = 1;
  void layersPanel();

  // ---- pushpull_ui.cpp: the Push Pull mode (SketchUp-style tools)
  std::shared_ptr<PushPullState> pp_;
  PushPullState& ppState();
  bool pushPulling() const;
  bool ppTabOpen() const;                          // the Push Pull tab of the ribbon is the open one
  void setPushPull(bool on);
  void ppFrame();                                  // once a frame
  bool ppCommand(const std::string& line);         // PushPullMode, PushPullTool
  void ppTool(PpTool tool);
  void ppCancel();                                 // the step under way, not the tool
  std::string ppPrompt() const;
  PpInference ppInfer(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  bool ppInput(ViewPanel& v, int index, bool hovered, double mx, double my, std::uint32_t pw, std::uint32_t ph, float scale);
  void ppOverlay(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph);
  void ppOrbit(ViewPanel& v, float dx, float dy, float scale, std::uint32_t ph);
  void ppKeys(bool cmdFree);                       // letters start tools, figures go to the value box
  void ppEnter();
  void ppPanel(const ImVec2& pos, const ImVec2& size);
  bool ppTry(const std::function<void()>& step);
  bool ppLength(const std::string& text, double& out) const;
  void ppCopyParts(const std::vector<ObjectId>& parts, const Vec3& delta);  // Move with Ctrl and picked faces
  void ppStretchScale(const std::vector<ObjectId>& ids, const Vec3& base, const Vec3& factors, const int axes[3]);
  std::vector<ObjectId> ppTransform(const std::string& command, const std::vector<ObjectId>& ids, const Plane& plane, const Vec3& from,
                                    const std::string& amount, const std::optional<Vec3>& to, bool copy);
  void ppRemember(std::function<bool(const std::string&)> again);
  void ppDraw(const std::vector<TopoDS_Edge>& edges, const std::optional<Plane>& plane, int* faces = nullptr);
  void ppShape(const Vec3& end);
  void ppLineTo(const Vec3& end);
  void ppPushPull(ObjectId face, double distance, bool keep);
  void ppOffset(ObjectId face, double distance);
  void ppMove(const std::vector<ObjectId>& ids, const Vec3& delta, bool copy);
  void ppRotate(const std::vector<ObjectId>& ids, const Plane& at, double degrees, bool copy);
  void ppScale(const std::vector<ObjectId>& ids, const Vec3& base, double factor);
  void ppGuide(const Vec3& at, const Vec3& direction);
  ObjectId ppPartAt(const PpInference& h, const render::PickHit& near) const;
  void ppStretch(const Vec3& delta);        // moves the picked face, edge or corner
  // A double-click takes a face with its edges (or an edge with its faces); a third click takes all
  // that is joined to the shape.
  bool ppPickMore(const render::PickHit& hit, int clicks, bool add);
 public:
  bool ppDeleteParts();                     // Delete with picked faces or an edge takes only those
 private:
  void ppSwitch();                          // Ctrl: the running tool's other way
  void ppPaint(ObjectId face);

  // ---- sculpt_app.cpp: ZBrush-style sculpting of a mesh in the 3D screen
  std::shared_ptr<SculptState> sculpt_;      // made when first used; the settings stay
  SculptState& sculptState();
  bool sculpting() const;
  bool sculptIntercept(const std::string& line);   // true: the sculpt tools took the command
  // sculpt_visit.cpp: going in and out, and the model beside the sculpt
  bool sculptStart(bool quiet = false);            // the selected mesh, the one left last, or the only one
  bool sculptLeave(bool select, const char* why = nullptr);   // the work stays, in the model and to go on with
  bool sculptKeep(bool endStroke = false);         // the model gets the work so far; the sculpt goes on
  void sculptFollow();                             // what others did to the model comes into the sculpt
  void sculptDiscard();                            // back to how the mesh was on entering, as an undo step
  void sculptSplit();
  void sculptOther(ViewPanel& v, ImVec2 at, std::uint32_t pw, std::uint32_t ph);  // the mesh there, if there is one
  void sculptUndo(bool redo);
  void sculptTried();                              // after a command has started
  void sculptRest();                               // the one autosave needs: now and then, when the hands rest
  bool sculptHolds() const;                        // a stroke, a drag of the size or the picking of a hole is under way
  bool sculptEsc_ = false;
  bool sculptSideAi_ = false;                      // the side shows the AI in place of the sculpt tools
  void sculptDrop();                               // the state of the tools, once nothing is sculpted any more
  bool sculptInput(ViewPanel& v, int index, bool hovered, double mx, double my, std::uint32_t pw, std::uint32_t ph, float scale);
  void sculptStamp(ViewPanel& v, ImVec2 at, std::uint32_t pw, std::uint32_t ph);
  void sculptShow(ViewPanel& v, int index);        // before a view is drawn
  void sculptOverlay(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale);
  void sculptMenu();                               // the popups: quick menu, brush palette, S U O
  void sculptPanel();
  void sculptGroupList(float width);
  void brushesPanel();                             // the brush wall
  void sculptTray(ViewPanel& v, ImVec2 p0, ImVec2 size);   // brush, stroke, alpha and material, and the top shelf
  void sculptKeys(bool cmdFree);                           // takes the sculpt keys out of what is being typed
  void sculptFrameView(ViewPanel& v);
  void sculptPalette(float width, const std::string& letters = {});
  void sculptMaterialGrid(float width);
  void sculptStrokeOptions();
  void sculptAlphaGrid(float width);
  void sculptFrame();                              // once a frame
  void sculptProject(float distance);              // from the other meshes shown; 0: a distance is chosen
  float sculptColumnWidth() const;                 // of the new screen's tool column; 0: none
  bool sculptTabOffered() const;                   // the new screen puts a Sculpt tab in the ribbon
  void sculptRibbon(ImVec2 pos, ImVec2 size);      // what that tab holds
  bool sculptTab_ = false;                         // and whether it is the one showing
  void sculptColumn(ImVec2 pos, ImVec2 size);
  void propertiesPanel();
  void schedulePanel();
  // the Structural screen (steel_ui.cpp)
  void steelStayOn();
  std::string steelFolder() const;              // beside the model, or the person's own folder while it has no file
  bool steelConnecting(const std::string& button) const;   // that component's button is the one running
  bool steelCommand(const std::string& line);   // what the Structural screen answers itself: its panels
  void steelComponentsPanel();
  void steelDrawingsPanel();
  bool steelDrawingArea(const ImVec2& pos, const ImVec2& size);   // a drawing in place of the views
  void steelOverlay(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) const;   // grid names
  struct SteelUi;
  std::shared_ptr<SteelUi> steel_;
  SteelUi& steelUi();
  // steel/keys.cpp
  bool steelKeyPress(bool otherBox, bool cmdFree);   // the Tekla keys, ahead of the program's own
  bool steelKeyRun(const std::string& line);
  bool steelKeyCommand(const std::string& line);     // the Steel... commands those keys run
  void steelFrame();                                 // Quick Launch and the box beside the pointer
  void steelSwitchRow();                             // steel/switches.cpp: what a click takes
  double middleAt_ = 0;                              // when a lone middle click is to repeat the command
  // steel/toolbar.cpp
  void steelContextToolbar();                        // beside a pick (Ctrl+K)
  void steelView(const std::string& what, const std::string& axis, int index);
  void steelViewsMenu();
  // steel/handles.cpp: direct modification
  bool steelHandles(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void steelHandlesDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) const;
  bool steelLengthDimension(const ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void steelLengthBox();
  bool steelMovePicked();                            // Move with handles picked moves only those
  void steelDragDone();
  // steel/dialog.cpp: a component's dialog
  bool steelOpenDialog(int number);                  // 0: of the picked component; false when none
  void steelDialog();
  void steelDialogGet();
  void steelDialogApply(const std::vector<std::string>& keys);
  std::vector<ObjectId> steelPickedJoints(int number) const;
  void steelHoverLines(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph, std::vector<render::OverlayLine>& out);
  void steelCommandClicked();                        // the command line was clicked: type there
  bool steelCreating() const;                        // a command that makes a piece is waiting
  std::size_t steelHandleCount() const;              // the handles picked
  bool steelOpenNumbering();                         // the numbering setup window
  void steelNumberingDialog();
  void steelReportWindow();                          // the lists of the model, and what numbering would change
  void steelHoldAxes(Vec3& point) const;             // X, Y, Z held
  const Vec3* steelPivot() const;                    // what V set the view to turn about
  void pythonPanel();
  void nodesPanel();
  void aboutWindow();

  // behaviour
  void setPersona(Persona p);
  // ---- the Sketch screen (sketch_workspace.cpp)
  void openSketch();
  void leaveSketch();
  void sketchOnView();                                // the view in front, frozen, to draw over
  void sketchFrame();
  void screenTabs(bool gear);                         // Draft 2D, Model 3D, BIM and Sketch in the menu bar
  void sketchPicture(const std::string& what, std::vector<std::uint8_t> rgba, int w, int h);
  // ---- freezing a view for Sketch: what, how large, or a frame drawn on screen
  enum Grab { GrabActive = -1, GrabAll = -2, GrabDrawing = -3, GrabFrame = -4 };  // 0..3: that view
  void sketchGrab(int what, ImVec4 frame = {});       // done at the start of the next frame
  void doSketchGrab(int what, ImVec4 frame);
  void grabChoices();                                 // the arrow beside "Sketch on view"
  void pickFrame();                                   // while a frame is being drawn on screen
  int grabLongSide() const;                           // pixels of the longer side of a frozen view
  std::vector<int> viewsOnScreen() const;
  std::optional<std::pair<int, ImVec4>> grabWanted_;
  int grabSize_ = 0;                                  // 0: the screen's size, at least Full HD
  bool grabMenu_ = false, framing_ = false, frameDown_ = false;
  ImVec2 grabAt_{0, 0}, frameFrom_{0, 0};
  SketchScreen& sketchPage();
  std::unique_ptr<SketchScreen> sketch_;
  bool sketchOn_ = false;
  // The BIM screen as Lapin (lapin_workspace.cpp).
  LapinScreen& lapinPage();
  void lapinFrame();
  void leaveLapin();                      // takes its model back and hides it
  bool bimReady();                        // Lapin is up and holds this file's BIM model
  void loadBimLibrary();                  // the BIM library's items into the tools' own lists
  // A Revit file is read in the BIM screen, once Lapin is up there; what came in is said in a box.
  void openRevit(const std::string& path);
  void skpFrame();                          // the window that asks how to bring a .skp in
  void importNow(const std::string& path);  // another file's contents, into the model
  void readRevit();
  std::string revitWaiting_, revitReport_;
  void hookLapin();                       // this window's Lapin, and no other, for the commands
  bool bimPull(bool leaving = false);     // takes Lapin's model into this file; true when it changed
  std::unique_ptr<LapinScreen> lapin_;
  std::unique_ptr<link::BimSync> bim_;
  std::unique_ptr<BimAddon> addon_;
  std::unique_ptr<BimLibrary> library_;
  std::string revitTold_;                 // what was last said of the Revit libraries
  std::string libraryLoaded_;             // the folder whose items Lapin was last given
  std::uint64_t bimProject_ = 0;          // the drawing whose model Lapin holds
  std::shared_ptr<const std::string> bimLoaded_;
  std::uint64_t bimRefused_ = 0;          // the drawing whose model Lapin would not open (said once)
  std::size_t bimLogSize_ = 0;            // the last message, shown in the BIM screen's bar
  std::string bimLogLast_;
  double bimLogAt_ = -100.0;
  std::filesystem::file_time_type bimSaved_{};
  double bimNext_ = 0;
  void runCommandLine(const std::string& line);
  void askAssistant(const std::string& words);   // the AI tab, with these words in its box
  void toggleHistory();  // the Record History pane and menu item
  void startCommand(const std::string& name);
  void submitInput();
  void handleKeys();
  void zoomExtentsAll();
  void newDocument();
  void openDialog(bool importing = false);
  void startNew();
  void loadFile(const std::string& path, bool own);  // own: an Akriti file, which replaces the model
  bool saveDocument(bool saveAs);  // false: called off or failed
  bool unsaved() const;
  void markSaved();
  void askThen(std::function<void()> then);
  void savePrompt();
  void exportDialog(bool selectedOnly);
  std::vector<render::OverlayLine> previewLines(const ViewPanel& v) const;
  bool commandWantsPoint() const;
  bool commandWantsObjects() const;

  render::Gpu& gpu_;
  GLFWwindow* window_;
  Document doc_;
  render::SceneCache cache_;
  CommandSession session_;
  std::array<ViewPanel, 12> views_;          // four of the model, the layout page, the detail being worked in, and more of the model
  int activeView_ = 3;
  int planeView_ = 3;   // the view whose construction plane the running command works on
  void followActiveView();
  int maximized_ = -1;
  Persona persona_ = Persona::Model;
  std::unique_ptr<AiScreen> ai_;
  std::string* printTo_ = nullptr;           // set while an AI runs a view command: its messages go there
  std::unique_ptr<LayersPanel> layersUi_;    // layers_panel.hpp
  std::unique_ptr<MaterialsPanel> materialsUi_;  // materials_panel.hpp
  std::unique_ptr<LayoutsUi> layoutsUi_;     // layout_view.hpp
  std::unique_ptr<PropertiesUi> propsUi_;    // properties_panel.hpp
  std::unique_ptr<DraftUi> draft_;           // the 2D drafting screen, draft/ui.hpp
  SnapSettings snaps_;
  SnapResult hoverSnap_;
  bool hoverValid_ = false;
  bool hoverSeen_ = false;
  int hoverView_ = -1;

  // command line
  std::string input_;
  std::vector<std::string> history_;
  int historyPos_ = -1;
  std::deque<std::string> log_;
  std::string typedAhead_;                             // typed in the same moment as the Space before it
  bool focusInput_ = true;
  bool scrollLog_ = false;
  std::vector<std::string> suggestions_;
  int suggestAt_ = -1;                       // the one chosen with the arrow keys
  std::string suggestFor_;                   // what they were found for
  ImVec4 suggestBox_{0, 0, 0, 0};            // where the list stood last
  void suggestList(ImVec2 box, float under);

  // drag state
  bool dragging_ = false;
  int dragButton_ = -1;
  ImVec2 dragStart_{0, 0};
  bool windowSelecting_ = false;

  // radial menu
  bool radialOpen_ = false;
  Gumball gumball_;
  int sheetSel_ = 0;
  int sheetPreview_ = -1;
  std::uint64_t sheetCacheCounter_ = ~std::uint64_t(0);
  int sheetCacheIndex_ = -1;
  sheets::Drawing sheetCache_;
  bool gumballOn_ = true;
  GumballAlign gumballAlign_ = GumballAlign::Object;
  GumballHandles gumballHandles_;
  bool gumballSnappy_ = true;          // object snaps while dragging (off: smooth)
  bool gumballMerge_ = false;          // merge faces after an extrude of faces
  bool gumballOrbit_ = false;          // views turn about the gumball
  bool gumballTips_ = true;
  bool gumballRelocateNext_ = false;   // GumballDynamicRelocate: the next drag moves it alone
  double gumballRadius_ = 90;          // pixels
  double gumballStrength_ = 100;       // percent of the mouse
  double gumballPlaneAngle_ = 50;      // a plane handle shows within this angle of face on
  SelectionFilter selFilter_;

  // ---- control points (PointsOn / PointsOff), in points_edit.cpp
  struct CpDrag {
    bool active = false;
    int view = -1;
    Vec3 anchor, delta;
    Plane plane;
    ImVec2 pressAt{0, 0};
  };
  struct CpCache {
    const void* tshape = nullptr;
    std::vector<Vec3> points;
    int uCount = 0, vCount = 0;
    bool closedU = false, closedV = false, edit = false;
    std::vector<std::array<int, 2>> links;  // the edges of a SubD cage
  };
  std::set<ObjectId> pointsOn_;
  std::string wantPoints_;   // PointsOn and the like typed with nothing picked: the objects come next
  std::set<ObjectId> editPoints_;  // those of pointsOn_ that show edit points instead (EditPtOn)
  std::set<std::pair<ObjectId, int>> cpSel_;
  std::map<ObjectId, CpCache> cpCache_;
  CpDrag cpDrag_;
  bool cpHover_ = false;
  const CpCache* controlNet(ObjectId id);
  // Picks the control points shown inside a rectangle of the view (Shift adds, Ctrl takes away). False: there were none.
  bool pickPointsIn(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph);
  // Picked parts of objects, as the points that move with them (soft_edit.cpp).
  struct PickedPart {
    enum class What { Soft, Mesh, Corners, Points };
    ObjectId id = 0;
    What what = What::Soft;
    std::set<int> at;
  };
  struct PartsCache {
    std::uint64_t seen = ~0ull;
    std::vector<ObjectId> sub;
    std::set<std::pair<ObjectId, int>> points;
    std::vector<PickedPart> parts;
    BBox box;
  } partsCache_;
  mutable std::map<ObjectId, std::pair<SubDFormPtr, std::vector<Vec3>>> softCache_;
  const std::vector<Vec3>* softVertices(ObjectId id) const;
  const std::vector<PickedPart>& pickedParts();
  bool gumballOnParts();
  bool changeParts(const char* undo, const std::function<Vec3(const Vec3&)>& f, const std::optional<gp_Trsf>& rigid = std::nullopt);
  void extrudeParts(const Vec3& delta);
  void partsMoved(std::vector<render::OverlayLine>& out, const std::function<Vec3(const Vec3&)>& f, Color col);
  bool deleteSoftParts();
  bool deleteFaces();                      // picked faces of surfaces and solids; the rest stays, open
  std::vector<ObjectId> pickedFor_;        // clicked for the running command: Esc lets go of them, as in Rhino
  void dropPicked();
  int wordsFirst_ = 0;                     // pictures for which the option window's text box gets the keys, not the command line
  std::vector<ObjectId> partsIn(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw, std::uint32_t ph, bool crossing, bool faces, bool edges, bool corners);
  int enterAt_ = -1;                       // the frame whose Enter was taken outside the command box
  void gumballTypeAhead();
  void takePoint(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  bool dragsView() const { return asking_ && (asking_->name == "Pan" || asking_->name == "RotateView"); }
  bool pointCulled(const CpCache& n, int i, const ViewPanel& v) const;
  bool pointsCommand(const std::string& line);
  bool pickedPointsCommand(const std::string& lowered);  // Weight, MoveUVN, Delete, SelU ... on picked control points
  void editPicked(const char* undo, const std::function<TopoDS_Shape(const Object&, const std::vector<int>&)>& edit,
                  const Vec3* moved = nullptr);
  bool displayModeCommand(const std::string& line);
  bool viewCommand(const std::string& line);          // view_commands.cpp: Zoom, Pan, SetView, NamedView ...
  void saveView(ViewPanel& v);                        // remember the camera for UndoView
  std::vector<render::OverlayLine> directionOverlay(const ViewPanel& v);  // ShowDir, ShowEnds
  std::set<ObjectId> showDir_, showEnds_;
  bool leftBar_ = true, rightBar_ = true;
  int refiningAt_ = -10, evenedAt_ = -10;    // the frames in which a view on screen last got better, and was evened out
  bool slowToEven_ = false;                  // that took long
  double lastInput_ = -10;                   // the last key, click or move of the mouse
  bool snapBar_ = true;                               // Osnap and selection filter strip
  bool snapBarFilter_ = false;                        // it shows the filter instead of the snaps
  bool lightTheme_ = true;
  bool worldCoords_ = false;                          // status bar: world instead of construction plane
  int infoPane_ = 0;
  double cmdRows_ = -1;                               // lines of history above the command prompt; -1 as usual for the layout
  double historyRows() const { return cmdRows_ >= 0 ? cmdRows_ : named_ ? 0 : 3; }
  double rightWidth_ = 300;
  const SnapSettings* soloSaved() const { return solo_ ? &soloKeep_ : nullptr; }
  bool SnapSettings::*solo_ = nullptr;                // right-clicked snap: used alone until right-clicked again
  SnapSettings soloKeep_;
  std::string flyout_;                                // the open sidebar flyout
  bool snapOccluded_ = false;                         // SnapToOccluded: snap to points behind surfaces too              // ToggleLeftSidebar, ToggleRightSidebar
  std::set<ObjectId> curvatureOn_;                    // CurvatureGraph
  bool showNaked_ = false;                            // ShowEdges
  std::set<ObjectId> edgesOn_;                        // ShowEdges: these only; empty for all
  double graphScale_ = 100, graphDensity_ = 100;      // CurvatureGraph, percentages
  std::map<ObjectId, std::pair<std::uint64_t, std::vector<render::OverlayLine>>> nakedCache_;
  std::vector<render::OverlayLine> curvatureOverlay();  // SetDisplayMode Wireframe|Shaded|Rendered  // true if the line was PointsOn / PointsOff
  void pointsUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void pointsDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                  std::uint32_t ph);
  ImVec2 radialCenter_{0, 0};

  // window_commands.cpp: picking with a shape, Sketch, files, options and their windows
  struct ShapePick {
    enum Kind { None, Rect, Circle, Fence, Lasso, Brush, BrushPoints, Sketch } kind = None;
    enum Mode { Window, Crossing, InvertWindow, InvertCrossing } mode = Window;
    double width = 24;                                // of the brush, pixels
    bool closed = false;                              // Sketch
    int view = -1;                                    // where the drag runs; -1 = not begun
    std::vector<ImVec2> path;
    // Rect: gets the part of the view dragged over (0..1, left, top, right, bottom) in place of picking.
    std::function<void(int, const std::array<double, 4>&)> took;
  };
  ShapePick shape_;
  bool shapeCommand(const std::string& line);
  bool shapeUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void shapeDraw(int index, ImDrawList* dl) const;
  std::vector<ObjectId> shapeSelect(const ViewPanel& v, const std::vector<std::array<double, 2>>& q, ShapePick::Kind kind, ShapePick::Mode mode, double reach, std::uint32_t pw, std::uint32_t ph) const;
  void sketchCurve(ViewPanel& v, const std::vector<std::array<double, 2>>& q, bool closed, std::uint32_t pw, std::uint32_t ph);
  bool moreCommand(const std::string& line);

  // extra_commands.cpp: views in panes and windows, guides, tracking, moving construction planes, words for scripts
  struct Pane {
    int view = 0;
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;           // part of the view area
    bool floating = false;                           // in a window of its own
    ImVec2 at{0, 0}, size{0, 0};                     // where that window opens
  };
  static bool modelView(int index) { return index < 4 || index > 5; }
  std::vector<Pane> panes_;
  void resetPanes(int count = 4);
  void drawPanes(const ImVec2& pos, const ImVec2& size);
  Pane* paneOf(int view);
  int freeView();
  bool closePane(int view);
  bool splitPane(int view, bool sideBySide, render::ViewKind kind, bool copy);
  std::string panesText() const;
  void panesFrom(const std::string& s);
  int barHot_ = -1;                                  // border between views under the mouse: 0 upright, 1 level
  double barAt_ = 0;
  bool barDrag_ = false, inFloat_ = false;
  std::string raise_;                                // the floating view to bring to the front
  static std::string saveCameraText(const render::Camera& c);
  static std::string freePicturePath(const std::string& name);
  bool extraCommand(const std::string& line);

  // render_tools.cpp: Render and its window, the Rendering panel, animations
  struct PictureAsk {
    bool quick = false, arctic = false, inView = false, blowUp = false, quiet = false;
    int view = -1;
    std::optional<render::Camera> cam;
    std::optional<lighting::Sun> sun;
    std::optional<render::Camera::Crop> part;
    std::string title, saveTo;
  };
  std::unique_ptr<RenderTools> render_;
  // scenes_panel.cpp
  std::unique_ptr<ScenesState> scenes_;
  scenes::Look sceneLook(const ViewPanel& v) const;
  void sceneTake(const ViewPanel& v, scenes::Scene& s);
  std::string scenePicture(const render::Camera& cam, render::DisplayOptions o);
  int sceneView(bool perspective) const;
  bool sceneSave(const std::string& name);
  bool sceneGo(const std::string& name, bool quiet = false);
  void sceneFrame();
  bool sceneCommand(const std::string& line);        // Scene, Scenes
  WGPUTextureView sceneShown(const scenes::Scene& s);
  void startPicture(ViewPanel& v, const PictureAsk& ask);
  std::vector<std::uint8_t> renderedPicture() const;
  void showFrame(int index);
  static render::Camera frameCamera(render::Camera c, const animation::Frame& f);
  void stopAnimation();
  void renderFrame();
  void renderWindows();
  void renderPanel();
  void renderOver(int index, ImDrawList* dl, ImVec2 p0, ImVec2 size);
  bool renderCommand(const std::string& line);
  // last_commands.cpp
  bool lastCommand(const std::string& line);
  bool placePhoto(ViewPanel& v, const std::string& path, bool gray);   // a picture behind a view
  void photoBehind(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, ImVec2 size);
  void matchPerspective();
  void toolbarPopup();
  void linetypeWindow();
  std::vector<std::string> toolbarCommands(const std::string& name) const;  // shell.cpp
  std::map<std::string, std::unique_ptr<ScreenPicture>> photos_;       // by the view's name
  std::string popupBar_;
  bool popupBarNew_ = false, showLinetypes_ = false, menus_ = true;
  bool gumballReset_ = true, gumballDynamic_ = false, gumballSizes_ = false, dragCopies_ = false;
  void lightProperties(const std::vector<ObjectId>& ids);
  void aimLight(const Object& o, const Vec3& at, const Vec3& dir, double length);
  ObjectPtr lightMeant(bool spotOnly) const;
  std::vector<render::OverlayLine> renderMeshOverlay() const;
  static bool cameraFromText(const std::string& s, render::Camera& c);

  void extraFrame();
  void extraWindows();
  bool scriptWord(const std::string& line, const std::string& rest);
  struct Waiting {
    std::string rest;
    int answered = 0;
    bool whole = false;                              // MultiPause: until the command ends
  };
  std::optional<Waiting> waiting_;
  bool redrawOff_ = false, noEcho_ = false;
  int turning_ = -1;                                 // Turntable: the view that turns
  double turnSpeed_ = 20;                            // degrees a second
  bool walking_ = false;                             // WalkAbout: arrow keys walk
  bool showViewProps_ = false, checkNew_ = false, autoCPlane_ = false, autoLocked_ = false, cullPoints_ = false, showPrompt_ = true;
  bool gradient_ = false;                            // GradientView
  // Which of the objects under a click? (select_tools.cpp)
  struct Choice { std::vector<ObjectId> ids; std::vector<std::optional<Vec3>> where; ImVec2 at{0, 0}; ObjectId hover = kNoObject; bool add = false, away = false, fresh = false; } choice_;
  bool choiceList_ = true;                            // ask at all
  bool offerChoice(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph, ImVec2 at);
  void choiceMenu();
  void pickObject(ObjectId id, bool add, bool away);
  bool dragSelectedOnly_ = false;            // a drag that starts on something not picked draws a selection box
  bool smartTrack_ = true, orthoUp_ = false;
  tracking::Settings track_;                         // its options (track_.on is not used: smartTrack_ is the switch)
  tracking::Points tracked_;                         // points tracked from
  std::vector<Vec3> lastTangents_;                   // of the curve the last point was picked on
  double ctrlTapAt_ = -1;
  std::optional<Vec3> smartSeen_;
  double smartSince_ = 0;
  struct Held {
    std::vector<std::pair<Vec3, Vec3>> lines;
    std::string kind;
    Vec3 point;
    std::vector<tracking::Line::Kind> kinds;          // of the lines
    std::vector<Vec3> active;                         // tracked points that send one out
    std::optional<tracking::Line> single;             // on one line from one point: distances count from it
  };
  Held heldBy_;                                      // the guides that hold the cursor
  std::vector<std::pair<Vec3, Vec3>> guides() const;
  // tracking_ui.cpp
  std::vector<Vec3> tangentsNear(const Vec3& p) const;
  void trackFrame();
  bool typedTracking(const std::string& text);
  void drawTracking(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale, std::uint32_t pw, std::uint32_t ph);
  bool trackingOptions();
  bool gumballOptions();
  bool modifierClick(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  bool holdOnLines(const ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph);
  void drawGuides(const ViewPanel& v, const std::function<void(const Vec3&, const Vec3&, unsigned, float)>& line) const;
  std::set<ObjectId> autoSeen_;
  bool autoSticky_ = false;
  int autoHeld_ = -1;                                // the view whose plane Auto CPlane moved, and what it had
  std::optional<Plane> autoBefore_;
  void autoAlign();
  int autoMode_ = 1;                                 // AutoAlignCPlane Mode: 0 the object's own directions, 1 the world's, 2 the view's
  std::uint64_t mplaneSeen_ = 0, checkSeen_ = 0;
  void moveMPlanes();
  double screenMm_ = 0;                              // Zoom1To1Calibrate: mm of one pixel
  std::map<std::string, std::string> windowLayouts_;
  std::string windowLayout() const;
  void useWindowLayout(const std::string& s);
  double dragStrength_ = 100;
  int dragMode_ = 0;                                 // 0 construction plane, 1 world, 2 view
  int shotWanted_ = 0;                               // 1 to a file, 2 to the clipboard
  std::string shotPath_;
 public:
  bool turning() const { return turn_.has_value(); }  // on the way to another screen
  int screen() const { return sketchOn_ ? 3 : int(persona_); }
  Look look() const;                                  // of this frame
  bool lightGround() const { return persona_ != Persona::Draft && lightTheme_; }
  bool wantsScreen() const { return shotWanted_ != 0; }
  void takeScreen(const std::vector<std::uint8_t>& rgba, int w, int h);
 private:
  void moreWindows();
  void runLines(const std::string& text);             // a macro or a file of commands
  struct Capture {                                    // what ViewCaptureToFile was asked for
    int width = 0, height = 0;                        // pixels; 0 = as the view
    bool transparent = false, grid = true, axes = true;
  };
  std::vector<std::uint8_t> pictureOf(ViewPanel& v, double scaleBy, int& pw, int& ph, const Capture* as = nullptr);
  bool saveCopy(const std::filesystem::path& path, bool withDrawing = false);
  std::filesystem::path autosavePath(const std::string& mark = {}) const;
  void autosave();
  void startUpNotes();
  void startFrom(const std::filesystem::path& file);
  void startTemplate();
  bool showToolbarTab(const std::string& name);       // toolbars_ui.cpp
  bool wrapTab();
  void wrapSide(ImVec2 pos, ImVec2 size);
  bool showOptions_ = false, showNotes_ = false, showDocText_ = false, showMacros_ = false, showSelections_ = false, popupPopular_ = false;
  double autosaveMinutes_ = 10;                       // 0 = off
  double autosaveAt_ = 0;
  std::optional<std::pair<std::filesystem::path, std::uint64_t>> autosaved_;
  // The safety copy being written beside the window: whether it worked, and what it will be.
  std::future<bool> copying_;
  std::pair<std::filesystem::path, std::uint64_t> copyingAs_;
  void finishCopy();                                  // waits for it; nothing to do without one
  // Files being written beside the window (window_commands.cpp).
  Beside beside_;
  bool leaving_ = false;                              // closing waits for them, or for a word to stop them
  void besideFrame();
  void leaveWhenWritten(std::function<void()> last = {});
  void leaveIfWritten();
  std::function<void()> lastOfAll_;                   // done just before the program closes
  std::uint64_t copiedContent_ = 0;                  // the model as the kept copy has it
  double copyTook_ = 0;                               // seconds the last copy took
  std::map<std::string, std::string> macros_;
  std::string macroText_;
  std::set<std::pair<ObjectId, int>> hiddenPoints_;   // HidePt
  bool snapLocked_ = true, viewTabs_ = true;

  // layers, print display and layouts (layout_ui.cpp)
  bool layoutCommand(const std::string& line);
  void applyPrintDisplay(render::DisplayOptions& o) const;
  bool printColors_ = true;                            // of the print display: print colours, else display colours
  bool printDisplay_ = false, linetypeDisplay_ = true;
  std::string printPrefs_;                           // the Print window as it was last used
  float printThickness_ = 8;                          // PrintDisplay: pixels for one mm of pen

  // panels
  int sideTab_ = 0;
  bool showAbout_ = false;
  std::string pyCode_ =
      "# Python: the akriti module is imported as ak\n"
      "plate = ak.box((0, 0, 0), (600, 400, 18))\n"
      "for i in range(4):\n"
      "    hole = ak.cylinder((120 + i * 120, 200, -1), 17.5, 20)\n"
      "    ak.difference(plate, [hole])\n"
      "print('volume', round(ak.volume(plate)), 'mm3')\n";
  std::string pyOutput_;
#if AKRITI_HAVE_PYTHON
  std::unique_ptr<py::ScriptHost> python_;
#endif

  // parametric graph
  graph::Graph graph_;
  std::unique_ptr<NodeEditor> nodeEditor_;
  bool showNodes_ = false;
  std::unique_ptr<GrasshopperPanel> grasshopper_;  // gh_panel.cpp
  std::unique_ptr<ReversePanel> reverse_;          // reverse_panel.cpp

  // file
  std::string currentPath_;
  std::uint64_t savedChange_ = 0;
  std::string savedGraph_;       // the nodes when last saved
  std::function<void()> asked_;  // waits for the answer to "Save changes?"
  std::deque<std::uint64_t> unsavedAsk_;  // the drawings still to be asked about
  bool quit_ = false;
  bool inAi_ = false, quitLater_ = false;
  Updates updates_;

  // ---- one file (onefile_app.cpp): each drawing tab has its model, and they are one file
  // One piece of work has up to two files: the .3dm the 3D side saves (everything is in it) and the
  // .dwg the drafting side saves. Each save keeps the one already there up to date.
  struct WorkFiles {
    std::string model, drawing;              // empty: none yet
    std::uint64_t modelHash = 0, drawingHash = 0;  // what was last read or written there
    std::uint64_t drawingAt = 0;             // the drawing's change when .dwg was last read or written
  };
  WorkFiles files_;
  struct Project {
    Document doc;
    std::string graph, savedGraph, path;
    std::uint64_t saved = 0;
    onefile::Links links;
    bool joined = false;       // the two sides have been matched once
    WorkFiles files;
  };
  std::map<std::uint64_t, std::unique_ptr<Project>> shelved_;  // models of the drawings not being worked on
  std::uint64_t project_ = 0;                                  // the drawing whose model is doc_
  onefile::Links links_;
  // ThicknessAnalysis: a coloured copy drawn instead of the model until it changes or is put away.
  mutable std::shared_ptr<Document> analysisDoc_;
  mutable std::optional<std::uint64_t> analysisAt_;
  const Document& shownDoc() const;
  ObjectId realId(ObjectId shown) const;   // what a pick on the coloured copy means
  std::map<std::uint64_t, std::string> drawingUnits_;  // each drawing's unit when the two sides last matched
  bool joined_ = false;
  std::map<ObjectId, std::pair<std::uint64_t, std::vector<std::pair<draft::P2, draft::P2>>>> seenFromAbove_;
  void switchProject(std::uint64_t drawing);
  void showProject(std::uint64_t drawing);    // brings an open file to the screen that is up
  // For AI apps: another open file is the one worked on while `f` runs. The person's screen, selection and
  // half-way things stay as they are. `leave` ends it early, when the script opens a file for the person to see.
  void withProject(std::uint64_t drawing, const std::function<void()>& f);
  std::function<void()> leaveProject_;
  bool visiting_ = false;                     // that is going on: what is worked on is not what is seen
  std::uint64_t shownProject() const;         // the file on the screen
  void joinSides(onefile::Side from);
  void showFromAbove();                       // what only the model holds, onto the drafting screen
  bool modelChanged(std::uint64_t drawing) const;
  bool projectDirty(std::uint64_t drawing) const;
  std::string akrText(Document& doc);         // a model with its drawing, as kept in a .akr
  std::map<std::string, std::string> akrExtras();   // what of the drawing goes with it
  bool changedOnDisk(const std::string& path) const;   // the open file, saved by somebody else since
  bool writeProject(const std::string& path);   // save under this name, and bring the other file along
  bool writeDrawingFile(const std::string& path);
  bool writeModelFile(const std::string& path);
  bool openProject(const std::string& path, bool replace);
  void freshProject();                        // New on the 3D side: an empty file in place of this one
  void dropProject(std::uint64_t drawing);
  void closeTab(std::uint64_t drawing);
  void askFor(std::vector<std::uint64_t> drawings, std::function<void()> then);

  // ---- the turn between the 2D and the 3D screen
  struct Turn {
    int view = -1;                  // the model view that turns
    int was = -1;                   // what was maximized before
    double start = -1;
    render::Camera from, to;
    std::optional<Persona> then;    // the screen to change to at the end
    bool ready = false;             // `to` is taken once the view has settled
  };
  std::optional<Turn> turn_;
  void changeScreen(Persona p);     // setPersona, with the turn when a person asked
  void turnCamera(ViewPanel& v, int index);
  void finishTurn();
  int viewOfKind(render::ViewKind k) const;
  render::Camera fromAbove(const render::Camera& like, double heightPx) const;
  double fps_ = 0;
};

}  // namespace ak::app
