#include "app.hpp"
#include "ai_screen.hpp"

#include <akriti/trace.hpp>
#include <akriti/mesh.hpp>
#include <imgui_internal.h>
#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/clipping.hpp>
#include <akriti/drafting.hpp>
#include <akriti/hatching.hpp>
#include <akriti/history.hpp>

#include "file_dialog.hpp"
#include "layers_panel.hpp"
#include "materials_panel.hpp"
#include "render_tools.hpp"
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
  materialsUi_ = std::make_unique<MaterialsPanel>(doc_, gpu_, cache_, MaterialsPanel::Host{[this](const std::string& m) { print(m); },
                                                                                            [this](const std::string& c) { runCommandLine(c); },
                                                                                            [this] { views_[activeView_].opt.rendered = true, views_[activeView_].opt.shaded = true; },
                                                                                            [this] { showSideTab_ = kMaterialsTab, rightBar_ = true; }});
  layoutsUi_ = std::make_unique<LayoutsUi>(*this);
  at("drafting screen");
  draft_ = std::make_unique<DraftUi>(gpu_, DraftUi::Host{[this] { setPersona(Persona::Model); }, [this] { setPersona(Persona::Bim); }, [this] { requestQuit(); }, [this] { quit_ = true; },
                                                         [this](const std::string& p) { setPersona(Persona::Model); openFile(p); }, [this] { optionsAt("Drafting Screen"); }});
  at("settings");
  loadPrefs();
  loadBars();
  setPersona(Persona::Model);
  nodeEditor_ = std::make_unique<NodeEditor>(graph_);
  at("Grasshopper");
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
  at("AI connection");
  ai_ = std::make_unique<AiScreen>(*this);
  at("new file");
  startTemplate();
  startUpNotes();
}

App::~App() = default;
// Closed in the ordinary way: what was not saved was let go on purpose.
void App::goodbye() {
  std::error_code ec;
  if (autosaved_) std::filesystem::remove(autosaved_->first, ec);
  savePrefs();
  draft_->goodbye();
}
bool App::quitAsked() const { return quit_ || asked_ || draft_->quitting(); }
bool App::rescue() {
  bool kept = false;
  try {
    if (unsaved()) kept = saveCopy(autosavePath());
  } catch (const std::exception& e) {
    trace::note(std::string("the model could not be kept: ") + e.what());
  }
  return draft_->rescue() || kept;
}

bool App::resting() const {
  if (persona_ == Persona::Draft) return draft_->resting();
  return ImGui::GetTime() - lastActive_ > 0.8;
}
// Something moved, changed or is still being worked out: keep drawing.
void App::noticeActivity() {
  const ImGuiIO& io = ImGui::GetIO();
  bool on = io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || io.MouseWheel != 0 || io.MouseWheelH != 0 || io.InputQueueCharacters.Size > 0 ||
            ImGui::IsAnyMouseDown() || io.KeyCtrl || io.KeyShift || io.KeyAlt;
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !on; ++k) on = ImGui::IsKeyDown(ImGuiKey(k)) || ImGui::IsKeyReleased(ImGuiKey(k));
  const std::uint64_t seen = doc_.changeCounter() + log_.size();
  on = on || seen != lastSeen_ || cache_.materials().busy();
  for (auto& v : views_) on = on || (v.vr && v.vr->warming());
  if (on) lastActive_ = ImGui::GetTime(), lastSeen_ = seen;
}
std::string App::title() const {
  if (persona_ == Persona::Draft) return draft_->title();
  std::string t = currentPath_.empty() ? "Untitled" : fileName(currentPath_);
  if (unsaved()) t += " *";
  return t + " - Akriti";
}

void App::warmUp() {
  if (views_[0].vr) views_[0].vr->warmUp();
}

bool App::warming() const { return views_[0].vr && views_[0].vr->warming(); }

void App::pumpAi() { ai_->pump(); }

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
  persona_ = p;
  applyTheme(p != Persona::Draft && lightTheme_);  // the Draft screen is always dark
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

