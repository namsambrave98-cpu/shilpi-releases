#include <akriti/blocks.hpp>
#include <akriti/render/viewport.hpp>

#include "shaders.hpp"
#include "shaders_material.hpp"

#include <akriti/materials.hpp>

#include <wgpu.h>

#include <akriti/clipping.hpp>
#include <akriti/sections.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>
#include <stdexcept>

namespace ak::render {

namespace {

constexpr std::uint64_t kObjStride = 512;  // dynamic uniform offsets must be 256-byte aligned
constexpr WGPUTextureFormat kColorFormat = WGPUTextureFormat_RGBA8Unorm;
constexpr WGPUTextureFormat kDepthFormat = WGPUTextureFormat_Depth32Float;
constexpr WGPUTextureFormat kIdFormat = WGPUTextureFormat_RG32Uint;
constexpr std::uint32_t kShadowSize = 2048;
const Vec3 kSunDir = Vec3{-0.45, -0.55, 0.70}.normalized();  // towards the sun; matches the shader

struct FrameUniform {
  float viewProj[16];
  float viewDir[4];
  float params[4];
  float target[4];  // camera target in model mm: shaders add it back for world-fixed textures
  float sunViewProj[16];  // target-relative model to shadow map clip space
  float shadow[4];        // x: shadows on, y: shadow map texel size (mm)
  float clip[clip::kMaxPlanes][4];       // clipping planes: normal, offset from the camera target
  float clipInfo[4];      // x: how many
  float screen[4];        // width, height (px), depth step for wide lines
  float eye[4];           // the eye, from the target; w: 1 in perspective
  float sky[4];           // Rendered: the background
};
struct ObjectUniform {
  float offset[4];
  float color[4];
  float edgeColor[4];
  std::uint32_t ids[4];
  float color2[4];  // Rendered: highlight colour, w how much
  float mat[4];     // Rendered, without a material: y roughness; z: half the size of the ground
  float line[4];    // edges: width (px), dash entries, model mm per pattern mm, pattern length
  float dash[8];
  float hatchU[4], hatchV[4], hatchInfo[4];
  float hatch[12][4];
};
static_assert(sizeof(ObjectUniform) <= kObjStride);

void fillClips(FrameUniform& fu, const Document& doc, const Camera& cam, const ViewContext& view) {
  auto planes = clip::active(doc, clip::kMaxPlanes, view);
  for (std::size_t k = 0; k < planes.size(); ++k) {
    const Vec3& n = planes[k].normal;
    fu.clip[k][0] = float(n.x), fu.clip[k][1] = float(n.y), fu.clip[k][2] = float(n.z);
    fu.clip[k][3] = float(n.dot(planes[k].origin - cam.target));
  }
  fu.clipInfo[0] = float(planes.size());
}

// A bit for each clipping plane that does not cut this object.
std::uint32_t spared(const std::vector<clip::ClipPlane>& planes, const Object& o) {
  std::uint32_t bits = 0;
  for (std::size_t k = 0; k < planes.size(); ++k)
    if (!clip::cuts(planes[k], o)) bits |= 1u << k;
  return bits;
}

WGPUBuffer makeBuffer(WGPUDevice d, std::uint64_t size, WGPUBufferUsage usage, const char* label) {
  WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
  bd.size = (size + 3) & ~std::uint64_t(3);
  bd.usage = usage;
  bd.label = sv(label);
  return wgpuDeviceCreateBuffer(d, &bd);
}

WGPUBuffer upload(Gpu& g, const void* data, std::uint64_t size, WGPUBufferUsage usage, const char* label) {
  if (size == 0) return nullptr;
  WGPUBuffer b = makeBuffer(g.device(), size, usage | WGPUBufferUsage_CopyDst, label);
  std::uint64_t padded = (size + 3) & ~std::uint64_t(3);
  if (padded == size) {
    wgpuQueueWriteBuffer(g.queue(), b, 0, data, size);
  } else {
    std::vector<std::uint8_t> tmp(padded, 0);
    std::memcpy(tmp.data(), data, size);
    wgpuQueueWriteBuffer(g.queue(), b, 0, tmp.data(), padded);
  }
  return b;
}

void setColor(float out[4], const Color& c, float alpha = 1.f) {
  out[0] = c.r / 255.f;
  out[1] = c.g / 255.f;
  out[2] = c.b / 255.f;
  out[3] = alpha;
}

template <class T>
void releaseIf(T& h, void (*fn)(T)) {
  if (h) fn(h);
  h = nullptr;
}

// Views without shaded faces draw outlines in the object's own colour.
bool shownAsWire(const DisplayOptions& o) { return o.printDisplay || o.hiddenLine || (!o.shaded && !o.rendered); }

// The whole picture's shape when only a part of it (Camera::crop) fills the texture.
double wholeAspect(const Camera& c, double w, double h) {
  if (!c.crop) return w / std::max(h, 1.0);
  return (w / std::max(c.crop->x1 - c.crop->x0, 1e-9)) / (std::max(h, 1.0) / std::max(c.crop->y1 - c.crop->y0, 1e-9));
}
double wholeHeight(const Camera& c, double h) { return c.crop ? h / std::max(c.crop->y1 - c.crop->y0, 1e-9) : h; }

// Clip the segment a-b (model mm) to the visible volume of `vp` (which expects positions
// relative to `origin`). Returns false if nothing is visible.
bool clipToView(const Mat4& vp, const Vec3& origin, Vec3& a, Vec3& b) {
  auto clip = [&](const Vec3& p, double c[4]) {
    Vec3 q = p - origin;
    for (int r = 0; r < 4; ++r) c[r] = vp[r] * q.x + vp[4 + r] * q.y + vp[8 + r] * q.z + vp[12 + r];
  };
  double ca[4], cb[4];
  clip(a, ca);
  clip(b, cb);
  double t0 = 0, t1 = 1;
  const double m = 1.02;  // small margin so lines reach the frame edges
  // Planes as f(c) >= 0:  w+x, w-x, w+y, w-y, z, w-z
  auto plane = [&](const double* c, int i) {
    switch (i) {
      case 0: return m * c[3] + c[0];
      case 1: return m * c[3] - c[0];
      case 2: return m * c[3] + c[1];
      case 3: return m * c[3] - c[1];
      case 4: return c[2];
      default: return c[3] - c[2];
    }
  };
  for (int i = 0; i < 6; ++i) {
    double fa = plane(ca, i), fb = plane(cb, i);
    if (fa < 0 && fb < 0) return false;
    if (fa < 0) t0 = std::max(t0, fa / (fa - fb));
    else if (fb < 0) t1 = std::min(t1, fa / (fa - fb));
    if (t0 > t1) return false;
  }
  Vec3 d = b - a;
  Vec3 na = a + d * t0, nb = a + d * t1;
  a = na;
  b = nb;
  return true;
}

}  // namespace

// ---- scene cache ---------------------------------------------------------------------------

SceneCache::SceneCache(Gpu& gpu, const SceneCache* share)
    : gpu_(gpu), materials_(share ? share->materials_ : std::make_shared<MaterialCache>(gpu)) {}
SceneCache::~SceneCache() {
  clear();
  releaseIf(zeros_, wgpuBufferRelease);
}

void SceneCache::release(Entry& e) {
  releaseIf(e.vertices, wgpuBufferRelease);
  releaseIf(e.indices, wgpuBufferRelease);
  releaseIf(e.edges, wgpuBufferRelease);
  releaseIf(e.lengths, wgpuBufferRelease);
  releaseIf(e.uvs, wgpuBufferRelease);
  releaseIf(e.mappingBuf, wgpuBufferRelease);
  releaseIf(e.mappingGroup, wgpuBindGroupRelease);
  e.mapping.reset(), e.uvMapping.reset();
}

WGPUBindGroup SceneCache::mappingGroup(ObjectId id, const Object& o) {
  Entry& e = entries_.at(id);
  if (e.mappingGroup && e.mapping == o.mapping) return e.mappingGroup;
  releaseIf(e.mappingGroup, wgpuBindGroupRelease);
  e.mapping = o.mapping;
  e.mappingGroup = materials_->mapping(o.mapping.get(), e.mesh->origin, e.mappingBuf);
  return e.mappingGroup;
}

WGPUBuffer SceneCache::textureCoordinates(ObjectId id, const Object& o) {
  Entry& e = entries_.at(id);
  // Only stored channels matter here; sliding a box or plane mapping costs nothing.
  auto storedOnly = [](const std::shared_ptr<const ObjectMapping>& m) {
    std::vector<const TextureMapping*> v;
    if (m)
      for (auto& c : m->channels)
        if (c.type == MappingType::Custom || c.type == MappingType::Unwrap) v.push_back(&c);
    return v;
  };
  if (e.uvs) {
    if (e.uvMapping == o.mapping) return e.uvs;
    auto was = storedOnly(e.uvMapping), now = storedOnly(o.mapping);
    bool same = was.size() == now.size();
    for (std::size_t i = 0; same && i < was.size(); ++i)
      same = was[i]->layout == now[i]->layout && was[i]->custom.IsEqual(now[i]->custom) && was[i]->type == now[i]->type;
    if (same) {
      e.uvMapping = o.mapping;
      return e.uvs;
    }
  }
  releaseIf(e.uvs, wgpuBufferRelease);
  e.uvMapping = o.mapping;
  const std::size_t n = e.mesh->positions.size() / 3;
  std::vector<float> v(n * 8, 0.f);
  auto own = mapping::surfaceCoordinates(o.shape, *e.mesh);
  for (std::size_t i = 0; i < n; ++i)
    v[i * 8] = own.uv[i * 2], v[i * 8 + 1] = own.uv[i * 2 + 1], v[i * 8 + 2] = own.mm[i * 2], v[i * 8 + 3] = own.mm[i * 2 + 1];
  std::size_t at = 4;
  for (auto* c : storedOnly(o.mapping)) {
    if (at > 6) break;
    auto uv = mapping::customCoordinates(o.shape, *c, *e.mesh);
    for (std::size_t i = 0; i < n && i * 2 + 1 < uv.size(); ++i) v[i * 8 + at] = uv[i * 2], v[i * 8 + at + 1] = uv[i * 2 + 1];
    at += 2;
  }
  e.uvs = render::upload(gpu_, v.data(), v.size() * 4, WGPUBufferUsage_Vertex, "texture coordinates");
  return e.uvs;
}

WGPUBuffer SceneCache::noCoordinates(std::uint32_t n) {
  if (!zeros_ || zeroCount_ < n) {
    releaseIf(zeros_, wgpuBufferRelease);
    zeroCount_ = std::max<std::uint32_t>(n * 2, 4096);
    zeros_ = makeBuffer(gpu_.device(), std::uint64_t(zeroCount_) * 32, WGPUBufferUsage_Vertex, "no texture coordinates");  // starts as zeros
  }
  return zeros_;
}

void SceneCache::clear() {
  for (auto& [id, e] : entries_) release(e);
  entries_.clear();
  for (auto& [k, e] : capEntries_) release(e);
  capEntries_.clear();
  capShapes_.clear();
}

std::shared_ptr<const DisplayMesh> SceneCache::mesh(ObjectId id) const {
  auto it = entries_.find(id);
  return it == entries_.end() ? nullptr : it->second.mesh;
}

std::uint64_t SceneCache::triangleCount() const {
  std::uint64_t n = 0;
  for (auto& [id, e] : entries_) n += e.indexCount / 3;
  return n;
}

void SceneCache::sync(const Document& doc) {
  auto t0 = std::chrono::steady_clock::now();
  const auto& objs = doc.state().objects;
  for (auto it = entries_.begin(); it != entries_.end();) {
    auto own = objs.find(owner(it->first));
    if (own == objs.end() || (it->second.part && it->second.revision != own->second->revision)) {
      release(it->second);
      it = entries_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& [id, o] : objs) {
    auto& e = entries_[id];
    if (e.mesh && e.revision == o->revision) continue;
    release(e);
    e.id = id;
    e.revision = o->revision;
    e.taken = o->block.has_value();
    if (o->block) {
      // The whole is kept for snapping and window picks; what is seen are the members.
      std::vector<DisplayMesh> all;
      std::size_t n = 0;
      for (auto& m : blocks::drawn(doc, *o)) {
        auto& p = entries_[partId(id, n++)];
        release(p);
        p.id = id, p.revision = o->revision, p.part = m;
        auto t = std::make_shared<DisplayMesh>(tessellate(m->shape));
        upload(p, t, m->kind() == GeomKind::Curve);
        if (m->annotation) p.pointCount = 0;
        all.push_back(*t);
      }
      e.mesh = std::make_shared<DisplayMesh>(together(all));
      continue;
    }
    upload(e, std::make_shared<DisplayMesh>(tessellate(o->shape)), o->kind() == GeomKind::Curve);
    if (o->annotation) e.pointCount = 0;  // text has points at its corners; they are not point objects
  }
  lastSyncMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// `wholeCurves`: dashes run on from one edge to the next where they join (a polyline is one line).
void SceneCache::upload(Entry& e, std::shared_ptr<const DisplayMesh> m, bool wholeCurves) {
  {
    // Interleave position, normal and face index for the GPU.
    std::vector<std::uint8_t> v(m->positions.size() / 3 * 28);
    for (std::size_t i = 0, n = m->positions.size() / 3; i < n; ++i) {
      float* f = reinterpret_cast<float*>(v.data() + i * 28);
      f[0] = m->positions[i * 3], f[1] = m->positions[i * 3 + 1], f[2] = m->positions[i * 3 + 2];
      f[3] = m->normals[i * 3], f[4] = m->normals[i * 3 + 1], f[5] = m->normals[i * 3 + 2];
      std::uint32_t face = 0;
      std::memcpy(f + 6, &face, 4);
    }
    // Vertices are not shared between faces, so each vertex's face is that of any triangle using it.
    for (std::size_t t = 0; t < m->triangleFace.size(); ++t)
      for (int k = 0; k < 3; ++k) {
        std::uint32_t vi = m->indices[t * 3 + k];
        std::memcpy(v.data() + vi * 28 + 24, &m->triangleFace[t], 4);
      }
    e.vertices = render::upload(gpu_, v.data(), v.size(), WGPUBufferUsage_Vertex, "mesh vertices");
    e.indices = render::upload(gpu_, m->indices.data(), m->indices.size() * 4, WGPUBufferUsage_Index, "mesh indices");
    e.indexCount = std::uint32_t(m->indices.size());
    e.faceRange.clear();
    for (std::size_t t = 0; t < m->triangleFace.size(); ++t) {
      std::size_t f = m->triangleFace[t];
      if (e.faceRange.size() < f) e.faceRange.resize(f, {0u, 0u});
      auto& r = e.faceRange[f - 1];
      if (!r.second) r.first = std::uint32_t(t * 3);
      r.second += 3;
    }
    std::vector<std::uint8_t> ev(m->edgePoints.size() / 3 * 16);
    for (std::size_t i = 0, n = m->edgePoints.size() / 3; i < n; ++i) {
      float* f = reinterpret_cast<float*>(ev.data() + i * 16);
      f[0] = m->edgePoints[i * 3], f[1] = m->edgePoints[i * 3 + 1], f[2] = m->edgePoints[i * 3 + 2];
      std::uint32_t edge = m->segmentEdge[i / 2];
      std::memcpy(f + 3, &edge, 4);
    }
    e.edges = render::upload(gpu_, ev.data(), ev.size(), WGPUBufferUsage_Vertex, "edge vertices");
    std::vector<float> len(m->segmentEdge.size() * 2);
    double run = 0;
    for (std::size_t k = 0; k < m->segmentEdge.size(); ++k) {
      const float* p = m->edgePoints.data() + k * 6;
      bool joined = k > 0 && std::memcmp(p, p - 3, 12) == 0;
      if (k > 0 && !(m->segmentEdge[k] == m->segmentEdge[k - 1] || (wholeCurves && joined))) run = 0;
      double dx = p[3] - p[0], dy = p[4] - p[1], dz = p[5] - p[2];
      len[k * 2] = float(run);
      run += std::sqrt(dx * dx + dy * dy + dz * dz);
      len[k * 2 + 1] = float(run);
    }
    e.lengths = render::upload(gpu_, len.data(), len.size() * 4, WGPUBufferUsage_Vertex, "edge lengths");
    e.edgeVertexCount = std::uint32_t(m->edgePoints.size() / 3);
    e.pointCount = (m->indices.empty() && m->edgePoints.empty()) ? std::uint32_t(m->vertices.size()) : 0;
    e.mesh = std::move(m);
  }
}

std::vector<SceneCache::Cap> SceneCache::caps(const Document& doc, const ViewContext& view) {
  std::vector<Cap> out;
  auto cuts = sections::cuts(doc, view);
  if (cuts.empty()) return out;
  if (capEntries_.size() > 4000) {
    for (auto& [k, e] : capEntries_) release(e);
    capEntries_.clear();
    capShapes_.clear();
  }
  for (auto& c : cuts) {
    auto key = std::make_pair((const void*)c.region.TShape().get(), (const void*)c.outline.TShape().get());
    auto it = capEntries_.find(key);
    if (it == capEntries_.end()) {
      Entry e;
      auto m = std::make_shared<DisplayMesh>(tessellate(c.region.IsNull() ? c.outline : c.region));
      upload(e, m, false);
      it = capEntries_.emplace(key, std::move(e)).first;
      capShapes_.push_back(c.region), capShapes_.push_back(c.outline);  // the key's addresses stay taken
    }
    out.push_back({c.object, c.plane, c.planeIndex, c.frame, &it->second, c.back});
  }
  return out;
}

// ---- viewport renderer ------------------------------------------------------------------------

ViewportRenderer::ViewportRenderer(Gpu& gpu, SceneCache& cache) : gpu_(gpu), cache_(cache) {
  frameBuf_ = makeBuffer(gpu_.device(), sizeof(FrameUniform), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, "frame");
}

ViewportRenderer::~ViewportRenderer() {
  releaseTargets();
  for (auto v : retiredViews_) wgpuTextureViewRelease(v);
  releaseIf(meshPipe_, wgpuRenderPipelineRelease);
  releaseIf(meshXrayPipe_, wgpuRenderPipelineRelease);
  releaseIf(edgePipe_, wgpuRenderPipelineRelease);
  releaseIf(overlayPipe_, wgpuRenderPipelineRelease);
  releaseIf(overlayTopPipe_, wgpuRenderPipelineRelease);
  releaseIf(meshPickPipe_, wgpuRenderPipelineRelease);
  releaseIf(edgePickPipe_, wgpuRenderPipelineRelease);
  for (auto* p : {&capPipe_, &wideEdgePipe_, &wideHiddenPipe_}) releaseIf(*p, wgpuRenderPipelineRelease);
  releaseIf(frameGroup_, wgpuBindGroupRelease);
  releaseIf(shadowFrameGroup_, wgpuBindGroupRelease);
  releaseIf(objectGroup_, wgpuBindGroupRelease);
  for (auto* p : {&shadowPipe_, &meshRenderPipe_, &meshGlassPipe_}) releaseIf(*p, wgpuRenderPipelineRelease);
  releaseIf(shadowView_, wgpuTextureViewRelease);
  releaseIf(dummyDepthView_, wgpuTextureViewRelease);
  releaseIf(shadowTex_, wgpuTextureRelease);
  releaseIf(dummyDepth_, wgpuTextureRelease);
  releaseIf(shadowSampler_, wgpuSamplerRelease);
  releaseIf(groundVerts_, wgpuBufferRelease);
  releaseIf(groundIdx_, wgpuBufferRelease);
  releaseIf(renderLayout_, wgpuPipelineLayoutRelease);
  releaseIf(pipelineLayout_, wgpuPipelineLayoutRelease);
  releaseIf(frameLayout_, wgpuBindGroupLayoutRelease);
  releaseIf(objectLayout_, wgpuBindGroupLayoutRelease);
  releaseIf(frameBuf_, wgpuBufferRelease);
  releaseIf(objectBuf_, wgpuBufferRelease);
  releaseIf(overlayBuf_, wgpuBufferRelease);
}

void ViewportRenderer::createPipelines() {
  WGPUDevice dev = gpu_.device();
  if (!frameLayout_) {
    WGPUBindGroupLayoutEntry fe = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    fe.binding = 0;
    fe.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    fe.buffer.type = WGPUBufferBindingType_Uniform;
    fe.buffer.minBindingSize = sizeof(FrameUniform);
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
    frameLayout_ = wgpuDeviceCreateBindGroupLayout(dev, &fd);

    // Shadow map, a 1x1 stand-in for the shadow pass itself, and the comparison sampler.
    auto depthTex = [&](std::uint32_t size, const char* label) {
      WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
      td.size = {size, size, 1};
      td.format = kDepthFormat;
      td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
      td.label = sv(label);
      return wgpuDeviceCreateTexture(dev, &td);
    };
    shadowTex_ = depthTex(kShadowSize, "sun shadow map");
    shadowView_ = wgpuTextureCreateView(shadowTex_, nullptr);
    dummyDepth_ = depthTex(1, "no shadow");
    dummyDepthView_ = wgpuTextureCreateView(dummyDepth_, nullptr);
    WGPUSamplerDescriptor smd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    smd.compare = WGPUCompareFunction_LessEqual;
    smd.magFilter = WGPUFilterMode_Linear;
    smd.minFilter = WGPUFilterMode_Linear;
    smd.addressModeU = smd.addressModeV = WGPUAddressMode_ClampToEdge;
    shadowSampler_ = wgpuDeviceCreateSampler(dev, &smd);

    WGPUBindGroupLayoutEntry oe = fe;
    oe.buffer.hasDynamicOffset = true;
    oe.buffer.minBindingSize = sizeof(ObjectUniform);
    WGPUBindGroupLayoutDescriptor od = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    od.entryCount = 1;
    od.entries = &oe;
    objectLayout_ = wgpuDeviceCreateBindGroupLayout(dev, &od);

    WGPUBindGroupLayout layouts[2] = {frameLayout_, objectLayout_};
    WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pd.bindGroupLayoutCount = 2;
    pd.bindGroupLayouts = layouts;
    pipelineLayout_ = wgpuDeviceCreatePipelineLayout(dev, &pd);

    // Rendered faces also have a material (group 2) and the object's texture mapping (group 3).
    WGPUBindGroupLayout rl[4] = {frameLayout_, objectLayout_, cache_.materials().materialLayout(), cache_.materials().mappingLayout()};
    WGPUPipelineLayoutDescriptor rpd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    rpd.bindGroupLayoutCount = 4;
    rpd.bindGroupLayouts = rl;
    renderLayout_ = wgpuDeviceCreatePipelineLayout(dev, &rpd);

    auto frameGroup = [&](WGPUTextureView depth) {
      WGPUBindGroupEntry be[3] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
      be[0].binding = 0;
      be[0].buffer = frameBuf_;
      be[0].size = sizeof(FrameUniform);
      be[1].binding = 1;
      be[1].textureView = depth;
      be[2].binding = 2;
      be[2].sampler = shadowSampler_;
      WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
      bd.layout = frameLayout_;
      bd.entryCount = 3;
      bd.entries = be;
      return wgpuDeviceCreateBindGroup(dev, &bd);
    };
    frameGroup_ = frameGroup(shadowView_);
    shadowFrameGroup_ = frameGroup(dummyDepthView_);
  }

  for (auto* p : {&shadowPipe_, &meshRenderPipe_, &meshGlassPipe_, &meshPipe_, &meshXrayPipe_, &edgePipe_, &overlayPipe_, &overlayTopPipe_, &meshPickPipe_, &edgePickPipe_,
                  &capPipe_, &wideEdgePipe_, &wideHiddenPipe_})
    releaseIf(*p, wgpuRenderPipelineRelease);

  WGPUShaderModule sm = gpu_.shader((std::string(shaders::kViewport) + shaders::kMaterial).c_str(), "viewport shaders");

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
    pd.layout = layout ? layout : pipelineLayout_;
    pd.vertex.module = sm;
    pd.vertex.entryPoint = sv(vs);
    pd.vertex.bufferCount = layout ? 2 : 1;
    pd.vertex.buffers = layout ? texVbl : &vbl;
    pd.primitive.topology = topo;
    pd.primitive.cullMode = cull;
    pd.depthStencil = &ds;
    pd.multisample.count = std::uint32_t(samples);
    pd.fragment = &fsd;
    return wgpuDeviceCreateRenderPipeline(gpu_.device(), &pd);
  };

  const int s = msaa_;
  // Faces sit slightly behind edges so edges draw cleanly on top.
  meshPipe_ = make("vs_mesh", "fs_mesh", meshVbl, WGPUPrimitiveTopology_TriangleList, kColorFormat, s, true,
                   WGPUCompareFunction_Greater, 2, false);
  {
    // Depth only, from the sun.
    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = kDepthFormat;
    ds.depthWriteEnabled = WGPUOptionalBool_True;
    ds.depthCompare = WGPUCompareFunction_Less;
    ds.depthBias = 2;
    ds.depthBiasSlopeScale = 2.0f;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = pipelineLayout_;
    pd.vertex.module = sm;
    pd.vertex.entryPoint = sv("vs_shadow");
    pd.vertex.bufferCount = 1;
    pd.vertex.buffers = &meshVbl;
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.depthStencil = &ds;
    pd.multisample.count = 1;
    shadowPipe_ = wgpuDeviceCreateRenderPipeline(gpu_.device(), &pd);
  }
  meshRenderPipe_ = make("vs_render", "fs_render", meshVbl, WGPUPrimitiveTopology_TriangleList, kColorFormat, s, true,
                         WGPUCompareFunction_Greater, 2, false, WGPUCullMode_None, renderLayout_);
  meshGlassPipe_ = make("vs_render", "fs_render", meshVbl, WGPUPrimitiveTopology_TriangleList, kColorFormat, s, false,
                        WGPUCompareFunction_Greater, 2, true, WGPUCullMode_None, renderLayout_);
  meshXrayPipe_ = make("vs_mesh", "fs_mesh", meshVbl, WGPUPrimitiveTopology_TriangleList, kColorFormat, s, false,
                       WGPUCompareFunction_Greater, 2, true);
  edgePipe_ = make("vs_edge", "fs_edge", edgeVbl, WGPUPrimitiveTopology_LineList, kColorFormat, s, true,
                   WGPUCompareFunction_GreaterEqual, 0, true);
  overlayPipe_ = make("vs_overlay", "fs_overlay", ovVbl, WGPUPrimitiveTopology_LineList, kColorFormat, s, false,
                      WGPUCompareFunction_GreaterEqual, 0, true);
  overlayTopPipe_ = make("vs_overlay", "fs_overlay", ovVbl, WGPUPrimitiveTopology_LineList, kColorFormat, s, false,
                         WGPUCompareFunction_Always, 0, true);
  capPipe_ = make("vs_mesh", "fs_cap", meshVbl, WGPUPrimitiveTopology_TriangleList, kColorFormat, s, true,
                  WGPUCompareFunction_Greater, 2, true);
  {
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
    for (bool hidden : {false, true}) {
      WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
      ds.format = kDepthFormat;
      ds.depthWriteEnabled = hidden ? WGPUOptionalBool_False : WGPUOptionalBool_True;
      ds.depthCompare = hidden ? WGPUCompareFunction_Less : WGPUCompareFunction_GreaterEqual;
      WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
      pd.layout = pipelineLayout_;
      pd.vertex.module = sm, pd.vertex.entryPoint = sv("vs_wide"), pd.vertex.bufferCount = 2, pd.vertex.buffers = vb;
      pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
      pd.depthStencil = &ds;
      pd.multisample.count = std::uint32_t(s);
      fsd.entryPoint = sv(hidden ? "fs_wide_hidden" : "fs_wide");
      pd.fragment = &fsd;
      (hidden ? wideHiddenPipe_ : wideEdgePipe_) = wgpuDeviceCreateRenderPipeline(gpu_.device(), &pd);
    }
  }
  meshPickPipe_ = make("vs_mesh", "fs_mesh_pick", meshVbl, WGPUPrimitiveTopology_TriangleList, kIdFormat, 1, true,
                       WGPUCompareFunction_Greater, 2, false);
  edgePickPipe_ = make("vs_edge", "fs_edge_pick", edgeVbl, WGPUPrimitiveTopology_LineList, kIdFormat, 1, true,
                       WGPUCompareFunction_GreaterEqual, 0, false);
  wgpuShaderModuleRelease(sm);
  pipelineMsaa_ = msaa_;
}

void ViewportRenderer::releaseTargets() {
  releaseIf(colorView_, wgpuTextureViewRelease);
  if (resolveView_) retiredViews_.push_back(resolveView_);
  resolveView_ = nullptr;
  releaseIf(depthView_, wgpuTextureViewRelease);
  releaseIf(idsView_, wgpuTextureViewRelease);
  releaseIf(idDepthView_, wgpuTextureViewRelease);
  releaseIf(color_, wgpuTextureRelease);
  releaseIf(resolve_, wgpuTextureRelease);
  releaseIf(depth_, wgpuTextureRelease);
  releaseIf(ids_, wgpuTextureRelease);
  releaseIf(idDepth_, wgpuTextureRelease);
}

void ViewportRenderer::createTargets() {
  releaseTargets();
  auto tex = [&](WGPUTextureFormat f, WGPUTextureUsage u, int samples, const char* label) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {tw_, th_, 1};
    td.format = f;
    td.usage = u;
    td.sampleCount = std::uint32_t(samples);
    td.label = sv(label);
    return wgpuDeviceCreateTexture(gpu_.device(), &td);
  };
  const bool ms = msaa_ > 1;
  if (ms) color_ = tex(kColorFormat, WGPUTextureUsage_RenderAttachment, msaa_, "viewport msaa colour");
  resolve_ = tex(kColorFormat,
                 WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc,
                 1, "viewport colour");
  depth_ = tex(kDepthFormat, WGPUTextureUsage_RenderAttachment, msaa_, "viewport depth");
  ids_ = tex(kIdFormat, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc, 1, "viewport ids");
  idDepth_ = tex(kDepthFormat, WGPUTextureUsage_RenderAttachment, 1, "viewport id depth");
  if (ms) colorView_ = wgpuTextureCreateView(color_, nullptr);
  resolveView_ = wgpuTextureCreateView(resolve_, nullptr);
  depthView_ = wgpuTextureCreateView(depth_, nullptr);
  idsView_ = wgpuTextureCreateView(ids_, nullptr);
  idDepthView_ = wgpuTextureCreateView(idDepth_, nullptr);
}

void ViewportRenderer::resize(std::uint32_t w, std::uint32_t h) {
  w = std::max<std::uint32_t>(w, 1);
  h = std::max<std::uint32_t>(h, 1);
  w_ = w;
  h_ = h;
  if (resolve_ && w <= tw_ && h <= th_) return;
  // Grow in 256-pixel steps and never shrink.
  tw_ = std::max(tw_, (w + 255) & ~255u);
  th_ = std::max(th_, (h + 255) & ~255u);
  createTargets();
}

void ViewportRenderer::writeObjectUniforms(const Document& doc, const Camera& cam, const DisplayOptions& opt,
                                           std::vector<ObjectId>& order, bool pick) {
  order.clear();
  slotToId_.clear();
  lines_.clear();
  capSlots_.clear();
  const bool hiddenLine = opt.hiddenLine && !opt.rendered;
  const bool wire = !opt.shaded && !opt.rendered && !hiddenLine;
  const Color paper{std::uint8_t(opt.background[0] * 255), std::uint8_t(opt.background[1] * 255), std::uint8_t(opt.background[2] * 255)};
  // How each layer looks from here, worked out once.
  const auto looks = doc.layerLooks(opt.view);
  std::set<ObjectId> hiddenHere;
  if (opt.view.detail)
    if (auto d = doc.get(opt.view.detail); d && d->detail) hiddenHere = d->detail->hidden;
  auto look = [&](const Object& o) -> const LayerLook* {
    auto it = looks.find(o.layer);
    return it == looks.end() ? nullptr : &it->second;
  };
  auto shown = [&](const Object& o) {
    if (o.space != opt.view.space() || o.hidden || hiddenHere.count(o.id)) return false;
    if (opt.printDisplay && clip::isClippingPlane(o)) return false;          // they cut, but do not print
    auto* k = look(o);
    return !k || k->visible;
  };
  const auto clips = clip::active(doc, clip::kMaxPlanes, opt.view);
  auto penOf = [&](const Object& o) {   // mm, or kNoPrint
    auto* k = look(o);
    double w = o.plot.printWidth ? *o.plot.printWidth : k ? k->printWidth : 0;
    return w < 0 ? kNoPrint : w == 0 ? doc.state().defaultPrintWidth : w;
  };
  auto lineColor = [&](const Object& o) {
    auto* k = look(o);
    Color c = o.color ? *o.color : k ? k->color : Color{};
    if (opt.printDisplay && !opt.displayColors && !o.plot.printColorByDisplay) c = o.plot.printColor ? *o.plot.printColor : k ? k->printColor : Color{0, 0, 0};
    if (opt.printDisplay && opt.grayscale) {
      std::uint8_t g = std::uint8_t(0.299 * c.r + 0.587 * c.g + 0.114 * c.b);
      c = Color{g, g, g};
    }
    return c;
  };
  auto setLine = [&](ObjectUniform& u, const Object& o, double width, const Linetype* lt) {
    u.line[0] = float(width);
    if (!lt || !opt.linetypes || lt->dashes.size() < 2) return;
    u.line[1] = float(std::min<std::size_t>(lt->dashes.size(), 8));
    u.line[2] = float(opt.patternScale * o.plot.linetypeScale);
    for (std::size_t i = 0; i < 8 && i < lt->dashes.size(); ++i) u.dash[i] = float(lt->dashes[i]), u.line[3] += float(lt->dashes[i]);
  };
  ghost_.clear();
  looks_.clear();
  draws_.clear();
  cache_.materials().setWait(opt.waitForTextures);
  std::vector<std::uint8_t> data;
  // In their usual order, but flat things with a draw order after (over) the ones below them.
  std::vector<std::pair<int, const std::pair<const ObjectId, SceneCache::Entry>*>> all;
  for (auto& kv : cache_.entries()) {
    auto o = kv.second.part ? kv.second.part : doc.get(SceneCache::owner(kv.first));
    all.push_back({o ? o->plot.drawOrder : 0, &kv});
  }
  std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.first < b.first; });
  for (auto& [rank, kv] : all) {
    const auto& [key, entry] = *kv;
    const ObjectId id = SceneCache::owner(key);
    auto o = entry.part ? entry.part : doc.get(id);
    if (!o || entry.taken) continue;
    if (entry.part)
      if (auto u = doc.get(id); !u || (!shown(*u) && !(u->hidden && opt.showHidden))) continue;
    const bool ghost = o->hidden && opt.showHidden && o->space == opt.view.space();
    if (!shown(*o) && !ghost) continue;
    const double pen = penOf(*o);
    if (opt.printDisplay && pen < 0 && !pick) continue;   // does not print
    order.push_back(key);
    slotToId_.push_back(id);
    ObjectUniform u{};
    Vec3 off = entry.mesh->origin - cam.target;
    u.offset[0] = float(off.x), u.offset[1] = float(off.y), u.offset[2] = float(off.z);
    bool sel = opt.showSelection && doc.selection().count(id) > 0;
    Color c = lineColor(*o);
    if (opt.printDisplay && entry.indexCount) c = o->color ? *o->color : look(*o) ? look(*o)->color : Color{};  // faces keep their display colour
    // Very dark layer colours (the default black) shade as a neutral light grey, like most modellers.
    bool curveLike = entry.indexCount == 0;
    Color face = c;
    if (!curveLike && int(c.r) + c.g + c.b < 90) face = Color{205, 205, 200};
    if (sel) face = Color{std::uint8_t((face.r + opt.selection.r) / 2), std::uint8_t((face.g + opt.selection.g) / 2),
                          std::uint8_t((face.b + opt.selection.b) / 2)};
    // Locked objects are drawn greyed, like Rhino's locked colour.
    const bool locked = o->locked || (look(*o) && look(*o)->locked);
    if (locked && !sel && !opt.printDisplay)
      face = Color{std::uint8_t((face.r + 2 * 160) / 3), std::uint8_t((face.g + 2 * 160) / 3), std::uint8_t((face.b + 2 * 160) / 3)};
    if (hiddenLine && !ghost) face = paper;
    // An object's own display mode wins over the view's.
    const std::string& own = o->plot.display;
    const Look mine = curveLike || pick || hiddenLine || ghost || own.empty() ? Look::View : own == "Wireframe" ? Look::None : own == "Ghosted" ? Look::Clear : own == "Shaded" ? Look::Plain : Look::Real;
    looks_.push_back(mine);
    setColor(u.color, face, (opt.xray || ghost || mine == Look::Clear) ? 0.35f : 1.0f);
    if (!curveLike && (mine == Look::Real || (opt.rendered && mine == Look::View))) {
      if (sel) setColor(u.color2, opt.selection, 0.18f), face = c;
      setColor(u.color, face, ghost ? 0.35f : 1.0f);
      u.mat[1] = 0.5f;
      if (!ghost) addDraws(doc, cam, key, *o, entry, slotToId_.size() - 1);
    }
    ghost_.push_back(ghost);
    Color ec = sel ? opt.selection : (curveLike || wire || hiddenLine || opt.printDisplay) ? lineColor(*o) : opt.edgeColor;
    if (locked && !sel && !opt.printDisplay) ec = Color{std::uint8_t((ec.r + 2 * 150) / 3), std::uint8_t((ec.g + 2 * 150) / 3), std::uint8_t((ec.b + 2 * 150) / 3)};
    if (ghost && !sel) ec = Color{150, 150, 160};
    setColor(u.edgeColor, ec, 1.0f);
    u.ids[0] = std::uint32_t(slotToId_.size());
    u.ids[2] = clip::isClippingPlane(*o) ? ~0u : spared(clips, *o);
    SlotLine line;
    line.width = opt.printDisplay ? std::max(1.0f, float(pen * opt.pixelsPerMm)) : 1.0f;
    setLine(u, *o, line.width, &doc.linetypeOf(*o));
    line.wide = line.width > 1.25f || u.line[1] > 1.5f || opt.hiddenDashed;
    line.picked = sel;
    lines_.push_back(line);
    std::size_t at = data.size();
    data.resize(at + kObjStride, 0);
    std::memcpy(data.data() + at, &u, sizeof u);
  }
  const std::size_t objectSlots = slotToId_.size();
  // Then what clipping planes cut: a filled, hatched face and an outline for each object.
  if (opt.sections && opt.view.space() == 0) {
    for (auto& cap : cache_.caps(doc, opt.view)) {
      auto o = doc.get(cap.object), po = doc.get(cap.plane);
      if (!o || !shown(*o)) continue;
      const double pen = penOf(*o);
      if (opt.printDisplay && pen < 0 && !pick) continue;
      static const SectionStyle plain;
      const SectionStyle* st = doc.sectionStyle(*o, po.get());
      if (!st) st = &plain;
      auto slotOf = [&](const ObjectUniform& u) {
        std::size_t at = data.size();
        data.resize(at + kObjStride, 0);
        std::memcpy(data.data() + at, &u, sizeof u);
        slotToId_.push_back(cap.object);
        return slotToId_.size() - 1;
      };
      ObjectUniform u{};
      Vec3 off = cap.entry->mesh->origin - cam.target;
      u.offset[0] = float(off.x), u.offset[1] = float(off.y), u.offset[2] = float(off.z);
      u.ids[0] = std::uint32_t(slotToId_.size() + 1);
      u.ids[1] = std::uint32_t(cap.planeIndex + 1);
      u.ids[2] = spared(clips, *o);
      const bool sel = doc.selection().count(cap.object) > 0;
      const Color own = lineColor(*o);
      auto tint = [&](Color c) {
        if (opt.printDisplay && opt.grayscale) {
          std::uint8_t g = std::uint8_t(0.299 * c.r + 0.587 * c.g + 0.114 * c.b);
          c = Color{g, g, g};
        }
        return sel ? Color{std::uint8_t((c.r + opt.selection.r) / 2), std::uint8_t((c.g + opt.selection.g) / 2), std::uint8_t((c.b + opt.selection.b) / 2)} : c;
      };
      if (cap.entry->indexCount) {
        const HatchPattern* hp = st->hatch.empty() || (wire && cap.back) ? nullptr : doc.hatch(st->hatch);
        const bool viewportFill = st->background == SectionStyle::Background::Viewport && !wire;
        bool fill = st->background == SectionStyle::Background::Color || viewportFill || (hp && hp->solid);
        Color back = st->backgroundColor.value_or(own);
        if (st->background != SectionStyle::Background::Color) {
          back = o->color ? *o->color : look(*o) ? look(*o)->color : own;
          if (int(back.r) + back.g + back.b < 90) back = Color{205, 205, 200};
          if (hiddenLine) back = paper;
        }
        Color ink = st->hatchColor.value_or(own);
        if (hp && hp->solid) back = ink;
        // Hatch and fill in the same colour would leave nothing to see.
        else if (fill && !st->hatchColor && std::abs(ink.r - back.r) + std::abs(ink.g - back.g) + std::abs(ink.b - back.b) < 60)
          ink = back.r * 0.3 + back.g * 0.59 + back.b * 0.11 > 45 ? Color{20, 20, 20} : Color{235, 235, 235};
        setColor(u.color, tint(back), 1.0f);
        setColor(u.color2, tint(ink), 1.0f);
        const Plane& f = cap.frame;
        auto axis = [&](float out[4], const Vec3& a) {
          out[0] = float(a.x), out[1] = float(a.y), out[2] = float(a.z), out[3] = float(a.dot(f.origin - cam.target));
        };
        axis(u.hatchU, f.xAxis), axis(u.hatchV, f.yAxis);
        if (hp && !hp->solid) {
          const double kRad = 3.14159265358979323846 / 180, r = st->hatchAngle * kRad;
          std::size_t n = std::min<std::size_t>(hp->lines.size(), 6);
          u.hatchInfo[0] = float(n);
          for (std::size_t k = 0; k < n; ++k) {
            const auto& h = hp->lines[k];
            double a = h.angleDeg * kRad + r;
            float* q = u.hatch[k * 2];
            q[0] = float(std::cos(a)), q[1] = float(std::sin(a));
            q[2] = float(h.baseX * std::cos(r) - h.baseY * std::sin(r)), q[3] = float(h.baseX * std::sin(r) + h.baseY * std::cos(r));
            q[4] = float(h.offsetX), q[5] = float(h.offsetY);
            if (h.dashes.size() >= 2) q[6] = float(h.dashes[0]), q[7] = float(h.dashes[1]);
          }
        }
        u.hatchInfo[1] = float(opt.hatchScale * st->hatchScale);
        u.hatchInfo[2] = opt.printDisplay ? float(std::max(0.5, pen * opt.pixelsPerMm / 2)) : 0.5f;
        u.hatchInfo[3] = fill ? 0.f : 1.f;
        if (fill || u.hatchInfo[0] > 0) capSlots_.push_back({cap.entry, slotOf(u), true, false});
      }
      if (st->boundary && cap.entry->edgeVertexCount) {
        ObjectUniform v = u;
        v.ids[0] = std::uint32_t(slotToId_.size() + 1);
        std::memset(v.hatchInfo, 0, sizeof v.hatchInfo);
        Color bc = st->boundaryColor.value_or(shownAsWire(opt) ? own : opt.edgeColor);
        setColor(v.edgeColor, sel ? opt.selection : tint(bc), 1.0f);
        double px = (opt.printDisplay ? pen * opt.pixelsPerMm : 1.0) * std::max(0.0, st->boundaryWidthScale);
        const Linetype* lt = st->boundaryLinetype.empty() ? nullptr : doc.linetype(st->boundaryLinetype);
        setLine(v, *o, std::max(1.0, px), lt);
        capSlots_.push_back({cap.entry, slotOf(v), false, true});
      }
    }
  }
  // The ground plane takes the slot after the objects.
  groundSlot_ = slotToId_.size();
  (void)objectSlots;
  if (groundOn_) {
    ObjectUniform u{};
    Vec3 off = groundBox_.min - cam.target;
    u.offset[0] = float(off.x), u.offset[1] = float(off.y), u.offset[2] = float(off.z);
    setColor(u.color, Color{214, 210, 202}, 1.0f);
    u.mat[1] = 0.85f, u.mat[2] = float((groundBox_.max.x - groundBox_.min.x) / 2);
    std::size_t at = data.size();
    data.resize(at + kObjStride, 0);
    std::memcpy(data.data() + at, &u, sizeof u);
  }
  if (data.empty()) data.resize(kObjStride, 0);
  if (!objectBuf_ || objectBufSize_ < data.size()) {
    releaseIf(objectGroup_, wgpuBindGroupRelease);
    releaseIf(objectBuf_, wgpuBufferRelease);
    objectBufSize_ = std::max<std::uint64_t>(data.size() * 2, kObjStride * 64);
    objectBuf_ = makeBuffer(gpu_.device(), objectBufSize_, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, "objects");
    WGPUBindGroupEntry be = WGPU_BIND_GROUP_ENTRY_INIT;
    be.binding = 0;
    be.buffer = objectBuf_;
    be.size = sizeof(ObjectUniform);
    WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bd.layout = objectLayout_;
    bd.entryCount = 1;
    bd.entries = &be;
    objectGroup_ = wgpuDeviceCreateBindGroup(gpu_.device(), &bd);
  }
  wgpuQueueWriteBuffer(gpu_.queue(), objectBuf_, 0, data.data(), data.size());
}

