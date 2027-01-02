#include "app.hpp"
#include "draft/bim_layers.hpp"
#include <akriti/bim.hpp>

#include "bim_addon.hpp"
#include "lapin_screen.hpp"
#include "crash.hpp"
#include "sketch_screen.hpp"
#include "sculpt_state.hpp"
#include "pick_box.hpp"
#include "ai_screen.hpp"

#include <akriti/subd.hpp>
#include <akriti/trace.hpp>
#include <akriti/leave.hpp>
#include <akriti/link/lapin.hpp>
#include <akriti/ai/revit.hpp>
#include <akriti/work.hpp>
#include <akriti/mesh.hpp>
#include <imgui_internal.h>

#include <chrono>
#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/clipping.hpp>
#include <akriti/drafting.hpp>
#include <akriti/hatching.hpp>
#include <akriti/history.hpp>

#include "file_dialog.hpp"
#include "layers_panel.hpp"
#include "reverse_panel.hpp"
#include "scenes_panel.hpp"
#include "materials_panel.hpp"
#include "properties_panel.hpp"
#include "render_tools.hpp"
#include "layout_view.hpp"

#include <akriti/geometry.hpp>
#include <akriti/materials.hpp>
#include <akriti/io.hpp>
#include <akriti/later.hpp>
#include <akriti/sheets.hpp>
#include <akriti/version.hpp>

#if AKRITI_HAVE_PYTHON
#include <akriti/python.hpp>
#endif

#include <GLFW/glfw3.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <sstream>
#include <utility>

namespace ak::app {

namespace {

constexpr float kPi = 3.14159265f;

struct Tool {
  const char* label;
  const char* command;
};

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
  std::vector<std::string> all = io::importExtensions();
  for (const char* e : {"dwg", "dxf", "akd", "rvt", "rte", "rfa"})
    if (std::find(all.begin(), all.end(), e) == all.end()) all.push_back(e);
  std::vector<FileFilter> f{{"All supported", all},
                            {AK_APP_NAME, {"ish", "akr"}},
                            {"Drawings", {"dwg", "dxf", "akd"}},
                            {"Revit project or family (into BIM)", {"rvt", "rte", "rfa"}},
                            {"STEP", {"step", "stp"}},
                            {"IGES", {"iges", "igs"}},
                            {"AutoCAD DXF or DWG", {"dxf", "dwg"}}};
  if (io::has3dmSupport()) f.insert(f.begin() + 2, {"Rhino 3D", {"3dm"}});
  return f;
}

bool isRevitFile(const std::string& p) {
  if (p.size() < 4) return false;
  std::string e = p.substr(p.size() - 4);
  for (char& ch : e) ch = char(std::tolower(static_cast<unsigned char>(ch)));
  return e == ".rvt" || e == ".rte" || e == ".rfa";
}

bool endsWithSkp(const std::string& p) {
  return p.size() > 4 && p[p.size() - 4] == '.' && std::tolower((unsigned char)p[p.size() - 3]) == 's' &&
         std::tolower((unsigned char)p[p.size() - 2]) == 'k' && std::tolower((unsigned char)p[p.size() - 1]) == 'p';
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
  hookLapin();
  std::unique_ptr<trace::Step> part;
  auto at = [&](const char* what) { part = nullptr, part = std::make_unique<trace::Step>(what); };
  const char* names[4] = {"Top", "Front", "Right", "Perspective"};
  resetPanes();
  for (int i = 0; i < 4; ++i) {
    views_[i].title = names[i];
    views_[i].cam.kind = render::viewFromName(names[i]);
    views_[i].vr = std::make_unique<render::ViewportRenderer>(gpu_, cache_);
  }
  at("layers and materials");
  layersUi_ = std::make_unique<LayersPanel>(doc_, [this](const std::string& m) { print(m); });
  render_ = std::make_unique<RenderTools>();
  scenes_ = std::make_unique<ScenesState>();
  materialsUi_ = std::make_unique<MaterialsPanel>(doc_, gpu_, cache_, MaterialsPanel::Host{[this](const std::string& m) { print(m); },
                                                                                            [this](const std::string& c) { runCommandLine(c); },
                                                                                            [this] { views_[activeView_].opt.rendered = true, views_[activeView_].opt.shaded = true; },
                                                                                            [this] { showSideTab_ = kMaterialsTab, rightBar_ = true; }});
  layoutsUi_ = std::make_unique<LayoutsUi>(*this);
  propsUi_ = std::make_unique<PropertiesUi>(*this);
  at("drafting screen");
  DraftUi::Host host;
  host.toModel = [this] { changeScreen(Persona::Model); };
  host.toBim = [this] { changeScreen(Persona::Bim); };
  host.toStructural = [this] { changeScreen(Persona::Structural); };
  host.toSketch = [this] { openSketch(); };
  host.sketchView = [this] { sketchOnView(); };
  host.sketchChoices = [this](ImVec2 at) { grabMenu_ = true, grabAt_ = at; };
  host.quit = [this] { requestQuit(); };
  host.updates = [this] { updates_.open(); };
  host.openOther = [this](const std::string& p) { openFile(p); };
  host.options = [this] { optionsAt("Drafting Screen"); };
  host.modelChanged = [this](std::uint64_t k) { return modelChanged(k); };
  host.save = [this](bool as) { return saveDocument(as); };
  host.close = [this](std::uint64_t k) { closeTab(k); };
  draft_ = std::make_unique<DraftUi>(gpu_, host);
  // The drafting screen's Layers to BIM list (task E).
  setBimLayersHost({[this] {
                      std::vector<std::string> names;
                      for (auto& l : bim::levels(doc_)) names.push_back(l.name);
                      return names;
                    },
                    [this] { return bim::currentLevel(doc_); },
                    [this](const std::string& line) {
                      joinSides(onefile::Side::Drawing);
                      std::string said;
                      try {
                        CommandSession::runLine(doc_, line, Plane::worldXY(), [&](const std::string& m) { said += m + "\n", print(m); });
                      } catch (const std::exception& e) {
                        if (said.find(e.what()) == std::string::npos) said += e.what();
                      }
                      joinSides(onefile::Side::Model);
                      return said;
                    }});
  setAnalysisDisplay([this](std::shared_ptr<Document> shown) { analysisDoc_ = std::move(shown), analysisAt_.reset(); });
  io::setDrawingReader([this](const std::string& path, draft::MemDb& db, std::string& why) { return draft_->readFile(path, db, why); });
  project_ = draft_->current().key;
  at("settings");
  loadPrefs();
  loadBars();
  setPersona(Persona::Model);
  nodeEditor_ = std::make_unique<NodeEditor>(graph_);
  ak::link::registerLapinCommands();
  ak::ai::registerRevitCommands();
  at("Grasshopper");
  grasshopper_ = std::make_unique<GrasshopperPanel>(doc_, [this](const std::string& m) { print(m); });
  reverse_ = std::make_unique<ReversePanel>(doc_, [this](const std::string& m) { print(m); }, [this](const std::string& c) { runCommandLine(c); }, [this] { return wrapTab(); });
#if AKRITI_HAVE_PYTHON
  graph_.setPythonHook([this](const std::string& code, const std::map<std::string, std::string>& in,
                              std::map<std::string, std::string>& out, std::string& log) {
    if (!python_) python_ = std::make_unique<py::ScriptHost>(doc_);
    auto r = python_->runNode(code, in, out);
    log = r.output + r.error;
    return r.ok;
  });
#endif
  session_.byHand = true;
  print(buildInfo());
  print("Graphics: " + gpu_.info().adapter + " (" + gpu_.info().backend + ")");
  print("Type a command (Box, Line, ExtrudeCrv ...), or pick a tool on the left. Right-click repeats; middle-click opens the radial menu.");
  markSaved();
  at("AI connection");
  ai_ = std::make_unique<AiScreen>(*this);
  at("new file");
  startTemplate();
  startUpNotes();
}

App::~App() = default;
// Closed in the ordinary way: what was not saved was let go on purpose.
namespace {
// Whether an edge of a SubD or a mesh, counted as picking counts it, has a face on one side only.
// The edges that go on end to end from an edge of a SubD, as picking counts them.
std::vector<ObjectId> loopFrom(const Object& o, ObjectId id, int edge) {
  std::vector<ObjectId> out;
  if (!o.subd || edge <= 0 || edge > int(o.subd->edgeOf.size()) || o.subd->edgeOf[std::size_t(edge - 1)] < 0) return out;
  const subd::Net net(o.subd->cage);
  const std::vector<int> loop = subd::edgeLoop(o.subd->cage, net, o.subd->edgeOf[std::size_t(edge - 1)]);
  const std::set<int> in(loop.begin(), loop.end());
  for (std::size_t k = 0; k < o.subd->edgeOf.size(); ++k)
    if (in.count(o.subd->edgeOf[k])) out.push_back(edgeRef(id, int(k) + 1));
  return out;
}
bool openEdge(const Object& o, int k) {
  if (o.subd) {
    const int e = k < int(o.subd->edgeOf.size()) ? o.subd->edgeOf[std::size_t(k)] : -1;
    return e >= 0 && subd::Net(o.subd->cage).open(e);
  }
  if (!mesh::of(o.shape)) return false;
  const auto t = mesh::topologyOf(o.shape);
  return k < int(t->edges.size()) && t->edges[std::size_t(k)].uses.size() < 2;
}
}  // namespace

void App::goodbye() {
  if (sketch_) sketch_->finish();
  if (lapin_) lapin_->finish();
  std::error_code ec;
  finishCopy();
  if (autosaved_) std::filesystem::remove(autosaved_->first, ec);
  savePrefs();
  draft_->goodbye();
}
bool App::quitAsked() const { return quit_ || asked_ || leaving_; }
bool App::rescue(const std::string& mark, bool* model) {
  bool kept = false;
  if (model) *model = false;
  try {
    if (!doc_.inTransaction()) sculptKeep(true);
    bool all = true;
    for (auto& [key, p] : shelved_) {
      if (!modelChanged(key)) continue;
      try {
        Document d;
        d.editState("Copy", [&](Document::State& s) { s = p->doc.state(); });
        if (!p->graph.empty()) d.setNote("akriti.graph", p->graph);
        std::filesystem::create_directories(autosavePath().parent_path());
        io::saveAkr(d, (autosavePath().parent_path() / ("Drawing-model-" + std::to_string(key) + mark + ".ish")).string());
        kept = true;
      } catch (const std::exception& e) {
        trace::note(std::string("another open model could not be kept: ") + e.what());
        all = false;
      }
    }
    // The open model last, so that Autosave Recover opens it first.
    const bool open = unsaved() && saveCopy(autosavePath(mark), true);
    kept = kept || open;
    if (model) *model = all && (open || !unsaved());
  } catch (const std::exception& e) {
    trace::note(std::string("the model could not be kept: ") + e.what());
  }
  return draft_->rescue() || kept;
}

void App::forceStop(const std::string& what) {
  const bool changed = unsaved();
  bool models = false;  // every changed model has its copy
  rescue(" (before force stop)", &models);
  if (!models) return trace::note("the model could not be kept, so " + what + " goes on");
  std::vector<std::string> arguments;
  if (changed) arguments = {"--recover"};
  else if (!currentPath_.empty()) arguments = {currentPath_};
  savePrefs();
  if (!startAgain(arguments)) return trace::note("could not start again, so " + what + " goes on");
  // A copy still being written would come back after the older one is taken away; give it a moment.
  if (copying_.valid() && copying_.wait_for(std::chrono::seconds(5)) == std::future_status::ready) finishCopy();
  // The older copy goes only once the new one is seen to read back.
  if (changed && autosaved_) {
    try {
      Document check;
      io::loadAkr(check, autosavePath(" (before force stop)").string());
      std::error_code ec;
      std::filesystem::remove(autosaved_->first, ec);
    } catch (const std::exception&) {
    }
  }
  trace::note("closed by force stop");
  ak::leave(0);
}

void App::recover() { runCommandLine("Autosave Recover"); }

bool App::resting() const {
  if (turn_) return false;
  if (persona_ == Persona::Draft) return draft_->resting();
  return ImGui::GetTime() - lastActive_ > 0.8;
}
// Something moved, changed or is still being worked out: keep drawing.
void App::noticeActivity() {
  const ImGuiIO& io = ImGui::GetIO();
  bool on = io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || io.MouseWheel != 0 || io.MouseWheelH != 0 || io.InputQueueCharacters.Size > 0 ||
            ImGui::IsAnyMouseDown() || io.KeyCtrl || io.KeyShift || io.KeyAlt;
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !on; ++k) on = ImGui::IsKeyDown(ImGuiKey(k)) || ImGui::IsKeyReleased(ImGuiKey(k));
  if (on) lastInput_ = ImGui::GetTime();
  const std::uint64_t seen = doc_.changeCounter() + log_.size();
  on = on || seen != lastSeen_ || cache_.materials().busy() || reverse_->moving() || scenes_->moving() || ImGui::GetFrameCount() - refiningAt_ <= 1;
  for (auto& v : views_) on = on || (v.vr && v.vr->warming());
  if (on) lastActive_ = ImGui::GetTime(), lastSeen_ = seen;
}
std::string App::title() const {
  // One file, one name, whichever screen is up.
  const std::uint64_t key = persona_ == Persona::Draft ? draft_->current().key : project_;
  if (const Drawing* k = draft_->find(key)) return k->name + (projectDirty(key) ? " *" : "") + " - " AK_APP_NAME;
  return AK_APP_NAME;
}

