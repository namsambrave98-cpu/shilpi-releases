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
  float turn[2], spare[2];
};

const char* kShader = R"(
struct U { shift : vec2f, scale : f32, extra : f32, size : vec2f, dash : f32, tint : f32, color : vec4f, turn : vec2f, spare : vec2f };
@group(0) @binding(0) var<uniform> u : U;
struct V { @builtin(position) pos : vec4f, @location(0) color : vec4f, @location(1) side : vec3f };

fn place(p : vec2f) -> vec2f {
  let q = vec2f(u.turn.x * p.x + u.turn.y * p.y, u.turn.x * p.y - u.turn.y * p.x);
  return vec2f(q.x, -q.y) * u.scale + u.shift;
}
@vertex fn vs(@builtin(vertex_index) i : u32, @location(0) a : vec4f, @location(1) b : vec4f, @location(2) color : vec4f, @location(3) width : f32) -> V {
  var o : V;
  o.color = select(color, vec4f(u.color.rgb, u.color.a * color.a), u.tint > 0.5);
  let p0 = place(a.xy);
  let p1 = place(a.zw);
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
    let p2 = place(b.xy);
    let p3 = place(b.zw);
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

// Pictures
@group(1) @binding(0) var pic : texture_2d<f32>;
@group(1) @binding(1) var smp : sampler;
struct P { @builtin(position) pos : vec4f, @location(0) uv : vec2f };
@vertex fn pvs(@location(0) p : vec4f) -> P {
  let q = place(p.xy);
  var o : P;
  o.pos = vec4f(q.x / u.size.x * 2.0 - 1.0, 1.0 - q.y / u.size.y * 2.0, 0.0, 1.0);
  o.uv = p.zw;
  return o;
}
@fragment fn pfs(v : P) -> @location(0) vec4f { return textureSample(pic, smp, v.uv); }

// The picture kept from before, dot for dot
@vertex fn uvs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
  return vec4f(select(-1.0, 3.0, i == 1u), select(-1.0, 3.0, i == 2u), 0.0, 1.0);
}
@fragment fn ufs(@builtin(position) at : vec4f) -> @location(0) vec4f { return textureLoad(pic, vec2i(at.xy), 0); }
)";
}  // namespace

Canvas::Canvas(render::Gpu& g) : gpu_(g) {}

