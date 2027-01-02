#include <BRepTools.hxx>
#include <akriti/steel/model.hpp>
#include <akriti/trace.hpp>
#include <optional>
#include <akriti/subd.hpp>
#include <akriti/blocks.hpp>
#include <akriti/render/viewport.hpp>

#include "pipelines.hpp"

#include <akriti/materials.hpp>

#include <wgpu.h>

#include <akriti/clipping.hpp>
#include <akriti/lighting.hpp>
#include <akriti/mesh.hpp>
#include <akriti/edge_looks.hpp>
#include <akriti/sections.hpp>
#include <akriti/work.hpp>

#include <BRepBuilderAPI_Copy.hxx>
#include <gp_Quaternion.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

namespace ak::render {

namespace {

constexpr std::uint64_t kObjStride = 512;  // dynamic uniform offsets must be 256-byte aligned
constexpr std::uint32_t kShadowSize = 2048;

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
  float sun[4], sunColor[4], around[3][4];
  float lamps[8][4][4], lampInfo[4];
  float analysisA[4], analysisB[4];  // surface analysis: direction and count; the two draft angles
  float lines[8][4];      // edges by LineKind: colour (red below 0: the object's), width in pixels (0: not shown)
  float outline[4];       // where forms turn away: colour, width in pixels
};
// What is kept for each of many objects drawn together (Row in the shaders).
struct ObjectRow {
  float offset[4], color[4], edgeColor[4];
  std::uint32_t ids[4];
  float turn[4];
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
  float turn[4];    // of a shape that several objects share
};
static_assert(sizeof(ObjectUniform) <= kObjStride);

// The view's matrix for points measured from the anchor.
void fillView(FrameUniform& fu, const Mat4& vp, const Vec3& shift) {
  for (int k = 0; k < 16; ++k) fu.viewProj[k] = float(vp[std::size_t(k)]);
  for (int row = 0; row < 4; ++row)
    fu.viewProj[12 + row] = float(double(vp[std::size_t(row)]) * shift.x + double(vp[std::size_t(4 + row)]) * shift.y + double(vp[std::size_t(8 + row)]) * shift.z + double(vp[std::size_t(12 + row)]));
}

// The sun, the light all round and the first eight lights of the model.
void setLights(FrameUniform& fu, const Document& doc, const Vec3& from, const Vec3& to, const Vec3& light, const lighting::Sun& sun) {
  auto put = [](float* out, const Vec3& v, double w) { out[0] = float(v.x), out[1] = float(v.y), out[2] = float(v.z), out[3] = float(w); };
  put(fu.sun, to, 0), put(fu.sunColor, light, 0);
  const auto round = lighting::surroundings(doc);
  const bool studio = round.kind == lighting::Surroundings::Studio;
  if (studio) {
    put(fu.around[0], Vec3{1, 1, 1} * (round.strength / 100), 1);
  } else {
    // Averages of three rings; a panorama counts by its own colours only in Render.
    Vec3 c[3];
    const double z[3] = {-0.7, 0.05, 0.8};
    for (int k = 0; k < 3; ++k)
      for (int q = 0; q < 12; ++q) {
        const double t = q * 0.523599, r = std::sqrt(1 - z[k] * z[k]);
        c[k] += lighting::skyAt(round, sun, {r * std::cos(t), r * std::sin(t), z[k]}, 0.5) / 12.0;
      }
    for (int k = 0; k < 3; ++k) put(fu.around[k], c[k], 0);
    auto shown = [](double v) { return float(std::pow(std::clamp(v * 1.4, 0.0, 1.0), 1 / 2.2)); };
    fu.sky[0] = shown(c[1].x), fu.sky[1] = shown(c[1].y), fu.sky[2] = shown(c[1].z);
  }
  int n = 0;
  for (auto& o : lighting::lights(doc)) {
    const auto s = lighting::read(*o);
    if (!s || n == 8) continue;
    const auto& l = *o->light;
    Vec3 c = lighting::linear(l.color) * (2.4 * l.power / 100);
    if (l.kind != LightSource::Directional) c = c * (l.reach * l.reach);
    put(fu.lamps[n][0], s->at - from, int(l.kind)), put(fu.lamps[n][1], s->dir, s->cosRim), put(fu.lamps[n][2], c, 0), put(fu.lamps[n][3], s->u, s->cosFull);
    ++n;
  }
  fu.lampInfo[0] = float(n);
}

void fillClips(FrameUniform& fu, const Document& doc, const Vec3& from, const ViewContext& view) {
  auto planes = clip::active(doc, clip::kMaxPlanes, view);
  for (std::size_t k = 0; k < planes.size(); ++k) {
    const Vec3& n = planes[k].normal;
    fu.clip[k][0] = float(n.x), fu.clip[k][1] = float(n.y), fu.clip[k][2] = float(n.z);
    fu.clip[k][3] = float(n.dot(planes[k].origin - from));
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

// Makes finer meshes on a thread of its own, the newest wish first. Each is made from a copy of the shape, so that the
// triangles the window works with are left alone.
class SceneCache::Refiner {
 public:
  struct Wish {
    ObjectId key = 0;
    std::uint64_t revision = 0;
    int level = 0;
    TopoDS_Shape shape;
    TessellationOptions how;
    std::shared_ptr<const DisplayMesh> usual;   // of a polygon mesh: to see whether shading it smoothly changes anything
    std::shared_ptr<const DisplayMesh> made;    // null: nothing better came of it
  };
  ~Refiner() {
    {
      std::lock_guard g(lock_);
      stop_ = true;
      wishes_.clear();
      if (job_) job_->cancel();
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
  }
  static void make(Wish& w) {
    try {
      auto m = std::make_shared<DisplayMesh>(tessellate(w.shape, w.how));
      if (m->indices.empty() || (w.usual && looksSame(*w.usual, *m))) return;
      w.made = std::move(m);
    } catch (const Standard_Failure&) {   // the usual mesh stays
    } catch (const std::exception&) {
    }
  }
  void ask(Wish w) {
    std::lock_guard g(lock_);
    std::erase_if(wishes_, [&](const Wish& x) { return x.key == w.key; });
    wishes_.push_back(std::move(w));
    if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    wake_.notify_all();
  }
  void forget() {   // everything asked for so far
    std::lock_guard g(lock_);
    wishes_.clear(), done_.clear(), ++epoch_;
    if (job_) job_->cancel();
  }
  std::vector<Wish> take() {
    std::lock_guard g(lock_);
    return std::exchange(done_, {});
  }
  bool busy() const {
    std::lock_guard g(lock_);
    return job_ || !wishes_.empty() || !done_.empty();
  }

 private:
  static bool looksSame(const DisplayMesh& a, const DisplayMesh& b) {
    if (a.normals.size() != b.normals.size() || (a.segmentEdge.empty() && !b.segmentEdge.empty())) return false;
    for (std::size_t i = 0; i + 2 < a.normals.size(); i += 3)
      if (a.normals[i] * b.normals[i] + a.normals[i + 1] * b.normals[i + 1] + a.normals[i + 2] * b.normals[i + 2] < 0.9995f) return false;
    return true;
  }
  void run() {
    std::unique_lock g(lock_);
    while (true) {
      wake_.wait(g, [this] { return stop_ || !wishes_.empty(); });
      if (stop_) return;
      Wish w = std::move(wishes_.back());
      wishes_.pop_back();
      work::Job job;
      job_ = &job;
      const std::uint64_t epoch = epoch_;
      g.unlock();
      const bool whole = work::aside(job, [&] { make(w); });
      g.lock();
      job_ = nullptr;
      if (whole && epoch == epoch_) done_.push_back(std::move(w));
    }
  }
  mutable std::mutex lock_;
  std::condition_variable wake_;
  std::deque<Wish> wishes_;
  std::vector<Wish> done_;
  std::thread thread_;
  work::Job* job_ = nullptr;
  std::uint64_t epoch_ = 0;
  bool stop_ = false;
};

SceneCache::SceneCache(Gpu& gpu, const SceneCache* share)
    : gpu_(gpu), materials_(share ? share->materials_ : std::make_shared<MaterialCache>(gpu)) {}
SceneCache::SceneCache(Gpu& gpu, std::shared_ptr<MaterialCache> materials) : gpu_(gpu), materials_(std::move(materials)) {}
SceneCache::~SceneCache() {
  refiner_.reset();
  clear();
  releaseIf(zeros_, wgpuBufferRelease);
}

bool SceneCache::refining() const { return refiner_ && refiner_->busy(); }

void SceneCache::put(Fine& f, ObjectId key, int level, std::shared_ptr<const DisplayMesh> m, const TopoDS_Shape& shape) {
  if (!m) return void(f.same = f.level == 0);
  fineTriangles_ += m->triangleCount();
  if (f.level) fineTriangles_ -= f.entry.indexCount / 3, release(f.entry), f.entry = Entry{};
  f.level = level;
  f.entry.id = SceneCache::owner(key), f.entry.revision = f.revision, f.entry.shape = shape;
  upload(f.entry, *m, false, false);
  f.entry.kept = std::move(m), f.entry.ready = true;
}

void SceneCache::takeFine() {
  if (!refiner_) return;
  for (auto& w : refiner_->take()) {
    const auto it = fine_.find(w.key);
    if (it == fine_.end() || it->second.revision != w.revision || w.level <= it->second.level) continue;
    put(it->second, w.key, w.level, w.made, w.shape);
    if (w.made) ++fineGeneration_;
  }
}

const SceneCache::Entry& SceneCache::fine(ObjectId key, const Object& o, const Entry& usual, double off, bool wait) {
  if (!usual.indexCount || !usual.ready) return usual;
  Fine& f = fine_[key];
  if (f.revision != usual.revision || (!f.asked && !f.same)) {
    if (f.level) fineTriangles_ -= f.entry.indexCount / 3, release(f.entry);
    f = Fine{};
    f.revision = usual.revision;
    f.same = !isRound(o.shape) || !mesh::mixed(o.shape).empty();
  }
  if (f.same) return usual;
  const bool polygons = mesh::isMesh(o.shape);
  TessellationOptions how = displayQuality(usual.quality);
  const double usually = std::clamp(std::max(usual.box.diagonal(), 1e-6) * TessellationOptions{}.relativeQuality, 1e-5, 50.0);
  // Four times closer with every step. Not more triangles than graphics memory has room for.
  int want = polygons ? 1 : std::clamp(int(std::ceil(std::log(usually / std::max(off, 1e-9)) / std::log(4.0))), 1, 4);
  while (want > 1 && (usual.indexCount / 3.0 * std::pow(4.0, want) > 6e6 || fineTriangles_ > 12000000)) --want;
  if (want > std::max(f.level, f.asked)) {
    f.asked = want;
    static constexpr double kTurn[] = {15, 9, 6, 4, 3};
    how.fine = true, how.isocurves = o.isocurves;
    how.angularDeflectionDeg = std::min(how.angularDeflectionDeg, kTurn[want]);
    const double close = usually / std::pow(4.0, want);
    how.linearDeflection = how.linearDeflection > 0 ? std::min(how.linearDeflection, close) : std::min(close, usual.box.diagonal() * how.relativeQuality);
    Refiner::Wish w;
    w.key = key, w.revision = usual.revision, w.level = want, w.how = how;
    if (polygons) w.shape = o.shape, w.usual = mesh(usual);
    else w.shape = BRepBuilderAPI_Copy(o.shape, false, false).Shape();   // shares the surfaces, not the triangles
    if (wait) {
      Refiner::make(w);
      put(f, key, want, w.made, w.shape);
    } else {
      if (!refiner_) refiner_ = std::make_unique<Refiner>();
      refiner_->ask(std::move(w));
    }
  }
  return f.level ? f.entry : usual;
}

void SceneCache::release(Entry& e) {
  if (e.pool) e.pool = nullptr, --seated_;
  if (e.shared) e.shared.reset(), e.vertices = e.indices = e.edges = e.lengths = nullptr, --seated_, --sharing_;
  if (e.same) {
    auto* k = static_cast<std::pair<const ShapeKey, Same>*>(e.same);
    e.same = nullptr;
    if (!--k->second.uses) same_.erase(same_.find(k->first));
  }
  if (auto it = recent_.find(&e); it != recent_.end()) recentBytes_ -= it->second.bytes, recent_.erase(it);
  releaseIf(e.vertices, wgpuBufferRelease);
  releaseIf(e.indices, wgpuBufferRelease);
  releaseIf(e.edges, wgpuBufferRelease);
  releaseIf(e.lengths, wgpuBufferRelease);
  releaseIf(e.uvs, wgpuBufferRelease);
  releaseIf(e.mappingBuf, wgpuBufferRelease);
  releaseIf(e.mappingGroup, wgpuBindGroupRelease);
  for (auto& [b, g] : e.decalGroups) releaseIf(b, wgpuBufferRelease), releaseIf(g, wgpuBindGroupRelease);
  e.decalGroups.clear(), e.decals.reset();
  e.mapping.reset(), e.uvMapping.reset();
}

// What is kept beside an entry's mesh is made when it is first wanted, for entries that are otherwise finished.
WGPUBindGroup SceneCache::mappingGroup(const Entry& of, const Object& o) {
  Entry& e = const_cast<Entry&>(of);
  if (e.mappingGroup && e.mapping == o.mapping) return e.mappingGroup;
  releaseIf(e.mappingGroup, wgpuBindGroupRelease);
  e.mapping = o.mapping;
  e.mappingGroup = materials_->mapping(o.mapping.get(), e.origin, e.mappingBuf);
  return e.mappingGroup;
}

WGPUBindGroup SceneCache::decalGroup(const Entry& of, const Object& o, std::size_t n) {
  Entry& e = const_cast<Entry&>(of);
  if (e.decals != o.decals) {
    for (auto& [b, g] : e.decalGroups) releaseIf(b, wgpuBufferRelease), releaseIf(g, wgpuBindGroupRelease);
    e.decalGroups.clear(), e.decals = o.decals;
    for (auto& d : *o.decals) {
      ObjectMapping m;
      m.channels = {mapping::decalMapping(d)};
      WGPUBuffer keep = nullptr;
      WGPUBindGroup g = materials_->mapping(&m, e.origin, keep);
      e.decalGroups.push_back({keep, g});
    }
  }
  return e.decalGroups.at(n).second;
}

WGPUBuffer SceneCache::textureCoordinates(const Entry& of, const Object& o) {
  Entry& e = const_cast<Entry&>(of);
  const Shape shape = e.shape.IsNull() ? o.shape : Shape(e.shape);   // the one with this mesh's triangles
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
  const std::size_t n = e.vertexCount;
  const auto all = mesh(e);
  std::vector<float> v(n * 8, 0.f);
  auto own = mapping::surfaceCoordinates(shape, *all);
  for (std::size_t i = 0; i < n && i * 2 + 1 < std::min(own.uv.size(), own.mm.size()); ++i)
    v[i * 8] = own.uv[i * 2], v[i * 8 + 1] = own.uv[i * 2 + 1], v[i * 8 + 2] = own.mm[i * 2], v[i * 8 + 3] = own.mm[i * 2 + 1];
  std::size_t at = 4;
  for (auto* c : storedOnly(o.mapping)) {
    if (at > 6) break;
    auto uv = mapping::customCoordinates(shape, *c, *all);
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
  if (refiner_) refiner_->forget();
  for (auto& [id, f] : fine_)
    if (f.level) release(f.entry);
  fine_.clear(), fineTriangles_ = 0;
  pools_.clear(), seats_ = 0, seated_ = 0, synced_ = {};
  for (auto& [k, e] : capEntries_) release(e);
  capEntries_.clear();
  capShapes_.clear();
  syncedWith_ = nullptr;
}

std::shared_ptr<const DisplayMesh> SceneCache::mesh(ObjectId id) const {
  auto it = entries_.find(id);
  return it == entries_.end() ? nullptr : mesh(it->second);
}

std::shared_ptr<const DisplayMesh> SceneCache::mesh(const Entry& e) const {
  if (!e.ready) return nullptr;
  if (e.kept && !e.faceless) return e.kept;
  ++recentClock_;
  if (auto it = recent_.find(&e); it != recent_.end()) {
    it->second.used = recentClock_;
    return it->second.mesh;
  }
  std::shared_ptr<const DisplayMesh> m = whole(e);
  constexpr std::size_t kKeep = std::size_t(64) << 20;
  const std::size_t bytes = m->bytes();
  recent_[&e] = {m, recentClock_, bytes}, recentBytes_ += bytes;
  while (recentBytes_ > kKeep && recent_.size() > 1) {   // the one not asked for the longest goes
    auto old = std::min_element(recent_.begin(), recent_.end(), [](auto& a, auto& b) { return a.second.used < b.second.used; });
    recentBytes_ -= old->second.bytes, recent_.erase(old);
  }
  return m;
}

std::shared_ptr<DisplayMesh> SceneCache::whole(const Entry& e) const {
  if (e.taken) {
    std::vector<DisplayMesh> all;
    for (std::size_t n = 0;; ++n) {
      const auto it = entries_.find(partId(e.id, n));
      if (it == entries_.end()) break;
      const Entry& p = it->second;
      if (p.shared) all.push_back(moved(*p.shared->shape.kept, p.at));
      else if (p.faceless) all.push_back(std::move(*whole(p)));
      else if (p.kept) all.push_back(*p.kept);
    }
    return std::make_shared<DisplayMesh>(together(all));
  }
  if (e.shared) return std::make_shared<DisplayMesh>(moved(*e.shared->shape.kept, e.at));
  auto m = std::make_shared<DisplayMesh>(*e.kept);
  if (e.faceless) addFaces(*m, e.of->shape, displayQuality(e.quality), e.indexCount / 3);
  return m;
}

std::uint64_t SceneCache::triangleCount() const {
  std::uint64_t n = 0;
  for (auto& [id, e] : entries_) n += e.indexCount / 3;
  return n;
}

namespace {
// A face of a SubD with more than four sides is made of several patches; the lines between them are not its edges.
void withoutSpokes(DisplayMesh& m, const SubDForm& f) {
  std::size_t n = 0;
  for (std::size_t s = 0; s < m.segmentEdge.size(); ++s) {
    const std::size_t e = m.segmentEdge[s] - 1;
    if (e < f.edgeOf.size() && f.edgeOf[e] < 0) continue;
    m.segmentEdge[n] = m.segmentEdge[s];
    std::copy_n(m.edgePoints.begin() + std::ptrdiff_t(6 * s), 6, m.edgePoints.begin() + std::ptrdiff_t(6 * n));
    ++n;
  }
  m.segmentEdge.resize(n), m.edgePoints.resize(6 * n);
  auto thin = [](std::vector<Vec3>& v, const std::vector<int>& of) {
    if (v.size() != of.size()) return;
    std::size_t i = 0;
    std::erase_if(v, [&](const Vec3&) { return of[i++] < 0; });
  };
  thin(m.vertices, f.vertexOf), thin(m.edgeMidpoints, f.edgeOf);
}
}  // namespace

SceneCache::Shared::~Shared() {
  for (WGPUBuffer* b : {&shape.vertices, &shape.indices, &shape.edges, &shape.lengths}) releaseIf(*b, wgpuBufferRelease);
}

// An object by its shape in the graphics that another one stands for: only its place is its own.
void SceneCache::lend(Entry& e, const std::shared_ptr<const Shared>& s) {
  const Entry& from = s->shape;
  e.shared = s;
  e.vertices = from.vertices, e.indices = from.indices, e.edges = from.edges, e.lengths = from.lengths;
  e.wholeCurves = from.wholeCurves, e.vertexCount = from.vertexCount, e.indexCount = from.indexCount;
  e.edgeVertexCount = from.edgeVertexCount, e.edgesNoWires = from.edgesNoWires, e.open = from.open, e.faceRange = from.faceRange;
  e.at = e.of->shape.Location().Transformation().Multiplied(s->back);
  auto place = [&](const Vec3& p) {
    gp_XYZ q(p.x, p.y, p.z);
    e.at.Transforms(q);
    return Vec3{q.X(), q.Y(), q.Z()};
  };
  e.origin = place(from.origin);
  const gp_Quaternion q = e.at.GetRotation();
  const bool turned = std::abs(q.X()) + std::abs(q.Y()) + std::abs(q.Z()) > 1e-12;
  if (turned) e.turn[0] = float(q.X()), e.turn[1] = float(q.Y()), e.turn[2] = float(q.Z()), e.turn[3] = float(q.W());
  if (from.box.valid())
    for (int k = 0; k < 8; ++k)
      e.box.add(place({k & 1 ? from.box.max.x : from.box.min.x, k & 2 ? from.box.max.y : from.box.min.y, k & 4 ? from.box.max.z : from.box.min.z}));
  e.seat = seats_++, ++seated_, ++sharing_;
  e.ready = true;
}

void SceneCache::show(Entry& e, const ObjectPtr& o, const std::string& quality, bool member, bool again) {
  e.of = o, e.quality = quality;
  e.tiny = o->steel && (o->steel->as<steel::BoltData>() || o->steel->as<steel::WeldData>());
  const bool curve = o->kind() == GeomKind::Curve;
  const Shape& shape = o->shape;
  const bool polygons = shape.IsNull() || mesh::isMesh(shape) || !mesh::mixed(shape).empty();
  // Nothing but the shape says how it looks.
  const bool unmarked = !o->subd && !o->annotation && !o->userText.count("Thickness") && !o->userText.count("Deviation") && edgelooks::hidden(*o).empty();
  const bool plain = !polygons && unmarked;
  // Steel's triangles are shared between equal parts and bolt groups, so one copy on the graphics card does for all.
  const bool steel = polygons && unmarked && o->steel && mesh::isMesh(shape);
  Same* same = nullptr;
  if (plain || steel) {
    // Uses of a block have the same shape at other places. A mirrored or scaled one is a shape of its own.
    const gp_Trsf at = shape.Location().Transformation();
    if (!at.IsNegative() && std::abs(at.ScaleFactor() - 1) < 1e-12) {
      auto& k = *same_.try_emplace(ShapeKey{shape.key(), int(shape.Orientation()), o->isocurves, curve, quality}).first;
      if (!k.second.uses++) k.second.shape = shape;   // so that its address stays taken
      e.same = &k, same = &k.second;
      if (same->shared) return lend(e, same->shared);
    }
  }
  if (again && !shape.flat()) BRepTools::Clean(shape);
  auto t = std::make_shared<DisplayMesh>(tessellate(shape, displayQuality(quality, {.isocurves = o->isocurves})));
  if (!member) {
    // The colours of ThicknessAnalysis are cut into very small pieces: their wires would cover them.
    // The same goes for the deviation colours laid on a fine mesh.
    if (o->userText.count("Thickness") || o->userText.count("Deviation")) t->edgePoints.clear(), t->segmentEdge.clear();
    if (o->subd) withoutSpokes(*t, *o->subd);
  }
  edgelooks::apply(*t, *o);
  // A shape that is shared is an order to the graphics by itself, where small ones go by the thousand in one: it has
  // to spare enough of them to be worth it.
  if (same && same->uses > 1 && same->uses * (t->positions.size() + t->edgePoints.size()) / 3 >= 4000) {
    auto s = std::make_shared<Shared>();
    s->back = shape.Location().Transformation().Inverted();
    upload(s->shape, *t, curve, false);
    const std::size_t triangles = t->triangleCount();
    // Without the room to spare that it was made with. A mesh keeps its own: its faces are not read back the same.
    if (plain) t->dropFaces(), addFaces(*t, shape, displayQuality(quality), triangles);
    s->shape.kept = std::move(t);
    same->shared = s;
    return lend(e, same->shared);
  }
  upload(e, *t, curve);
  if (o->annotation) e.pointCount = 0;  // text has points at its corners; they are not point objects
  if (plain && e.indexCount) t->dropFaces(), e.faceless = true;   // the shape has them too
  e.kept = std::move(t);
  e.ready = true;
}

void SceneCache::sync(const Document& doc) {
  takeFine();
  if (syncedWith_ == &doc && syncedAt_ == doc.changeCounter()) return;
  // Another display quality for the file: everything is meshed again.
  const auto note = doc.state().notes.find("displayquality");
  const std::string quality = note == doc.state().notes.end() ? std::string() : note->second;
  if (quality != quality_) {
    clear(), quality_ = quality;
    for (auto& [id, o] : doc.state().objects)
      if (!o->shape.flat()) BRepTools::Clean(o->shape);
  }
  auto t0 = std::chrono::steady_clock::now();
  const auto& objs = doc.state().objects;
  auto dropFine = [&](ObjectId key) {
    const auto it = fine_.find(key);
    if (it == fine_.end()) return;
    if (it->second.level) fineTriangles_ -= it->second.entry.indexCount / 3, release(it->second.entry);
    fine_.erase(it);
  };
  auto drop = [&](ObjectId id) {   // with the members of blocks drawn for it
    dropFine(id);
    if (auto it = entries_.find(id); it != entries_.end()) release(it->second), entries_.erase(it);
    for (std::size_t n = 0;; ++n) {
      auto it = entries_.find(partId(id, n));
      if (it == entries_.end()) break;
      dropFine(it->first);
      release(it->second), entries_.erase(it);
    }
  };
  if (syncedWith_ != &doc) {
    // Another document: only what is the very same object stays.
    std::vector<ObjectId> gone;
    for (auto& [key, e] : entries_)
      if (!(key >> 63) && !objs.count(key)) gone.push_back(key);
    for (ObjectId id : gone) drop(id);
    synced_ = {};
  }
  synced_.differences(objs, [&](ObjectId id, const ObjectPtr*, const ObjectPtr* now) {
    if (!now) return drop(id);
    const ObjectPtr& o = *now;
    const std::string fine = o->displayQuality.empty() ? quality_ : o->displayQuality;
    bool again = false;
    if (auto it = entries_.find(id); it != entries_.end()) {
      if (it->second.ready && it->second.revision == o->revision) return;
      again = it->second.quality != fine;   // the triangles kept in the shape are the old ones
      drop(id);
    } else {
      again = !o->displayQuality.empty();
    }
    auto& e = entries_[id];
    e.quality = fine;
    e.id = id;
    e.revision = o->revision;
    e.taken = o->block.has_value();
    if (o->block) {
      // What is seen are its members; the whole is put together when a snap or a window pick asks for it.
      std::size_t n = 0;
      BBox box;
      for (auto& m : blocks::drawn(doc, *o)) {
        auto& p = entries_[partId(id, n++)];
        p.id = id, p.revision = o->revision, p.part = m;
        show(p, m, m->displayQuality.empty() ? fine : m->displayQuality, true, false);
        box.add(p.box);
      }
      e.box = box, e.origin = box.valid() ? box.center() : Vec3{}, e.ready = true;
      return;
    }
    show(e, o, fine, false, again);
  });
  synced_ = objs;
  if (seats_ > 2000 && seated_ * 2 < seats_) pack();
  send();
  syncedWith_ = &doc, syncedAt_ = doc.changeCounter();
  lastSyncMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

SceneCache::Pool::~Pool() {
  for (WGPUBuffer* b : {&vertices, &seats, &indices, &near, &edges, &edgeSeats, &lengths}) releaseIf(*b, wgpuBufferRelease);
}

void SceneCache::send() {
  auto put = [&](WGPUBuffer b, auto& waiting, std::uint64_t end) {   // ending where the pool now ends
    using T = typename std::decay_t<decltype(waiting)>::value_type;
    if (waiting.empty()) return;
    wgpuQueueWriteBuffer(gpu_.queue(), b, end * sizeof(T) - waiting.size() * sizeof(T), waiting.data(), waiting.size() * sizeof(T));
    waiting.clear(), waiting.shrink_to_fit();
  };
  for (auto& p : pools_) {
    put(p->vertices, p->v, std::uint64_t(p->vertexCount) * 28);
    put(p->seats, p->vs, p->vertexCount);
    put(p->indices, p->i, p->indexCount);
    put(p->near, p->n, p->indexCount);
    put(p->edges, p->e, std::uint64_t(p->edgeCount) * 16);
    put(p->edgeSeats, p->es, p->edgeCount);
    put(p->lengths, p->l, p->edgeCount);
  }
}

void SceneCache::pack() {
  auto old = std::move(pools_);
  pools_.clear(), seats_ = 0, seated_ = 0;
  for (auto& [key, e] : entries_) {
    if (e.shared) e.seat = seats_++, ++seated_;
    if (!e.pool) continue;
    e.pool = nullptr;
    const std::uint32_t points = e.pointCount;
    upload(e, e.faceless ? *whole(e) : *e.kept, e.wholeCurves);
    e.pointCount = points;
  }
}

// `wholeCurves`: dashes run on from one edge to the next where they join (a polyline is one line).
void SceneCache::upload(Entry& e, const DisplayMesh& mesh, bool wholeCurves, bool pooled) {
  const DisplayMesh* m = &mesh;
  e.origin = m->origin, e.box = m->box;
  e.vertexCount = std::uint32_t(m->positions.size() / 3);
  e.indexCount = std::uint32_t(m->indices.size());
  e.faceRange.clear();
  for (std::size_t t = 0; t < m->triangleFace.size(); ++t) {
    std::size_t f = m->triangleFace[t];
    if (e.faceRange.size() < f) e.faceRange.resize(f, {0u, 0u});
    if (!f) continue;
    auto& r = e.faceRange[f - 1];
    if (!r.second) r.first = std::uint32_t(t * 3);
    r.second += 3;
  }
  e.edgeVertexCount = std::uint32_t(m->edgePoints.size() / 3);
  e.edgesNoWires = std::uint32_t(std::min<std::size_t>(m->wiresFrom, m->segmentEdge.size()) * 2);
  e.open = std::any_of(m->edgeKind.begin(), m->edgeKind.end(), [](LineKind k) { return k == LineKind::Naked || k == LineKind::NonManifold; });
  e.pointCount = (m->indices.empty() && m->edgePoints.empty()) ? std::uint32_t(m->vertices.size()) : 0;
  e.wholeCurves = wholeCurves;
  fill(e, *m, wholeCurves, pooled && e.id != 0);   // cut faces have buffers of their own
}

void SceneCache::fill(Entry& e, const DisplayMesh& mesh, bool wholeCurves, bool share) {
  const DisplayMesh* m = &mesh;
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
    std::vector<std::uint8_t> ev(m->edgePoints.size() / 3 * 16);
    for (std::size_t i = 0, n = m->edgePoints.size() / 3; i < n; ++i) {
      float* f = reinterpret_cast<float*>(ev.data() + i * 16);
      f[0] = m->edgePoints[i * 3], f[1] = m->edgePoints[i * 3 + 1], f[2] = m->edgePoints[i * 3 + 2];
      const std::uint32_t of = m->segmentEdge[i / 2], edge = (of & 0x0fffffffu) | std::uint32_t(m->kindOf(of)) << 28;   // what it is, on top
      std::memcpy(f + 3, &edge, 4);
    }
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
    const std::uint32_t nv = std::uint32_t(v.size() / 28), ne = std::uint32_t(ev.size() / 16), ni = std::uint32_t(m->indices.size());
    constexpr std::uint32_t kSmall = 6000;
    if (!share || nv > kSmall || ne > kSmall || ni > 4 * kSmall || !(nv || ne)) {
      e.vertices = render::upload(gpu_, v.data(), v.size(), WGPUBufferUsage_Vertex, "mesh vertices");
      e.indices = render::upload(gpu_, m->indices.data(), m->indices.size() * 4, WGPUBufferUsage_Index, "mesh indices");
      e.edges = render::upload(gpu_, ev.data(), ev.size(), WGPUBufferUsage_Vertex, "edge vertices");
      e.lengths = render::upload(gpu_, len.data(), len.size() * 4, WGPUBufferUsage_Vertex, "edge lengths");
      return;
    }
    const std::uint32_t room = (ni + 5) / 6 * 6;   // whole triangles, and an even number of them for the 16 bit ones
    // Bolts and welds lie in pools of their own, so that from far away a whole pool of them can be passed over.
    Pool* open = nullptr;
    for (auto it = pools_.rbegin(); it != pools_.rend() && !open; ++it)
      if ((*it)->tiny == e.tiny) open = it->get();
    if (!open || open->vertexCount + nv > open->vertexRoom || open->indexCount + room > open->indexRoom || open->edgeCount + ne > open->edgeRoom) {
      auto p = std::make_unique<Pool>();
      const std::uint32_t k = 1u << std::min<std::size_t>(pools_.size() + 1, 5);   // the first ones are smaller
      p->vertexRoom = 4096 * k, p->indexRoom = 6 * 2048 * k, p->edgeRoom = 4096 * k;
      auto buffer = [&](std::uint64_t bytes, WGPUBufferUsage use, const char* label) { return makeBuffer(gpu_.device(), bytes, use | WGPUBufferUsage_CopyDst, label); };
      p->vertices = buffer(std::uint64_t(p->vertexRoom) * 28, WGPUBufferUsage_Vertex, "small shapes");
      p->seats = buffer(std::uint64_t(p->vertexRoom) * 4, WGPUBufferUsage_Vertex, "their seats");
      p->indices = buffer(std::uint64_t(p->indexRoom) * 4, WGPUBufferUsage_Index, "their faces");
      p->near = buffer(std::uint64_t(p->indexRoom) * 2, WGPUBufferUsage_Index, "their faces, each by itself");
      p->edges = buffer(std::uint64_t(p->edgeRoom) * 16, WGPUBufferUsage_Vertex, "their edges");
      p->edgeSeats = buffer(std::uint64_t(p->edgeRoom) * 4, WGPUBufferUsage_Vertex, "their edges' seats");
      p->lengths = buffer(std::uint64_t(p->edgeRoom) * 4, WGPUBufferUsage_Vertex, "their edges' lengths");
      p->tiny = e.tiny;
      open = p.get();
      pools_.push_back(std::move(p));
    }
    Pool& p = *open;
    p.box.add(e.box);
    p.largest = std::max(p.largest, e.box.diagonal());
    e.pool = &p, e.seat = seats_++, ++seated_;
    e.vertex0 = p.vertexCount, e.index0 = p.indexCount, e.edge0 = p.edgeCount;
    p.v.insert(p.v.end(), v.begin(), v.end());
    p.vs.insert(p.vs.end(), nv, e.seat);
    p.e.insert(p.e.end(), ev.begin(), ev.end());
    p.es.insert(p.es.end(), ne, e.seat);
    p.l.insert(p.l.end(), len.begin(), len.end());
    for (std::uint32_t k = 0; k < room; ++k) {
      const std::uint32_t at = k < ni ? m->indices[k] : 0;
      p.i.push_back(e.vertex0 + at), p.n.push_back(std::uint16_t(at));
    }
    p.vertexCount += nv, p.indexCount += room, p.edgeCount += ne;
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
      upload(e, *m, false);
      e.kept = std::move(m), e.ready = true;
      it = capEntries_.emplace(key, std::move(e)).first;
      capShapes_.push_back(c.region), capShapes_.push_back(c.outline);  // the key's addresses stay taken
    }
    out.push_back({c.object, c.plane, c.planeIndex, c.frame, &it->second, c.back});
  }
  return out;
}

SceneCache::Drawing::~Drawing() {
  releaseIf(colorView, wgpuTextureViewRelease);
  releaseIf(depthView, wgpuTextureViewRelease);
  releaseIf(color, wgpuTextureRelease);
  releaseIf(depth, wgpuTextureRelease);
}

std::shared_ptr<SceneCache::Drawing> SceneCache::drawing(std::uint32_t w, std::uint32_t h, int samples) {
  auto& kept = drawings_[{w, h, samples}];
  if (auto d = kept.lock()) return d;
  auto tex = [&](WGPUTextureFormat f, const char* label) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {w, h, 1};
    td.format = f;
    td.usage = WGPUTextureUsage_RenderAttachment;
    td.sampleCount = std::uint32_t(samples);
    td.label = sv(label);
    return wgpuDeviceCreateTexture(gpu_.device(), &td);
  };
  auto d = std::make_shared<Drawing>();
  if (samples > 1) d->color = tex(kColorFormat, "drawing colour"), d->colorView = wgpuTextureCreateView(d->color, nullptr);
  d->depth = tex(kDepthFormat, "drawing depth"), d->depthView = wgpuTextureCreateView(d->depth, nullptr);
  kept = d;
  std::erase_if(drawings_, [](auto& p) { return p.second.expired(); });
  return d;
}

// ---- viewport renderer ------------------------------------------------------------------------

ViewportRenderer::ViewportRenderer(Gpu& gpu, SceneCache& cache) : gpu_(gpu), cache_(cache) {
  frameBuf_ = makeBuffer(gpu_.device(), sizeof(FrameUniform), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, "frame");
}

ViewportRenderer::~ViewportRenderer() {
  releaseTargets();
  for (auto v : retiredViews_) wgpuTextureViewRelease(v);
  releaseIf(frameGroup_, wgpuBindGroupRelease);
  releaseIf(shadowFrameGroup_, wgpuBindGroupRelease);
  releaseIf(rowsGroup_, wgpuBindGroupRelease);
  releaseIf(groupSeats_, wgpuBufferRelease);
  releaseIf(rowsBuf_, wgpuBufferRelease);
  releaseIf(seatsBuf_, wgpuBufferRelease);
  releaseIf(objectGroup_, wgpuBindGroupRelease);
  releaseIf(shadowView_, wgpuTextureViewRelease);
  releaseIf(dummyDepthView_, wgpuTextureViewRelease);
  releaseIf(shadowTex_, wgpuTextureRelease);
  releaseIf(dummyDepth_, wgpuTextureRelease);
  releaseIf(shadowSampler_, wgpuSamplerRelease);
  releaseIf(groundVerts_, wgpuBufferRelease);
  releaseIf(groundIdx_, wgpuBufferRelease);
  releaseIf(frameBuf_, wgpuBufferRelease);
  releaseIf(objectBuf_, wgpuBufferRelease);
  releaseIf(overlayBuf_, wgpuBufferRelease);
}

void ViewportRenderer::createPipelines() {
  WGPUDevice dev = gpu_.device();
  if (!pipes_) pipes_ = cache_.materials().pipelines(sizeof(FrameUniform), sizeof(ObjectUniform));
  if (!dummyDepth_) {
    // A 1x1 stand-in for the shadow map (until there are shadows, and in the shadow pass itself),
    // and the comparison sampler.
    auto depthTex = [&](std::uint32_t size, const char* label) {
      WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
      td.size = {size, size, 1};
      td.format = kDepthFormat;
      td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
      td.label = sv(label);
      return wgpuDeviceCreateTexture(dev, &td);
    };
    dummyDepth_ = depthTex(1, "no shadow");
    dummyDepthView_ = wgpuTextureCreateView(dummyDepth_, nullptr);
    WGPUSamplerDescriptor smd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    smd.compare = WGPUCompareFunction_LessEqual;
    smd.magFilter = WGPUFilterMode_Linear;
    smd.minFilter = WGPUFilterMode_Linear;
    smd.addressModeU = smd.addressModeV = WGPUAddressMode_ClampToEdge;
    shadowSampler_ = wgpuDeviceCreateSampler(dev, &smd);

    frameGroup_ = frameGroup(dummyDepthView_);
    shadowFrameGroup_ = frameGroup(dummyDepthView_);
  }
}

WGPUBindGroup ViewportRenderer::frameGroup(WGPUTextureView depth) {
  WGPUBindGroupEntry be[3] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
  be[0].binding = 0;
  be[0].buffer = frameBuf_;
  be[0].size = sizeof(FrameUniform);
  be[1].binding = 1;
  be[1].textureView = depth;
  be[2].binding = 2;
  be[2].sampler = shadowSampler_;
  WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  bd.layout = pipes_->frameLayout();
  bd.entryCount = 3;
  bd.entries = be;
  return wgpuDeviceCreateBindGroup(gpu_.device(), &bd);
}

void ViewportRenderer::shadowMap() {
  if (shadowTex_) return;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {kShadowSize, kShadowSize, 1};
  td.format = kDepthFormat;
  td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
  td.label = sv("sun shadow map");
  shadowTex_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  shadowView_ = wgpuTextureCreateView(shadowTex_, nullptr);
  releaseIf(frameGroup_, wgpuBindGroupRelease);
  frameGroup_ = frameGroup(shadowView_);
}

void ViewportRenderer::releaseTargets() {
  releaseAverage();
  drawing_.reset(), picked_.reset();
  if (resolveView_) retiredViews_.push_back(resolveView_);
  resolveView_ = nullptr;
  releaseIf(idsView_, wgpuTextureViewRelease);
  releaseIf(idDepthView_, wgpuTextureViewRelease);
  releaseIf(resolve_, wgpuTextureRelease);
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
  drawing_ = cache_.drawing(tw_, th_, msaa_);
  resolve_ = tex(kColorFormat,
                 WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc,
                 1, "viewport colour");
  resolveView_ = wgpuTextureCreateView(resolve_, nullptr);
  seen_.reset();
}

void ViewportRenderer::pickTargets() {
  if (ids_) return;
  auto tex = [&](WGPUTextureFormat f, WGPUTextureUsage u, const char* label) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {tw_, th_, 1};
    td.format = f;
    td.usage = u;
    td.label = sv(label);
    return wgpuDeviceCreateTexture(gpu_.device(), &td);
  };
  ids_ = tex(kIdFormat, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc, "viewport ids");
  idDepth_ = tex(kDepthFormat, WGPUTextureUsage_RenderAttachment, "viewport id depth");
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

void ViewportRenderer::placeAnchor(const Camera& cam) {
  if (!((cam.target - anchor_).length() < 2e4 * cam.mmPerPixel(wholeHeight(cam, std::max(h_, 1u))))) anchor_ = cam.target;
}

namespace {
Pipe sameShape(Pipe many) { return Pipe(int(many) - int(Pipe::ManyMesh) + int(Pipe::SameMesh)); }
}  // namespace

void ViewportRenderer::writeObjectUniforms(const Document& doc, const Camera& cam, const DisplayOptions& opt, bool pick) {
  // Draw small objects together when there are many of them, and the shaders for that are there.
  const bool together = opt.together && pipes_->rowsLayout() && cache_.seated() >= 150;
  const bool plainFaces = pick || opt.shaded || opt.hiddenLine;
  auto have = [&](Pipe p) {
    const bool there = opt.waitForTextures || pipes_->ready(p, msaa_);
    return there && (!cache_.sharing() || opt.waitForTextures || pipes_->ready(sameShape(p), msaa_));
  };
  manyEdges_ = together && have(pick ? Pipe::ManyEdgePick : Pipe::ManyEdge);
  manyFaces_ = together && plainFaces && (pick || !opt.rendered || opt.xray) && have(pick ? Pipe::ManyMeshPick : opt.xray ? Pipe::ManyXray : Pipe::ManyMesh);
  {
    // The same as last time but for the camera? (Not so for materials, which are kept by use, and cut faces.)
    Written now{&doc, doc.changeCounter(), anchor_, opt, realReady_, manyFaces_, manyEdges_};
    now.opt.sharpness = 1;
    if (!pick && written_ && *written_ == now && draws_.empty() && capSlots_.empty() && !groundOn_) return;
    written_.reset();
    if (!pick) written_ = std::move(now);
  }
  drawn_.clear(), own_.clear(), firstLevel_ = std::size_t(-1);
  std::vector<std::uint32_t> seats(manyFaces_ || manyEdges_ ? cache_.seats() : 0, ~0u);
  std::vector<ObjectRow> rows;
  std::vector<std::pair<const SceneCache::Entry*, std::vector<std::uint32_t>>> groupSeats;   // in the order they are met
  std::map<const SceneCache::Shared*, std::size_t> groupOf;
  groups_.clear();
  held_.clear();
  std::vector<Group> found;   // what is known of each group, in step with groupSeats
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
    if (opt.live && opt.live->replaces(o.id)) return false;
    if (o.space != opt.view.space() || o.hidden || hiddenHere.count(o.id)) return false;
    if (opt.printDisplay && clip::isClippingPlane(o)) return false;          // they cut, but do not print
    if (!opt.curves && o.kind() == GeomKind::Curve && !clip::isClippingPlane(o)) return false;
    if (!opt.lights && o.kind() == GeomKind::Light) return false;
    if (!opt.clippingPlanes && clip::isClippingPlane(o)) return false;       // hidden, but still cutting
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
  struct One {
    int rank;
    const std::pair<const ObjectId, SceneCache::Entry>* kv;
    ObjectPtr o;
  };
  std::vector<One> all;
  all.reserve(cache_.entries().size());
  for (auto& kv : cache_.entries()) {
    if (kv.second.taken) continue;
    auto o = kv.second.part ? kv.second.part : doc.get(SceneCache::owner(kv.first));
    if (o) all.push_back({o->plot.drawOrder, &kv, o});
  }
  auto below = [](const One& a, const One& b) { return a.rank < b.rank; };
  if (!std::is_sorted(all.begin(), all.end(), below)) std::stable_sort(all.begin(), all.end(), below);
  // How far a finer mesh may lie from the true surface at an object: a third of a pixel.
  auto closeEnough = [&](const BBox& b) {
    const double high = wholeHeight(cam, std::max(h_, 1u));
    if (!cam.perspective()) return cam.mmPerPixel(high) * 0.35 / (opt.fine > 1 ? 4 : 1);
    const Vec3 e = cam.eye(), q{std::clamp(e.x, b.min.x, b.max.x), std::clamp(e.y, b.min.y, b.max.y), std::clamp(e.z, b.min.z, b.max.z)};
    const double away = std::max((e - q).length(), b.diagonal() * 0.05);
    return 2 * away * std::tan(cam.fovYDeg * 3.14159265358979 / 360) / high * 0.35 / (opt.fine > 1 ? 4 : 1);
  };
  const bool edgesShown = opt.edges && (!opt.rendered || opt.renderedEdges);
  const bool plainLook = opt.printDisplay || hiddenLine || pick;   // these show edges one way, whatever kind they are
  for (auto& [rank, kv, o] : all) {
    const auto& key = kv->first;
    const ObjectId id = SceneCache::owner(key);
    if (kv->second.part)
      if (auto u = doc.get(id); !u || (!shown(*u) && !(u->hidden && opt.showHidden))) continue;
    const bool ghost = o->hidden && opt.showHidden && o->space == opt.view.space();
    if (!shown(*o) && !ghost) continue;
    const double pen = penOf(*o);
    if (opt.printDisplay && pen < 0 && !pick) continue;   // does not print
    // An object's own display mode wins over the view's.
    const bool curveLike = kv->second.indexCount == 0;
    const std::string& own = o->plot.display;
    const Look mine = curveLike || pick || hiddenLine || ghost || own.empty() ? Look::View : own == "Wireframe" ? Look::None : own == "Ghosted" ? Look::Clear : own == "Shaded" || !realReady_ ? Look::Plain : Look::Real;
    const bool real = !curveLike && !pick && !ghost && (mine == Look::Real || (opt.rendered && !opt.xray && mine == Look::View));
    const SceneCache::Entry& entry = real && opt.fine ? cache_.fine(key, *o, kv->second, closeEnough(kv->second.box), opt.waitForTextures) : kv->second;
    if (rank >= 0) firstLevel_ = std::min(firstLevel_, drawn_.size());
    drawn_.push_back(&entry);
    slotToId_.push_back(id);
    ObjectUniform u{};
    Vec3 off = entry.origin - anchor_;
    u.offset[0] = float(off.x), u.offset[1] = float(off.y), u.offset[2] = float(off.z);
    std::copy_n(entry.turn, 4, u.turn);
    bool sel = opt.showSelection && doc.selection().count(id) > 0;
    Color c = lineColor(*o);
    if (opt.printDisplay && entry.indexCount) c = o->color ? *o->color : look(*o) ? look(*o)->color : Color{};  // faces keep their display colour
    // Very dark layer colours (the default black) shade as a neutral light grey, like most modellers.
    Color face = c;
    if (!curveLike && int(c.r) + c.g + c.b < 90) face = Color{205, 205, 200};
    if (!curveLike && opt.faceColor && !opt.printDisplay) face = *opt.faceColor;
    if (sel) face = Color{std::uint8_t((face.r + opt.selection.r) / 2), std::uint8_t((face.g + opt.selection.g) / 2),
                          std::uint8_t((face.b + opt.selection.b) / 2)};
    // Locked objects are drawn greyed, like Rhino's locked colour.
    const bool locked = o->locked || (look(*o) && look(*o)->locked);
    auto greyed = [](Color a, Color b, int less) {
      return Color{std::uint8_t((a.r + 2 * std::max(0, b.r - less)) / 3), std::uint8_t((a.g + 2 * std::max(0, b.g - less)) / 3),
                   std::uint8_t((a.b + 2 * std::max(0, b.b - less)) / 3)};
    };
    if (locked && !sel && !opt.printDisplay) face = greyed(face, opt.lockedColor, 0);
    if (hiddenLine && !ghost) face = paper;
    looks_.push_back(mine);
    setColor(u.color, face, ghost ? 0.35f : (opt.xray || mine == Look::Clear) ? opt.ghostOpacity : 1.0f);
    if (!curveLike && (mine == Look::Real || (opt.rendered && mine == Look::View))) {
      if (sel) setColor(u.color2, opt.selection, 0.18f), face = c;
      setColor(u.color, face, ghost ? 0.35f : 1.0f);
      u.mat[0] = o->receivesShadows ? 0.f : 1.f;
      u.mat[1] = 0.5f;
      if (!ghost) addDraws(doc, cam, *o, entry, slotToId_.size() - 1);
    }
    ghost_.push_back(ghost);
    const bool ownColor = curveLike || hiddenLine || opt.printDisplay || (wire ? !opt.wireOneColor : opt.edgesOwnColor);
    Color ec = sel ? opt.selection : ownColor ? lineColor(*o) : opt.edgeColor;
    if (locked && !sel && !opt.printDisplay) ec = greyed(ec, opt.lockedColor, 10);
    if (ghost && !sel) ec = Color{150, 150, 160};
    setColor(u.edgeColor, ec, 1.0f);
    u.ids[0] = std::uint32_t(slotToId_.size());
    u.ids[2] = clip::isClippingPlane(*o) ? ~0u : spared(clips, *o);
    SlotLine line;
    line.width = opt.printDisplay ? std::max(1.0f, float(pen * opt.pixelsPerMm)) : curveLike ? opt.curveWidth : opt.edgeWidth;
    // Edges by their kind: which are shown and how wide, and their colours where the object's state has no say.
    // A picked object shows them all when the view shows none.
    line.edges = pick || curveLike || edgesShown || (opt.rendered && sel && opt.edges);
    const bool byKind = !curveLike && !plainLook && edgesShown;
    if (byKind) {
      u.ids[3] = sel || ghost || locked ? 2 : 3;
      if (opt.look.naked == 1 && entry.open) line.width = std::max(line.width, opt.look.nakedWidth);
    }
    line.edgeCount = byKind && !opt.look.wires ? entry.edgesNoWires : entry.edgeVertexCount;
    setLine(u, *o, byKind ? opt.edgeWidth : line.width, &doc.linetypeOf(*o));
    line.wide = line.width > 1.25f || u.line[1] > 1.5f || opt.hiddenDashed;
    line.picked = sel;
    const bool faces = entry.indexCount && (plainFaces || opt.rendered || mine != Look::View);
    const bool edges = entry.edgeVertexCount && (line.edges || opt.hiddenDashed);
    const bool simple = (entry.pool || entry.shared) && !rank;
    line.facesMany = faces && manyFaces_ && simple && !ghost && mine == Look::View;
    line.edgesMany = edges && manyEdges_ && simple && (pick || !line.wide);
    lines_.push_back(line);
    if (sel && entry.tiny && entry.pool) held_.insert(entry.pool);
    if (line.facesMany || line.edgesMany)
      seats[entry.seat] = std::uint32_t(rows.size()) | (line.facesMany ? 0 : 0x80000000u) | (line.edgesMany ? 0 : 0x40000000u);
    if (line.facesMany || line.edgesMany) {
      ObjectRow& w = rows.emplace_back();
      std::memcpy(w.offset, u.offset, 16), std::memcpy(w.color, u.color, 16), std::memcpy(w.edgeColor, u.edgeColor, 16), std::memcpy(w.ids, u.ids, 16);
      std::memcpy(w.turn, u.turn, 16);
      if (entry.shared) {
        const auto [it, fresh] = groupOf.try_emplace(entry.shared.get(), groupSeats.size());
        if (fresh) groupSeats.push_back({&entry.shared->shape, {}}), found.emplace_back();
        groupSeats[it->second].second.push_back(entry.seat);
        Group& g = found[it->second];
        g.tiny = entry.tiny, g.held |= sel, g.where.add(entry.box), g.largest = std::max(g.largest, entry.box.diagonal());
      }
    }
    if ((faces && !line.facesMany) || (edges && !line.edgesMany) || (faces && opt.look.outline && !pick)) {
      own_.push_back(std::uint32_t(data.size() / kObjStride));
      std::size_t at = data.size();
      data.resize(at + kObjStride, 0);
      std::memcpy(data.data() + at, &u, sizeof u);
    } else {
      own_.push_back(0);
    }
  }
  if (firstLevel_ == std::size_t(-1)) firstLevel_ = drawn_.size();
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
        own_.push_back(std::uint32_t(at / kObjStride));
        data.resize(at + kObjStride, 0);
        std::memcpy(data.data() + at, &u, sizeof u);
        slotToId_.push_back(cap.object);
        return slotToId_.size() - 1;
      };
      ObjectUniform u{};
      Vec3 off = cap.entry->origin - anchor_;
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
          out[0] = float(a.x), out[1] = float(a.y), out[2] = float(a.z), out[3] = float(a.dot(f.origin - anchor_));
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
  if (groundOn_) {
    ObjectUniform u{};
    Vec3 off = groundBox_.min - anchor_;
    u.offset[0] = float(off.x), u.offset[1] = float(off.y), u.offset[2] = float(off.z);
    setColor(u.color, Color{186, 183, 177}, 1.0f);
    u.mat[3] = lighting::ground(doc).shadowOnly ? 1.f : 0.f;
    u.mat[1] = 0.85f, u.mat[2] = float((groundBox_.max.x - groundBox_.min.x) / 2);
    own_.push_back(std::uint32_t(data.size() / kObjStride));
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
    bd.layout = pipes_->objectLayout();
    bd.entryCount = 1;
    bd.entries = &be;
    objectGroup_ = wgpuDeviceCreateBindGroup(gpu_.device(), &bd);
  }
  wgpuQueueWriteBuffer(gpu_.queue(), objectBuf_, 0, data.data(), data.size());
  if (rows.empty()) {
    manyFaces_ = manyEdges_ = false;
    return;
  }
  const std::uint64_t rowBytes = rows.size() * sizeof(ObjectRow), seatBytes = seats.size() * 4;
  if (!rowsGroup_ || rowsSize_ < rowBytes || seatsSize_ < seatBytes) {
    releaseIf(rowsGroup_, wgpuBindGroupRelease);
    releaseIf(rowsBuf_, wgpuBufferRelease);
    releaseIf(seatsBuf_, wgpuBufferRelease);
    rowsSize_ = rowBytes * 3 / 2 / 64 * 64 + 64, seatsSize_ = seatBytes * 3 / 2 / 4 * 4 + 64;
    rowsBuf_ = makeBuffer(gpu_.device(), rowsSize_, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst, "rows of objects");
    seatsBuf_ = makeBuffer(gpu_.device(), seatsSize_, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst, "rows by seat");
    WGPUBindGroupEntry be[2] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    be[0].binding = 0, be[0].buffer = rowsBuf_, be[0].size = rowsSize_;
    be[1].binding = 1, be[1].buffer = seatsBuf_, be[1].size = seatsSize_;
    WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bd.layout = pipes_->rowsLayout();
    bd.entryCount = 2;
    bd.entries = be;
    rowsGroup_ = wgpuDeviceCreateBindGroup(gpu_.device(), &bd);
  }
  wgpuQueueWriteBuffer(gpu_.queue(), rowsBuf_, 0, rows.data(), rowBytes);
  wgpuQueueWriteBuffer(gpu_.queue(), seatsBuf_, 0, seats.data(), seatBytes);
  std::vector<std::uint32_t> inGroups;
  for (auto& [shape, of] : groupSeats) {
    Group g = found[groups_.size()];
    g.shape = shape, g.first = std::uint32_t(inGroups.size()), g.count = std::uint32_t(of.size());
    groups_.push_back(g);
    inGroups.insert(inGroups.end(), of.begin(), of.end());
  }
  if (inGroups.empty()) return;
  if (!groupSeats_ || groupSeatsSize_ < inGroups.size() * 4) {
    releaseIf(groupSeats_, wgpuBufferRelease);
    groupSeatsSize_ = inGroups.size() * 6 + 64;
    groupSeats_ = makeBuffer(gpu_.device(), groupSeatsSize_, WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst, "seats by shape");
  }
  wgpuQueueWriteBuffer(gpu_.queue(), groupSeats_, 0, inGroups.data(), inGroups.size() * 4);
}

namespace {
// An object's faces by themselves, for DrawIndexed from firstFace on; its edges are bound from their first on.
void bindFaces(WGPURenderPassEncoder pass, const SceneCache::Entry& e) {
  if (e.pool) {
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.pool->vertices, std::uint64_t(e.vertex0) * 28, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, e.pool->near, WGPUIndexFormat_Uint16, 0, WGPU_WHOLE_SIZE);
  } else {
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.vertices, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, e.indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
  }
}
std::uint32_t firstFace(const SceneCache::Entry& e) { return e.pool ? e.index0 : 0; }
void bindEdges(WGPURenderPassEncoder pass, const SceneCache::Entry& e) {
  wgpuRenderPassEncoderSetVertexBuffer(pass, 0, e.pool ? e.pool->edges : e.edges, e.pool ? std::uint64_t(e.edge0) * 16 : 0, WGPU_WHOLE_SIZE);
}
}  // namespace

void ViewportRenderer::bindObject(WGPURenderPassEncoder pass, std::size_t slot) {
  const std::uint32_t off = std::uint32_t(own_[slot] * kObjStride);
  wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
}

// The runs of faces of an object that share a material, opaque ones in any order, see-through ones from the back.
void ViewportRenderer::addDraws(const Document& doc, const Camera& cam, const Object& o, const SceneCache::Entry& e, std::size_t slot) {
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
    const auto n = e.vertexCount;
    const double distance = cam.perspective() ? (centre - cam.eye()).length() : (centre - cam.target).dot(cam.forward());
    const auto coats = mc.coats(doc, m);
    for (auto& c : coats) {
      Draw d;
      d.slot = slot, d.first = first, d.count = count;
      d.material = c.group;
      d.mapping = c.material ? cache_.mappingGroup(e, o) : mc.noMapping();
      d.uvs = needsStored(c.material) || (m && m->isBlend() && needsStored(m)) ? cache_.textureCoordinates(e, o) : cache_.noCoordinates(n);
      d.glass = c.glass;
      d.casts = o.castsShadows && !c.over;
      d.distance = distance;
      draws_.push_back(d);
    }
    if (o.decals)
      for (std::size_t k = 0; k < o.decals->size(); ++k) {
        const Decal& q = (*o.decals)[k];
        if (!q.on || q.image.empty() || q.transparency >= 1) continue;
        MaterialCache::Over over;
        over.decal = o.decals, over.number = int(k), over.kind = 2;
        Draw d;
        d.slot = slot, d.first = first, d.count = count;
        d.material = mc.material(doc, coats.empty() ? nullptr : coats.front().material, over);
        d.mapping = cache_.decalGroup(e, o, k);
        d.uvs = q.place.type == MappingType::Surface ? cache_.textureCoordinates(e, o) : cache_.noCoordinates(n);
        d.glass = true, d.casts = false, d.distance = distance;
        draws_.push_back(d);
      }
  };
  const MaterialPtr own = materialOf(doc, o);
  bool perFace = false;
  std::vector<MaterialPtr> face(e.faceRange.size());
  for (std::size_t f = 0; f < e.faceRange.size(); ++f) {
    face[f] = o.faceMaterials.empty() ? own : materialOfFace(doc, o, f + 1);
    perFace = perFace || face[f] != own;
  }
  std::shared_ptr<const DisplayMesh> all;
  auto faceCentre = [&](std::size_t f) {
    if (!all) all = cache_.mesh(e);
    Vec3 c;
    const auto [first, count] = e.faceRange[f];
    for (std::uint32_t k = 0; k < count; ++k) {
      if (first + k >= all->indices.size()) break;
      const float* p = &all->positions[std::size_t(all->indices[first + k]) * 3];
      c += Vec3{p[0], p[1], p[2]};
    }
    return all->origin + (count ? c / double(count) : c);
  };
  if (!perFace) {
    if (own && own->opacity < 0.99f && !own->isPair() && e.faceRange.size() > 1 && e.faceRange.size() <= 200) {
      // Glass: its own far side is drawn before its near side.
      for (std::size_t f = 0; f < e.faceRange.size(); ++f) add(own, e.faceRange[f].first, e.faceRange[f].second, faceCentre(f));
    } else {
      add(own, 0, e.indexCount, e.box.center());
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
    if (s < k) add(face[f], e.faceRange[s].first, count, glass ? faceCentre(f) : e.box.center());
    f = k;
  }
}

bool ViewportRenderer::beside(const BBox& box) const {
  if (!box.valid()) return false;
  // Wide lines and points stick out of their boxes by some pixels.
  const double mx = 1 + 128.0 / std::max(w_, 1u), my = 1 + 128.0 / std::max(h_, 1u);
  unsigned all = 15;                                   // left, right, below, above
  for (int k = 0; k < 8 && all; ++k) {
    const Vec3 q = Vec3{k & 1 ? box.max.x : box.min.x, k & 2 ? box.max.y : box.min.y, k & 4 ? box.max.z : box.min.z} - sidesFrom_;
    const double x = sides_[0] * q.x + sides_[4] * q.y + sides_[8] * q.z + sides_[12];
    const double y = sides_[1] * q.x + sides_[5] * q.y + sides_[9] * q.z + sides_[13];
    const double w = sides_[3] * q.x + sides_[7] * q.y + sides_[11] * q.z + sides_[15];
    all &= (x < -mx * w ? 1u : 0u) | (x > mx * w ? 2u : 0u) | (y < -my * w ? 4u : 0u) | (y > my * w ? 8u : 0u);
  }
  return all != 0;
}

// Whether something of this size, anywhere in the box, would be smaller than `px` on the screen.
bool ViewportRenderer::tooSmall(const BBox& box, double size, double px) const {
  if (px <= 0 || !box.valid()) return false;
  double nearest = 1e300;   // how far along the view the nearest corner is; 1 for all in a parallel view
  for (int k = 0; k < 8; ++k) {
    const Vec3 q = Vec3{k & 1 ? box.max.x : box.min.x, k & 2 ? box.max.y : box.min.y, k & 4 ? box.max.z : box.min.z} - sidesFrom_;
    nearest = std::min(nearest, sides_[3] * q.x + sides_[7] * q.y + sides_[11] * q.z + sides_[15]);
  }
  if (nearest <= 0) return false;
  const double across = std::max(std::hypot(sides_[0], sides_[4], sides_[8]) * w_, std::hypot(sides_[1], sides_[5], sides_[9]) * h_) / 2;
  return size * across / nearest < px;
}

void ViewportRenderer::drawScene(WGPURenderPassEncoder pass, bool pick, const DisplayOptions& opt) {
  wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
  // What lies wholly beside the picture is left out: close up on a large model, most of it.
  leftOut_ = 0;
  std::vector<char> gone(drawn_.size(), 0);
  if (opt.cull)
    for (std::size_t i = 0; i < drawn_.size(); ++i)
      if (beside(drawn_[i]->box)) gone[i] = 1, ++leftOut_;
  const double least = opt.rendered || opt.printDisplay ? 0 : opt.smallest;
  for (std::size_t i = 0; i < drawn_.size() && i < lines_.size(); ++i)
    if (!gone[i] && drawn_[i]->tiny && !lines_[i].picked && tooSmall(drawn_[i]->box, drawn_[i]->box.diagonal(), least))
      gone[i] = 1, ++leftOut_;
  auto together = [&](Pipe p) {   // the small objects, all at once
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(p, msaa_));
    wgpuRenderPassEncoderSetBindGroup(pass, 1, rowsGroup_, 0, nullptr);
    const bool edges = p == Pipe::ManyEdge || p == Pipe::ManyEdgePick;
    for (auto& pool : cache_.pools()) {
      if (!(edges ? pool->edgeCount : pool->indexCount)) continue;
      if ((opt.cull && beside(pool->box)) || (pool->tiny && !held_.count(pool.get()) && tooSmall(pool->box, pool->largest, least))) {
        ++leftOut_;
        continue;
      }
      wgpuRenderPassEncoderSetVertexBuffer(pass, 0, edges ? pool->edges : pool->vertices, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 1, edges ? pool->edgeSeats : pool->seats, 0, WGPU_WHOLE_SIZE);
      if (edges) {
        wgpuRenderPassEncoderDraw(pass, pool->edgeCount, 1, 0, 0);
      } else {
        wgpuRenderPassEncoderSetIndexBuffer(pass, pool->indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
        wgpuRenderPassEncoderDrawIndexed(pass, pool->indexCount, 1, 0, 0, 0);
      }
    }
    if (groups_.empty()) return;
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(sameShape(p), msaa_));   // shapes that several share, once for each
    wgpuRenderPassEncoderSetVertexBuffer(pass, 1, groupSeats_, 0, WGPU_WHOLE_SIZE);
    for (const Group& g : groups_) {
      const auto& e = *g.shape;
      if (!(edges ? e.edgeVertexCount : e.indexCount)) continue;
      if (g.tiny && !g.held && tooSmall(g.where, g.largest, least)) {
        ++leftOut_;
        continue;
      }
      wgpuRenderPassEncoderSetVertexBuffer(pass, 0, edges ? e.edges : e.vertices, 0, WGPU_WHOLE_SIZE);
      if (edges) {
        wgpuRenderPassEncoderDraw(pass, e.edgeVertexCount, g.count, 0, g.first);
      } else {
        wgpuRenderPassEncoderSetIndexBuffer(pass, e.indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
        wgpuRenderPassEncoderDrawIndexed(pass, e.indexCount, g.count, 0, 0, g.first);
      }
    }
  };
  auto lookAt = [&](std::size_t i) { return pick || i >= looks_.size() ? Look::View : looks_[i]; };
  auto drawFaces = [&](Pipe pipe, std::optional<Pipe> many, bool ghostPass, std::optional<Look> only = {}) {
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(pipe, msaa_));
    for (std::size_t i = 0; i <= drawn_.size(); ++i) {
      if (many && i == firstLevel_) together(*many), wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(pipe, msaa_));
      if (i == drawn_.size()) break;
      const auto& e = *drawn_[i];
      if (!e.indexCount || lines_[i].facesMany || gone[i]) continue;
      if (only ? lookAt(i) != *only : lookAt(i) != Look::View) continue;
      // Hidden objects shown for picking are drawn see-through, after everything else.
      if (!pick && (i < ghost_.size() && ghost_[i]) != ghostPass) continue;
      bindObject(pass, i);
      bindFaces(pass, e);
      wgpuRenderPassEncoderDrawIndexed(pass, e.indexCount, 1, firstFace(e), 0, 0);
    }
  };
  auto drawMaterials = [&](bool glass) {
    for (const Draw& d : draws_) {
      if (d.glass != glass || (d.slot < gone.size() && gone[d.slot])) continue;
      const auto& e = *drawn_[d.slot];
      bindObject(pass, d.slot);
      wgpuRenderPassEncoderSetBindGroup(pass, 2, d.material, 0, nullptr);
      wgpuRenderPassEncoderSetBindGroup(pass, 3, d.mapping, 0, nullptr);
      bindFaces(pass, e);
      wgpuRenderPassEncoderSetVertexBuffer(pass, 1, d.uvs, 0, WGPU_WHOLE_SIZE);
      wgpuRenderPassEncoderDrawIndexed(pass, d.count, 1, firstFace(e) + d.first, 0, 0);
    }
  };
  if (opt.shaded || opt.rendered || opt.hiddenLine || pick) {
    bool rend = opt.rendered && !pick && !opt.xray;
    if (rend) {
      wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Render, msaa_));
      drawMaterials(false);
      std::stable_sort(draws_.begin(), draws_.end(), [](const Draw& a, const Draw& b) { return a.distance > b.distance; });
      wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Glass, msaa_));
      drawMaterials(true);
    } else {
      const Pipe one = pick ? Pipe::MeshPick : opt.xray ? Pipe::Xray : Pipe::Mesh;
      const Pipe many = pick ? Pipe::ManyMeshPick : opt.xray ? Pipe::ManyXray : Pipe::ManyMesh;
      drawFaces(one, manyFaces_ ? std::optional(many) : std::nullopt, false);
    }
    if (!pick && std::find(ghost_.begin(), ghost_.end(), true) != ghost_.end()) {
      drawFaces(Pipe::Xray, {}, true);
    }
  }
  // Objects with a display mode of their own, whatever the view's is.
  if (!pick) {
    auto have = [&](Look l) { return std::find(looks_.begin(), looks_.end(), l) != looks_.end(); };
    const bool rend = opt.rendered && !opt.xray;
    if (have(Look::Plain)) drawFaces(Pipe::Mesh, {}, false, Look::Plain);
    if (have(Look::Real) && !rend) {
      wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Render, msaa_)), drawMaterials(false);
      wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Glass, msaa_)), drawMaterials(true);
    }
    if (have(Look::Clear)) drawFaces(Pipe::Xray, {}, false, Look::Clear);
  }
  // Cut faces of clipping planes.
  if (!capSlots_.empty()) {
    wgpuRenderPassEncoderSetPipeline(pass, pick ? pipes_->get(Pipe::MeshPick, msaa_) : pipes_->get(Pipe::Cap, msaa_));
    for (auto& c : capSlots_)
      if (c.fill) {
        bindObject(pass, c.slot);
        wgpuRenderPassEncoderSetVertexBuffer(pass, 0, c.entry->vertices, 0, WGPU_WHOLE_SIZE);
        wgpuRenderPassEncoderSetIndexBuffer(pass, c.entry->indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
        wgpuRenderPassEncoderDrawIndexed(pass, c.entry->indexCount, 1, 0, 0, 0);
      }
  }
  // Where forms turn away from the eye: their far sides, a little larger, look out from behind them.
  if (!pick && opt.look.outline && !opt.hiddenLine && !opt.printDisplay) {
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Outline, msaa_));
    for (std::size_t i = 0; i < drawn_.size(); ++i) {
      const auto& e = *drawn_[i];
      const Look l = lookAt(i);
      const bool solid = l == Look::Plain || l == Look::Real || (l == Look::View && (opt.shaded || opt.rendered) && !opt.xray);
      if (!e.indexCount || !solid || ghost_[i] || gone[i]) continue;
      bindObject(pass, i);
      bindFaces(pass, e);
      wgpuRenderPassEncoderDrawIndexed(pass, e.indexCount, 1, firstFace(e), 0, 0);
    }
  }
  if (!pick) {
    if (opt.hiddenLine && opt.hiddenDashed && !opt.rendered)
      for (std::size_t i = 0; i < drawn_.size(); ++i)
        if (const auto& e = *drawn_[i]; !gone[i] && e.edgeVertexCount && e.indexCount) drawWide(pass, e, i, true);
    for (std::size_t i = 0; i < drawn_.size(); ++i) {
      const auto& e = *drawn_[i];
      if (gone[i] || !e.edgeVertexCount || !lines_[i].edges || !lines_[i].wide) continue;
      drawWide(pass, e, i, false);
    }
    for (auto& c : capSlots_)
      if (c.outline) drawWide(pass, *c.entry, c.slot, false);
  }
  const auto edgePipe = pipes_->get(pick ? Pipe::EdgePick : Pipe::Edge, msaa_);
  wgpuRenderPassEncoderSetPipeline(pass, edgePipe);
  for (std::size_t i = 0; i <= drawn_.size(); ++i) {
    if (manyEdges_ && i == firstLevel_) together(pick ? Pipe::ManyEdgePick : Pipe::ManyEdge), wgpuRenderPassEncoderSetPipeline(pass, edgePipe);
    if (i == drawn_.size()) break;
    const auto& e = *drawn_[i];
    if (gone[i] || !e.edgeVertexCount || lines_[i].edgesMany) continue;
    if (!pick && (lines_[i].wide || !lines_[i].edges || !lines_[i].edgeCount)) continue;
    bindObject(pass, i);
    bindEdges(pass, e);
    wgpuRenderPassEncoderDraw(pass, pick ? e.edgeVertexCount : lines_[i].edgeCount, 1, 0, 0);
  }
}