void App::warmUp() {
  if (views_[0].vr) views_[0].vr->warmUp();
}

bool App::warming() const { return views_[0].vr && views_[0].vr->warming(); }

void App::pumpAi() {
  {
    struct During {
      bool& on;
      ~During() { on = false; }
    } during{inAi_ = true};
    ai_->pump();
  }
  if (std::exchange(quitLater_, false)) requestQuit();
  leaveIfWritten();                                    // also while the window is minimized
}

void App::print(const std::string& line) {
  if (noEcho_ && scripted_) return;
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
  leaveSketch();
  if (persona_ == Persona::Bim && p != Persona::Bim) leaveLapin();
  if (p != Persona::Model) sculptLeave(false);
  const bool to2d = p == Persona::Draft, from2d = persona_ == Persona::Draft;
  // Both screens are looks at one file: what changed on the one being left goes to the other.
  if (to2d && !from2d && project_) joinSides(onefile::Side::Model), showFromAbove();
  if (from2d && !to2d && project_) joinSides(onefile::Side::Drawing);
  persona_ = p;
  applyTheme(p != Persona::Draft && lightTheme_);  // the Draft screen is always dark
  if (p == Persona::Draft) return;  // has a screen of its own
  ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;  // arrows, Tab and Alt have Rhino's meanings here
  if (from2d && p == Persona::Model) return;  // the views are as they were left
  for (auto& v : views_) v.opt = render::DisplayOptions{};
  if (p == Persona::Structural)
    for (auto& v : views_) v.opt.grid = false;   // the steel grid is the reference here
  if (p == Persona::Bim || p == Persona::Structural) {  // one 3D view to start with, as Tekla opens
    maximized_ = 3;
    activeView_ = 3;
  } else {
    maximized_ = -1;
  }
  for (auto& v : views_) v.fitPending = true;
}

// ---- commands -------------------------------------------------------------------------------

bool App::commandWantsPoint() const {
  return session_.takesClick();
}

// A command changed the construction plane (or placed the gumball): give it to the views.
void App::applyCPlaneChange() { applyCPlaneChange(session_); }

bool App::runInside(const std::string& line) {
  if (session_.status() != CommandSession::Status::Collecting || line.empty()) return false;
  const std::string head = line.substr(0, line.find(' '));
  std::string name = head.substr(std::min(head.find_first_not_of("'_"), head.size()));
  for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
  static const std::set<std::string> window = {
      "help", "commandhistory", "properties", "camera", "grid", "ortho", "orthoangle", "planar", "snap", "setsnap", "snapsize", "osnap", "disableosnap", "smarttrack",
      "crosshair", "undoview", "redoview", "setview", "setdisplaymode", "zoom", "pan", "zoomlens", "tiltview", "rotateview", "4view", "nextviewport",
      "maxviewport", "setmaximizedviewport", "layer", "selectionfiltertoggle", "gumball", "copytoclipboard"};
  if (window.count(name)) {
    windowCommand(name + line.substr(head.size()), false);
    return true;
  }
  if (name == "cplane") {
    CommandSession plane(doc_, [this](const std::string& l) { print(l); });
    plane.cplane = session_.cplane;
    plane.start(line);
    if (plane.status() == CommandSession::Status::Collecting) {
      plane.cancel();
      print("That asks for points of its own: set the construction plane before or after this command");
      return true;
    }
    applyCPlaneChange(plane);
    session_.cplane = views_[activeView_].cam.cplane();
    return true;
  }
  return session_.selectInside(line);
}

void App::applyCPlaneChange(CommandSession& session_) {
  auto& av = views_[activeView_];
  if (std::optional<Plane> cp; session_.takeCPlaneChange(cp)) {
    const bool asked = session_.takeCPlaneEverywhere(), all = asked || prefs_.universalCPlane;
    if (all)
      for (std::size_t i = 0; i < views_.size(); ++i) {
        if (asked || modelView(int(i))) views_[i].cam.customCPlane = cp;
      }
    else av.cam.customCPlane = cp;
    print(std::string("Construction plane of ") + (all ? "every view" : std::string("the ") + render::viewName(av.cam.kind) + " view") +
          (cp ? " set" : " follows the view again"));
  }
  if (const int step = session_.takeCPlaneStep()) {
    auto& from = step < 0 ? av.planeUndo : av.planeRedo;
    if (from.empty()) print(step < 0 ? "No earlier construction plane in this view" : "No later construction plane in this view");
    else {
      (step < 0 ? av.planeRedo : av.planeUndo).push_back(av.cam.customCPlane);
      av.cam.customCPlane = av.planeSeen = from.back();
      from.pop_back();
    }
  }
  if (const auto g = session_.takeGumball()) {
    if (doc_.selection().empty() && !gumballOnParts()) print("Select an object first, so that the gumball shows");
    else {
      gumball_.placed = g->origin, gumball_.placedFor = gumballKey();
      if (g->xAxis.length() > 0.5) {
        gumball_.turned[0] = g->xAxis, gumball_.turned[1] = g->yAxis, gumball_.turned[2] = g->normal();
        gumball_.turnedFor = gumball_.placedFor;
      }
    }
  }
}

bool App::commandWantsObjects() const {
  auto* in = session_.currentInput();
  return in && in->kind == InputKind::Objects;
}

void App::startCommand(const std::string& given) {
  // Delete with parts of a mesh picked takes the faces there, not the whole object.
  if (given == "Delete" && session_.status() != CommandSession::Status::Collecting && (ppDeleteParts() || deleteSoftParts() || deleteFaces())) return;
  bool faces = given == "Delete" && doc_.selection().empty() && !subSel_.empty();
  if (faces) {
    std::vector<ObjectId> refs;
    for (auto r : subSel_) {
      auto o = doc_.get(refObject(r));
      auto t = o ? mesh::topologyOf(o->shape) : nullptr;
      if (!t) { faces = false; break; }
      auto add = [&](int f) { if (std::find(refs.begin(), refs.end(), faceRef(o->id, f + 1)) == refs.end()) refs.push_back(faceRef(o->id, f + 1)); };
      const int i = refEdge(r) - 1;
      if (isFaceRef(r)) add(i);
      else if (isVertexRef(r)) {
        for (std::size_t f = 0; f < t->sides.size(); f++)
          for (int e : t->sides[f])
            if (e >= 0 && (t->edges[e].a == i || t->edges[e].b == i)) add(int(f));
      } else if (i >= 0 && i < int(t->edges.size())) {
        for (auto& u : t->edges[i].uses) add(u[0]);
      }
    }
    if (faces) subSel_ = refs;
  }
  const std::string name = faces ? "DeleteMeshFaces" : given;
  if (sculptIntercept(name)) return void(history_.push_back(name));
  if (commandWantsObjects() && shapeCommand(name)) return;   // SelWindow and its like answer the running command
  if (runInside(name)) return;
  shape_ = ShapePick{};
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel(), dropPicked();
  print("Command: " + name);
  history_.push_back(name);
  asking_.reset();
  zoomWindow_ = false;
  remember(name);
  if (windowCommand(name, true)) return;
  applyCPlaneChange();
  if (grasshopper_->command(name)) return;
  if (reverse_->command(name, true)) return;
  session_.cplane = views_[activeView_].cam.cplane();
  tellView(views_[activeView_]);
  session_.setKeepResult(scripted_);
  if (name.rfind("Sel", 0) != 0) wantPoints_.clear();   // SelAll and its like may pick what is asked for
  session_.start(name);
  filterSelAll();
  feedSubObjects();
  sculptTried();
  focusInput_ = true;
}

