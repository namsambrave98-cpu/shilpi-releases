#include "glass.hpp"

#include <akriti/render/gpu.hpp>

#include <imgui_impl_wgpu.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>

namespace ak::app {

using render::sv;

const char* lookName(Look l) {
  static const char* n[] = {"Plain", "Clear glass", "Frosted glass", "Fluted glass"};
  return n[std::clamp(int(l), 0, kLooks - 1)];
}
const char* lookTip(Look l) {
  static const char* n[] = {"Panels in one colour, the lightest for the computer", "The drawing shows through the panels", "The drawing shows through the panels, softly", "The drawing shows through ribbed glass"};
  return n[std::clamp(int(l), 0, kLooks - 1)];
}
float lookSolid(Look l, bool light) {
  static const float a[] = {1.f, 0.36f, 0.42f, 0.4f};
  return std::min(1.f, a[std::clamp(int(l), 0, kLooks - 1)] + (light ? 0.f : 0.24f));
}

namespace {

const char* kSoften = R"(
struct U { step: vec2f, most: vec2f, sigma: f32, colour: f32 };
@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var tex: texture_2d<f32>;
@group(0) @binding(2) var smp: sampler;
struct V { @builtin(position) p: vec4f, @location(0) uv: vec2f };
@vertex fn vs(@builtin(vertex_index) i: u32) -> V {
  let c = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
  return V(vec4f(c.x * 2.0 - 1.0, 1.0 - c.y * 2.0, 0.0, 1.0), c * u.most);
}
@fragment fn fs(v: V) -> @location(0) vec4f {
  var sum = vec3f(0.0);
  var all = 0.0;
  for (var i = -8; i <= 8; i++) {
    let d = f32(i) * u.sigma / 3.2;
    let w = exp(-0.5 * d * d / (u.sigma * u.sigma));
    let at = clamp(v.uv + u.step * d, u.step * 0.5, u.most - abs(u.step) * 0.5);
    sum += textureSampleLevel(tex, smp, at, 0.0).rgb * w;
    all += w;
  }
  let c = sum / all;
  let grey = dot(c, vec3f(0.299, 0.587, 0.114));
  return vec4f(clamp(mix(vec3f(grey), c, u.colour), vec3f(0.0), vec3f(1.0)), 1.0);
}
)";

struct Uniform {
  float step[2], most[2], sigma, colour, pad[2];
};

bool starts(const char* s, const char* with) { return std::strncmp(s, with, std::strlen(with)) == 0; }

enum class Kind { View, Docked, Floating, Bare };
Kind kindOf(const ImGuiWindow* w) {
  const char* n = w->Name;
  if ((starts(n, "##view") && n[6] >= '0' && n[6] <= '9') || starts(n, "##area") || starts(n, "##sheetpreview") || starts(n, "##nodes")) return Kind::View;
  if (w->Flags & ImGuiWindowFlags_NoBackground) return Kind::Bare;
  if (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_ChildMenu | ImGuiWindowFlags_Modal)) return Kind::Floating;
  if (starts(n, "##MainMenuBar") || starts(n, "##bars ") || starts(n, "##side") || starts(n, "##command") || starts(n, "##osnaps") || starts(n, "##status") || starts(n, "##viewtabs") || starts(n, "##ribbon") ||
      starts(n, "##draw") || starts(n, "##quick") || starts(n, "##files") || starts(n, "##spaces") || starts(n, "##properties"))
    return Kind::Docked;
  return Kind::Floating;
}

}  // namespace

struct Glass::Gfx {
  WGPURenderPipeline pipe = nullptr;
  WGPUBindGroupLayout layout = nullptr;
  WGPUSampler sampler = nullptr;
};

struct Glass::Soft {
  WGPUTexture tex[2] = {};                   // the second only while softening
  WGPUTextureView view[2] = {};
  WGPUBuffer buf[4] = {};
  WGPUBindGroup group[4] = {};
  std::uint32_t capW = 0, capH = 0, w = 0, h = 0;
  ImVec2 uv(ImVec2 p, ImVec2 screen) const { return {p.x / screen.x * float(w) / float(capW), p.y / screen.y * float(h) / float(capH)}; }
};

Glass::Glass(render::Gpu& gpu, WGPUTextureFormat format) : gpu_(gpu), format_(format), g_(std::make_unique<Gfx>()), views_(std::make_unique<Soft>()), all_(std::make_unique<Soft>()) {}
Glass::~Glass() = default;                   // the program ends without giving the card's things back one by one

