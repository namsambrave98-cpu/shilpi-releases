#include "app.hpp"
#include "ai_screen.hpp"

#include <akriti/history.hpp>

#include "file_dialog.hpp"
#include "layers_panel.hpp"
#include "layout_view.hpp"

#include <akriti/geometry.hpp>
#include <akriti/materials.hpp>
#include <akriti/io.hpp>
#include <akriti/sheets.hpp>
#include <akriti/version.hpp>

#if AKRITI_HAVE_PYTHON
#include <akriti/python.hpp>
#endif

#include <GLFW/glfw3.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>

namespace ak::app {

namespace {

constexpr float kPi = 3.14159265f;

// The persona tools: the command palette shown on the left for each persona.
struct Tool {
  const char* label;
  const char* command;
};

const std::vector<std::pair<const char*, std::vector<Tool>>>& toolsFor(Persona p) {
  static const std::vector<std::pair<const char*, std::vector<Tool>>> model = {
      {"Curves", {{"Line", "Line"}, {"Polyline", "Polyline"}, {"Rectangle", "Rectangle"}, {"Circle", "Circle"},
                  {"Arc", "Arc"}, {"Interp curve", "InterpCrv"}, {"Control curve", "Curve"}}},
      {"Surface", {{"Corner points", "SrfPt"}, {"Point grid", "SrfPtGrid"}, {"Heightfield", "Heightfield"}, {"Edge curves", "EdgeSrf"}, {"Planar curves", "PlanarSrf"},
                   {"Plane", "Plane"}, {"Extrude curve", "ExtrudeCrv"}, {"Extrude to point", "ExtrudeCrvToPoint"},
                   {"Tapered extrude", "ExtrudeCrvTapered"}, {"Loft", "Loft"}, {"Revolve", "Revolve"},
                   {"Rail revolve", "RailRevolve"}, {"Sweep 1 rail", "Sweep1"}, {"Sweep 2 rails", "Sweep2"},
                   {"Network", "NetworkSrf"}, {"Patch", "Patch"}, {"Blend surface", "BlendSrf"},
                   {"Srf to point", "ExtrudeSrfToPoint"}, {"Tapered srf", "ExtrudeSrfTapered"},
                   {"Crv along crv", "ExtrudeCrvAlongCrv"}, {"Srf along crv", "ExtrudeSrfAlongCrv"},
                   {"Fin", "Fin"}, {"Ribbon", "Ribbon"}, {"Control point grid", "SrfControlPtGrid"}, {"Drape", "Drape"},
                   {"Developable loft", "DevLoft"}}},
      {"Surface tools", {{"Trim", "Trim"}, {"Split", "Split"}, {"Untrim", "Untrim"}, {"Untrim all", "UntrimAll"}, {"Shrink trimmed", "ShrinkTrimmedSrf"},
                         {"Extend", "ExtendSrf"}, {"Fillet surfaces", "FilletSrf"}, {"Chamfer surfaces", "ChamferSrf"},
                         {"Points on", "PointsOn"}, {"Points off", "PointsOff"}, {"Rebuild", "Rebuild"},
                         {"Rebuild U and V", "RebuildUV"}, {"Rebuild edges", "RebuildEdges"},
                         {"Change degree", "ChangeDegree"}, {"Insert knot", "InsertKnot"}, {"Remove knot", "RemoveKnot"},
                         {"Make periodic", "MakePeriodic"}, {"Make non-periodic", "MakeNonPeriodic"},
                         {"Merge all edges", "MergeAllEdges"}, {"Merge edge", "MergeEdge"}, {"Split edge", "SplitEdge"},
                         {"Split face", "SplitFace"}, {"Join edge", "JoinEdge"}, {"Fit surface", "FitSrf"},
                         {"Reparameterize", "Reparameterize"}, {"Apply curves", "ApplyCrv"}, {"Shrink to edge", "ShrinkTrimmedSrfToEdge"},
                         {"Connect surfaces", "ConnectSrf"}, {"Set edge tangent", "SetSurfaceTangent"}, {"Fit curve to srf", "FitCurveToSurface"},
                         {"Squish", "Squish"}, {"Smash", "Smash"}, {"Fillet to curve", "FilletSrfCrv"}, {"Fillet to rail", "FilletSrfToRail"},
                         {"Refit trim", "RefitTrim"}, {"Replace edge", "ReplaceEdge"}, {"Flatten outline", "FlattenSrf"}, {"Silhouette", "Silhouette"}, {"UV curves", "CreateUVCrv"}, {"Evaluate UV", "EvaluateUVPt"}, {"Curve on srf", "InterpCrvOnSrf"}, {"Flip", "Flip"}, {"Offset", "OffsetSrf"},
                         {"Isocurve", "ExtractIsocurve"}, {"Duplicate edge", "DupEdge"},
                         {"Duplicate border", "DupBorder"}, {"Face border", "DupFaceBorder"},
                         {"Merge surfaces", "MergeSrf"}, {"Match surface", "MatchSrf"}, {"Unroll", "UnrollSrf"},
                         {"Extract surface", "ExtractSrf"}, {"Intersect", "Intersect"}, {"Project", "Project"},
                         {"Pull", "Pull"}, {"Contour", "Contour"}, {"Join", "Join"},
                         {"Explode", "Explode"}}},
      {"Solids", {{"Box", "Box"}, {"Sphere", "Sphere"}, {"Cylinder", "Cylinder"}, {"Cone", "Cone"}, {"Torus", "Torus"},
                  {"Extrude surface", "ExtrudeSrf"}, {"Pipe", "Pipe"}, {"Cap", "Cap"}, {"Union", "BooleanUnion"},
                  {"Difference", "BooleanDifference"}, {"Intersect", "BooleanIntersection"},
                  {"Fillet edges", "FilletEdge"}, {"Chamfer", "ChamferEdge"}, {"Shell", "Shell"},
                  {"Split by plane", "SplitByPlane"}}},
      {"Transform", {{"Move", "Move"}, {"Copy", "Copy"}, {"Rotate", "Rotate"}, {"Rotate 3D", "Rotate3D"},
                     {"Scale 3D", "Scale"}, {"Scale 2D", "Scale2D"}, {"Scale 1D", "Scale1D"}, {"Scale by numbers", "ScaleNU"},
                     {"Scale by plane", "ScaleByPlane"}, {"Mirror", "Mirror"}, {"Align", "Align"}, {"Distribute", "Distribute"},
                     {"Set points", "SetPt"}, {"Project to plane", "ProjectToCPlane"}, {"Box edit", "BoxEdit"}}},
      {"Array", {{"Rectangular", "Array"}, {"Linear", "ArrayLinear"}, {"Polar", "ArrayPolar"}, {"Along curve", "ArrayCrv"},
                 {"On surface", "ArraySrf"}, {"Curve on surface", "ArrayCrvOnSrf"}}},
      {"Orient", {{"2 points", "Orient"}, {"3 points", "Orient3Pt"}, {"On surface", "OrientOnSrf"}, {"On curve", "OrientOnCrv"},
                  {"Curve to edge", "OrientCrvToEdge"}, {"To another CPlane", "RemapCPlane"}}},
      {"Deform", {{"Shear", "Shear"}, {"Stretch", "Stretch"}, {"Soft move", "SoftMove"}, {"Bend", "Bend"}, {"Twist", "Twist"},
                  {"Taper", "Taper"}, {"Maelstrom", "Maelstrom"}, {"Flow along curve", "Flow"},
                  {"Flow along surface", "FlowAlongSrf"}, {"Splop", "Splop"}}},
      {"Dimensions", {{"Dimension", "Dim"}, {"Aligned", "DimAligned"}, {"Rotated", "DimRotated"}, {"Angle", "DimAngle"},
                      {"Radius", "DimRadius"}, {"Diameter", "DimDiameter"}, {"Ordinate", "DimOrdinate"}, {"Centre mark", "Centermark"},
                      {"Curve length", "DimCurveLength"}, {"Area", "DimArea"}, {"Volume", "DimVolume"}, {"Between faces", "DimCreaseAngle"},
                      {"Move text", "DimMoveText"}, {"Recentre text", "DimRecenterText"}, {"Styles", "AnnotationStyles"}}},
      {"Text and hatch", {{"Text", "Text"}, {"Leader", "Leader"}, {"Table", "Table"}, {"Dot", "Dot"}, {"Edit text", "SetText"},
                          {"Letters as solids", "TextObject"}, {"Match style", "MatchAnnotation"}, {"Hatch", "Hatch"},
                          {"Edit hatch", "HatchEdit"}, {"Revision cloud", "RevCloud"}, {"Arrowheads", "Arrowhead"}}},
      {"Drawing from 3D", {{"Make 2D", "Make2D"}, {"Section", "Section"}, {"Plan cut", "SectionZ"}, {"Flat profile", "FlatProfile"}}},
      {"Holes", {{"Round hole", "RoundHole"}, {"Hole from curves", "MakeHole"}, {"Place hole", "PlaceHole"},
                 {"Revolved hole", "RevolvedHole"}, {"Move hole", "MoveHole"}, {"Copy hole", "CopyHole"},
                 {"Rotate hole", "RotateHole"}, {"Mirror hole", "MirrorHole"}, {"Array holes", "ArrayHole"},
                 {"Polar array holes", "ArrayHolePolar"}, {"Untrim holes", "UntrimHoles"}}},
      {"Visibility", {{"Hide", "Hide"}, {"Show all", "Show"}, {"Show some", "ShowSelected"}, {"Hide swap", "HideSwap"},
                      {"Isolate", "Isolate"}, {"Unisolate", "Unisolate"}, {"Lock", "Lock"}, {"Unlock all", "Unlock"},
                      {"Unlock some", "UnlockSelected"}, {"Lock swap", "LockSwap"}, {"Clipping plane", "ClippingPlane"},
                      {"Clipping on", "EnableClippingPlane"}, {"Clipping off", "DisableClippingPlane"},
                      {"Clipping sections", "ClippingSections"}}},
      {"CPlane", {{"3 points", "CPlane3Pt"}, {"On object", "CPlaneObject"}, {"Origin", "CPlaneOrigin"},
                  {"Elevation", "CPlaneElevation"}, {"Reset", "CPlane View"}}},
      {"Analyse", {{"Zebra", "Zebra"}, {"Environment map", "EMap"}, {"Analysis off", "ZebraOff"},
                   {"Curvature", "CurvatureAnalysis"}, {"Draft angle", "DraftAngleAnalysis"}, {"Edge continuity", "EdgeContinuity"}, {"Curvature graph", "CurvatureGraph"}, {"Graph off", "CurvatureGraphOff"},
                   {"Show naked edges", "ShowEdges"}, {"Hide naked edges", "ShowEdgesOff"},
                   {"Distance", "Distance"}, {"Volume", "Volume"}, {"Area", "Area"}, {"Size", "BoundingBox"},
                   {"What", "What"}}}};
  static const std::vector<std::pair<const char*, std::vector<Tool>>> draft = {
      {"Draw", {{"Line", "Line"}, {"Polyline", "Polyline"}, {"Rectangle", "Rectangle"}, {"Circle", "Circle"},
                {"Arc", "Arc"}, {"Polygon", "Polygon"}, {"Ellipse", "Ellipse"}, {"Interp curve", "InterpCrv"}}},
      {"Modify", {{"Trim", "Trim"}, {"Split", "Split"}, {"Extend", "Extend"}, {"Offset", "Offset"},
                  {"Fillet corners", "FilletCrv"}, {"Join", "Join"}, {"Explode", "Explode"}, {"Move", "Move"},
                  {"Copy", "Copy"}, {"Rotate", "Rotate"}, {"Mirror", "Mirror"}, {"Delete", "Delete"}}},
      {"Dimensions", {{"Dimension", "Dim"}, {"Aligned", "DimAligned"}, {"Rotated", "DimRotated"}, {"Angle", "DimAngle"},
                      {"Radius", "DimRadius"}, {"Diameter", "DimDiameter"}, {"Ordinate", "DimOrdinate"}, {"Centre mark", "Centermark"},
                      {"Curve length", "DimCurveLength"}, {"Area", "DimArea"}, {"Volume", "DimVolume"}, {"Between faces", "DimCreaseAngle"},
                      {"Move text", "DimMoveText"}, {"Recentre text", "DimRecenterText"}, {"Styles", "AnnotationStyles"}}},
      {"Text and hatch", {{"Text", "Text"}, {"Leader", "Leader"}, {"Table", "Table"}, {"Dot", "Dot"}, {"Edit text", "SetText"},
                          {"Letters as solids", "TextObject"}, {"Match style", "MatchAnnotation"}, {"Hatch", "Hatch"},
                          {"Edit hatch", "HatchEdit"}, {"Revision cloud", "RevCloud"}, {"Arrowheads", "Arrowhead"}}},
      {"From 3D", {{"Make 2D", "Make2D"}, {"Plan cut", "SectionZ"}, {"Section", "Section"}, {"Flat profile", "FlatProfile"},
                   {"Flatten", "ProjectToCPlane"}}},
      {"Measure", {{"Distance", "Distance"}, {"Length", "Length"}, {"Area", "Area"}}}};
  static const std::vector<std::pair<const char*, std::vector<Tool>>> bim = {
      {"Classify", {{"IFC class", "IfcClass"}, {"Level", "Level"}, {"Material", "Material"}, {"User text", "SetUserText"}}},
      {"Quantities", {{"Schedule", "Schedule"}, {"Volume", "Volume"}, {"Area", "Area"}}},
      {"Build", {{"Wall", "Wall"}, {"Slab", "Slab"}, {"Column", "Column"}, {"Extrude", "ExtrudeCrv"},
                 {"Plan cut", "SectionZ"}, {"Split", "SplitByPlane"}}},
      {"Levels", {{"Add level", "AddLevel"}, {"Current level", "CurrentLevel"}, {"Export IFC", "ExportIFC"}}}};
  switch (p) {
    case Persona::Draft: return draft;
    case Persona::Bim: return bim;
    default: return model;
  }
}

// Eight commands on the radial menu, per persona.
std::vector<Tool> radialFor(Persona p) {
  switch (p) {
    case Persona::Draft:
      return {{"Line", "Line"}, {"Polyline", "Polyline"}, {"Circle", "Circle"}, {"Trim", "Trim"},
              {"Offset", "Offset"}, {"Dimension", "Dim"}, {"Move", "Move"}, {"Copy", "Copy"}};
    case Persona::Bim:
      return {{"IFC class", "IfcClass"}, {"Level", "Level"}, {"Material", "Material"}, {"Schedule", "Schedule"},
              {"Box", "Box"}, {"Extrude", "ExtrudeCrv"}, {"Move", "Move"}, {"Copy", "Copy"}};
    default:
      return {{"Loft", "Loft"}, {"Sweep 2", "Sweep2"}, {"Network", "NetworkSrf"}, {"Trim", "Trim"},
              {"Extrude", "ExtrudeCrv"}, {"Blend", "BlendSrf"}, {"Move", "Move"}, {"Copy", "Copy"}};
  }
}

std::vector<FileFilter> openFilters() {
  std::vector<FileFilter> f{{"All supported", io::importExtensions()},
                            {"Akriti", {"akr"}},
                            {"STEP", {"step", "stp"}},
                            {"IGES", {"iges", "igs"}}};
  if (io::has3dmSupport()) f.insert(f.begin() + 2, {"Rhino 3D", {"3dm"}});
  return f;
}

std::string fileName(const std::string& p) {
  auto s = p.find_last_of("/\\");
  return s == std::string::npos ? p : p.substr(s + 1);
}

ImU32 col(const Color& c, int a = 255) { return IM_COL32(c.r, c.g, c.b, a); }

bool textInputActive() { return ImGui::GetIO().WantTextInput; }

}  // namespace

App::App(render::Gpu& gpu, GLFWwindow* window)
    : gpu_(gpu), window_(window), cache_(gpu), session_(doc_, [this](const std::string& m) { print(m); }) {
  const char* names[4] = {"Top", "Front", "Right", "Perspective"};
  for (int i = 0; i < 4; ++i) {
    views_[i].title = names[i];
    views_[i].cam.kind = render::viewFromName(names[i]);
    views_[i].vr = std::make_unique<render::ViewportRenderer>(gpu_, cache_);
  }
  layersUi_ = std::make_unique<LayersPanel>(doc_, [this](const std::string& m) { print(m); });
  layoutsUi_ = std::make_unique<LayoutsUi>(*this);
  draft_ = std::make_unique<DraftUi>(gpu_, DraftUi::Host{[this] { setPersona(Persona::Model); }, [this] { setPersona(Persona::Bim); }, [this] { requestQuit(); }, [this] { quit_ = true; },
                                                         [this](const std::string& p) { setPersona(Persona::Model); openFile(p); }});
  loadPrefs();
  setPersona(Persona::Model);
  nodeEditor_ = std::make_unique<NodeEditor>(graph_);
  grasshopper_ = std::make_unique<GrasshopperPanel>(doc_, [this](const std::string& m) { print(m); });
#if AKRITI_HAVE_PYTHON
  graph_.setPythonHook([this](const std::string& code, const std::map<std::string, std::string>& in,
                              std::map<std::string, std::string>& out, std::string& log) {
    if (!python_) python_ = std::make_unique<py::ScriptHost>(doc_);
    auto r = python_->runNode(code, in, out);
    log = r.output + r.error;
    return r.ok;
  });
#endif
  print(buildInfo());
  print("Graphics: " + gpu_.info().adapter + " (" + gpu_.info().backend + ")");
  print("Type a command (Box, Line, ExtrudeCrv ...), or pick a tool on the left. Right-click repeats; middle-click opens the radial menu.");
  markSaved();
  ai_ = std::make_unique<AiScreen>(*this);
}

App::~App() = default;

bool App::resting() const { return persona_ == Persona::Draft && draft_->resting(); }
std::string App::title() const {
  if (persona_ == Persona::Draft) return draft_->title();
  std::string t = currentPath_.empty() ? "Untitled" : fileName(currentPath_);
  if (unsaved()) t += " *";
  return t + " - Akriti";
}

void App::pumpAi() { ai_->pump(); }

void App::print(const std::string& line) {
  if (printTo_) *printTo_ += (printTo_->empty() ? "" : "\n") + line;
  std::stringstream ss(line);
  std::string l;
  static const bool echo = std::getenv("AKRITI_ECHO_LOG") != nullptr;  // for automated UI checks
  while (std::getline(ss, l)) {
    log_.push_back(l);
    if (echo) std::printf("%s\n", l.c_str()), std::fflush(stdout);
  }
  while (log_.size() > 400) log_.pop_front();
  scrollLog_ = true;
}

// ---- personas --------------------------------------------------------------------------------

void App::setPersona(Persona p) {
  persona_ = p;
  if (p == Persona::Draft) return;  // has a screen of its own
  ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;  // arrows, Tab and Alt have Rhino's meanings here
  for (auto& v : views_) v.opt = render::DisplayOptions{};
  if (p == Persona::Bim) {
    maximized_ = 3;
    activeView_ = 3;
  } else {
    maximized_ = -1;
  }
  for (auto& v : views_) v.fitPending = true;
}

// ---- commands -------------------------------------------------------------------------------

bool App::commandWantsPoint() const {
  auto* in = session_.currentInput();
  return in && (in->kind == InputKind::Point || (in->kind == InputKind::Number && session_.lastPoint()));
}

// A command changed the construction plane: give it to the active view.
void App::applyCPlaneChange() {
  if (std::optional<Plane> cp; session_.takeCPlaneChange(cp)) {
    auto& av = views_[activeView_];
    av.cam.customCPlane = cp;
    print(std::string("Construction plane of the ") + render::viewName(av.cam.kind) +
          (cp ? " view set" : " view follows the view again"));
  }
}

bool App::commandWantsObjects() const {
  auto* in = session_.currentInput();
  return in && in->kind == InputKind::Objects;
}

void App::startCommand(const std::string& name) {
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  print("Command: " + name);
  history_.push_back(name);
  asking_.reset();
  zoomWindow_ = false;
  if (windowCommand(name, true)) return;
  applyCPlaneChange();
  if (grasshopper_->command(name)) return;
  session_.cplane = views_[activeView_].cam.cplane();
  tellView(views_[activeView_]);
  session_.start(name);
  feedSubObjects();
  focusInput_ = true;
}

void App::runCommandLine(const std::string& line) {
  if (line.empty()) return;
  history_.push_back(line);
  historyPos_ = -1;
  if (session_.status() == CommandSession::Status::Collecting) {
    print(session_.prompt() + ": " + line);
    session_.feedText(line);
  } else {
    print("Command: " + line);
    asking_.reset();
    zoomWindow_ = false;
    if (windowCommand(line, !scripted_)) return;
    applyCPlaneChange();
    if (grasshopper_->command(line)) return;
    session_.cplane = views_[activeView_].cam.cplane();
    tellView(views_[activeView_]);
    session_.start(line);
    feedSubObjects();
  }
}

void App::submitInput() {
  std::string line = input_;
  input_.clear();
  suggestions_.clear();
  if (asking_) return answerAsking(line);
  if (line.empty()) {
    if (acceptHeldPoint()) return;
    if (session_.status() == CommandSession::Status::Collecting) session_.enter();
    else if (!session_.lastCommandName().empty()) startCommand(session_.lastCommandName());
    return;
  }
  // At the command prompt, a partly typed name picks the first suggestion (like autocomplete).
  if (session_.status() != CommandSession::Status::Collecting) {
    auto args = splitArgs(line);
    if (!args.empty() && !CommandRegistry::instance().find(args[0]) && !findAppCommand(args[0])) {
      auto c = completeCommand(args[0]);
      if (!c.empty()) line = c.front() + line.substr(args[0].size());
    }
  } else {
    if (typedConstraint(line)) return;
    // View and snap commands can be typed in the middle of another command, as in Rhino.
    auto* in = session_.currentInput();
    std::string head = line.substr(0, line.find(' '));
    if (in && in->kind != InputKind::Text)
      if (auto* c = findAppCommand(head[0] == '\'' ? head.substr(1) : head)) {
        static const std::set<std::string> nest = {"Zoom", "Pan", "RotateView", "SetView", "SetDisplayMode", "Ortho", "Planar",
                                                   "Osnap", "DisableOsnap", "Snap", "SetSnap", "Grid", "Crosshair", "UndoView",
                                                   "RedoView", "MaxViewport", "4View", "NextViewport", "Help", "OrthoAngle"};
        if (nest.count(c->name)) {
          windowCommand(c->name + line.substr(head.size()), true);
          return;
        }
      }
  }
  runCommandLine(line);
}

// ---- files ----------------------------------------------------------------------------------

bool App::unsaved() const { return doc_.changeCounter() != savedChange_ || (graph_.nodes().empty() ? "" : graph_.toJson()) != savedGraph_; }

void App::markSaved() {
  savedChange_ = doc_.changeCounter();
  savedGraph_ = graph_.nodes().empty() ? "" : graph_.toJson();
}

// Do something that would lose unsaved work: ask first, unless a script is running.
void App::askThen(std::function<void()> then) {
  if (scripted_ || !unsaved()) return then();
  if (persona_ == Persona::Draft) {
    setPersona(Persona::Model);
    askedFromDraft_ = true;
  }
  asked_ = std::move(then);
}

// Close Akriti: the model is asked about first, then each open drawing.
void App::requestQuit() {
  askThen([this] {
    if (draft_->dirty()) setPersona(Persona::Draft);
    draft_->askClose();
  });
}

void App::savePrompt() {
  if (!asked_) return;
  const char* id = "Save changes?##model";
  if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
  if (!ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) return;
  ImGui::Text("Save changes to %s?", currentPath_.empty() ? "the model, which has no file yet" : fileName(currentPath_).c_str());
  ImGui::Spacing();
  const ImVec2 size{95 * uiPx(), 0};
  int answer = 0;
  if (ImGui::Button("Save", size)) answer = 1;
  ImGui::SameLine();
  if (ImGui::Button("Don't save", size)) answer = 2;
  ImGui::SameLine();
  if (ImGui::Button("Cancel", size) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) answer = 3;
  // A save that was called off or failed leaves the question up.
  if (answer == 1 && !saveDocument(false)) answer = 0;
  if (answer) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
  if (!answer) return;
  auto then = std::exchange(asked_, nullptr);
  const bool back = std::exchange(askedFromDraft_, false);
  if (answer != 3) then();
  else if (back) setPersona(Persona::Draft);
}

void App::newDocument() {
  askThen([this] { startNew(); });
}

void App::startNew() {
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  doc_ = Document();
  graph_.fromJson("");
  grasshopper_->documentReplaced();
  currentPath_.clear();
  markSaved();
  zoomExtentsAll();
  print("New document");
}

void App::openFile(const std::string& path) {
  if (DraftUi::handles(path)) {
    setPersona(Persona::Draft);
    draft_->open(path);
    return;
  }
  const bool own = path.size() > 4 && path.substr(path.size() - 4) == ".akr";
  if (own && !scripted_ && unsaved()) return askThen([this, path] { loadFile(path, true); });
  loadFile(path, own);
}

void App::loadFile(const std::string& path, bool own) {
  try {
    if (own) {
      // A file that can't be read leaves the open model as it was.
      Document fresh;
      io::loadAkr(fresh, path);
      if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
      doc_ = std::move(fresh);
      auto g = doc_.state().notes.find("akriti.graph");
      graph_.fromJson(g != doc_.state().notes.end() ? g->second : "");
      if (!graph_.nodes().empty()) showNodes_ = true;
      grasshopper_->documentReplaced();
      currentPath_ = path;
      if (graph_.anyDirty()) graph_.evaluate(&doc_);  // running its nodes is no change to save
      markSaved();
      print("Opened " + fileName(path) + ": " + doc_.summary());
    } else {
      auto r = io::importFile(doc_, path);
      print("Imported " + fileName(path) + ": " + r.summary());
      for (auto& w : r.warnings) print("  " + w);
    }
    zoomExtentsAll();
  } catch (const std::exception& e) {
    print(std::string("Could not open ") + fileName(path) + ": " + e.what());
  }
}

void App::openDialog() {
  std::string p = openFileDialog("Open or import", openFilters());
  if (p.empty()) {
    if (!nativeDialogsAvailable()) print("No file dialog on this system; type: Open <path> is not a command yet, use akriti-cli or drag a file");
    return;
  }
  openFile(p);
}

bool App::saveDocument(bool saveAs) {
  std::string p = currentPath_;
  if (saveAs || p.empty()) p = saveFileDialog("Save Akriti document", {{"Akriti", {"akr"}}}, "untitled.akr");
  if (p.empty()) {
    if (!nativeDialogsAvailable()) print("No file dialog on this system, so there is nowhere to save to");
    return false;
  }
  try {
    if (!graph_.nodes().empty()) doc_.setNote("akriti.graph", graph_.toJson());
    io::saveAkr(doc_, p);
    currentPath_ = p;
    markSaved();
    print("Saved " + fileName(p));
    return true;
  } catch (const std::exception& e) {
    print(std::string("Save failed: ") + e.what());
    return false;
  }
}

void App::exportDialog(bool selectedOnly) {
  std::vector<FileFilter> f{{"STEP", {"step"}}, {"IGES", {"igs"}}, {"STL", {"stl"}}, {"DXF (2D, for cutting)", {"dxf"}},
                            {"SVG (2D)", {"svg"}}};
  if (io::has3dmSupport()) f.insert(f.begin(), {"Rhino 3D", {"3dm"}});
  std::string p = saveFileDialog(selectedOnly ? "Export selected" : "Export all", f, "export.3dm");
  if (p.empty()) return;
  io::ExportOptions o;
  o.selectedOnly = selectedOnly;
  try {
    io::exportFile(doc_, p, o);
    print("Exported " + fileName(p));
  } catch (const std::exception& e) {
    print(std::string("Export failed: ") + e.what());
  }
}

void App::runCommands(const std::string& list) {
  scripted_ = true;
  std::size_t a = 0;
  while (a <= list.size()) {
    std::size_t b = list.find(';', a);
    if (b == std::string::npos) b = list.size();
    std::string line = list.substr(a, b - a);
    while (!line.empty() && line.front() == ' ') line.erase(line.begin());
    if (line.rfind("persona ", 0) == 0) setPersonaByName(line.substr(8));
    else if (line.rfind("draft ", 0) == 0) {  // "draft LINE 0,0 10,0 ~": ~ is Enter, since ; ends the line here
      std::string l = line.substr(6);
      std::replace(l.begin(), l.end(), '~', ';');
      draft_->run(l);
    } else if (line == "graph demo") loadDemoGraph();
    else if (line == "graph trees") loadTreeDemoGraph();
    else if (line == "zoom all") zoomExtentsAll();
    else if (line.rfind("show sheet ", 0) == 0) sheetPreview_ = std::atoi(line.c_str() + 11) - 1;
    else if (!line.empty()) {
      // Same path as typing the line, so construction planes and selection carry over.
      if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
      // A scripted line names its objects itself; the last result's selection must not pre-fill it.
      if (line.find('#') != std::string::npos) doc_.clearSelection();
      runCommandLine(line);
      if (session_.status() == CommandSession::Status::Collecting) session_.finishWithDefaults();
      if (session_.status() == CommandSession::Status::Collecting) {
        print("\"" + line + "\" is missing: " + session_.prompt());
        session_.cancel();
      }
    }
    a = b + 1;
  }
  scripted_ = false;
  zoomExtentsAll();
}

void App::setPersonaByName(const std::string& n) {
  if (n == "Draft" || n == "draft") setPersona(Persona::Draft);
  else if (n == "BIM" || n == "Bim" || n == "bim") setPersona(Persona::Bim);
  else setPersona(Persona::Model);
}

void App::zoomExtentsAll() {
  for (auto& v : views_) v.fitPending = true;
}

// ---- frame ------------------------------------------------------------------------------------

void App::frame() {
  fps_ = ImGui::GetIO().Framerate;
  if (persona_ == Persona::Draft) {
    draft_->frame();
    ai_->draw();
    return;
  }
  if (!asked_) handleKeys();
  applyCPlaneChange();
  watchAids();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float s = ImGui::GetFontSize() / 13.0f;
  menuBar();
  float menuH = ImGui::GetFrameHeight();
  float barH = 34 * s;
  float statusH = ImGui::GetFrameHeight() + 4 * s;
  float cmdH = 150 * s;
  float leftW = leftBar_ ? 150 * s : 0.f;
  float rightW = rightBar_ ? 300 * s : 0.f;
  ImVec2 origin = vp->WorkPos;
  ImVec2 full = vp->WorkSize;
  (void)menuH;
  personaBar(origin.y, barH);
  float top = origin.y + barH;
  float bottom = origin.y + full.y - statusH - cmdH;
  if (leftBar_) toolPalette({origin.x, top}, {leftW, bottom - top});
  if (rightBar_) sidePanel({origin.x + full.x - rightW, top}, {rightW, bottom - top});
  float viewH = bottom - top;
  if (showNodes_) {
    float nodesH = std::floor(viewH * 0.45f);
    viewH -= nodesH;
    ImGui::SetNextWindowPos({origin.x + leftW, top + viewH});
    ImGui::SetNextWindowSize({full.x - leftW - rightW, nodesH});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("##nodes", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    nodeEditor_->draw(doc_);
    ImGui::End();
    ImGui::PopStyleVar();
  }
  viewportArea({origin.x + leftW, top}, {full.x - leftW - rightW, viewH});
  commandArea({origin.x, bottom}, {full.x, cmdH});
  statusBar({origin.x, bottom + cmdH}, {full.x, statusH});
  grasshopper_->frame(s);
  radialMenu();
  optionWindow();
  stylesWindow();
  layersUi_->windows();
  layoutsUi_->windows();
  savePrompt();
  if (showAbout_) aboutWindow();
  ai_->draw();
  helpWindow();
  historyWindow();
  keysWindow();
}

void App::menuBar() {
  if (!ImGui::BeginMainMenuBar()) return;
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New", "Ctrl+N")) newDocument();
    if (ImGui::MenuItem("Open or import...", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save", "Ctrl+S")) saveDocument(false);
    if (ImGui::MenuItem("Save as...")) saveDocument(true);
    ImGui::Separator();
    if (ImGui::MenuItem("Export all...")) exportDialog(false);
    if (ImGui::MenuItem("Export selected...", nullptr, false, !doc_.selection().empty())) exportDialog(true);
    ImGui::Separator();
    if (ImGui::MenuItem("Print...", "Ctrl+P")) layoutsUi_->command("Print");
    ImGui::Separator();
    if (ImGui::MenuItem("Quit", "Ctrl+Q")) requestQuit();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    if (ImGui::MenuItem(("Undo " + doc_.undoLabel()).c_str(), "Ctrl+Z", false, doc_.canUndo())) doc_.undo();
    if (ImGui::MenuItem(("Redo " + doc_.redoLabel()).c_str(), "Ctrl+Y", false, doc_.canRedo())) doc_.redo();
    ImGui::Separator();
    if (ImGui::MenuItem("Cut", "Ctrl+X", false, !doc_.selection().empty())) runShortcut("Cut");
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, !doc_.selection().empty())) runShortcut("CopyToClipboard");
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, !clipboard_.empty())) runShortcut("Paste");
    ImGui::Separator();
    if (ImGui::MenuItem("Select all", "Ctrl+A")) runCommandLine("SelAll");
    if (ImGui::MenuItem("Select none", "Esc")) doc_.clearSelection();
    if (ImGui::MenuItem("Delete", "Del", false, !doc_.selection().empty())) runCommandLine("Delete");
    ImGui::Separator();
    if (ImGui::MenuItem("Record history", nullptr, history::recording()))
      runCommandLine(history::recording() ? "History No Yes" : "History Yes Yes");
    if (ImGui::MenuItem("Update history now")) runCommandLine("HistoryUpdate");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    if (ImGui::MenuItem("Zoom extents", "Ctrl+Alt+E")) zoomExtentsAll();
    if (ImGui::MenuItem("Four viewports", nullptr, maximized_ < 0)) maximized_ = maximized_ < 0 ? activeView_ : -1;
    auto& o = views_[activeView_].opt;
    ImGui::MenuItem("Shaded", nullptr, &o.shaded);
    ImGui::MenuItem("Rendered", nullptr, &o.rendered);
    ImGui::MenuItem("Edges", nullptr, &o.edges);
    ImGui::MenuItem("X-ray", nullptr, &o.xray);
    ImGui::MenuItem("Grid", "F7", &o.grid);
    if (ImGui::MenuItem("Print display (print colours and widths)", nullptr, printDisplay_)) runCommandLine("PrintDisplay");
    if (ImGui::MenuItem("Linetypes", nullptr, linetypeDisplay_)) runCommandLine("LinetypeDisplay");
    if (ImGui::MenuItem("Crosshair", nullptr, &crosshair_)) savePrefs();
    if (ImGui::MenuItem("Gumball", nullptr, &gumballOn_)) savePrefs();
    if (ImGui::BeginMenu("Gumball alignment")) {
      if (ImGui::MenuItem("Construction plane", nullptr, gumballAlign_ == GumballAlign::CPlane))
        gumballAlign_ = GumballAlign::CPlane, savePrefs();
      if (ImGui::MenuItem("World", nullptr, gumballAlign_ == GumballAlign::World))
        gumballAlign_ = GumballAlign::World, savePrefs();
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Reset construction plane")) views_[activeView_].cam.customCPlane.reset();
    ImGui::Separator();
    if (ImGui::MenuItem("Undo view change")) runCommandLine("UndoView");
    if (ImGui::MenuItem("Redo view change")) runCommandLine("RedoView");
    if (ImGui::MenuItem("Isometric")) runCommandLine("Isometric");
    if (ImGui::MenuItem("Plan (look down on the construction plane)")) runCommandLine("Plan");
    {
      auto& c = views_[activeView_].cam;
      bool par = c.kind == render::ViewKind::Perspective && c.parallel;
      if (c.kind == render::ViewKind::Perspective && ImGui::MenuItem("Parallel projection", nullptr, par))
        runCommandLine(par ? "Perspective" : "Parallel");
    }
    if (ImGui::MenuItem("Lock this view", nullptr, views_[activeView_].locked)) runCommandLine("LockViewport");
    if (ImGui::MenuItem("Show directions of the selection")) runCommandLine("ShowDir");
    if (ImGui::MenuItem("Hide directions")) runCommandLine("ShowDirOff");
    if (ImGui::MenuItem("Save a picture of this view")) runCommandLine("ViewCaptureToFile");
    if (ImGui::MenuItem("Grasshopper", nullptr, grasshopper_->shown())) runCommandLine("Grasshopper");
    if (ImGui::MenuItem("Tool palette", nullptr, leftBar_)) leftBar_ = !leftBar_;
    if (ImGui::MenuItem("Side panel", nullptr, rightBar_)) rightBar_ = !rightBar_;
    ImGui::EndMenu();
  }
  layoutsUi_->menu();
  if (ImGui::BeginMenu("Commands")) {
    std::map<std::string, std::vector<const CommandDef*>> groups;
    for (auto* c : CommandRegistry::instance().all()) groups[c->group].push_back(c);
    for (auto& [g, cmds] : groups)
      if (ImGui::BeginMenu(g.c_str())) {
        for (auto* c : cmds)
          if (ImGui::MenuItem(c->name.c_str())) startCommand(c->name);
        ImGui::EndMenu();
      }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    if (ImGui::MenuItem("Command help", "F1")) runShortcut("Help");
    if (ImGui::MenuItem("Keyboard shortcuts")) showKeys_ = true;
    if (ImGui::MenuItem("Command history", "F2")) showHistory_ = true;
    ImGui::Separator();
    if (ImGui::MenuItem("Example nodes: drilled panel")) loadDemoGraph();
    if (ImGui::MenuItem("Example nodes: data trees")) loadTreeDemoGraph();
    ImGui::Separator();
    if (ImGui::MenuItem("About Akriti")) showAbout_ = true;
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}

void App::personaBar(float y, float h) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({vp->WorkPos.x, y});
  ImGui::SetNextWindowSize({vp->WorkSize.x, h});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8, 4});
  ImGui::Begin("##personas", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  // Persona switcher, top left: one document, three ways of working on it.
  struct P {
    Persona p;
    const char* label;
    ImVec4 color;
  };
  const P ps[] = {{Persona::Draft, "Draft 2D", {0.26f, 0.48f, 0.80f, 1}},
                  {Persona::Model, "Model 3D", {0.84f, 0.50f, 0.18f, 1}},
                  {Persona::Bim, "BIM", {0.30f, 0.62f, 0.38f, 1}}};
  for (auto& p : ps) {
    bool on = persona_ == p.p;
    ImGui::PushStyleColor(ImGuiCol_Button, on ? p.color : ImVec4(0.30f, 0.31f, 0.33f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(p.color.x, p.color.y, p.color.z, 0.8f));
    if (ImGui::Button(p.label, {90 * ImGui::GetFontSize() / 13.0f, 0})) setPersona(p.p);
    ImGui::PopStyleColor(2);
    ImGui::SameLine();
  }
  ImGui::TextDisabled("|");
  ImGui::SameLine();
  // Quick toggles that apply to every persona.
  auto& o = views_[activeView_].opt;
  ImGui::Checkbox("Shaded", &o.shaded);
  ImGui::SameLine();
  ImGui::Checkbox("Rendered", &o.rendered);
  ImGui::SameLine();
  ImGui::Checkbox("X-ray", &o.xray);
  ImGui::SameLine();
  ImGui::Checkbox("Grid", &o.grid);
  ImGui::SameLine();
  if (ImGui::Button("Zoom all")) zoomExtentsAll();
  ImGui::SameLine();
  if (ImGui::Button(maximized_ < 0 ? "One view" : "Four views")) maximized_ = maximized_ < 0 ? activeView_ : -1;
  ImGui::SameLine();
  if (ImGui::Button(showNodes_ ? "Hide nodes" : "Nodes")) showNodes_ = !showNodes_;
  ImGui::SameLine();
  if (ImGui::Button("Undo") && doc_.canUndo()) doc_.undo();
  ImGui::SameLine();
  if (ImGui::Button("Redo") && doc_.canRedo()) doc_.redo();
  ImGui::End();
  ImGui::PopStyleVar();
}

void App::toolPalette(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##tools", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  float w = ImGui::GetContentRegionAvail().x;
  for (auto& [group, tools] : toolsFor(persona_)) {
    ImGui::SeparatorText(group);
    for (auto& t : tools) {
      bool running = session_.status() == CommandSession::Status::Collecting && session_.command() &&
                     session_.command()->name == t.command;
      if (running) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
      if (ImGui::Button(t.label, {w, 0})) startCommand(t.command);
      if (running) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered()) {
        if (auto* c = CommandRegistry::instance().find(t.command)) ImGui::SetTooltip("%s\n%s", c->name.c_str(), c->help.c_str());
      }
    }
  }
  ImGui::End();
}

