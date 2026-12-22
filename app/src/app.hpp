// The Akriti desktop shell: personas, viewports, command line, panels.
// Kept thin on purpose: all modelling lives in akriti_core, so this layer can
// later be replaced (for example by Qt 6 or a touch UI) without touching geometry.
#pragma once

#include "draft/ui.hpp"
#include "node_editor.hpp"
#include "snaps.hpp"

#include <akriti/graph.hpp>

#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/sheets.hpp>
#include <akriti/render/viewport.hpp>

#include <imgui.h>

#include <array>
#include <map>
#include <set>
#include <deque>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

namespace ak::py {
class ScriptHost;
}

namespace ak::app {

struct ViewPanel {
  std::string title;
  render::Camera cam;
  render::DisplayOptions opt;
  std::unique_ptr<render::ViewportRenderer> vr;
  ImVec2 pos{0, 0}, size{0, 0};
  bool fitPending = true;
  bool locked = false;                       // LockViewport: no orbit, pan or zoom
  std::vector<render::Camera> camUndo, camRedo;  // UndoView / RedoView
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
                ExtX, ExtY, ExtZ };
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
  double factor = 1;          // current scale
  bool uniform = false;       // Shift-drag on a scale square: all three axes
  bool dragged = false;       // the mouse moved while pressed (else: typed value)
  ImVec2 pressAt{0, 0};
  std::vector<ObjectId> ids;
  BBox box;
  // typed value after a click on a handle
  bool typedOpen = false;
  int typedHandle = None;
  bool typedUniform = false;
  std::string typed;
  ImVec2 typedAt{0, 0};
};

enum class GumballAlign { CPlane, World };

// Which kinds of object a click or a window can pick, like Rhino's selection filter.
struct SelectionFilter {
  bool on = true;  // off: everything can be picked
  bool points = true, curves = true, surfaces = true, polysurfaces = true, meshes = true, annotations = true;
  bool edges = true, faces = true;  // sub-objects for commands that take them
};

class LayersPanel;

class App {
 public:
  App(render::Gpu& gpu, GLFWwindow* window);
  ~App();

  // Build the UI and render the viewports for one frame. Viewport textures are
  // drawn into before ImGui renders.
  void frame();
  bool quitRequested() const { return quit_; }
  bool resting() const;  // the screen has nothing to animate, so the next frame can wait for input
  void openFile(const std::string& path);
  // Run fully typed command lines separated by ';' (start-up scripts, demos).
  void runCommands(const std::string& list);
  void setPersonaByName(const std::string& name);
  void loadDemoGraph();
  void loadTreeDemoGraph();  // graph_demos.cpp
  void print(const std::string& line);
  std::string title() const;

