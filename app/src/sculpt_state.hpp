// What the Sculpt tools keep: the settings (they last from one sculpt to the next) and, while a
// mesh is being sculpted, the work itself. The App methods are in sculpt_app.cpp.
#pragma once

#include "pen_pressure.hpp"
#include "pen_touch.hpp"
#include "render_tools.hpp"  // ScreenPicture

#include <akriti/mesh.hpp>
#include <akriti/render/sculpt_layer.hpp>
#include <akriti/sculpt/in_model.hpp>

#include <imgui.h>

#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace ak::app {

enum class StrokeKind { Dots, DragRect, Spray };

struct SculptSettings {
  sculpt::Brush brush = sculpt::Brush::Standard;
  static constexpr int kBrushes = int(sculpt::Brush::Count);
  float size = 60;                   // Draw Size: radius on screen, at 100 % display scale
  float intensity[kBrushes];         // Z intensity, per brush
  float focal[kBrushes];             // focal shift, per brush
  int alpha[kBrushes];               // -1 none
  bool oneAlpha = true;              // picking an alpha picks it for every brush
  void pickAlpha(int i) {
    if (oneAlpha) std::fill(alpha, alpha + kBrushes, i);
    else alpha[int(brush)] = i;
  }
  sculpt::BrushFeel feel[kBrushes];  // falloff, accumulate, what strokes are kept to
  bool subtract = false;             // ZSub
  bool frontOnly = true;
  bool pressureSize = false, pressureIntensity = true;
  float penSoftness = 50;            // 0 a hard press is needed .. 100 a light touch does
  PenDriver penDriver = PenDriver::Automatic;
  StrokeKind stroke = StrokeKind::Dots;
  float spacing = 0.15f;             // of the radius
  bool lazy = false;
  float lazyRadius = 20;
  bool turnAlpha = false;            // the alpha follows the stroke
  bool spin = false;                 // each stamp turned by chance
  bool symX = true, symY = false, symZ = false;
  int radial = 1, radialAxis = 2;
  bool worldCentre = false;          // mirror about the world origin instead of the mesh's middle
  bool dyntopo = false;              // Sculptris Pro
  int detail = 5;                    // 1 coarse .. 10 fine, relative to the brush
  int dynaResolution = 256;
  bool dynaProject = true;
  bool dynaSharp = true;             // sharp edges stay where they are
  float dynaAngle = 30;              // what counts as sharp, degrees
  bool dynaCloseHoles = false;       // open parts stay open
  int dynaExtra = 0;                 // 0..100: faces added where detail would be lost
  bool dynaApart = false;            // pieces of different polygroups are not fused
  bool wrap = false;                 // strokes stay on the polygroup they began on and cannot pass through others
  float wrapGap = 0;                 // model units; 0: a fifth of a face
  bool groupColours = false;         // shown without PolyFrame too
  bool keepLevels = false;           // a remeshed form is divided again and takes the old detail
  int remeshFaces = 10000;
  bool remeshQuads = true;
  int remeshAdapt = 0;               // 0..100: smaller faces where the form bends
  float remeshDense = 1;             // masked places get this many times the faces
  bool remeshGroups = true;          // borders of polygroups stay lines
  bool remeshMirror = true;          // both sides alike, about the axes symmetry is on for
  float decimatePercent = 25;
  float weldDistance = 0.01f;
  render::Clay clay = render::Clay::RedWax;
  bool polyframe = false, faceted = false;
  bool newScreen = true;             // off (SculptNewScreen): the screen as it was before
  int toolColumns = 1;               // its tool column: one or two wide
  int familyPick[16] = {};           // the brush last used in each family
  bool lasso = false;                // hiding and box masks are drawn freehand
  bool selectFront = false;          // they take only what is turned towards the eye
  float groupAngle = 45, creaseAngle = 30;
  SculptSettings();
};

struct SculptStroke {
  bool on = false, orbit = false, turned = false;   // turned: the orbit went farther than a click does
  int view = -1;
  sculpt::Brush brush = sculpt::Brush::Standard;
  float radius = 1;                  // in model units where it began
  float screenRadius = 30;           // pixels
  ImVec2 start{0, 0}, last{0, 0}, lazy{0, 0};
  sculpt::V3 anchor, previous, planeNormal;
  PenStroke pen;                     // the pressure along it
  bool applied = false;              // DragRect: a stamp is in place to be taken back
  int dabs = 0;
  bool guide = false;                // a guide line for ZRemesher is being drawn
  int area = 0;                      // a box or lasso being drawn: 1 for the mask, 2 for what is shown
  std::vector<ImVec2> path;          // its corners as drawn, in the view's pixels
};

// A sculpt that was left: everything is still there when it is taken up again.
struct SculptRest {
  std::uint64_t project = 0;
  std::unique_ptr<sculpt::InModel> work;
  std::vector<std::vector<std::pair<sculpt::V3, sculpt::V3>>> guides;
};