void App::sidePanel(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##side", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  if (ImGui::BeginTabBar("side")) {
    if (ImGui::BeginTabItem("Properties", nullptr, showSideTab_ == 0 ? ImGuiTabItemFlags_SetSelected : 0)) {
      propertiesPanel();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Layers", nullptr, showSideTab_ == 1 ? ImGuiTabItemFlags_SetSelected : 0)) {
      layersPanel();
      ImGui::EndTabItem();
    }
    if (persona_ == Persona::Model && ImGui::BeginTabItem("Sheets")) {
      sheetsPanel();
      ImGui::EndTabItem();
    }
    if (persona_ == Persona::Bim && ImGui::BeginTabItem("Schedule")) {
      schedulePanel();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Python")) {
      pythonPanel();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("AI")) {
      ai_->tab();
      ImGui::EndTabItem();
    }
    showSideTab_ = -1;
    ImGui::EndTabBar();
  }
  ImGui::End();
}

void App::layersPanel() {
  if (layersUi_->floating()) ImGui::TextDisabled("The layers are in a window of their own.");
  else layersUi_->draw();
}

void App::propertiesPanel() {
  const auto& sel = doc_.selection();
  if (sel.empty()) {
    ImGui::TextWrapped("%s", doc_.summary().c_str());
    ImGui::Spacing();
    ImGui::TextDisabled("Select an object to see and edit its properties.");
    ImGui::Spacing();
    ImGui::Text("Units: %s", unitName(doc_.state().units));
    ImGui::Text("Tolerance: %.4f mm", doc_.state().absoluteTolerance);
    return;
  }
  if (sel.size() > 1) {
    ImGui::Text("%zu objects selected", sel.size());
    double vol = 0;
    for (auto id : sel)
      if (auto o = doc_.get(id); o && o->kind() == GeomKind::Solid) vol += geom::volume(o->shape);
    if (vol > 0) ImGui::Text("Total volume: %.1f cm³", vol / 1000);
    // The outermost group shared by every selected object, if there is one.
    std::string shared;
    bool same = true;
    for (auto id : sel) {
      auto o = doc_.get(id);
      std::string g = o && !o->groups.empty() ? o->groups.back() : "";
      if (id == *sel.begin()) shared = g;
      else if (g != shared) same = false;
    }
    if (same && !shared.empty()) ImGui::Text("Group: %s", shared.c_str());
    annotationProperties();
    layersUi_->objectProperties();
    return;
  }
  ObjectId id = *sel.begin();
  auto o = doc_.get(id);
  if (!o) return;
  ImGui::Text("#%llu  %s", (unsigned long long)id, o->detail ? "detail" : geomKindName(o->kind()));
  if (!o->detail) ImGui::TextWrapped("%s", geom::describe(o->shape).c_str());
  if (!o->groups.empty()) {
    std::string g;
    for (auto it = o->groups.rbegin(); it != o->groups.rend(); ++it) g += (g.empty() ? "" : " > ") + *it;
    ImGui::TextWrapped("Group: %s", g.c_str());
  }
  annotationProperties();
  o = doc_.get(id);
  if (!o) return;
  std::string name = o->name;
  if (ImGui::InputText("Name", &name, ImGuiInputTextFlags_EnterReturnsTrue)) {
    Object m = *o;
    m.name = name;
    doc_.replace(id, m);
  }
  // Layer
  const Layer* l = doc_.layer(o->layer);
  if (ImGui::BeginCombo("Layer", l ? doc_.layerPath(l->id).c_str() : "?")) {
    for (auto& ly : doc_.state().layers)
      if (ImGui::Selectable((doc_.layerPath(ly.id) + "##" + std::to_string(ly.id)).c_str(), ly.id == o->layer)) {
        Object m = *o;
        m.layer = ly.id;
        doc_.replace(id, m);
      }
    ImGui::EndCombo();
  }
  bool byLayer = !o->color.has_value();
  if (ImGui::Checkbox("Colour by layer", &byLayer)) {
    Object m = *o;
    if (byLayer) m.color.reset();
    else m.color = doc_.displayColor(*o);
    doc_.replace(id, m);
  }
  if (o->color) {
    float c[3] = {o->color->r / 255.f, o->color->g / 255.f, o->color->b / 255.f};
    if (ImGui::ColorEdit3("Colour", c)) {
      Object m = *o;
      m.color = Color{std::uint8_t(c[0] * 255), std::uint8_t(c[1] * 255), std::uint8_t(c[2] * 255), 255};
      doc_.replace(id, m);
    }
  }
  // Render material (shown in Rendered views)
  if (o->kind() != GeomKind::Curve && o->kind() != GeomKind::Point && !o->annotation) {
    const RenderMaterial* cur = materialOf(*o);
    if (ImGui::BeginCombo("Material", cur ? cur->name.c_str() : "(display colour)")) {
      if (ImGui::Selectable("(display colour)", !cur)) {
        Object m = *o;
        m.userText.erase(kMaterialKey);
        doc_.replace(id, m);
      }
      std::string group;
      for (auto& mat : materialLibrary()) {
        if (mat.group != group) ImGui::SeparatorText((group = mat.group).c_str());
        if (ImGui::Selectable(mat.name.c_str(), cur == &mat)) {
          Object m = *o;
          m.userText[kMaterialKey] = mat.name;
          doc_.replace(id, m);
          views_[activeView_].opt.rendered = true;
        }
      }
      ImGui::EndCombo();
    }
    // Image texture, laid from three sides.
    auto tm = textureOf(*o);
    std::string label = tm ? fileName(tm->path) : std::string("(none)");
    if (ImGui::Button(("Image: " + label).c_str())) {
      std::string path = openFileDialog("Image texture", {{"Images", {"png", "jpg", "jpeg", "bmp", "tga"}}});
      if (!path.empty()) {
        Object m = *o;
        m.userText[kTextureKey] = encodeTexture({path, tm ? tm->size : 1000.0});
        doc_.replace(id, m);
        views_[activeView_].opt.rendered = true;
      }
    }
    if (tm) {
      ImGui::SameLine();
      if (ImGui::SmallButton("Remove")) {
        Object m = *o;
        m.userText.erase(kTextureKey);
        doc_.replace(id, m);
      } else {
        float size = float(tm->size);
        if (ImGui::InputFloat("Repeat (mm)", &size, 0, 0, "%.0f", ImGuiInputTextFlags_EnterReturnsTrue) && size > 0) {
          Object m = *o;
          m.userText[kTextureKey] = encodeTexture({tm->path, size});
          doc_.replace(id, m);
        }
      }
    }
  }
  layoutsUi_->detailProperties(id);
  layersUi_->objectProperties();
  ImGui::SeparatorText("Size");
  auto b = geom::boundingBox(o->shape, true);
  ImGui::Text("Box: %.3f × %.3f × %.3f mm", b.size().x, b.size().y, b.size().z);
  if (o->kind() == GeomKind::Solid) ImGui::Text("Volume: %.3f cm³", geom::volume(o->shape) / 1000);
  if (o->kind() == GeomKind::Solid || o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface)
    ImGui::Text("Area: %.3f cm²", geom::area(o->shape) / 100);
  if (o->kind() == GeomKind::Curve) ImGui::Text("Length: %.3f mm", geom::length(o->shape));

  ImGui::SeparatorText("User text");
  for (auto& [k, v] : o->userText) {
    ImGui::PushID(k.c_str());
    std::string val = v;
    if (ImGui::InputText(k.c_str(), &val, ImGuiInputTextFlags_EnterReturnsTrue)) {
      Object m = *o;
      m.userText[k] = val;
      doc_.replace(id, m);
    }
    ImGui::PopID();
  }
  static std::string key, value;
  ImGui::SetNextItemWidth(90);
  ImGui::InputTextWithHint("##k", "key", &key);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-40);
  ImGui::InputTextWithHint("##v", "value", &value);
  ImGui::SameLine();
  if (ImGui::Button("+") && !key.empty()) {
    Object m = *o;
    m.userText[key] = value;
    doc_.replace(id, m);
    key.clear();
    value.clear();
  }
  if (persona_ == Persona::Bim || o->bim) {
    ImGui::SeparatorText("BIM");
    BimComponent bc = o->bim.value_or(BimComponent{});
    bool changed = false;
    changed |= ImGui::InputText("IFC class", &bc.ifcClass, ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputText("Level", &bc.level, ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputText("Material", &bc.material, ImGuiInputTextFlags_EnterReturnsTrue);
    if (changed) {
      Object m = *o;
      m.bim = bc;
      doc_.replace(id, m);
    }
  }
  if (ImGui::CollapsingHeader("Face names")) {
    for (std::size_t i = 0; i < o->names.faces.size(); ++i)
      ImGui::BulletText("F%zu  %s", i + 1, o->names.faces[i].c_str());
  }
}

void App::schedulePanel() {
  struct Row {
    int count = 0;
    double volume = 0;
  };
  std::map<std::tuple<std::string, std::string, std::string>, Row> rows;
  for (auto id : doc_.objectIds()) {
    auto o = doc_.get(id);
    auto key = o->bim ? std::make_tuple(o->bim->ifcClass, o->bim->level, o->bim->material)
                      : std::make_tuple(std::string("(unclassified)"), std::string(), std::string());
    auto& r = rows[key];
    r.count++;
    if (o->kind() == GeomKind::Solid) r.volume += geom::volume(o->shape);
  }
  if (ImGui::BeginTable("sched", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable)) {
    for (auto* h : {"Class", "Level", "Material", "Count", "Volume m³"}) ImGui::TableSetupColumn(h);
    ImGui::TableHeadersRow();
    for (auto& [k, r] : rows) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(std::get<0>(k).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(std::get<1>(k).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(std::get<2>(k).c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%d", r.count);
      ImGui::TableNextColumn();
      ImGui::Text("%.4f", r.volume / 1e9);
    }
    ImGui::EndTable();
  }
}

void App::pythonPanel() {
#if AKRITI_HAVE_PYTHON
  ImGui::InputTextMultiline("##py", &pyCode_, {-1, ImGui::GetContentRegionAvail().y * 0.55f},
                            ImGuiInputTextFlags_AllowTabInput);
  if (ImGui::Button("Run script (Ctrl+Enter)", {-1, 0}) ||
      (ImGui::IsKeyDown(ImGuiMod_Ctrl) && ImGui::IsKeyPressed(ImGuiKey_Enter) && textInputActive())) {
    if (!python_) python_ = std::make_unique<py::ScriptHost>(doc_);
    auto r = python_->runString(pyCode_);
    pyOutput_ = r.output + (r.ok ? "" : r.error);
    if (!r.ok) print("Python error: " + r.error.substr(0, r.error.find('\n')));
  }
  ImGui::InputTextMultiline("##pyout", &pyOutput_, {-1, -1}, ImGuiInputTextFlags_ReadOnly);
#else
  ImGui::TextWrapped("This build was made without Python.");
#endif
}

void App::nodesPanel() {}

void App::loadDemoGraph() {
  // A drilled shelf panel: width slider -> box; hole count -> Python spacing -> series of holes.
  graph_.fromJson("");
  using graph::Value;
  auto width = graph_.addNode("Number", 0, 0);
  graph_.node(width)->label = "Width";
  graph_.setParam(width, 0, 800.0);
  auto holes = graph_.addNode("Number", 0, 90);
  graph_.node(holes)->label = "Holes";
  graph_.setParam(holes, 0, 5.0);
  auto py = graph_.addNode("Python", 230, 60);
  graph_.node(py)->label = "Spacing (Python)";
  graph_.setCode(py, "a = x / (y + 1)\nb = a\nc = int(y)", {"a", "b", "c"});
  graph_.connect(width, 0, py, 0);
  graph_.connect(holes, 0, py, 1);
  auto series = graph_.addNode("Series", 460, 120);
  graph_.connect(py, 0, series, 0);
  graph_.connect(py, 1, series, 1);
  graph_.connect(py, 2, series, 2);
  auto pt = graph_.addNode("Point", 690, 150);
  graph_.setParam(pt, 1, 150.0);
  graph_.setParam(pt, 2, -1.0);
  graph_.connect(series, 0, pt, 0);
  auto cyl = graph_.addNode("Cylinder", 920, 170);
  graph_.setParam(cyl, 1, 17.5);
  graph_.setParam(cyl, 2, 20.0);
  graph_.connect(pt, 0, cyl, 0);
  graph_.node(cyl)->bake = false;
  auto box = graph_.addNode("Box", 460, -40);
  graph_.setParam(box, 2, 300.0);
  graph_.connect(width, 0, box, 1);
  graph_.node(box)->bake = false;
  auto diff = graph_.addNode("Difference", 1150, 40);
  graph_.connect(box, 0, diff, 0);
  graph_.connect(cyl, 0, diff, 1);
  auto fillet = graph_.addNode("Fillet", 1380, 40);
  graph_.setParam(fillet, 1, 1.5);
  graph_.connect(diff, 0, fillet, 0);
  graph_.node(diff)->bake = false;
  showNodes_ = true;
}

void App::aboutWindow() {
  ImGui::SetNextWindowSize({460, 0}, ImGuiCond_Appearing);
  if (ImGui::Begin("About Akriti", &showAbout_, ImGuiWindowFlags_NoCollapse)) {
    ImGui::TextUnformatted(buildInfo().c_str());
    ImGui::Text("Graphics: %s via %s (%s)", gpu_.info().adapter.c_str(), gpu_.info().backend.c_str(),
                gpu_.info().type.c_str());
    ImGui::Separator();
    ImGui::TextWrapped(
        "Open-source CAD for drafting, modelling and BIM over one document. Built on OpenCASCADE (LGPL 2.1 with "
        "exception), openNURBS (MIT), wgpu-native (MIT/Apache 2.0), Dear ImGui (MIT), GLFW (zlib), pybind11 (BSD) "
        "and nlohmann/json (MIT). See THIRD_PARTY_LICENSES.md.");
  }
  ImGui::End();
}

// ---- command area ----------------------------------------------------------------------------

void App::commandArea(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##command", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  float inputH = ImGui::GetFrameHeightWithSpacing();
  ImGui::BeginChild("log", {0, -inputH}, ImGuiChildFlags_None);
  for (auto& l : log_) {
    bool err = l.find("failed") != std::string::npos || l.find("Unknown") != std::string::npos ||
               l.find(": the ") != std::string::npos || l.find("error") != std::string::npos;
    if (err) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.55f, 0.45f, 1));
    ImGui::TextUnformatted(l.c_str());
    if (err) ImGui::PopStyleColor();
  }
  if (scrollLog_) {
    ImGui::SetScrollHereY(1.0f);
    scrollLog_ = false;
  }
  ImGui::EndChild();

  std::string prompt = asking_ ? asking_->ask + (asking_->def.empty() ? "" : " <" + asking_->def + ">")
                       : session_.status() == CommandSession::Status::Collecting ? promptText()
                                                                                 : "Command";
  if (std::string held = aidsText(); !held.empty() && !asking_) prompt += " [" + held + "]";
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1), "%s:", prompt.c_str());
  ImGui::SameLine();
  // Choices can be clicked, as Rhino's command-line options can.
  if (asking_ && !asking_->options.empty()) {
    std::string pick;
    for (auto& o : asking_->options) {
      if (ImGui::SmallButton(o.c_str())) pick = o;
      ImGui::SameLine();
    }
    if (!pick.empty()) {
      answerAsking(pick);
      focusInput_ = true;
    }
  } else if (optionRow()) {
    focusInput_ = true;
  }
  ImGui::SetNextItemWidth(-1);
  if (focusInput_) {
    ImGui::SetKeyboardFocusHere();
    focusInput_ = false;
  }
  auto cb = [](ImGuiInputTextCallbackData* d) -> int {
    auto* self = static_cast<App*>(d->UserData);
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
      if (d->EventChar != ' ' || !self->spaceSubmits()) return 0;
      self->spaceEnter_ = true;
      return 1;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
      if (self->cursorToEnd_) {
        d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen;
        self->cursorToEnd_ = false;
      }
      return 0;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
      // With nothing typed the arrow keys belong to the view; Ctrl+Up and Ctrl+Down recall lines.
      if (self->history_.empty() || ImGui::GetIO().KeyAlt ||
          (d->BufTextLen == 0 && !ImGui::GetIO().KeyCtrl))
        return 0;
      int n = int(self->history_.size());
      if (d->EventKey == ImGuiKey_UpArrow) self->historyPos_ = self->historyPos_ < 0 ? n - 1 : std::max(0, self->historyPos_ - 1);
      else if (self->historyPos_ >= 0) self->historyPos_ = self->historyPos_ + 1 >= n ? -1 : self->historyPos_ + 1;
      d->DeleteChars(0, d->BufTextLen);
      if (self->historyPos_ >= 0) d->InsertChars(0, self->history_[self->historyPos_].c_str());
    } else if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion && d->BufTextLen > 0 && !self->suggestions_.empty()) {
      d->DeleteChars(0, d->BufTextLen);
      d->InsertChars(0, self->suggestions_.front().c_str());
    }
    return 0;
  };
  spaceEnter_ = false;
  bool enter = ImGui::InputText("##cmd", &input_,
                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                                    ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackCharFilter |
                                    ImGuiInputTextFlags_CallbackAlways,
                                cb, this);
  bool inputActive = ImGui::IsItemActive();
  cmdActive_ = inputActive;
  enter = enter || spaceEnter_;
  ImVec2 inputPos = ImGui::GetItemRectMin();
  if (ImGui::BeginPopupContextItem("recent")) {
    // Right-click: the last commands, newest first.
    std::set<std::string> seen;
    std::string pick;
    for (std::size_t i = history_.size(); i-- > 0 && seen.size() < 20;)
      if (seen.insert(history_[i]).second && ImGui::MenuItem(history_[i].c_str())) pick = history_[i];
    if (!pick.empty()) runCommandLine(pick);
    ImGui::EndPopup();
  }
  if (enter) {
    submitInput();
    ImGui::ClearActiveID();  // the box starts empty again next frame
    focusInput_ = true;
  }
  // Autocomplete list above the command line while typing a command name.
  suggestions_.clear();
  if (inputActive && !input_.empty() && session_.status() != CommandSession::Status::Collecting &&
      input_.find(' ') == std::string::npos && !asking_)
    suggestions_ = completeCommand(input_);
  if (!suggestions_.empty()) {
    int n = std::min<int>(int(suggestions_.size()), 8);
    float h = n * ImGui::GetTextLineHeightWithSpacing() + 8;
    ImGui::SetNextWindowPos({inputPos.x, inputPos.y - h - 2});
    ImGui::SetNextWindowSize({680 * uiPx(), h});
    ImGui::Begin("##suggest", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_Tooltip);
    for (int i = 0; i < n; ++i) {
      auto* c = CommandRegistry::instance().find(suggestions_[i]);
      ImGui::Text("%s", suggestions_[i].c_str());
      auto* w = c ? nullptr : findAppCommand(suggestions_[i]);
      if (c || w) {
        ImGui::SameLine(230 * uiPx());
        ImGui::TextDisabled("%s", (c ? c->help : w->help).substr(0, 60).c_str());
      }
    }
    ImGui::End();
  }
  ImGui::End();
}

