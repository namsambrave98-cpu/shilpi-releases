#include <akriti/render/sculpt_layer.hpp>

#include "pipelines.hpp"

#include <algorithm>
#include <cstring>

namespace ak::render {

namespace {

const char* kShader = R"WGSL(
struct Frame {
  viewProj : mat4x4<f32>,
  viewDir  : vec4<f32>,
  params   : vec4<f32>,
  camTarget : vec4<f32>,
  sunViewProj : mat4x4<f32>,
  shadow    : vec4<f32>,
  clip      : array<vec4<f32>, 8>,
  clipInfo  : vec4<f32>,
  screen    : vec4<f32>,
  eye       : vec4<f32>,
};
struct Live {
  offset : vec4<f32>,
  right  : vec4<f32>,
  up     : vec4<f32>,
  back   : vec4<f32>,   // towards the eye
  base   : vec4<f32>,
  spec   : vec4<f32>,   // rgb, w: sharpness
  params : vec4<f32>,   // x: faceted, y: line cover, z: mode, w: grain
};
@group(0) @binding(0) var<uniform> frame : Frame;
@group(1) @binding(0) var<uniform> live : Live;

struct Out {
  @builtin(position) pos : vec4<f32>,
  @location(0) normal : vec3<f32>,
  @location(1) mask : f32,
  @location(2) rel : vec3<f32>,
  @location(3) group : f32,
};

// The third number of a point is its polygroup * 4 + 1 + how much it is held.
fn unpack(o : ptr<function, Out>, packed : f32) {
  (*o).group = floor(packed / 4.0);
  (*o).mask = packed - 4.0 * (*o).group - 1.0;
}

@vertex fn vs(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) mask : f32) -> Out {
  var o : Out;
  o.rel = p + live.offset.xyz;
  o.pos = frame.viewProj * vec4<f32>(o.rel, 1.0);
  o.normal = n;
  unpack(&o, mask);
  return o;
}

fn cut(rel : vec3<f32>) -> bool {
  let n = u32(frame.clipInfo.x);
  for (var k = 0u; k < n; k = k + 1u) {
    if (dot(frame.clip[k].xyz, rel) > frame.clip[k].w + 0.001) { return true; }
  }
  return false;
}

@fragment fn fs(i : Out) -> @location(0) vec4<f32> {
  let dx = dpdx(i.rel);
  let dy = dpdy(i.rel);
  if (cut(i.rel)) { discard; }
  var n = normalize(i.normal);
  if (live.params.x > 0.5) {
    n = normalize(cross(dx, dy));
    if (dot(n, i.normal) < 0.0) { n = -n; }
  }
  var v = vec3<f32>(dot(n, live.right.xyz), dot(n, live.up.xyz), dot(n, live.back.xyz));
  var shade = 1.0;
  if (v.z < 0.0) { v = -v; shade = 0.55; }   // the inside, seen through a hole
  var tint = vec3<f32>(1.0);
  var tinted = 0.0;
  if (live.back.w > 0.5 && i.group > 0.5) {   // PolyFrame or group colours on: each polygroup in a soft colour of its own
    let hue = fract(round(i.group) * 0.618034);
    tint = clamp(abs(fract(vec3<f32>(hue) + vec3<f32>(0.0, 0.333, 0.667)) * 6.0 - 3.0) - 1.0, vec3<f32>(0.0), vec3<f32>(1.0));
    tint = mix(vec3<f32>(0.75), tint, 0.65);
    tinted = 0.75;
  }
  let held = mix(1.0, 0.38, clamp(i.mask, 0.0, 1.0));
  if (live.params.z > 1.5) { return vec4<f32>((v * 0.5 + vec3<f32>(0.5)) * held, 1.0); }
  if (live.params.z > 0.5) { return vec4<f32>(mix(live.base.rgb, tint, tinted) * held, 1.0); }
  let key = normalize(vec3<f32>(-0.45, 0.6, 0.66));
  let fill = normalize(vec3<f32>(0.7, -0.15, 0.5));
  let wrap = max(0.0, (dot(v, key) + 0.35) / 1.35);
  let base = mix(live.base.rgb, tint, tinted);
  var c = base * (0.16 + 0.80 * wrap + 0.16 * max(0.0, dot(v, fill)));
  let h = normalize(key + vec3<f32>(0.0, 0.0, 1.0));
  c = c + live.spec.rgb * pow(max(0.0, dot(v, h)), live.spec.w);
  c = c + base * 0.25 * pow(1.0 - clamp(v.z, 0.0, 1.0), 3.0);
  if (live.params.w > 0.0) {
    // Speckle fixed to the surface, so that it stays put while the view turns.
    let q = floor((i.rel - live.offset.xyz) * live.right.w);
    let r = fract(sin(dot(q, vec3<f32>(12.9898, 78.233, 37.719))) * 43758.5453);
    c = c * (1.0 + (r - 0.5) * 2.0 * live.params.w);
  }
  c = c * shade * held;
  return vec4<f32>(c, 1.0);
}

fn lifted(p : vec3<f32>, n : vec3<f32>, mask : f32) -> Out {
  var o : Out;
  o.rel = p + live.offset.xyz;
  o.pos = frame.viewProj * vec4<f32>(o.rel, 1.0);
  o.pos.z = o.pos.z * 1.0015;   // a hair towards the eye (depth runs backwards), at any distance
  o.normal = n;
  unpack(&o, mask);
  return o;
}

@vertex fn vs_line(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) mask : f32) -> Out {
  return lifted(p, n, mask);
}