void Glass::fill(Soft& s, ImDrawData* data, const std::vector<ImDrawList*>& lists, Look look, bool light) {
  WGPUDevice d = gpu_.device();
  if (!g_->pipe) {
    WGPUShaderModule m = gpu_.shader(kSoften, "glass");
    WGPUBindGroupLayoutEntry e[3];
    for (auto& k : e) k = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, k.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    e[0].binding = 0, e[0].buffer.type = WGPUBufferBindingType_Uniform, e[0].buffer.minBindingSize = sizeof(Uniform);
    e[1].binding = 1, e[1].texture.sampleType = WGPUTextureSampleType_Float, e[1].texture.viewDimension = WGPUTextureViewDimension_2D;
    e[2].binding = 2, e[2].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutDescriptor bl = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    bl.entryCount = 3, bl.entries = e;
    g_->layout = wgpuDeviceCreateBindGroupLayout(d, &bl);
    WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pl.bindGroupLayoutCount = 1, pl.bindGroupLayouts = &g_->layout;
    WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(d, &pl);
    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
    ct.format = format_, ct.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState f = WGPU_FRAGMENT_STATE_INIT;
    f.module = m, f.entryPoint = sv("fs"), f.targetCount = 1, f.targets = &ct;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = layout, pd.vertex.module = m, pd.vertex.entryPoint = sv("vs");
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.multisample.count = 1, pd.fragment = &f;
    g_->pipe = wgpuDeviceCreateRenderPipeline(d, &pd);
    wgpuPipelineLayoutRelease(layout);
    wgpuShaderModuleRelease(m);
    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.magFilter = sd.minFilter = WGPUFilterMode_Linear;
    sd.addressModeU = sd.addressModeV = WGPUAddressMode_ClampToEdge;
    g_->sampler = wgpuDeviceCreateSampler(d, &sd);
  }
  const float small = look == Look::Clear ? 0.5f : 0.25f;
  const ImVec2 screen = data->DisplaySize;
  const float fw = screen.x * data->FramebufferScale.x, fh = screen.y * data->FramebufferScale.y;
  s.w = std::uint32_t(std::max(1.f, std::floor(fw * small + 0.5f))), s.h = std::uint32_t(std::max(1.f, std::floor(fh * small + 0.5f)));
  if (s.w > s.capW || s.h > s.capH) {
    // Only ever larger ones: the picture's name must not come back for another one, as ImGui keeps it.
    for (auto& t : s.tex) if (t) wgpuTextureDestroy(t), wgpuTextureRelease(t);
    for (auto& g : s.group) if (g) wgpuBindGroupRelease(g), g = nullptr;
    s.capW = (std::max(s.w, s.capW) + 127) / 128 * 128, s.capH = (std::max(s.h, s.capH) + 127) / 128 * 128;
    for (int i = 0; i < 2; ++i) {
      WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
      td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
      td.size = {s.capW, s.capH, 1}, td.format = format_;
      s.tex[i] = wgpuDeviceCreateTexture(d, &td);
      s.view[i] = wgpuTextureCreateView(s.tex[i], nullptr);
    }
    for (int i = 0; i < 4; ++i) {
      if (!s.buf[i]) {
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.size = sizeof(Uniform), bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
        s.buf[i] = wgpuDeviceCreateBuffer(d, &bd);
      }
      WGPUBindGroupEntry e[3];
      for (auto& k : e) k = WGPU_BIND_GROUP_ENTRY_INIT;
      e[0].binding = 0, e[0].buffer = s.buf[i], e[0].size = sizeof(Uniform);
      e[1].binding = 1, e[1].textureView = s.view[i % 2];
      e[2].binding = 2, e[2].sampler = g_->sampler;
      WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
      gd.layout = g_->layout, gd.entryCount = 3, gd.entries = e;
      s.group[i] = wgpuDeviceCreateBindGroup(d, &gd);
    }
  }
  const auto pass = [&](WGPUTextureView to, auto&& what) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = to, ca.loadOp = WGPULoadOp_Clear, ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue = light ? WGPUColor{0.80, 0.81, 0.83, 1} : WGPUColor{0.14, 0.16, 0.19, 1};
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1, rp.colorAttachments = &ca;
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(d, nullptr);
    WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    what(p);
    wgpuRenderPassEncoderEnd(p);
    wgpuRenderPassEncoderRelease(p);
    gpu_.submit(enc);
  };
  // Small, with the frame's own drawing.
  ImDrawData part = *data;
  part.CmdLists.resize(0);
  part.TotalIdxCount = part.TotalVtxCount = 0;
  for (auto* l : lists) part.CmdLists.push_back(l), part.TotalIdxCount += l->IdxBuffer.Size, part.TotalVtxCount += l->VtxBuffer.Size;
  part.FramebufferScale = {float(s.w) / screen.x, float(s.h) / screen.y};
  pass(s.view[0], [&](WGPURenderPassEncoder p) { ImGui_ImplWGPU_RenderDrawData(&part, p); });
  // Then soft: across and down, twice for the frosted one.
  const float sigma = look == Look::Clear ? 1.2f : look == Look::Frosted ? 5.5f : 2.2f;
  const int rounds = look == Look::Frosted ? 2 : 1;
  for (int i = 0; i < rounds * 2; ++i) {
    Uniform u{};
    u.step[i % 2] = 1.f / float(i % 2 ? s.capH : s.capW);
    u.most[0] = float(s.w) / float(s.capW), u.most[1] = float(s.h) / float(s.capH);
    u.sigma = sigma * float(i / 2 + 1), u.colour = i == rounds * 2 - 1 ? 1.5f : 1.f;
    wgpuQueueWriteBuffer(gpu_.queue(), s.buf[i], 0, &u, sizeof u);
    pass(s.view[1 - i % 2], [&](WGPURenderPassEncoder p) {
      wgpuRenderPassEncoderSetViewport(p, 0, 0, float(s.w), float(s.h), 0, 1);
      wgpuRenderPassEncoderSetPipeline(p, g_->pipe);
      wgpuRenderPassEncoderSetBindGroup(p, 0, s.group[i], 0, nullptr);
      wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0);
    });
  }
}