void App::statusBar(const ImVec2& pos, const ImVec2& size) {
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8, 2});
  ImGui::Begin("##status", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  if (hoverValid_) {
    const Vec3& p = hoverSnap_.point;
    ImGui::Text("x %.3f  y %.3f  z %.3f", p.x, p.y, p.z);
  } else {
    ImGui::TextDisabled("x -  y -  z -");
  }
  ImGui::SameLine(290 * uiPx());
  bool prefsChanged = false;
  auto toggle = [&](const char* label, bool& v, const char* tip = nullptr) {
    ImGui::PushStyleColor(ImGuiCol_Button, v ? ImVec4(0.25f, 0.45f, 0.70f, 1) : ImVec4(0.25f, 0.26f, 0.28f, 1));
    if (ImGui::SmallButton(label)) v = !v, prefsChanged = true;
    ImGui::PopStyleColor();
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    ImGui::SameLine();
  };
  toggle("Osnap", snaps_.osnap, "Object snaps on or off (hold Alt to turn them the other way for a moment)");
  ImGui::BeginDisabled(!snaps_.osnap);
  toggle("End", snaps_.end);
  toggle("Mid", snaps_.mid);
  toggle("Cen", snaps_.center);
  toggle("Near", snaps_.near);
  toggle("Point", snaps_.point);
  ImGui::EndDisabled();
  toggle("Grid Snap", snaps_.grid, "F9: points land on the grid");
  toggle("Ortho", snaps_.ortho, "F8: hold points to 90 degree steps from the last point (Shift turns it the other way)");
  toggle("Planar", snaps_.planar, "Keep points level with the last one");
  toggle("Gumball", gumballOn_, "Handles for moving, turning and scaling the selection");
  {
    bool filtered = selFilter_.on && !(selFilter_.points && selFilter_.curves && selFilter_.surfaces &&
                                       selFilter_.polysurfaces && selFilter_.meshes && selFilter_.annotations);
    ImGui::PushStyleColor(ImGuiCol_Button, filtered ? ImVec4(0.70f, 0.45f, 0.15f, 1) : ImVec4(0.25f, 0.26f, 0.28f, 1));
    if (ImGui::SmallButton("Filter")) ImGui::OpenPopup("selfilter");
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Selection filter: which kinds of object can be picked");
    selectionFilterPopup();
    ImGui::SameLine();
  }
  if (prefsChanged) savePrefs();
  ImGui::TextDisabled("|");
  ImGui::SameLine();
  layersUi_->statusPane();
  ImGui::SameLine();
  ImGui::Text("|  %s  |  %s", unitName(doc_.state().units), doc_.summary().c_str());
  ImGui::SameLine(ImGui::GetWindowWidth() - 330 * uiPx());
  ImGui::TextDisabled("%s %s | %llu tris | %.0f fps", gpu_.info().backend.c_str(), gpu_.info().type.c_str(),
                      (unsigned long long)cache_.triangleCount(), fps_);
  ImGui::End();
  ImGui::PopStyleVar();
}