// Creases: the line drawn five times, a pixel apart, so that it reads as heavier than the faces' lines.
@vertex fn vs_crease(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) mask : f32, @builtin(instance_index) copy : u32) -> Out {
  var o = lifted(p, n, mask);
  var step = array<vec2<f32>, 5>(vec2<f32>(0.0, 0.0), vec2<f32>(1.0, 0.0), vec2<f32>(-1.0, 0.0), vec2<f32>(0.0, 1.0), vec2<f32>(0.0, -1.0));
  o.pos = vec4<f32>(o.pos.xy + step[copy] * 2.0 / max(frame.screen.xy, vec2<f32>(1.0)) * o.pos.w, o.pos.z, o.pos.w);
  return o;
}

@fragment fn fs_crease(i : Out) -> @location(0) vec4<f32> {
  if (cut(i.rel)) { discard; }
  return vec4<f32>(0.04, 0.02, 0.01, 0.95);
}

@fragment fn fs_line(i : Out) -> @location(0) vec4<f32> {
  if (cut(i.rel)) { discard; }
  return vec4<f32>(0.02, 0.02, 0.03, live.params.y);
}
)WGSL";

struct LiveUniform {
  float offset[4], right[4], up[4], back[4], base[4], spec[4], params[4];
};

template <class T>
void drop(T& h, void (*fn)(T)) {
  if (h) fn(h);
  h = nullptr;
}

// A buffer at least this large, made anew with room to grow when the old one is too small.
void send(WGPUDevice d, WGPUQueue q, WGPUBuffer& b, std::uint64_t& room, const void* data, std::uint64_t size, WGPUBufferUsage use) {
  if (!size) return;
  if (!b || room < size) {
    drop(b, wgpuBufferRelease);
    room = (size + size / 4 + 1023) & ~std::uint64_t(1023);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = room;
    bd.usage = use | WGPUBufferUsage_CopyDst;
    b = wgpuDeviceCreateBuffer(d, &bd);
  }
  wgpuQueueWriteBuffer(q, b, 0, data, size);
}

}  // namespace

