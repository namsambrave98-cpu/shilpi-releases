#include "motion.hpp"

#include <akriti/render/gpu.hpp>

#include <imgui_impl_wgpu.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ak::app::motion {

namespace {
bool on_ = true;
struct Value {
  float now = 0;
  int frame = -10;
};
struct Change {
  int state = 0, way = 1, frame = -10;
  float t = 1;
};
std::unordered_map<ImGuiID, Value> values_;
std::unordered_map<ImGuiID, Change> changes_;
// A long wait, such as for a file to open, does not make things jump.
float step() { return std::min(ImGui::GetIO().DeltaTime, 0.05f); }
float smooth(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
}  // namespace

void enable(bool on) { on_ = on; }
bool on() { return on_; }

float ease(ImGuiID id, float target, float seconds) {
  if (!on_) return target;
  Value& v = values_[id];
  const int f = ImGui::GetFrameCount();
  if (f - v.frame > 2) v.now = target;
  else if (f != v.frame) {
    v.now += (target - v.now) * (1 - std::exp(-step() * 3 / std::max(0.01f, seconds)));
    if (std::fabs(target - v.now) < 0.002f * std::max(1.f, std::fabs(target))) v.now = target;
  }
  v.frame = f;
  return v.now;
}

float since(ImGuiID id, int state, float seconds, int* way) {
  Change& c = changes_[id];
  const int f = ImGui::GetFrameCount();
  if (f - c.frame > 2 || !on_) c.state = state, c.t = 1;
  else if (c.state != state) c.way = state > c.state ? 1 : -1, c.state = state, c.t = 0;
  else if (f != c.frame) c.t = std::min(1.f, c.t + step() / seconds);
  c.frame = f;
  if (way) *way = c.way;
  return smooth(c.t);
}

float dock(ImVec2 centre, ImVec2 reach, float most, bool pressed) {
  if (!on_) return 1;
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool here = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  const float dx = (m.x - centre.x) / reach.x, dy = (m.y - centre.y) / reach.y;
  float want = 0;
  if (here && std::fabs(dx) < 3 && std::fabs(dy) < 3) want = std::exp(-1.5f * (dx * dx + dy * dy));
  if (want < 0.04f) want = 0;
  if (pressed) want *= 0.35f;
  return 1 + most * ease(ImGui::GetID("dock"), want, 0.11f);
}

void Shift::end(ImVec2 by, float alpha) const {
  if (alpha >= 0.999f && std::fabs(by.x) < 0.5f && std::fabs(by.y) < 0.5f) return;
  for (int i = from_; i < dl_->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl_->VtxBuffer[i];
    v.pos.x += by.x, v.pos.y += by.y;
    const ImU32 a = ImU32(float(v.col >> IM_COL32_A_SHIFT) * alpha);
    v.col = (v.col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
  }
}

WGPUTextureView Crossing::begin(int w, int h) {
  if (!tex_ || w_ != w || h_ != h) {
    // The view is kept for good: ImGui remembers pictures by it, and the same one must not come back for another.
    if (tex_) wgpuTextureDestroy(tex_), wgpuTextureRelease(tex_);
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    td.size = {std::uint32_t(w), std::uint32_t(h), 1};
    td.format = format_;
    tex_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
    view_ = wgpuTextureCreateView(tex_, nullptr);
    w_ = w, h_ = h;
  }
  return view_;
}

void Crossing::started() { left_ = 1; }

void Crossing::draw(WGPUTextureView target) {
  if (left_ <= 0) return;
  left_ -= step() / 0.26f;
  if (left_ <= 0) return;
  if (!sheet_) sheet_ = std::make_unique<ImDrawList>(ImGui::GetDrawListSharedData());
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  const float t = smooth(1 - left_), grow = 0.02f * t;     // it comes a little nearer as it goes
  sheet_->_ResetForNewFrame();
  sheet_->PushTexture(ImGui::GetIO().Fonts->TexRef);
  sheet_->PushClipRectFullScreen();
  sheet_->AddImage(ImTextureRef(ImTextureID(view_)), {-size.x * grow, -size.y * grow}, {size.x * (1 + grow), size.y * (1 + grow)}, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, int(255 * (1 - t))));
  sheet_->_PopUnusedDrawCmd();
  ImDrawData data = *ImGui::GetDrawData();
  data.CmdLists.resize(0);
  data.CmdLists.push_back(sheet_.get());
  data.TotalIdxCount = sheet_->IdxBuffer.Size, data.TotalVtxCount = sheet_->VtxBuffer.Size;
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = target, ca.loadOp = WGPULoadOp_Load, ca.storeOp = WGPUStoreOp_Store;
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1, rp.colorAttachments = &ca;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  ImGui_ImplWGPU_RenderDrawData(&data, p);
  wgpuRenderPassEncoderEnd(p);
  wgpuRenderPassEncoderRelease(p);
  gpu_.submit(enc);
}

}  // namespace ak::app::motion