// One pane. `mirror` is where the views are: outside it their picture goes on, turned round at the border.
void Glass::pane(ImDrawList* dl, const Soft& s, ImVec4 b, float round, Look look, bool light, const ImVec4* mirror) const {
  const ImVec2 screen = ImGui::GetIO().DisplaySize;
  const float u = ImGui::GetFontSize() / 17;
  b = {std::max(b.x, 0.f), std::max(b.y, 0.f), std::min(b.z, screen.x), std::min(b.w, screen.y)};
  if (b.z <= b.x || b.w <= b.y) return;
  const ImTextureRef tex{ImTextureID(s.view[0])};
  const auto fold = [](float x, float lo, float hi) {
    if (hi - lo < 8) return x;
    // There and back inside the border, however far out.
    const float w = hi - lo;
    float t = std::fmod(std::fabs(x - lo), 2 * w);
    if (x >= lo && x <= hi) return x;
    if (t > w) t = 2 * w - t;
    return lo + t;
  };
  const auto from = [&](float x, float y) {
    const ImVec2 p = mirror ? ImVec2{fold(x, mirror->x, mirror->z), fold(y, mirror->y, mirror->w)} : ImVec2{x, y};
    return s.uv(p, screen);
  };
  // Cut where the mirrored picture turns.
  std::vector<float> xs{b.x, b.z}, ys{b.y, b.w};
  if (mirror) {
    const float mw = mirror->z - mirror->x, mh = mirror->w - mirror->y;
    if (mw >= 8 && mh >= 8) {
      for (int k = -8; k <= 8; ++k) {
        if (const float x = mirror->x + float(k) * mw; x > b.x && x < b.z) xs.push_back(x);
        if (const float y = mirror->y + float(k) * mh; y > b.y && y < b.w) ys.push_back(y);
      }
      std::sort(xs.begin(), xs.end()), std::sort(ys.begin(), ys.end());
    }
  }
  if (look != Look::Fluted) {
    if (xs.size() == 2 && ys.size() == 2) dl->AddImageRounded(tex, {b.x, b.y}, {b.z, b.w}, from(b.x, b.y), from(b.z, b.w), IM_COL32_WHITE, round);
    else
      for (std::size_t j = 0; j + 1 < ys.size(); ++j)
        for (std::size_t i = 0; i + 1 < xs.size(); ++i) dl->AddImage(tex, {xs[i], ys[j]}, {xs[i + 1], ys[j + 1]}, from(xs[i], ys[j]), from(xs[i + 1], ys[j + 1]));
  } else {
    // Each flute is a small lens: it draws a strip some times its own width together.
    const float w = std::floor(11 * u);
    constexpr int kSlices = 5;
    const auto inset = [&](float x) {
      const float in = std::min(x - b.x, b.z - x);
      return in >= round ? 0.f : round - std::sqrt(std::max(0.f, round * round - (round - in) * (round - in)));
    };
    for (int f = int(std::floor(b.x / w)); float(f) * w < b.z; ++f) {
      const float x0 = float(f) * w, mid = x0 + w / 2;
      for (int k = 0; k < kSlices; ++k) {
        const float a = std::max(b.x, x0 + w * float(k) / kSlices), z = std::min(b.z, x0 + w * float(k + 1) / kSlices);
        if (z <= a) continue;
        const auto bent = [&](float x) { return mid + 2.1f * w * std::sin(3.14159f * ((x - x0) / w - 0.5f)); };
        const float ta = inset(a), tz = inset(z);
        for (std::size_t j = 0; j + 1 < ys.size(); ++j) {
          const float y0a = j == 0 ? ys[j] + ta : ys[j], y0z = j == 0 ? ys[j] + tz : ys[j], y1a = j + 2 == ys.size() ? ys[j + 1] - ta : ys[j + 1], y1z = j + 2 == ys.size() ? ys[j + 1] - tz : ys[j + 1];
          const float ym = (ys[j] + ys[j + 1]) / 2;       // the side of a turning line this piece is on
          const auto near = [&](float x, float y) { return from(x, std::clamp(y, std::min(ys[j], ym) , std::max(ys[j + 1], ym))); };
          dl->AddImageQuad(tex, {a, y0a}, {z, y0z}, {z, y1z}, {a, y1a}, near(bent(a), y0a), near(bent(z), y0z), near(bent(z), y1z), near(bent(a), y1a));
        }
        // Light on the left side of each flute, shade on the right.
        const float t = (float(k) + 0.5f) / kSlices, lit = std::max(0.f, 1 - std::fabs(t - 0.22f) * 4), dim = std::max(0.f, (t - 0.55f) * 2.2f);
        const auto over = [&](float amount, int c) {
          if (amount > 0.02f) dl->AddRectFilled({a, b.y + ta}, {z, b.w - ta}, IM_COL32(c, c, c, int(255 * amount)));
        };
        over(lit * (light ? 0.34f : 0.13f), 255), over(dim * (light ? 0.13f : 0.26f), 0);
      }
    }
  }
}