void Canvas::make() {
  if (layout_) return;
  WGPUDevice d = gpu_.device();
  WGPUShaderModule sm = gpu_.shader(kShader, "draft lines");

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
  // Areas are numbered in a hidden layer; what is drawn inside one asks for its number.
  WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
  ds.format = WGPUTextureFormat_Stencil8;
  ds.stencilFront = ds.stencilBack = WGPU_STENCIL_FACE_STATE_INIT;
  pd.depthStencil = &ds;
  auto when = [&](int k) {
    ds.stencilFront.compare = k == 1 ? WGPUCompareFunction_Equal : WGPUCompareFunction_Always;
    ds.stencilFront.passOp = k == 2 ? WGPUStencilOperation_Replace : WGPUStencilOperation_Keep;
    ds.stencilFront.failOp = ds.stencilFront.depthFailOp = WGPUStencilOperation_Keep;
    ds.stencilBack = ds.stencilFront;
    ct.writeMask = k == 2 ? WGPUColorWriteMask_None : WGPUColorWriteMask_All;
  };
  for (int k = 0; k < 3; ++k) when(k), pipe_[k] = wgpuDeviceCreateRenderPipeline(d, &pd);
  wgpuPipelineLayoutRelease(pll);

  // Pictures: the same uniforms, and one texture at a time.
  WGPUBindGroupLayoutEntry pe[2];
  for (auto& e : pe) e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, e.visibility = WGPUShaderStage_Fragment;
  pe[0].binding = 0;
  pe[0].texture.sampleType = WGPUTextureSampleType_Float;
  pe[0].texture.viewDimension = WGPUTextureViewDimension_2D;
  pe[1].binding = 1;
  pe[1].sampler.type = WGPUSamplerBindingType_Filtering;
  ld.entryCount = 2;
  ld.entries = pe;
  picLayout_ = wgpuDeviceCreateBindGroupLayout(d, &ld);
  const WGPUBindGroupLayout both[2] = {layout_, picLayout_};
  pl.bindGroupLayoutCount = 2;
  pl.bindGroupLayouts = both;
  pll = wgpuDeviceCreatePipelineLayout(d, &pl);
  WGPUVertexAttribute pa = WGPU_VERTEX_ATTRIBUTE_INIT;
  pa.format = WGPUVertexFormat_Float32x4;
  WGPUVertexBufferLayout pb = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  pb.arrayStride = 16;
  pb.stepMode = WGPUVertexStepMode_Vertex;
  pb.attributeCount = 1;
  pb.attributes = &pa;
  fs.entryPoint = render::sv("pfs");
  pd.layout = pll;
  pd.vertex.entryPoint = render::sv("pvs");
  pd.vertex.buffers = &pb;
  for (int k = 0; k < 2; ++k) when(k), picPipe_[k] = wgpuDeviceCreateRenderPipeline(d, &pd);
  fs.entryPoint = render::sv("ufs");
  pd.vertex.entryPoint = render::sv("uvs");
  pd.vertex.bufferCount = 0;
  pd.vertex.buffers = nullptr;
  when(0);
  under_ = wgpuDeviceCreateRenderPipeline(d, &pd);
  wgpuPipelineLayoutRelease(pll);
  wgpuShaderModuleRelease(sm);
  WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
  sd.magFilter = WGPUFilterMode_Linear;
  sd.minFilter = WGPUFilterMode_Linear;
  sd.mipmapFilter = WGPUMipmapFilterMode_Linear;
  sampler_ = wgpuDeviceCreateSampler(d, &sd);
}

void Canvas::forgetPictures() {
  for (auto& [n, t] : textures_) {
    if (t.group) wgpuBindGroupRelease(t.group);
    if (t.texture) wgpuTextureRelease(t.texture);
  }
  textures_.clear();
  fresh_ = true;
}

const Canvas::Tex& Canvas::texture(const std::string& file) {
  auto [it, fresh] = textures_.try_emplace(file);
  if (!fresh) return it->second;
  auto b = loadBitmap(file);
  if (!b || b->w < 1 || b->h < 1) return it->second;
  // Half the size, again and again: for looking from far away, and for pictures larger than the graphics card takes.
  auto half = [](const Bitmap& q) {
    Bitmap o;
    o.w = std::max(1, q.w / 2);
    o.h = std::max(1, q.h / 2);
    o.rgba.resize(std::size_t(o.w) * std::size_t(o.h) * 4);
    for (int y = 0; y < o.h; ++y) for (int x = 0; x < o.w; ++x) {
      int sum[4] = {0, 0, 0, 0};
      for (int k = 0; k < 4; ++k) {
        const int sx = std::min(2 * x + (k & 1), q.w - 1), sy = std::min(2 * y + (k >> 1), q.h - 1);
        const auto* p = &q.rgba[(std::size_t(sy) * std::size_t(q.w) + std::size_t(sx)) * 4];
        for (int c = 0; c < 4; ++c) sum[c] += p[c];
      }
      auto* p = &o.rgba[(std::size_t(y) * std::size_t(o.w) + std::size_t(x)) * 4];
      for (int c = 0; c < 4; ++c) p[c] = std::uint8_t((sum[c] + 2) / 4);
    }
    return o;
  };
  while (b->w > 8192 || b->h > 8192) *b = half(*b);
  std::uint32_t levels = 1;
  for (int m = std::max(b->w, b->h); m > 1; m /= 2) ++levels;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {std::uint32_t(b->w), std::uint32_t(b->h), 1};
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
  td.mipLevelCount = levels;
  Tex& t = it->second;
  t.texture = wgpuDeviceCreateTexture(gpu_.device(), &td);
  Bitmap now = std::move(*b);
  for (std::uint32_t l = 0; l < levels; ++l) {
    if (l) now = half(now);
    WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    to.texture = t.texture;
    to.mipLevel = l;
    WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    lay.bytesPerRow = std::uint32_t(now.w) * 4;
    lay.rowsPerImage = std::uint32_t(now.h);
    WGPUExtent3D ex{std::uint32_t(now.w), std::uint32_t(now.h), 1};
    wgpuQueueWriteTexture(gpu_.queue(), &to, now.rgba.data(), now.rgba.size(), &lay, &ex);
  }
  WGPUTextureView v = wgpuTextureCreateView(t.texture, nullptr);
  WGPUBindGroupEntry ge[2];
  for (auto& e : ge) e = WGPU_BIND_GROUP_ENTRY_INIT;
  ge[0].binding = 0;
  ge[0].textureView = v;
  ge[1].binding = 1;
  ge[1].sampler = sampler_;
  WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  gd.layout = picLayout_;
  gd.entryCount = 2;
  gd.entries = ge;
  t.group = wgpuDeviceCreateBindGroup(gpu_.device(), &gd);
  wgpuTextureViewRelease(v);
  return t;
}