// ---- viewports --------------------------------------------------------------------------------

void App::viewportArea(const ImVec2& pos, const ImVec2& whole) {
  ImVec2 size = whole;
  // Every view draws the cursor's point, so where it was is kept until all are drawn.
  hoverSeen_ = false;
  struct Settle {
    App& a;
    ~Settle() {
      a.hoverValid_ = a.hoverSeen_;
      if (!a.hoverSeen_) a.hoverView_ = -1;
    }
  } settle{*this};
  if (sheetPreview_ >= 0) {
    sheetPreview(pos, size);
    if (sheetPreview_ >= 0) return;
  }
  if (layoutsUi_->area(pos, size)) return;  // the page tabs, and a page when one is open
  if (maximized_ >= 0) {
    views_[maximized_].pos = pos;
    views_[maximized_].size = size;
    viewport(views_[maximized_], maximized_);
    return;
  }
  ImVec2 half{std::floor(size.x / 2), std::floor(size.y / 2)};
  for (int i = 0; i < 4; ++i) {
    views_[i].pos = {pos.x + (i % 2) * half.x, pos.y + (i / 2) * half.y};
    views_[i].size = {i % 2 ? size.x - half.x : half.x, i / 2 ? size.y - half.y : half.y};
    viewport(views_[i], i);
  }
}