void ViewportRenderer::drawWide(WGPURenderPassEncoder pass, const SceneCache::Entry& e, std::size_t slot, bool hidden) {
  if (!e.pool && (!e.edges || !e.lengths)) return;
  wgpuRenderPassEncoderSetPipeline(pass, hidden ? pipes_->get(Pipe::WideHidden, msaa_) : pipes_->get(Pipe::Wide, msaa_));
  bindObject(pass, slot);
  bindEdges(pass, e);
  wgpuRenderPassEncoderSetVertexBuffer(pass, 1, e.pool ? e.pool->lengths : e.lengths, e.pool ? std::uint64_t(e.edge0) * 4 : 0, WGPU_WHOLE_SIZE);
  const std::uint32_t ends = slot < lines_.size() && !hidden ? lines_[slot].edgeCount : e.edgeVertexCount;
  if (ends) wgpuRenderPassEncoderDraw(pass, 6, ends / 2, 0, 0);
}

void ViewportRenderer::gridLines(const Camera& cam, const DisplayOptions& opt, std::vector<float>& out) const {
  Plane cp = cam.cplane();
  double mmpp = cam.mmPerPixel(std::max<double>(h_, 1));
  auto unit = [](std::uint8_t v) { return float(v) / 255.f; };
  // Minor spacing: the power of ten that keeps lines at least ~12 px apart.
  double minor = std::pow(10.0, std::ceil(std::log10(std::max(mmpp * 12 * pictureScale_, 1e-6))));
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
      Vec3 q = *p - anchor_;
      out.insert(out.end(), {float(q.x), float(q.y), float(q.z), r, g, bl, al});
    }
  };
  for (int i = -count; i <= count; ++i) {
    double u = cu + i * minor, v = cv + i * minor;
    bool mu = std::abs(std::remainder(u, major)) < minor * 0.01, mv = std::abs(std::remainder(v, major)) < minor * 0.01;
    bool axisU = opt.axes && std::abs(u) < minor * 0.01, axisV = opt.axes && std::abs(v) < minor * 0.01;
    const Color gu = mu ? opt.gridMajor : opt.gridMinor, gv = mv ? opt.gridMajor : opt.gridMinor;
    // Line of constant u (parallel to the y axis)
    const Color& y = opt.axisY;
    const Color& x = opt.axisX;
    if (axisU) push(cp.toWorld(u, cv - ext), cp.toWorld(u, cv + ext), unit(y.r), unit(y.g), unit(y.b), 1.0f);
    else push(cp.toWorld(u, cv - ext), cp.toWorld(u, cv + ext), unit(gu.r), unit(gu.g), unit(gu.b), mu ? 0.9f : 0.6f);
    if (axisV) push(cp.toWorld(cu - ext, v), cp.toWorld(cu + ext, v), unit(x.r), unit(x.g), unit(x.b), 1.0f);
    else push(cp.toWorld(cu - ext, v), cp.toWorld(cu + ext, v), unit(gv.r), unit(gv.g), unit(gv.b), mv ? 0.9f : 0.6f);
  }
}

