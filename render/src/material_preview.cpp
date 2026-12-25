#include <akriti/render/material_preview.hpp>

#include <akriti/geometry.hpp>
#include <akriti/procedural.hpp>

#include <algorithm>

namespace ak::render {

namespace {
constexpr int kPage = 1024, kAcross = kPage / MaterialPreviews::kSize, kPerPage = kAcross * kAcross;
}

MaterialPreviews::MaterialPreviews(Gpu& gpu) : gpu_(gpu), cache_(gpu, std::make_shared<MaterialCache>(gpu, 256)), view_(gpu, cache_) {
  view_.resize(kSize, kSize);
}

MaterialPreviews::~MaterialPreviews() {
  for (auto& [t, v] : pages_) wgpuTextureViewRelease(v), wgpuTextureRelease(t);
}

std::vector<MaterialPtr> MaterialPreviews::parts(const Document& doc, const RenderMaterial& m) {
  std::vector<MaterialPtr> out;
  std::vector<std::string> todo;
  if (m.isPair()) todo = {m.second, m.first};
  while (!todo.empty() && out.size() < 64) {
    auto q = documentMaterial(doc, todo.back());
    todo.pop_back();
    if (!q || std::find(out.begin(), out.end(), q) != out.end()) continue;
    out.push_back(q);
    if (q->isPair()) todo.push_back(q->second), todo.push_back(q->first);
  }
  return out;
}

void MaterialPreviews::scene(Document& out, const Document& from, const RenderMaterial& m, Shape shape) {
  // As big as one repeat of the colour, so the grain or the bricks can be judged; 100 mm without a texture.
  double size = 100;
  const auto made = parts(from, m);
  for (TexSlot s : {TexSlot::Color, TexSlot::Bump}) {
    const auto& t = (made.empty() ? m : *made.front()).slot(s);
    if (!t.active() || !atRealSize(t)) continue;
    double w, h;
    repeatSize(t, 1, 1, w, h);
    size = std::clamp((patternHasCells(t.pattern) ? 0.45 : 0.6) * w / std::max(std::abs(t.repeatU), 0.01), 10.0, 20000.0);
    break;
  }
  out.clear();
  Object o;
  const double r = size / 2;
  if (shape == Shape::Ball) o.shape = geom::sphere({0, 0, r}, r).shape;
  else if (shape == Shape::Cube) o.shape = geom::box(Vec3{-r, -r, 0}, Vec3{r, r, size}).shape;
  else o.shape = geom::cylinder(Plane{}, r * 0.8, size).shape;
  RenderMaterial k = m;
  k.id = "preview";
  o.material = k.id;
  out.editMaterials("Preview", [&](Document::State& st) {
    st.pictures = from.state().pictures;
    st.materials = {std::make_shared<const RenderMaterial>(k)};
    st.materials.insert(st.materials.end(), made.begin(), made.end());
  });
  out.add(o);
}

Camera MaterialPreviews::camera(const Document& scene, double aspect) {
  Camera c;
  c.kind = ViewKind::Perspective;
  c.yawDeg = -62, c.pitchDeg = 20;
  c.fovYDeg = 28;
  c.zoomExtents(scene.boundingBox(), aspect);
  c.zoom(0.78);
  return c;
}

DisplayOptions MaterialPreviews::options() {
  DisplayOptions o;
  o.rendered = true;
  o.grid = o.axes = o.edges = false;
  return o;
}

MaterialPreviews::Picture MaterialPreviews::get(const Document& doc, const MaterialPtr& m) {
  Picture p;
  if (!m) return p;
  auto it = cells_.find(m.get());
  if (it != cells_.end() && m->isPair() && it->second.parts != parts(doc, *m) && budget_ > 0 && view_.materialsReady()) free_.push_back(it->second.index), cells_.erase(it), it = cells_.end();
  if (it == cells_.end()) {
    if (budget_ <= 0 || !view_.materialsReady()) return p;
    --budget_;
    // Pictures of materials edited away make room for new ones.
    if (free_.empty() && next_ >= kPerPage)
      for (auto k = cells_.begin(); k != cells_.end();)
        if (k->second.used + 300 < frame_) free_.push_back(k->second.index), k = cells_.erase(k);
        else ++k;
    int index = next_;
    if (!free_.empty()) index = free_.back(), free_.pop_back();
    else ++next_;
    if (std::size_t(index / kPerPage) >= pages_.size()) {
      WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
      td.size = {std::uint32_t(kPage), std::uint32_t(kPage), 1};
      td.format = WGPUTextureFormat_RGBA8Unorm;
      td.usage = WGPUTextureUsage_CopyDst | WGPUTextureUsage_TextureBinding;
      td.label = sv("material pictures");
      WGPUTexture t = wgpuDeviceCreateTexture(gpu_.device(), &td);
      pages_.push_back({t, wgpuTextureCreateView(t, nullptr)});
    }
    // Bricks and tiles make sense on flat sides, everything else on a ball.
    const auto& t = m->slot(TexSlot::Color);
    scene(scene_, doc, *m, t.active() && t.pattern != TexturePattern::Image && patternHasCells(t.pattern) ? Shape::Cube : Shape::Ball);
    view_.render(scene_, camera(scene_, 1), options());
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT, dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = view_.colorTexture();
    dst.texture = pages_[std::size_t(index / kPerPage)].first;
    const int k = index % kPerPage;
    dst.origin = {std::uint32_t(k % kAcross * kSize), std::uint32_t(k / kAcross * kSize), 0};
    WGPUExtent3D ext{std::uint32_t(kSize), std::uint32_t(kSize), 1};
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu_.device(), nullptr);
    wgpuCommandEncoderCopyTextureToTexture(enc, &src, &dst, &ext);
    gpu_.submit(enc);
    it = cells_.emplace(m.get(), Cell{index, frame_, m, parts(doc, *m)}).first;
  }
  it->second.used = frame_;
  const int k = it->second.index % kPerPage;
  const float s = float(kSize) / kPage;
  p.view = pages_[std::size_t(it->second.index / kPerPage)].second;
  p.u0 = float(k % kAcross) * s, p.v0 = float(k / kAcross) * s;
  p.u1 = p.u0 + s, p.v1 = p.v0 + s;
  return p;
}

}  // namespace ak::render
