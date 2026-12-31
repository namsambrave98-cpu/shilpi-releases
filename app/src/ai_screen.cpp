#include "ai_screen.hpp"

#include "app.hpp"
#include "lapin_screen.hpp"
#include "sculpt_state.hpp"
#include "settings.hpp"
#include "sketch_screen.hpp"
#include "steel/ui.hpp"

#include <akriti/ai/pipe.hpp>
#include <akriti/ai/secrets.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/drawing.hpp>
#include <akriti/steel/steel.hpp>

#include <GLFW/glfw3.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;
using ai::Access;
using ai::Gate;
using ai::Question;

namespace {

std::string text(const fs::path& p) {
  auto s = p.u8string();
  return {s.begin(), s.end()};
}
fs::path settingsFile() { return settingsFolder() / "ai-settings.json"; }

// Only a mouse or touch press counts: a key pressed for a command must not answer a question.
bool press(const char* label, bool ready, ImVec2 size = {0, 0}) {
  ImGui::BeginDisabled(!ready);
  bool hit = ImGui::Button(label, size) && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  ImGui::EndDisabled();
  return hit;
}

void grey(const std::string& s) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", s.c_str());
  ImGui::PopStyleColor();
}

}  // namespace

AiScreen::AiScreen(App& app) : app_(app), desk_(*this), chat_(desk_) {
  services_[1] = {ai::Service::Compatible, "http://localhost:11434/v1", "", "", false};
  services_[2] = {ai::Service::Compatible, "https://", "", "", true};
  desk_.busy = [this] { return busy(); };
  // A file behind the one on the screen changes places with it for the length of a script, between two pictures of the
  // window: a command that is half way, a brush or a drag of the person's is there again afterwards (App::withProject).
  desk_.busyBehind = [] { return std::string(); };
  chat_.hasSteel = [this] { return app_.persona_ == Persona::Structural || !steel::steelObjects(app_.doc_).empty(); };
  desk_.wake = chat_.wake = [this] {
    if (!closing_) glfwPostEmptyEvent();  // the window library is gone before this screen is
  };
  desk_.gate().setFull(true);  // the default; the settings file may say otherwise
  desk_.gate().beforeAsking = [this] { shareAnswers(); };
  loadSettings();
  useService(which_);
  if (on_) listen(true);
}

AiScreen::~AiScreen() {
  closing_ = true;
  desk_.stop();
}

void AiScreen::listen(bool on) {
  on_ = on;
  if (!on) desk_.stop();
  else if (!desk_.running() && !desk_.start()) app_.print("AI apps cannot connect: " + desk_.error());
}

void AiScreen::loadSettings() {
  std::ifstream f(settingsFile());
  if (!f) return;
  std::stringstream ss;
  ss << f.rdbuf();
  auto j = ai::json::parse(ss.str(), nullptr, false);
  if (!j.is_object()) return;
  std::error_code ec;
  settingsAt_ = fs::last_write_time(settingsFile(), ec);
  if (j.contains("on") && j["on"].is_boolean()) on_ = j["on"].get<bool>();
  if (j.contains("offered") && j["offered"].is_boolean()) offered_ = j["offered"].get<bool>();
  if (j.contains("quiet_offered") && j["quiet_offered"].is_boolean()) quietOffered_ = j["quiet_offered"].get<bool>();
  if (j.contains("apps")) desk_.gate().load(j["apps"].dump());
  if (j.contains("full") && j["full"].is_boolean()) desk_.gate().setFull(j["full"].get<bool>());
  if (j.contains("service") && j["service"].is_number_integer()) which_ = std::clamp(j["service"].get<int>(), 0, 2);
  if (j.contains("services") && j["services"].is_array())
    for (std::size_t i = 0; i < std::min<std::size_t>(3, j["services"].size()); ++i) {
      const auto& x = j["services"][i];
      if (!x.is_object()) continue;
      auto get = [&](const char* k, std::string& to) {
        if (x.contains(k) && x[k].is_string()) to = x[k].get<std::string>();
      };
      if (i > 0) get("address", services_[i].address);  // Claude's address is fixed
      get("model", services_[i].model);
      get("effort", services_[i].effort);
      if (x.contains("pictures") && x["pictures"].is_boolean()) services_[i].pictures = x["pictures"].get<bool>();
    }
}

// What the person answered in another window counts here too: one answer for each AI app is enough.
void AiScreen::shareAnswers() {
  std::error_code ec;
  const auto at = fs::last_write_time(settingsFile(), ec);
  if (ec || at == settingsAt_) return;
  std::ifstream f(settingsFile());
  std::stringstream ss;
  ss << f.rdbuf();
  const auto j = ai::json::parse(ss.str(), nullptr, false);
  if (!j.is_object()) return;   // being written this moment
  settingsAt_ = at;
  if (j.contains("apps")) desk_.gate().reload(j["apps"].dump());
  if (j.contains("full") && j["full"].is_boolean()) desk_.gate().setFull(j["full"].get<bool>());
  if (j.contains("offered") && j["offered"].is_boolean()) offered_ = j["offered"].get<bool>();
  if (j.contains("quiet_offered") && j["quiet_offered"].is_boolean()) quietOffered_ = j["quiet_offered"].get<bool>();
}

