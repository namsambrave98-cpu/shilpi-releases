// The Sketch screen, the fourth beside 2D, 3D and BIM, and drawing over a frozen view.
#include "app.hpp"

#include "settings.hpp"
#include "sketch_screen.hpp"

#include <akriti/render/offscreen.hpp>

#include <GLFW/glfw3.h>
#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace ak::app {

SketchScreen& App::sketchPage() {
  if (!sketch_) {
    void* hwnd = nullptr;
#if defined(_WIN32)
    hwnd = glfwGetWin32Window(window_);
#endif
    sketch_ = std::make_unique<SketchScreen>(hwnd, (programFolder() / ".." / "share" / AK_APP_SLUG / "sketch").lexically_normal(), settingsFolder() / "sketch-view");
  }
  return *sketch_;
}

void App::openSketch() {
  if (sketchOn_) return;
  turn_.reset();
  sketchOn_ = true;
}

void App::leaveSketch() {
  if (!sketchOn_) return;
  sketchOn_ = false;
  if (sketch_) sketch_->hide();
}

void App::sketchFrame() {
  if (ImGui::BeginMainMenuBar()) {
    ImGui::TextUnformatted("Sketch");
    screenTabs(false);
    ImGui::EndMainMenuBar();
  }
  if (!sketchOn_) return;  // another screen was asked for
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 k = ImGui::GetIO().DisplayFramebufferScale;
  auto& page = sketchPage();
  // A question in front of the program must not end up behind the page.
  const bool asked = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  if (page.inWindow() && !asked) {
    page.show(int(std::lround(vp->WorkPos.x * k.x)), int(std::lround(vp->WorkPos.y * k.y)), int(std::lround(vp->WorkSize.x * k.x)), int(std::lround(vp->WorkSize.y * k.y)));
    return;
  }
  page.hide();
  if (page.inWindow()) return;
  ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
  ImGui::Begin("##nosketch", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
  ImGui::TextUnformatted(page.trouble().c_str());
  if (ImGui::Button("Open Sketch in the web browser") && !page.openOutside()) print("Sketch: the web browser would not open " + page.page().string());
  ImGui::End();
}

// A picture of the view in front, taken into Sketch as a locked layer to draw over.
void App::sketchOnView() {
  if (persona_ == Persona::Draft) {
    shotWanted_ = 3;  // the drawing area is cut from the next picture of the window
    return;
  }
  auto& v = views_[std::size_t(activeView_)];
  if (v.size.x < 16 || v.size.y < 16) return print("Sketch: there is no view to freeze here");
  try {
    int w = 0, h = 0;
    auto px = pictureOf(v, 1, w, h);
    sketchPicture(v.title + " view", std::move(px), w, h);
  } catch (const std::exception& e) {
    print(std::string("Sketch: ") + e.what());
  }
}

void App::sketchPicture(const std::string& what, std::vector<std::uint8_t> rgba, int w, int h) {
  if (rgba.size() < std::size_t(w) * std::size_t(h) * 4 || w < 1 || h < 1) return print("Sketch: the picture of the view could not be made");
  for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
  openSketch();
  auto& page = sketchPage();
  if (!page.inWindow()) {
    const std::string path = freePicturePath("Shilpi view to sketch on");
    if (!render::writePng(path, rgba, w, h)) return print("Sketch: the picture of the view could not be saved");
    return print("Saved the view to " + path + ". Open it in Sketch with Import, Picture.");
  }
  const std::vector<std::uint8_t> png = render::encodePng(rgba, w, h);
  if (png.empty()) return print("Sketch: the picture of the view could not be made");
  char when[32] = "";
  const std::time_t now = std::time(nullptr);
  if (const std::tm* t = std::localtime(&now)) std::strftime(when, sizeof when, "%d %b %H:%M", t);
  page.send(what + ", " + when, png);
}

// The drawing area of the 2D screen, cut out of a picture of the window.
void App::sketchFromScreen(const std::vector<std::uint8_t>& rgba, int w, int h) {
  const ImVec4 r = draft_->canvasRect();
  const ImVec2 k = ImGui::GetIO().DisplayFramebufferScale;
  const int x0 = std::clamp(int(r.x * k.x), 0, w), y0 = std::clamp(int(r.y * k.y), 0, h);
  const int cw = std::min(int(r.z * k.x), w - x0), ch = std::min(int(r.w * k.y), h - y0);
  if (cw < 16 || ch < 16) return print("Sketch: there is no drawing area to freeze");
  std::vector<std::uint8_t> cut(std::size_t(cw) * std::size_t(ch) * 4);
  for (int y = 0; y < ch; ++y) std::copy_n(rgba.begin() + std::ptrdiff_t((std::size_t(y0 + y) * std::size_t(w) + std::size_t(x0)) * 4), cw * 4, cut.begin() + std::ptrdiff_t(std::size_t(y) * std::size_t(cw) * 4));
  sketchPicture("Drawing", std::move(cut), cw, ch);
}

}  // namespace ak::app