Canvas::~Canvas() {
  forgetPictures();
  if (sampler_) wgpuSamplerRelease(sampler_);
  for (auto p : picPipe_) if (p) wgpuRenderPipelineRelease(p);
  if (picLayout_) wgpuBindGroupLayoutRelease(picLayout_);
  if (colorView_) wgpuTextureViewRelease(colorView_);
  if (resolveView_) wgpuTextureViewRelease(resolveView_);
  if (color_) wgpuTextureRelease(color_);
  if (resolve_) wgpuTextureRelease(resolve_);
  if (stillGroup_) wgpuBindGroupRelease(stillGroup_);
  if (stillView_) wgpuTextureViewRelease(stillView_), wgpuTextureRelease(still_);
  if (under_) wgpuRenderPipelineRelease(under_);
  if (group_) wgpuBindGroupRelease(group_);
  if (uniforms_) wgpuBufferRelease(uniforms_);
  if (layout_) wgpuBindGroupLayoutRelease(layout_);
  for (auto p : pipe_) if (p) wgpuRenderPipelineRelease(p);
  if (areasView_) wgpuTextureViewRelease(areasView_), wgpuTextureRelease(areas_);
}

void Canvas::resize(int w, int h) {
  if (w == w_ && h == h_) return;
  if (colorView_) wgpuTextureViewRelease(colorView_), wgpuTextureRelease(color_);
  if (resolveView_) wgpuTextureViewRelease(resolveView_), wgpuTextureRelease(resolve_);
  if (areasView_) wgpuTextureViewRelease(areasView_), wgpuTextureRelease(areas_);
  if (stillGroup_) wgpuBindGroupRelease(stillGroup_);
  if (stillView_) wgpuTextureViewRelease(stillView_), wgpuTextureRelease(still_);
  w_ = w;
  h_ = h;
  fresh_ = true;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {std::uint32_t(w), std::uint32_t(h), 1};
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_RenderAttachment;
  td.sampleCount = kSamples;
  color_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  td.format = WGPUTextureFormat_Stencil8;
  areas_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  areasView_ = wgpuTextureCreateView(areas_, nullptr);
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc;
  td.sampleCount = 1;
  resolve_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  colorView_ = wgpuTextureCreateView(color_, nullptr);
  resolveView_ = wgpuTextureCreateView(resolve_, nullptr);
  still_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  stillView_ = wgpuTextureCreateView(still_, nullptr);
  shows_ = resolveView_;
  WGPUBindGroupEntry be[2] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
  be[0].binding = 0;
  be[0].textureView = stillView_;
  be[1].binding = 1;
  be[1].sampler = sampler_;
  WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  gd.layout = picLayout_;
  gd.entryCount = 2;
  gd.entries = be;
  stillGroup_ = wgpuDeviceCreateBindGroup(gpu_.device(), &gd);
}