// What Space, Enter and a right click repeat: the last command of any kind, but never one that
// takes something away or steps back.
void App::remember(const std::string& line) {
  const std::string name = line.substr(0, line.find(' '));
  const bool known = CommandRegistry::instance().find(name) || findAppCommand(name);
  static const std::set<std::string> never{"Undo", "Redo", "Delete", "Repeat", "UndoView", "RedoView"};
  if (known && !never.count(name) && !listed(prefs_.neverRepeat, name)) lastRun_ = name;
}

// SelAll takes only what the selection filter lets through, as clicking and box selection do.
void App::filterSelAll() {
  if (!selFilter_.on || session_.lastCommandName() != "SelAll") return;
  const auto picked = doc_.selection();
  for (ObjectId id : picked)
    if (auto o = doc_.get(id); o && !selectable(*o)) doc_.select(id, false);
}

void App::repeatLast() {
  // Enter after clicking the objects that PointsOn asked for.
  if (!wantPoints_.empty()) {
    const std::string command = std::exchange(wantPoints_, {});
    if (doc_.selection().empty()) print("Nothing picked");
    else windowCommand(command, false);
    return;
  }
  if (!lastRun_.empty()) startCommand(lastRun_);
  else if (!session_.lastCommandName().empty() && !listed(prefs_.neverRepeat, session_.lastCommandName())) startCommand(session_.lastCommandName());
}

void App::runCommandLine(const std::string& typed) {
  // Rhino's prefixes before a command name (_Line, -Loft, !Line, 'Zoom) are left off.
  std::string line = typed;
  if (session_.status() != CommandSession::Status::Collecting) {
    if (line.rfind("! ", 0) == 0) line.erase(0, 2);
    const std::size_t b = line.find_first_not_of("!_-'");
    if (b != std::string::npos && b > 0 && std::isalpha(static_cast<unsigned char>(line[b]))) line.erase(0, b);
  }
  if (line.empty()) return;
  history_.push_back(line);
  historyPos_ = -1;
  if (session_.status() == CommandSession::Status::Collecting) {
    print(session_.prompt() + ": " + line);
    if (commandWantsObjects() && shapeCommand(line)) return;
    followActiveView();
    session_.feedText(line);
  } else {
    print("Command: " + line);
    asking_.reset();
    zoomWindow_ = false;
    remember(line);
    if (sculptIntercept(line)) return;
    if (windowCommand(line, !scripted_)) return;
    applyCPlaneChange();
    if (grasshopper_->command(line)) return;
    if (reverse_->command(line, !scripted_)) return;
    session_.cplane = views_[activeView_].cam.cplane();
    tellView(views_[activeView_]);
    session_.setKeepResult(scripted_);
    if (line.rfind("Sel", 0) != 0 && line.rfind("sel", 0) != 0) wantPoints_.clear();
    session_.start(line);
    filterSelAll();
    feedSubObjects();
    sculptTried();
  }
}

void App::submitInput() {
  std::string line = input_;
  const std::string chosen = suggestAt_ >= 0 && suggestAt_ < int(suggestions_.size()) && suggestFor_ == input_ ? suggestions_[std::size_t(suggestAt_)] : "";
  suggestAt_ = -1;
  input_.clear();
  suggestions_.clear();
  if (!chosen.empty() && !aliasFor(chosen)) return startCommand(chosen);
  if (!chosen.empty()) line = chosen;
  if (asking_) return answerAsking(line);
  if (line.empty()) {
    if (render_->looking) return void(render_->lookDone = true);
    if (pushPulling() && session_.status() != CommandSession::Status::Collecting) return ppEnter();
    if (acceptHeldPoint()) return;
    if (session_.status() == CommandSession::Status::Collecting) session_.enter();
    else repeatLast();
    return;
  }
  // Objects are being picked for a window command: "all" means all of them, as at other prompts for objects.
  if (!wantPoints_.empty() && line == "all") return session_.start("SelAll"), filterSelAll(), repeatLast();
  // The user's short names, and those of Rhino.
  if (session_.status() != CommandSession::Status::Collecting)
    if (auto k = aliasFor(line)) return print(line + " is short for " + k->second), runMacro(k->second);
  // At the command prompt, a partly typed name picks the first suggestion (like autocomplete).
  if (session_.status() != CommandSession::Status::Collecting) {
    auto args = splitArgs(line);
    if (!args.empty() && !CommandRegistry::instance().find(args[0]) && !findAppCommand(args[0])) {
      // Only a name that begins with what was typed is run unasked: one that merely holds it
      // somewhere inside ("All" in Wall) is offered in the list, not run.
      auto c = completeCommand(args[0]);
      auto begins = [&](const std::string& name) {
        return name.size() >= args[0].size() && std::equal(args[0].begin(), args[0].end(), name.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
      };
      if (!c.empty() && (begins(c.front()) || aliasFor(args[0]))) line = c.front() + line.substr(args[0].size());
    }
  } else {
    if (typedConstraint(line)) return;
    // View and snap commands can be typed in the middle of another command, as in Rhino.
    auto* in = session_.currentInput();
    std::string head = line.substr(0, line.find(' '));
    if (in && in->kind != InputKind::Text && session_.selectInside(line)) return;
    static const std::set<std::string> nest = {"Zoom", "Pan", "RotateView", "SetView", "SetDisplayMode", "Ortho", "Planar",
                                               "Osnap", "DisableOsnap", "Snap", "SetSnap", "SnapSize", "Grid", "Crosshair", "UndoView",
                                               "RedoView", "MaxViewport", "4View", "NextViewport", "Help", "OrthoAngle"};
    if (in && in->kind != InputKind::Text && line.size() > 1)   // short names of such commands too: "ze"
      if (auto k = aliasFor(line); k && nest.count(k->second.substr(0, k->second.find(' ')))) line = k->second, head = line.substr(0, line.find(' '));
    if (in && in->kind != InputKind::Text)
      if (auto* c = findAppCommand(head[0] == '\'' ? head.substr(1) : head)) {
        if (nest.count(c->name)) {
          windowCommand(c->name + line.substr(head.size()), true);
          return;
        }
      }
  }
  runCommandLine(line);
}

// ---- files ----------------------------------------------------------------------------------

bool App::unsaved() const {
  if (sculpting() && sculpt_->project == project_ && sculpt_->work->behind()) return true;
  if (doc_.contentCounter() != savedChange_) return true;
  if (graph_.nodes().empty() && savedGraph_.empty()) return false;
  return (graph_.nodes().empty() ? "" : graph_.toJson()) != savedGraph_;
}

void App::markSaved() {
  savedChange_ = doc_.contentCounter();
  savedGraph_ = graph_.nodes().empty() ? "" : graph_.toJson();
}

void App::newDocument() {
  askThen([this] { startNew(); });
}

void App::startNew() {
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  freshProject();
  zoomExtentsAll();
  startTemplate();
  print("New document");
}

ObjectId App::realId(ObjectId shown) const {
  if (analysisDoc_)
    if (const ObjectPtr o = analysisDoc_->get(refObject(shown)))
      if (const auto it = o->userText.find("ThicknessOf"); it != o->userText.end()) return ObjectId(std::stoull(it->second));
  return shown;
}

const Document& App::shownDoc() const {
  if (!analysisDoc_) return doc_;
  if (!analysisAt_) analysisAt_ = doc_.contentCounter();
  // Selection is not shown on the colours: the highlight would change them.
  if (*analysisAt_ == doc_.contentCounter()) return *analysisDoc_;
  analysisDoc_.reset();
  return doc_;
}

void App::loadFile(const std::string& path, bool own) {
  if (own) {   // a whole file of ours, which takes the place of the one worked on
    if (openProject(path, true)) startupDue_ = true, isoSeen_ = doc_.lastCreated();
    return;
  }
  if (isRevitFile(path)) return openRevit(path);
  if (!scripted_ && endsWithSkp(path)) {  // ask what to take first
    skpAsking_ = path;
    return;
  }
  importNow(path);
}

namespace {
io::SkpOptions skpOptions(int bits) {
  io::SkpOptions o;
  bool* at[] = {&o.joinFlatFaces, &o.joinTriangles, &o.looseLines, &o.notes, &o.guides, &o.sectionPlanes, &o.hidden};
  for (int i = 0; i < 7; ++i) *at[i] = (bits >> i) & 1;
  return o;
}
}  // namespace

void App::skpFrame() {
  if (skpAsking_.empty()) return;
  const char* title = "Bring in a SketchUp file";
  if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Appearing, {0.5f, 0.5f});
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) return;
  static const char* boxes[][2] = {
      {"Make flat faces whole", "Faces that SketchUp shows as one, split by hidden or softened lines, come in as one face."},
      {"Also join triangles", "For models made from meshes: flat faces cut into triangles by lines come in as one face."},
      {"Lines that are not on a face", "Such as a plan drawn in the model."},
      {"Text and dimensions", nullptr},
      {"Guides", nullptr},
      {"Section planes", "On a layer of their own, switched off."},
      {"Hidden things", "They stay hidden."}};
  ImGui::TextUnformatted(fileName(skpAsking_).c_str());
  ImGui::Separator();
  for (int i = 0; i < 7; ++i) {
    bool on = (skpBits_ >> i) & 1;
    if (ImGui::Checkbox(boxes[i][0], &on)) skpBits_ ^= 1 << i;
    if (boxes[i][1] && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", boxes[i][1]);
  }
  ImGui::Separator();
  const bool go = ImGui::Button("Import") || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
  ImGui::SameLine();
  const bool stop = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  const std::string path = skpAsking_;
  if (go || stop) skpAsking_.clear(), ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
  if (go) importNow(path);
}