// The picture on show becomes the average of all that were drawn of this still view. The sum's fourth part counts them.
void ViewportRenderer::average(int sample) {
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  auto pass = [&](WGPUTextureView into, bool clear, Pipe pipe, std::initializer_list<WGPUBindGroup> from) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = into, ca.loadOp = clear ? WGPULoadOp_Clear : WGPULoadOp_Load, ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue = {0, 0, 0, 0};
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1, rp.colorAttachments = &ca;
    WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetViewport(p, 0, 0, float(dw_), float(dh_), 0, 1);
    wgpuRenderPassEncoderSetScissorRect(p, 0, 0, dw_, dh_);
    wgpuRenderPassEncoderSetPipeline(p, pipes_->get(pipe, 1));
    for (WGPUBindGroup g : from) {
      wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, nullptr);
      wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0);
    }
    wgpuRenderPassEncoderEnd(p);
    wgpuRenderPassEncoderRelease(p);
  };
  if (sample == 1) pass(sumView_, true, Pipe::Add, {firstGroup_, sampleGroup_});
  else pass(sumView_, false, Pipe::Add, {sampleGroup_});
  pass(resolveView_, true, Pipe::Mean, {sumGroup_});
  gpu_.submit(enc);
}

void ViewportRenderer::releaseAverage() {
  for (WGPUBindGroup* g : {&firstGroup_, &sampleGroup_, &sumGroup_}) releaseIf(*g, wgpuBindGroupRelease);
  for (WGPUTextureView* v : {&sampleView_, &sumView_}) releaseIf(*v, wgpuTextureViewRelease);
  for (WGPUTexture* t : {&sampleTex_, &sumTex_}) releaseIf(*t, wgpuTextureRelease);
}