const ClayLook& clayLook(Clay c) {
  static const ClayLook looks[] = {
      {"Red wax", {0.62f, 0.20f, 0.13f}, {0.42f, 0.30f, 0.24f}, 28, 0, 0},
      {"Grey clay", {0.62f, 0.61f, 0.60f}, {0.16f, 0.16f, 0.16f}, 16, 0, 0},
      {"White", {0.86f, 0.85f, 0.83f}, {0.12f, 0.12f, 0.12f}, 24, 0, 0},
      {"Skin", {0.80f, 0.55f, 0.44f}, {0.22f, 0.16f, 0.14f}, 14, 0, 0},
      {"Plasticine", {0.35f, 0.47f, 0.62f}, {0.22f, 0.24f, 0.28f}, 22, 0, 0},
      {"Sandstone", {0.68f, 0.54f, 0.38f}, {0.05f, 0.05f, 0.04f}, 8, 0, 0.16f},
      {"Granite", {0.34f, 0.33f, 0.34f}, {0.30f, 0.30f, 0.32f}, 40, 0, 0.34f},
      {"Bronze", {0.42f, 0.27f, 0.12f}, {0.78f, 0.58f, 0.32f}, 30, 0, 0},
      {"Copper", {0.62f, 0.30f, 0.19f}, {0.95f, 0.62f, 0.48f}, 36, 0, 0},
      {"Gold", {0.78f, 0.58f, 0.22f}, {0.95f, 0.82f, 0.45f}, 34, 0, 0},
      {"Silver", {0.52f, 0.54f, 0.57f}, {0.95f, 0.96f, 1.00f}, 44, 0, 0},
      {"Jade", {0.30f, 0.55f, 0.43f}, {0.55f, 0.65f, 0.60f}, 60, 0, 0},
      {"Black gloss", {0.07f, 0.07f, 0.08f}, {0.75f, 0.76f, 0.80f}, 70, 0, 0},
      {"Flat (outline)", {0.12f, 0.12f, 0.13f}, {0, 0, 0}, 1, 1, 0},
      {"Surface directions", {0.5f, 0.5f, 1.0f}, {0, 0, 0}, 1, 2, 0},
  };
  static_assert(sizeof looks / sizeof *looks == std::size_t(Clay::Count));
  return looks[std::size_t(c)];
}
const char* clayName(Clay c) { return clayLook(c).name; }

SculptLayer::SculptLayer(const ak::sculpt::Session& s, const Vec3& origin, std::vector<ObjectId> objects)
    : session_(s), origin_(origin), objects_(std::move(objects)) {}

SculptLayer::~SculptLayer() { release(); }

void SculptLayer::release() {
  for (auto& b : buffers_) {
    drop(b.verts, wgpuBufferRelease);
    drop(b.faces, wgpuBufferRelease);
    drop(b.lines, wgpuBufferRelease);
    drop(b.creases, wgpuBufferRelease);
  }
  buffers_.clear();
  drop(group_, wgpuBindGroupRelease);
  drop(uniform_, wgpuBufferRelease);
  drop(solid_, wgpuRenderPipelineRelease);
  drop(lines_, wgpuRenderPipelineRelease);
  drop(creases_, wgpuRenderPipelineRelease);
  drop(own_, wgpuBindGroupLayoutRelease);
  drop(module_, wgpuShaderModuleRelease);
}

bool SculptLayer::replaces(ObjectId id) const { return std::find(objects_.begin(), objects_.end(), id) != objects_.end(); }

std::uint64_t SculptLayer::version() const {
  std::uint64_t v = session_.layout() * 1000003u + std::uint64_t(clay) * 8 + (wire ? 4 : 0) + (flat ? 2 : 0) + (groups ? 1 : 0);
  for (std::size_t i = 0; i < session_.pieces(); ++i) v = v * 31 + session_.pieceVersion(i);
  return v;
}

