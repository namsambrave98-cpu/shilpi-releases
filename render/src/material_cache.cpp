#include <akriti/render/material_cache.hpp>

#include "pipelines.hpp"

#include <akriti/procedural.hpp>

#include <akriti/pictures.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>

namespace ak::render {

namespace {

constexpr std::size_t kJobs = 2;     // images made at a time; each already uses every core

// These mirror the structs in shaders_material.hpp.
struct SlotUniform {
  float a[4];               // first colour (linear), a.w: amount
  float b[4];               // second colour (linear), b.w: bump height, mm
  float m[4];               // coordinates to repeats
  float o[4];               // offset; z: 1 / width, w: 1 / height in pixels
  std::int32_t i[4];        // on, kind (0 pattern, 1 picture, 2 normal map), projection, channel
  std::int32_t f[4];        // flags, layers
};
enum SlotFlags { kReal = 1, kGrain = 2, kInvert = 4, kGray = 8, kMirror = 16, kOnce = 32, kAlpha = 64, kHardSides = 128, kSquare = 256 };
struct MaterialUniform {
  float base[4];            // linear colour, opacity
  float p[4];               // metallic, roughness, reflectance looking straight at it, display colour instead of base
  float c[4];               // clear coat, its roughness, sheen, unlit
  float e[4];               // emission (linear); how much of an overlay shows
  float t[4];               // tint of reflections, of sheen, light inside, brushing
  float u[4];               // colour inside (linear), turn of the brushing
  std::int32_t k[4];        // side shown, drawn over another (2: a decal), side of a decal
  SlotUniform s[kTexSlots];
};
struct FrameAxes {
  float x[4], y[4], z[4];
};
struct ChannelUniform {
  float x[4], y[4], z[4];   // to the mapping's unit space, -1..1
  float s[4];               // size, mm; w: real length of a unit of an unwrapped layout
  std::int32_t i[4];        // type, channel, flags (1 capped, 2 divided, 4 uvw, 8 along the normal), which stored coordinates
  float u[4], v[4];         // offset, repeat and rotation of the mapping
};
constexpr int kChannels = 8;
struct MappingUniform {
  FrameAxes frame[2];       // the object's axes; the same with X along the grain
  ChannelUniform ch[kChannels];
};

float lin(std::uint8_t c) { return std::pow(c / 255.f, 2.2f); }
void setLin(float out[4], const Color& c, float w) { out[0] = lin(c.r), out[1] = lin(c.g), out[2] = lin(c.b), out[3] = w; }

template <class T>
void releaseIf(T& h, void (*fn)(T)) {
  if (h) fn(h);
  h = nullptr;
}

WGPUBuffer uniform(Gpu& g, const void* data, std::size_t size, const char* label) {
  WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
  bd.size = size;
  bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
  bd.label = sv(label);
  WGPUBuffer b = wgpuDeviceCreateBuffer(g.device(), &bd);
  wgpuQueueWriteBuffer(g.queue(), b, 0, data, size);
  return b;
}

SlotUniform slotUniform(const TextureMap2D& t, TexSlot slot, int pw, int ph, int layers, double mmPerUnit) {
  SlotUniform u{};
  if (!t.active()) return u;
  setLin(u.a, t.a, float(std::clamp(t.amount, 0.0, 1.0)));
  setLin(u.b, t.b, float(t.depth / mmPerUnit));
  double w, h, m[6];
  repeatSize(t, pw, ph, w, h);
  textureMatrix(t, w, h, m, mmPerUnit);
  u.m[0] = float(m[0]), u.m[1] = float(m[1]), u.m[2] = float(m[3]), u.m[3] = float(m[4]);
  u.o[0] = float(m[2]), u.o[1] = float(m[5]);
  u.o[2] = 1.f / float(std::max(pw, 1)), u.o[3] = 1.f / float(std::max(ph, 1));
  u.i[0] = 1;
  u.i[1] = t.pattern != TexturePattern::Image ? 0 : (slot == TexSlot::Bump && t.normalMap) ? 2 : 1;
  u.i[2] = int(t.projection);
  u.i[3] = t.channel;
  u.f[0] = (atRealSize(t) ? kReal : 0) | (t.alongGrain ? kGrain : 0) | (t.invert ? kInvert : 0) | (t.grayscale ? kGray : 0) | (t.mirror ? kMirror : 0) |
           (t.repeat ? 0 : kOnce) | (t.useAlpha || (t.mask && t.pattern == TexturePattern::Image) ? kAlpha : 0) | (t.smooth ? 0 : kSquare) | (t.pattern == TexturePattern::Image || patternHasCells(t.pattern) ? kHardSides : 0);
  u.f[1] = layers;
  return u;
}

void setAxis(float out[4], const Vec3& dir, double shift) {
  out[0] = float(dir.x), out[1] = float(dir.y), out[2] = float(dir.z), out[3] = float(shift);
}
FrameAxes axes(const Plane& p, bool mirrored, const Vec3& origin) {
  FrameAxes f{};
  Vec3 z = p.normal() * (mirrored ? -1.0 : 1.0), d = origin - p.origin;
  setAxis(f.x, p.xAxis, d.dot(p.xAxis));
  setAxis(f.y, p.yAxis, d.dot(p.yAxis));
  setAxis(f.z, z, d.dot(z));
  return f;
}

}  // namespace

MaterialCache::MaterialCache(Gpu& gpu, int pixels) : gpu_(gpu), pixels_(pixels) {
  WGPUDevice dev = gpu_.device();
  {
    WGPUBindGroupLayoutEntry e[8];
    for (auto& x : e) x = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, x.visibility = WGPUShaderStage_Fragment;
    e[0].binding = 0;
    e[0].buffer.type = WGPUBufferBindingType_Uniform;
    e[0].buffer.minBindingSize = sizeof(MaterialUniform);
    e[1].binding = 1;
    e[1].sampler.type = WGPUSamplerBindingType_Filtering;
    for (int k = 0; k < kTexSlots; ++k) {
      e[2 + k].binding = std::uint32_t(2 + k);
      e[2 + k].texture.sampleType = WGPUTextureSampleType_Float;
      e[2 + k].texture.viewDimension = WGPUTextureViewDimension_2DArray;
    }
    WGPUBindGroupLayoutDescriptor d = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    d.entryCount = 8;
    d.entries = e;
    materialLayout_ = wgpuDeviceCreateBindGroupLayout(dev, &d);
  }
  {
    WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e.binding = 0;
    e.visibility = WGPUShaderStage_Fragment;
    e.buffer.type = WGPUBufferBindingType_Uniform;
    e.buffer.minBindingSize = sizeof(MappingUniform);
    WGPUBindGroupLayoutDescriptor d = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    d.entryCount = 1;
    d.entries = &e;
    mappingLayout_ = wgpuDeviceCreateBindGroupLayout(dev, &d);
  }
  WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
  sd.addressModeU = sd.addressModeV = WGPUAddressMode_Repeat;
  sd.magFilter = sd.minFilter = WGPUFilterMode_Linear;
  sd.mipmapFilter = WGPUMipmapFilterMode_Linear;
  sd.maxAnisotropy = 8;
  sampler_ = wgpuDeviceCreateSampler(dev, &sd);
  Pixels one;
  one.w = one.h = one.fullW = one.fullH = 1;
  one.levels = {{255, 255, 255, 255}};
  white_ = upload(one, false, "white");
  MaterialUniform mu{};
  mu.base[3] = 1;
  mu.p[2] = 0.04f, mu.p[3] = 1;
  mu.t[1] = 0.7f;
  mu.c[1] = 0.05f;
  plain_.buffer = uniform(gpu_, &mu, sizeof mu, "no material");
  WGPUTextureView v[6];
  std::fill(v, v + 6, white_.view);
  plain_.group = makeGroup(plain_.buffer, v);
  noMapping_ = mapping(nullptr, {}, noMappingBuf_);
}

MaterialCache::~MaterialCache() {
  for (auto& [k, j] : jobs_)
    if (j.result.valid()) j.result.wait();
  for (auto& [k, g] : groups_) drop(g);
  drop(plain_);
  for (auto& [k, t] : textures_) drop(t);
  drop(white_);
  releaseIf(noMapping_, wgpuBindGroupRelease);
  releaseIf(noMappingBuf_, wgpuBufferRelease);
  releaseIf(sampler_, wgpuSamplerRelease);
  releaseIf(materialLayout_, wgpuBindGroupLayoutRelease);
  releaseIf(mappingLayout_, wgpuBindGroupLayoutRelease);
}

void MaterialCache::drop(Texture& t) {
  releaseIf(t.view, wgpuTextureViewRelease);
  releaseIf(t.tex, wgpuTextureRelease);
}
void MaterialCache::drop(Group& g) {
  releaseIf(g.group, wgpuBindGroupRelease);
  releaseIf(g.buffer, wgpuBufferRelease);
}

WGPUBindGroup MaterialCache::makeGroup(WGPUBuffer buffer, WGPUTextureView views[6]) {
  WGPUBindGroupEntry e[8];
  for (auto& x : e) x = WGPU_BIND_GROUP_ENTRY_INIT;
  e[0].binding = 0;
  e[0].buffer = buffer;
  e[0].size = sizeof(MaterialUniform);
  e[1].binding = 1;
  e[1].sampler = sampler_;
  for (int k = 0; k < kTexSlots; ++k) e[2 + k].binding = std::uint32_t(2 + k), e[2 + k].textureView = views[k];
  WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  d.layout = materialLayout_;
  d.entryCount = 8;
  d.entries = e;
  return wgpuDeviceCreateBindGroup(gpu_.device(), &d);
}

// ---- textures ------------------------------------------------------------------------------------

// Halved with a box filter on the CPU, so nothing depends on what the GPU can generate.
void MaterialCache::makeLevels(Pixels& p) {
  int cw = p.w, ch = p.h;
  while (cw > 1 || ch > 1) {
    const auto& cur = p.levels.back();
    const int nw = std::max(1, cw / 2), nh = std::max(1, ch / 2);
    std::vector<std::uint8_t> next(std::size_t(nw) * nh * 4 * p.layers);
    for (int l = 0; l < p.layers; ++l) {
      const std::uint8_t* s = cur.data() + std::size_t(cw) * ch * 4 * l;
      std::uint8_t* d = next.data() + std::size_t(nw) * nh * 4 * l;
      for (int y = 0; y < nh; ++y) {
        const std::uint8_t *r0 = s + std::size_t(std::min(ch - 1, y * 2)) * cw * 4, *r1 = s + std::size_t(std::min(ch - 1, y * 2 + 1)) * cw * 4;
        for (int x = 0; x < nw; ++x) {
          const int a = std::min(cw - 1, x * 2) * 4, b = std::min(cw - 1, x * 2 + 1) * 4;
          for (int c = 0; c < 4; ++c) *d++ = std::uint8_t((r0[a + c] + r0[b + c] + r1[a + c] + r1[b + c] + 2) / 4);
        }
      }
    }
    p.levels.push_back(std::move(next));
    cw = nw, ch = nh;
  }
}

MaterialCache::Pixels MaterialCache::fromPattern(const TextureMap2D& t, int resolution) {
  PatternImage im = makePattern(t, resolution);
  Pixels p;
  p.w = p.fullW = im.width, p.h = p.fullH = im.height, p.layers = im.layers;
  p.levels.push_back(std::move(im.rgba));
  makeLevels(p);
  return p;
}

MaterialCache::Pixels MaterialCache::fromPicture(const std::shared_ptr<const std::string>& bytes, const TextureMap2D& t, int most) {
  Pixels p;
  if (!bytes) return p;
  auto pic = pictures::decode(*bytes);
  if (!pic) return p;
  pictures::adjust(t, pic->rgba);
  const int w = pic->width, h = pic->height;
  const std::uint8_t* px = pic->rgba.data();
  p.fullW = w, p.fullH = h;
  // Big pictures are averaged down to what the GPU takes in one go.
  const double k = std::max({1.0, double(w) / most, double(h) / most});
  p.w = std::max(1, int(w / k)), p.h = std::max(1, int(h / k));
  std::vector<std::uint8_t> img(std::size_t(p.w) * p.h * 4);
  if (p.w == w && p.h == h) {
    img = std::move(pic->rgba);
  } else {
    for (int y = 0; y < p.h; ++y)
      for (int x = 0; x < p.w; ++x) {
        const int x0 = int(x * k), x1 = std::max(x0 + 1, std::min(w, int((x + 1) * k))), y0 = int(y * k), y1 = std::max(y0 + 1, std::min(h, int((y + 1) * k)));
        int sum[4] = {0, 0, 0, 0}, cnt = 0;
        for (int yy = y0; yy < std::min(y1, h); ++yy)
          for (int xx = x0; xx < std::min(x1, w); ++xx, ++cnt)
            for (int c = 0; c < 4; ++c) sum[c] += px[(std::size_t(yy) * w + xx) * 4 + c];
        for (int c = 0; c < 4; ++c) img[(std::size_t(y) * p.w + x) * 4 + c] = std::uint8_t(sum[c] / std::max(cnt, 1));
      }
  }
  p.levels.push_back(std::move(img));
  makeLevels(p);
  return p;
}

MaterialCache::Texture MaterialCache::upload(const Pixels& p, bool srgb, const char* label) {
  Texture t;
  t.w = p.fullW, t.h = p.fullH;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {std::uint32_t(p.w), std::uint32_t(p.h), std::uint32_t(p.layers)};
  td.format = srgb ? WGPUTextureFormat_RGBA8UnormSrgb : WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
  td.mipLevelCount = std::uint32_t(p.levels.size());
  td.label = sv(label);
  t.tex = wgpuDeviceCreateTexture(gpu_.device(), &td);
  int w = p.w, h = p.h;
  for (std::size_t lv = 0; lv < p.levels.size(); ++lv) {
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = t.tex;
    dst.mipLevel = std::uint32_t(lv);
    WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    lay.bytesPerRow = std::uint32_t(w * 4);
    lay.rowsPerImage = std::uint32_t(h);
    WGPUExtent3D ext{std::uint32_t(w), std::uint32_t(h), std::uint32_t(p.layers)};
    wgpuQueueWriteTexture(gpu_.queue(), &dst, p.levels[lv].data(), p.levels[lv].size(), &lay, &ext);
    w = std::max(1, w / 2), h = std::max(1, h / 2);
  }
  WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  vd.dimension = WGPUTextureViewDimension_2DArray;
  vd.arrayLayerCount = std::uint32_t(p.layers);
  vd.mipLevelCount = std::uint32_t(p.levels.size());
  t.view = wgpuTextureCreateView(t.tex, &vd);
  return t;
}

MaterialCache::Texture& MaterialCache::texture(const Document& doc, const TextureMap2D& t, bool srgb, std::string& key) {
  const bool picture = t.pattern == TexturePattern::Image;
  std::shared_ptr<const std::string> bytes;
  if (picture) {
    key = std::string(srgb ? "c|" : "d|") + t.image + "|" + pictures::adjustKey(t);
    // Two documents can hold different pictures of one name.
    if (auto it = doc.state().pictures.find(t.image); it != doc.state().pictures.end()) key += "|" + std::to_string(reinterpret_cast<std::uintptr_t>(it->second.get()));
  } else {
    key = "p|" + patternKey(t, pixels_);
  }
  auto it = textures_.find(key);
  if (it != textures_.end()) {
    it->second.used = frame_;
    if (!it->second.standIn || (!wait_ && (jobs_.count(key) || jobs_.size() >= kJobs))) return it->second;
  }
  const bool forColour = picture && srgb;
  auto finish = [&](Pixels p) -> Texture& {
    Texture n;
    if (p.levels.empty()) {
      // Can't be read: a grey that is easy to spot as unfinished, and it is not tried again every frame.
      p.w = p.h = p.fullW = p.fullH = 1;
      p.levels = {{190, 190, 190, 255}};
    }
    n = upload(p, forColour, "material texture");
    n.used = frame_;
    Texture& slot = textures_[key];
    drop(slot);
    slot = n;
    ++generation_;
    return slot;
  };
  auto job = jobs_.find(key);
  if (wait_) {
    if (job != jobs_.end()) {
      Pixels p = job->second.result.get();
      jobs_.erase(job);
      pending_ = int(jobs_.size());
      return finish(std::move(p));
    }
    if (picture) bytes = pictureBytes(doc, t.image);
    return finish(picture ? fromPicture(bytes, t, pixels_ * 2) : fromPattern(t, pixels_));
  }
  // A small stand-in now, the real one from another thread as soon as it is ready.
  if (job == jobs_.end() && jobs_.size() < kJobs) {
    Job j;
    j.srgb = forColour;
    if (picture) {
      bytes = pictureBytes(doc, t.image);
      j.result = std::async(std::launch::async, [bytes, t, most = pixels_ * 2] { return fromPicture(bytes, t, most); });
    } else {
      j.result = std::async(std::launch::async, [t, px = pixels_] { return fromPattern(t, px); });
    }
    jobs_[key] = std::move(j);
    pending_ = int(jobs_.size());
  }
  if (it != textures_.end()) return it->second;
  Texture& s = finish(picture ? Pixels{} : fromPattern(t, 64));
  s.standIn = true;
  return s;
}

std::shared_ptr<Pipelines> MaterialCache::pipelines(std::uint64_t frameBytes, std::uint64_t objectBytes) {
  // One set for the whole device: equal layouts are the same layout to it, whichever cache made them.
  static std::map<WGPUDevice, std::weak_ptr<Pipelines>> all;
  if (!pipelines_) pipelines_ = all[gpu_.device()].lock();
  if (!pipelines_) all[gpu_.device()] = pipelines_ = std::make_shared<Pipelines>(gpu_.device(), materialLayout_, mappingLayout_, frameBytes, objectBytes);
  return pipelines_;
}

void MaterialCache::tick() {
  for (auto it = jobs_.begin(); it != jobs_.end();) {
    if (it->second.result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
      ++it;
      continue;
    }
    Pixels p = it->second.result.get();
    if (p.levels.empty()) {
      p.w = p.h = p.fullW = p.fullH = 1;
      p.levels = {{190, 190, 190, 255}};
    }
    Texture n = upload(p, it->second.srgb, "material texture");
    n.used = frame_;
    Texture& slot = textures_[it->first];
    drop(slot);
    slot = n;
    ++generation_;
    it = jobs_.erase(it);
  }
  pending_ = int(jobs_.size());
}

void MaterialCache::drawing() {
  ++frame_;
  if (frame_ % 64 == 0) {
    for (auto it = groups_.begin(); it != groups_.end();)
      if (it->second.used + 2000 < frame_) drop(it->second), it = groups_.erase(it);
      else ++it;
    // Groups keep their textures alive in WebGPU itself, so only the handles go here.
    for (auto it = textures_.begin(); it != textures_.end();)
      if (it->second.used + 4000 < frame_ && !jobs_.count(it->first)) drop(it->second), it = textures_.erase(it);
      else ++it;
  }
}

void MaterialCache::refresh() {
  for (auto it = textures_.begin(); it != textures_.end();)
    if (it->first[0] != 'p' && !jobs_.count(it->first)) drop(it->second), it = textures_.erase(it);
    else ++it;
  for (auto& [k, g] : groups_) drop(g);
  groups_.clear();
  ++generation_;
}

// ---- materials -------------------------------------------------------------------------------------

std::vector<MaterialCache::Coat> MaterialCache::coats(const Document& doc, const MaterialPtr& m) {
  std::vector<Coat> out;
  if (!m || !m->isPair()) {
    out.push_back({material(doc, m), m, m && m->opacity < 0.99f, false});
    return out;
  }
  std::function<void(const MaterialPtr&, Over, int)> put = [&](const MaterialPtr& q, Over how, int depth) {
    if (!q && depth && depth <= 6) {   // one of the two is not there: plain, not a hole
      static const MaterialPtr none = std::make_shared<const RenderMaterial>(newMaterial("Plaster"));
      out.push_back({material(doc, none, how), none, how.kind != 0, how.kind != 0});
      return;
    }
    if (!q || depth > 6) return;
    if (q->isDoubleSided()) {
      for (int side : {1, 2}) {
        if (how.side && how.side != side) continue;
        Over k = how;
        k.side = side;
        put(documentMaterial(doc, side == 1 ? q->first : q->second), k, depth + 1);
      }
      return;
    }
    if (q->isBlend()) {
      auto a = documentMaterial(doc, q->first), b = documentMaterial(doc, q->second);
      if (!a) std::swap(a, b);
      if (b == a) b = nullptr;
      put(a, how, depth + 1);
      if (!b || q->mix <= 0) return;
      how.kind = std::max(how.kind, 1), how.cover *= q->mix;
      if (q->slot(TexSlot::Opacity).active()) how.mask = q;
      return put(b, how, depth + 1);
    }
    out.push_back({material(doc, q, how), q, how.kind || q->opacity < 0.99f, how.kind != 0});
  };
  put(m, {}, 0);
  return out;
}

WGPUBindGroup MaterialCache::material(const Document& doc, const MaterialPtr& m0, const Over& over) {
  MaterialPtr m = m0;
  for (int k = 0; m && m->isPair() && k < 6; ++k) m = documentMaterial(doc, m->first);   // where only one can be shown
  if (!m && !over.decal) return plain_.group;
  const double mm = units::mm(doc);
  Group& g = groups_[{m.get(), mm, over.mask.get(), over.decal.get(), over.number, over.side, over.kind, over.cover}];
  // Never made anew twice in a frame: draws already listed hold on to the first one.
  bool unfinished = false;
  if (g.group && !wait_ && g.used != frame_)
    for (auto& k : g.keys)
      if (auto it = textures_.find(k); it != textures_.end() && it->second.standIn && !jobs_.count(k) && jobs_.size() < kJobs) unfinished = true;
  if (g.group && ((g.made == generation_ && !unfinished) || g.used == frame_)) {
    if (g.used != frame_)
      for (auto& k : g.keys)
        if (auto it = textures_.find(k); it != textures_.end()) it->second.used = frame_;
    g.used = frame_;
    return g.group;
  }
  MaterialUniform u{};
  if (m) {
    setLin(u.base, m->base, m->opacity);
    u.p[0] = std::clamp(m->metallic, 0.f, 1.f);
    u.p[1] = std::clamp(m->roughness, 0.f, 1.f);
    u.p[2] = 0.16f * m->reflectivity * m->reflectivity;
    if (m->opacity < 0.99f && m->ior > 1) {
      float r = (m->ior - 1) / (m->ior + 1);
      u.p[2] = std::max(u.p[2], r * r);
    }
    u.c[0] = m->clearcoat, u.c[1] = m->clearcoatRoughness, u.c[2] = m->sheen, u.c[3] = m->unlit ? 1.f : 0.f;
    setLin(u.e, m->emission, 0);
    for (int k = 0; k < 3; ++k) u.e[k] *= m->emissionStrength;
  }
  u.t[0] = m ? m->specularTint : 0, u.t[1] = m ? m->sheenTint : 0.7f, u.t[2] = m ? m->subsurface : 0, u.t[3] = m && !m->unlit ? std::clamp(m->anisotropy, 0.f, 1.f) : 0;
  if (m) setLin(u.u, m->subsurfaceColor, m->anisotropyTurn);
  u.e[3] = over.cover, u.k[0] = over.side, u.k[1] = over.kind;
  std::array<TextureMap2D, kTexSlots> tex{};
  if (m) tex = m->tex;
  // How much of a blend shows goes by the blend's own texture.
  if (over.mask) tex[std::size_t(TexSlot::Opacity)] = over.mask->slot(TexSlot::Opacity);
  if (over.decal) {
    const Decal& d = (*over.decal)[std::size_t(over.number)];
    // The picture lies on the surface as it is: its bumps would need the mapping of the object.
    tex = {};
    tex[0] = mapping::decalTexture(d);
    u.k[1] = 2, u.k[2] = d.place.type == MappingType::Surface || d.side == Decal::Both ? 0 : d.side == Decal::Forward ? 1 : 2;
    u.p[0] = 0, u.p[3] = 0;   // paper, not metal
    u.e[0] = u.e[1] = u.e[2] = 0;
    if (!m) u.p[1] = 0.5f, u.p[2] = 0.04f, u.base[3] = 1, u.c[1] = 0.05f;
    u.base[3] = 1;
  }
  WGPUTextureView views[6];
  std::vector<std::string> keys;
  for (int k = 0; k < kTexSlots; ++k) {
    const auto& t = tex[std::size_t(k)];
    const TexSlot s = TexSlot(k);
    views[k] = white_.view;
    if (!t.active()) continue;
    std::string key;
    Texture& tx = texture(doc, t, s == TexSlot::Color || s == TexSlot::Emission, key);
    keys.push_back(key);
    views[k] = tx.view;
    u.s[k] = slotUniform(t, s, tx.w, tx.h, t.pattern == TexturePattern::Wood ? 2 : 1, mm);
  }
  drop(g);
  g.material = m, g.mask = over.mask, g.decal = over.decal;
  g.buffer = uniform(gpu_, &u, sizeof u, "material");
  g.group = makeGroup(g.buffer, views);
  g.keys = std::move(keys);
  g.used = frame_;
  g.made = generation_;
  return g.group;
}

WGPUBindGroup MaterialCache::mapping(const ObjectMapping* m, const Vec3& origin, WGPUBuffer& keep) {
  MappingUniform u{};
  if (!m) {
    u.frame[0] = u.frame[1] = axes(Plane{}, false, origin);
  } else {
    u.frame[0] = axes(m->frame, m->mirrored, origin);
    bool mir = false;
    Plane g = mapping::grainFrame(*m, mir);
    u.frame[1] = axes(g, mir, origin);
    int stored = 0, at = 0;
    for (auto& c : m->channels) {
      if (at == kChannels) break;
      ChannelUniform& x = u.ch[at++];
      Vec3 d = origin - c.frame.origin, z = c.frame.normal();
      auto k = [](double s) { return std::abs(s) > 1e-12 ? 2 / s : 1.0; };
      setAxis(x.x, c.frame.xAxis * k(c.size.x), d.dot(c.frame.xAxis) * k(c.size.x));
      setAxis(x.y, c.frame.yAxis * k(c.size.y), d.dot(c.frame.yAxis) * k(c.size.y));
      setAxis(x.z, z * k(c.size.z), d.dot(z) * k(c.size.z));
      x.s[0] = float(c.size.x), x.s[1] = float(c.size.y), x.s[2] = float(c.size.z);
      x.s[3] = float(c.layout ? c.layout->mmPerUnit : 1000);
      x.i[0] = int(c.type), x.i[1] = c.channel;
      x.i[2] = (c.capped ? 1 : 0) | (c.divided ? 2 : 0) | (c.uvw ? 4 : 0) | (c.ray ? 8 : 0);
      if ((c.type == MappingType::Custom || c.type == MappingType::Unwrap) && stored < 2) x.i[3] = ++stored;
      const Vec3 o = mapping::adjust(c, {}), ex = mapping::adjust(c, {1, 0, 0}) - o, ey = mapping::adjust(c, {0, 1, 0}) - o, ez = mapping::adjust(c, {0, 0, 1}) - o;
      x.u[0] = float(ex.x), x.u[1] = float(ey.x), x.u[2] = float(ez.x), x.u[3] = float(o.x);
      x.v[0] = float(ex.y), x.v[1] = float(ey.y), x.v[2] = float(ez.y), x.v[3] = float(o.y);
    }
  }
  releaseIf(keep, wgpuBufferRelease);
  keep = uniform(gpu_, &u, sizeof u, "texture mapping");
  WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
  e.binding = 0;
  e.buffer = keep;
  e.size = sizeof u;
  WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  bd.layout = mappingLayout_;
  bd.entryCount = 1;
  bd.entries = &e;
  return wgpuDeviceCreateBindGroup(gpu_.device(), &bd);
}

}  // namespace ak::render