void ViewportRenderer::averageTargets() {
  if (sampleTex_) return;
  auto tex = [&](WGPUTextureFormat f, const char* label) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {tw_, th_, 1};
    td.format = f;
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    td.label = sv(label);
    return wgpuDeviceCreateTexture(gpu_.device(), &td);
  };
  auto group = [&](WGPUTextureView v) {
    WGPUBindGroupEntry be = WGPU_BIND_GROUP_ENTRY_INIT;
    be.binding = 0, be.textureView = v;
    WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bd.layout = pipes_->pictureLayout(), bd.entryCount = 1, bd.entries = &be;
    return wgpuDeviceCreateBindGroup(gpu_.device(), &bd);
  };
  sampleTex_ = tex(kColorFormat, "one of many pictures"), sumTex_ = tex(kSumFormat, "their sum");
  sampleView_ = wgpuTextureCreateView(sampleTex_, nullptr), sumView_ = wgpuTextureCreateView(sumTex_, nullptr);
  firstGroup_ = group(resolveView_), sampleGroup_ = group(sampleView_), sumGroup_ = group(sumView_);
}

bool ViewportRenderer::render(const Document& doc, const Camera& cam, const DisplayOptions& wanted,
                              const std::vector<OverlayLine>& overlay) {
  if (!w_ || !h_) resize(640, 480);
  int wantMsaa = std::max(1, wanted.msaa);
  if (wantMsaa != msaa_) msaa_ = wantMsaa, createTargets();
  if (!pipes_) createPipelines();
  // Until the graphics driver has the material shaders ready, Rendered looks like Shaded.
  DisplayOptions opt = wanted;
  realReady_ = opt.waitForTextures;
  auto needsReal = [&] {
    if (opt.rendered) return true;
    if (!ownReal_ || ownReal_->first != doc.changeCounter()) {
      const auto& all = doc.state().objects;
      ownReal_ = {doc.changeCounter(), std::any_of(all.begin(), all.end(), [](auto& o) { return o.second->plot.display == "Rendered"; })};
    }
    return ownReal_->second;
  };
  if (!realReady_ && needsReal()) {
    realReady_ = materialsReady(msaa_);
    if (opt.rendered && !realReady_) opt.rendered = false, opt.shaded = true;
  }
  // How often a still picture is drawn again is no part of what it shows.
  const int kept = std::exchange(opt.refine, 0);
  {
    trace::Timer timed("  render: new shapes");
    cache_.sync(doc);
  }
  cache_.materials().tick();
  // Nothing to be seen has changed: the last picture is still right.
  {
    const bool fine = opt.fine && realReady_ && needsReal();
    Seen now{&doc, doc.changeCounter(), cache_.materials().generation(), fine ? cache_.fineGeneration() : 0, w_, h_, realReady_, cam, opt, overlay};
    if (seen_ && *seen_ == now) {
      // It stands still: one more picture for the average, once everything in it is there.
      const bool waiting = (fine && cache_.refining()) || cache_.materials().busy();
      const bool more = !waiting && samples_ < kept && opt.rendered && !opt.transparent && opt.sharpness >= 1;
      if (more) averageTargets(), drawPicture(doc, cam, opt, overlay, ++samples_), average(samples_);
      moreToCome_ = waiting || (more && samples_ < kept);
      return more;
    }
    seen_ = std::move(now);
    samples_ = 0;
    moreToCome_ = (fine && cache_.refining()) || (kept > 0 && opt.rendered && !opt.transparent && opt.sharpness >= 1);
  }
  drawPicture(doc, cam, opt, overlay, 0);
  if (opt.fine && cache_.refining()) moreToCome_ = true;   // the picture itself asked for finer meshes
  return true;
}