void App::importNow(const std::string& path) {
  try {
    io::ImportReport r;
    doc_.begin("Import");  // one step, so that Esc takes all of it back
    try {
      work::run("Importing " + fileName(path), [&] { r = io::importFile(doc_, path, skpOptions(skpBits_)); });
    } catch (...) {
      doc_.rollback();
      throw;
    }
    doc_.commit();
    print("Imported " + fileName(path) + ": " + r.summary());
    for (auto& w : r.warnings) print("  " + w);
    zoomExtentsAll();
    isoSeen_ = doc_.lastCreated();  // what came from a file keeps its own isocurves
  } catch (const work::Cancelled&) {
    print("Import cancelled: the model is as it was before");
  } catch (const std::exception& e) {
    print(std::string("Could not open ") + fileName(path) + ": " + e.what());
  }
}

void App::openDialog(bool importing) {
  std::string p = openFileDialog(importing ? "Import" : "Open", openFilters());
  if (p.empty()) {
    if (!nativeDialogsAvailable()) print("No file dialog on this system; type: Open <path> is not a command yet, use " AK_APP_SLUG "-cli or drag a file");
    return;
  }
  openFile(p, importing);
}

void App::exportDialog(bool selectedOnly) {
  sculptKeep(true);
  std::vector<FileFilter> f{{"STEP", {"step"}}, {"IGES", {"igs"}}, {"STL", {"stl"}}, {"DXF (2D, for cutting)", {"dxf"}},
                            {"SVG (2D)", {"svg"}}};
  if (io::has3dmSupport()) f.insert(f.begin(), {"Rhino 3D", {"3dm"}});
  std::string p = saveFileDialog(selectedOnly ? "Export selected" : "Export all", f, "export.3dm");
  if (p.empty()) return;
  io::ExportOptions o;
  o.curveTolerance = dxfScheme_ == 1 ? 0.001 : dxfScheme_ == 2 ? 0.1 : 0.01;
  o.selectedOnly = selectedOnly;
  std::string e = std::filesystem::path(p).extension().string();
  for (char& ch : e) ch = char(std::tolower(static_cast<unsigned char>(ch)));
  const bool beside = e == ".step" || e == ".stp" || e == ".igs" || e == ".iges" || e == ".ifc";
  const work::ByHand hand(true);
  try {
    // Solids for other programs can take minutes: those are written from a copy while the person goes on.
    if (beside) {
      std::string said;
      work::run("Exporting " + fileName(p), [&] {
        said = later::write(doc_, "Exporting " + fileName(p), [p, o, name = fileName(p)](const Document& d) {
          later::whole(p, [&](const std::string& part) { io::exportFile(d, part, o); });
          return "Exported " + name;
        });
      }, work::Stop::No);
      return print(said);
    }
    work::run("Exporting " + fileName(p), [&] { io::exportFile(doc_, p, o); }, work::Stop::No);
    print("Exported " + fileName(p));
  } catch (const std::exception& e) {
    print(std::string("Export failed: ") + e.what());
  }
}