// The runs of faces of an object that share a material, opaque ones in any order, see-through ones from the back.
void ViewportRenderer::addDraws(const Document& doc, const Camera& cam, ObjectId id, const Object& o, const SceneCache::Entry& e, std::size_t slot) {
  MaterialCache& mc = cache_.materials();
  auto needsStored = [&](const MaterialPtr& m) {
    if (m)
      for (auto& t : m->tex)
        if (t.active() && t.projection != TexProjection::Flat) {
          auto* c = o.mapping ? o.mapping->channel(t.channel) : nullptr;
          if (!c && t.projection == TexProjection::Box) continue;
          if (!c || c->type == MappingType::Surface || c->type == MappingType::Custom || c->type == MappingType::Unwrap) return true;
        }
    return false;
  };
  auto add = [&](const MaterialPtr& m, std::uint32_t first, std::uint32_t count, const Vec3& centre) {
    if (!count) return;
    Draw d;
    d.slot = slot, d.first = first, d.count = count;
    d.material = mc.material(doc, m);
    d.mapping = m ? cache_.mappingGroup(id, o) : mc.noMapping();
    const auto n = std::uint32_t(e.mesh->positions.size() / 3);
    d.uvs = needsStored(m) ? cache_.textureCoordinates(id, o) : cache_.noCoordinates(n);
    d.glass = m && m->opacity < 0.99f;
    d.distance = cam.perspective() ? (centre - cam.eye()).length() : (centre - cam.target).dot(cam.forward());
    draws_.push_back(d);
  };
  const MaterialPtr own = materialOf(doc, o);
  bool perFace = false;
  std::vector<MaterialPtr> face(e.faceRange.size());
  for (std::size_t f = 0; f < e.faceRange.size(); ++f) {
    face[f] = f < o.faceMaterials.size() ? materialOfFace(doc, o, f + 1) : own;
    perFace = perFace || face[f] != own;
  }
  auto faceCentre = [&](std::size_t f) {
    Vec3 c;
    const auto [first, count] = e.faceRange[f];
    for (std::uint32_t k = 0; k < count; ++k) {
      const float* p = &e.mesh->positions[std::size_t(e.mesh->indices[first + k]) * 3];
      c += Vec3{p[0], p[1], p[2]};
    }
    return e.mesh->origin + (count ? c / double(count) : c);
  };
  if (!perFace) {
    if (own && own->opacity < 0.99f && e.faceRange.size() > 1 && e.faceRange.size() <= 200) {
      // Glass: its own far side is drawn before its near side.
      for (std::size_t f = 0; f < e.faceRange.size(); ++f) add(own, e.faceRange[f].first, e.faceRange[f].second, faceCentre(f));
    } else {
      add(own, 0, e.indexCount, e.mesh->box.center());
    }
    return;
  }
  for (std::size_t f = 0; f < face.size();) {
    std::size_t k = f + 1;
    std::uint32_t count = e.faceRange[f].second;
    const bool glass = face[f] && face[f]->opacity < 0.99f;
    while (!glass && k < face.size() && face[k] == face[f]) count += e.faceRange[k++].second;
    std::size_t s = f;
    while (s < k && !e.faceRange[s].second) ++s;  // a face without triangles has no start
    if (s < k) add(face[f], e.faceRange[s].first, count, glass ? faceCentre(f) : e.mesh->box.center());
    f = k;
  }
}