void AiScreen::saveSettings() {
  shareAnswers();
  ai::json j{{"on", on_}, {"offered", offered_}, {"quiet_offered", quietOffered_}, {"full", desk_.gate().full()}, {"apps", ai::json::parse(desk_.gate().save())}};
  j["service"] = which_;
  j["services"] = ai::json::array();  // never the keys: those are in the system's own store
  for (auto& s : services_) j["services"].push_back({{"address", s.address}, {"model", s.model}, {"effort", s.effort}, {"pictures", s.pictures}});
  {
    std::ofstream f(settingsFile(), std::ios::trunc);
    f << j.dump(1) << "\n";
  }
  std::error_code ec;
  settingsAt_ = fs::last_write_time(settingsFile(), ec);
}

// ---- every turn ------------------------------------------------------------------------------

void AiScreen::pump() {
  double now = glfwGetTime();
  if (glfwGetWindowAttrib(app_.window_, GLFW_FOCUSED)) lastUsed_ = now;
  desk_.setWindow(app_.title(), now - lastUsed_);
  if (now - sharedAt_ > 1) sharedAt_ = now, shareAnswers();
  chat_.pump();
  desk_.pump(now);
  app_.sculptFollow();
  if (!screenWanted_.empty() && busy().empty()) {
    const std::string to = std::exchange(screenWanted_, {});
    if (to == "sketch") app_.openSketch();
    else app_.changeScreen(to == "2d" ? Persona::Draft : to == "bim" ? Persona::Bim : to == "structural" ? Persona::Structural : Persona::Model);
  }
  // What AI apps did also shows in the command log, with their name.
  auto& a = desk_.activity();
  std::uint64_t total = desk_.activityCount();
  for (std::size_t i = a.size() - std::min<std::size_t>(a.size(), std::size_t(total - loggedTotal_)); i < a.size(); ++i)
    if (!a[i].what.starts_with("read ") && !a[i].what.starts_with("looked ")) app_.print(ai::plainText(a[i].who + " " + a[i].what, 180));
  loggedTotal_ = total;
}

std::string AiScreen::busy() const {
  if (app_.visiting_) return {};   // the person's own file was free, or this would not have begun
  if (app_.sculpting() && (app_.sculpt_->stroke.on || app_.sculpt_->gizmoHandle >= 0)) return "a brush stroke";   // over in a moment
  if (app_.persona_ == Persona::Draft) {
    const auto& k = app_.draft_->current();
    return k.session.busy() && k.session.command() ? "the " + k.session.command()->name + " command" : std::string();
  }
  if (app_.session_.status() == CommandSession::Status::Collecting && app_.session_.command()) return "the " + app_.session_.command()->name + " command";
  if (app_.gumball_.active >= 0 || app_.gumball_.typedOpen || app_.cpDrag_.active || app_.windowSelecting_) return "dragging something";
  return {};
}

ai::json AiScreen::sketch(const std::string& op, const ai::json& args) {
  std::string answer;
  if (!app_.sketchPage().ask(op, args.dump(-1, ' ', false, ai::json::error_handler_t::replace), answer)) throw ai::ToolError("Sketch: " + answer);
  auto j = ai::json::parse(answer, nullptr, false);
  if (!j.is_object() || !j.contains("ok")) throw ai::ToolError("Sketch gave no usable answer");
  if (j["ok"] != true) throw ai::ToolError("Sketch: " + ai::plainText(j.value("error", "it failed"), 400));
  return j.contains("result") ? j["result"] : ai::json();
}

// ---- what the tools act on ----------------------------------------------------------------------

Document& AiScreen::doc() { return app_.doc_; }
// The BIM screen's Lapin, only while it holds the very model of the file worked on.
ai::Host::BimScreen AiScreen::bimScreen() {
  if (!app_.bim_ || !app_.lapin_ || !app_.lapin_->running() || app_.bimProject_ != app_.project_ || app_.bimLoaded_ != app_.doc_.bimModel()) return {};
  return {app_.bim_.get(), app_.lapin_->enginePort()};
}
void AiScreen::bimRefresh() { app_.bimPull(); }
void AiScreen::bimTaken() { app_.bimLoaded_ = app_.doc_.bimModel(); }
graph::Graph& AiScreen::graph() { return app_.graph_; }
std::string AiScreen::filePath() const { return app_.currentPath_; }
std::uint64_t AiScreen::fileKey() const { return app_.project_; }
std::vector<ai::Host::OpenFile> AiScreen::files() const {
  std::vector<OpenFile> out;
  const std::uint64_t shown = app_.shownProject();
  for (auto key : app_.draft_->drawings())
    if (const Drawing* k = app_.draft_->find(key)) out.push_back({key, k->name, k->path, key == shown});
  return out;
}
void AiScreen::withFile(std::uint64_t key, const std::function<void()>& f) { app_.withProject(key, f); }
bool AiScreen::unsaved() const { return app_.projectDirty(app_.project_); }
Plane AiScreen::activePlane() const { return app_.views_[std::size_t(app_.activeView_)].cam.cplane(); }