 private:
  // layout
  void menuBar();
  void personaBar(float y, float h);
  void toolPalette(const ImVec2& pos, const ImVec2& size);
  void sidePanel(const ImVec2& pos, const ImVec2& size);
  void commandArea(const ImVec2& pos, const ImVec2& size);
  void statusBar(const ImVec2& pos, const ImVec2& size);
  void viewportArea(const ImVec2& pos, const ImVec2& size);
  void viewport(ViewPanel& v, int index);
  void radialMenu();
  void sheetsPanel();
  void sheetPreview(const ImVec2& pos, const ImVec2& size);
  void applyCPlaneChange();
  void drawAnnotations(ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph);
  ObjectId textHit(const ViewPanel& v, ImVec2 m) const;
  void gumballUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void gumballDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                   std::uint32_t ph);
  std::vector<render::OverlayLine> gumballPreview(int index) const;
  void gumballPlace(const ViewPanel& v);
  void gumballApply(int handle, double value, const Vec3& delta, bool uniform);
  void gumballTypedInput();
  // selection tools (select_tools.cpp)
  bool selectable(const Object& o) const;
  bool showHiddenNow() const;
  bool cmdLineIdle_ = false;   // the command line has the keys but nothing typed: Ctrl shortcuts still work  // ShowSelected is asking for hidden objects: draw them ghosted to pick
  std::vector<ObjectId> rectSelect(const ViewPanel& v, double x0, double y0, double x1, double y1, std::uint32_t pw,
                                   std::uint32_t ph, bool crossing) const;
  std::vector<ObjectId> withGroups(const std::vector<ObjectId>& ids) const;  // add the rest of each outermost group
  ObjectId filteredPick(const ViewPanel& v, double x, double y, std::uint32_t pw, std::uint32_t ph) const;
  void selectionFilterPopup();
  void loadPrefs();
  void savePrefs() const;
  void layersPanel();
  void propertiesPanel();
  void schedulePanel();
  void pythonPanel();
  void nodesPanel();
  void aboutWindow();

  // behaviour
  void setPersona(Persona p);
  void runCommandLine(const std::string& line);
  void startCommand(const std::string& name);
  void submitInput();
  void handleKeys();
  void zoomExtentsAll();
  void newDocument();
  void openDialog();
  void saveDocument(bool saveAs);
  void exportDialog(bool selectedOnly);
  std::vector<render::OverlayLine> previewLines(const ViewPanel& v) const;
  bool commandWantsPoint() const;
  bool commandWantsObjects() const;

  render::Gpu& gpu_;
  GLFWwindow* window_;
  Document doc_;
  render::SceneCache cache_;
  CommandSession session_;
  std::array<ViewPanel, 4> views_;
  int activeView_ = 3;
  int maximized_ = -1;
  Persona persona_ = Persona::Model;
  std::unique_ptr<LayersPanel> layersUi_;    // layers_panel.hpp
  std::unique_ptr<DraftUi> draft_;           // the 2D drafting screen, draft/ui.hpp
  SnapSettings snaps_;
  SnapResult hoverSnap_;
  bool hoverValid_ = false;
  int hoverView_ = -1;

  // command line
  std::string input_;
  std::vector<std::string> history_;
  int historyPos_ = -1;
  std::deque<std::string> log_;
  bool focusInput_ = true;
  bool scrollLog_ = false;
  std::vector<std::string> suggestions_;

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
  GumballAlign gumballAlign_ = GumballAlign::CPlane;
  SelectionFilter selFilter_;

  // ---- control points (PointsOn / PointsOff), in points_edit.cpp
  struct CpDrag {
    bool active = false;
    int view = -1;
    Vec3 anchor, delta;
    Plane plane;
  };
  struct CpCache {
    const void* tshape = nullptr;
    std::vector<Vec3> points;
    int uCount = 0, vCount = 0;
  };
  std::set<ObjectId> pointsOn_;
  std::set<std::pair<ObjectId, int>> cpSel_;
  std::map<ObjectId, CpCache> cpCache_;
  CpDrag cpDrag_;
  bool cpHover_ = false;
  const CpCache* controlNet(ObjectId id);
  bool pointsCommand(const std::string& line);
  bool displayModeCommand(const std::string& line);
  bool viewCommand(const std::string& line);          // view_commands.cpp: Zoom, Pan, SetView, NamedView ...
  void saveView(ViewPanel& v);                        // remember the camera for UndoView
  std::vector<render::OverlayLine> directionOverlay(const ViewPanel& v);  // ShowDir, ShowEnds
  std::set<ObjectId> showDir_, showEnds_;
  bool leftBar_ = true, rightBar_ = true;
  bool snapOccluded_ = false;                         // SnapToOccluded: snap to points behind surfaces too              // ToggleLeftSidebar, ToggleRightSidebar
  std::set<ObjectId> curvatureOn_;                    // CurvatureGraph
  bool showNaked_ = false;                            // ShowEdges
  std::map<ObjectId, std::pair<std::uint64_t, std::vector<render::OverlayLine>>> nakedCache_;
  std::vector<render::OverlayLine> curvatureOverlay();  // SetDisplayMode Wireframe|Shaded|Rendered  // true if the line was PointsOn / PointsOff
  void pointsUpdate(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void pointsDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw,
                  std::uint32_t ph);
  ImVec2 radialCenter_{0, 0};

  // layers, print display and layouts (layout_ui.cpp)
  bool layoutCommand(const std::string& line);
  void applyPrintDisplay(render::DisplayOptions& o) const;
  bool printDisplay_ = false, linetypeDisplay_ = true;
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

  // file
  std::string currentPath_;
  std::uint64_t savedChange_ = 0;
  bool quit_ = false;
  double fps_ = 0;
};

}  // namespace ak::app
