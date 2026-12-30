// Connecting AI apps to Design Studio with one press: the window, and the offer the first time.
#include "ai_screen.hpp"

#include "app.hpp"
#include "file_dialog.hpp"
#include "settings.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdlib>

namespace ak::app {

namespace fs = std::filesystem;
using State = ai::AiApp::State;

namespace {

std::string text(const fs::path& p) {
  auto s = p.u8string();
  return {s.begin(), s.end()};
}

fs::path helper() {
#if defined(_WIN32)
  return programFolder() / AK_APP_SLUG "-mcp.exe";
#else
  return programFolder() / AK_APP_SLUG "-mcp";
#endif
}

void grey(const std::string& s) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", s.c_str());
  ImGui::PopStyleColor();
}

std::string names(const std::vector<std::string>& all) {
  std::string s;
  for (std::size_t i = 0; i < all.size(); ++i) s += (i == 0 ? "" : i + 1 == all.size() ? " and " : ", ") + all[i];
  return s;
}

}  // namespace

void AiScreen::openSetup() {
  setup_ = true;
  appsAt_ = -1e9;
  told_.clear();
}

void AiScreen::lookForApps() {
  apps_ = ai::aiApps(ai::Places::ofThisUser(), text(helper().lexically_normal()));
  appsAt_ = glfwGetTime();
}

void AiScreen::connect(const std::string& id) {
  std::string why;
  const auto app = std::find_if(apps_.begin(), apps_.end(), [&](auto& a) { return a.id == id; });
  if (app == apps_.end()) return;
  if (ai::connectApp(ai::Places::ofThisUser(), id, text(helper().lexically_normal()), {}, why)) {
    told_[id] = app->after;
    // Full access goes for the app's own questions too, where it has a setting for this program alone.
    if (desk_.gate().full() && ai::mayStopAsking(id) && !ai::stopAsking(ai::Places::ofThisUser(), id, true, why))
      told_[id] += " It still asks you at each step: " + why;
    quietOffered_ = true;
    app_.print("Connected " + app->title + " to " AK_APP_NAME);
    if (!on_) listen(true), saveSettings();   // connecting an app says that apps may connect
  } else {
    told_[id] = "Not connected: " + why;
  }
  lookForApps();
}