void Canvas::upload(Batch& b, const std::vector<Piece>& p, P2 origin, const std::vector<Picture>& pictures, const std::string& folder) {
  std::vector<std::pair<std::size_t, std::size_t>> all;
  if (!p.empty()) all = {{0, p.size()}};
  upload(b, p.size(), all, p, origin, pictures, folder);
}

void Canvas::upload(Batch& b, std::size_t total, const std::vector<std::pair<std::size_t, std::size_t>>& runs, const std::vector<Piece>& p,
                    P2 origin, const std::vector<Picture>& pictures, const std::string& folder) {
  make();
  b.version = ++versions_;
  b.count = std::uint32_t(total);
  b.origin = origin;
  b.pictures.clear();
  std::vector<float> q;
  for (auto& k : pictures) {
    const std::string f = findFile(k.file, folder);
    if (f.empty() || !texture(f).group) continue;
    Batch::Sheet sh{f, std::uint32_t(q.size() / 4), 0, std::uint32_t(k.after)};
    for (std::size_t i = 0; i < k.at.size() && i < k.uv.size(); ++i)
      for (int c : {0, 1, 2, 0, 2, 3}) {
        const P2 a = k.at[i][std::size_t(c)], u = k.uv[i][std::size_t(c)];
        q.insert(q.end(), {float(a.x), float(a.y), float(u.x), float(u.y)});
      }
    sh.count = std::uint32_t(q.size() / 4) - sh.first;
    if (sh.count) b.pictures.push_back(sh);
  }
  if (!q.empty()) {
    const std::uint64_t bytes = q.size() * sizeof(float);
    if (bytes > b.cornerCapacity) {
      if (b.corners) wgpuBufferRelease(b.corners);
      b.cornerCapacity = bytes;
      WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
      bd.size = bytes;
      bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
      b.corners = wgpuDeviceCreateBuffer(gpu_.device(), &bd);
    }
    wgpuQueueWriteBuffer(gpu_.queue(), b.corners, 0, q.data(), bytes);
  }
  if (!total) return;
  const std::uint64_t bytes = total * sizeof(Piece);
  if (bytes > b.capacity) {             // only ever when the whole list is sent
    if (b.buffer) wgpuBufferRelease(b.buffer);
    b.capacity = std::max<std::uint64_t>(bytes + bytes / 4, 4096) / 4 * 4;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = b.capacity;
    bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
    b.buffer = wgpuDeviceCreateBuffer(gpu_.device(), &bd);
  }
  std::size_t taken = 0;
  for (auto& [at, n] : runs) {
    wgpuQueueWriteBuffer(gpu_.queue(), b.buffer, at * sizeof(Piece), p.data() + taken, n * sizeof(Piece));
    taken += n;
  }
}

void Canvas::begin(int w, int h, std::uint32_t bg) {
  make();
  stills_ = std::size_t(-1);
  resize(std::max(w, 1), std::max(h, 1));
  calls_.clear();
  background_ = bg;
  inside_ = areaCount_ = 0;
}
void Canvas::draw(const Batch& b, const Placement& at, const Ink& ink) {
  if ((b.count || !b.pictures.empty()) && calls_.size() < kSlots) calls_.push_back({&b, b.version, at, ink, inside_, false});
}
void Canvas::within(const Batch& area, const Placement& at) {
  inside_ = areaCount_ = areaCount_ % 255 + 1;
  if (calls_.size() < kSlots) calls_.push_back({&area, area.version, at, {}, inside_, true});
}

