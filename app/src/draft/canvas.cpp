#include "canvas.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace ak::app {

using namespace ak::draft;

namespace {
constexpr std::uint32_t kSlots = 256, kStride = 256;
constexpr std::uint32_t kSamples = 4;

struct Uniform {
  float shift[2], scale, extra;
  float size[2], dash, tint;
  float color[4];
};

const char* kShader = R"(
struct U { shift : vec2f, scale : f32, extra : f32, size : vec2f, dash : f32, tint : f32, color : vec4f };
@group(0) @binding(0) var<uniform> u : U;
struct V { @builtin(position) pos : vec4f, @location(0) color : vec4f, @location(1) side : vec3f };

@vertex fn vs(@builtin(vertex_index) i : u32, @location(0) a : vec4f, @location(1) b : vec4f, @location(2) color : vec4f, @location(3) width : f32) -> V {
  var o : V;
  o.color = select(color, vec4f(u.color.rgb, u.color.a * color.a), u.tint > 0.5);
  let p0 = vec2f(a.x, -a.y) * u.scale + u.shift;
  let p1 = vec2f(a.z, -a.w) * u.scale + u.shift;
  var q : vec2f;
  if (width > 0.0) {
    let hw = (max(width, 1.0) + u.extra) * 0.5 + 0.5;
    var d = p1 - p0;
    let l = length(d);
    if (l > 1e-6) { d = d / l; } else { d = vec2f(1.0, 0.0); }
    let n = vec2f(-d.y, d.x);
    let end = select(0.0, 1.0, i == 1u || i == 2u || i == 4u);
    let across = select(-1.0, 1.0, i == 2u || i == 4u || i == 5u);
    let cap = hw - 0.5;
    q = mix(p0 - d * cap * 0.5, p1 + d * cap * 0.5, end) + n * across * hw;
    o.side = vec3f(across * hw, hw, mix(0.0, l, end));
  } else {
    let p2 = vec2f(b.x, -b.y) * u.scale + u.shift;
    let p3 = vec2f(b.z, -b.w) * u.scale + u.shift;
    let k = array<vec2f, 6>(p0, p1, p2, p0, p2, p3);
    q = k[i];
    o.side = vec3f(0.0, 9.0, 0.0);
  }
  o.pos = vec4f(q.x / u.size.x * 2.0 - 1.0, 1.0 - q.y / u.size.y * 2.0, 0.0, 1.0);
  return o;
}
@fragment fn fs(v : V) -> @location(0) vec4f {
  let cover = clamp(v.side.y - abs(v.side.x), 0.0, 1.0);
  if (u.dash > 0.5 && v.side.y < 9.0 && fract(v.side.z / 9.0) > 0.6) { discard; }
  return vec4f(v.color.rgb, v.color.a * cover);
}
)";
}  // namespace

Canvas::Canvas(render::Gpu& g) : gpu_(g) {
  WGPUDevice d = g.device();
  WGPUShaderModule sm = g.shader(kShader, "draft lines");

  WGPUBindGroupLayoutEntry le = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
  le.binding = 0;
  le.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
  le.buffer.type = WGPUBufferBindingType_Uniform;
  le.buffer.hasDynamicOffset = true;
  le.buffer.minBindingSize = sizeof(Uniform);
  WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  ld.entryCount = 1;
  ld.entries = &le;
  layout_ = wgpuDeviceCreateBindGroupLayout(d, &ld);

  WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
  bd.size = kSlots * kStride;
  bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
  uniforms_ = wgpuDeviceCreateBuffer(d, &bd);
  WGPUBindGroupEntry ge = WGPU_BIND_GROUP_ENTRY_INIT;
  ge.binding = 0;
  ge.buffer = uniforms_;
  ge.size = sizeof(Uniform);
  WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  gd.layout = layout_;
  gd.entryCount = 1;
  gd.entries = &ge;
  group_ = wgpuDeviceCreateBindGroup(d, &gd);

  WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pl.bindGroupLayoutCount = 1;
  pl.bindGroupLayouts = &layout_;
  WGPUPipelineLayout pll = wgpuDeviceCreatePipelineLayout(d, &pl);

  WGPUVertexAttribute at[4];
  for (auto& a : at) a = WGPU_VERTEX_ATTRIBUTE_INIT;
  at[0].format = WGPUVertexFormat_Float32x4, at[0].offset = 0, at[0].shaderLocation = 0;
  at[1].format = WGPUVertexFormat_Float32x4, at[1].offset = 16, at[1].shaderLocation = 1;
  at[2].format = WGPUVertexFormat_Unorm8x4, at[2].offset = 32, at[2].shaderLocation = 2;
  at[3].format = WGPUVertexFormat_Float32, at[3].offset = 36, at[3].shaderLocation = 3;
  WGPUVertexBufferLayout vb = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  vb.arrayStride = sizeof(Piece);
  vb.stepMode = WGPUVertexStepMode_Instance;
  vb.attributeCount = 4;
  vb.attributes = at;

  WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
  blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
  blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
  blend.color.operation = WGPUBlendOperation_Add;
  blend.alpha.srcFactor = WGPUBlendFactor_One;
  blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
  blend.alpha.operation = WGPUBlendOperation_Add;
  WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
  ct.format = WGPUTextureFormat_RGBA8Unorm;
  ct.blend = &blend;
  WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
  fs.module = sm;
  fs.entryPoint = render::sv("fs");
  fs.targetCount = 1;
  fs.targets = &ct;
  WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  pd.layout = pll;
  pd.vertex.module = sm;
  pd.vertex.entryPoint = render::sv("vs");
  pd.vertex.bufferCount = 1;
  pd.vertex.buffers = &vb;
  pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
  pd.multisample.count = kSamples;
  pd.fragment = &fs;
  pipe_ = wgpuDeviceCreateRenderPipeline(d, &pd);
  wgpuPipelineLayoutRelease(pll);
  wgpuShaderModuleRelease(sm);
}