namespace {
// Places spread evenly over a pixel, or a disc, however many are used (Halton's sequence).
double spread(int i, int base) {
  double f = 1, r = 0;
  for (; i > 0; i /= base) f /= base, r += f * (i % base);
  return r;
}
}  // namespace

bool ViewportRenderer::drawPicture(const Document& doc, const Camera& cam, const DisplayOptions& opt, const std::vector<OverlayLine>& overlay, int sample) {
  cache_.materials().drawing();
  lastShowHidden_ = opt.showHidden;
  dw_ = std::max(1u, std::uint32_t(std::lround(w_ * std::clamp(opt.sharpness, 0.1f, 1.f))));
  dh_ = std::max(1u, std::uint32_t(std::lround(h_ * std::clamp(opt.sharpness, 0.1f, 1.f))));

  auto timed = std::make_optional<trace::Timer>("  render: extents and light");
  // Ground plane and sun shadows for Rendered views.
  BBox scene = opt.rendered ? lighting::litBox(doc) : doc.boundingBox();
  const lighting::Ground ground = opt.rendered ? lighting::ground(doc) : lighting::Ground{};
  groundOn_ = opt.rendered && opt.groundPlane && ground.on && scene.valid();
  if (groundOn_) {
    double r = std::max(scene.diagonal(), 1.0) * 3.0;
    Vec3 c = scene.center();
    BBox gb;
    const double z = ground.automatic ? scene.min.z : ground.height;
    gb.add({c.x - r, c.y - r, z});
    gb.add({c.x + r, c.y + r, z});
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

  placeAnchor(cam);
  FrameUniform fu{};
  auto vp = cam.viewProjection(wholeAspect(cam, w_, h_));
  if (sample) {   // moved by a part of a pixel
    const double dx = (spread(sample, 2) - 0.5) * 2 / dw_, dy = (spread(sample, 3) - 0.5) * 2 / dh_;
    for (std::size_t c = 0; c < 4; ++c) vp[c * 4] += float(dx * vp[c * 4 + 3]), vp[c * 4 + 1] += float(dy * vp[c * 4 + 3]);
  }
  const lighting::Sun sun = opt.rendered ? opt.sun ? *opt.sun : lighting::sun(doc) : lighting::Sun{};
  const Vec3 sunDir = lighting::towards(sun), sunLight = lighting::sunColor(sun);
  // Shadows fall from a sun with some width: each picture of a still view sees them from another place on it.
  Vec3 shadowDir = sunDir;
  if (sample) {
    const Vec3 a = (std::abs(sunDir.z) > 0.9 ? Vec3{1, 0, 0} : Vec3{0, 0, 1}).cross(sunDir).normalized(), b = sunDir.cross(a);
    const double r = 0.012 * std::sqrt(spread(sample, 5)), t = 6.28318530718 * spread(sample, 7);
    shadowDir = (sunDir + a * (r * std::cos(t)) + b * (r * std::sin(t))).normalized();
  }
  const bool shadows = opt.rendered && opt.shadows && scene.valid() && sunLight.x > 0;
  if (shadows) {
    shadowMap();
    // Orthographic view from the sun over the model (target-relative coordinates).
    Vec3 c = scene.center() - anchor_;
    double R = std::max(scene.diagonal() * 0.6, 1.0);
    Vec3 f = shadowDir * -1.0;
    Vec3 rgt = (std::abs(f.z) > 0.9999 ? Vec3{1, 0, 0} : f.cross(Vec3{0, 0, 1})).normalized();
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
  fillView(fu, vp, anchor_ - cam.target);
  Vec3 f = cam.forward();
  fu.viewDir[0] = float(f.x), fu.viewDir[1] = float(f.y), fu.viewDir[2] = float(f.z);
  fu.target[0] = float(anchor_.x), fu.target[1] = float(anchor_.y), fu.target[2] = float(anchor_.z);
  fillClips(fu, doc, anchor_, opt.view);
  Vec3 eye = cam.eye() - anchor_;
  fu.eye[0] = float(eye.x), fu.eye[1] = float(eye.y), fu.eye[2] = float(eye.z), fu.eye[3] = cam.perspective() ? 1.f : 0.f;
  fu.sky[0] = 0.80f, fu.sky[1] = 0.84f, fu.sky[2] = 0.88f;
  if (opt.rendered) setLights(fu, doc, anchor_, sunDir, sunLight, sun);
  fu.screen[0] = float(dw_), fu.screen[1] = float(dh_);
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
  fu.analysisA[0] = opt.analysisDir[0], fu.analysisA[1] = opt.analysisDir[1], fu.analysisA[2] = opt.analysisDir[2];
  fu.analysisA[3] = opt.zebraStripes;
  fu.analysisB[0] = opt.draftLow, fu.analysisB[1] = opt.draftHigh;
  fu.clipInfo[1] = opt.isocurves ? 0.f : 1.f;   // isocurves are hidden
  {
    // Below 0: in the colour that the object's edges have.
    const EdgeLook& k = opt.look;
    auto line = [&](LineKind kind, bool shown, const Color* c, float width) {
      float* out = fu.lines[int(kind)];
      if (c) setColor(out, *c);
      else out[0] = -1;
      out[3] = shown ? width : 0.f;
    };
    line(LineKind::Sharp, true, nullptr, opt.edgeWidth), line(LineKind::Smooth, k.smooth, nullptr, opt.edgeWidth);
    line(LineKind::Seam, k.seams, nullptr, opt.edgeWidth), line(LineKind::Wire, k.wires, nullptr, opt.edgeWidth);
    const bool own = k.naked == 1;
    line(LineKind::Naked, k.naked != 2, own ? &k.nakedColor : nullptr, own ? k.nakedWidth : opt.edgeWidth);
    line(LineKind::NonManifold, k.naked != 2, own ? &k.manyColor : nullptr, own ? k.nakedWidth : opt.edgeWidth);
    line(LineKind::Curve, true, nullptr, opt.edgeWidth), line(LineKind::Isocurve, opt.isocurves, nullptr, opt.edgeWidth);
    setColor(fu.outline, k.outlineColor);
    fu.outline[3] = k.outline ? k.outlineWidth : 0.f;
  }
  wgpuQueueWriteBuffer(gpu_.queue(), frameBuf_, 0, &fu, sizeof fu);

  timed.emplace("  render: objects");
  writeObjectUniforms(doc, cam, opt);

  timed.emplace("  render: grid, points, extras");
  // Grid, point markers and command overlays as one coloured line list.
  std::vector<float> grid, top;
  if (opt.grid && !groundOn_) gridLines(cam, opt, grid);  // the ground would hide all but stray ends of it
  auto pushTop = [&](const Vec3& a, const Vec3& b, const Color& c) {
    for (const Vec3* p : {&a, &b}) {
      Vec3 q = *p - anchor_;
      top.insert(top.end(), {float(q.x), float(q.y), float(q.z), c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f});
    }
  };
  double px = cam.mmPerPixel(wholeHeight(cam, h_));
  for (auto& [key, e] : cache_.entries()) {
    if (!e.pointCount || !opt.points) continue;
    const ObjectId id = SceneCache::owner(key);
    auto o = e.part ? e.part : doc.get(id);
    if (!o || (e.part && !doc.isVisible(*doc.get(id), opt.view)) || !doc.isVisible(*o, opt.view)) continue;
    if (opt.printDisplay && doc.printWidth(*o, opt.view) < 0) continue;
    Color c = doc.selection().count(id) ? opt.selection : opt.printDisplay && !opt.displayColors ? doc.printColor(*o, opt.view) : doc.displayColor(*o, opt.view);
    Vec3 r = cam.right() * (opt.pointSize / 2 * px), u = cam.up() * (opt.pointSize / 2 * px);
    for (auto& p : e.kept->vertices) pushTop(p - r - u, p + r + u, c), pushTop(p - r + u, p + r - u, c);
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

  timed.emplace("  render: orders to the graphics");
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
  // The sun sees the same as last time when only the camera turned.
  const ShadowOf shadowNow{&doc, doc.changeCounter(), cache_.materials().generation(), opt.fine ? cache_.fineGeneration() : 0, shadowDir, anchor_, opt.view};
  if (shadows && !(shadowOf_ && *shadowOf_ == shadowNow)) {
    shadowOf_ = shadowNow;
    WGPURenderPassDepthStencilAttachment sd = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    sd.view = shadowView_;
    sd.depthLoadOp = WGPULoadOp_Clear;
    sd.depthStoreOp = WGPUStoreOp_Store;
    sd.depthClearValue = 1.0f;
    WGPURenderPassDescriptor srp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    srp.depthStencilAttachment = &sd;
    WGPURenderPassEncoder sp = wgpuCommandEncoderBeginRenderPass(enc, &srp);
    {
      wgpuRenderPassEncoderSetPipeline(sp, pipes_->get(Pipe::Shadow, msaa_));
      wgpuRenderPassEncoderSetBindGroup(sp, 0, shadowFrameGroup_, 0, nullptr);
      std::size_t bound = std::size_t(-1);
      for (const Draw& d : draws_) {
        if (d.glass || !d.casts) continue;  // see-through faces let the sun by
        if (d.slot != bound) {
          bindObject(sp, d.slot);
          bindFaces(sp, *drawn_[d.slot]);
          bound = d.slot;
        }
        wgpuRenderPassEncoderDrawIndexed(sp, d.count, 1, firstFace(*drawn_[d.slot]) + d.first, 0, 0);
      }
    }
    wgpuRenderPassEncoderEnd(sp);
    wgpuRenderPassEncoderRelease(sp);
  }
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  const WGPUTextureView into = sample ? sampleView_ : resolveView_;
  ca.view = msaa_ > 1 ? drawing_->colorView : into;
  ca.resolveTarget = msaa_ > 1 ? into : nullptr;
  ca.loadOp = WGPULoadOp_Clear;
  ca.storeOp = msaa_ > 1 ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
  ca.clearValue = {opt.background[0], opt.background[1], opt.background[2], opt.background[3]};
  if (opt.rendered) ca.clearValue = {fu.sky[0], fu.sky[1], fu.sky[2], 1.0};  // soft sky
  if (opt.transparent) ca.clearValue = {opt.background[0], opt.background[1], opt.background[2], 0};
  WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
  da.view = drawing_->depthView;
  da.depthLoadOp = WGPULoadOp_Clear;
  da.depthStoreOp = WGPUStoreOp_Discard;
  da.depthClearValue = 0.0f;
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &ca;
  rp.depthStencilAttachment = &da;
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  wgpuRenderPassEncoderSetViewport(pass, 0, 0, float(dw_), float(dh_), 0, 1);
  wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, dw_, dh_);
  if (!grid.empty()) {
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Overlay, msaa_));
    wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
    std::uint32_t off = 0;
    wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, overlayBuf_, 0, grid.size() * 4);
    wgpuRenderPassEncoderDraw(pass, std::uint32_t(grid.size() / 7), 1, 0, 0);
  }
  if (groundOn_ && !opt.xray) {
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::Render, msaa_));
    wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
    bindObject(pass, groundSlot_);
    wgpuRenderPassEncoderSetBindGroup(pass, 2, cache_.materials().material(doc, ground.material.empty() ? nullptr : documentMaterial(doc, ground.material)), 0, nullptr);
    wgpuRenderPassEncoderSetBindGroup(pass, 3, cache_.materials().noMapping(), 0, nullptr);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, groundVerts_, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 1, cache_.noCoordinates(4), 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(pass, groundIdx_, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexed(pass, 6, 1, 0, 0, 0);
  }
  sides_ = vp, sidesFrom_ = cam.target;
  drawScene(pass, false, opt);
  if (opt.live) opt.live->draw(gpu_, pass, pipes_->frameLayout(), frameGroup_, cam, anchor_, msaa_);
  if (!top.empty()) {
    wgpuRenderPassEncoderSetPipeline(pass, pipes_->get(Pipe::OverlayTop, msaa_));
    wgpuRenderPassEncoderSetBindGroup(pass, 0, frameGroup_, 0, nullptr);
    std::uint32_t off = 0;
    wgpuRenderPassEncoderSetBindGroup(pass, 1, objectGroup_, 1, &off);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, overlayBuf_, grid.size() * 4, top.size() * 4);
    wgpuRenderPassEncoderDraw(pass, std::uint32_t(top.size() / 7), 1, 0, 0);
  }
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  gpu_.submit(enc);
  return true;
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
  g.submit(enc);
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