ai::json AiScreen::screen() const {
  ai::json j;
  if (app_.visiting_) return {{"screen", "the person is looking at another file"}};
  j["screen"] = app_.sketchOn_ ? "Sketch" : app_.persona_ == Persona::Draft ? "2D" : personaName(app_.persona_);
  if (app_.persona_ == Persona::Bim && app_.lapin_ && app_.lapin_->installed() && !(app_.lapin_->running() && app_.bim_))
    j["bim_screen"] = app_.lapin_->trouble().empty() ? "still opening" : ai::plainText(app_.lapin_->trouble(), 200);
  if (app_.persona_ != Persona::Draft) j["active_view"] = app_.views_[std::size_t(app_.activeView_)].title;
  if (app_.persona_ == Persona::Structural && app_.steel_) {
    const App::SteelUi& ui = *app_.steel_;
    if (ui.open >= 0) {
      const steel::Project pr = steel::project(app_.doc_);
      if (const steel::DrawingRecord* r = steel::findDrawing(pr, ui.open))
        j["drawing_open"] = ai::plainText(r->mark, 40) + " " + ai::plainText(r->name, 60) + " (" +
                            (r->type == 'W' ? "single part" : r->type == 'A' ? "assembly" : r->type == 'J' ? "connection" : "general arrangement") +
                            "), " + ai::plainText(steel::drawingState(app_.doc_, *r), 40);
    }
    if (ui.dialog.open)
      if (const steel::ComponentDef* c = steel::componentByNumber(ui.dialog.number)) j["joint_dialog_open"] = std::to_string(c->number) + " " + c->name;
    static const char* const kLevels[] = {"components", "objects in components", "assemblies", "objects in assemblies"};
    j["a_click_picks"] = kLevels[std::size_t(ui.pick.level)];
  }
  if (auto b = busy(); !b.empty()) j["person_is_in_the_middle_of"] = b;
  if (app_.sculpting()) {
    const auto& s = *app_.sculpt_;
    j["sculpting"] = {{"object", "#" + std::to_string(s.work->id())}, {"triangles", s.session->triangles()},
                      {"note", "the person has brushes on this mesh. Scripts may change it, or anything else, meanwhile"}};
    if (s.session->levels() > 1) j["sculpting"]["level"] = std::to_string(s.session->level()) + " of " + std::to_string(s.session->levels());
  }
  return j;
}

std::string AiScreen::viewCommand(const std::string& line) {
  if (app_.visiting_) throw ai::ToolError("the person is looking at another file, so its views stay as they are; see_view takes any view");
  std::string said;
  app_.printTo_ = &said;
  bool known = false;
  try {
    known = app_.displayModeCommand(line) || app_.viewCommand(line);
  } catch (...) {
    app_.printTo_ = nullptr;
    throw;
  }
  app_.printTo_ = nullptr;
  if (!known) throw ai::ToolError("this command does not work from here");
  return said;
}

std::vector<std::uint8_t> AiScreen::picture(const ai::PictureRequest& q) {
  if (q.view == "active" && app_.persona_ == Persona::Draft) {
    ai::PictureRequest d = q;
    d.view = "draft";
    return ai::flatPicture(*this, d);
  }
  // A structural drawing fills the screen: "active" is that drawing, not the model behind it.
  if (q.view == "active" && !app_.visiting_ && app_.persona_ == Persona::Structural && app_.steel_ && app_.steel_->open >= 0 &&
      steel::findDrawing(steel::project(app_.doc_), app_.steel_->open))
    return ai::steelPicture(app_.doc_, "drawing:" + std::to_string(app_.steel_->open), std::max(q.width, 1200));
  const auto& active = app_.views_[std::size_t(app_.activeView_)];
  render::Camera cam;
  render::DisplayOptions o;
  const bool own = q.view == "active" && !app_.visiting_;   // what the person sees now
  if (own) {
    cam = active.cam;
    o = active.opt;
  } else {
    std::string n = q.view == "active" ? "perspective" : q.view;
    n[0] = char(std::toupper((unsigned char)n[0]));
    cam.setView(render::viewFromName(n));
    cam.yawDeg += q.turn;
  }
  if (!own || q.style != "shaded") {
    o.shaded = q.style != "wireframe";
    o.xray = q.style == "xray";
    o.rendered = q.style == "rendered";
  }
  o.showHidden = false;
  o.showSelection = own;  // the highlight would look like a material
  if (!own || !q.ids.empty()) {
    BBox b;
    if (q.ids.empty()) b = app_.doc_.boundingBox();
    else
      for (auto id : q.ids)
        if (auto x = app_.doc_.get(id)) b.add(geom::boundingBox(x->shape));
    if (b.valid()) cam.zoomExtents(b, double(q.width) / q.height);
  }
  auto take = [&](render::ViewportRenderer& eye) {
    eye.resize(std::uint32_t(q.width), std::uint32_t(q.height));
    eye.render(app_.doc_, cam, o);
    auto px = eye.readPixels();
    std::vector<std::pair<std::array<double, 2>, std::string>> labels;
    for (const auto& [at, text] : q.labels) {
      double x, y;
      if (cam.project(at, std::uint32_t(q.width), std::uint32_t(q.height), x, y)) labels.push_back({{x, y}, text});
    }
    ai::writeLabels(px, q.width, q.height, labels);
    return render::encodePng(px, q.width, q.height);
  };
  std::vector<std::uint8_t> png;
  if (app_.visiting_) {
    // With buffers of its own: the person's model stays ready to be drawn.
    render::SceneCache cache(app_.gpu_, &app_.cache_);
    render::ViewportRenderer eye(app_.gpu_, cache);
    png = take(eye);
  } else {
    if (!eye_) eye_ = std::make_unique<render::ViewportRenderer>(app_.gpu_, app_.cache_);
    png = take(*eye_);
  }
  if (png.empty()) throw ai::ToolError("The picture could not be made");
  return png;
}