Canvas::~Canvas() {
  if (colorView_) wgpuTextureViewRelease(colorView_);
  if (resolveView_) wgpuTextureViewRelease(resolveView_);
  if (color_) wgpuTextureRelease(color_);
  if (resolve_) wgpuTextureRelease(resolve_);
  if (group_) wgpuBindGroupRelease(group_);
  if (uniforms_) wgpuBufferRelease(uniforms_);
  if (layout_) wgpuBindGroupLayoutRelease(layout_);
  if (pipe_) wgpuRenderPipelineRelease(pipe_);
}

void Canvas::resize(int w, int h) {
  if (w == w_ && h == h_) return;
  if (colorView_) wgpuTextureViewRelease(colorView_), wgpuTextureRelease(color_);
  if (resolveView_) wgpuTextureViewRelease(resolveView_), wgpuTextureRelease(resolve_);
  w_ = w;
  h_ = h;
  fresh_ = true;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {std::uint32_t(w), std::uint32_t(h), 1};
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_RenderAttachment;
  td.sampleCount = kSamples;
  color_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc;
  td.sampleCount = 1;
  resolve_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  colorView_ = wgpuTextureCreateView(color_, nullptr);
  resolveView_ = wgpuTextureCreateView(resolve_, nullptr);
}

void Canvas::upload(Batch& b, const std::vector<Piece>& p, P2 origin) {
  b.version = ++versions_;
  b.count = std::uint32_t(p.size());
  b.origin = origin;
  if (p.empty()) return;
  const std::uint64_t bytes = p.size() * sizeof(Piece);
  if (bytes > b.capacity) {
    if (b.buffer) wgpuBufferRelease(b.buffer);
    b.capacity = std::max<std::uint64_t>(bytes + bytes / 4, 4096) / 4 * 4;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = b.capacity;
    bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
    b.buffer = wgpuDeviceCreateBuffer(gpu_.device(), &bd);
  }
  wgpuQueueWriteBuffer(gpu_.queue(), b.buffer, 0, p.data(), bytes);
}

void Canvas::begin(int w, int h, std::uint32_t bg) {
  resize(std::max(w, 1), std::max(h, 1));
  calls_.clear();
  background_ = bg;
}
void Canvas::draw(const Batch& b, const Placement& at, const Ink& ink) {
  if (b.count && calls_.size() < kSlots) calls_.push_back({&b, b.version, at, ink});
}