struct SculptState {
  SculptSettings set;
  SculptStroke stroke;
  std::unique_ptr<sculpt::InModel> work;     // the sculpt under way and its place in the model
  sculpt::Session* session = nullptr;        // its mesh; null: nothing is being sculpted
  Vec3 origin;
  std::uint64_t project = 0;                 // the open file it belongs to
  std::vector<SculptRest> resting;           // sculpts that were left, the last one last
  bool trying = false;                       // a command runs that may or may not need the mouse
  double keptAt = 0, keepTook = 0;           // when the model was last brought up to date, and the seconds it took
  std::unique_ptr<render::SculptLayer> layer;
  std::deque<sculpt::Alpha> loaded;  // the user's own alphas (a deque keeps them where they are)
  std::string note;                  // what the last tool said
  std::mt19937 random{1234};
  bool menu = false;                 // the quick menu is asked for
  ImVec2 menuAt{0, 0};
  bool palette = false;              // the brush palette is asked for
  int quick = 0;                     // S, U, O: one slider at the pointer (1 size, 2 intensity, 3 focal)
  ImVec2 quickAt{0, 0};
  std::string typed;                 // letters typed into the palette
  bool paletteUp = false;            // the palette is open and takes the letters
  std::vector<sculpt::BrushPreset> presets;  // brushes saved under a name
  bool presetsRead = false;
  char presetName[48] = "";
  // the list of polygroups, as it was at groupsOf
  std::vector<sculpt::GroupInfo> groups;
  std::uint64_t groupsOf = 0;
  std::set<int> ticked;
  int paintGroup = 0;                // what PaintGroup paints; 0: a new one with each stroke
  bool pickGroups = false;           // clicks in the view tick the group under them
  int renaming = -1;
  bool renameStarts = false;
  char groupName[48] = "", newGroupName[48] = "";
  // the Deformation sliders, the layer being named, and the move gizmo
  float form[int(sculpt::Form::Count)] = {};
  int formAxis = 2;
  float noiseSize = 0;               // model units; 0: offered from the model's size
  bool noiseAlpha = false;
  char layerName[48] = "";
  float layerValue = 1;              // a strength being dragged
  int layerDragged = -1;
  int adjust = 0;                    // F: 1 the size is being dragged, Shift+F: 2 the strength
  ImVec2 adjustFrom{0, 0};
  float adjustWas = 0;
  bool adjustMoved = false;
  bool gizmo = false;
  int gizmoHandle = -1;              // 0..2 move, 3..5 turn, 6..8 size along x y z, 9 size all round
  sculpt::V3 gizmoAt;
  std::size_t gizmoSeen = std::size_t(-1);
  float gizmoFrom = 0;               // where along the axis, the angle or the distance the drag began
  float gizmoLength = 1;             // of an arrow, model units
  int wallStack = -1, wallWas = 0;   // the side panel the brush wall was put into, and what it showed
  // little pictures for the palettes, made when first looked at
  std::map<int, std::unique_ptr<ScreenPicture>> brushPictures, alphaPictures, materialPictures;
  // lines drawn on the form that ZRemesher's faces run along: points, and which way the surface faces there
  std::vector<std::vector<std::pair<sculpt::V3, sculpt::V3>>> guides;
  bool drawGuides = false;
  // offset, thickness and cuts
  float offset = 0, wall = 0;        // model units; 0: not set yet, a size is offered
  int solidResolution = 192;
  int cutAxis = 2;
  float cutAt = 0.5f;                // part of the way across the box
  bool cutKeepAbove = true;
  int planeShown = 0;                // frames the cut plane is still drawn for
  int polycount = 0;                 // triangles wanted
  bool showHoles = false;
  int wallSide = 0;                  // sculpt::Side
  bool wallRim = true, offsetWall = false, cutCap = true;
  int mirrorAxis = 0;
  int holePicked = -1, holeFill = 0;
  bool pickHole = false;
  float bulge = 0.5f, extract = 0, unweldAngle = 30;
  std::vector<sculpt::Hole> holes;   // as they were at holesOf
  std::uint64_t holesOf = 0;
  std::vector<sculpt::V3> pickedRim; // where the picked hole's points are
  int pickedFor = -1;
  std::uint64_t pickedOf = 0;
  std::size_t weldWould = 0;         // points Weld would take away, as counted at weldOf
  std::uint64_t weldOf = 0;
  float weldAsked = -1;
  std::vector<std::pair<sculpt::V3, sculpt::V3>> rims;
  std::uint64_t rimsOf = 0;
  double area = 0;                   // of the surface, as it was at areaOf
  std::uint64_t areaOf = 0;
  // the cursor, worked out while the mouse is over a view
  int cursorView = -1;
  ImVec2 cursor{0, 0};

  bool active() const { return session != nullptr; }
  const sculpt::Alpha* alphaAt(int i) const {
    const auto& own = sculpt::builtInAlphas();
    if (i < 0) return nullptr;
    if (std::size_t(i) < own.size()) return &own[std::size_t(i)];
    const std::size_t k = std::size_t(i) - own.size();
    return k < loaded.size() ? &loaded[k] : nullptr;
  }
  int alphaCount() const { return int(sculpt::builtInAlphas().size() + loaded.size()); }
};

}  // namespace ak::app