void AiScreen::graphChanged() { if (!app_.visiting_) app_.showNodes_ = !app_.graph_.nodes().empty(); }

void AiScreen::zoomTo(const std::vector<ObjectId>& ids) {
  if (app_.visiting_) return;
  auto& v = app_.views_[std::size_t(app_.activeView_)];
  if (v.locked) return;
  BBox b;
  for (auto id : ids)
    if (auto x = app_.doc_.get(id)) b.add(geom::boundingBox(x->shape));
  if (!b.valid()) return;
  app_.saveView(v);
  v.cam.zoomExtents(b, v.size.y > 1 ? double(v.size.x) / v.size.y : 1.5);
}

// Opens in a tab of its own, so nothing of the person's is lost.
void AiScreen::open(const std::string& path) {
  if (app_.leaveProject_) app_.leaveProject_();   // it comes up on the screen, beside the person's own file
  if (const std::string b = busy(); !b.empty()) throw ai::ToolError("The person is in the middle of " + b + ", and an opened file comes up on the screen. Try again when they have finished, or use open_slot");
  for (auto key : app_.draft_->drawings()) {
    Drawing* k = app_.draft_->find(key);
    if (!k || k->path.empty() || !draft::sameName(k->path, path)) continue;
    app_.draft_->select(key);
    if (app_.persona_ != Persona::Draft) app_.switchProject(key);
    app_.joinSides(onefile::Side::Drawing);
    return;
  }
  if (!app_.openProject(path, false)) throw ai::ToolError(app_.log_.empty() ? "The file could not be opened" : app_.log_.back());
}

onefile::Links* AiScreen::links() { return &app_.links_; }
draft::MemDb* AiScreen::drawing() {
  Drawing* k = app_.draft_->find(app_.project_);
  return k ? &k->db : nullptr;
}
draft::Session* AiScreen::drafting() {
  Drawing* k = app_.draft_->find(app_.project_);
  return k ? &k->session : nullptr;
}
void AiScreen::prepare() {
  empty_ = app_.doc_.objectCount() == 0;
  if (!app_.visiting_) app_.sculptKeep();   // a mesh being sculpted is seen, and changed, as it is now
  if (!busy().empty()) return;   // matching the two sides would end what the person is doing
  const bool two = app_.persona_ == Persona::Draft;
  auto now = [&] {
    auto* m = drawing();
    return std::array<std::uint64_t, 3>{two ? app_.draft_->current().key : app_.project_, app_.doc_.contentCounter(), m ? m->change() : 0};
  };
  if (joined_ == now()) return;
  app_.joinSides(two ? onefile::Side::Drawing : onefile::Side::Model);
  joined_ = now();
}
void AiScreen::exportDrawing(const std::string& path) {
  Drawing* k = app_.draft_->find(app_.project_);
  if (!k) throw ai::ToolError("There is no 2D drawing open");
  const std::string said = ai::exportDrawingFile(k->db, path, filePath(), k->source);
  if (!said.empty()) app_.print(said);
}
void AiScreen::takenBack(bool wasUnsaved) {
  Drawing* k = app_.draft_->find(app_.project_);
  if (!k) return;
  if (!wasUnsaved) k->saved = k->db.change(), app_.markSaved();
  if (joined_[0] == app_.project_) joined_ = {app_.project_, app_.doc_.contentCounter(), k->db.change()};
}
void AiScreen::drawingChanged() {
  if (auto* m = drawing()) joined_ = {app_.project_, app_.doc_.contentCounter(), m->change()};   // the script has matched them
  if (app_.persona_ == Persona::Draft) app_.showFromAbove();
  if (empty_ && app_.doc_.objectCount()) {   // show the first things made
    empty_ = false;
    if (!app_.visiting_) app_.zoomExtentsAll();
    if (Drawing* k = app_.draft_->find(app_.project_)) k->view().fit = true;   // also when the 2D screen comes up later
  }
}

void AiScreen::import(const std::string& path) {
  Transaction tx(app_.doc_, std::string(ai::kUndoMark) + "import " + text(fs::path(std::u8string(path.begin(), path.end())).filename()));
  io::importFile(app_.doc_, path);
  if (!app_.visiting_) app_.zoomExtentsAll();
}

void AiScreen::save(const std::string& path) {
  if (app_.changedOnDisk(path)) throw ai::ToolError(path + " was changed by another program or window since it was opened here, so it was not saved over. Save under another name, or open it again");
  if (!app_.writeProject(path)) throw ai::ToolError(app_.log_.empty() ? "The file could not be saved" : app_.log_.back());
}

// ---- questions ------------------------------------------------------------------------------------

void AiScreen::draw() {
  questions();
  if (setup_) setupWindow();
  else offer();
}