void Canvas::end() {
  if (!fresh_ && calls_ == shown_ && background_ == shownBackground_) return;
  fresh_ = false;
  shown_ = calls_;
  shownBackground_ = background_;
  const std::uint32_t bg = background_;
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = colorView_;
  ca.resolveTarget = resolveView_;
  ca.loadOp = WGPULoadOp_Clear;
  ca.storeOp = WGPUStoreOp_Discard;
  ca.clearValue = {(bg >> 16 & 255) / 255.0, (bg >> 8 & 255) / 255.0, (bg & 255) / 255.0, 1};
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &ca;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  wgpuRenderPassEncoderSetPipeline(pass, pipe_);
  std::uint32_t slot = 0;
  for (auto& c : calls_) {
    const Batch& b = *c.b;
    const Placement& at = c.at;
    Uniform u{};
    u.scale = float(1 / at.pixel);
    u.shift[0] = float(at.x + (b.origin.x - at.center.x) / at.pixel);
    u.shift[1] = float(at.y - (b.origin.y - at.center.y) / at.pixel);
    u.size[0] = float(w_);
    u.size[1] = float(h_);
    u.extra = c.ink.extra;
    u.dash = c.ink.dash ? 1.f : 0.f;
    u.tint = c.ink.tint ? 1.f : 0.f;
    for (int i = 0; i < 4; ++i) u.color[i] = float(c.ink.color >> (8 * i) & 255) / 255.f;
    const std::uint32_t off = slot++ * kStride;
    wgpuQueueWriteBuffer(gpu_.queue(), uniforms_, off, &u, sizeof u);
    if (at.cw > 0) {
      int x0 = std::clamp(at.cx, 0, w_), y0 = std::clamp(at.cy, 0, h_), x1 = std::clamp(at.cx + at.cw, 0, w_), y1 = std::clamp(at.cy + at.ch, 0, h_);
      if (x1 <= x0 || y1 <= y0) continue;
      wgpuRenderPassEncoderSetScissorRect(pass, std::uint32_t(x0), std::uint32_t(y0), std::uint32_t(x1 - x0), std::uint32_t(y1 - y0));
    } else wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, std::uint32_t(w_), std::uint32_t(h_));
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group_, 1, &off);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, b.buffer, 0, std::uint64_t(b.count) * sizeof(Piece));
    wgpuRenderPassEncoderDraw(pass, 6, b.count, 0, 0);
  }
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
  wgpuQueueSubmit(gpu_.queue(), 1, &cb);
  wgpuCommandBufferRelease(cb);
  wgpuCommandEncoderRelease(enc);
}

void Scene::update(Canvas& c, const MemDb& db, const std::string& space, const Placement& v, int w, int h, const Settings& s, bool now) {
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  if (v.pixel != lastPixel_) restless_ = t, lastPixel_ = v.pixel;
  const bool resting = now || t - restless_ > 0.12;
  P2 half{std::max(v.x, w - v.x) * v.pixel, std::max(v.y, h - v.y) * v.pixel};
  Box2 seen{v.center - half, v.center + half};

  const bool first = builtChange_ == 0;
  bool detail = first || !(settings_ == s) || db.tablesRev() != builtTables_;
  // Curves, dashes and letters are cut for one scale; redo them when the view has moved far from it.
  double r = v.pixel / opt_.pixel;
  if (r < 0.34 || r > 4) detail |= resting || r < 0.02 || r > 200;
  if (!whole_ && !region_.contains(seen)) detail = true;
  if (!detail && db.change() == builtChange_ && db.hidden.size() == builtHidden_) return;

  auto& order = db.orderOf(space);
  if (detail) {
    cache_.clear();
    settings_ = s;
    opt_.pixel = v.pixel;
    opt_.background = s.background;
    opt_.lineweights = s.lineweights;
    opt_.pixelsPerMm = s.pixelsPerMm;
    opt_.ltscale = s.ltscale;
    opt_.frozen = s.frozen;
    opt_.plotting = s.plotting;
    Box2 all;
    for (Id i : order) if (auto ty = db.get(i)->type; ty != EType::XLine && ty != EType::Ray) all.add(db.box(i));
    double span = all.valid() ? std::max(all.hi.x - all.lo.x, all.hi.y - all.lo.y) : 0;
    // Close up on a large drawing, only the neighbourhood is prepared.
    whole_ = span / v.pixel < 16000;
    Box2 near{seen.center() - (seen.hi - seen.lo) * 1.25, seen.center() + (seen.hi - seen.lo) * 1.25};
    region_ = near;
    if (whole_ && all.valid()) region_.add(all);
    opt_.clip = region_.grown(std::max(region_.hi.x - region_.lo.x, region_.hi.y - region_.lo.y) * (whole_ ? 20 : 0));
    // Endless lines must still cross the view after a long pan.
    if (whole_) for (Id i : order) if (auto ty = db.get(i)->type; ty == EType::XLine || ty == EType::Ray) { whole_ = false; break; }
    opt_.origin = region_.center();
  }
  std::vector<Piece> all;
  all.reserve(batch_.count + 1024);
  std::map<std::string, bool> shown;
  for (Id i : order) {
    const Entity& e = *db.get(i);
    auto [k, fresh] = shown.try_emplace(e.props.layer, true);
    if (fresh) { auto* l = db.tables().layer(e.props.layer); k->second = !l || (l->on && !l->frozen); }
    if (!k->second || db.hidden.count(i)) continue;
    if (!whole_ && !db.box(i).overlaps(region_)) continue;
    auto& q = cache_[i];
    if (q.rev != db.rev(i)) {
      q.rev = db.rev(i);
      q.p.clear();
      display(e, db.tables(), opt_, q.p);
    }
    all.insert(all.end(), q.p.begin(), q.p.end());
  }
  builtChange_ = db.change();
  builtTables_ = db.tablesRev();
  builtHidden_ = db.hidden.size();
  c.upload(batch_, all, opt_.origin);
}

}  // namespace ak::app