void ViewportRenderer::drawScene(WGPURenderPassEncoder pass, const std::vector<ObjectId>& order, bool pick,
                                 const DisplayOptions& opt) {
  wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
  const auto& entries = cache_.entries();
  auto bindObject = [&](std::size_t slot) {
    std::uint32_t off = std::uint32_t(slot * kObjStride);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
  };
  auto lookAt = [&](std::size_t i) { return pick || i >= looks_.size() ? Look::View : looks_[i]; };
  auto drawFaces = [&](bool ghostPass, std::optional<Look> only = {}) {
    for (std::size_t i = 0; i < order.size(); ++i) {
      const auto& e = entries.at(order[i]);
      if (!e.indexCount) continue;
      if (only ? lookAt(i) != *only : lookAt(i) != Look::View) continue;
      // Hidden objects shown for picking are drawn see-through, after everything else.
      if (!pick && (i < ghost_.size() && ghost_[i]) != ghostPass) continue;
      bindObject(i);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.vertices, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderSetIndexBuffer(pass, e.indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderDrawIndexed(pass, e.indexCount, 1, 0, 0, 0);
    }
  };
  auto drawMaterials = [&](bool glass) {
    for (const Draw& d : draws_) {
      if (d.glass != glass) continue;
      const auto& e = entries.at(order[d.slot]);
      bindObject(d.slot);
      wgpuRenderPassEncoderSetBindGroup(pass, 2, d.material, 0, nullptr);
      wgpuRenderPassEncoderSetBindGroup(pass, 3, d.mapping, 0, nullptr);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.vertices, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 1, d.uvs, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderSetIndexBuffer(pass, e.indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderDrawIndexed(pass, d.count, 1, d.first, 0, 0);
    }
  };
  if (opt.shaded || opt.rendered || opt.hiddenLine || pick) {
    bool rend = opt.rendered && !pick && !opt.xray;
    wgpuRenderPassEncoderSetPipeline(pass, pick ? meshPickPipe_ : rend ? meshRenderPipe_ : (opt.xray ? meshXrayPipe_ : meshPipe_));
    if (rend) {
      drawMaterials(false);
      std::stable_sort(draws_.begin(), draws_.end(), [](const Draw& a, const Draw& b) { return a.distance > b.distance; });
      wgpuRenderPassEncoderSetPipeline(pass, meshGlassPipe_);
      drawMaterials(true);
    } else {
      drawFaces(false);
    }
    if (!pick && std::find(ghost_.begin(), ghost_.end(), true) != ghost_.end()) {
      wgpuRenderPassEncoderSetPipeline(pass, meshXrayPipe_);
      drawFaces(true);
    }
  }
  // Objects with a display mode of their own, whatever the view's is.
  if (!pick) {
    auto have = [&](Look l) { return std::find(looks_.begin(), looks_.end(), l) != looks_.end(); };
    const bool rend = opt.rendered && !opt.xray;
    if (have(Look::Plain)) wgpuRenderPassEncoderSetPipeline(pass, meshPipe_), drawFaces(false, Look::Plain);
    if (have(Look::Real) && !rend) {
      wgpuRenderPassEncoderSetPipeline(pass, meshRenderPipe_), drawMaterials(false);
      wgpuRenderPassEncoderSetPipeline(pass, meshGlassPipe_), drawMaterials(true);
    }
    if (have(Look::Clear)) wgpuRenderPassEncoderSetPipeline(pass, meshXrayPipe_), drawFaces(false, Look::Clear);
  }
  // Cut faces of clipping planes.
  if (!capSlots_.empty()) {
    wgpuRenderPassEncoderSetPipeline(pass, pick ? meshPickPipe_ : capPipe_);
    for (auto& c : capSlots_)
      if (c.fill) {
        bindObject(c.slot);
        wgpuRenderPassEncoderSetVertexBuffer(pass, 0, c.entry->vertices, 0, WGPU_WHOLE_SIZE);
        wgpuRenderPassEncoderSetIndexBuffer(pass, c.entry->indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
        wgpuRenderPassEncoderDrawIndexed(pass, c.entry->indexCount, 1, 0, 0, 0);
      }
  }
  if (!pick) {
    const bool noEdges = !opt.edges || opt.rendered;
    if (opt.hiddenLine && opt.hiddenDashed && !opt.rendered)
      for (std::size_t i = 0; i < order.size(); ++i)
        if (const auto& e = entries.at(order[i]); e.edgeVertexCount && e.indexCount) drawWide(pass, e, i, true);
    for (std::size_t i = 0; i < order.size(); ++i) {
      const auto& e = entries.at(order[i]);
      if (!e.edgeVertexCount || (noEdges && e.indexCount) || !(i < lines_.size() && lines_[i].wide)) continue;
      drawWide(pass, e, i, false);
    }
    for (auto& c : capSlots_)
      if (c.outline) drawWide(pass, *c.entry, c.slot, false);
  }
  wgpuRenderPassEncoderSetPipeline(pass, pick ? edgePickPipe_ : edgePipe_);
  for (std::size_t i = 0; i < order.size(); ++i) {
    const auto& e = entries.at(order[i]);
    if (!e.edgeVertexCount) continue;
    if (!pick && i < lines_.size() && lines_[i].wide) continue;
    // Surface edges can be hidden; curves are always drawn.
    // Rendered hides surface edges, as Rhino does, but shows those of picked objects in the highlight colour.
    if (!pick && (!opt.edges || (opt.rendered && !(i < lines_.size() && lines_[i].picked))) && e.indexCount) continue;
    bindObject(i);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.edges, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDraw(pass, e.edgeVertexCount, 1, 0, 0);
  }
}

void ViewportRenderer::drawWide(WGPURenderPassEncoder pass, const SceneCache::Entry& e, std::size_t slot, bool hidden) {
  if (!e.edges || !e.lengths) return;
  std::uint32_t off = std::uint32_t(slot * kObjStride);
  wgpuRenderPassEncoderSetPipeline(pass, hidden ? wideHiddenPipe_ : wideEdgePipe_);
  wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
  wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.edges, 0, WGPU_WHOLE_SIZE);
  wgpuRenderPassEncoderSetVertexBuffer(pass, 1, e.lengths, 0, WGPU_WHOLE_SIZE);
  wgpuRenderPassEncoderDraw(pass, 6, e.edgeVertexCount / 2, 0, 0);
}

void ViewportRenderer::gridLines(const Camera& cam, const DisplayOptions& opt, std::vector<float>& out) const {
  Plane cp = cam.cplane();
  double mmpp = cam.mmPerPixel(std::max<double>(h_, 1));
  // Minor spacing: the power of ten that keeps lines at least ~12 px apart.
  double minor = std::pow(10.0, std::ceil(std::log10(std::max(mmpp * 12, 1e-6))));
  double major = minor * 10;
  // Cover the scene and the area around the camera, but keep lines short enough
  // that perspective clipping stays exact.
  double reach = std::max(cam.sceneRadius * 2.5, cam.perspective() ? cam.distance * 1.5 : cam.orthoHeight * 1.2);
  int count = std::clamp(int(std::ceil(reach / minor)), 10, 100);
  Vec3 n = cp.normal();
  Vec3 c = cam.target - n * ((cam.target - cp.origin).dot(n));
  double cu = std::round((c - cp.origin).dot(cp.xAxis) / major) * major;
  double cv = std::round((c - cp.origin).dot(cp.yAxis) / major) * major;
  double ext = minor * count;
  // Clip each line to the view volume on the CPU (Liang-Barsky in clip space).
  // Long grid lines that leave the screen far to the side upset some drivers.
  const Mat4 vp = cam.viewProjection(wholeAspect(cam, w_, h_));
  auto push = [&](Vec3 a, Vec3 b, float r, float g, float bl, float al) {
    if (!clipToView(vp, cam.target, a, b)) return;
    for (const Vec3* p : {&a, &b}) {
      Vec3 q = *p - cam.target;
      out.insert(out.end(), {float(q.x), float(q.y), float(q.z), r, g, bl, al});
    }
  };
  for (int i = -count; i <= count; ++i) {
    double u = cu + i * minor, v = cv + i * minor;
    bool mu = std::abs(std::remainder(u, major)) < minor * 0.01, mv = std::abs(std::remainder(v, major)) < minor * 0.01;
    bool axisU = opt.axes && std::abs(u) < minor * 0.01, axisV = opt.axes && std::abs(v) < minor * 0.01;
    float gu = mu ? 0.42f : 0.62f, gv = mv ? 0.42f : 0.62f;
    // Line of constant u (parallel to the y axis)
    if (axisU) push(cp.toWorld(u, cv - ext), cp.toWorld(u, cv + ext), 0.15f, 0.55f, 0.15f, 1.0f);
    else push(cp.toWorld(u, cv - ext), cp.toWorld(u, cv + ext), gu, gu, gu, mu ? 0.9f : 0.6f);
    if (axisV) push(cp.toWorld(cu - ext, v), cp.toWorld(cu + ext, v), 0.70f, 0.15f, 0.15f, 1.0f);
    else push(cp.toWorld(cu - ext, v), cp.toWorld(cu + ext, v), gv, gv, gv, mv ? 0.9f : 0.6f);
  }
}

void ViewportRenderer::render(const Document& doc, const Camera& cam, const DisplayOptions& opt,
                              const std::vector<OverlayLine>& overlay) {
  if (!w_ || !h_) resize(640, 480);
  int wantMsaa = std::max(1, opt.msaa);
  if (wantMsaa != msaa_ || pipelineMsaa_ != msaa_) {
    msaa_ = wantMsaa;
    createTargets();
    createPipelines();
  }
  cache_.sync(doc);
  cache_.materials().tick();
  lastShowHidden_ = opt.showHidden;

  // Ground plane and sun shadows for Rendered views.
  BBox scene = doc.boundingBox();
  groundOn_ = opt.rendered && opt.groundPlane && scene.valid();
  if (groundOn_) {
    double r = std::max(scene.diagonal(), 1.0) * 3.0;
    Vec3 c = scene.center();
    BBox gb;
    gb.add({c.x - r, c.y - r, scene.min.z});
    gb.add({c.x + r, c.y + r, scene.min.z});
    if (!groundVerts_ || !(gb.min == groundBox_.min && gb.max == groundBox_.max)) {
      groundBox_ = gb;
      float w = float(gb.max.x - gb.min.x), d = float(gb.max.y - gb.min.y);
      // Two triangles, local to the box corner: position, normal, face id 0.
      struct V { float p[3], n[3]; std::uint32_t f; };
      V v[4] = {{{0, 0, -0.5f}, {0, 0, 1}, 0}, {{w, 0, -0.5f}, {0, 0, 1}, 0}, {{w, d, -0.5f}, {0, 0, 1}, 0},
                {{0, d, -0.5f}, {0, 0, 1}, 0}};
      std::uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
      releaseIf(groundVerts_, wgpuBufferRelease);
      releaseIf(groundIdx_, wgpuBufferRelease);
      groundVerts_ = upload(gpu_, v, sizeof v, WGPUBufferUsage_Vertex, "ground vertices");
      groundIdx_ = upload(gpu_, idx, sizeof idx, WGPUBufferUsage_Index, "ground indices");
    }
  }

  FrameUniform fu{};
  auto vp = cam.viewProjection(wholeAspect(cam, w_, h_));
  const bool shadows = opt.rendered && opt.shadows && scene.valid();
  if (shadows) {
    // Orthographic view from the sun over the model (target-relative coordinates).
    Vec3 c = scene.center() - cam.target;
    double R = std::max(scene.diagonal() * 0.6, 1.0);
    Vec3 f = kSunDir * -1.0;
    Vec3 rgt = f.cross(Vec3{0, 0, 1}).normalized();
    Vec3 up = rgt.cross(f);
    auto set = [&](int row, const Vec3& a, double scale, double add) {
      fu.sunViewProj[0 * 4 + row] = float(a.x * scale);
      fu.sunViewProj[1 * 4 + row] = float(a.y * scale);
      fu.sunViewProj[2 * 4 + row] = float(a.z * scale);
      fu.sunViewProj[3 * 4 + row] = float(add);
    };
    set(0, rgt, 1 / R, -rgt.dot(c) / R);
    set(1, up, 1 / R, -up.dot(c) / R);
    set(2, f, 0.5 / R, (-f.dot(c) + R) / (2 * R));
    fu.sunViewProj[3 * 4 + 3] = 1;
    fu.shadow[0] = 1;
    fu.shadow[1] = float(2 * R / kShadowSize);
  }
  std::memcpy(fu.viewProj, vp.data(), sizeof fu.viewProj);
  Vec3 f = cam.forward();
  fu.viewDir[0] = float(f.x), fu.viewDir[1] = float(f.y), fu.viewDir[2] = float(f.z);
  fu.target[0] = float(cam.target.x), fu.target[1] = float(cam.target.y), fu.target[2] = float(cam.target.z);
  fillClips(fu, doc, cam, opt.view);
  Vec3 eye = cam.eye() - cam.target;
  fu.eye[0] = float(eye.x), fu.eye[1] = float(eye.y), fu.eye[2] = float(eye.z), fu.eye[3] = cam.perspective() ? 1.f : 0.f;
  fu.sky[0] = 0.80f, fu.sky[1] = 0.84f, fu.sky[2] = 0.88f;
  fu.screen[0] = float(w_), fu.screen[1] = float(h_);
  // Lift wide lines off the faces they edge: by about two pixels' depth.
  if (!cam.perspective()) {
    double D = std::max(cam.distance, 4 * std::max(cam.sceneRadius, 1e-3)) + 4 * std::max(cam.sceneRadius, 1e-3);
    fu.screen[2] = float(2 * cam.mmPerPixel(wholeHeight(cam, h_)) / (2 * D));
  } else {
    fu.screen[2] = float(2e-6);
  }
  pickView_ = opt.view, pickSections_ = opt.sections;
  fu.params[1] = opt.rendered ? 1.0f : opt.hiddenLine ? 2.0f : 0.0f;
  fu.params[2] = float(opt.analysis);
  fu.params[3] = opt.curvatureRed;
  wgpuQueueWriteBuffer(gpu_.queue(), frameBuf_, 0, &fu, sizeof fu);

  std::vector<ObjectId> order;
  writeObjectUniforms(doc, cam, opt, order);

  // Grid, point markers and command overlays as one coloured line list.
  std::vector<float> grid, top;
  if (opt.grid && !groundOn_) gridLines(cam, opt, grid);  // the ground would hide all but stray ends of it
  auto pushTop = [&](const Vec3& a, const Vec3& b, const Color& c) {
    for (const Vec3* p : {&a, &b}) {
      Vec3 q = *p - cam.target;
      top.insert(top.end(), {float(q.x), float(q.y), float(q.z), c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f});
    }
  };
  double px = cam.mmPerPixel(wholeHeight(cam, h_));
  for (auto& [key, e] : cache_.entries()) {
    if (!e.pointCount) continue;
    const ObjectId id = SceneCache::owner(key);
    auto o = e.part ? e.part : doc.get(id);
    if (!o || (e.part && !doc.isVisible(*doc.get(id), opt.view)) || !doc.isVisible(*o, opt.view)) continue;
    if (opt.printDisplay && doc.printWidth(*o, opt.view) < 0) continue;
    Color c = doc.selection().count(id) ? opt.selection : opt.printDisplay && !opt.displayColors ? doc.printColor(*o, opt.view) : doc.displayColor(*o, opt.view);
    Vec3 r = cam.right() * (4 * px), u = cam.up() * (4 * px);
    for (auto& p : e.mesh->vertices) pushTop(p - r - u, p + r + u, c), pushTop(p - r + u, p + r - u, c);
  }
  for (auto& l : overlay) pushTop(l.a, l.b, l.color);
  std::uint64_t need = (grid.size() + top.size()) * 4;
  if (need && (!overlayBuf_ || overlayBufSize_ < need)) {
    releaseIf(overlayBuf_, wgpuBufferRelease);
    overlayBufSize_ = need * 2;
    overlayBuf_ = makeBuffer(gpu_.device(), overlayBufSize_, WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst, "overlay");
  }
  if (!grid.empty()) wgpuQueueWriteBuffer(gpu_.queue(), overlayBuf_, 0, grid.data(), grid.size() * 4);
  if (!top.empty()) wgpuQueueWriteBuffer(gpu_.queue(), overlayBuf_, grid.size() * 4, top.data(), top.size() * 4);

  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  {
    // Shadow pass (cleared even when off, so the map reads as fully lit).
    WGPURenderPassDepthStencilAttachment sd = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    sd.view = shadowView_;
    sd.depthLoadOp = WGPULoadOp_Clear;
    sd.depthStoreOp = WGPUStoreOp_Store;
    sd.depthClearValue = 1.0f;
    WGPURenderPassDescriptor srp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    srp.depthStencilAttachment = &sd;
    WGPURenderPassEncoder sp = wgpuCommandEncoderBeginRenderPass(enc, &srp);
    if (shadows) {
      wgpuRenderPassEncoderSetPipeline(sp, shadowPipe_);
      wgpuRenderPassEncoderSetBindGroup(sp, 0, shadowFrameGroup_, 0, nullptr);
      const auto& entries = cache_.entries();
      std::size_t bound = std::size_t(-1);
      for (const Draw& d : draws_) {
        if (d.glass) continue;  // see-through faces let the sun by
        if (d.slot != bound) {
          const auto& e = entries.at(order[d.slot]);
          std::uint32_t off = std::uint32_t(d.slot * kObjStride);
          wgpuRenderPassEncoderSetBindGroup(sp, 1, objectGroup_, 1, &off);
          wgpuRenderPassEncoderSetVertexBuffer(sp, 0, e.vertices, 0, WGPU_WHOLE_SIZE);
          wgpuRenderPassEncoderSetIndexBuffer(sp, e.indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
          bound = d.slot;
        }
        wgpuRenderPassEncoderDrawIndexed(sp, d.count, 1, d.first, 0, 0);
      }
    }
    wgpuRenderPassEncoderEnd(sp);
    wgpuRenderPassEncoderRelease(sp);
  }
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = msaa_ > 1 ? colorView_ : resolveView_;
  ca.resolveTarget = msaa_ > 1 ? resolveView_ : nullptr;
  ca.loadOp = WGPULoadOp_Clear;
  ca.storeOp = msaa_ > 1 ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
  ca.clearValue = {opt.background[0], opt.background[1], opt.background[2], opt.background[3]};
  if (opt.rendered) ca.clearValue = {0.80, 0.84, 0.88, 1.0};  // soft sky
  if (opt.transparent) ca.clearValue = {opt.background[0], opt.background[1], opt.background[2], 0};
  WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
  da.view = depthView_;
  da.depthLoadOp = WGPULoadOp_Clear;
  da.depthStoreOp = WGPUStoreOp_Discard;
  da.depthClearValue = 0.0f;
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &ca;
  rp.depthStencilAttachment = &da;
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  wgpuRenderPassEncoderSetViewport(pass, 0, 0, float(w_), float(h_), 0, 1);
  wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, w_, h_);
  if (!grid.empty()) {
    wgpuRenderPassEncoderSetPipeline(pass, overlayPipe_);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
    std::uint32_t off = 0;
    wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, overlayBuf_, 0, grid.size() * 4);
    wgpuRenderPassEncoderDraw(pass, std::uint32_t(grid.size() / 7), 1, 0, 0);
  }
  if (groundOn_ && !opt.xray) {
    wgpuRenderPassEncoderSetPipeline(pass, meshRenderPipe_);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
    std::uint32_t off = std::uint32_t(groundSlot_ * kObjStride);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
    wgpuRenderPassEncoderSetBindGroup(pass, 2, cache_.materials().material(doc, nullptr), 0, nullptr);
    wgpuRenderPassEncoderSetBindGroup(pass, 3, cache_.materials().noMapping(), 0, nullptr);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, groundVerts_, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 1, cache_.noCoordinates(4), 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, groundIdx_, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexed(pass, 6, 1, 0, 0, 0);
  }
  drawScene(pass, order, false, opt);
  if (!top.empty()) {
    wgpuRenderPassEncoderSetPipeline(pass, overlayTopPipe_);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
    std::uint32_t off = 0;
    wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, overlayBuf_, grid.size() * 4, top.size() * 4);
    wgpuRenderPassEncoderDraw(pass, std::uint32_t(top.size() / 7), 1, 0, 0);
  }
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
  wgpuQueueSubmit(gpu_.queue(), 1, &cb);
  wgpuCommandBufferRelease(cb);
  wgpuCommandEncoderRelease(enc);
}