std::vector<render::OverlayLine> App::previewLines(const ViewPanel& v) const {
  std::vector<render::OverlayLine> out;
  if (session_.status() != CommandSession::Status::Collecting) return out;
  if (session_.command()->preview) return commandPreview();  // stays while the mouse is on the options
  if (!hoverValid_) return out;
  const Color live{220, 60, 40};
  const auto& pend = session_.pendingPoints();
  for (std::size_t i = 1; i < pend.size(); ++i) out.push_back({pend[i - 1], pend[i], live});
  auto last = session_.lastPoint();
  auto* in = session_.currentInput();
  if (!in) return out;
  if (!last) return out;
  Vec3 cur = hoverSnap_.point;
  std::string cmd = session_.command() ? session_.command()->name : "";
  Plane cp = v.cam.cplane();
  if ((cmd == "Rectangle" || cmd == "Box" || cmd == "Plane" || cmd == "Detail") && in->kind == InputKind::Point) {
    Vec3 d = cur - *last;
    Vec3 a = *last, b = *last + cp.xAxis * d.dot(cp.xAxis), c = b + cp.yAxis * d.dot(cp.yAxis),
         e = *last + cp.yAxis * d.dot(cp.yAxis);
    out.push_back({a, b, live});
    out.push_back({b, c, live});
    out.push_back({c, e, live});
    out.push_back({e, a, live});
  } else if ((cmd == "Circle" || cmd == "Sphere" || cmd == "Cylinder" || cmd == "Polygon") &&
             in->kind == InputKind::Number) {
    double r = (cur - *last).length();
    Vec3 prev;
    for (int i = 0; i <= 64; ++i) {
      double a = 2 * kPi * i / 64;
      Vec3 p = *last + cp.xAxis * (r * std::cos(a)) + cp.yAxis * (r * std::sin(a));
      if (i) out.push_back({prev, p, live});
      prev = p;
    }
    out.push_back({*last, cur, Color{120, 120, 120}});
  } else {
    out.push_back({*last, cur, live});
  }
  return out;
}