void App::startCommand(const std::string& given) {
  // Delete with parts of a mesh picked takes the faces there, not the whole object.
  if (given == "Delete" && session_.status() != CommandSession::Status::Collecting && deleteSoftParts()) return;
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
  if (commandWantsObjects() && shapeCommand(name)) return;   // SelWindow and its like answer the running command
  shape_ = ShapePick{};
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
    if (commandWantsObjects() && shapeCommand(line)) return;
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
  const std::string chosen = suggestAt_ >= 0 && suggestAt_ < int(suggestions_.size()) && suggestFor_ == input_ ? suggestions_[std::size_t(suggestAt_)] : "";
  suggestAt_ = -1;
  input_.clear();
  suggestions_.clear();
  if (!chosen.empty() && !aliasFor(chosen)) return startCommand(chosen);
  if (!chosen.empty()) line = chosen;
  if (asking_) return answerAsking(line);
  if (line.empty()) {
    if (render_->looking) return void(render_->lookDone = true);
    if (acceptHeldPoint()) return;
    if (session_.status() == CommandSession::Status::Collecting) session_.enter();
    else if (!session_.lastCommandName().empty()) startCommand(session_.lastCommandName());
    return;
  }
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

bool App::unsaved() const {
  if (doc_.changeCounter() != savedChange_) return true;
  if (graph_.nodes().empty() && savedGraph_.empty()) return false;
  return (graph_.nodes().empty() ? "" : graph_.toJson()) != savedGraph_;
}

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
  startTemplate();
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
      annotation::setFileName(path);
      annotation::refresh(doc_);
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
    annotation::setFileName(p);
    annotation::refresh(doc_);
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
  o.curveTolerance = dxfScheme_ == 1 ? 0.001 : dxfScheme_ == 2 ? 0.1 : 0.01;
  o.selectedOnly = selectedOnly;
  try {
    io::exportFile(doc_, p, o);
    print("Exported " + fileName(p));
  } catch (const std::exception& e) {
    print(std::string("Export failed: ") + e.what());
  }
}

