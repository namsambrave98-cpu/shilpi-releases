#include "pipelines.hpp"

#include "shaders.hpp"
#include "shaders_material.hpp"

#include <akriti/render/gpu.hpp>
#include <akriti/trace.hpp>

#include <vector>

namespace ak::render {

namespace {
template <class T>
void releaseIf(T& h, void (*fn)(T)) {
  if (h) fn(h);
  h = nullptr;
}
}  // namespace

Pipelines::Pipelines(WGPUDevice dev, WGPUBindGroupLayout material, WGPUBindGroupLayout mapping, std::uint64_t frameBytes, std::uint64_t objectBytes) : device_(dev) {
  wgpuDeviceAddRef(device_);
  WGPUBindGroupLayoutEntry fe = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
  fe.binding = 0;
  fe.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
  fe.buffer.type = WGPUBufferBindingType_Uniform;
  fe.buffer.minBindingSize = frameBytes;
  WGPUBindGroupLayoutEntry fes[3] = {fe, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT};
  fes[1].binding = 1;
  fes[1].visibility = WGPUShaderStage_Fragment;
  fes[1].texture.sampleType = WGPUTextureSampleType_Depth;
  fes[1].texture.viewDimension = WGPUTextureViewDimension_2D;
  fes[2].binding = 2;
  fes[2].visibility = WGPUShaderStage_Fragment;
  fes[2].sampler.type = WGPUSamplerBindingType_Comparison;
  WGPUBindGroupLayoutDescriptor fd = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  fd.entryCount = 3;
  fd.entries = fes;
  frame_ = wgpuDeviceCreateBindGroupLayout(dev, &fd);

  WGPUBindGroupLayoutEntry oe = fe;
  oe.buffer.hasDynamicOffset = true;
  oe.buffer.minBindingSize = objectBytes;
  WGPUBindGroupLayoutDescriptor od = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  od.entryCount = 1;
  od.entries = &oe;
  object_ = wgpuDeviceCreateBindGroupLayout(dev, &od);

  WGPUBindGroupLayout layouts[2] = {frame_, object_};
  WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pd.bindGroupLayoutCount = 2;
  pd.bindGroupLayouts = layouts;
  plain_ = wgpuDeviceCreatePipelineLayout(dev, &pd);

  WGPUBindGroupLayoutEntry re[2] = {WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT};
  re[0].binding = 0, re[0].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, re[0].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
  re[1].binding = 1, re[1].visibility = WGPUShaderStage_Vertex, re[1].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
  WGPUBindGroupLayoutDescriptor red = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  red.entryCount = 2, red.entries = re;
  WGPULimits limits = WGPU_LIMITS_INIT;
  if (wgpuDeviceGetLimits(dev, &limits) == WGPUStatus_Success && limits.maxStorageBuffersPerShaderStage >= 2) {   // very old graphics have none
    rows_ = wgpuDeviceCreateBindGroupLayout(dev, &red);
    WGPUBindGroupLayout ml[2] = {frame_, rows_};
    pd.bindGroupLayouts = ml;
    many_ = wgpuDeviceCreatePipelineLayout(dev, &pd);
  }

  // Rendered faces also have a material (group 2) and the object's texture mapping (group 3).
  WGPUBindGroupLayout rl[4] = {frame_, object_, material, mapping};
  WGPUPipelineLayoutDescriptor rpd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  rpd.bindGroupLayoutCount = 4;
  rpd.bindGroupLayouts = rl;
  rendered_ = wgpuDeviceCreatePipelineLayout(dev, &rpd);

  WGPUBindGroupLayoutEntry pe = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
  pe.binding = 0, pe.visibility = WGPUShaderStage_Fragment;
  pe.texture.sampleType = WGPUTextureSampleType_Float, pe.texture.viewDimension = WGPUTextureViewDimension_2D;
  WGPUBindGroupLayoutDescriptor ped = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  ped.entryCount = 1, ped.entries = &pe;
  picture_ = wgpuDeviceCreateBindGroupLayout(dev, &ped);
  pd.bindGroupLayoutCount = 1, pd.bindGroupLayouts = &picture_;
  flat_ = wgpuDeviceCreatePipelineLayout(dev, &pd);

}

Pipelines::~Pipelines() {
  {
    std::lock_guard g(lock_);
    stop_ = true;
  }
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
  for (auto& [k, p] : made_) releaseIf(p, wgpuRenderPipelineRelease);
  for (auto& m : module_) releaseIf(m, wgpuShaderModuleRelease);
  releaseIf(plain_, wgpuPipelineLayoutRelease);
  releaseIf(rendered_, wgpuPipelineLayoutRelease);
  releaseIf(many_, wgpuPipelineLayoutRelease);
  releaseIf(flat_, wgpuPipelineLayoutRelease);
  releaseIf(picture_, wgpuBindGroupLayoutRelease);
  releaseIf(rows_, wgpuBindGroupLayoutRelease);
  releaseIf(frame_, wgpuBindGroupLayoutRelease);
  releaseIf(object_, wgpuBindGroupLayoutRelease);
  wgpuDeviceRelease(device_);
}

Pipelines::Key Pipelines::keyOf(Pipe p, int msaa) { return {p, p == Pipe::MeshPick || p == Pipe::EdgePick || p == Pipe::Shadow || p == Pipe::Add || p == Pipe::Mean || p == Pipe::ManyMeshPick || p == Pipe::ManyEdgePick || p == Pipe::SameMeshPick || p == Pipe::SameEdgePick ? 1 : msaa}; }

WGPURenderPipeline Pipelines::get(Pipe p, int msaa) {
  const Key k = keyOf(p, msaa);
  std::unique_lock g(lock_);
  while (true) {
    if (auto it = made_.find(k); it != made_.end()) return it->second;
    if (!making_.count(k)) break;
    done_.wait(g);
  }
  making_.insert(k);
  g.unlock();
  const auto made = make(k);
  g.lock();
  making_.erase(k);
  made_[k] = made;
  done_.notify_all();
  return made;
}

void Pipelines::ask(Key k) {
  if (made_.count(k) || making_.count(k)) return;
  for (auto& q : queue_)
    if (q == k) return;
  queue_.push_back(k);
  if (!thread_.joinable()) thread_ = std::thread([this] { work(); });
  wake_.notify_all();
}

bool Pipelines::ready(Pipe p, int msaa) {
  std::lock_guard g(lock_);
  const Key k = keyOf(p, msaa);
  if (made_.count(k)) return true;
  ask(k);
  return false;
}

void Pipelines::warm(int msaa) {
  std::lock_guard g(lock_);
  for (int i = 0; i < kPipeCount; ++i)
    if (i < int(Pipe::Render)) ask(keyOf(Pipe(i), msaa));
}

bool Pipelines::busy() {
  std::lock_guard g(lock_);
  return !queue_.empty() || !making_.empty();
}

void Pipelines::work() {
  std::unique_lock g(lock_);
  while (true) {
    wake_.wait(g, [this] { return stop_ || !queue_.empty(); });
    if (stop_) return;
    const Key k = queue_.front();
    queue_.pop_front();
    if (made_.count(k) || making_.count(k)) continue;
    making_.insert(k);
    g.unlock();
    const auto made = make(k);
    g.lock();
    making_.erase(k);
    made_[k] = made;
    done_.notify_all();
  }
}

// The plain views' shaders are apart from the materials', which are long.
WGPUShaderModule Pipelines::module(int which) {
  std::lock_guard g(modules_);
  auto& m = module_[which];
  if (!m) {
    std::string text = which == 3 ? shaders::kPicture : shaders::kViewport;
    if (which == 1) text += shaders::kMaterial;
    if (which == 2) text.replace(text.find(shaders::kOneObject), std::string(shaders::kOneObject).size(), shaders::kManyObjects), text += shaders::kMany;
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = {text.data(), text.size()};
    WGPUShaderModuleDescriptor d = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    d.nextInChain = &src.chain;
    d.label = sv(which == 1 ? "material shaders" : which == 2 ? "shaders for many objects" : which == 3 ? "picture shaders" : "viewport shaders");
    m = wgpuDeviceCreateShaderModule(device_, &d);
  }
  return m;
}

// A triangle over the whole picture: added to the sum, or the sum's average.
WGPURenderPipeline Pipelines::makePicture(Pipe pipe, WGPUShaderModule sm) {
  WGPUBlendState bs = WGPU_BLEND_STATE_INIT;
  bs.color.srcFactor = bs.color.dstFactor = bs.alpha.srcFactor = bs.alpha.dstFactor = WGPUBlendFactor_One;
  bs.color.operation = bs.alpha.operation = WGPUBlendOperation_Add;
  WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
  ct.format = pipe == Pipe::Add ? kSumFormat : kColorFormat, ct.blend = pipe == Pipe::Add ? &bs : nullptr, ct.writeMask = WGPUColorWriteMask_All;
  WGPUFragmentState fsd = WGPU_FRAGMENT_STATE_INIT;
  fsd.module = sm, fsd.entryPoint = sv(pipe == Pipe::Add ? "fs_add" : "fs_mean"), fsd.targetCount = 1, fsd.targets = &ct;
  WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  pd.layout = flat_;
  pd.vertex.module = sm, pd.vertex.entryPoint = sv("vs_picture");
  pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
  pd.fragment = &fsd;
  return wgpuDeviceCreateRenderPipeline(device_, &pd);
}

WGPURenderPipeline Pipelines::make(Key key) {
  auto [pipe, s] = key;
  static const char* names[kPipeCount] = {"faces", "edges", "overlay", "overlay on top", "wide edges", "hidden edges", "see-through faces", "cut faces", "picking faces", "picking edges", "shadows", "outlines", "adding pictures", "their average", "materials", "glass", "many faces", "many see-through faces", "many edges", "picking many faces", "picking many edges", "faces of one shape", "see-through faces of one shape", "edges of one shape", "picking faces of one shape", "picking edges of one shape"};
  const trace::Step step(std::string("shader for ") + names[int(pipe)] + " (" + std::to_string(s) + " samples)");
  const WGPUShaderModule sm = module(pipe >= Pipe::ManyMesh ? 2 : pipe >= Pipe::Render ? 1 : pipe >= Pipe::Add ? 3 : 0);
  if (pipe == Pipe::Add || pipe == Pipe::Mean) return makePicture(pipe, sm);
  const bool same = pipe >= Pipe::SameMesh;   // like those for many objects, but the seat comes by the object, not by the corner
  if (same) pipe = Pipe(int(pipe) - int(Pipe::SameMesh) + int(Pipe::ManyMesh));

  // Vertex layouts.
  WGPUVertexAttribute meshAttr[3];
  for (auto& a : meshAttr) a = WGPU_VERTEX_ATTRIBUTE_INIT;
  meshAttr[0].format = WGPUVertexFormat_Float32x3, meshAttr[0].offset = 0, meshAttr[0].shaderLocation = 0;
  meshAttr[1].format = WGPUVertexFormat_Float32x3, meshAttr[1].offset = 12, meshAttr[1].shaderLocation = 1;
  meshAttr[2].format = WGPUVertexFormat_Uint32, meshAttr[2].offset = 24, meshAttr[2].shaderLocation = 2;
  WGPUVertexBufferLayout meshVbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  meshVbl.arrayStride = 28;
  meshVbl.attributeCount = 3;
  meshVbl.attributes = meshAttr;
  WGPUVertexAttribute uvAttr[2] = {WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT};
  uvAttr[0].format = WGPUVertexFormat_Float32x4, uvAttr[0].offset = 0, uvAttr[0].shaderLocation = 3;
  uvAttr[1].format = WGPUVertexFormat_Float32x4, uvAttr[1].offset = 16, uvAttr[1].shaderLocation = 4;
  WGPUVertexBufferLayout texVbl[2] = {meshVbl, WGPU_VERTEX_BUFFER_LAYOUT_INIT};
  texVbl[1].arrayStride = 32;
  texVbl[1].attributeCount = 2;
  texVbl[1].attributes = uvAttr;

  WGPUVertexAttribute edgeAttr[2];
  for (auto& a : edgeAttr) a = WGPU_VERTEX_ATTRIBUTE_INIT;
  edgeAttr[0].format = WGPUVertexFormat_Float32x3, edgeAttr[0].offset = 0, edgeAttr[0].shaderLocation = 0;
  edgeAttr[1].format = WGPUVertexFormat_Uint32, edgeAttr[1].offset = 12, edgeAttr[1].shaderLocation = 1;
  WGPUVertexBufferLayout edgeVbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  edgeVbl.arrayStride = 16;
  edgeVbl.attributeCount = 2;
  edgeVbl.attributes = edgeAttr;

  // Beside each vertex of shared buffers, the seat of its object.
  WGPUVertexAttribute seatAttr = WGPU_VERTEX_ATTRIBUTE_INIT;
  seatAttr.format = WGPUVertexFormat_Uint32, seatAttr.offset = 0;
  WGPUVertexBufferLayout seatVbl[2] = {WGPU_VERTEX_BUFFER_LAYOUT_INIT, WGPU_VERTEX_BUFFER_LAYOUT_INIT};
  seatVbl[1].stepMode = same ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
  seatVbl[1].arrayStride = 4, seatVbl[1].attributeCount = 1, seatVbl[1].attributes = &seatAttr;

  WGPUVertexAttribute ovAttr[2];
  for (auto& a : ovAttr) a = WGPU_VERTEX_ATTRIBUTE_INIT;
  ovAttr[0].format = WGPUVertexFormat_Float32x3, ovAttr[0].offset = 0, ovAttr[0].shaderLocation = 0;
  ovAttr[1].format = WGPUVertexFormat_Float32x4, ovAttr[1].offset = 12, ovAttr[1].shaderLocation = 1;
  WGPUVertexBufferLayout ovVbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  ovVbl.arrayStride = 28;
  ovVbl.attributeCount = 2;
  ovVbl.attributes = ovAttr;

  auto make = [&](const char* vs, const char* fs, const WGPUVertexBufferLayout& vbl, WGPUPrimitiveTopology topo,
                  WGPUTextureFormat fmt, int samples, bool depthWrite, WGPUCompareFunction cmp, int bias, bool blend,
                  WGPUCullMode cull = WGPUCullMode_None, WGPUPipelineLayout layout = nullptr) {
    WGPUBlendState bs = WGPU_BLEND_STATE_INIT;
    // Rendered colours come with their cover already worked in, so reflections stay on clear glass.
    const bool many = pipe >= Pipe::ManyMesh;
    if (many) seatVbl[0] = vbl, seatAttr.shaderLocation = std::uint32_t(vbl.attributeCount);
    bs.color.srcFactor = layout ? WGPUBlendFactor_One : WGPUBlendFactor_SrcAlpha;
    bs.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    bs.color.operation = WGPUBlendOperation_Add;
    bs.alpha.srcFactor = WGPUBlendFactor_One;
    bs.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    bs.alpha.operation = WGPUBlendOperation_Add;
    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
    ct.format = fmt;
    ct.blend = blend ? &bs : nullptr;
    ct.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fsd = WGPU_FRAGMENT_STATE_INIT;
    fsd.module = sm;
    fsd.entryPoint = sv(fs);
    fsd.targetCount = 1;
    fsd.targets = &ct;
    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = kDepthFormat;
    ds.depthWriteEnabled = depthWrite ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    ds.depthCompare = cmp;
    // Reversed depth: a negative bias pushes faces away from the camera.
    ds.depthBias = -bias;
    ds.depthBiasSlopeScale = bias ? -1.0f : 0.0f;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = layout ? layout : many ? many_ : plain_;
    pd.vertex.module = sm;
    pd.vertex.entryPoint = sv(vs);
    pd.vertex.bufferCount = layout || many ? 2 : 1;
    pd.vertex.buffers = layout ? texVbl : many ? seatVbl : &vbl;
    pd.primitive.topology = topo;
    pd.primitive.cullMode = cull;
    pd.depthStencil = &ds;
    pd.multisample.count = std::uint32_t(samples);
    pd.fragment = &fsd;
    return wgpuDeviceCreateRenderPipeline(device_, &pd);
  };

  constexpr auto kTriangles = WGPUPrimitiveTopology_TriangleList;
  constexpr auto kLines = WGPUPrimitiveTopology_LineList;
  switch (pipe) {
    // Faces sit slightly behind edges so edges draw cleanly on top.
    case Pipe::Mesh: return make("vs_mesh", "fs_mesh", meshVbl, kTriangles, kColorFormat, s, true, WGPUCompareFunction_Greater, 2, false);
    case Pipe::Xray: return make("vs_mesh", "fs_mesh", meshVbl, kTriangles, kColorFormat, s, false, WGPUCompareFunction_Greater, 2, true);
    case Pipe::Render: return make("vs_render", "fs_render", meshVbl, kTriangles, kColorFormat, s, true, WGPUCompareFunction_Greater, 2, false, WGPUCullMode_None, rendered_);
    // A hair nearer than what is solid: decals and the upper of two blended materials lie on the very same faces.
    case Pipe::Glass: return make("vs_render", "fs_render", meshVbl, kTriangles, kColorFormat, s, false, WGPUCompareFunction_GreaterEqual, 1, true, WGPUCullMode_None, rendered_);
    // The far sides only, behind the near ones.
    case Pipe::Outline: return make("vs_outline", "fs_outline", meshVbl, kTriangles, kColorFormat, s, true, WGPUCompareFunction_Greater, 4, false, WGPUCullMode_Front);
    case Pipe::Edge: return make("vs_edge", "fs_edge", edgeVbl, kLines, kColorFormat, s, true, WGPUCompareFunction_GreaterEqual, 0, true);
    case Pipe::Overlay: return make("vs_overlay", "fs_overlay", ovVbl, kLines, kColorFormat, s, false, WGPUCompareFunction_GreaterEqual, 0, true);
    case Pipe::OverlayTop: return make("vs_overlay", "fs_overlay", ovVbl, kLines, kColorFormat, s, false, WGPUCompareFunction_Always, 0, true);
    case Pipe::Cap: return make("vs_mesh", "fs_cap", meshVbl, kTriangles, kColorFormat, s, true, WGPUCompareFunction_Greater, 2, true);
    case Pipe::MeshPick: return make("vs_mesh", "fs_mesh_pick", meshVbl, kTriangles, kIdFormat, 1, true, WGPUCompareFunction_Greater, 2, false);
    case Pipe::EdgePick: return make("vs_edge", "fs_edge_pick", edgeVbl, kLines, kIdFormat, 1, true, WGPUCompareFunction_GreaterEqual, 0, false);
    case Pipe::ManyMesh: return make("vs_many", "fs_many", meshVbl, kTriangles, kColorFormat, s, true, WGPUCompareFunction_Greater, 2, false);
    case Pipe::ManyXray: return make("vs_many", "fs_many", meshVbl, kTriangles, kColorFormat, s, false, WGPUCompareFunction_Greater, 2, true);
    case Pipe::ManyEdge: return make("vs_many_edges", "fs_many_edges", edgeVbl, kLines, kColorFormat, s, true, WGPUCompareFunction_GreaterEqual, 0, true);
    case Pipe::ManyMeshPick: return make("vs_many", "fs_many_pick", meshVbl, kTriangles, kIdFormat, 1, true, WGPUCompareFunction_Greater, 2, false);
    case Pipe::ManyEdgePick: return make("vs_many_edges", "fs_many_edges_pick", edgeVbl, kLines, kIdFormat, 1, true, WGPUCompareFunction_GreaterEqual, 0, false);
    default: break;
  }
  if (pipe == Pipe::Shadow) {
    // Depth only, from the sun.
    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = kDepthFormat;
    ds.depthWriteEnabled = WGPUOptionalBool_True;
    ds.depthCompare = WGPUCompareFunction_Less;
    ds.depthBias = 2;
    ds.depthBiasSlopeScale = 2.0f;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = plain_;
    pd.vertex.module = sm;
    pd.vertex.entryPoint = sv("vs_shadow");
    pd.vertex.bufferCount = 1;
    pd.vertex.buffers = &meshVbl;
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.depthStencil = &ds;
    pd.multisample.count = 1;
    return wgpuDeviceCreateRenderPipeline(device_, &pd);
  }
  // Wide edges: the same line buffer read one segment at a time, beside its running lengths.
  WGPUVertexAttribute wa[4];
  for (auto& a : wa) a = WGPU_VERTEX_ATTRIBUTE_INIT;
  wa[0].format = WGPUVertexFormat_Float32x3, wa[0].offset = 0, wa[0].shaderLocation = 0;
  wa[1].format = WGPUVertexFormat_Uint32, wa[1].offset = 12, wa[1].shaderLocation = 1;
  wa[2].format = WGPUVertexFormat_Float32x3, wa[2].offset = 16, wa[2].shaderLocation = 2;
  wa[3].format = WGPUVertexFormat_Float32x2, wa[3].offset = 0, wa[3].shaderLocation = 3;
  WGPUVertexBufferLayout vb[2] = {WGPU_VERTEX_BUFFER_LAYOUT_INIT, WGPU_VERTEX_BUFFER_LAYOUT_INIT};
  vb[0].arrayStride = 32, vb[0].stepMode = WGPUVertexStepMode_Instance, vb[0].attributeCount = 3, vb[0].attributes = wa;
  vb[1].arrayStride = 8, vb[1].stepMode = WGPUVertexStepMode_Instance, vb[1].attributeCount = 1, vb[1].attributes = wa + 3;
  WGPUBlendState bs = WGPU_BLEND_STATE_INIT;
  bs.color.srcFactor = WGPUBlendFactor_SrcAlpha, bs.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
  bs.color.operation = WGPUBlendOperation_Add;
  bs.alpha.srcFactor = WGPUBlendFactor_One, bs.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
  bs.alpha.operation = WGPUBlendOperation_Add;
  WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
  ct.format = kColorFormat, ct.blend = &bs, ct.writeMask = WGPUColorWriteMask_All;
  WGPUFragmentState fsd = WGPU_FRAGMENT_STATE_INIT;
  fsd.module = sm, fsd.entryPoint = sv("fs_wide"), fsd.targetCount = 1, fsd.targets = &ct;
  const bool hidden = pipe == Pipe::WideHidden;
  WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
  ds.format = kDepthFormat;
  ds.depthWriteEnabled = hidden ? WGPUOptionalBool_False : WGPUOptionalBool_True;
  ds.depthCompare = hidden ? WGPUCompareFunction_Less : WGPUCompareFunction_GreaterEqual;
  WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  pd.layout = plain_;
  pd.vertex.module = sm, pd.vertex.entryPoint = sv("vs_wide"), pd.vertex.bufferCount = 2, pd.vertex.buffers = vb;
  pd.primitive.topology = kTriangles;
  pd.depthStencil = &ds;
  pd.multisample.count = std::uint32_t(s);
  fsd.entryPoint = sv(hidden ? "fs_wide_hidden" : "fs_wide");
  pd.fragment = &fsd;
  return wgpuDeviceCreateRenderPipeline(device_, &pd);
}

}  // namespace ak::render