namespace {
struct MapWait {
  bool done = false;
  WGPUMapAsyncStatus status = WGPUMapAsyncStatus_Error;
};

std::vector<std::uint8_t> readTexture(Gpu& g, WGPUTexture tex, int x0, int y0, int w, int h, int bytesPerPixel) {
  std::uint32_t row = std::uint32_t(w * bytesPerPixel);
  std::uint32_t stride = (row + 255) & ~255u;
  WGPUBuffer buf = makeBuffer(g.device(), std::uint64_t(stride) * h, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
                              "readback");
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g.device(), nullptr);
  WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  src.texture = tex;
  src.origin = {std::uint32_t(x0), std::uint32_t(y0), 0};
  WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
  dst.buffer = buf;
  dst.layout.bytesPerRow = stride;
  dst.layout.rowsPerImage = std::uint32_t(h);
  WGPUExtent3D size{std::uint32_t(w), std::uint32_t(h), 1};
  wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &size);
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
  wgpuQueueSubmit(g.queue(), 1, &cb);
  wgpuCommandBufferRelease(cb);
  wgpuCommandEncoderRelease(enc);
  MapWait mw;
  WGPUBufferMapCallbackInfo ci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
  ci.mode = WGPUCallbackMode_AllowSpontaneous;
  ci.callback = [](WGPUMapAsyncStatus s, WGPUStringView, void* u1, void*) {
    auto* m = static_cast<MapWait*>(u1);
    m->status = s;
    m->done = true;
  };
  ci.userdata1 = &mw;
  wgpuBufferMapAsync(buf, WGPUMapMode_Read, 0, std::uint64_t(stride) * h, ci);
  for (int i = 0; !mw.done && i < 1000; ++i) wgpuDevicePoll(g.device(), true, nullptr);
  std::vector<std::uint8_t> out(std::size_t(row) * h);
  if (mw.status == WGPUMapAsyncStatus_Success) {
    auto* p = static_cast<const std::uint8_t*>(wgpuBufferGetConstMappedRange(buf, 0, std::uint64_t(stride) * h));
    for (int y = 0; y < h; ++y) std::memcpy(out.data() + std::size_t(y) * row, p + std::size_t(y) * stride, row);
    wgpuBufferUnmap(buf);
  }
  wgpuBufferRelease(buf);
  return out;
}
}  // namespace