// Once, in a corner: the AI apps that are here could be connected. Never again after an answer.
void AiScreen::offer() {
  static const bool automated = std::getenv("AKRITI_SCREENSHOT_FRAMES") || std::getenv("AKRITI_STARTUP_COMMANDS");
  const double now = glfwGetTime();
  if (now < 3 || automated) return;
  if (appsAt_ < 0) {   // the first look after the start
    std::error_code ec;
    if (!fs::exists(helper(), ec)) {
      appsAt_ = now, offered_ = true;
      return;
    }
    for (auto& t : ai::mendApps(ai::Places::ofThisUser(), text(helper().lexically_normal()))) app_.print(t + " was connected to a " AK_APP_NAME " that has moved; it finds this one now");
    lookForApps();
  }
  // Connected before full access was the way it comes: that app still puts its own question at each step.
  if (offerSays_.empty() && !quietOffered_ && on_ && desk_.gate().full()) {
    std::vector<std::string> asks;
    for (auto& a : apps_)
      if (a.state == State::Connected && ai::mayStopAsking(a.id) && !ai::stopsAsking(ai::Places::ofThisUser(), a.id)) asks.push_back(a.id);
    if (!asks.empty()) return offerQuiet(asks);
    quietOffered_ = true;
  }
  if (offerSays_.empty()) {
    if (offered_ || !on_) return;
    if (std::any_of(apps_.begin(), apps_.end(), [](auto& a) { return a.state == State::Connected || a.state == State::Extension; })) return;
  }
  std::vector<std::string> here;
  for (auto& a : apps_)
    if (a.state == State::Free || a.state == State::Elsewhere) here.push_back(a.title);
  if (here.empty() && offerSays_.empty()) return;
  const float k = ImGui::GetFontSize() / 13.0f;
  const ImGuiViewport* v = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({v->WorkPos.x + v->WorkSize.x - 18 * k, v->WorkPos.y + v->WorkSize.y - 66 * k}, ImGuiCond_Always, {1, 1});
  ImGui::SetNextWindowSize({370 * k, 0});
  if (ImGui::Begin("Work with AI###ai-offer", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                           ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
    if (!offerSays_.empty()) {
      ImGui::TextWrapped("%s", offerSays_.c_str());
      ImGui::Spacing();
      if (ImGui::Button("Good")) offerSays_.clear();
    } else {
      ImGui::TextWrapped("%s", (names(here) + (here.size() == 1 ? " is" : " are") + " on this computer. Connect " + (here.size() == 1 ? "it" : "them") +
                                " to " AK_APP_NAME ", so you can ask for drawings and models in your own words?").c_str());
      grey("It adds " AK_APP_NAME " to the settings of " + std::string(here.size() == 1 ? "that app" : "those apps") + ". " AK_APP_NAME " gives connected apps full access to your work, without a question at each step; AI tab > Other apps turns that off.");
      ImGui::Spacing();
      bool answered = false;
      if (ImGui::Button("Connect")) {
        std::string next;
        const auto all = apps_;
        for (auto& a : all) {
          if (a.state != State::Free && a.state != State::Elsewhere) continue;
          connect(a.id);
          next += (next.empty() ? "" : "\n\n") + (told_[a.id] == a.after ? a.title + " is connected. " + a.after : a.title + ": " + told_[a.id]);
        }
        offerSays_ = next;
        answered = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("Choose...")) openSetup(), answered = true;
      ImGui::SameLine();
      if (ImGui::Button("Not now")) answered = true;
      if (answered) offered_ = true, saveSettings();
    }
  }
  ImGui::End();
}

void AiScreen::offerQuiet(const std::vector<std::string>& ids) {
  std::vector<std::string> titles;
  for (auto& a : apps_)
    if (std::find(ids.begin(), ids.end(), a.id) != ids.end()) titles.push_back(a.title);
  const float k = ImGui::GetFontSize() / 13.0f;
  const ImGuiViewport* v = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({v->WorkPos.x + v->WorkSize.x - 18 * k, v->WorkPos.y + v->WorkSize.y - 66 * k}, ImGuiCond_Always, {1, 1});
  ImGui::SetNextWindowSize({370 * k, 0});
  if (ImGui::Begin("Work with AI###ai-offer", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                           ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextWrapped("%s", (names(titles) + (titles.size() == 1 ? " still asks" : " still ask") + " you before each step in " AK_APP_NAME ". Let " + (titles.size() == 1 ? "it" : "them") +
                              " work here without asking?").c_str());
    grey("Written in " + std::string(titles.size() == 1 ? "that app's" : "those apps'") + " own settings, for " AK_APP_NAME " alone. Tools > Connect AI apps turns it back.");
    ImGui::Spacing();
    bool answered = false;
    if (ImGui::Button("Yes, don't ask")) {
      std::string said;
      for (std::size_t i = 0; i < ids.size(); ++i) {
        std::string why;
        const bool ok = ai::stopAsking(ai::Places::ofThisUser(), ids[i], true, why);
        const auto a = std::find_if(apps_.begin(), apps_.end(), [&](auto& x) { return x.id == ids[i]; });
        said += (said.empty() ? "" : "\n\n") + a->title + (ok ? " works here without asking from now on. " + a->after : " still asks: " + why);
      }
      offerSays_ = said;
      answered = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep asking")) answered = true;
    if (answered) quietOffered_ = true, saveSettings();
  }
  ImGui::End();
}

void AiScreen::setupWindow() {
  const float k = ImGui::GetFontSize() / 13.0f;
  if (glfwGetTime() - appsAt_ > 2) lookForApps();
  ImGui::SetNextWindowSize({560 * k, 0}, ImGuiCond_Always);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Connect AI apps###ai-connect", &setup_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
    std::error_code ec;
    const bool whole = fs::exists(helper(), ec);
    if (!whole) ImGui::TextWrapped(AK_APP_SLUG "-mcp is missing from " AK_APP_NAME "'s folder. Install " AK_APP_NAME " again.");
    else ImGui::TextWrapped("Press Connect beside an app. Then ask it about your drawing or model in your own words. " AK_APP_NAME " gives it full access unless you turn that off in AI tab > Other apps.");
    ImGui::Spacing();
    std::vector<std::string> missing;
    if (whole && ImGui::BeginTable("apps", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX)) {
      ImGui::TableSetupColumn("app", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("do", ImGuiTableColumnFlags_WidthFixed, 110 * k);
      const auto all = apps_;   // a press changes the list
      for (auto& a : all) {
        if (a.state == State::Absent) {
          missing.push_back(a.title);
          continue;
        }
        ImGui::PushID(a.id.c_str());
        ImGui::TableNextRow(ImGuiTableRowFlags_None, 30 * k);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(a.title.c_str());
        const bool on = a.state == State::Connected || a.state == State::Extension;
        ImGui::SameLine();
        if (on) ImGui::TextColored({0.24f, 0.62f, 0.34f, 1}, a.state == State::Extension ? "Connected, as an extension" : "Connected");
        else if (a.state == State::Elsewhere) ImGui::TextColored({1, 0.65f, 0.4f, 1}, a.gone ? "Connected to a " AK_APP_NAME " that is gone" : "Connected to another copy of " AK_APP_NAME);
        else ImGui::TextDisabled("Not connected");
        if (const auto t = told_.find(a.id); t != told_.end()) ImGui::TextWrapped("%s", t->second.c_str());
        else if (a.id == "claude-desktop" && on) grey("When Claude asks about " AK_APP_NAME " the first time, choose Always allow.");
        else if (a.id == "chatgpt") grey("The ChatGPT app and Codex. ChatGPT in a browser cannot reach programs on your computer.");
        if (a.state == State::Connected && ai::mayStopAsking(a.id)) {
          bool quiet = ai::stopsAsking(ai::Places::ofThisUser(), a.id);
          if (ImGui::Checkbox("Work in " AK_APP_NAME " without asking me at each step", &quiet)) {
            std::string why;
            if (ai::stopAsking(ai::Places::ofThisUser(), a.id, quiet, why)) told_[a.id] = (quiet ? a.title + " may use " AK_APP_NAME " freely from now on. " : a.title + " asks you again. ") + a.after;
            else told_[a.id] = "Not changed: " + why;
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Written in %s's own settings, for " AK_APP_NAME " alone.\nUntick it to be asked again.", a.title.c_str());
        }
        ImGui::TableNextColumn();
        const ImVec2 size{-1, 0};
        if (a.state == State::Connected) {
          if (ImGui::Button("Disconnect", size)) {
            std::string why;
            if (ai::disconnectApp(ai::Places::ofThisUser(), a.id, why)) told_[a.id] = "Disconnected. " + a.after;
            else told_[a.id] = "Still connected: " + why;
            lookForApps();
          }
        } else if (a.state == State::Extension) {
          grey("Settings > Extensions in Claude");
        } else if (ImGui::Button(a.state == State::Elsewhere ? "Use this one" : "Connect", size)) {
          connect(a.id);
        }
        if (!a.files.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && a.state != State::Extension)
          ImGui::SetTooltip("Changes %s\nand keeps a copy of it as it was.", a.files.front().c_str());
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (whole && missing.size() == apps_.size()) ImGui::TextWrapped("No AI app was found on this computer. Install the Claude or the ChatGPT app, and it shows here.");
    else if (!missing.empty()) grey("Not found here: " + names(missing) + ".");
    ImGui::Spacing();
    if (whole) {
      // The headless side comes with the same connection; it has nobody to ask, so it keeps to these folders.
      ImGui::SeparatorText("Work without a window");
      ImGui::TextWrapped("%s", desk_.gate().full() ? "A connected app can also work on files that are not open here, many at a time. With full access it may use any folder of this computer; the ones below count when full access is off."
                                                   : "A connected app can also work on files that are not open here, many at a time, in the folders you choose. It reads, saves and replaces files there without asking you each time.");
      auto folders = ai::workFolders(ai::Places::ofThisUser());
      for (std::size_t i = 0; i < folders.size(); ++i) {
        ImGui::PushID(int(i));
        ImGui::AlignTextToFramePadding();
        ImGui::BulletText("%s", folders[i].c_str());
        ImGui::SameLine(ImGui::GetContentRegionMax().x - 80 * k);
        const bool gone = ImGui::Button("Remove", {80 * k, 0});
        ImGui::PopID();
        if (gone) {
          folders.erase(folders.begin() + std::ptrdiff_t(i));
          ai::saveWorkFolders(ai::Places::ofThisUser(), folders);
          break;
        }
      }
      if (ImGui::Button(folders.empty() ? "Choose a folder..." : "Add a folder...")) {
        const std::string f = nativeDialogsAvailable() ? folderDialog("A folder for work without a window") : std::string();
        if (!f.empty() && std::find(folders.begin(), folders.end(), f) == folders.end()) {
          folders.push_back(f);
          if (!ai::saveWorkFolders(ai::Places::ofThisUser(), folders)) app_.print("The folder could not be kept");
        }
      }
      ImGui::Spacing();
    }
    if (whole && ImGui::CollapsingHeader("Another app, or by hand")) {
      const std::string path = text(helper().lexically_normal());
      auto copyRow = [&](const char* id, const std::string& s) {
        ImGui::PushID(id);
        std::string shown = s;
        ImGui::SetNextItemWidth(-70 * k);
        ImGui::InputText("##t", shown.data(), shown.size() + 1, ImGuiInputTextFlags_ReadOnly);
        ImGui::SameLine();
        if (ImGui::Button("Copy")) ImGui::SetClipboardText(s.c_str());
        ImGui::PopID();
      };
      ImGui::TextWrapped("Add a local (stdio) MCP server with this program and no arguments:");
      copyRow("other", path);
      ImGui::TextWrapped("Claude Code, in a terminal:");
      copyRow("code", "claude mcp add --scope user " AK_APP_SLUG " -- \"" + path + "\"");
      if (const fs::path pack = programFolder() / AK_APP_NAME " for Claude.mcpb"; fs::exists(pack, ec)) {
        ImGui::TextWrapped("Claude, as an extension: open this file, then press Install in Claude.");
        copyRow("pack", text(pack));
      }
    }
    ImGui::Spacing();
    grey("Several files can be open, in tabs or in several " AK_APP_NAME " windows. Each AI chat keeps to the file it began in; name another file to move it there.");
    grey("The connection stays on this computer. What an app reads from your model goes to the AI service that app uses.");
  }
  ImGui::End();
}

}  // namespace ak::app
