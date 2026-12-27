// Small movements of the interface: icons that grow under the mouse as in a dock, marks that glide from one tab to the
// next, and one screen giving way to another. All can be turned off, and nothing is drawn for them once they rest.
#pragma once

#include <imgui.h>
#include <webgpu.h>

#include <cstdint>
#include <memory>

namespace ak::render {
class Gpu;
}

namespace ak::app::motion {

void enable(bool on);                        // told in every frame
bool on();

// Goes to `target` over some frames, about `seconds` long; at once when motion is off or it was not seen lately.
float ease(ImGuiID id, float target, float seconds = 0.12f);
// 0 at the moment `state` changed, 1 when that is over; `way` is 1 to a higher one, -1 to a lower.
float since(ImGuiID id, int state, float seconds, int* way = nullptr);

// How much larger the icon at `centre` is: most under the mouse, less for its neighbours. `reach` is the distance from
// one icon to the next; `most` is the largest extra size. Pressed, it gives way a little.
float dock(ImVec2 centre, ImVec2 reach, float most, bool pressed);

// Everything drawn in between moves and fades together.
class Shift {
 public:
  explicit Shift(ImDrawList* dl) : dl_(dl), from_(dl->VtxBuffer.Size) {}
  void end(ImVec2 by, float alpha) const;

 private:
  ImDrawList* dl_;
  int from_;
};

// The picture of the screen that was left, over the new one until it has faded.
class Crossing {
 public:
  Crossing(render::Gpu& gpu, WGPUTextureFormat format) : gpu_(gpu), format_(format) {}
  WGPUTextureView begin(int w, int h);       // the last frame of the old screen is drawn into this
  void started();                            // it was
  bool active() const { return left_ > 0; }
  void draw(WGPUTextureView target);

 private:
  render::Gpu& gpu_;
  WGPUTextureFormat format_;
  WGPUTexture tex_ = nullptr;
  WGPUTextureView view_ = nullptr;
  int w_ = 0, h_ = 0;
  float left_ = 0;
  std::unique_ptr<ImDrawList> sheet_;
};

}  // namespace ak::app::motion