void App::viewport(ViewPanel& v, int index) {
  ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos(v.pos);
  ImGui::SetNextWindowSize(v.size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {1, 1});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
  char name[32];
  std::snprintf(name, sizeof name, "##view%d", index);
  ImGui::Begin(name, nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImVec2 avail = ImGui::GetContentRegionAvail();
  float scale = io.DisplayFramebufferScale.x;
  std::uint32_t pw = std::uint32_t(std::max(1.f, avail.x * scale)), ph = std::uint32_t(std::max(1.f, avail.y * scale));
  v.vr->resize(pw, ph);
  if (v.fitPending && avail.x > 4 && avail.y > 4) {
    if (index < 4) v.cam.zoomExtents(doc_.boundingBox(), double(pw) / ph);
    else layoutsUi_->fit(v, double(pw) / ph);
    v.fitPending = false;
  }
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("canvas", avail,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  bool hovered = ImGui::IsItemHovered();
  ImVec2 m = io.MousePos;
  double mx = (m.x - p0.x) * scale, my = (m.y - p0.y) * scale;

  const bool passive = layoutsUi_->passive(index);  // the page around the detail being worked in
  if (hovered && index >= 4 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !pointWanted() && !commandWantsObjects()) {
    layoutsUi_->clickedTwice(index, m);
    objDrag_ = ObjDrag{};
    dragButton_ = -1;
  }
  // Double-click on text or a dimension: change its words.
  if (hovered && index < 4 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && session_.status() != CommandSession::Status::Collecting)
    if (auto id = textHit(v, m); id != kNoObject) {
      objDrag_ = ObjDrag{};
      dragButton_ = -1;
      runCommandLine("SetText #" + std::to_string(id));
      focusInput_ = true;
    }
  if ((hovered && !passive) || (objDrag_.armed && objDrag_.view == index) || (cpDrag_.active && cpDrag_.view == index) ||
      (gumball_.active >= 0 && gumball_.view == index)) {
    trackCursor(v, mx, my, pw, ph);
    hoverView_ = index;
    hoverValid_ = hoverSeen_ = true;
  }
  if (!passive) gumballUpdate(v, index, p0, scale, pw, ph, hovered);
  if (!passive) pointsUpdate(v, index, p0, scale, pw, ph, hovered);
  const bool gumballBusy = gumball_.active >= 0 || (hovered && gumball_.hover >= 0) || cpDrag_.active || (hovered && cpHover_);
  if (hovered) {
    // Wheel zoom at the cursor.
    if (io.MouseWheel != 0 && !v.locked) {
      // One saved view per burst of wheel turns, for UndoView.
      if (ImGui::GetTime() - v.lastWheelSave > 0.8) saveView(v);
      v.lastWheelSave = ImGui::GetTime();
      v.cam.zoomAt(std::pow(0.85, io.MouseWheel), mx, my, pw, ph);
    }
    // Begin a drag or a click.
    for (int b = 0; b < 3; ++b)
      if (ImGui::IsMouseClicked(b) && !(b == ImGuiMouseButton_Left && (gumballBusy || passive))) {
        dragButton_ = b;
        dragStart_ = m;
        dragging_ = false;
        windowSelecting_ = false;
        activeView_ = index;
        zoomDragging_ = b == ImGuiMouseButton_Left && zoomWindow_;
        // Left on an object with nothing running: a drag moves it. Shift and Ctrl select instead.
        if (b == ImGuiMouseButton_Left && !zoomDragging_ && session_.status() != CommandSession::Status::Collecting &&
            !io.KeyShift && !io.KeyCtrl)
          armObjectDrag(v, index, mx, my, pw, ph);
      }
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle) && persona_ == Persona::Model && index < 4)
      maximized_ = maximized_ < 0 ? index : -1;
  }
  if (activeView_ == index && dragButton_ >= 0) {
    ImVec2 d = io.MouseDelta;
    float moved = std::hypot(m.x - dragStart_.x, m.y - dragStart_.y);
    if (ImGui::IsMouseDown(dragButton_) && moved > 4 * uiPx() && !dragging_) {
      dragging_ = true;
      if (dragButton_ != ImGuiMouseButton_Left && !v.locked) saveView(v);
    }
    if (dragging_ && ImGui::IsMouseDown(dragButton_)) {
      if (dragButton_ == ImGuiMouseButton_Right) {
        // Rhino's navigation: right-drag turns a perspective view and slides a parallel one;
        // Shift slides, Ctrl zooms, Ctrl+Shift turns.
        if (v.locked) {
        } else if (io.KeyCtrl && !io.KeyShift) {
          v.cam.zoom(std::exp(double(d.y) * 0.008));
        } else if (io.KeyCtrl) {
          if (v.cam.kind != render::ViewKind::Perspective) {
            // A flat view that is turned becomes a free parallel view.
            Vec3 f = v.cam.forward();
            double oh = v.cam.orthoHeight;
            v.cam.setView(render::ViewKind::Perspective);
            v.cam.parallel = true;
            v.cam.orthoHeight = oh;
            v.cam.yawDeg = std::abs(f.z) > 0.99 ? -90 : std::atan2(-f.y, -f.x) * 180 / kPi;
            v.cam.pitchDeg = std::clamp(std::asin(std::clamp(-f.z, -1.0, 1.0)) * 180 / double(kPi), -89.5, 89.5);
          }
          v.cam.orbit(d.x, d.y);
        } else if (io.KeyShift || v.cam.kind != render::ViewKind::Perspective) {
          v.cam.pan(d.x * scale, d.y * scale, ph);
        } else {
          v.cam.orbit(d.x, d.y);
        }
      } else if (dragButton_ == ImGuiMouseButton_Middle) {
        if (!v.locked) v.cam.pan(d.x * scale, d.y * scale, ph);
      } else if (dragButton_ == ImGuiMouseButton_Left) {
        if (objDrag_.armed) {
          if (!objDrag_.active) startObjectDrag();
          updateObjectDrag();
        } else if (zoomDragging_ || !commandWantsPoint()) {
          windowSelecting_ = true;
        }
      }
    }
    if (ImGui::IsMouseReleased(dragButton_)) {
      if (!dragging_ && hovered) {
        if (dragButton_ == ImGuiMouseButton_Left) {
          if (commandWantsPoint()) {
            auto* in = session_.currentInput();
            if (io.KeyCtrl && in->kind == InputKind::Point) {
              // Elevator: the next point goes straight up or down from here. Again: off.
              if (aids_.elevator) {
                aids_.elevator.reset();
              } else {
                aids_.elevator = hoverSnap_.point;
                aids_.elevatorAxis = v.cam.cplane().normal();
              }
            } else {
              session_.cplane = v.cam.cplane();
              tellView(v);
              session_.feedPoint(hoverSnap_.point);
            }
          } else {
            auto hit = v.vr->pick(doc_, v.cam, int(mx), int(my), int(5 * uiPx()));
            if (!hit) hit.id = textHit(v, m);
            if (hit) {
              // The selection filter: a kind that is filtered out cannot be picked; look for
              // an allowed object under the cursor instead.
              auto ho = doc_.get(hit.id);
              if (ho && !selectable(*ho)) {
                hit = render::PickHit{};
                hit.id = filteredPick(v, mx, my, pw, ph);
              }
            }
            if (commandWantsObjects()) {
              if (hit) {
                // Inputs that take edges get the picked edge of a surface or solid, as in Rhino's edge picking.
                auto* in = session_.currentInput();
                auto o = doc_.get(hit.id);
                bool hasFaces = o && (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface ||
                                      o->kind() == GeomKind::Solid);
                if (in && in->acceptEdges && hit.edge > 0 && hasFaces && (!selFilter_.on || selFilter_.edges)) {
                  session_.feedObjects({edgeRef(hit.id, hit.edge)});
                  print("Picked edge " + std::to_string(hit.edge) + " of object " + std::to_string(hit.id));
                } else if (in && in->acceptFaces && hit.face > 0 && hasFaces && (!selFilter_.on || selFilter_.faces)) {
                  session_.feedObjects({faceRef(hit.id, hit.face)});
                  print("Picked face " + std::to_string(hit.face) + " of object " + std::to_string(hit.id));
                } else {
                  session_.feedObjects({hit.id});
                }
                doc_.select(hit.id);
              }
            } else if (hit && io.KeyCtrl && io.KeyShift) {
              pickSubObject(hit);
            } else if (hit) {
              subSel_.clear();
              // A grouped object brings the rest of its group with it.
              auto ids = withGroups({hit.id});
              if (ImGui::IsKeyDown(ImGuiMod_Ctrl)) for (auto id : ids) doc_.select(id, false);
              else if (ImGui::IsKeyDown(ImGuiMod_Shift)) for (auto id : ids) doc_.select(id, true);
              else doc_.selectOnly(ids);
            } else if (!ImGui::IsKeyDown(ImGuiMod_Shift)) {
              subSel_.clear();
              doc_.clearSelection();
            }
          }
        } else if (dragButton_ == ImGuiMouseButton_Right) {
          // Right click = Enter: finish the input, or repeat the last command.
          if (asking_) answerAsking("");
          else if (acceptHeldPoint()) {
          } else if (session_.status() == CommandSession::Status::Collecting) session_.enter();
          else if (!session_.lastCommandName().empty()) startCommand(session_.lastCommandName());
        } else if (dragButton_ == ImGuiMouseButton_Middle) {
          radialOpen_ = true;
          radialCenter_ = m;
        }
      } else if (objDrag_.active) {
        finishObjectDrag();
      } else if (zoomDragging_ && windowSelecting_) {
        zoomToRect(v, (dragStart_.x - p0.x) * scale, (dragStart_.y - p0.y) * scale, mx, my, pw, ph);
        zoomWindow_ = false;
        asking_.reset();
      } else if (windowSelecting_) {
        double sx = (dragStart_.x - p0.x) * scale, sy = (dragStart_.y - p0.y) * scale;
        // Left to right: window (whole object inside). Right to left: crossing (touching).
        auto ids = rectSelect(v, sx, sy, mx, my, pw, ph, mx < sx);
        if (commandWantsObjects()) {
          session_.feedObjects(ids);
          for (auto id : ids) doc_.select(id);
        } else if (io.KeyCtrl) {
          for (auto id : withGroups(ids)) doc_.select(id, false);
        } else if (ImGui::IsKeyDown(ImGuiMod_Shift)) {
          for (auto id : withGroups(ids)) doc_.select(id);
        } else {
          doc_.selectOnly(withGroups(ids));
        }
      }
      dragButton_ = -1;
      dragging_ = false;
      windowSelecting_ = false;
      zoomDragging_ = false;
      objDrag_ = ObjDrag{};
    }
  }

  // Render into the viewport texture, then show it.
  std::vector<render::OverlayLine> overlay;
  overlay = previewLines(v);  // in every view, as Rhino does
  if (objDrag_.active) addMoved(overlay, objDrag_.ids, [this](const Vec3& p) { return p + objDrag_.delta; }, Color{230, 120, 30});
  for (auto& l : gumballPreview(index)) overlay.push_back(l);
  for (auto& l : curvatureOverlay()) overlay.push_back(l);
  for (auto& l : directionOverlay(v)) overlay.push_back(l);
  v.opt.showHidden = showHiddenNow();
  applyPrintDisplay(v.opt);
  layoutsUi_->prepare(v, index);
  if (passive) overlay.clear();
  v.vr->render(doc_, v.cam, v.opt, overlay);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  layoutsUi_->underlay(v, index, dl, p0, avail);
  dl->AddImage(ImTextureRef(ImTextureID(v.vr->colorView())), p0, {p0.x + avail.x, p0.y + avail.y}, {0, 0},
               {v.vr->uvRight(), v.vr->uvBottom()});

  drawAnnotations(v, dl, p0, scale, pw, ph);
  if (!passive) {
    drawPreviewLabel(v, dl);
    gumballDraw(v, index, dl, p0, scale, pw, ph);
    if (gumball_.typedOpen && gumball_.view == index) gumballTypedInput();
    pointsDraw(v, index, dl, p0, scale, pw, ph);
    drawSubObjects(v, dl, p0, scale, pw, ph);
  }
  // Title, active frame, snap marker, window-selection rectangle.
  ImU32 titleCol = activeView_ == index ? IM_COL32(230, 120, 30, 255) : IM_COL32(60, 60, 60, 255);
  if (v.opt.background[0] < 0.5f) titleCol = IM_COL32(220, 220, 220, 255);
  std::string title = index < 4 ? render::viewName(v.cam.kind) : layoutsUi_->title(index);
  dl->AddText({p0.x + 8, p0.y + 6}, titleCol, title.c_str());
  if (activeView_ == index && maximized_ < 0 && index < 4)
    dl->AddRect(p0, {p0.x + avail.x, p0.y + avail.y}, IM_COL32(230, 120, 30, 200), 0.0f, 0, 2.0f);
  if (!passive) drawCursor(v, index, dl, p0, avail, scale, pw, ph, hovered);
  if (objDrag_.active && objDrag_.view == index) {
    char lab[64];
    std::snprintf(lab, sizeof lab, "%s%.6g mm", objDrag_.copy ? "copy, " : "", objDrag_.delta.length());
    dl->AddText({m.x + 14, m.y + 10}, IM_COL32(20, 20, 20, 255), lab);
  }
  if (windowSelecting_ && activeView_ == index) {
    bool crossing = m.x < dragStart_.x;
    dl->AddRectFilled(dragStart_, m, crossing ? IM_COL32(60, 160, 60, 40) : IM_COL32(60, 100, 200, 40));
    dl->AddRect(dragStart_, m, crossing ? IM_COL32(60, 160, 60, 220) : IM_COL32(60, 100, 200, 220));
  }
  // View menu on the title.
  if (title.empty()) {
    ImGui::End();
    ImGui::PopStyleVar(2);
    return;
  }
  ImGui::SetCursorScreenPos({p0.x + 4, p0.y + 2});
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
  if (ImGui::Button("##title", {ImGui::CalcTextSize(title.c_str()).x + 10, ImGui::GetTextLineHeight() + 6}))
    ImGui::OpenPopup("viewmenu");
  ImGui::PopStyleColor(2);
  if (ImGui::BeginPopup("viewmenu")) {
    for (auto k : {render::ViewKind::Top, render::ViewKind::Front, render::ViewKind::Right, render::ViewKind::Perspective,
                   render::ViewKind::Bottom, render::ViewKind::Back, render::ViewKind::Left})
      if (ImGui::MenuItem(render::viewName(k), nullptr, v.cam.kind == k)) {
        v.cam.kind = k;
        v.fitPending = true;
      }
    ImGui::Separator();
    if (ImGui::MenuItem("Zoom extents")) v.fitPending = true;
    if (index < 4 && ImGui::MenuItem(maximized_ < 0 ? "Maximise" : "Restore four views")) maximized_ = maximized_ < 0 ? index : -1;
    ImGui::MenuItem("Shaded", nullptr, &v.opt.shaded);
    ImGui::MenuItem("Rendered", nullptr, &v.opt.rendered);
    ImGui::MenuItem("X-ray", nullptr, &v.opt.xray);
    ImGui::EndPopup();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

void App::radialMenu() {
  if (!radialOpen_) return;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  auto items = radialFor(persona_);
  const float R = 95, r0 = 28;
  ImVec2 c = radialCenter_;
  ImVec2 m = ImGui::GetIO().MousePos;
  float dx = m.x - c.x, dy = m.y - c.y;
  float dist = std::hypot(dx, dy);
  int n = int(items.size());
  int hot = -1;
  if (dist > r0) {
    float a = std::atan2(dy, dx);
    if (a < 0) a += 2 * kPi;
    hot = int(std::floor((a + kPi / n) / (2 * kPi / n))) % n;
  }
  dl->AddCircleFilled(c, R + 46, IM_COL32(30, 32, 36, 215), 48);
  dl->AddCircle(c, r0, IM_COL32(200, 200, 200, 160), 32, 2);
  for (int i = 0; i < n; ++i) {
    float a = 2 * kPi * i / n;
    ImVec2 p{c.x + R * std::cos(a), c.y + R * std::sin(a)};
    ImVec2 ts = ImGui::CalcTextSize(items[i].label);
    ImU32 bg = i == hot ? IM_COL32(230, 120, 30, 255) : IM_COL32(70, 72, 78, 255);
    dl->AddRectFilled({p.x - ts.x / 2 - 8, p.y - ts.y / 2 - 5}, {p.x + ts.x / 2 + 8, p.y + ts.y / 2 + 5}, bg, 6);
    dl->AddText({p.x - ts.x / 2, p.y - ts.y / 2}, IM_COL32(255, 255, 255, 255), items[i].label);
  }
  dl->AddText({c.x - 14, c.y - 7}, IM_COL32(200, 200, 200, 255), personaName(persona_));
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseReleased(ImGuiMouseButton_Middle)) {
    if (hot >= 0 && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || dist > r0)) startCommand(items[hot].command);
    radialOpen_ = ImGui::IsMouseReleased(ImGuiMouseButton_Middle) && hot < 0;  // a plain middle click keeps it open
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) radialOpen_ = false;
}

