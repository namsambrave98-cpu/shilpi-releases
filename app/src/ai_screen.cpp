#include "ai_screen.hpp"

#include "app.hpp"
#include "settings.hpp"

#include <akriti/ai/link.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/render/offscreen.hpp>

#include <GLFW/glfw3.h>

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

AiScreen::AiScreen(App& app) : app_(app), desk_(*this) {
  desk_.busy = [this] { return busy(); };
  desk_.wake = [] { glfwPostEmptyEvent(); };
  loadSettings();
  if (on_) listen(true);
}

AiScreen::~AiScreen() { desk_.stop(); }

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
  if (j.contains("on") && j["on"].is_boolean()) on_ = j["on"].get<bool>();
  if (j.contains("apps")) desk_.gate().load(j["apps"].dump());
}

void AiScreen::saveSettings() const {
  ai::json j{{"on", on_}, {"apps", ai::json::parse(const_cast<AiScreen*>(this)->desk_.gate().save())}};
  std::ofstream f(settingsFile(), std::ios::trunc);
  f << j.dump(1) << "\n";
}

// ---- every turn ------------------------------------------------------------------------------

void AiScreen::pump() {
  double now = glfwGetTime();
  if (glfwGetWindowAttrib(app_.window_, GLFW_FOCUSED)) lastUsed_ = now;
  desk_.setWindow(app_.title(), now - lastUsed_);
  desk_.pump(now);
  // What AI apps did also shows in the command log, with their name.
  auto& a = desk_.activity();
  std::uint64_t total = desk_.activityCount();
  for (std::size_t i = a.size() - std::min<std::size_t>(a.size(), std::size_t(total - loggedTotal_)); i < a.size(); ++i)
    if (!a[i].what.starts_with("read ") && !a[i].what.starts_with("looked ")) app_.print(ai::plainText(a[i].who + " " + a[i].what, 180));
  loggedTotal_ = total;
}

std::string AiScreen::busy() const {
  if (app_.persona_ == Persona::Draft) return {};
  if (app_.session_.status() == CommandSession::Status::Collecting && app_.session_.command()) return "the " + app_.session_.command()->name + " command";
  if (app_.gumball_.active >= 0 || app_.gumball_.typedOpen || app_.cpDrag_.active || app_.windowSelecting_) return "dragging something";
  return {};
}

// ---- what the tools act on ----------------------------------------------------------------------

Document& AiScreen::doc() { return app_.doc_; }
graph::Graph& AiScreen::graph() { return app_.graph_; }
std::string AiScreen::filePath() const { return app_.currentPath_; }
bool AiScreen::unsaved() const { return app_.doc_.changeCounter() != app_.savedChange_; }
Plane AiScreen::activePlane() const { return app_.views_[std::size_t(app_.activeView_)].cam.cplane(); }

ai::json AiScreen::screen() const {
  ai::json j;
  j["persona"] = personaName(app_.persona_);
  if (app_.persona_ == Persona::Draft) j["about_persona"] = "The person is on the 2D drafting screen. These tools work on the 3D model, not on that drawing.";
  j["active_view"] = app_.views_[std::size_t(app_.activeView_)].title;
  ai::json v = ai::json::array();
  for (auto& x : app_.views_) v.push_back(x.title);
  j["views"] = v;
  j["person_is_in_the_middle_of"] = busy().empty() ? ai::json(nullptr) : ai::json(busy());
  return j;
}

std::string AiScreen::viewCommand(const std::string& line) {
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
  const auto& active = app_.views_[std::size_t(app_.activeView_)];
  render::Camera cam;
  render::DisplayOptions o;
  if (q.view == "active") {
    cam = active.cam;
    o = active.opt;
  } else {
    std::string n = q.view;
    n[0] = char(std::toupper((unsigned char)n[0]));
    cam.setView(render::viewFromName(n));
    cam.yawDeg += q.turn;
  }
  if (q.view != "active" || q.style != "shaded") {
    o.shaded = q.style != "wireframe";
    o.xray = q.style == "xray";
    o.rendered = q.style == "rendered";
  }
  o.showHidden = false;
  o.showSelection = q.view == "active";  // the highlight would look like a material
  if (q.view != "active" || !q.ids.empty()) {
    BBox b;
    if (q.ids.empty()) b = app_.doc_.boundingBox();
    else
      for (auto id : q.ids)
        if (auto x = app_.doc_.get(id)) b.add(geom::boundingBox(x->shape));
    if (b.valid()) cam.zoomExtents(b, double(q.width) / q.height);
  }
  if (!eye_) eye_ = std::make_unique<render::ViewportRenderer>(app_.gpu_, app_.cache_);
  eye_->resize(std::uint32_t(q.width), std::uint32_t(q.height));
  eye_->render(app_.doc_, cam, o);
  auto png = render::encodePng(eye_->readPixels(), q.width, q.height);
  if (png.empty()) throw ai::ToolError("The picture could not be made");
  return png;
}

void AiScreen::graphChanged() { app_.showNodes_ = !app_.graph_.nodes().empty(); }

void AiScreen::zoomTo(const std::vector<ObjectId>& ids) {
  auto& v = app_.views_[std::size_t(app_.activeView_)];
  if (v.locked) return;
  BBox b;
  for (auto id : ids)
    if (auto x = app_.doc_.get(id)) b.add(geom::boundingBox(x->shape));
  if (!b.valid()) return;
  app_.saveView(v);
  v.cam.zoomExtents(b, v.size.y > 1 ? double(v.size.x) / v.size.y : 1.5);
}