std::vector<std::uint8_t> readPicture(Gpu& gpu, WGPUTexture tex, int w, int h, bool bgra) {
  auto px = readTexture(gpu, tex, 0, 0, w, h, 4);
  for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
    if (bgra) std::swap(px[i], px[i + 2]);
    px[i + 3] = 255;
  }
  return px;
}

void ViewportRenderer::warmUp(int msaa) {
  if (!pipes_) createPipelines();
  pipes_->warm(msaa);
}
bool ViewportRenderer::materialsReady(int msaa) {
  if (!pipes_) createPipelines();
  const bool a = pipes_->ready(Pipe::Render, msaa), b = pipes_->ready(Pipe::Glass, msaa);
  return a && b;
}
bool ViewportRenderer::warming() const { return pipes_ && pipes_->busy(); }

std::vector<std::uint8_t> ViewportRenderer::readPixels() {
  if (!resolve_) return {};
  return readTexture(gpu_, resolve_, 0, 0, int(dw_), int(dh_), 4);
}

void ViewportRenderer::renderIds(const Document& doc, const Camera& cam) {
  if (!pipes_) createPipelines();
  pickTargets();
  cache_.sync(doc);
  {
    // Moving the mouse over a view that stays as it is asks the same picture again and again.
    Picked now{&doc, doc.changeCounter(), cam, pickView_, pickSections_, lastShowHidden_, w_, h_};
    if (picked_ && *picked_ == now) return;
    picked_ = std::move(now);
  }
  placeAnchor(cam);
  FrameUniform fu{};
  auto vp = cam.viewProjection(wholeAspect(cam, w_, h_));
  fillView(fu, vp, anchor_ - cam.target);
  fillClips(fu, doc, anchor_, pickView_);
  wgpuQueueWriteBuffer(gpu_.queue(), frameBuf_, 0, &fu, sizeof fu);
  DisplayOptions opt;
  opt.showHidden = lastShowHidden_;
  opt.view = pickView_, opt.sections = pickSections_;
  writeObjectUniforms(doc, cam, opt, true);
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
  sides_ = vp, sidesFrom_ = cam.target;
  drawScene(pass, true, opt);
  pickSlots_ = slotToId_;
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  gpu_.submit(enc);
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
      if (!slot || slot > pickSlots_.size()) continue;
      double dx = x0 + i - x, dy = y0 + j - y;
      double d = dx * dx + dy * dy - ((sub & 0x80000000u) ? (first == PickFirst::Edges ? 1e6 : first == PickFirst::Faces ? -1e6 : 2.5) : 0.0);  // prefer edges and curves a little
      if (d < best) {
        best = d;
        hit.id = pickSlots_[slot - 1];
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
    if (ids[i] && ids[i] <= pickSlots_.size()) found.insert(pickSlots_[ids[i] - 1]);
  return {found.begin(), found.end()};
}

}  // namespace ak::render
