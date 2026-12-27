// Task D: what the app does around the linked BIM elements. On opening the BIM screen the elements
// take the 3D objects' latest shapes and the chosen layers appear as a background; on leaving it,
// moves made in BIM come back and the background is taken out. Deleted on one side only: it asks.
#include "app.hpp"

#include <akriti/link/bim_make.hpp>
#include <akriti/work.hpp>

#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <cstdlib>

namespace ak::app {
namespace {

// Drawn from a hook of Dear ImGui's, so that this needs no place in the app's own frame.
struct Pending {
  Document* doc = nullptr;
  int in3d = 0, inBim = 0;  // deleted on one side only
  bool ask = false, reload = false, hooked = false;
  std::string said;
} pending;

App* theApp() {
  auto* window = static_cast<GLFWwindow*>(ImGui::GetMainViewport()->PlatformHandle);
  return window ? static_cast<App*>(glfwGetWindowUserPointer(window)) : nullptr;
}

void frame(ImGuiContext*, ImGuiContextHook*) {
  App* app = theApp();
  if (!app) return;
  if (!pending.said.empty()) {
    app->print(pending.said);
    pending.said.clear();
  }
  if (pending.reload) {
    // Lapin loads the model again only when the file's copy of it is another one: hand it an equal
    // one, so that the next look at BIM brings the 3D changes and the background in.
    pending.reload = false;
    if (pending.doc && pending.doc->bimModel()) pending.doc->setBimModel(std::string(*pending.doc->bimModel()));
  }
  if (!pending.ask) return;
  const char* title = "Deleted on one side##bim";
  if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Appearing, {0.5f, 0.5f});
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  if (pending.in3d) ImGui::Text("Deleted in 3D, still in BIM: %d", pending.in3d);
  if (pending.inBim) ImGui::Text("Deleted in BIM, still in 3D: %d", pending.inBim);
  ImGui::Spacing();
  const char* run = nullptr;
  if (ImGui::Button("Delete the other side too")) run = "BimDeleteGone";
  ImGui::SameLine();
  if (ImGui::Button("Keep it, drop the link")) run = "BimKeepGone";
  ImGui::SameLine();
  const bool later = ImGui::Button("Ask later");
  if (run || later) {
    pending.ask = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  if (run) app->runCommands(run);
}

void hook() {
  if (pending.hooked) return;
  ImGuiContextHook h;
  h.Type = ImGuiContextHookType_NewFramePost;
  h.Callback = frame;
  ImGui::AddContextHook(ImGui::GetCurrentContext(), &h);
  pending.hooked = true;
}

void sync(link::LapinEngine& lapin, Document& doc) {
  const link::BimLinkReport r = link::syncBimLinks(lapin, doc);
  for (auto& n : r.notes) pending.said += (pending.said.empty() ? "BIM: " : "\nBIM: ") + n;
  pending.in3d = int(r.goneIn3d.size()), pending.inBim = int(r.goneInBim.size());
  pending.ask = r.gone();
}

// A fault here must not keep the BIM screen from opening, so each part is told and passed over.
template <class Part>
void tried(Part part) {
  try {
    part();
  } catch (const std::exception& e) {
    pending.said += (pending.said.empty() ? "BIM: " : "\nBIM: ") + std::string(e.what());
  }
}

void opened(link::LapinEngine& lapin, Document& doc) {
  if (!ImGui::GetCurrentContext()) return;
  pending.doc = &doc;
  // A command had the model loaded, not the BIM screen (it runs beside the interface, so Dear
  // ImGui is left alone): what it takes back must not hold the background, which comes with the
  // next load.
  const bool forCommand = work::current() != nullptr;
  if (!forCommand) hook();
  if (doc.bimModel()) tried([&] { sync(lapin, doc); });
  if (forCommand) {
    tried([&] { link::hideBimBackground(lapin); });
    pending.reload = !link::bimBackgroundLayers(doc).empty();
    return;
  }
  tried([&] { link::showBimBackground(lapin, doc); });
}

void leaving(link::LapinEngine& lapin, Document& doc) {
  if (!ImGui::GetCurrentContext()) return;
  hook();
  pending.doc = &doc;
  tried([&] { sync(lapin, doc); });
  tried([&] { link::hideBimBackground(lapin); });
  pending.reload = link::hasBimLinks(doc);
}

// The app links this file whole, which brings task D's commands and steps in with it.
[[maybe_unused]] const bool added = [] {
  link::registerBimMakeCommands();
  link::onBimOpen(opened);
  link::onBimLeave(leaving);
  return true;
}();

}  // namespace
void debugAsk() { if (!std::getenv("DEBUG_ASK")) return; hook(); pending.in3d = 2; pending.inBim = 1; pending.ask = true; }
}  // namespace ak::app