void Canvas::end() {
  const std::size_t stills = std::min(stills_, calls_.size());
  if (!fresh_ && calls_ == shown_ && background_ == shownBackground_) return;
  const bool same = !fresh_ && background_ == shownBackground_ && kept_.size() == stills && std::equal(kept_.begin(), kept_.end(), calls_.begin());
  fresh_ = false;
  if (!same) {
    kept_.assign(calls_.begin(), calls_.begin() + std::ptrdiff_t(stills));
    paint(stillView_, 0, stills, false);
  }
  shows_ = stillView_;
  if (stills < calls_.size()) paint(resolveView_, stills, calls_.size(), true), shows_ = resolveView_;
  shown_ = calls_;
  shownBackground_ = background_;
}

void Canvas::paint(WGPUTextureView into, std::size_t from, std::size_t to, bool overStill) {
  const std::uint32_t bg = background_;
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = colorView_;
  ca.resolveTarget = into;
  ca.loadOp = WGPULoadOp_Clear;
  ca.storeOp = WGPUStoreOp_Discard;
  ca.clearValue = {(bg >> 16 & 255) / 255.0, (bg >> 8 & 255) / 255.0, (bg & 255) / 255.0, 1};
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &ca;
  WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
  da.view = areasView_;
  da.stencilLoadOp = WGPULoadOp_Clear;
  da.stencilStoreOp = WGPUStoreOp_Discard;
  da.stencilClearValue = 0;
  rp.depthStencilAttachment = &da;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  if (overStill) {
    const std::uint32_t none = 0;
    wgpuRenderPassEncoderSetPipeline(pass, under_);
    wgpuRenderPassEncoderSetStencilReference(pass, 0);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group_, 1, &none);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, stillGroup_, 0, nullptr);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
  }
  for (std::size_t n = from; n < to; ++n) {
    const Call& c = calls_[n];
    const Batch& b = *c.b;
    const Placement& at = c.at;
    Uniform u{};
    u.scale = float(1 / at.pixel);
    const double cs = std::cos(at.angle), sn = std::sin(at.angle);
    const P2 off = b.origin - at.center;
    u.shift[0] = float(at.x + (cs * off.x + sn * off.y) / at.pixel);
    u.shift[1] = float(at.y - (cs * off.y - sn * off.x) / at.pixel);
    u.turn[0] = float(cs);
    u.turn[1] = float(sn);
    u.size[0] = float(w_);
    u.size[1] = float(h_);
    u.extra = c.ink.extra;
    u.dash = c.ink.dash ? 1.f : 0.f;
    u.tint = c.ink.tint ? 1.f : 0.f;
    for (int i = 0; i < 4; ++i) u.color[i] = float(c.ink.color >> (8 * i) & 255) / 255.f;
    const std::uint32_t slotAt = std::uint32_t(n) * std::uint32_t(kStride);
    wgpuQueueWriteBuffer(gpu_.queue(), uniforms_, slotAt, &u, sizeof u);
    if (at.cw > 0) {
      int x0 = std::clamp(at.cx, 0, w_), y0 = std::clamp(at.cy, 0, h_), x1 = std::clamp(at.cx + at.cw, 0, w_), y1 = std::clamp(at.cy + at.ch, 0, h_);
      if (x1 <= x0 || y1 <= y0) continue;
      wgpuRenderPassEncoderSetScissorRect(pass, std::uint32_t(x0), std::uint32_t(y0), std::uint32_t(x1 - x0), std::uint32_t(y1 - y0));
    } else wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, std::uint32_t(w_), std::uint32_t(h_));
    wgpuRenderPassEncoderSetStencilReference(pass, c.inside);
    const int how = c.area ? 2 : c.inside ? 1 : 0;
    std::uint32_t done = 0;
    auto pieces = [&](std::uint32_t to) {
      if (to = std::min(to, b.count); to <= done) return;
      wgpuRenderPassEncoderSetPipeline(pass, pipe_[how]);
      wgpuRenderPassEncoderSetBindGroup(pass, 0, group_, 1, &slotAt);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 0, b.buffer, 0, std::uint64_t(b.count) * sizeof(Piece));
      wgpuRenderPassEncoderDraw(pass, 6, to - done, 0, done);
      done = to;
    };
    for (auto& p : b.pictures) {
      const Tex& t = texture(p.file);
      if (!t.group) continue;
      pieces(p.after);
      wgpuRenderPassEncoderSetPipeline(pass, picPipe_[how & 1]);
      wgpuRenderPassEncoderSetBindGroup(pass, 0, group_, 1, &slotAt);
      wgpuRenderPassEncoderSetBindGroup(pass, 1, t.group, 0, nullptr);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 0, b.corners, 0, b.cornerCapacity);
      wgpuRenderPassEncoderDraw(pass, p.count, 1, p.first, 0);
    }
    pieces(b.count);
  }
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  gpu_.submit(enc);
}

