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
#include <cstdio>
#include <ctime>

namespace ak::app {

namespace {
// A part of a picture; `w` and `h` become the part's size.
std::vector<std::uint8_t> cropPicture(const std::vector<std::uint8_t>& px, int& w, int& h, int x, int y, int cw, int ch) {
  x = std::clamp(x, 0, w - 1), y = std::clamp(y, 0, h - 1);
  cw = std::clamp(cw, 1, w - x), ch = std::clamp(ch, 1, h - y);
  std::vector<std::uint8_t> out(std::size_t(cw) * std::size_t(ch) * 4);
  for (int r = 0; r < ch; ++r)
    std::copy_n(px.begin() + std::ptrdiff_t((std::size_t(y + r) * std::size_t(w) + std::size_t(x)) * 4), cw * 4, out.begin() + std::ptrdiff_t(std::size_t(r) * std::size_t(cw) * 4));
  w = cw, h = ch;
  return out;
}
}  // namespace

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

void App::sketchOnView() { sketchGrab(GrabActive); }

void App::sketchGrab(int what, ImVec4 frame) { grabWanted_ = std::pair<int, ImVec4>{what, frame}; }

// Frozen views are at least Full HD across, or as wide as the screen when that is wider.
int App::grabLongSide() const {
  if (grabSize_) return grabSize_;
  int screen = 0;
  if (GLFWmonitor* m = glfwGetPrimaryMonitor())
    if (const GLFWvidmode* v = glfwGetVideoMode(m)) screen = std::max(v->width, v->height);
  return std::clamp(screen, 1920, 4096);
}

std::vector<int> App::viewsOnScreen() const {
  std::vector<int> out;
  for (int i = 0; i < 4; ++i) {
    const auto& v = views_[std::size_t(i)];
    if (v.seenFrame >= ImGui::GetFrameCount() - 2 && v.size.x >= 16 && v.size.y >= 16) out.push_back(i);
  }
  return out;
}

void App::doSketchGrab(int what, ImVec4 frame) {
  const float dpi = ImGui::GetIO().DisplayFramebufferScale.x;
  const double want = grabLongSide();
  // How much larger than on screen: the longer side of what is frozen comes to the chosen size.
  auto times = [&](double wide, double high) { return std::clamp(want / (std::max(wide, high) * dpi), 0.25, 8.0); };
  try {
    const bool framed = what == GrabFrame;
    if (persona_ == Persona::Draft) {
      const ImVec4 a = draft_->canvasRect();
      ImVec4 part = framed ? frame : a;  // x, y, width, height
      const float x0 = std::max(part.x, a.x), y0 = std::max(part.y, a.y);
      const float x1 = std::min(part.x + part.z, a.x + a.z), y1 = std::min(part.y + part.w, a.y + a.w);
      if (x1 - x0 < 8 || y1 - y0 < 8) return print("Sketch: drag the frame over the drawing");
      int w = 0, h = 0;
      auto px = draft_->shot(float(times(x1 - x0, y1 - y0)), {x0, y0, x1 - x0, y1 - y0}, w, h);
      if (px.empty()) return print("Sketch: there is no drawing to freeze");
      return sketchPicture(framed ? "Frame of the drawing" : "Drawing", std::move(px), w, h);
    }
    const auto shown = viewsOnScreen();
    if (what == GrabAll && shown.size() > 1) {
      ImVec2 lo{1e9f, 1e9f}, hi{-1e9f, -1e9f};
      for (int i : shown) {
        const auto& v = views_[std::size_t(i)];
        lo = {std::min(lo.x, v.pos.x), std::min(lo.y, v.pos.y)};
        hi = {std::max(hi.x, v.pos.x + v.size.x), std::max(hi.y, v.pos.y + v.size.y)};
      }
      const double k = times(hi.x - lo.x, hi.y - lo.y);
      const int w = int((hi.x - lo.x) * dpi * k), h = int((hi.y - lo.y) * dpi * k);
      std::vector<std::uint8_t> all(std::size_t(w) * std::size_t(h) * 4, 90);
      for (int i : shown) {
        auto& v = views_[std::size_t(i)];
        int vw = 0, vh = 0;
        const auto px = pictureOf(v, k, vw, vh);
        const int ox = int((v.pos.x - lo.x) * dpi * k), oy = int((v.pos.y - lo.y) * dpi * k);
        const int cw = std::min(vw, w - ox) - 2, ch = std::min(vh, h - oy) - 2;  // a hair between the views
        for (int y = 0; y < ch && cw > 0; ++y)
          std::copy_n(px.begin() + std::ptrdiff_t(std::size_t(y) * std::size_t(vw) * 4), cw * 4, all.begin() + std::ptrdiff_t((std::size_t(oy + y) * std::size_t(w) + std::size_t(ox)) * 4));
      }
      return sketchPicture("All views", std::move(all), w, h);
    }
    int at = what >= 0 && what < 4 ? what : activeView_;
    if (framed) {  // the view the middle of the frame lies on
      at = -1;
      const ImVec2 mid{frame.x + frame.z / 2, frame.y + frame.w / 2};
      for (int i : shown) {
        const auto& v = views_[std::size_t(i)];
        if (mid.x >= v.pos.x && mid.y >= v.pos.y && mid.x < v.pos.x + v.size.x && mid.y < v.pos.y + v.size.y) at = i;
      }
      if (at < 0) return print("Sketch: drag the frame over one of the views");
    }
    auto& v = views_[std::size_t(at)];
    if (v.size.x < 16 || v.size.y < 16) return print("Sketch: there is no view to freeze here");
    int w = 0, h = 0;
    if (!framed) {
      auto px = pictureOf(v, times(v.size.x, v.size.y), w, h);
      return sketchPicture(v.title + " view", std::move(px), w, h);
    }
    const float x0 = std::max(frame.x, v.pos.x), y0 = std::max(frame.y, v.pos.y);
    const float x1 = std::min(frame.x + frame.z, v.pos.x + v.size.x), y1 = std::min(frame.y + frame.w, v.pos.y + v.size.y);
    if (x1 - x0 < 8 || y1 - y0 < 8) return print("Sketch: that frame is too small");
    const double k = std::min(times(x1 - x0, y1 - y0), 6000.0 / (std::max(v.size.x, v.size.y) * dpi));
    auto px = pictureOf(v, k, w, h);
    px = cropPicture(px, w, h, int((x0 - v.pos.x) * dpi * k), int((y0 - v.pos.y) * dpi * k), int((x1 - x0) * dpi * k), int((y1 - y0) * dpi * k));
    sketchPicture("Frame of " + v.title + " view", std::move(px), w, h);
  } catch (const std::exception& e) {
    print(std::string("Sketch: ") + e.what());
  }
}

// The arrow beside "Sketch on view": how large, and what.
void App::grabChoices() {
  if (grabMenu_) ImGui::OpenPopup("##grab"), grabMenu_ = false;
  ImGui::SetNextWindowPos(grabAt_, ImGuiCond_Appearing, {1, 0});
  ImVec4 solid = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
  solid.w = 1;  // it lies over the busy 2D ribbon
  ImGui::PushStyleColor(ImGuiCol_PopupBg, solid);
  const bool shownNow = ImGui::BeginPopup("##grab");
  ImGui::PopStyleColor();
  if (!shownNow) return;
  char automatic[64];
  const int keep = grabSize_;
  grabSize_ = 0;
  std::snprintf(automatic, sizeof automatic, "Screen, at least Full HD (%d)", grabLongSide());
  grabSize_ = keep;
  const std::pair<int, const char*> sizes[] = {{0, automatic}, {1920, "Full HD (1920)"}, {2560, "2K (2560)"}, {3840, "4K (3840)"}};
  const char* now = automatic;
  for (auto& [px, name] : sizes)
    if (px == grabSize_) now = name;
  ImGui::TextDisabled("Pixels across");
  ImGui::SetNextItemWidth(ImGui::CalcTextSize(automatic).x + 2 * ImGui::GetFrameHeight());
  if (ImGui::BeginCombo("##size", now)) {
    for (auto& [px, name] : sizes)
      if (ImGui::Selectable(name, px == grabSize_)) grabSize_ = px, savePrefs();
    ImGui::EndCombo();
  }
  ImGui::Separator();
  ImGui::TextDisabled("Freeze");
  if (persona_ == Persona::Draft) {
    if (ImGui::Selectable("The drawing")) sketchGrab(GrabDrawing);
  } else {
    const auto shown = viewsOnScreen();
    for (int i : shown) {
      const std::string name = views_[std::size_t(i)].title + " view" + (i == activeView_ ? " (active)" : "");
      if (ImGui::Selectable(name.c_str())) sketchGrab(i);
    }
    if (shown.empty() && ImGui::Selectable("The active view")) sketchGrab(GrabActive);
    if (shown.size() > 1 && ImGui::Selectable("All views together")) sketchGrab(GrabAll);
  }
  ImGui::Separator();
  if (ImGui::Selectable("Draw a frame on screen")) framing_ = true, frameDown_ = false;
  ImGui::EndPopup();
}

// A see-through sheet over the program takes the drag, so the views underneath stay still.
void App::pickFrame() {
  if (!framing_) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(vp->Size);
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##framing", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
  ImGui::InvisibleButton("sheet", vp->Size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const ImVec2 m = ImGui::GetIO().MousePos;
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
  if (ImGui::IsItemActivated()) frameFrom_ = m, frameDown_ = true;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const ImVec2 a{std::min(frameFrom_.x, m.x), std::min(frameFrom_.y, m.y)}, b{std::max(frameFrom_.x, m.x), std::max(frameFrom_.y, m.y)};
  if (frameDown_) {
    dl->AddRectFilled(a, b, IM_COL32(230, 120, 30, 30));
    dl->AddRect(a, b, IM_COL32(230, 120, 30, 255), 0.0f, ImDrawFlags_None, 2.0f);
  }
  const char* hint = "Drag a frame over a view. Esc or a right click leaves.";
  const ImVec2 ts = ImGui::CalcTextSize(hint), at{vp->Pos.x + (vp->Size.x - ts.x) / 2, vp->Pos.y + vp->Size.y - ts.y * 6};
  dl->AddRectFilled({at.x - 12, at.y - 8}, {at.x + ts.x + 12, at.y + ts.y + 8}, IM_COL32(25, 25, 28, 235), 8);
  dl->AddText(at, IM_COL32_WHITE, hint);
  if (frameDown_ && ImGui::IsItemDeactivated()) {
    framing_ = frameDown_ = false;
    if (b.x - a.x >= 8 && b.y - a.y >= 8) sketchGrab(GrabFrame, {a.x, a.y, b.x - a.x, b.y - a.y});
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) framing_ = frameDown_ = false;
  ImGui::End();
  ImGui::PopStyleVar();
}

void App::sketchPicture(const std::string& what, std::vector<std::uint8_t> rgba, int w, int h) {
  if (rgba.size() < std::size_t(w) * std::size_t(h) * 4 || w < 1 || h < 1) return print("Sketch: the picture of the view could not be made");
  for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
  print("Sketch: froze " + what + " at " + std::to_string(w) + " x " + std::to_string(h));
  openSketch();
  auto& page = sketchPage();
  if (!page.inWindow()) {
    const std::string path = freePicturePath("Design Studio view to sketch on");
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

}  // namespace ak::app