void App::runCommands(const std::string& list, bool more) {
  scripted_ = true;
  if (!more) waiting_.reset();
  const unsigned stops = work::stops();  // a list of commands ends where Esc stopped one
  std::size_t a = 0;
  while (a <= list.size() && work::stops() == stops) {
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
      if (scriptWord(line, a + line.size() < list.size() ? list.substr(std::min(b + 1, list.size())) : "")) {
        if (waiting_) break;  // Pause: the rest runs once it is answered
        a = b + 1;
        continue;
      }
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
  session_.setKeepResult(false);
  if (!waiting_) redrawOff_ = noEcho_ = false;
  if (!more && !waiting_) zoomExtentsAll();
}

void App::setPersonaByName(const std::string& n) {
  if (n == "Draft" || n == "draft") setPersona(Persona::Draft);
  else if (n == "Structural" || n == "structural") setPersona(Persona::Structural);
  else if (n == "BIM" || n == "Bim" || n == "bim") setPersona(Persona::Bim);
  else setPersona(Persona::Model);
}

void App::zoomExtentsAll() {
  for (auto& v : views_) v.fitPending = true;
}

bool App::lapinOn() const { return lapin_ && lapin_->installed(); }

// ---- frame ------------------------------------------------------------------------------------

// The construction plane goes with the active view, also in the middle of a command: an object picked in
// another view, or a click on its title, makes what is typed next count on that view's plane.
void App::followActiveView() {
  const bool moved = planeView_ != activeView_;
  planeView_ = activeView_;
  if (!moved || session_.status() != CommandSession::Status::Collecting) return;
  session_.cplane = views_[std::size_t(activeView_)].cam.cplane();
  tellView(views_[std::size_t(activeView_)]);
}

void App::frame() {
  followActiveView();
  iconLook();
  fps_ = ImGui::GetIO().Framerate;
  smooth_.picture(ImGui::GetIO().DeltaTime);
  besideFrame();
  // Nothing refers to the model's shapes now: exact solids that are kept as numbers too, and were not used lately, go.
  static int pictures = 0;
  if (!(++pictures % 30)) Shape::rest();
  finishTurn();                                        // may change the screen, and with it the colours
  if (themeDue_ || look() != lookShown_) changeTheme(themeDue_.value_or(lightGround())), themeDue_.reset();
  if (grabWanted_) {  // before anything draws, as the 2D drawing is rendered once more for it
    const auto [what, frame] = *grabWanted_;
    grabWanted_.reset();
    doSketchGrab(what, frame);
  }
  if (sketchOn_) {
    if (lapin_) lapin_->hide();
    sketchFrame();
    savePrompt();
    return;
  }
  if (persona_ == Persona::Bim && !lapinPage().installed()) {  // Design Studio's own BIM screen, with the add-on on offer
    if (!addon_) addon_ = std::make_unique<BimAddon>();
    addon_->draw();
  }
  if (persona_ == Persona::Bim && lapinPage().installed()) {
    lapinFrame();
    savePrompt();
    return;
  }
  if (persona_ == Persona::Draft) {
    draft_->frame();
    updates_.draw([this] { restartToUpdate(); });
    savePrompt();
    optionsWindow();
  rhinoWindow();
    unitsWindow();
    ai_->draw();
    grabChoices();
    pickFrame();
    return;
  }
  // The first frames say in the start-up log which part they are at.
  std::unique_ptr<trace::Step> part;
  std::optional<trace::Timer> timed;
  auto at = [&, first = drawn_++ < 3](const char* what) {
    timed.reset(), timed.emplace(what);
    if (first) part = nullptr, part = std::make_unique<trace::Step>(what);
  };
  at("keys");
  sculptFrame();
  ppFrame();
  skpFrame();
  materialsUi_->newFrame();
  sceneFrame();
  noticeActivity();
  if (session_.status() == CommandSession::Status::Done && !matchPairs().empty()) matchPerspective();
  steelStayOn();
  // A new control shows its points straight away.
  if (session_.command() && session_.command()->name == "CageEdit" && session_.status() == CommandSession::Status::Done && !doc_.lastCreated().empty() && doc_.lastCreated()[0] != cageShown_) {
    cageShown_ = doc_.lastCreated()[0];
    if (doc_.get(cageShown_)) pointsOn_.insert(cageShown_), editPoints_.erase(cageShown_), doc_.clearSelection();
  }
  // How long this frame took with a command in it, for the alerter (a long one holds the window up).
  struct Timed {
    App& a;
    std::uint64_t before;
    std::chrono::steady_clock::time_point from = std::chrono::steady_clock::now();
    ~Timed() {
      if (a.doc_.contentCounter() != before) a.alertAfter(std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
    }
  } long_{*this, doc_.contentCounter()};
  shortcutTaken_ = false;
  if (!asked_ && !turn_) handleKeys();
  steelFrame();
  if (middleAt_ > 0 && ImGui::GetTime() >= middleAt_) {
    middleAt_ = 0;
    if (session_.status() != CommandSession::Status::Collecting) repeatLast();
  }
  extraFrame();
  prefsFrame();
  renderFrame();
  applyCPlaneChange();
  if (auto parts = session_.takeParts(); !parts.empty()) {
    doc_.clearSelection();
    subSel_ = std::move(parts);
  }
  watchAids();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float s = ImGui::GetFontSize() / 13.0f;
  at("menus");
  menuBar();
  // Top to bottom, as in Rhino: command line, toolbars, viewports between the tools on the
  // left and the panels on the right, then object snaps and the status bar.
  ImVec2 origin = vp->WorkPos, full = vp->WorkSize;
  const float line = ImGui::GetTextLineHeightWithSpacing();
  float y = origin.y;
  float cmdH = float(historyRows()) * line + ImGui::GetFrameHeight() + (historyRows() < 1 ? 10 : 14) * uiPx();
  at("command line and toolbars");
  commandArea({origin.x, y}, {full.x, cmdH});
  y += cmdH;
  const float statusH = ImGui::GetFrameHeight() + 6 * uiPx();
  const float snapH = snapBar_ ? ImGui::GetFrameHeight() + 6 * uiPx() : 0.f;
  float bottom = origin.y + full.y - statusH - snapH;
  float rightW = rightBar_ ? std::clamp(float(rightWidth_) * uiPx(), 180 * uiPx(), full.x * 0.5f) : 0.f;
  const ImVec4 left = dockedBars({origin.x, y, origin.x + full.x, bottom}, rightW);
  const float leftW = left.x - origin.x;
  const float foot = std::exchange(bottom, left.w);
  y = left.y;
  at("panels");
  if (rightBar_) sidePanel({origin.x + full.x - rightW, y}, {rightW, bottom - y});
  const float viewRight = barsView_.z;                                  // toolbars may be docked beside the panels
  const float top = y;
  float viewH = bottom - top;
  if (showNodes_) {
    float nodesH = std::floor(viewH * 0.45f);
    viewH -= nodesH;
    ImGui::SetNextWindowPos({origin.x + leftW, top + viewH});
    ImGui::SetNextWindowSize({viewRight - origin.x - leftW, nodesH});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    beginPinned("##nodes", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    nodeEditor_->draw(doc_);
    ImGui::End();
    ImGui::PopStyleVar();
  }
  const float tabsH = viewTabs_ ? ImGui::GetFrameHeight() : 0.f;
  at("views");
  viewportArea({origin.x + leftW, top}, {viewRight - origin.x - leftW, viewH - tabsH});
  if (viewTabs_) viewportTabs({origin.x + leftW, top + viewH - tabsH}, {viewRight - origin.x - leftW, tabsH});
  at("status bar");
  if (snapBar_) snapBar({origin.x, foot}, {full.x, snapH});
  statusBar({origin.x, foot + snapH}, {full.x, statusH});
  at("windows");
  grasshopper_->frame(s);
  reverse_->frame(s);
  radialMenu();
  optionWindow();
  stylesWindow();
  blockWindows();
  moreWindows();
  extraWindows();
  toolbarPopup();
  floatingBars();
  choiceMenu();
  sculptMenu();
  linetypeWindow();
  renderWindows();
  autosave();
  layersUi_->windows();
  materialsUi_->windows();
  layoutsUi_->windows();
  propsUi_->windows();
  updates_.draw([this] { restartToUpdate(); });
  savePrompt();
  if (showAbout_) aboutWindow();
  ai_->draw();
  helpWindow();
  historyWindow();
  optionsWindow();
  rhinoWindow();
  unitsWindow();
  dragBars();
  grabChoices();
  pickFrame();
}

void App::layersPanel() {
  if (layersUi_->floating()) ImGui::TextDisabled("The layers are in a window of their own.");
  else layersUi_->draw();
}

void App::propertiesPanel() { propsUi_->draw(); }

void App::measureAll() {
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id)) {
      const auto k = o->kind();
      if (k == GeomKind::Solid) measure::volume(*o);
      if (k == GeomKind::Solid || k == GeomKind::Surface || k == GeomKind::PolySurface) measure::area(*o);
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
    if (o->kind() == GeomKind::Solid) r.volume += measure::volume(*o);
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
  if (ImGui::Begin("About " AK_APP_NAME, &showAbout_, ImGuiWindowFlags_NoCollapse)) {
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

// ---- viewports --------------------------------------------------------------------------------

void App::viewportArea(const ImVec2& pos, const ImVec2& size) {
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
  if (persona_ == Persona::Structural && steelDrawingArea(pos, size)) return;
  if (layoutsUi_->area(pos, size)) return;  // a layout page in place of the views
  if (maximized_ >= 0) {
    views_[maximized_].pos = pos;
    views_[maximized_].size = size;
    viewport(views_[maximized_], maximized_);
    return;
  }
  drawPanes(pos, size);  // extra_commands.cpp
}

std::vector<render::OverlayLine> App::previewLines(const ViewPanel& v) const {
  std::vector<render::OverlayLine> out;
  if (session_.status() != CommandSession::Status::Collecting) return out;
  if (session_.command()->preview) return commandPreview();  // stays while the mouse is on the options
  if (!hoverValid_) return out;
  const Color live = asColor(prefs_.colFeedback);
  const auto& pend = session_.pendingPoints();
  for (std::size_t i = 1; i < pend.size(); ++i) out.push_back({pend[i - 1], pend[i], live});
  auto last = session_.lastPoint();
  auto* in = session_.currentInput();
  if (!in) return out;
  if (!last) return out;
  Vec3 cur = hoverSnap_.point;
  std::string cmd = session_.command() ? session_.command()->name : "";
  if (cmd == "Points") return {};  // separate points are made: no line joins them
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

// A click in a view while a command asks for a point: taken on the press, as in Rhino, so that a hand that
// slips before it lets go loses nothing.
void App::takePoint(ViewPanel& v, double mx, double my, std::uint32_t pw, std::uint32_t ph) {
  if (modifierClick(v, mx, my, pw, ph)) return;   // the object a one-time snap (OnCrv, PerpFrom ...) goes by
  const ImGuiIO& io = ImGui::GetIO();
  auto* in = session_.currentInput();
  if (in->kind == InputKind::Point && in->onPick && !session_.wantsOptionValue()) {
    // The prompt means an object: the one under the cursor, not the nearest to a point in space.
    if (const auto at = pickFor(v, in->onPick, mx, my, pw, ph)) {
      session_.cplane = v.cam.cplane();
      tellView(v);
      session_.feedPick(at->first, at->second);
    } else {
      print("Nothing to pick there. " + session_.prompt());
    }
  } else if (io.KeyCtrl && in->kind == InputKind::Point) {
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
    // AutoClose: a click back on the start closes the curve.
    if (hoverSnap_.kind == "AutoClose") session_.pressOption("Close");
    else session_.feedPoint(hoverSnap_.point);
  }
}

void App::viewport(ViewPanel& v, int index) {
  v.seenFrame = ImGui::GetFrameCount();
  ImGuiIO& io = ImGui::GetIO();
  if (!inFloat_) ImGui::SetNextWindowPos(v.pos), ImGui::SetNextWindowSize(v.size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {1, 1});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
  char name[32];
  std::snprintf(name, sizeof name, "##view%d", index);
  if (inFloat_)  // a view in a window of its own
    ImGui::BeginChild(name, v.size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  else
    beginPinned(name, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImVec2 avail = ImGui::GetContentRegionAvail();
  float scale = io.DisplayFramebufferScale.x;
  std::uint32_t pw = std::uint32_t(std::max(1.f, avail.x * scale)), ph = std::uint32_t(std::max(1.f, avail.y * scale));
  v.vr->resize(pw, ph);
  if (v.fitPending && avail.x > 4 && avail.y > 4) {
    if (modelView(index)) v.cam.zoomExtents(doc_.boundingBox(), double(pw) / ph);
    else layoutsUi_->fit(v, double(pw) / ph);
    v.fitPending = false;
  }
  turnCamera(v, index);
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImGui::SetNextItemAllowOverlap();  // the title sits on top
  styleBackground(v);
  ImGui::InvisibleButton("canvas", avail,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  v.canvasId = ImGui::GetItemID();
  ImVec2 m = io.MousePos;
  const bool onTitle = m.x >= p0.x && m.y >= p0.y && m.x < p0.x + v.titleSize.x && m.y < p0.y + v.titleSize.y;
  bool hovered = ImGui::IsItemHovered() && !onTitle;
  // A click made while a text box still has the keys, or in the frame after the mouse came in,
  // would be lost: the box holds the mouse and the title on top asks for a second look.
  if (!hovered && !onTitle) {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool click = ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1) || ImGui::IsMouseClicked(2);
    // On a slow computer the mouse can come from another view or a button and press within one frame.
    const bool fromView = std::any_of(views_.begin(), views_.end(), [&](const ViewPanel& o) { return o.canvasId && o.canvasId == g.HoveredIdPreviousFrame; });
    const bool cameIn = click && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0);
    if ((click || cmdActive_) && (g.HoveredIdPreviousFrame == 0 || fromView || cameIn))
      hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_AllowWhenOverlappedByItem);
  }
  double mx = (m.x - p0.x) * scale, my = (m.y - p0.y) * scale;
  materialsUi_->dropOnView([&] {
    auto h = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), 2);
    if (analysisDoc_ && h.id) h.id = realId(h.id), h.face = h.edge = 0;
    return h;
  });

  if (barHot_ >= 0 || radialOpen_) hovered = false;  // a border between views is being moved
  const bool passive = layoutsUi_->passive(index);  // the page around the detail being worked in
  const bool onWords = hovered && !passive && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && session_.status() != CommandSession::Status::Collecting && textHit(v, m) != kNoObject;
  if (hovered && !modelView(index) && !onWords && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !pointWanted() && !commandWantsObjects()) {
    layoutsUi_->clickedTwice(index, m);
    objDrag_ = ObjDrag{};
    dragButton_ = -1;
  }
  // Double-click on text or a dimension: change its words.
  if (onWords)
    if (auto id = textHit(v, m); doc_.get(id) && doc_.get(id)->annotation && doc_.isSelectable(*doc_.get(id))) {
      objDrag_ = ObjDrag{};
      dragButton_ = -1;
      runCommandLine("SetText #" + std::to_string(id));
      focusInput_ = true;
    }
  if ((hovered && !passive) || (objDrag_.armed && objDrag_.view == index) || (cpDrag_.active && cpDrag_.view == index) ||
      (gumball_.active >= 0 && gumball_.view == index)) {
    if (!sculpting()) { trace::Timer t("view: cursor and snaps"); trackCursor(v, mx, my, pw, ph); }
    hoverView_ = index;
    hoverValid_ = hoverSeen_ = true;
  }
  const bool sculptTook = !passive && modelView(index) && sculptInput(v, index, hovered, mx, my, pw, ph, scale);
  const bool ppTook = !passive && ppInput(v, index, hovered, mx, my, pw, ph, scale);
  if (!passive && shape_.kind == ShapePick::None && !pushPulling()) gumballUpdate(v, index, p0, scale, pw, ph, hovered);
  if (!passive && shape_.kind == ShapePick::None) pointsUpdate(v, index, p0, scale, pw, ph, hovered);
  const bool mappingBusy = !passive && dragButton_ < 0 && materialsUi_->handles().update(v.cam, index, p0, scale, pw, ph, hovered);
  const bool shaping = !passive && modelView(index) && shapeUpdate(v, index, p0, scale, pw, ph, hovered);
  const bool steelTook = !passive && modelView(index) &&
                         (steelHandles(v, index, p0, scale, pw, ph, hovered) | steelLengthDimension(v, index, p0, scale, pw, ph, hovered));
  const bool gumballBusy = steelTook || sculptTook || ppTook || shaping || mappingBusy || gumball_.active >= 0 || (hovered && gumball_.hover >= 0) || cpDrag_.active || (hovered && cpHover_) || (hovered && viewWidgetIn_ == index && !viewWidgetHot_.empty());
  if (hovered) {
    // Wheel zoom at the cursor.
    if (io.MouseWheel != 0 && !v.locked) {
      // One saved view per burst of wheel turns, for UndoView.
      if (ImGui::GetTime() - v.lastWheelSave > 0.8) saveView(v);
      v.lastWheelSave = ImGui::GetTime();
      if (prefs_.wheel == 1) v.cam.pan(io.MouseWheelH * ph * 0.05, io.MouseWheel * ph * 0.05, ph);
      else if (prefs_.wheel == 2) orbitView(v, io.MouseWheelH * 20, io.MouseWheel * 20);
      else v.cam.zoomAt(std::pow(1 / prefs_.zoomFactor, io.MouseWheel), mx, my, pw, ph);
    }
    // The mouse's fourth and fifth buttons run what they were given.
    if (ImGui::IsMouseClicked(3) && !prefs_.button4.empty()) activeView_ = index, runMacro(prefs_.button4);
    if (ImGui::IsMouseClicked(4) && !prefs_.button5.empty()) activeView_ = index, runMacro(prefs_.button5);
    // Begin a drag or a click.
    for (int b = 0; b < 3; ++b)
      if (ImGui::IsMouseClicked(b) && !(b == ImGuiMouseButton_Left && (gumballBusy || passive)) && !(b == ImGuiMouseButton_Right && gumball_.hover >= 0 && !passive)) {
        dragButton_ = b;
        dragStart_ = m;
        dragging_ = false;
        windowSelecting_ = false;
        activeView_ = index;
        zoomDragging_ = b == ImGuiMouseButton_Left && zoomWindow_;
        if (b == ImGuiMouseButton_Left && !zoomDragging_ && commandWantsPoint()) {
          dragButton_ = -1;
          takePoint(v, mx, my, pw, ph);
          continue;
        }
        // Left on an object with nothing running: a drag moves it. Shift and Ctrl select instead.
        if (b == ImGuiMouseButton_Left && !zoomDragging_ && !pushPulling() && session_.status() != CommandSession::Status::Collecting &&
            !io.KeyShift && !io.KeyCtrl && !dragsView())
          armObjectDrag(v, index, mx, my, pw, ph);
      }
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle) && persona_ == Persona::Model && modelView(index))
      maximized_ = maximized_ < 0 ? index : -1;
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle) && persona_ == Persona::Structural) middleAt_ = 0, activeView_ = index, runMacro("Zoom Extents");
  }
  if (activeView_ == index && dragButton_ >= 0) {
    ImVec2 d = io.MouseDelta;
    float moved = std::hypot(m.x - dragStart_.x, m.y - dragStart_.y);
    const float drags = float(dragButton_ == ImGuiMouseButton_Left && objDrag_.armed ? prefs_.dragThreshold : 4) * uiPx();
    // A held right button asks for the view's menu.
    if (prefs_.holdMenu && dragButton_ == ImGuiMouseButton_Right && !dragging_ && hovered && ImGui::IsMouseDown(dragButton_) &&
        io.MouseDownDuration[ImGuiMouseButton_Right] * 1000 >= prefs_.holdDelay) {
      menuWanted_ = index;
      dragButton_ = -1;
    }
    if (dragButton_ >= 0 && ImGui::IsMouseDown(dragButton_) && moved > drags && !dragging_) {
      dragging_ = true;
      if ((dragButton_ != ImGuiMouseButton_Left || dragsView()) && !v.locked) saveView(v);
    }
    if (dragging_ && dragButton_ >= 0 && ImGui::IsMouseDown(dragButton_)) {
      if (dragButton_ == ImGuiMouseButton_Right) {
        // Rhino's navigation: right-drag turns a perspective view and slides a parallel one;
        // Shift slides, Ctrl zooms, Ctrl+Shift turns.
        const bool ctrl = prefs_.swapPanZoom ? io.KeyShift : io.KeyCtrl, shift = prefs_.swapPanZoom ? io.KeyCtrl : io.KeyShift;
        if (v.locked) {
        } else if (ctrl && !shift) {
          v.cam.zoom(std::exp(double(d.y) * 0.008));
        } else if (ctrl && prefs_.keepParallelFlat && !v.cam.perspective()) {
          v.cam.pan(d.x * scale, d.y * scale, ph);
        } else if (ctrl) {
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
          orbitView(v, d.x, d.y);
        } else if (shift || v.cam.kind != render::ViewKind::Perspective) {
          v.cam.pan(d.x * scale, d.y * scale, ph);
        } else {
          orbitView(v, d.x, d.y);
        }
      } else if (dragButton_ == ImGuiMouseButton_Middle) {
        if (!v.locked && pushPulling() && !io.KeyShift) ppOrbit(v, d.x, d.y, scale, ph);  // SketchUp: middle orbits, Shift slides
        else if (!v.locked && persona_ == Persona::Structural && io.KeyCtrl) orbitView(v, d.x, d.y);
        else if (!v.locked) v.cam.pan(d.x * scale, d.y * scale, ph);
      } else if (dragButton_ == ImGuiMouseButton_Left) {
        if (dragsView()) {
          if (v.locked) {
          } else if (asking_->name == "Pan") v.cam.pan(d.x * scale, d.y * scale, ph);
          else orbitView(v, d.x, d.y);
        } else if (objDrag_.armed) {
          if (!objDrag_.active) startObjectDrag();
          updateObjectDrag();
        } else if (zoomDragging_ || !commandWantsPoint()) {
          windowSelecting_ = true;
        }
      }
    }
    if (dragButton_ >= 0 && ImGui::IsMouseReleased(dragButton_)) {
      if (!dragging_ && hovered) {
        if (dragButton_ == ImGuiMouseButton_Left) {
          // At a number or a choice a click in the view means nothing; it must not change what is selected.
          const bool deaf = persona_ == Persona::Model && session_.status() == CommandSession::Status::Collecting && !commandWantsObjects();
          if (!commandWantsPoint() && !deaf) {
            using Part = InputSpec::MeshPart;
            const InputSpec* wanted = commandWantsObjects() ? session_.currentInput() : nullptr;
            const Part part = wanted ? wanted->meshPart : Part::None;
            const auto first = part == Part::Face ? render::PickFirst::Faces : part == Part::Edge || (wanted && wanted->acceptEdges) ? render::PickFirst::Edges : render::PickFirst::Nearest;
            auto hit = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(5 * uiPx()), first);
            if (analysisDoc_ && hit.id && realId(hit.id) != hit.id) hit.id = realId(hit.id), hit.face = hit.edge = 0;
            // Where faces or open edges are asked for (Bridge, ExtrudeSubD), an opening's edge lies on
            // a face, which would always win: a click right on an open edge means the edge.
            if (part == Part::Face && wanted->acceptEdges) {
              auto edge = v.vr->pick(shownDoc(), v.cam, int(mx), int(my), int(4 * uiPx()), render::PickFirst::Edges);
              if (auto o = doc_.get(edge.id); o && edge.edge > 0 && selectable(*o) && openEdge(*o, edge.edge - 1)) hit = edge, hit.face = 0;
            }
            if (!hit) hit.id = textHit(v, m);
            if (hit && !prefs_.pickWithPoints && pointsOn_.count(hit.id)) hit = render::PickHit{};
            if (hit) {
              // The selection filter: a kind that is filtered out cannot be picked; look for
              // an allowed object under the cursor instead.
              auto ho = doc_.get(hit.id);
              if (ho && !selectable(*ho)) {
                hit = render::PickHit{};
                hit.id = filteredPick(v, mx, my, pw, ph);
              }
            }
            const bool parts = part != Part::None || (io.KeyCtrl && io.KeyShift) || (wanted && (wanted->acceptEdges || wanted->acceptFaces || wanted->acceptSegments));
            // A command that takes only some kinds of object looks past the others under the click, as Rhino does.
            if (hit && !parts && wanted && wanted->filter)
              if (auto ho = doc_.get(hit.id); ho && !wanted->filter(*ho))
                for (auto id : rectSelect(v, mx - 5 * uiPx(), my - 5 * uiPx(), mx + 5 * uiPx(), my + 5 * uiPx(), pw, ph, true))
                  if (auto o = doc_.get(id); o && wanted->filter(*o)) {
                    hit = render::PickHit{};
                    hit.id = id;
                    break;
                  }
            // Several under the click: a small list to choose from.
            if (hit && !parts && persona_ != Persona::Structural && offerChoice(v, mx, my, pw, ph, m)) {
            } else if (commandWantsObjects()) {
              if (hit) {
                // Inputs that take edges get the picked edge of a surface or solid, as in Rhino's edge picking.
                auto* in = session_.currentInput();
                auto o = doc_.get(hit.id);
                bool hasFaces = o && (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface ||
                                      o->kind() == GeomKind::Solid);
                const bool off = io.KeyCtrl;   // Ctrl takes it off the list again
                const bool piece = in && in->acceptSegments && o && o->kind() == GeomKind::Curve && drafting::pieces(o->shape) > 1;
                if (part != Part::None && o && o->kind() == GeomKind::Mesh) {
                  const bool rim = part == Part::Face && in && in->acceptEdges && hit.face == 0 && hit.edge > 0;
                  ObjectId ref = part == Part::Face && hit.face > 0 ? faceRef(hit.id, hit.face)
                                 : (part == Part::Edge || rim) && hit.edge > 0 ? edgeRef(hit.id, hit.edge) : kNoObject;
                  if (part == Part::Vertex) ref = meshVertexAt(v, hit.id, mx, my, pw, ph, 12 * uiPx());
                  if (ref != kNoObject) session_.pickObjects({ref}, off);
                  else print(part == Part::Vertex ? "Click closer to a vertex of the mesh" : "Click closer to an edge of the mesh");
                  hit = render::PickHit{};
                } else if (auto loop = in && in->acceptEdges && o && io.MouseClickedLastCount[0] == 2 ? loopFrom(*o, hit.id, hit.edge) : std::vector<ObjectId>{}; loop.size() > 1) {
                  // Double-click: the whole loop.
                  giveObjects(loop, off);
                  print((off ? "Taken off: a loop of " : "Picked a loop of ") + std::to_string(loop.size()) + " edges of object " + std::to_string(hit.id));
                } else if (in && in->acceptEdges && hit.edge > 0 && (hasFaces || piece) && (!selFilter_.on || selFilter_.edges)) {
                  sayPick(v, edgeRef(hit.id, hit.edge), hit, mx, my, pw, ph);
                  if (giveObjects({edgeRef(hit.id, hit.edge)}, off))
                    print((off ? "Taken off: edge " : "Picked edge ") + std::to_string(hit.edge) + " of object " + std::to_string(hit.id));
                } else if (in && in->acceptFaces && hit.face > 0 && hasFaces && (!selFilter_.on || selFilter_.faces)) {
                  sayPick(v, faceRef(hit.id, hit.face), hit, mx, my, pw, ph);
                  if (giveObjects({faceRef(hit.id, hit.face)}, off))
                    print((off ? "Taken off: face " : "Picked face ") + std::to_string(hit.face) + " of object " + std::to_string(hit.id));
                } else {
                  sayPick(v, hit.id, hit, mx, my, pw, ph);
                  giveObjects({hit.id}, off);
                }
                // The same click answers a point prompt that asks where on the object just picked.
                if (hit && session_.status() == CommandSession::Status::Collecting)
                  if (auto* next = session_.currentInput(); next && next->fromPick)
                    if (const auto at = pickPoint(v, hit, mx, my, pw, ph)) {
                      session_.cplane = v.cam.cplane();
                      session_.feedPoint(*at);
                    }
              }
            } else if (auto o = hit && io.MouseClickedLastCount[0] == 2 && hit.edge > 0 && prefs_.subObjects ? doc_.get(hit.id) : nullptr;
                       o && o->subd && selectable(*o) && (!selFilter_.on || selFilter_.edges)) {
              // Double-click on a SubD edge: the loop it belongs to, ready for Crease, Bevel or the gumball.
              doc_.clearSelection();
              subSel_ = loopFrom(*o, hit.id, hit.edge);
              print("Loop of " + std::to_string(subSel_.size()) + " edges of SubD " + std::to_string(hit.id) + " picked");
            } else if (hit && io.KeyCtrl && io.KeyShift && prefs_.subObjects) {
              if (auto o = doc_.get(hit.id); o && (o->kind() == GeomKind::Mesh || o->subd))
                hit.vertex = refVertex(meshVertexAt(v, hit.id, mx, my, pw, ph, 5 * uiPx()));
              pickSubObject(hit);
            } else if (hit) {
              subSel_.clear();
              // A grouped object brings the rest of its group with it.
              auto ids = withGroups({hit.id});
              if (pushPulling() && io.KeyShift)  // SketchUp: Shift takes in or lets go, Ctrl takes in
                for (auto id : ids) doc_.select(id, !doc_.selection().count(id));
              else if (pushPulling() && io.KeyCtrl) for (auto id : ids) doc_.select(id);
              else if (ImGui::IsKeyDown(ImGuiMod_Ctrl)) {   // off; on the Structural screen as in Tekla: off or on
                const bool on = persona_ == Persona::Structural && !doc_.selection().count(hit.id);
                for (auto id : ids) doc_.select(id, on);
              }
              else if (ImGui::IsKeyDown(ImGuiMod_Shift)) for (auto id : ids) doc_.select(id, true);
              else doc_.selectOnly(ids);
              // A second click on a component, or anything it made, opens its dialog.
              if (persona_ == Persona::Structural && io.MouseClickedLastCount[0] == 2) steelOpenDialog(0);
            } else if (!ImGui::IsKeyDown(ImGuiMod_Shift)) {
              subSel_.clear();
              doc_.clearSelection();
            }
          }
        } else if (dragButton_ == ImGuiMouseButton_Right) {
          // Right click = Enter: finish the input, or repeat the last command.
          if (persona_ == Persona::Structural) menuWanted_ = index;   // Interrupt first, as in Tekla
          else if (!input_.empty() && !sculpting()) submitInput(), focusInput_ = true;   // what is typed goes with it, as with Enter
          else if (asking_) answerAsking("");
          else if (pushPulling() && session_.status() != CommandSession::Status::Collecting) ppEnter();
          else if (sculpting()) sculpt_->menu = true, sculpt_->menuAt = m;
          else if (acceptHeldPoint()) {
          } else if (session_.status() == CommandSession::Status::Collecting) session_.enter();
          else repeatLast();
        } else if (dragButton_ == ImGuiMouseButton_Middle && persona_ == Persona::Structural) {
          // Middle click: finish a multiple pick, or run the last command again.
          // Between commands a double click is Zoom Extents, so one click waits to see that it is alone.
          if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle) || io.MouseClickedLastCount[2] > 1) middleAt_ = 0;
          else if (acceptHeldPoint()) {
          } else if (session_.status() == CommandSession::Status::Collecting) session_.enter();
          else middleAt_ = ImGui::GetTime() + io.MouseDoubleClickTime;
        } else if (dragButton_ == ImGuiMouseButton_Middle && !pushPulling()) {
          if (prefs_.middleButton == 1 && !prefs_.middleBar.empty()) popupBar_ = prefs_.middleBar, popupBarNew_ = true;
          else if (prefs_.middleButton == 2) runMacro(prefs_.middleMacro);
          else if (prefs_.middleButton == 0) radialOpen_ = true, radialCenter_ = m;
        }
      } else if (objDrag_.active) {
        finishObjectDrag();
      } else if (zoomDragging_ && windowSelecting_) {
        zoomToRect(v, (dragStart_.x - p0.x) * scale, (dragStart_.y - p0.y) * scale, mx, my, pw, ph);
        zoomWindow_ = false;
        asking_.reset();
      } else if (windowSelecting_) {
        double sx = (dragStart_.x - p0.x) * scale, sy = (dragStart_.y - p0.y) * scale;
        if (io.KeyCtrl && io.KeyShift && prefs_.subObjects && !commandWantsObjects()) {
          pickSubObjectsIn(v, sx, sy, mx, my, pw, ph, prefs_.dragBox == 1 || (prefs_.dragBox == 0 && mx < sx));
        } else if (pickPointsIn(v, sx, sy, mx, my, pw, ph)) {
          // Control points go before objects, as in Rhino.
        } else {
        // Left to right: window (whole object inside). Right to left: crossing (touching).
        const bool crossing = prefs_.dragBox == 1 || (prefs_.dragBox == 0 && mx < sx);
        auto ids = rectSelect(v, sx, sy, mx, my, pw, ph, crossing);
        if (!prefs_.pickWithPoints) std::erase_if(ids, [this](ObjectId id) { return pointsOn_.count(id) > 0; });
        if (commandWantsObjects()) {
          const auto* in = session_.currentInput();
          const bool edges = in->acceptEdges, faces = in->acceptFaces && !edges;
          // A box that only touches a solid means the edges it touches (FilletEdge), not all of the solid's.
          if (edges && crossing && !io.KeyCtrl) {
            const auto inside = rectSelect(v, sx, sy, mx, my, pw, ph, false);
            std::erase_if(ids, [&](ObjectId id) {
              const auto o = doc_.get(id);
              return o && (o->kind() == GeomKind::Solid || o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Surface) && std::find(inside.begin(), inside.end(), id) == inside.end();
            });
          }
          // Nothing whole that will do, and the prompt takes edges or faces: those in the box.
          if (!giveObjects(ids, io.KeyCtrl) && commandWantsObjects() && (edges || faces)) giveObjects(partsIn(v, sx, sy, mx, my, pw, ph, crossing, faces, edges, false), io.KeyCtrl);
        } else if (io.KeyCtrl) {
          for (auto id : withGroups(ids)) doc_.select(id, false);
        } else if (ImGui::IsKeyDown(ImGuiMod_Shift)) {
          for (auto id : withGroups(ids)) doc_.select(id);
        } else {
          doc_.selectOnly(withGroups(ids));
        }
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
  auto t1 = std::make_optional<trace::Timer>("view: lines to show");
  overlay = previewLines(v);  // in every view, as Rhino does
  if (choice_.hover != kNoObject) addMoved(overlay, {choice_.hover}, [](const Vec3& p) { return p; }, asColor(prefs_.colMenuHighlight));
  if (persona_ == Persona::Structural && hovered && !passive && !dragging_ && !pointWanted()) steelHoverLines(v, mx, my, pw, ph, overlay);
  if (prefs_.snapHighlight && pointWanted() && hoverValid_ && hoverSnap_.snapped && hoverSnap_.object != kNoObject)
    addMoved(overlay, {hoverSnap_.object}, [](const Vec3& p) { return p; }, asColor(prefs_.colSelected));
  const Color dragged = prefs_.colFeedback != Prefs{}.colFeedback ? asColor(prefs_.colFeedback) : Color{230, 120, 30};
  if (objDrag_.active) addMoved(overlay, objDrag_.ids, [this](const Vec3& p) { return p + objDrag_.delta; }, dragged);
  for (auto& l : gumballPreview(index)) overlay.push_back(l);
  for (auto& l : curvatureOverlay()) overlay.push_back(l);
  for (auto& l : directionOverlay(v)) overlay.push_back(l);
  if (!render_->meshes.empty())
    for (auto& l : renderMeshOverlay()) overlay.push_back(l);
  v.opt.waitForTextures = false;
  v.opt.showHidden = showHiddenNow();
  applyPrintDisplay(v.opt);
  const bool photo = photos_.count(v.title) > 0 && modelView(index);
  const bool coloured = modelView(index) && styleOf(v).background >= 2 && !v.opt.rendered;  // two or four colours
  if (modelView(index)) v.opt.transparent = gradient_ || photo || coloured;
  layoutsUi_->prepare(v, index);
  if (passive) overlay.clear();
  t1.emplace("view: drawing the model");
  // Lines that come and go with the cursor are laid over the picture, so the model itself is drawn
  // again only when it, or the way it is looked at, changes.
  constexpr std::size_t kMostLaidOver = 12000;
  const bool laid = overlay.size() <= kMostLaidOver;
  v.opt.sharpness = smooth_.sharpness(v, ImGui::GetTime());
  sculptShow(v, index);
  render::DisplayOptions shown = styled(v);
  // A still view is evened out while nothing is asked of the program: on a slow graphics card typing would drag.
  if (ImGui::GetFrameCount() - evenedAt_ == 1 && ImGui::GetIO().DeltaTime > 0.1f) slowToEven_ = true;
  if (smooth_.level || slowToEven_) shown.refine = std::min(shown.refine, 4);
  const int evened = shown.refine;
  const bool asked = ImGui::GetTime() - lastInput_ < 0.25;
  if (asked) shown.refine = 0;
  if (shown.sharpness < 1) shown.fine = 0;                       // and it moves
  if (!redrawOff_ && v.vr->render(shownDoc(), v.cam, shown, laid ? std::vector<render::OverlayLine>{} : overlay)) smooth_.drew = true;
  if (v.vr->refining() || (asked && shown.rendered && v.vr->samples() < evened)) refiningAt_ = ImGui::GetFrameCount();
  if (v.vr->refining() && v.vr->samples() > 0) evenedAt_ = ImGui::GetFrameCount();
  v.opt.sharpness = 1;
  t1.emplace("view: drawing over it");
  ImDrawList* dl = ImGui::GetWindowDrawList();
  layoutsUi_->underlay(v, index, dl, p0, avail);
  if (photo) photoBehind(v, dl, p0, avail);
  else if (coloured) drawBackground(v, dl, p0, avail);
  else if (v.opt.transparent && modelView(index)) {
    auto shade = [&](float f) {
      const auto& b = v.opt.background;
      return IM_COL32(int(std::min(1.f, b[0] * f) * 255), int(std::min(1.f, b[1] * f) * 255), int(std::min(1.f, b[2] * f) * 255), 255);
    };
    dl->AddRectFilledMultiColor(p0, {p0.x + avail.x, p0.y + avail.y}, shade(0.78f), shade(0.78f), shade(1.2f), shade(1.2f));
  }
  dl->AddImage(ImTextureRef(ImTextureID(v.vr->colorView())), p0, {p0.x + avail.x, p0.y + avail.y}, {0, 0},
               {v.vr->uvRight(), v.vr->uvBottom()});
  if (laid) layOver(v, dl, overlay, p0, avail);
  renderOver(index, dl, p0, avail);
  sculptOverlay(v, index, dl, p0, avail, scale);

  if (!modelView(index) || styleOf(v).annotations) drawAnnotations(v, dl, p0, scale, pw, ph);
  drawClipping(v, dl, p0, scale, pw, ph);
  if (viewWidgets_ && modelView(index)) namedViewWidgets(v, index, dl, p0, scale, pw, ph);
  if (!passive) {
    drawPreviewLabel(v, dl);
    gumballDraw(v, index, dl, p0, scale, pw, ph);
    if (gumball_.typedOpen && gumball_.view == index) gumballTypedInput();
    if (gumball_.view == index) gumballMenu();
    materialsUi_->handles().draw(v.cam, index, dl, p0, scale, pw, ph);
    pointsDraw(v, index, dl, p0, scale, pw, ph);
    drawSubObjects(v, dl, p0, scale, pw, ph);
    ppOverlay(v, index, dl, p0, scale, pw, ph);
  }
  // Axes in the corner, active frame, cursor, window-selection rectangle.
  if (persona_ == Persona::Structural && modelView(index))
    steelOverlay(v, dl, p0, scale, pw, ph), steelHandlesDraw(v, index, dl, p0, scale, pw, ph);
  if (modelView(index)) drawAxisIcon(v, dl, {p0.x, p0.y + avail.y});
  if (activeView_ == index && maximized_ < 0 && modelView(index))
    dl->AddRect(p0, {p0.x + avail.x, p0.y + avail.y}, IM_COL32(230, 120, 30, 200), 0.0f, 0, 2.0f);
  if (!passive && !sculpting() && !(pushPulling() && session_.status() != CommandSession::Status::Collecting)) drawCursor(v, index, dl, p0, avail, scale, pw, ph, hovered);
  if (objDrag_.active && objDrag_.view == index) {
    char lab[64];
    std::snprintf(lab, sizeof lab, "%s%.6g %s", objDrag_.copy || io.KeyAlt ? "copy, " : "", objDrag_.delta.length(), unitName(doc_.state().units));
    dl->AddText({m.x + 14, m.y + 10}, IM_COL32(20, 20, 20, 255), lab);
  }
  if (modelView(index)) shapeDraw(index, dl);
  // A zoom window is the same box whichever way it is drawn.
  if (windowSelecting_ && activeView_ == index) drawPickBox(dl, dragStart_, m, !zoomDragging_ && m.x < dragStart_.x, uiPx());
  viewportTitle(v, index, p0);
  inFloat_ ? ImGui::EndChild() : ImGui::End();
  ImGui::PopStyleVar(2);
}

void App::layOver(const ViewPanel& v, ImDrawList* dl, const std::vector<render::OverlayLine>& lines, ImVec2 p0, ImVec2 avail) {
  if (lines.empty()) return;
  const render::Mat4 m = v.cam.viewProjection(double(avail.x) / std::max(avail.y, 1.f));
  struct Clip { double x, y, w; };
  auto at = [&](const Vec3& p) {
    const Vec3 q = p - v.cam.target;
    return Clip{m[0] * q.x + m[4] * q.y + m[8] * q.z + m[12], m[1] * q.x + m[5] * q.y + m[9] * q.z + m[13], m[3] * q.x + m[7] * q.y + m[11] * q.z + m[15]};
  };
  const double nearest = v.cam.perspective() ? v.cam.distance * 1e-3 : -1;
  auto cut = [](const Clip& a, const Clip& b, double t) { return Clip{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t}; };
  dl->PushClipRect(p0, {p0.x + avail.x, p0.y + avail.y}, true);
  for (auto& l : lines) {
    Clip a = at(l.a), b = at(l.b);
    if (a.w < nearest && b.w < nearest) continue;  // behind the eye
    if (a.w < nearest) a = cut(a, b, (nearest - a.w) / (b.w - a.w));
    else if (b.w < nearest) b = cut(b, a, (nearest - b.w) / (a.w - b.w));
    // Cut off at three times the picture's size, or far ends lose their direction.
    double t0 = 0, t1 = 1;
    auto side = [&](double da, double db) {  // inside where the value is not negative
      if (da < 0 && db < 0) t1 = -1;
      else if (da < 0) t0 = std::max(t0, da / (da - db));
      else if (db < 0) t1 = std::min(t1, da / (da - db));
    };
    side(3 * a.w - a.x, 3 * b.w - b.x), side(3 * a.w + a.x, 3 * b.w + b.x);
    side(3 * a.w - a.y, 3 * b.w - b.y), side(3 * a.w + a.y, 3 * b.w + b.y);
    if (t0 >= t1) {
      if (t0 > t1) continue;
    }
    const Clip c = cut(a, b, t0), d = cut(a, b, t1);
    const ImVec2 pa{p0.x + float((c.x / c.w + 1) * 0.5 * avail.x), p0.y + float((1 - c.y / c.w) * 0.5 * avail.y)};
    const ImVec2 pb{p0.x + float((d.x / d.w + 1) * 0.5 * avail.x), p0.y + float((1 - d.y / d.w) * 0.5 * avail.y)};
    dl->AddLine(pa, pb, IM_COL32(l.color.r, l.color.g, l.color.b, 255), 1.0f);
  }
  dl->PopClipRect();
}

// ---- staying smooth ---------------------------------------------------------------------------------

// Once per picture, with the time since the one before.
void App::Smooth::picture(double interval) {
  const bool moving = std::exchange(moved, false) && std::exchange(drew, false);
  if (!moving) {
    run = 0;
    return;
  }
  if (++run < 3) return;                    // the first pictures of a movement tell little
  pace = run == 3 ? interval : pace + (interval - pace) * 0.25;
  if (run < 8 || level >= 2 || gaveUp || pace < 0.042) return;
  // Fewer pixels while it moves, as long as that helps.
  if (level && pace > before * 0.85) level = 0, gaveUp = true;
  else before = pace, ++level;
  run = 0;
}

float App::Smooth::sharpness(ViewPanel& v, double now) {
  if (!(v.cam == v.camBefore)) v.camBefore = v.cam, v.movedAt = now, moved = true;
  static constexpr float kSharp[] = {1.f, 0.67f, 0.5f};
  return now - v.movedAt < 0.2 ? kSharp[level] : 1.f;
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
  if (dist > r0 && dist < R + 46) {   // a click outside the disc puts the menu away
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
  const ImVec2 word = ImGui::CalcTextSize(personaName(persona_));
  dl->AddText({c.x - word.x / 2, c.y - word.y / 2}, IM_COL32(200, 200, 200, 255), personaName(persona_));
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseReleased(ImGuiMouseButton_Middle)) {
    if (hot >= 0 && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || dist > r0)) startCommand(items[hot].command);
    radialOpen_ = ImGui::IsMouseReleased(ImGuiMouseButton_Middle) && hot < 0;  // a plain middle click keeps it open
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) radialOpen_ = false;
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
  const auto more = doc_.special();
  std::vector<ObjectId> ids;
  for (auto& o : *more) ids.push_back(o->id);
  if (!ids.empty()) drawHatchBackgrounds(dl, ids, proj);
  for (auto& o : *more) {
    const ObjectId id = o->id;
    if (!doc_.isVisible(*o)) continue;
    const Color c = sel.count(id) ? v.opt.selection : doc_.displayColor(*o);
    if (o->drafting && o->drafting->arrows) drawCurveArrows(*o, dl, c, proj);
    if (o->annotation) drawAnnotation(v, dl, id, *o->annotation, c, proj);
    if (o->block)
      for (auto& m : blocks::drawn(doc_, *o)) {
        if ((!m->annotation && !(m->drafting && m->drafting->arrows)) || !doc_.isVisible(*m)) continue;
        const Color mc = sel.count(id) ? v.opt.selection : doc_.displayColor(*m);
        if (m->annotation) drawAnnotation(v, dl, id, *m->annotation, mc, proj);
        else drawCurveArrows(*m, dl, mc, proj);
      }
  }
  // The points picked so far for a curve, whose preview doesn't show where they are.
  if (session_.status() == CommandSession::Status::Collecting)
    if (auto* in = session_.currentInput(); in && in->repeat && in->kind == InputKind::Point && !in->rubberBand && session_.command()->preview)
      for (const Vec3& p : session_.pendingPoints())
        if (ImVec2 at; proj(p, at)) dl->AddRectFilled({at.x - 3 * uiPx(), at.y - 3 * uiPx()}, {at.x + 3 * uiPx(), at.y + 3 * uiPx()}, IM_COL32(220, 60, 40, 255));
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
        sheets::exportPdf(doc_, all, path);
        print("Wrote " + std::to_string(all.size()) + (all.size() == 1 ? " sheet to " : " sheets to ") + path);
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
