// The glass looks: what stands behind a panel shows through it, soft or drawn out into flutes.
//
// The views and the drawing are first drawn once more, small, and made soft on the graphics card. Panels at the edges
// of the window have nothing behind them, so they show the views going on under them, mirrored at the border, as
// frosted sidebars do elsewhere. Menus, lists and dialogs show what they really cover. With the plain look none of this runs.
#pragma once

#include <imgui.h>
#include <webgpu.h>

#include <memory>
#include <vector>

namespace ak::render {
class Gpu;
}

namespace ak::app {

enum class Look { Plain, Clear, Frosted, Fluted };
constexpr int kLooks = 4;
const char* lookName(Look l);
const char* lookTip(Look l);

// How much of a panel's own colour is left in a look, 1 for the plain one.
float lookSolid(Look l, bool light);

// A window that fills its place at the edge of the screen: its corners stay square in every look.
inline bool beginPinned(const char* name, bool* open = nullptr, ImGuiWindowFlags flags = 0) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
  const bool shown = ImGui::Begin(name, open, flags);
  ImGui::PopStyleVar();
  return shown;
}

class Glass {
 public:
  Glass(render::Gpu& gpu, WGPUTextureFormat format);
  ~Glass();
  // Draws the finished frame into `target`, `w` by `h` pixels.
  void draw(ImDrawData* data, WGPUTextureView target, int w, int h, Look look, bool light);

 private:
  struct Soft;                               // a small soft picture of a part of the frame
  void fill(Soft& s, ImDrawData* data, const std::vector<ImDrawList*>& lists, Look look, bool light);
  void pane(ImDrawList* dl, const Soft& s, ImVec4 box, float round, Look look, bool light, const ImVec4* mirror) const;
  struct Gfx;
  render::Gpu& gpu_;
  WGPUTextureFormat format_;
  std::unique_ptr<Gfx> g_;
  std::unique_ptr<Soft> views_, all_;
  std::unique_ptr<ImDrawList> plain_;        // the pictures of the views, for what goes on under the panels
  std::vector<std::unique_ptr<ImDrawList>> own_;
};

}  // namespace ak::app