void App::runCommands(const std::string& list, bool more) {
  scripted_ = true;
  if (!more) waiting_.reset();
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
  if (!waiting_) redrawOff_ = noEcho_ = false;
  if (!more && !waiting_) zoomExtentsAll();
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
  if (themeDue_) changeTheme(*themeDue_), themeDue_.reset();
  fps_ = ImGui::GetIO().Framerate;
  smooth_.picture(ImGui::GetIO().DeltaTime);
  if (persona_ == Persona::Draft) {
    draft_->frame();
    optionsWindow();
    ai_->draw();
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
  materialsUi_->newFrame();
  noticeActivity();
  if (session_.status() == CommandSession::Status::Done && !matchPairs().empty()) matchPerspective();
  // A new control shows its points straight away.
  if (session_.command() && session_.command()->name == "CageEdit" && session_.status() == CommandSession::Status::Done && !doc_.lastCreated().empty() && doc_.lastCreated()[0] != cageShown_) {
    cageShown_ = doc_.lastCreated()[0];
    if (doc_.get(cageShown_)) pointsOn_.insert(cageShown_), editPoints_.erase(cageShown_), doc_.clearSelection();
  }
  shortcutTaken_ = false;
  if (!asked_) handleKeys();
  extraFrame();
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
  float cmdH = cmdRows_ * line + ImGui::GetFrameHeight() + 14 * uiPx();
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
    ImGui::Begin("##nodes", nullptr,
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
  radialMenu();
  optionWindow();
  stylesWindow();
  blockWindows();
  moreWindows();
  extraWindows();
  toolbarPopup();
  floatingBars();
  choiceMenu();
  linetypeWindow();
  renderWindows();
  autosave();
  layersUi_->windows();
  materialsUi_->windows();
  layoutsUi_->windows();
  savePrompt();
  if (showAbout_) aboutWindow();
  ai_->draw();
  helpWindow();
  historyWindow();
  optionsWindow();
  dragBars();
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
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Select an object to see and edit its properties.");
    ImGui::PopStyleColor();
    ImGui::Spacing();
    ImGui::Text("Units: %s", unitName(doc_.state().units));
    ImGui::Text("Tolerance: %.4f mm", doc_.state().absoluteTolerance);
    return;
  }
  if (sel.size() > 1) {
    ImGui::Text("%zu objects selected", sel.size());
    // A volume of many faces takes time, so a big selection is measured only when asked.
    static std::pair<std::uint64_t, int> looked{0, 0};
    if (looked.first != doc_.changeCounter()) {
      looked = {doc_.changeCounter(), 0};
      for (auto id : sel)
        if (auto o = doc_.get(id); o && o->kind() == GeomKind::Solid) looked.second += measure::known(*o) ? 1 : 1 + measure::faces(*o);
    }
    if (looked.second > 300) {
      if (ImGui::Button("Work out the total volume")) measureAll(), looked.first = 0;
    } else if (looked.second) {
      double vol = 0;
      for (auto id : sel)
        if (auto o = doc_.get(id); o && o->kind() == GeomKind::Solid) vol += measure::volume(*o);
      if (vol > 0) ImGui::Text("Total volume: %.1f cm³", vol / 1000);
    }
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
    if (std::all_of(sel.begin(), sel.end(), [&](ObjectId id) { auto o = doc_.get(id); return o && o->light; })) lightProperties({sel.begin(), sel.end()});
    else materialsUi_->objectProperties();
    layersUi_->objectProperties();
    return;
  }
  ObjectId id = *sel.begin();
  auto o = doc_.get(id);
  if (!o) return;
  const bool special = o->detail || o->block || o->annotation || hatching::isHatch(*o) || clip::isClippingPlane(*o);
  ImGui::Text("#%llu  %s", (unsigned long long)id, o->detail ? "detail" : clip::isClippingPlane(*o) ? "clipping plane" : o->annotation ? annotation::kindName(o->annotation->kind).c_str() : hatching::isHatch(*o) ? "hatch" : o->subd ? "SubD" : geomKindName(o->kind()));
  if (!special) ImGui::TextWrapped("%s", o->subd ? subd::describe(o->subd->cage).c_str() : measure::describe(*o).c_str());
  if (!o->groups.empty()) {
    std::string g;
    for (auto it = o->groups.rbegin(); it != o->groups.rend(); ++it) g += (g.empty() ? "" : " > ") + *it;
    ImGui::TextWrapped("Group: %s", g.c_str());
  }
  annotationProperties();
  if (o->block) blockProperties(*o);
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
  if (o->light) {
    ImGui::SeparatorText("Light");
    lightProperties({id});
  } else {
    materialsUi_->objectProperties();
  }
  layoutsUi_->detailProperties(id);
  clippingProperties(id);
  layersUi_->objectProperties();
  ImGui::SeparatorText("Size");
  // Worked out once for a shape. One with many faces waits until it is asked for.
  if (!measure::known(*o) && measure::faces(*o) > 60) {
    auto b = measure::box(*o);
    ImGui::Text("Box: about %.0f × %.0f × %.0f mm", b.size().x, b.size().y, b.size().z);
    if (ImGui::Button("Measure it exactly")) measureAll();
  } else {
    auto b = measure::exactBox(*o);
    ImGui::Text("Box: %.3f × %.3f × %.3f mm", b.size().x, b.size().y, b.size().z);
    if (o->kind() == GeomKind::Solid) ImGui::Text("Volume: %.3f cm³", measure::volume(*o) / 1000);
    if (o->kind() == GeomKind::Solid || o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface)
      ImGui::Text("Area: %.3f cm²", measure::area(*o) / 100);
    if (o->kind() == GeomKind::Curve) ImGui::Text("Length: %.3f mm", measure::length(*o));
  }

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
  if (!inFloat_) ImGui::SetNextWindowPos(v.pos), ImGui::SetNextWindowSize(v.size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {1, 1});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
  char name[32];
  std::snprintf(name, sizeof name, "##view%d", index);
  if (inFloat_)  // a view in a window of its own
    ImGui::BeginChild(name, v.size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  else
    ImGui::Begin(name, nullptr,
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
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImGui::SetNextItemAllowOverlap();  // the title sits on top
  ImGui::InvisibleButton("canvas", avail,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  ImVec2 m = io.MousePos;
  const bool onTitle = m.x >= p0.x && m.y >= p0.y && m.x < p0.x + v.titleSize.x && m.y < p0.y + v.titleSize.y;
  bool hovered = ImGui::IsItemHovered() && !onTitle;
  // A click made while a text box still has the keys, or in the frame after the mouse came in,
  // would be lost: the box holds the mouse and the title on top asks for a second look.
  if (!hovered && !onTitle) {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool click = ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1) || ImGui::IsMouseClicked(2);
    if ((click || cmdActive_) && (g.HoveredIdPreviousFrame == 0 || g.HoveredIdPreviousFrame == ImGui::GetItemID()))
      hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_AllowWhenOverlappedByItem);
  }
  double mx = (m.x - p0.x) * scale, my = (m.y - p0.y) * scale;
  materialsUi_->dropOnView([&] { return v.vr->pick(doc_, v.cam, int(mx), int(my), 2); });

  if (barHot_ >= 0) hovered = false;  // a border between views is being moved
  const bool passive = layoutsUi_->passive(index);  // the page around the detail being worked in
  if (hovered && !modelView(index) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !pointWanted() && !commandWantsObjects()) {
    layoutsUi_->clickedTwice(index, m);
    objDrag_ = ObjDrag{};
    dragButton_ = -1;
  }
  // Double-click on text or a dimension: change its words.
  if (hovered && modelView(index) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && session_.status() != CommandSession::Status::Collecting)
    if (auto id = textHit(v, m); id != kNoObject) {
      objDrag_ = ObjDrag{};
      dragButton_ = -1;
      runCommandLine("SetText #" + std::to_string(id));
      focusInput_ = true;
    }
  if ((hovered && !passive) || (objDrag_.armed && objDrag_.view == index) || (cpDrag_.active && cpDrag_.view == index) ||
      (gumball_.active >= 0 && gumball_.view == index)) {
    { trace::Timer t("view: cursor and snaps"); trackCursor(v, mx, my, pw, ph); }
    hoverView_ = index;
    hoverValid_ = hoverSeen_ = true;
  }
  if (!passive && shape_.kind == ShapePick::None) gumballUpdate(v, index, p0, scale, pw, ph, hovered);
  if (!passive && shape_.kind == ShapePick::None) pointsUpdate(v, index, p0, scale, pw, ph, hovered);
  const bool mappingBusy = !passive && dragButton_ < 0 && materialsUi_->handles().update(v.cam, index, p0, scale, pw, ph, hovered);
  const bool shaping = !passive && modelView(index) && shapeUpdate(v, index, p0, scale, pw, ph, hovered);
  const bool gumballBusy = shaping || mappingBusy || gumball_.active >= 0 || (hovered && gumball_.hover >= 0) || cpDrag_.active || (hovered && cpHover_) || (hovered && viewWidgetIn_ == index && !viewWidgetHot_.empty());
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
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle) && persona_ == Persona::Model && modelView(index))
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
            using Part = InputSpec::MeshPart;
            const InputSpec* wanted = commandWantsObjects() ? session_.currentInput() : nullptr;
            const Part part = wanted ? wanted->meshPart : Part::None;
            const auto first = part == Part::Face ? render::PickFirst::Faces : part == Part::Edge || (wanted && wanted->acceptEdges) ? render::PickFirst::Edges : render::PickFirst::Nearest;
            auto hit = v.vr->pick(doc_, v.cam, int(mx), int(my), int(5 * uiPx()), first);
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
            // Several under the click: a small list to choose from.
            const bool parts = part != Part::None || (io.KeyCtrl && io.KeyShift) || (wanted && (wanted->acceptEdges || wanted->acceptFaces || wanted->acceptSegments));
            if (hit && !parts && offerChoice(v, mx, my, pw, ph, m)) {
            } else if (commandWantsObjects()) {
              if (hit) {
                // Inputs that take edges get the picked edge of a surface or solid, as in Rhino's edge picking.
                auto* in = session_.currentInput();
                auto o = doc_.get(hit.id);
                bool hasFaces = o && (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface ||
                                      o->kind() == GeomKind::Solid);
                const bool piece = in && in->acceptSegments && o && o->kind() == GeomKind::Curve && drafting::pieces(o->shape) > 1;
                if (part != Part::None && o && o->kind() == GeomKind::Mesh) {
                  ObjectId ref = part == Part::Face && hit.face > 0 ? faceRef(hit.id, hit.face) : part == Part::Edge && hit.edge > 0 ? edgeRef(hit.id, hit.edge) : kNoObject;
                  if (part == Part::Vertex) ref = meshVertexAt(v, hit.id, mx, my, pw, ph, 12 * uiPx());
                  if (ref != kNoObject) session_.feedObjects({ref});
                  else print(part == Part::Vertex ? "Click closer to a vertex of the mesh" : "Click closer to an edge of the mesh");
                  hit = render::PickHit{};
                } else if (in && in->acceptEdges && hit.edge > 0 && (hasFaces || piece) && (!selFilter_.on || selFilter_.edges)) {
                  sayPick(v, edgeRef(hit.id, hit.edge), hit, mx, my, pw, ph);
                  session_.feedObjects({edgeRef(hit.id, hit.edge)});
                  print("Picked edge " + std::to_string(hit.edge) + " of object " + std::to_string(hit.id));
                } else if (in && in->acceptFaces && hit.face > 0 && hasFaces && (!selFilter_.on || selFilter_.faces)) {
                  sayPick(v, faceRef(hit.id, hit.face), hit, mx, my, pw, ph);
                  session_.feedObjects({faceRef(hit.id, hit.face)});
                  print("Picked face " + std::to_string(hit.face) + " of object " + std::to_string(hit.id));
                } else {
                  sayPick(v, hit.id, hit, mx, my, pw, ph);
                  session_.feedObjects({hit.id});
                }
                if (hit) doc_.select(hit.id);
              }
            } else if (hit && io.KeyCtrl && io.KeyShift) {
              if (auto o = doc_.get(hit.id); o && (o->kind() == GeomKind::Mesh || o->subd))
                hit.vertex = refVertex(meshVertexAt(v, hit.id, mx, my, pw, ph, 5 * uiPx()));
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
        if (pickPointsIn(v, sx, sy, mx, my, pw, ph)) {
          // Control points go before objects, as in Rhino.
        } else {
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
  if (choice_.hover != kNoObject) addMoved(overlay, {choice_.hover}, [](const Vec3& p) { return p; }, Color{230, 30, 160});
  if (objDrag_.active) addMoved(overlay, objDrag_.ids, [this](const Vec3& p) { return p + objDrag_.delta; }, Color{230, 120, 30});
  for (auto& l : gumballPreview(index)) overlay.push_back(l);
  for (auto& l : curvatureOverlay()) overlay.push_back(l);
  for (auto& l : directionOverlay(v)) overlay.push_back(l);
  if (!render_->meshes.empty())
    for (auto& l : renderMeshOverlay()) overlay.push_back(l);
  v.opt.waitForTextures = false;
  v.opt.showHidden = showHiddenNow();
  applyPrintDisplay(v.opt);
  const bool photo = photos_.count(v.title) > 0 && modelView(index);
  if (modelView(index)) v.opt.transparent = gradient_ || photo;
  layoutsUi_->prepare(v, index);
  if (passive) overlay.clear();
  t1.emplace("view: drawing the model");
  // Lines that come and go with the cursor are laid over the picture, so the model itself is drawn
  // again only when it, or the way it is looked at, changes.
  constexpr std::size_t kMostLaidOver = 12000;
  const bool laid = overlay.size() <= kMostLaidOver;
  v.opt.sharpness = smooth_.sharpness(v, ImGui::GetTime());
  if (!redrawOff_ && v.vr->render(doc_, v.cam, v.opt, laid ? std::vector<render::OverlayLine>{} : overlay)) smooth_.drew = true;
  v.opt.sharpness = 1;
  t1.emplace("view: drawing over it");
  ImDrawList* dl = ImGui::GetWindowDrawList();
  layoutsUi_->underlay(v, index, dl, p0, avail);
  if (photo) photoBehind(v, dl, p0, avail);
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

  drawAnnotations(v, dl, p0, scale, pw, ph);
  drawClipping(v, dl, p0, scale, pw, ph);
  if (viewWidgets_ && modelView(index)) namedViewWidgets(v, index, dl, p0, scale, pw, ph);
  if (!passive) {
    drawPreviewLabel(v, dl);
    gumballDraw(v, index, dl, p0, scale, pw, ph);
    if (gumball_.typedOpen && gumball_.view == index) gumballTypedInput();
    materialsUi_->handles().draw(v.cam, index, dl, p0, scale, pw, ph);
    pointsDraw(v, index, dl, p0, scale, pw, ph);
    drawSubObjects(v, dl, p0, scale, pw, ph);
  }
  // Axes in the corner, active frame, cursor, window-selection rectangle.
  if (modelView(index)) drawAxisIcon(v, dl, {p0.x, p0.y + avail.y});
  if (activeView_ == index && maximized_ < 0 && modelView(index))
    dl->AddRect(p0, {p0.x + avail.x, p0.y + avail.y}, IM_COL32(230, 120, 30, 200), 0.0f, 0, 2.0f);
  if (!passive) drawCursor(v, index, dl, p0, avail, scale, pw, ph, hovered);
  if (objDrag_.active && objDrag_.view == index) {
    char lab[64];
    std::snprintf(lab, sizeof lab, "%s%.6g mm", objDrag_.copy || io.KeyAlt ? "copy, " : "", objDrag_.delta.length());
    dl->AddText({m.x + 14, m.y + 10}, IM_COL32(20, 20, 20, 255), lab);
  }
  if (modelView(index)) shapeDraw(index, dl);
  if (windowSelecting_ && activeView_ == index) {
    bool crossing = m.x < dragStart_.x;
    dl->AddRectFilled(dragStart_, m, crossing ? IM_COL32(60, 160, 60, 40) : IM_COL32(60, 100, 200, 40));
    dl->AddRect(dragStart_, m, crossing ? IM_COL32(60, 160, 60, 220) : IM_COL32(60, 100, 200, 220));
  }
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