// ---------------------------------------------------------------- annotations in views
namespace {
ImVec2 rotateAbout(ImVec2 p, ImVec2 c, float cs, float sn) {
  float x = p.x - c.x, y = p.y - c.y;
  return {c.x + x * cs - y * sn, c.y + x * sn + y * cs};
}
}  // namespace

void App::drawAnnotations(ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) {
  v.textBoxes.clear();
  auto proj = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {float(p0.x + sx / scale), float(p0.y + sy / scale)};
    return true;
  };
  const auto& sel = doc_.selection();
  const auto ids = doc_.objectIds();
  drawHatchBackgrounds(dl, ids, proj);
  for (auto id : ids) {
    auto o = doc_.get(id);
    if (!o || !doc_.isVisible(*o)) continue;
    const Color c = sel.count(id) ? v.opt.selection : doc_.displayColor(*o);
    if (o->drafting && o->drafting->arrows) drawCurveArrows(*o, dl, c, proj);
    if (o->annotation) drawAnnotation(v, dl, id, *o->annotation, c, proj);
  }
  // Dimensions and text as the running command would make them.
  if (session_.status() == CommandSession::Status::Collecting && previewFrame_ == ImGui::GetFrameCount())
    for (auto& a : previewNow_.notes) drawAnnotation(v, dl, kNoObject, a, Color{220, 60, 40}, proj);
}