void Glass::draw(ImDrawData* data, WGPUTextureView target, int w, int h, Look look, bool light) {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  std::unordered_map<const ImDrawList*, const ImGuiWindow*> of;
  for (auto* k : g.Windows) of[k->DrawList] = k->RootWindow ? k->RootWindow : k;
  if (!plain_) plain_ = std::make_unique<ImDrawList>(ImGui::GetDrawListSharedData());
  plain_->_ResetForNewFrame();
  plain_->PushTexture(ImGui::GetIO().Fonts->TexRef);
  plain_->PushClipRectFullScreen();
  ImVec4 span{1e9f, 1e9f, -1e9f, -1e9f};
  bool floats = false;
  const ImGuiWindow* last = nullptr;
  for (auto* l : data->CmdLists) {
    const auto i = of.find(l);
    if (i == of.end()) continue;
    const Kind k = kindOf(i->second);
    if (k == Kind::View) {
      // Its picture alone, without the titles and marks on it: their mirrored words would only disturb.
      for (auto& c : l->CmdBuffer) {
        if (c.ElemCount != 6 || c.UserCallback || !c.TexRef._TexID || c.TexRef.GetTexID() == ImGui::GetIO().Fonts->TexRef.GetTexID()) continue;
        ImDrawVert v[4];
        const ImDrawIdx* at = l->IdxBuffer.Data + c.IdxOffset;
        const int pick[4] = {0, 1, 2, 5};
        for (int q = 0; q < 4; ++q) v[q] = l->VtxBuffer[int(c.VtxOffset + at[pick[q]])];
        plain_->PushClipRect({c.ClipRect.x, c.ClipRect.y}, {c.ClipRect.z, c.ClipRect.w});
        plain_->AddImageQuad(c.TexRef, v[0].pos, v[1].pos, v[2].pos, v[3].pos, v[0].uv, v[1].uv, v[2].uv, v[3].uv);
        plain_->PopClipRect();
      }
      const ImGuiWindow* v = i->second;
      if (v != last) span = {std::min(span.x, v->Pos.x), std::min(span.y, v->Pos.y), std::max(span.z, v->Pos.x + v->Size.x), std::max(span.w, v->Pos.y + v->Size.y)};
    }
    floats = floats || k == Kind::Floating;
    last = i->second;
  }
  std::size_t used = 0;
  const auto sheet = [&]() -> ImDrawList* {
    if (used == own_.size()) own_.push_back(std::make_unique<ImDrawList>(ImGui::GetDrawListSharedData()));
    ImDrawList* dl = own_[used++].get();
    dl->_ResetForNewFrame();
    dl->PushTexture(ImGui::GetIO().Fonts->TexRef);
    dl->PushClipRectFullScreen();
    return dl;
  };
  std::vector<ImDrawList*> order;
  const auto lay = [&](Kind upTo) {
    order.clear();
    used = 0;
    const ImGuiWindow* before = nullptr;
    for (auto* l : data->CmdLists) {
      const auto i = of.find(l);
      if (i == of.end()) {                               // drawn over or under all windows
        if (upTo == Kind::Floating || l->_OwnerName == nullptr || std::string(l->_OwnerName).find("Fore") == std::string::npos) order.push_back(l);
        continue;
      }
      const ImGuiWindow* k = i->second;
      const Kind kind = kindOf(k);
      if (kind == Kind::Floating && upTo != Kind::Floating) continue;
      if (k != before && (kind == Kind::Docked || kind == Kind::Floating)) {
        ImDrawList* dl = sheet();
        const ImVec4 box{k->Pos.x, k->Pos.y, k->Pos.x + k->Size.x, k->Pos.y + k->Size.y};
        pane(dl, kind == Kind::Docked ? *views_ : *all_, box, kind == Kind::Docked ? 0.f : k->WindowRounding, look, light, kind == Kind::Docked ? &span : nullptr);
        dl->_PopUnusedDrawCmd();
        order.push_back(dl);
      }
      before = k;
      order.push_back(l);
    }
  };
  if (span.z <= span.x) span = {0, 0, data->DisplaySize.x, data->DisplaySize.y};
  // A little daylight from one side and warmth from the other, or grey views would make grey glass.
  const ImVec2 mid{(span.x + span.z) / 2, (span.y + span.w) / 2};
  const auto tint = [&](int r, int g2, int b, int a) { return IM_COL32(r, g2, b, light ? a : a * 2 / 3); };
  const ImU32 cool = tint(70, 140, 255, 64), cool0 = tint(70, 140, 255, 0), warm = tint(255, 140, 60, 56), warm0 = tint(255, 140, 60, 0);
  plain_->AddRectFilledMultiColor({span.x, span.y}, {mid.x, span.w}, cool, cool0, cool0, tint(70, 140, 255, 30));
  plain_->AddRectFilledMultiColor({mid.x, span.y}, {span.z, span.w}, warm0, tint(255, 140, 60, 30), warm, warm0);
  plain_->_PopUnusedDrawCmd();
  (void)mid;
  fill(*views_, data, {plain_.get()}, look, light);
  if (floats) {
    lay(Kind::Docked);
    fill(*all_, data, order, look, light);
  }
  lay(Kind::Floating);
  ImDrawData full = *data;
  full.CmdLists.resize(0);
  full.TotalIdxCount = full.TotalVtxCount = 0;
  for (auto* l : order) full.CmdLists.push_back(l), full.TotalIdxCount += l->IdxBuffer.Size, full.TotalVtxCount += l->VtxBuffer.Size;
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = target, ca.loadOp = WGPULoadOp_Clear, ca.storeOp = WGPUStoreOp_Store;
  ca.clearValue = {0.12, 0.12, 0.13, 1};
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1, rp.colorAttachments = &ca;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  ImGui_ImplWGPU_RenderDrawData(&full, p);
  wgpuRenderPassEncoderEnd(p);
  wgpuRenderPassEncoderRelease(p);
  gpu_.submit(enc);
  (void)w, (void)h;
}

}  // namespace ak::app