void Scene::update(Canvas& c, const MemDb& db, const std::string& space, const Placement& v, int w, int h, const Settings& s, bool now) {
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  if (v.pixel != lastPixel_) restless_ = t, lastPixel_ = v.pixel;
  const bool resting = now || t - restless_ > 0.12;
  P2 half{std::max(v.x, w - v.x) * v.pixel, std::max(v.y, h - v.y) * v.pixel};
  if (v.angle != 0) {
    const double c1 = std::fabs(std::cos(v.angle)), s1 = std::fabs(std::sin(v.angle));
    half = {half.x * c1 + half.y * s1, half.x * s1 + half.y * c1};
  }
  Box2 seen{v.center - half, v.center + half};

  const bool first = builtChange_ == 0;
  bool detail = first || !(settings_ == s) || db.tablesRev() != builtTables_;
  // Curves, dashes and letters are cut for one scale; redo them when the view has moved far from it.
  double r = v.pixel / opt_.pixel;
  if (r < 0.6 || r > 4) detail |= resting || r < 0.02 || r > 200;
  if (!whole_ && !region_.contains(seen)) detail = true;
  if (!detail && db.change() == builtChange_ && db.hidden == builtHidden_) return;

  auto& order = db.orderOf(space);
  if (detail) {
    cache_.clear();
    sent_.clear();
    settings_ = s;
    opt_.pixel = v.pixel;
    opt_.background = s.background;
    opt_.lineweights = s.lineweights;
    opt_.pixelsPerMm = s.pixelsPerMm;
    opt_.ltscale = s.ltscale;
    opt_.frozen = s.frozen;
    opt_.folder = s.folder;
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
  std::vector<Span> spans;
  spans.reserve(sent_.size() + 16);
  std::vector<const std::vector<Piece>*> from;
  from.reserve(sent_.size() + 16);
  std::size_t total = 0;
  std::vector<Picture> pics;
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
      q.pictures.clear();
      display(e, db.tables(), opt_, q.p, &q.pictures);
    }
    for (auto pic : q.pictures) pic.after += total, pics.push_back(std::move(pic));
    spans.push_back({i, q.rev, total, q.p.size()});
    from.push_back(&q.p);
    total += q.p.size();
  }
  builtChange_ = db.change();
  builtTables_ = db.tablesRev();
  builtHidden_ = db.hidden;
  // Where the buffer on the graphics card still fits, only the objects that changed or moved in it are sent.
  const bool part = !sent_.empty() && batch_.buffer && total * sizeof(Piece) <= batch_.capacity;
  std::vector<Piece> send;
  std::vector<std::pair<std::size_t, std::size_t>> runs;
  if (part) runs = changedRuns(sent_, spans);
  else if (total) runs = {{0, total}};
  std::size_t count = 0;
  for (auto& r : runs) count += r.second;
  send.reserve(count);
  std::size_t o = 0;
  for (auto& [at, n] : runs) {
    while (o < spans.size() && spans[o].at < at) ++o;
    for (std::size_t end = at + n; o < spans.size() && spans[o].at < end; ++o) send.insert(send.end(), from[o]->begin(), from[o]->end());
  }
  c.upload(batch_, total, runs, send, opt_.origin, pics, opt_.folder);
  sent_ = std::move(spans);
}

}  // namespace ak::app