void AiScreen::open(const std::string& path) {
  app_.openFile(path);
  if (app_.currentPath_ != path) throw ai::ToolError(app_.log_.empty() ? "The file could not be opened" : app_.log_.back());
}

void AiScreen::import(const std::string& path) {
  Transaction tx(app_.doc_, std::string(ai::kUndoMark) + "import " + text(fs::path(std::u8string(path.begin(), path.end())).filename()));
  io::importFile(app_.doc_, path);
  app_.zoomExtentsAll();
}

void AiScreen::save(const std::string& path) {
  Host::save(path);
  app_.currentPath_ = path;
  app_.savedChange_ = app_.doc_.changeCounter();
}

// ---- questions ------------------------------------------------------------------------------------

void AiScreen::draw() {
  questions();
  if (setup_) setupWindow();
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
    ImGui::TextWrapped("%s wants to use Akriti.", who.c_str());
    ImGui::Spacing();
    ImGui::TextWrapped("It could look at the model that is open, and change it if you allow that. You can undo each change. "
                       "Akriti still asks you before any file is saved, exported or opened.");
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
    std::string what = f.replacesModel ? "open this file in place of your model" : !f.write ? "read this file" : f.exists ? "save over this file" : "write a new file";
    ImGui::TextWrapped("%s wants to %s:", who.c_str(), what.c_str());
    ImGui::Spacing();
    ImGui::TextWrapped("%s", ai::plainText(f.path, 600).c_str());
    ImGui::Spacing();
    if (f.replacesModel && unsaved())
      ImGui::TextColored({1, 0.7f, 0.3f, 1}, "Your model has changes that are not saved. They would be lost.");
    if (f.write && f.exists) ImGui::TextColored({1, 0.7f, 0.3f, 1}, "What is in that file now would be replaced.");
    if (!f.line.empty()) grey("Command: " + ai::plainText(f.line, 300));
    ImGui::Spacing();
    if (press(f.write && f.exists ? "Save over it" : f.write ? "Write the file" : "Allow", ready)) g.answerFile(q.id, true, now), over = true;
    ImGui::SameLine();
    if (press("Don't allow", ready)) g.answerFile(q.id, false, now), over = true;
  }
  if (over) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// ---- the AI tab -------------------------------------------------------------------------------------

void AiScreen::tab() { outsideApps(); }

void AiScreen::outsideApps() {
  auto& g = desk_.gate();
  bool on = on_;
  if (ImGui::Checkbox("Let AI apps connect", &on)) {
    listen(on);
    saveSettings();
  }
  if (!desk_.running()) {
    grey(on_ ? "Not listening: " + desk_.error() : "Off. No AI app can see or change your model.");
  } else {
    auto c = desk_.connected();
    std::string names;
    for (auto& x : c) names += (names.empty() ? "" : ", ") + x;
    grey(c.empty() ? "Ready. Akriti asks you the first time an app connects." : "Connected: " + names);
  }
  if (ImGui::Button("How to connect Claude...")) setup_ = true;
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

void AiScreen::setupWindow() {
  const float k = ImGui::GetFontSize() / 13.0f;
  ImGui::SetNextWindowSize({620 * k, 0}, ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Connect Claude to Akriti", &setup_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
#if defined(_WIN32)
    fs::path helper = programFolder() / "akriti-mcp.exe";
#else
    fs::path helper = programFolder() / "akriti-mcp";
#endif
    std::error_code ec;
    if (!fs::exists(helper, ec)) ImGui::TextWrapped("akriti-mcp is missing from Akriti's folder. Unpack the whole Akriti zip again.");
    std::string path = text(helper.lexically_normal());
    auto copyRow = [&](const char* id, const std::string& s, bool lines = false) {
      ImGui::PushID(id);
      std::string shown = s;
      ImGui::SetNextItemWidth(-70 * k);
      if (lines) ImGui::InputTextMultiline("##t", shown.data(), shown.size() + 1, {-70 * k, 96 * k}, ImGuiInputTextFlags_ReadOnly);
      else ImGui::InputText("##t", shown.data(), shown.size() + 1, ImGuiInputTextFlags_ReadOnly);
      ImGui::SameLine();
      if (ImGui::Button("Copy")) ImGui::SetClipboardText(s.c_str());
      ImGui::PopID();
    };
    ImGui::SeparatorText("Claude Desktop");
    fs::path pack = programFolder() / "Akriti for Claude.mcpb";
    if (fs::exists(pack, ec)) {
      ImGui::TextWrapped("1. Double-click \"Akriti for Claude.mcpb\" in Akriti's folder.\n2. Press Install in Claude.\n3. Ask Claude about your model. "
                         "Akriti asks you to allow it.");
      copyRow("pack", text(pack));
    } else {
      ImGui::TextWrapped("In Claude, open Settings, Developer, Edit Config, and add this. Then restart Claude.");
      copyRow("desk", ai::json{{"mcpServers", {{"akriti", {{"command", path}}}}}}.dump(2), true);
    }
    ImGui::SeparatorText("Claude Code");
    ImGui::TextWrapped("Run this once in a terminal:");
    copyRow("code", "claude mcp add --scope user akriti -- \"" + path + "\"");
    ImGui::SeparatorText("Another AI app");
    ImGui::TextWrapped("Add a local (stdio) MCP server with this program and no arguments:");
    copyRow("other", path);
    ImGui::Spacing();
    grey("The connection stays on this computer. What an app reads from your model goes to the AI service that app uses.");
  }
  ImGui::End();
}

}  // namespace ak::app