void SculptLayer::pipelines(WGPUDevice d, WGPUBindGroupLayout frameLayout, int msaa) {
  device_ = d;
  if (!module_) {
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = {kShader, std::strlen(kShader)};
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &src.chain;
    md.label = sv("sculpt shader");
    module_ = wgpuDeviceCreateShaderModule(d, &md);
    WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e.binding = 0, e.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, e.buffer.type = WGPUBufferBindingType_Uniform;
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = 1, ld.entries = &e;
    own_ = wgpuDeviceCreateBindGroupLayout(d, &ld);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = sizeof(LiveUniform);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    uniform_ = wgpuDeviceCreateBuffer(d, &bd);
    WGPUBindGroupEntry be = WGPU_BIND_GROUP_ENTRY_INIT;
    be.binding = 0, be.buffer = uniform_, be.size = sizeof(LiveUniform);
    WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    gd.layout = own_, gd.entryCount = 1, gd.entries = &be;
    group_ = wgpuDeviceCreateBindGroup(d, &gd);
  }
  if (msaa == msaa_ && solid_) return;
  msaa_ = msaa;
  drop(solid_, wgpuRenderPipelineRelease);
  drop(lines_, wgpuRenderPipelineRelease);
  drop(creases_, wgpuRenderPipelineRelease);
  WGPUBindGroupLayout layouts[2] = {frameLayout, own_};
  WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pl.bindGroupLayoutCount = 2, pl.bindGroupLayouts = layouts;
  WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(d, &pl);
  WGPUVertexAttribute attr[3];
  for (auto& a : attr) a = WGPU_VERTEX_ATTRIBUTE_INIT;
  attr[0].format = WGPUVertexFormat_Float32x3, attr[0].offset = 0, attr[0].shaderLocation = 0;
  attr[1].format = WGPUVertexFormat_Float32x3, attr[1].offset = 12, attr[1].shaderLocation = 1;
  attr[2].format = WGPUVertexFormat_Float32, attr[2].offset = 24, attr[2].shaderLocation = 2;
  WGPUVertexBufferLayout vbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  vbl.arrayStride = 28, vbl.attributeCount = 3, vbl.attributes = attr;
  auto make = [&](const char* vs, const char* fs, WGPUPrimitiveTopology topology, bool lines) {
    WGPUBlendState bs = WGPU_BLEND_STATE_INIT;
    bs.color = {WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_OneMinusSrcAlpha};
    bs.alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha};
    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
    ct.format = kColorFormat, ct.blend = lines ? &bs : nullptr, ct.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState f = WGPU_FRAGMENT_STATE_INIT;
    f.module = module_, f.entryPoint = sv(fs), f.targetCount = 1, f.targets = &ct;
    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = kDepthFormat;
    ds.depthWriteEnabled = lines ? WGPUOptionalBool_False : WGPUOptionalBool_True;
    ds.depthCompare = lines ? WGPUCompareFunction_GreaterEqual : WGPUCompareFunction_Greater;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = layout;
    pd.vertex.module = module_, pd.vertex.entryPoint = sv(vs), pd.vertex.bufferCount = 1, pd.vertex.buffers = &vbl;
    pd.primitive.topology = topology;
    pd.depthStencil = &ds;
    pd.multisample.count = std::uint32_t(msaa);
    pd.fragment = &f;
    return wgpuDeviceCreateRenderPipeline(d, &pd);
  };
  solid_ = make("vs", "fs", WGPUPrimitiveTopology_TriangleList, false);
  lines_ = make("vs_line", "fs_line", WGPUPrimitiveTopology_LineList, true);
  creases_ = make("vs_crease", "fs_crease", WGPUPrimitiveTopology_LineList, true);
  wgpuPipelineLayoutRelease(layout);
}