std::vector<std::uint8_t> ViewportRenderer::readPixels() {
  if (!resolve_) return {};
  return readTexture(gpu_, resolve_, 0, 0, int(w_), int(h_), 4);
}

void ViewportRenderer::renderIds(const Document& doc, const Camera& cam) {
  if (!meshPickPipe_) createPipelines();
  cache_.sync(doc);
  FrameUniform fu{};
  auto vp = cam.viewProjection(wholeAspect(cam, w_, h_));
  std::memcpy(fu.viewProj, vp.data(), sizeof fu.viewProj);
  fillClips(fu, doc, cam, pickView_);
  wgpuQueueWriteBuffer(gpu_.queue(), frameBuf_, 0, &fu, sizeof fu);
  std::vector<ObjectId> order;
  DisplayOptions opt;
  opt.showHidden = lastShowHidden_;
  opt.view = pickView_, opt.sections = pickSections_;
  writeObjectUniforms(doc, cam, opt, order, true);
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = idsView_;
  ca.loadOp = WGPULoadOp_Clear;
  ca.storeOp = WGPUStoreOp_Store;
  ca.clearValue = {0, 0, 0, 0};
  WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
  da.view = idDepthView_;
  da.depthLoadOp = WGPULoadOp_Clear;
  da.depthStoreOp = WGPUStoreOp_Discard;
  da.depthClearValue = 0.0f;
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &ca;
  rp.depthStencilAttachment = &da;
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  wgpuRenderPassEncoderSetViewport(pass, 0, 0, float(w_), float(h_), 0, 1);
  wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, w_, h_);
  drawScene(pass, order, true, opt);
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
  wgpuQueueSubmit(gpu_.queue(), 1, &cb);
  wgpuCommandBufferRelease(cb);
  wgpuCommandEncoderRelease(enc);
}

