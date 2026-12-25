#include "mapping_tools.hpp"
#include "pick_box.hpp"

#include "file_dialog.hpp"

#include <akriti/commands.hpp>
#include <akriti/mesh.hpp>
#include <akriti/pictures.hpp>
#include <akriti/procedural.hpp>
#include <akriti/tessellate.hpp>
#include <akriti/units.hpp>

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>

namespace ak::app {

namespace {
constexpr double kPiM = 3.14159265358979323846;
float px() { return ImGui::GetFontSize() / 15.f; }
const ImU32 kAxis[3] = {IM_COL32(230, 70, 60, 255), IM_COL32(60, 180, 80, 255), IM_COL32(70, 110, 235, 255)};
const ImU32 kLine = IM_COL32(245, 140, 30, 255), kHot = IM_COL32(255, 220, 60, 255);

struct Screen {
  const render::Camera& cam;
  ImVec2 p0;
  float scale;
  std::uint32_t pw, ph;
  bool at(const Vec3& p, ImVec2& out) const {
    double x, y;
    if (!cam.project(p, pw, ph, x, y)) return false;
    out = {float(p0.x + x / scale), float(p0.y + y / scale)};
    return true;
  }
  render::Ray ray(ImVec2 m) const { return cam.rayAt((m.x - p0.x) * scale, (m.y - p0.y) * scale, pw, ph); }
};
float dist(ImVec2 a, ImVec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
float distSeg(ImVec2 p, ImVec2 a, ImVec2 b) {
  float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
  float t = l > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l, 0.f, 1.f) : 0;
  return dist(p, {a.x + t * dx, a.y + t * dy});
}
Vec3 axis(const TextureMapping& m, int k) { return k == 0 ? m.frame.xAxis : k == 1 ? m.frame.yAxis : m.frame.normal(); }
double sizeOf(const TextureMapping& m, int k) { return std::abs(k == 0 ? m.size.x : k == 1 ? m.size.y : m.size.z); }
Vec3 spun(const Vec3& v, const Vec3& k, double a) { return v * std::cos(a) + k.cross(v) * std::sin(a) + k * (k.dot(v) * (1 - std::cos(a))); }
// How far along an axis the mouse points.
bool along(const Vec3& p, const Vec3& u, const render::Ray& r, double& t) {
  Vec3 w = p - r.origin;
  double b = u.dot(r.dir), c = r.dir.dot(r.dir), d = u.dot(w), e = r.dir.dot(w), den = c - b * b;
  if (std::abs(den) < 1e-9) return false;
  t = (b * e - c * d) / den;
  return true;
}
bool around(const Vec3& p, const Vec3& k, const Vec3& zero, const render::Ray& r, double& a) {
  double den = r.dir.dot(k);
  if (std::abs(den) < 1e-9) return false;
  Vec3 q = r.origin + r.dir * ((p - r.origin).dot(k) / den) - p;
  a = std::atan2(q.dot(k.cross(zero)), q.dot(zero));
  return true;
}
}  // namespace

// ---- handles --------------------------------------------------------------------------------------

const TextureMapping* MappingHandles::mapping() const {
  if (ids_.empty()) return nullptr;
  auto o = doc_.get(ids_[0]);
  auto* m = o && o->mapping ? o->mapping->channel(channel_) : nullptr;
  if (!m || (m->type != MappingType::Planar && m->type != MappingType::Box && m->type != MappingType::Cylindrical && m->type != MappingType::Spherical)) return nullptr;
  return m;
}

bool MappingHandles::show(const std::vector<ObjectId>& ids, int channel) {
  ids_.clear(), drag_ = -1;
  channel_ = channel;
  const TextureMapping* first = nullptr;
  for (auto id : ids) {
    auto o = doc_.get(id);
    auto* m = o && o->mapping ? o->mapping->channel(channel) : nullptr;
    if (!m || m->type == MappingType::Surface || m->type == MappingType::Custom || m->type == MappingType::Unwrap) continue;
    // Objects mapped as one keep one set of handles; others keep their own mapping.
    if (first && !(m->type == first->type && (m->frame.origin - first->frame.origin).length() < 1e-6 && (m->size - first->size).length() < 1e-6)) continue;
    if (!first) first = m;
    ids_.push_back(id);
  }
  return on();
}

double MappingHandles::handleSize(const render::Camera& cam, const Vec3& at, std::uint32_t ph) const {
  double mm = cam.perspective() ? 2 * std::max(1e-6, (at - cam.eye()).dot(cam.forward())) * std::tan(cam.fovYDeg * kPiM / 360) / ph : cam.mmPerPixel(ph);
  return mm * 74 * px() * ImGui::GetIO().DisplayFramebufferScale.x;
}

bool MappingHandles::update(const render::Camera& cam, int view, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered) {
  auto* m = mapping();
  if (!m) {
    if (on()) hide();
    return false;
  }
  if (drag_ >= 0 && view_ != view) return false;
  Screen sc{cam, p0, scale, pw, ph};
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const Vec3 c = m->frame.origin;
  const float reach = 7 * px();
  if (drag_ < 0) {
    if (view_ == view) hover_ = -1;
    if (!hovered) return false;
    view_ = view, hover_ = -1;
    const double g = handleSize(cam, c, ph);
    float best = reach;
    auto offer = [&](const Vec3& p, int h, float bonus = 0) {
      ImVec2 q;
      if (sc.at(p, q))
        if (float d = dist(mouse, q) - bonus; d < best) best = d, hover_ = h;
    };
    offer(c, 12, 2);
    const int sides = m->type == MappingType::Planar ? 2 : 3;
    for (int k = 0; k < sides; ++k)
      for (int e = 0; e < 2; ++e) offer(c + axis(*m, k) * (sizeOf(*m, k) / 2 * (e ? 1 : -1)), 6 + k * 2 + e, 1);
    if (hover_ < 0)
      for (int k = 0; k < 3; ++k) {
        ImVec2 a, b;
        if (sc.at(c + axis(*m, k) * (g * 0.2), a) && sc.at(c + axis(*m, k) * g, b) && dist(a, b) > 8)
          if (float d = distSeg(mouse, a, b); d < best) best = d, hover_ = k;
      }
    if (hover_ < 0)
      for (int k = 0; k < 3; ++k) {
        const Vec3 u = axis(*m, (k + 1) % 3), v = axis(*m, (k + 2) % 3);
        ImVec2 was{};
        for (int i = 0; i <= 16; ++i) {
          double t = kPiM / 2 * i / 16;
          ImVec2 q;
          if (!sc.at(c + (u * std::cos(t) + v * std::sin(t)) * (g * 0.7), q)) break;
          if (i)
            if (float d = distSeg(mouse, was, q); d < best * 0.8f) best = d, hover_ = 3 + k;
          was = q;
        }
      }
    if (hover_ < 0 || !ImGui::IsMouseClicked(0)) return hover_ >= 0;
    // Pressed on a handle.
    drag_ = hover_;
    start_ = *m;
    auto r = sc.ray(mouse);
    at0_ = 0;
    if (drag_ < 3) along(c, axis(start_, drag_), r, at0_);
    else if (drag_ < 6) around(c, axis(start_, drag_ - 3), axis(start_, (drag_ - 2) % 3), r, at0_);
    else if (drag_ < 12) along(c, axis(start_, (drag_ - 6) / 2), r, at0_);
    else {
      Plane pl{c, cam.right(), cam.up()};
      render::intersect(r, pl, from_);
    }
    doc_.begin("Texture mapping");
    return true;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    doc_.rollback();
    drag_ = -1;
    return true;
  }
  auto r = sc.ray(mouse);
  TextureMapping n = start_;
  double t = at0_;
  if (drag_ < 3) {
    if (along(start_.frame.origin, axis(start_, drag_), r, t)) n.frame.origin = start_.frame.origin + axis(start_, drag_) * (t - at0_);
  } else if (drag_ < 6) {
    const Vec3 k = axis(start_, drag_ - 3);
    if (around(start_.frame.origin, k, axis(start_, (drag_ - 2) % 3), r, t)) {
      double a = t - at0_;
      if (ImGui::GetIO().KeyShift) a = std::round(a / (kPiM / 12)) * kPiM / 12;  // by 15 degrees
      n.frame.xAxis = spun(start_.frame.xAxis, k, a).normalized();
      n.frame.yAxis = spun(start_.frame.yAxis, k, a).normalized();
    }
  } else if (drag_ < 12) {
    const int k = (drag_ - 6) / 2, sg = (drag_ - 6) % 2 ? 1 : -1;
    if (along(start_.frame.origin, axis(start_, k), r, t)) {
      // The side under the mouse moves, the opposite one stays; with Alt both move.
      const bool both = ImGui::GetIO().KeyAlt || start_.type == MappingType::Spherical || (start_.type == MappingType::Cylindrical && k < 2);
      double grow = (t - at0_) * sg * (both ? 2 : 1), was = sizeOf(start_, k), now = std::max(was + grow, was * 0.001);
      auto put = [&](int q, double v) {
        double& d = q == 0 ? n.size.x : q == 1 ? n.size.y : n.size.z;
        d = std::copysign(v, d);
      };
      if (start_.type == MappingType::Spherical || (start_.type == MappingType::Cylindrical && k < 2)) {
        for (int q = 0; q < (start_.type == MappingType::Spherical ? 3 : 2); ++q) put(q, sizeOf(start_, q) * now / was);
      } else {
        put(k, now);
        if (!both) n.frame.origin = start_.frame.origin + axis(start_, k) * ((now - was) / 2 * sg);
      }
    }
  } else {
    Plane pl{start_.frame.origin, cam.right(), cam.up()};
    Vec3 p;
    if (render::intersect(r, pl, p)) n.frame.origin = start_.frame.origin + (p - from_);
  }
  for (auto id : ids_) mapping::setChannel(doc_, id, n);
  if (!ImGui::IsMouseDown(0)) {
    doc_.commit();
    drag_ = -1;
  }
  return true;
}

void MappingHandles::draw(const render::Camera& cam, int view, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) const {
  auto* m = mapping();
  if (!m) return;
  Screen sc{cam, p0, scale, pw, ph};
  auto line = [&](const Vec3& a, const Vec3& b, ImU32 c, float w) {
    ImVec2 p, q;
    if (sc.at(a, p) && sc.at(b, q)) dl->AddLine(p, q, c, w);
  };
  auto o = mapping::outline(*m);
  for (std::size_t i = 0; i + 1 < o.size(); i += 2) line(o[i], o[i + 1], kLine, 1.5f * px());
  const Vec3 c = m->frame.origin;
  const double g = handleSize(cam, c, ph);
  const bool mine = view_ == view;
  auto colour = [&](int h, ImU32 col) { return mine && (drag_ == h || (drag_ < 0 && hover_ == h)) ? kHot : col; };
  for (int k = 0; k < 3; ++k) {
    const Vec3 a = axis(*m, k), u = axis(*m, (k + 1) % 3), v = axis(*m, (k + 2) % 3);
    ImU32 cm = colour(k, kAxis[k]), cr = colour(3 + k, kAxis[k]);
    line(c + a * (g * 0.2), c + a * g, cm, 2.5f * px());
    ImVec2 tip, back;
    if (sc.at(c + a * g, tip) && sc.at(c + a * (g * 0.84), back) && dist(tip, back) > 2) {
      float dx = (tip.x - back.x), dy = (tip.y - back.y), l = std::hypot(dx, dy);
      dx /= l, dy /= l;
      const float w = 5 * px(), h = 11 * px();
      dl->AddTriangleFilled(tip, {tip.x - dx * h - dy * w, tip.y - dy * h + dx * w}, {tip.x - dx * h + dy * w, tip.y - dy * h - dx * w}, cm);
    }
    ImVec2 pts[17];
    int n = 0;
    for (int i = 0; i <= 16; ++i) {
      double t = kPiM / 2 * i / 16;
      if (sc.at(c + (u * std::cos(t) + v * std::sin(t)) * (g * 0.7), pts[n])) ++n;
    }
    dl->AddPolyline(pts, n, cr, 0, 2 * px());
  }
  const int sides = m->type == MappingType::Planar ? 2 : 3;
  for (int k = 0; k < sides; ++k)
    for (int e = 0; e < 2; ++e) {
      ImVec2 q;
      if (!sc.at(c + axis(*m, k) * (sizeOf(*m, k) / 2 * (e ? 1 : -1)), q)) continue;
      const float h = 4.5f * px();
      dl->AddRectFilled({q.x - h, q.y - h}, {q.x + h, q.y + h}, colour(6 + k * 2 + e, kAxis[k]));
      dl->AddRect({q.x - h, q.y - h}, {q.x + h, q.y + h}, IM_COL32(20, 20, 20, 200));
    }
  ImVec2 q;
  if (sc.at(c, q)) dl->AddCircleFilled(q, 5 * px(), colour(12, IM_COL32(245, 245, 245, 255))), dl->AddCircle(q, 5 * px(), IM_COL32(20, 20, 20, 200));
}

// ---- the UV editor -----------------------------------------------------------------------------------

UvEditor::~UvEditor() {
  if (backView_) wgpuTextureViewRelease(backView_);
  for (auto v : old_) wgpuTextureViewRelease(v);
  if (backTex_) wgpuTextureRelease(backTex_);
}

void UvEditor::store(std::shared_ptr<const UvLayout> l) {
  auto o = doc_.get(id_);
  auto* m = o && o->mapping ? o->mapping->channel(channel_) : nullptr;
  TextureMapping n;
  if (m) n = *m;
  n.channel = channel_, n.type = MappingType::Unwrap, n.layout = std::move(l);
  mapping::setChannel(doc_, id_, n);
}

void UvEditor::change(const std::function<void(UvLayout&)>& f, const std::set<int>&) {
  auto o = doc_.get(id_);
  auto* m = o && o->mapping ? o->mapping->channel(channel_) : nullptr;
  if (!m || !m->layout) return;
  auto l = std::make_shared<UvLayout>(drag_ == 1 && start_ ? *start_ : *m->layout);
  f(*l);
  store(l);
}

void UvEditor::transform(const std::function<void(float&, float&)>& f) {
  change([&](UvLayout& l) {
    for (auto& face : l.faces)
      if (picked_.empty() || picked_.count(face.island))
        for (std::size_t i = 0; i + 1 < face.uv.size(); i += 2) f(face.uv[i], face.uv[i + 1]);
  });
}

// The material's colour texture behind the pieces, as a flat image.
void UvEditor::backdrop(const MaterialPtr& m, float& tw, float& th) {
  if (m == backMaterial_ && slot_ == backSlot_) {
    tw = backW_, th = backH_;
    return;
  }
  backMaterial_ = m, backSlot_ = slot_;
  if (backView_) old_.push_back(backView_), backView_ = nullptr;  // the interface may still hold on to it this frame
  if (backTex_) wgpuTextureRelease(backTex_), backTex_ = nullptr;
  if (!m || !m->slot(TexSlot(slot_)).active()) return;
  const auto& t = m->slot(TexSlot(slot_));
  std::vector<std::uint8_t> rgba;
  int w = 0, h = 0;
  if (t.pattern == TexturePattern::Image) {
    auto b = pictureBytes(doc_, t.image);
    auto pic = b ? pictures::decode(*b) : std::nullopt;
    if (!pic) return;
    pictures::adjust(t, pic->rgba);
    const std::uint8_t* p = pic->rgba.data();
    w = pic->width, h = pic->height;
    const int k = std::max(1, std::max(w, h) / 1024);
    const int nw = w / k, nh = h / k;
    rgba.resize(std::size_t(nw) * nh * 4);
    for (int y = 0; y < nh; ++y)
      for (int x = 0; x < nw; ++x)
        for (int c = 0; c < 4; ++c) rgba[(std::size_t(y) * nw + x) * 4 + c] = p[(std::size_t(y) * k * w + x * k) * 4 + c];
    w = nw, h = nh;
  } else {
    auto im = makePattern(t, 512);
    auto rgb = colourPattern(t, im);
    w = im.width, h = im.height;
    rgba.resize(std::size_t(w) * h * 4);
    for (std::size_t i = 0; i < std::size_t(w) * h; ++i) rgba[i * 4] = rgb[i * 3], rgba[i * 4 + 1] = rgb[i * 3 + 1], rgba[i * 4 + 2] = rgb[i * 3 + 2], rgba[i * 4 + 3] = 255;
  }
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.size = {std::uint32_t(w), std::uint32_t(h), 1};
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
  backTex_ = wgpuDeviceCreateTexture(gpu_.device(), &td);
  WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  dst.texture = backTex_;
  WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
  lay.bytesPerRow = std::uint32_t(w * 4), lay.rowsPerImage = std::uint32_t(h);
  WGPUExtent3D ext{std::uint32_t(w), std::uint32_t(h), 1};
  wgpuQueueWriteTexture(gpu_.queue(), &dst, rgba.data(), rgba.size(), &lay, &ext);
  backView_ = wgpuTextureCreateView(backTex_, nullptr);
  backW_ = float(w), backH_ = float(h);
  tw = backW_, th = backH_;
}

const unwrap::Points& UvEditor::pointsNow(const std::shared_ptr<const UvLayout>& l) {
  if (pointsOf_ != l) points_ = unwrap::points(*l), pointsOf_ = l;
  return points_;
}

namespace {
// Sides of triangles that only one triangle has, as pairs of points. Points, not corners: the faces of a mesh have corners each of their own.
void border(const UvLayout& l, const unwrap::Points& p, const std::function<void(int a, int b, int island)>& f) {
  std::map<std::pair<int, int>, std::pair<int, int>> n;   // -> how often, island
  for (std::size_t i = 0; i < l.faces.size(); ++i)
    for (std::size_t t = 0; t + 2 < l.faces[i].tri.size(); t += 3)
      for (std::size_t e = 0; e < 3; ++e) {
        const int a = p.of[i][l.faces[i].tri[t + e]], b = p.of[i][l.faces[i].tri[t + (e + 1) % 3]];
        auto& x = n[{std::min(a, b), std::max(a, b)}];
        ++x.first, x.second = l.faces[i].island;
      }
  for (auto& [e, x] : n)
    if (x.first == 1) f(e.first, e.second, x.second);
}
}  // namespace

// The edges of the pieces as a drawing at real size (SVG) or as a picture (PNG), to paint over.
void UvEditor::outline(const std::string& path) const {
  auto o = doc_.get(id_);
  auto* m = o && o->mapping ? o->mapping->channel(channel_) : nullptr;
  if (!m || !m->layout) return;
  const auto pts = unwrap::points(*m->layout);
  if (path.size() > 4 && (path.compare(path.size() - 4, 4, ".png") == 0 || path.compare(path.size() - 4, 4, ".PNG") == 0)) {
    const int n = 2048;
    std::vector<std::uint8_t> px(std::size_t(n) * n * 4, 255);
    border(*m->layout, pts, [&](int a, int b, int) {
      const auto &p = pts.at[std::size_t(a)], &q = pts.at[std::size_t(b)];
      const int steps = std::max(1, int(std::ceil(std::max(std::abs(q[0] - p[0]), std::abs(q[1] - p[1])) * n)));
      for (int i = 0; i <= steps; ++i) {
        const float t = float(i) / float(steps);
        const int x = int((p[0] + (q[0] - p[0]) * t) * n), y = int((1 - p[1] - (q[1] - p[1]) * t) * n);
        for (int dy = 0; dy < 2; ++dy)
          for (int dx = 0; dx < 2; ++dx)
            if (x + dx >= 0 && x + dx < n && y + dy >= 0 && y + dy < n)
              for (std::size_t c = 0; c < 3; ++c) px[(std::size_t(y + dy) * n + std::size_t(x + dx)) * 4 + c] = 0;
      }
    });
    const std::string bytes = pictures::png(n, n, px);
    std::ofstream(path, std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
    return;
  }
  const double k = m->layout->mmPerUnit * units::mm(doc_);
  std::ofstream f(path);
  f << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << k << "mm\" height=\"" << k << "mm\" viewBox=\"0 0 " << k << " " << k << "\">\n<g fill=\"none\" stroke=\"black\" stroke-width=\"" << k / 1500
    << "\">\n<rect width=\"" << k << "\" height=\"" << k << "\"/>\n";
  border(*m->layout, pts, [&](int a, int b, int) {
    const auto &p = pts.at[std::size_t(a)], &q = pts.at[std::size_t(b)];
    f << "<path d=\"M" << p[0] * k << " " << (1 - p[1]) * k << "L" << q[0] * k << " " << (1 - q[1]) * k << "\"/>\n";
  });
  f << "</g>\n</svg>\n";
}

void UvEditor::draw() {
  if (!open_) return;
  const float s = px();
  // Below the command line and the toolbars.
  ImGui::SetNextWindowPos({90 * s, 200 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({620 * s, 640 * s}, ImGuiCond_FirstUseEver);
  if (front_) ImGui::SetNextWindowFocus(), front_ = false;
  if (!ImGui::Begin("UV editor", &open_, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) return ImGui::End();
  // Follow the selection while it is one object.
  if (doc_.selection().size() == 1 && *doc_.selection().begin() != id_ && drag_ == 0) {
    auto o = doc_.get(*doc_.selection().begin());
    if (o && o->mapping) id_ = o->id, picked_.clear(), dots_.clear(), pins_.clear(), fit_ = true;
  }
  auto o = doc_.get(id_);
  auto* m = o && o->mapping ? o->mapping->channel(channel_) : nullptr;
  if (!o) {
    ImGui::TextWrapped("Select an object to edit its unwrapped texture.");
    return ImGui::End();
  }
  ImGui::SetNextItemWidth(80 * s);
  if (ImGui::InputInt("Channel", &channel_)) channel_ = std::clamp(channel_, 1, 99999), picked_.clear();
  ImGui::SameLine();
  if (ImGui::Button("Unwrap")) host_.run("Unwrap #" + std::to_string(id_) + " enter enter AsRigidAsPossible " + std::to_string(channel_) + " enter enter enter"), picked_.clear(), fit_ = true;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut the part where it bends sharply and lay it flat");
  ImGui::SameLine();
  if (ImGui::Button("Unwrap by seams...")) host_.run("Unwrap #" + std::to_string(id_) + " enter"), picked_.clear(), fit_ = true;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Then click the edges to cut along in a view, and press Enter");
  o = doc_.get(id_);
  m = o && o->mapping ? o->mapping->channel(channel_) : nullptr;
  if (!m || m->type != MappingType::Unwrap || !m->layout) {
    ImGui::Spacing();
    ImGui::TextWrapped("This object is not unwrapped on channel %d.", channel_);
    return ImGui::End();
  }
  auto l = m->layout;
  // Tools
  auto centre = [&](double& cx, double& cy) {
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (auto& f : l->faces)
      if (picked_.empty() || picked_.count(f.island))
        for (std::size_t i = 0; i + 1 < f.uv.size(); i += 2) x0 = std::min(x0, f.uv[i]), x1 = std::max(x1, f.uv[i]), y0 = std::min(y0, f.uv[i + 1]), y1 = std::max(y1, f.uv[i + 1]);
    cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
  };
  const char* modes[] = {"Move", "Turn", "Size", "Points"};
  for (int k = 0; k < 4; ++k) {
    if (k) ImGui::SameLine();
    if (ImGui::RadioButton(modes[k], mode_ == k)) mode_ = k;
  }
  ImGui::SameLine();
  auto quick = [&](const char* name, const std::function<void(double, double, float&, float&)>& f) {
    if (ImGui::Button(name)) {
      double cx, cy;
      centre(cx, cy);
      transform([&](float& u, float& v) { f(cx, cy, u, v); });
    }
    ImGui::SameLine();
  };
  quick("90\xC2\xB0", [](double cx, double cy, float& u, float& v) {
    double x = u - cx, y = v - cy;
    u = float(cx - y), v = float(cy + x);
  });
  quick("Flip U", [](double cx, double, float& u, float&) { u = float(2 * cx - u); });
  quick("Flip V", [](double, double cy, float&, float& v) { v = float(2 * cy - v); });
  ImGui::NewLine();
  if (ImGui::Button("Pack")) {
    change([](UvLayout& x) { unwrap::pack(x); });
    fit_ = true;
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lay all pieces side by side inside the picture, at one scale");
  ImGui::SameLine();
  if (ImGui::Button("Relax"))
    try {
      const auto pins = pins_;
      const auto only = picked_;
      change([&](UvLayout& x) { unwrap::relax(o->shape, x, pins, only); });
      dots_.clear();
      // The pinned points kept their places, though not their numbers.
      if (auto q = doc_.get(id_); q && q->mapping && q->mapping->channel(channel_)) {
        const auto was = points_;
        const auto& now = pointsNow(q->mapping->channel(channel_)->layout);
        std::set<int> again;
        for (int p : pins)
          for (std::size_t k = 0; k < now.at.size() && std::size_t(p) < was.at.size(); ++k)
            if (now.at[k] == was.at[std::size_t(p)] && now.island[k] == was.island[std::size_t(p)]) again.insert(int(k));
        pins_ = again;
      }
    } catch (const std::exception& e) {
      host_.print(e.what());
    }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lay the picked pieces, or all, with as little stretch as they allow. Pinned points stay where they are");
  if (mode_ == 3) {
    ImGui::SameLine();
    if (ImGui::Button("Pin")) pins_.insert(dots_.begin(), dots_.end());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Relax leaves the picked points where they are");
    ImGui::SameLine();
    if (ImGui::Button("Unpin")) {
      if (dots_.empty()) pins_.clear();
      for (int k : dots_) pins_.erase(k);
    }
    ImGui::SameLine();
    // Picked points onto one line, level or upright, whichever they are nearer to.
    if (ImGui::Button("Straighten") && dots_.size() > 1) {
      const auto pts = pointsNow(l);
      float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f}, sum[2] = {};
      for (int k : dots_)
        for (std::size_t c = 0; c < 2; ++c) lo[c] = std::min(lo[c], pts.at[std::size_t(k)][c]), hi[c] = std::max(hi[c], pts.at[std::size_t(k)][c]), sum[c] += pts.at[std::size_t(k)][c];
      const bool level = hi[0] - lo[0] > hi[1] - lo[1];
      const float at = sum[level ? 1 : 0] / float(dots_.size());
      change([&](UvLayout& x) { unwrap::movePoints(x, pts, {dots_.begin(), dots_.end()}, [&](float& u, float& v) { (level ? v : u) = at; }); });
      dots_.clear(), pins_.clear();
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Exact...")) ImGui::OpenPopup("exact");
  if (ImGui::BeginPopup("exact")) {
    ImGui::InputFloat2("Move by U, V", exact_, "%.4f");
    ImGui::InputFloat("Turn (degrees)", exact_ + 2, 0, 0, "%.3f");
    ImGui::InputFloat("Size (%)", exact_ + 3, 0, 0, "%.3f");
    if (ImGui::Button("Apply") && exact_[3] != 0) {
      double cx, cy;
      centre(cx, cy);
      const double q = exact_[2] * kPiM / 180, z = exact_[3] / 100;
      auto put = [&](float& u, float& v) {
        const double x = (u - cx) * z, y = (v - cy) * z;
        u = float(cx + x * std::cos(q) - y * std::sin(q) + exact_[0]), v = float(cy + x * std::sin(q) + y * std::cos(q) + exact_[1]);
      };
      if (mode_ == 3 && !dots_.empty()) {
        const auto pts = pointsNow(l);
        cx = cy = 0;
        for (int k : dots_) cx += pts.at[std::size_t(k)][0] / double(dots_.size()), cy += pts.at[std::size_t(k)][1] / double(dots_.size());
        change([&](UvLayout& x) { unwrap::movePoints(x, pts, {dots_.begin(), dots_.end()}, put); });
      } else {
        transform(put);
      }
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("In the model") && !mesh::isMesh(o->shape)) {
    std::vector<ObjectId> refs;
    for (std::size_t i = 0; i < l->faces.size(); ++i)
      if (picked_.count(l->faces[i].island)) refs.push_back(faceRef(id_, int(i) + 1));
    if (!refs.empty()) doc_.selectOnly(refs);
    else
      for (auto ref : doc_.selection())   // the other way: faces picked there show here
        if (isFaceRef(ref) && refObject(ref) == id_ && std::size_t(refFace(ref)) <= l->faces.size()) picked_.insert(l->faces[std::size_t(refFace(ref)) - 1].island);
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick the faces of the picked pieces in the views; with no piece picked, the pieces of the faces picked there");
  ImGui::SameLine();
  if (ImGui::Button("Outline..."))
    if (std::string p = saveFileDialog("Save outline to paint over", {{"SVG drawing at real size", {"svg"}}, {"PNG picture", {"png"}}}, "outline.svg"); !p.empty()) outline(p), host_.print("Saved " + p);
  if (measured_ != l && drag_ == 0) {
    auto q = unwrap::quality(o->shape, *l);
    shownStretch_ = q.stretch, shownCover_ = q.coverage, measured_ = l;
  }
  std::set<int> islands;
  for (auto& f : l->faces) islands.insert(f.island);
  ImGui::TextDisabled("%zu piece(s), %d picked, stretch up to %.1f %%, %.0f %% of the picture used", islands.size(), int(picked_.size()), (shownStretch_ - 1) * 100,
                      shownCover_ * 100);
  ImGui::SameLine();
  ImGui::Checkbox("Picture", &showPicture_);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(100 * s);
  if (ImGui::BeginCombo("##slot", slot_ ? texSlotName(TexSlot(slot_)) : "Colour")) {
    for (int k = 0; k < kTexSlots; ++k)
      if (ImGui::Selectable(k ? texSlotName(TexSlot(k)) : "Colour", k == slot_)) slot_ = k;
    ImGui::EndCombo();
  }

  // Canvas: v runs up, as in the picture.
  ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
  size.x = std::max(size.x, 50.f), size.y = std::max(size.y, 50.f);
  ImGui::InvisibleButton("canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  const bool hov = ImGui::IsItemHovered();
  ImGuiIO& io = ImGui::GetIO();
  if (fit_) zoom_ = std::min(size.x, size.y) * 0.88f, pan_ = {(size.x - zoom_) / 2, (size.y + zoom_) / 2}, fit_ = false;
  auto P = [&](float u, float v) { return ImVec2{at.x + pan_.x + u * zoom_, at.y + pan_.y - v * zoom_}; };
  auto U = [&](ImVec2 p) { return ImVec2{(p.x - at.x - pan_.x) / zoom_, -(p.y - at.y - pan_.y) / zoom_}; };
  if (hov && io.MouseWheel != 0) {
    ImVec2 u = U(io.MousePos);
    zoom_ = std::clamp(zoom_ * std::pow(1.15f, io.MouseWheel), 20.f, 20000.f);
    pan_ = {io.MousePos.x - at.x - u.x * zoom_, io.MousePos.y - at.y + u.y * zoom_};
  }
  if (ImGui::IsItemActive() && (ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2))) pan_.x += io.MouseDelta.x, pan_.y += io.MouseDelta.y;

  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(at, {at.x + size.x, at.y + size.y}, IM_COL32(52, 54, 58, 255));
  dl->PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
  if (showPicture_) {
    // Material repeats over one unit: the picture as the part will show it.
    auto mat = materialOf(doc_, *o);
    float tw = 1, th = 1;
    backdrop(mat, tw, th);
    if (backView_ && mat) {
      const auto& t = mat->slot(TexSlot(slot_));
      double w, h, q[6];
      repeatSize(t, int(tw), int(th), w, h);
      textureMatrix(t, w, h, q, units::mm(doc_));
      const double k = atRealSize(t) ? l->mmPerUnit : 1;
      // Drawn repeat by repeat, turned as the texture is.
      double det = q[0] * q[4] - q[1] * q[3];
      if (std::abs(det) > 1e-12) {
        auto back = [&](double a, double b) {
          a -= q[2], b -= q[5];
          return P(float((q[4] * a - q[1] * b) / det / k), float((-q[3] * a + q[0] * b) / det / k));
        };
        double a0 = 1e9, a1 = -1e9, b0 = 1e9, b1 = -1e9;
        for (double x : {0., 1.})
          for (double y : {0., 1.}) {
            double a = q[0] * x * k + q[1] * y * k + q[2], b = q[3] * x * k + q[4] * y * k + q[5];
            a0 = std::min(a0, a), a1 = std::max(a1, a), b0 = std::min(b0, b), b1 = std::max(b1, b);
          }
        int n = 0;
        for (double b = std::floor(b0 + 1e-6); b < b1 - 1e-6 && n < 900; ++b)
          for (double a = std::floor(a0 + 1e-6); a < a1 - 1e-6 && n < 900; ++a, ++n)
            dl->AddImageQuad(ImTextureRef(ImTextureID(backView_)), back(a, b + 1), back(a + 1, b + 1), back(a + 1, b), back(a, b), {0, 0}, {1, 0}, {1, 1}, {0, 1}, IM_COL32(255, 255, 255, 200));
      }
    }
  }
  for (int k = 0; k <= 10; ++k) {
    ImU32 c = k % 10 ? IM_COL32(255, 255, 255, 24) : IM_COL32(255, 255, 255, 170);
    dl->AddLine(P(k / 10.f, 0), P(k / 10.f, 1), c), dl->AddLine(P(0, k / 10.f), P(1, k / 10.f), c);
  }
  int under = -1, dot = -1;
  const ImVec2 mu = U(io.MousePos);
  std::size_t tris = 0;
  for (auto& f : l->faces) {
    const bool on = picked_.count(f.island) > 0;
    tris += f.tri.size() / 3;
    for (std::size_t t = 0; t + 2 < f.tri.size(); t += 3) {
      ImVec2 a = P(f.uv[f.tri[t] * 2], f.uv[f.tri[t] * 2 + 1]), b = P(f.uv[f.tri[t + 1] * 2], f.uv[f.tri[t + 1] * 2 + 1]), c = P(f.uv[f.tri[t + 2] * 2], f.uv[f.tri[t + 2] * 2 + 1]);
      dl->AddTriangleFilled(a, b, c, on ? IM_COL32(245, 150, 40, 110) : showPicture_ && backView_ ? IM_COL32(90, 150, 230, 26) : IM_COL32(90, 150, 230, 70));
      if (hov && ImTriangleContainsPoint(a, b, c, io.MousePos)) under = f.island;
    }
  }
  if (tris < 30000) {
    const auto& pts = pointsNow(l);
    border(*l, pts, [&](int a, int b, int island) {
      const auto &p = pts.at[std::size_t(a)], &q = pts.at[std::size_t(b)];
      dl->AddLine(P(p[0], p[1]), P(q[0], q[1]), picked_.count(island) ? IM_COL32(255, 190, 90, 255) : IM_COL32(20, 30, 50, 230), 1.5f * s);
    });
    if (mode_ == 3) {
      float near = 8 * s;
      for (std::size_t k = 0; k < pts.at.size(); ++k) {
        const ImVec2 q = P(pts.at[k][0], pts.at[k][1]);
        if (q.x < at.x || q.y < at.y || q.x > at.x + size.x || q.y > at.y + size.y) continue;
        const bool on = dots_.count(int(k)) > 0, pin = pins_.count(int(k)) > 0;
        dl->AddCircleFilled(q, (on || pin ? 3.5f : 2.f) * s, pin ? IM_COL32(230, 60, 50, 255) : on ? IM_COL32(255, 190, 90, 255) : IM_COL32(235, 235, 235, 220), 8);
        if (const float d = dist(q, io.MousePos); hov && d < near) near = d, dot = int(k);
      }
    }
  }
  if (hov && ImGui::IsMouseClicked(0)) {
    from_ = io.MousePos;
    if (mode_ == 3) {
      if (dot < 0) {
        if (!io.KeyShift && !io.KeyCtrl) dots_.clear();
        drag_ = 2;
      } else {
        if (io.KeyShift) dots_.insert(dot);
        else if (io.KeyCtrl) dots_.erase(dot);
        else if (!dots_.count(dot)) dots_ = {dot};
        if (dots_.count(dot)) {
          drag_ = 3, start_ = l, startPoints_ = pointsNow(l);
          doc_.begin("Move texture points");
        }
      }
    } else if (under >= 0) {
      if (io.KeyShift) picked_.insert(under);
      else if (io.KeyCtrl) picked_.erase(under);
      else if (!picked_.count(under)) picked_ = {under};
      if (picked_.count(under)) {
        drag_ = 1, start_ = l;
        doc_.begin("Move texture pieces");
      }
    } else {
      if (!io.KeyShift) picked_.clear();
      drag_ = 2;
    }
  }
  if (drag_ == 1) {
    const ImVec2 a = U(from_), b = mu;
    if (dist(from_, io.MousePos) > 2) {
      auto was = l;
      l = start_;
      double cx, cy;
      centre(cx, cy);
      l = was;
      const double t = std::atan2(b.y - cy, b.x - cx) - std::atan2(a.y - cy, a.x - cx);
      double turn = io.KeyShift ? std::round(t / (kPiM / 12)) * kPiM / 12 : t;
      const double ds = std::hypot(b.x - cx, b.y - cy) / std::max(1e-6, std::hypot(a.x - cx, a.y - cy));
      transform([&](float& u, float& v) {
        if (mode_ == 0) u += b.x - a.x, v += b.y - a.y;
        else if (mode_ == 1) {
          double x = u - cx, y = v - cy;
          u = float(cx + x * std::cos(turn) - y * std::sin(turn)), v = float(cy + x * std::sin(turn) + y * std::cos(turn));
        } else u = float(cx + (u - cx) * ds), v = float(cy + (v - cy) * ds);
      });
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) doc_.rollback(), drag_ = 0;
    else if (!ImGui::IsMouseDown(0)) doc_.commit(), drag_ = 0;
  } else if (drag_ == 3) {
    if (dist(from_, io.MousePos) > 2) {
      const ImVec2 a = U(from_);
      auto n = std::make_shared<UvLayout>(*start_);
      unwrap::movePoints(*n, startPoints_, {dots_.begin(), dots_.end()}, [&](float& u, float& v) { u += mu.x - a.x, v += mu.y - a.y; });
      store(n);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) doc_.rollback(), drag_ = 0;
    else if (!ImGui::IsMouseDown(0)) doc_.commit(), drag_ = 0;
  } else if (drag_ == 2) {
    drawPickBox(dl, from_, io.MousePos, false, ImGui::GetFontSize() / 15.f);  // both ways take the same points here
    if (!ImGui::IsMouseDown(0)) {
      ImVec2 a = U(from_);
      float x0 = std::min(a.x, mu.x), x1 = std::max(a.x, mu.x), y0 = std::min(a.y, mu.y), y1 = std::max(a.y, mu.y);
      if (mode_ == 3) {
        const auto& pts = pointsNow(l);
        for (std::size_t k = 0; k < pts.at.size(); ++k)
          if (pts.at[k][0] >= x0 && pts.at[k][0] <= x1 && pts.at[k][1] >= y0 && pts.at[k][1] <= y1) dots_.insert(int(k));
      } else
      for (auto& f : l->faces)
        for (std::size_t i = 0; i + 1 < f.uv.size(); i += 2)
          if (f.uv[i] >= x0 && f.uv[i] <= x1 && f.uv[i + 1] >= y0 && f.uv[i + 1] <= y1) picked_.insert(f.island);
      drag_ = 0;
    }
  }
  dl->PopClipRect();
  ImGui::End();
}

}  // namespace ak::app