void SculptLayer::draw(Gpu& gpu, WGPURenderPassEncoder pass, WGPUBindGroupLayout frameLayout, WGPUBindGroup frame, const Camera& cam,
                       const Vec3& anchor, int msaa) {
  pipelines(gpu.device(), frameLayout, msaa);
  LiveUniform u{};
  const Vec3 off = origin_ - anchor, r = cam.right(), up = cam.up(), back = -cam.forward();
  auto put = [](float* to, const Vec3& v) { to[0] = float(v.x), to[1] = float(v.y), to[2] = float(v.z); };
  put(u.offset, off), put(u.right, r), put(u.up, up), put(u.back, back);
  u.back[3] = wire || groups ? 1.0f : 0.0f;
  const ClayLook& look = clayLook(clay);
  std::copy_n(look.base, 3, u.base), std::copy_n(look.spec, 3, u.spec);
  u.spec[3] = look.sharp;
  // Faces only a few pixels wide would turn the surface black: their lines are drawn fainter.
  const double edgePixels = wire ? double(session_.meanEdge()) / std::max(cam.mmPerPixel(900), 1e-9) : 0.0;
  u.params[0] = flat ? 1.0f : 0.0f, u.params[1] = float(std::clamp((edgePixels - 0.5) / 9.0, 0.07, 0.6)), u.params[2] = float(look.mode), u.params[3] = look.grain;
  // Grain cells across the whole piece.
  const ak::sculpt::Box3 box = session_.box();
  u.right[3] = 260.0f / std::max(box.diagonal(), 1e-6f);
  wgpuQueueWriteBuffer(gpu.queue(), uniform_, 0, &u, sizeof u);

  if (layout_ != session_.layout()) {
    for (auto& b : buffers_) b.version = 0;
    layout_ = session_.layout();
  }
  const std::size_t n = session_.pieces();
  while (buffers_.size() > n) {
    Buffers& b = buffers_.back();
    drop(b.verts, wgpuBufferRelease), drop(b.faces, wgpuBufferRelease), drop(b.lines, wgpuBufferRelease), drop(b.creases, wgpuBufferRelease);
    buffers_.pop_back();
  }
  buffers_.resize(n);
  ak::sculpt::Session::Piece piece;
  for (std::size_t i = 0; i < n; ++i) {
    Buffers& b = buffers_[i];
    if (b.version == session_.pieceVersion(i) && (!wire || b.wired)) continue;
    session_.fillPiece(i, piece, wire);
    send(gpu.device(), gpu.queue(), b.verts, b.vertRoom, piece.verts.data(), piece.verts.size() * 4, WGPUBufferUsage_Vertex);
    send(gpu.device(), gpu.queue(), b.faces, b.faceRoom, piece.faces.data(), piece.faces.size() * 4, WGPUBufferUsage_Index);
    send(gpu.device(), gpu.queue(), b.lines, b.lineRoom, piece.lines.data(), piece.lines.size() * 4, WGPUBufferUsage_Index);
    send(gpu.device(), gpu.queue(), b.creases, b.creaseRoom, piece.creases.data(), piece.creases.size() * 4, WGPUBufferUsage_Index);
    b.creaseCount = std::uint32_t(piece.creases.size());
    b.faceCount = std::uint32_t(piece.faces.size()), b.lineCount = std::uint32_t(piece.lines.size());
    b.version = session_.pieceVersion(i), b.wired = wire;
  }

  wgpuRenderPassEncoderSetBindGroup(pass, 0, frame, 0, nullptr);
  wgpuRenderPassEncoderSetBindGroup(pass, 1, group_, 0, nullptr);
  wgpuRenderPassEncoderSetPipeline(pass, solid_);
  for (auto& b : buffers_) {
    if (!b.faceCount) continue;
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, b.verts, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, b.faces, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexed(pass, b.faceCount, 1, 0, 0, 0);
  }
  wgpuRenderPassEncoderSetPipeline(pass, creases_);
  for (auto& b : buffers_) {
    if (!b.creaseCount) continue;
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, b.verts, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, b.creases, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexed(pass, b.creaseCount, 5, 0, 0, 0);
  }
  if (!wire) return;
  wgpuRenderPassEncoderSetPipeline(pass, lines_);
  for (auto& b : buffers_) {
    if (!b.lineCount) continue;
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, b.verts, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, b.lines, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexed(pass, b.lineCount, 1, 0, 0, 0);
  }
}

}  // namespace ak::render