ObjectId App::textHit(const ViewPanel& v, ImVec2 m) const {
  for (auto it = v.textBoxes.rbegin(); it != v.textBoxes.rend(); ++it) {
    bool pos = false, neg = false;
    for (int k = 0; k < 4; ++k) {
      ImVec2 a = it->q[k], b = it->q[(k + 1) % 4];
      float cr = (b.x - a.x) * (m.y - a.y) - (b.y - a.y) * (m.x - a.x);
      (cr >= 0 ? pos : neg) = true;
    }
    if (!(pos && neg)) return it->id;
  }
  return kNoObject;
}

// ---------------------------------------------------------------- sheets
void App::sheetsPanel() {
  auto all = sheets::load(doc_);
  static int newPaper = 1, newViews = 0, newProj = 0;
  const auto papers = sheets::paperNames();
  const char* viewNames[] = {"Standard", "Top", "Front", "Right", "Left", "Iso"};
  const char* projNames[] = {"First", "Third"};
  ImGui::TextWrapped("A sheet shows views of the selection (or everything) on paper with a title block.");
  ImGui::SetNextItemWidth(70);
  if (ImGui::BeginCombo("##paper", papers[newPaper].c_str())) {
    for (int i = 0; i < int(papers.size()); ++i)
      if (ImGui::Selectable(papers[i].c_str(), i == newPaper)) newPaper = i;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(95);
  ImGui::Combo("##views", &newViews, viewNames, 6);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(70);
  ImGui::Combo("##proj", &newProj, projNames, 2);
  if (ImGui::Button("New sheet", {-1, 0})) {
    runCommandLine(std::string("Sheet ") + papers[newPaper] + " " + viewNames[newViews] + " " + projNames[newProj]);
    sheetSel_ = int(sheets::load(doc_).size()) - 1;
    sheetPreview_ = sheetSel_;
  }
  ImGui::Separator();
  if (all.empty()) ImGui::TextDisabled("No sheets yet.");
  for (int i = 0; i < int(all.size()); ++i) {
    ImGui::PushID(i);
    const auto& s = all[i];
    std::string label = s.name + "  " + s.paper + ", " + std::to_string(s.views.size()) + " views";
    if (ImGui::Selectable(label.c_str(), sheetSel_ == i)) sheetSel_ = i;
    ImGui::PopID();
  }
  if (sheetSel_ >= int(all.size())) sheetSel_ = int(all.size()) - 1;
  if (sheetSel_ >= 0) {
    if (ImGui::Button(sheetPreview_ == sheetSel_ ? "Hide sheet" : "Show sheet")) sheetPreview_ = sheetPreview_ == sheetSel_ ? -1 : sheetSel_;
    ImGui::SameLine();
    if (ImGui::Button("Lay out again")) {
      auto s = all[sheetSel_];
      std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
      std::string views = s.views.size() == 1 ? s.views[0].direction : "Standard";
      try {
        sheets::layout(s, doc_, ids, views);
        all[sheetSel_] = s;
        sheets::save(doc_, all);
      } catch (const std::exception& e) {
        print(e.what());
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) {
      runCommandLine("DeleteSheet " + std::to_string(sheetSel_ + 1));
      if (sheetPreview_ == sheetSel_) sheetPreview_ = -1;
    }
  }
  if (!all.empty() && ImGui::Button("Export PDF...", {-1, 0})) {
    std::string path = saveFileDialog("Export sheets as PDF", {{"PDF", {"pdf"}}}, "drawing.pdf");
    if (!path.empty()) {
      try {
        io::exportFile(doc_, path);
        print("Wrote " + path);
      } catch (const std::exception& e) {
        print(std::string("PDF export failed: ") + e.what());
      }
    }
  }
  ImGui::SeparatorText("Title block");
  for (const auto& f : sheets::titleFields()) {
    std::string v = sheets::titleValue(doc_, f);
    std::string id = "##t" + f;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.62f);
    ImGui::InputText(id.c_str(), &v);
    if (ImGui::IsItemDeactivatedAfterEdit()) sheets::setTitleValue(doc_, f, v);
    ImGui::SameLine();
    std::string nice = f == "DrawingNo" ? "Drawing no." : f == "DrawnBy" ? "Drawn by" : f == "CheckedBy" ? "Checked by" : f;
    ImGui::TextUnformatted(nice.c_str());
  }
}

void App::sheetPreview(const ImVec2& pos, const ImVec2& size) {
  auto all = sheets::load(doc_);
  if (sheetPreview_ < 0 || sheetPreview_ >= int(all.size())) {
    sheetPreview_ = -1;
    return;
  }
  if (sheetCacheCounter_ != doc_.changeCounter() || sheetCacheIndex_ != sheetPreview_) {
    try {
      sheetCache_ = sheets::draw(doc_, all[sheetPreview_], sheetPreview_ + 1, int(all.size()));
    } catch (const std::exception& e) {
      sheetCache_ = {};
      print(std::string("Sheet: ") + e.what());
    }
    sheetCacheCounter_ = doc_.changeCounter();
    sheetCacheIndex_ = sheetPreview_;
  }
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##sheetpreview", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, {pos.x + size.x, pos.y + size.y}, IM_COL32(120, 122, 126, 255));
  const auto& d = sheetCache_;
  float pad = 24;
  float k = std::min((size.x - 2 * pad) / float(d.width), (size.y - 2 * pad) / float(d.height));
  float ox = pos.x + (size.x - float(d.width) * k) / 2, oy = pos.y + (size.y + float(d.height) * k) / 2;
  auto P = [&](double x, double y) { return ImVec2{ox + float(x) * k, oy - float(y) * k}; };
  dl->AddRectFilled(P(0, d.height), P(d.width, 0), IM_COL32(255, 255, 255, 255));
  for (auto& l : d.lines) {
    ImU32 c = IM_COL32(l.color.r, l.color.g, l.color.b, l.dashed ? 140 : 255);
    dl->AddLine(P(l.x0, l.y0), P(l.x1, l.y1), c, std::max(1.0f, float(l.weight) * k * 0.8f));
  }
  ImFont* font = ImGui::GetFont();
  for (auto& t : d.texts) {
    float px = float(t.height) * k * 1.38f;  // cap height to font size
    if (px < 3) continue;
    float w = float(sheets::textWidth(t.text, t.height)) * k;
    float shift = t.align == 1 ? w / 2 : t.align == 2 ? w : 0;
    float a = -float(t.angleDeg) * kPi / 180, cs = std::cos(a), sn = std::sin(a);
    ImVec2 b = P(t.x, t.y);
    ImVec2 at{b.x - shift, b.y - px * 0.8f};
    int v0 = dl->VtxBuffer.Size;
    dl->AddText(font, px, at, IM_COL32(0, 0, 0, 255), t.text.c_str());
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
      ImVec2& q = dl->VtxBuffer[i].pos;
      float x = q.x - b.x, y = q.y - b.y;
      q = {b.x + x * cs - y * sn, b.y + x * sn + y * cs};
    }
  }
  ImGui::SetCursorScreenPos({pos.x + 8, pos.y + 8});
  if (ImGui::Button("Back to the model")) sheetPreview_ = -1;
  ImGui::SameLine();
  ImGui::TextColored({1, 1, 1, 1}, "%s  (%s)", all[sheetPreview_].name.c_str(), all[sheetPreview_].paper.c_str());
  ImGui::End();
}

}  // namespace ak::app