void AiScreen::questions() {
  auto& g = desk_.gate();
  const double now = glfwGetTime();
  if (g.questions().empty()) {
    asking_ = 0;
    return;
  }
  if (asking_ != g.questions().front().id) {
    // Not under a finger or button that is already down.
    if (ImGui::IsAnyMouseDown()) return;
    asking_ = g.questions().front().id;
    askedAt_ = now;
    remember_ = true;
    if (!glfwGetWindowAttrib(app_.window_, GLFW_FOCUSED)) glfwRequestWindowAttention(app_.window_);
  }
  const Question q = g.questions().front();
  const float k = ImGui::GetFontSize() / 13.0f;
  ImGui::OpenPopup("AI###ai-question");
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({470 * k, 0});
  if (!ImGui::BeginPopupModal("AI###ai-question", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
                                                               ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize))
    return;
  // A moment before the buttons work, so a click meant for the model is not an answer.
  const bool ready = now - askedAt_ > 0.8;
  const std::string who = q.caller.panel ? "The AI panel" : Gate::title(q.caller);
  bool over = false;
  if (q.kind == Question::Connect) {
    ImGui::TextWrapped("%s wants to use " AK_APP_NAME ".", who.c_str());
    ImGui::Spacing();
    ImGui::TextWrapped("It could look at the drawing and model that are open, and change them if you allow that, by running small scripts inside " AK_APP_NAME ". "
                       "You can undo each script as one step. A script cannot reach the internet or your files: " AK_APP_NAME " still asks you before "
                       "any file is saved, exported or opened.");
    ImGui::Spacing();
    if (!q.caller.program.empty()) grey("Program: " + ai::plainText(q.caller.program, 300));
    ImGui::Spacing();
    ImGui::Checkbox("Remember this", &remember_);
    ImGui::Spacing();
    auto answer = [&](Access a) {
      g.answerConnect(q.id, a, remember_, now);
      saveSettings();
      over = true;
    };
    if (press("Look and change", ready)) answer(Access::Change);
    ImGui::SameLine();
    if (press("Only look", ready)) answer(Access::Look);
    ImGui::SameLine();
    if (press("Don't allow", ready)) answer(Access::None);
  } else {
    const auto& f = q.file;
    std::string what = f.replacesModel ? "open this file in a tab of its own" : !f.write ? "read this file" : f.folder ? "write files into this folder"
                       : f.exists ? "save over this file"
                       : f.also.empty() ? "write a new file" : "write " + std::to_string(f.also.size() + 1) + " new files";
    ImGui::TextWrapped("%s wants to %s:", who.c_str(), what.c_str());
    ImGui::Spacing();
    if (f.also.empty()) ImGui::TextWrapped("%s", ai::plainText(f.path, 600).c_str());
    else if (ImGui::BeginChild("files", {0, std::min(10.0f, float(f.also.size() + 1)) * ImGui::GetTextLineHeightWithSpacing() * 1.4f}, ImGuiChildFlags_Borders)) {
      ImGui::TextWrapped("%s", ai::plainText(f.path, 600).c_str());
      for (auto& p : f.also) ImGui::TextWrapped("%s", ai::plainText(p, 600).c_str());
    }
    if (!f.also.empty()) ImGui::EndChild();
    ImGui::Spacing();
    if (f.write && f.exists)
      ImGui::TextColored({1, 0.7f, 0.3f, 1}, "%s", f.folder ? "Files there with the same names would be replaced." : "What is in that file now would be replaced.");
    if (!f.line.empty()) grey("Command: " + ai::plainText(f.line, 300));
    ImGui::Spacing();
    if (press(f.write && f.folder ? "Write the files" : f.write && f.exists ? "Save over it" : f.write ? (f.also.empty() ? "Write the file" : "Write the files") : "Allow", ready))
      g.answerFile(q.id, true, now), over = true;
    ImGui::SameLine();
    if (press("Don't allow", ready)) g.answerFile(q.id, false, now), over = true;
  }
  if (over) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// ---- the AI tab -------------------------------------------------------------------------------------

void AiScreen::tab() {
  if (!ImGui::BeginTabBar("ai-tabs")) return;
  auto page = [&](const char* name, int i, auto draw) {
    if (ImGui::BeginTabItem(name, nullptr, openTab_ == i ? ImGuiTabItemFlags_SetSelected : 0)) {
      draw();
      ImGui::EndTabItem();
    }
  };
  int wanted = openTab_;
  page("Ask", 0, [&] { conversation(); });
  page("Settings", 1, [&] { serviceSettings(); });
  page("Other apps", 2, [&] { outsideApps(); });
  if (openTab_ == wanted) openTab_ = -1;
  ImGui::EndTabBar();
}

void AiScreen::useService(int i) {
  which_ = i;
  chat_.service = services_[std::size_t(i)];
  hasKey_ = ai::hasSecret(chat_.service.keyName());
}

void App::askAssistant(const std::string& words) {
  if (!ai_) return;
  ai_->fill(words);
  rightBar_ = true, showSideTab_ = 6;
}

void AiScreen::fill(const std::string& words) {
  words_ = words;
  openTab_ = 0;
  wordsWanted_ = true;
}

namespace {

// Three things to ask for, by the screen: a click puts one in the box, it does not send it.
std::vector<const char*> starters(bool sketch, Persona persona) {
  if (sketch) return {"Turn this sketch into exact 2D lines", "What is in this sketch?", "Draw a table 2 m wide, seen from the front"};
  switch (persona) {
    case Persona::Structural:
      return {"Make a 5-bay shed, 20 by 30 m, 6 m to the eaves", "Connect all open beam ends", "What needs checking in this model?"};
    case Persona::Draft: return {"Draw a 3 by 4 m room with a door", "Check this drawing for gaps and doubled lines", "Dimension what is selected"};
    case Persona::Bim: return {"Add a room 4 by 5 m with a door and a window", "List the doors and windows with their sizes", "Make a plan sheet of the ground floor"};
    default: return {"Make a shelf 900 wide with four 8 mm holes", "What is in this model?", "Round the edges of what is selected by 3 mm"};
  }
}

}  // namespace

void AiScreen::conversation() {
  const float k = ImGui::GetFontSize() / 13.0f;
  const bool ready = which_ == 0 ? hasKey_ : !chat_.service.model.empty();
  if (!ready && chat_.lines().empty()) {
    ImGui::TextWrapped("Ask for things in your own words, like \"drill four 8 mm holes in this shelf\". The AI works with " AK_APP_NAME "'s own commands, "
                       "and each change is one undo.");
    ImGui::Spacing();
    ImGui::TextWrapped("To use the Claude or ChatGPT app you already have, no key is needed.");
    if (ImGui::Button("Connect Claude, ChatGPT...")) openSetup();
    ImGui::Spacing();
    ImGui::TextWrapped("%s", which_ == 0 ? "To ask here, the panel needs a key for Claude, or a model that runs on this computer." : "To ask here, choose a model first.");
    if (ImGui::Button("Set up asking here")) openTab_ = 1;
    return;
  }
  const float inputH = 62 * k;
  const float below = inputH + ImGui::GetFrameHeightWithSpacing() * 3;   // room for what is picked, on two lines
  if (ImGui::BeginChild("talk", {0, std::max(80.f, ImGui::GetContentRegionAvail().y - below)})) {
    if (chat_.lines().empty()) {
      grey("For example:");
      for (const char* s : starters(app_.sketchOn_, app_.persona_)) {
        ImGui::PushID(s);
        ImGui::PushTextWrapPos(0);
        if (ImGui::Selectable("##starter", false, ImGuiSelectableFlags_AllowOverlap, {0, ImGui::CalcTextSize(s, nullptr, false, ImGui::GetContentRegionAvail().x).y}))
          fill(s);
        ImGui::SameLine(0, 0);
        ImGui::TextUnformatted(s);
        ImGui::PopTextWrapPos();
        ImGui::PopID();
        ImGui::Spacing();
      }
    }
    int n = 0;
    std::size_t lastDid = chat_.lines().size();
    for (std::size_t i = 0; i < chat_.lines().size(); ++i)
      if (chat_.lines()[i].who == ai::Chat::Line::Did) lastDid = i;
    for (auto& l : chat_.lines()) {
      const std::size_t at = std::size_t(n);
      ImGui::PushID(n++);
      ImVec4 c = l.who == ai::Chat::Line::Person    ? ImVec4{0.95f, 0.68f, 0.35f, 1}
                 : l.who == ai::Chat::Line::Did     ? ImVec4{0.55f, 0.75f, 0.60f, 1}
                 : l.who == ai::Chat::Line::Problem ? ImVec4{1, 0.6f, 0.45f, 1}
                                                    : ImGui::GetStyleColorVec4(ImGuiCol_Text);
      ImGui::PushStyleColor(ImGuiCol_Text, c);
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(l.text.c_str());
      ImGui::PopTextWrapPos();
      ImGui::PopStyleColor();
      // A click on what was done picks what it made or changed and brings it to the screen.
      if (!l.touched.empty()) {
        if (ImGui::IsItemHovered()) {
          ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
          ImGui::SetTooltip("Show what this made or changed");
        }
        if (ImGui::IsItemClicked()) showTouched(l.touched);
      }
      if (ImGui::BeginPopupContextItem("line")) {
        if (ImGui::MenuItem("Copy")) ImGui::SetClipboardText(l.text.c_str());
        ImGui::EndPopup();
      }
      if (at == lastDid && !chat_.working() && app_.doc_.undoLabel().rfind(ai::kUndoMark, 0) == 0 && ImGui::SmallButton("Undo this"))
        app_.runCommandLine("Undo");
      ImGui::Spacing();
      ImGui::PopID();
    }
    if (chat_.working()) grey(chat_.doing());
    if (seen_ != chat_.changes()) {
      seen_ = chat_.changes();
      ImGui::SetScrollHereY(1.0f);
    }
  }
  ImGui::EndChild();
  // What "this" means, in words; the x unpicks it.
  auto& sel = app_.doc_.selection();
  std::uint64_t hash = sel.size();
  for (ObjectId id : sel) hash = hash * 1099511628211ull + std::uint64_t(id);
  if (hash != pickedHash_ || pickedAt_ != app_.doc_.contentCounter()) {
    pickedHash_ = hash, pickedAt_ = app_.doc_.contentCounter();
    picked_ = sel.size() <= 2000 ? ai::steelWords(app_.doc_, {sel.begin(), sel.end()}) : std::string();
    if (picked_.empty() && !sel.empty()) picked_ = std::to_string(sel.size()) + (sel.size() == 1 ? " object" : " objects");
  }
  if (sel.empty()) grey("Nothing selected");
  else {
    if (ImGui::SmallButton("x")) app_.doc_.selectOnly({});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Unpick");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushTextWrapPos(0);
    // Two lines at the most: the rest shows on hover.
    std::string said = "\"this\" is " + picked_;
    const float room = ImGui::GetContentRegionAvail().x * 1.8f;
    if (ImGui::CalcTextSize(said.c_str()).x > room) {
      while (said.size() > 8 && ImGui::CalcTextSize((said + "...").c_str()).x > room) said.pop_back();
      while (!said.empty() && (static_cast<unsigned char>(said.back()) & 0xC0) == 0x80) said.pop_back();
      if (!said.empty() && static_cast<unsigned char>(said.back()) >= 0xC0) said.pop_back();
      said += "...";
    }
    ImGui::TextUnformatted(said.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", picked_.c_str());
  }
  if (wordsWanted_) ImGui::SetKeyboardFocusHere(), wordsWanted_ = false, caretToEnd_ = true;
  // Words put into the box are gone on with at their end.
  auto toEnd = [](ImGuiInputTextCallbackData* d) {
    bool& wanted = *static_cast<bool*>(d->UserData);
    if (wanted) d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen, wanted = false;
    return 0;
  };
  bool send = ImGui::InputTextMultiline("##words", &words_, {-1, inputH},
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine | ImGuiInputTextFlags_WordWrap |
                                            ImGuiInputTextFlags_CallbackAlways,
                                        toEnd, &caretToEnd_);
  if (chat_.working()) {
    if (ImGui::Button("Stop")) chat_.stop();
  } else {
    send |= ImGui::Button("Send");
    if (chat_.canRetry()) {
      ImGui::SameLine();
      if (ImGui::Button("Try again")) chat_.retry();
    }
    if (!chat_.lines().empty()) {
      ImGui::SameLine();
      if (ImGui::Button("New chat")) chat_.clear();
    }
    if (send) {
      while (!words_.empty() && std::isspace((unsigned char)words_.back())) words_.pop_back();
      if (!words_.empty()) {
        chat_.say(words_);
        words_.clear();
      }
      ImGui::SetKeyboardFocusHere(-1);
    }
  }
}

void AiScreen::showTouched(const std::string& touched) {
  // "#3-9 #12": ids of 3D objects; 2D ids start with d and are left alone.
  std::vector<ObjectId> ids;
  std::istringstream in(touched);
  for (std::string part; in >> part;) {
    if (part.size() < 2 || part[0] != '#') continue;
    char* end = nullptr;
    const unsigned long long from = std::strtoull(part.c_str() + 1, &end, 10);
    unsigned long long to = from;
    if (end && *end == '-') to = std::strtoull(end + 1, nullptr, 10);
    for (unsigned long long id = from; id && id <= to && ids.size() < 20000; ++id)
      if (app_.doc_.get(ObjectId(id))) ids.push_back(ObjectId(id));
  }
  if (ids.empty()) {
    app_.print("Those objects are no longer there.");
    return;
  }
  app_.doc_.selectOnly({ids.begin(), ids.end()});
  app_.runCommandLine("Zoom Selected");
}

void AiScreen::serviceSettings() {
  const float k = ImGui::GetFontSize() / 13.0f;
  if (!ai::httpAvailable()) return grey("This build of " AK_APP_NAME " has no network support, so only other AI apps can work with it.");
  ImGui::BeginDisabled(chat_.working());
  const char* names[] = {"Claude, with my own key", "A model on this computer", "Another service"};
  ImGui::SetNextItemWidth(-1);
  if (ImGui::Combo("##service", &which_, names, 3)) {
    ai::wipe(newKey_);
    useService(which_);
    saveSettings();
  }
  ai::Service& s = services_[std::size_t(which_)];
  bool changed = false;
  if (which_ > 0) {
    ImGui::TextUnformatted("Address");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##address", &s.address);
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    if (which_ == 1) {
      if (ImGui::SmallButton("Ollama")) s.address = "http://localhost:11434/v1", changed = true;
      ImGui::SameLine();
      if (ImGui::SmallButton("LM Studio")) s.address = "http://localhost:1234/v1", changed = true;
    }
  }
  if (which_ != 1) {
    ImGui::TextUnformatted("Key");
    if (hasKey_) {
      grey(ai::secretStoreLasts() ? "Kept in Windows Credential Manager on this computer." : "Kept until " AK_APP_NAME " closes.");
      if (ImGui::Button("Remove the key")) ai::forgetSecret(chat_.service.keyName()), hasKey_ = false;
    } else {
      ImGui::SetNextItemWidth(-60 * k);
      ImGui::InputText("##key", &newKey_, ImGuiInputTextFlags_Password);
      ImGui::SameLine();
      if (ImGui::Button("Keep") && !newKey_.empty()) {
        while (!newKey_.empty() && std::isspace((unsigned char)newKey_.back())) newKey_.pop_back();
        while (!newKey_.empty() && std::isspace((unsigned char)newKey_.front())) newKey_.erase(newKey_.begin());
        if (!ai::saveSecret(chat_.service.keyName(), newKey_)) app_.print("The key could not be kept.");
        ai::wipe(newKey_);
        hasKey_ = ai::hasSecret(chat_.service.keyName());
        if (hasKey_) chat_.askModels();
      }
      if (which_ == 0) grey("You make a key in the Claude Console, a separate account from the Claude app. Anthropic bills its use there.");
    }
  }
  ImGui::TextUnformatted("Model");
  ImGui::SetNextItemWidth(-60 * k);
  ImGui::InputText("##model", &s.model);
  changed |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SameLine();
  if (ImGui::Button("List")) {
    services_[std::size_t(which_)] = s;
    useService(which_);
    chat_.askModels();
    ImGui::OpenPopup("models");
  }
  if (ImGui::BeginPopup("models")) {
    if (chat_.askingModels()) ImGui::TextUnformatted("Asking...");
    else if (chat_.models().empty()) ImGui::TextUnformatted(chat_.modelsProblem().empty() ? "None" : "No list");
    for (auto& m : chat_.models())
      if (ImGui::MenuItem(m.c_str(), nullptr, m == s.model)) s.model = m, changed = true;
    ImGui::EndPopup();
  }
  if (!chat_.modelsProblem().empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, {1, 0.6f, 0.45f, 1});
    ImGui::TextWrapped("%s", chat_.modelsProblem().c_str());
    ImGui::PopStyleColor();
  }
  if (which_ == 0) {
    const char* levels[] = {"low", "medium", "high", "xhigh", "max"};
    const char* shown[] = {"Low: quickest", "Medium", "High", "Very high", "Highest: slowest, costs most"};
    int e = 1;
    for (int i = 0; i < 5; ++i)
      if (s.effort == levels[i]) e = i;
    ImGui::TextUnformatted("Effort");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##effort", &e, shown, 5)) s.effort = levels[e], changed = true;
  } else {
    changed |= ImGui::Checkbox("This model can look at pictures", &s.pictures);
    grey("The model has to be able to use tools.");
  }
  ImGui::EndDisabled();
  ImGui::Spacing();
  if (which_ == 1 && ai::isThisComputer(s.address)) grey("What you write and what the AI reads from your model stay on this computer.");
  else
    grey("What you write, and what the AI reads from your model (names, sizes, pictures), is sent to " + std::string(which_ == 0 ? "Anthropic." : ai::plainText(s.address, 120)) +
         (which_ == 0 ? " If a safety check stops a request, Anthropic may answer it with another Claude model." : ""));
  if (changed) {
    useService(which_);
    saveSettings();
  }
}

void AiScreen::outsideApps() {
  auto& g = desk_.gate();
  bool on = on_;
  if (ImGui::Checkbox("Let AI apps connect", &on)) {
    listen(on);
    saveSettings();
  }
  bool full = g.full();
  if (ImGui::Checkbox("Full access without asking", &full)) {
    shareAnswers();   // or another window's older choice would come back over this one
    g.setFull(full);
    saveSettings();
  }
  grey(full ? "AI can change your work, and open, save over and export files. Turn this off to be asked." : AK_APP_NAME " asks before an AI app connects or uses a file.");
  if (!desk_.running()) {
    grey(on_ ? "Not listening: " + desk_.error() : "Off. No AI app can see or change your model.");
  } else {
    auto c = desk_.connected();
    std::string names;
    for (auto& x : c) names += (names.empty() ? "" : ", ") + x;
    grey(!c.empty() ? "Connected: " + names : g.full() ? "Ready." : "Ready. " AK_APP_NAME " asks you the first time an app connects.");
  }
  if (ImGui::Button("Connect Claude, ChatGPT...")) openSetup();
  if (!g.remembered().empty()) {
    ImGui::Spacing();
    ImGui::TextUnformatted("Apps you answered for");
    for (std::size_t i = 0; i < g.remembered().size(); ++i) {
      const auto& r = g.remembered()[i];
      ImGui::PushID(int(i));
      ImGui::BulletText("%s: %s", r.name.c_str(), r.access == Access::Change ? "look and change" : r.access == Access::Look ? "only look" : "not allowed");
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r.program.c_str());
      ImGui::SameLine();
      bool gone = ImGui::SmallButton("Ask again");
      ImGui::PopID();
      if (gone) {
        g.forget(i);
        saveSettings();
        break;
      }
    }
  }
  if (!desk_.activity().empty()) {
    ImGui::Spacing();
    ImGui::TextUnformatted("What AI did");
    const auto& a = desk_.activity();
    for (std::size_t i = a.size(), n = 0; i-- > 0 && n < 12; ++n) {
      std::string l = a[i].who + " " + a[i].what;
      if (a[i].failed) ImGui::PushStyleColor(ImGuiCol_Text, {1, 0.65f, 0.4f, 1});
      ImGui::TextWrapped("%s", l.c_str());
      if (a[i].failed) ImGui::PopStyleColor();
    }
  }
}

}  // namespace ak::app