std::vector<std::uint32_t> ViewportRenderer::readIds(int x0, int y0, int w, int h) {
  auto bytes = readTexture(gpu_, ids_, x0, y0, w, h, 8);
  std::vector<std::uint32_t> v(bytes.size() / 4);
  std::memcpy(v.data(), bytes.data(), bytes.size());
  return v;
}

PickHit ViewportRenderer::pick(const Document& doc, const Camera& cam, int x, int y, int radius, PickFirst first) {
  PickHit hit;
  if (!w_ || !h_) return hit;
  renderIds(doc, cam);
  int x0 = std::clamp(x - radius, 0, int(w_) - 1), y0 = std::clamp(y - radius, 0, int(h_) - 1);
  int x1 = std::clamp(x + radius, 0, int(w_) - 1), y1 = std::clamp(y + radius, 0, int(h_) - 1);
  int w = x1 - x0 + 1, h = y1 - y0 + 1;
  auto ids = readIds(x0, y0, w, h);
  double best = 1e30;
  for (int j = 0; j < h; ++j)
    for (int i = 0; i < w; ++i) {
      std::uint32_t slot = ids[(j * w + i) * 2], sub = ids[(j * w + i) * 2 + 1];
      if (!slot || slot > slotToId_.size()) continue;
      double dx = x0 + i - x, dy = y0 + j - y;
      double d = dx * dx + dy * dy - ((sub & 0x80000000u) ? (first == PickFirst::Edges ? 1e6 : first == PickFirst::Faces ? -1e6 : 2.5) : 0.0);  // prefer edges and curves a little
      if (d < best) {
        best = d;
        hit.id = slotToId_[slot - 1];
        hit.edge = (sub & 0x80000000u) ? int(sub & 0x7fffffffu) : 0;
        hit.face = (sub & 0x80000000u) ? 0 : int(sub);
      }
    }
  if (auto o = doc.get(hit.id); o && o->block) hit.face = hit.edge = 0;  // numbers inside a member mean nothing outside
  return hit;
}

std::vector<ObjectId> ViewportRenderer::pickRect(const Document& doc, const Camera& cam, int x0, int y0, int x1, int y1) {
  if (!w_ || !h_) return {};
  renderIds(doc, cam);
  if (x1 < x0) std::swap(x0, x1);
  if (y1 < y0) std::swap(y0, y1);
  x0 = std::clamp(x0, 0, int(w_) - 1), x1 = std::clamp(x1, 0, int(w_) - 1);
  y0 = std::clamp(y0, 0, int(h_) - 1), y1 = std::clamp(y1, 0, int(h_) - 1);
  auto ids = readIds(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
  std::set<ObjectId> found;
  for (std::size_t i = 0; i < ids.size(); i += 2)
    if (ids[i] && ids[i] <= slotToId_.size()) found.insert(slotToId_[ids[i] - 1]);
  return {found.begin(), found.end()};
}

}  // namespace ak::render
