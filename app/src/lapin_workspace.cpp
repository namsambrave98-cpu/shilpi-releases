// The BIM screen when Lapin is there to be it, and carrying the model across on each switch.
#include "app.hpp"

#include "lapin_screen.hpp"

#include <GLFW/glfw3.h>
#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include <imgui.h>

#include <cmath>

namespace ak::app {

LapinScreen& App::lapinPage() {
  if (!lapin_) {
    void* hwnd = nullptr;
#if defined(_WIN32)
    hwnd = glfwGetWin32Window(window_);
#endif
    lapin_ = std::make_unique<LapinScreen>(hwnd);
  }
  return *lapin_;
}

// Runs one of the two link commands away from whatever the command line is doing.
void App::lapinCarry(const char* command) {
  try {
    CommandSession::runLine(doc_, command, Plane::worldXY(), [this](const std::string& m) { print(m); });
  } catch (const std::exception& e) {
    print(std::string(command) + ": " + e.what());
  }
}

void App::leaveLapin() {
  if (!lapin_ || !lapin_->running()) return;
  lapin_->hide();
  lapinCarry("GetFromLapin");
  lapinSent_ = doc_.contentCounter();
}

void App::lapinFrame() {
  if (ImGui::BeginMainMenuBar()) {
    ImGui::TextUnformatted("BIM");
    screenTabs(false);
    ImGui::EndMainMenuBar();
  }
  auto& page = lapinPage();
  if (persona_ != Persona::Bim || sketchOn_) return page.hide();  // another screen was asked for
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 k = ImGui::GetIO().DisplayFramebufferScale;
  // A question in front of the program must not end up behind Lapin.
  if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return page.hide();
  page.show(int(std::lround(vp->WorkPos.x * k.x)), int(std::lround(vp->WorkPos.y * k.y)), int(std::lround(vp->WorkSize.x * k.x)), int(std::lround(vp->WorkSize.y * k.y)));
  if (!page.running()) {
    ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::Begin("##lapinwait", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextUnformatted(page.trouble().c_str());
    ImGui::End();
    lapinTries_ = 0;
    return;
  }
  // What changed in Shilpi since the last switch goes over once Lapin's engine answers.
  if (doc_.contentCounter() == lapinSent_ || lapinTries_ >= 5 || ImGui::GetTime() < lapinNextTry_) return;
  bool any = false;
  for (auto& [id, o] : doc_.state().objects) any = any || (o->bim && o->kind() == GeomKind::Solid);
  if (!any) return;
  ++lapinTries_, lapinNextTry_ = ImGui::GetTime() + 2.0;
  try {
    CommandSession::runLine(doc_, "SendToLapin", Plane::worldXY(), [this](const std::string& m) { print(m); });
    lapinSent_ = doc_.contentCounter(), lapinTries_ = 0;
  } catch (const std::exception& e) {
    if (lapinTries_ >= 5) print(std::string("SendToLapin: ") + e.what());
  }
}

}  // namespace ak::app
