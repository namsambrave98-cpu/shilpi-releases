// Path tracing on the processor: see raytrace.hpp.
//
// The materials, textures and texture mapping mean the same as in shaders_material.hpp, so a
// picture looks like the Rendered view with true shadows, reflections and light from all round.
// What is used is textbook: a box tree split by surface area, the GGX model of rough reflection
// sampled by visible normals (Heitz), light sampled both ways and weighed (Veach), and an edge
// keeping wavelet filter against the last noise (Dammertz et al.).
#include <akriti/render/raytrace.hpp>

#include <akriti/blocks.hpp>
#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/mesh.hpp>
#include <akriti/pictures.hpp>
#include <akriti/procedural.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <numeric>
#include <thread>

namespace ak::render {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFar = 1e30f;

struct V {
  float x = 0, y = 0, z = 0;
  V() = default;
  V(float a, float b, float c) : x(a), y(b), z(c) {}
  explicit V(float a) : x(a), y(a), z(a) {}
  explicit V(const Vec3& v) : x(float(v.x)), y(float(v.y)), z(float(v.z)) {}
  V operator+(const V& o) const { return {x + o.x, y + o.y, z + o.z}; }
  V operator-(const V& o) const { return {x - o.x, y - o.y, z - o.z}; }
  V operator*(const V& o) const { return {x * o.x, y * o.y, z * o.z}; }
  V operator*(float k) const { return {x * k, y * k, z * k}; }
  V operator/(float k) const { return *this * (1 / k); }
  V operator-() const { return {-x, -y, -z}; }
  V& operator+=(const V& o) { return *this = *this + o; }
  V& operator*=(const V& o) { return *this = *this * o; }
  float dot(const V& o) const { return x * o.x + y * o.y + z * o.z; }
  V cross(const V& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
  float len() const { return std::sqrt(dot(*this)); }
  V unit() const { const float l = len(); return l > 0 ? *this / l : V{0, 0, 1}; }
  float top() const { return std::max(x, std::max(y, z)); }
  float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
Vec3 wide(const V& v) { return {v.x, v.y, v.z}; }
float lum(const V& c) { return c.dot({0.2126f, 0.7152f, 0.0722f}); }
V mix(const V& a, const V& b, float t) { return a * (1 - t) + b * t; }
float mix(float a, float b, float t) { return a * (1 - t) + b * t; }
float sq(float x) { return x * x; }
float clamp01(float x) { return std::clamp(x, 0.f, 1.f); }
float smooth(float a, float b, float x) { const float t = clamp01((x - a) / (b - a)); return t * t * (3 - 2 * t); }
V lin(const Color& c) { return V(lighting::linear(c)); }
void basis(const V& n, V& a, V& b) {
  const float s = std::copysign(1.f, n.z), k = -1 / (s + n.z), q = n.x * n.y * k;
  a = {1 + s * n.x * n.x * k, s * q, -s * n.x}, b = {q, s + n.y * n.y * k, -n.y};
}

// Random numbers: evenly spread over the passes of a pixel for the first questions, then plain ones.
struct Dice {
  std::uint64_t s;
  std::uint32_t pixel, pass;
  int dim = 0;
  Dice(std::uint32_t px, std::uint32_t n) : s((std::uint64_t(px) << 32 | n) * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull), pixel(px), pass(n) { raw(), raw(); }
  std::uint32_t raw() {
    const std::uint64_t old = s;
    s = old * 6364136223846793005ull + 1442695040888963407ull;
    const std::uint32_t x = std::uint32_t(((old >> 18) ^ old) >> 27), r = std::uint32_t(old >> 59);
    return (x >> r) | (x << ((32 - r) & 31));
  }
  float one() {
    if (dim >= 24) return float(raw() >> 8) * (1.f / 16777216.f);
    static const auto step = [] {
      // Powers of the root of x^25 = x + 1 spread points evenly in 24 dimensions (Roberts).
      std::array<double, 24> a{};
      double g = 1.03;
      for (int i = 0; i < 60; ++i) g = std::pow(1 + g, 1.0 / 25);
      for (int i = 0; i < 24; ++i) a[std::size_t(i)] = std::fmod(std::pow(1 / g, i + 1), 1.0);
      return a;
    }();
    std::uint32_t h = pixel * 0x9E3779B1u ^ std::uint32_t(dim) * 0x85EBCA77u;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
    const double v = std::fmod(h / 4294967296.0 + pass * step[std::size_t(dim++)], 1.0);
    return std::min(float(v), 0.99999994f);
  }
};

// ---- textures --------------------------------------------------------------------------------------

struct Image {
  int w = 1, h = 1, layers = 1, fullW = 1, fullH = 1;
  bool colour = false;                     // display colours, to be made linear
  std::vector<std::uint8_t> px;
  std::vector<float> bright;               // a panorama with its true light: red, green, blue
  void at(int x, int y, int layer, float out[4]) const {
    if (!bright.empty()) {
      const float* b = &bright[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 3];
      out[0] = b[0], out[1] = b[1], out[2] = b[2], out[3] = 1;
      return;
    }
    const std::uint8_t* p = &px[(std::size_t(layer) * std::size_t(h) + std::size_t(y)) * std::size_t(w) * 4 + std::size_t(x) * 4];
    static const auto table = [] {
      std::array<float, 256> t{};
      for (int i = 0; i < 256; ++i) t[std::size_t(i)] = i <= 10 ? i / 255.f / 12.92f : std::pow((i / 255.f + 0.055f) / 1.055f, 2.4f);
      return t;
    }();
    for (int k = 0; k < 4; ++k) out[k] = colour && k < 3 ? table[p[k]] : p[k] / 255.f;
  }
  std::array<float, 4> look(float u, float v, int layer) const {
    const float x = (u - std::floor(u)) * w - 0.5f, y = (v - std::floor(v)) * h - 0.5f;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    auto wrap = [](int i, int n) { i %= n; return i < 0 ? i + n : i; };
    std::array<float, 4> r{};
    for (int j = 0; j < 2; ++j)
      for (int i = 0; i < 2; ++i) {
        float c[4];
        at(wrap(x0 + i, w), wrap(y0 + j, h), std::min(layer, layers - 1), c);
        const float k = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
        for (int q = 0; q < 4; ++q) r[std::size_t(q)] += c[q] * k;
      }
    return r;
  }
};
using ImagePtr = std::shared_ptr<const Image>;

struct Slot {
  bool on = false;
  int kind = 0;                            // 0 pattern, 1 picture, 2 normal map
  TextureMap2D t;
  V a, b;
  float m[6] = {1, 0, 0, 0, 1, 0};
  bool real = false, hard = false;
  ImagePtr image;
};
struct Mat {
  V base{0.6f, 0.6f, 0.6f}, glow;
  float metal = 0, rough = 0.5f, f0 = 0.04f, opacity = 1, ior = 1.5f, coat = 0, coatRough = 0.05f, sheen = 0;
  bool unlit = false, glass = false;
  float specTint = 0, sheenTint = 0.7f, clarity = -1, soft = 0, brush = 0, brushTurn = 0;
  V inner{1, 1, 1};                        // the colour inside, for light that goes in and comes out again
  std::array<Slot, kTexSlots> tex;
  int pair = 0;                            // 1: a blend of two others, 2: one for each side
  std::uint32_t first = 0, second = 0;
  float mix = 0.5f;
  bool holes = false;                      // may let light through somewhere
};

struct Sticker {                           // a decal on a part
  Slot slot;
  TextureMapping place;
  Decal::Side side = Decal::Both;
};

struct Part {                              // one object, or a member of a block
  V origin;                                // mesh coordinates to the scene's: add this
  std::shared_ptr<const ObjectMapping> mapping;
  Plane frame, grain;
  bool mirrored = false, grainMirrored = false, closed = false;
  Vec3 meshOrigin;
  std::map<int, std::vector<float>> custom;   // channel number -> coordinates per corner, for mappings kept with the mesh
  mapping::SurfaceUv own;                  // the surface's own coordinates, when something needs them
  std::vector<std::uint32_t> index;
  std::vector<int> clips;                  // the planes that cut it
  bool casts = true, receives = true;      // shadows
  std::vector<Sticker> stickers;
};

struct Tri {
  V a, e1, e2;
  std::uint32_t part = 0, mat = 0, corner = 0;   // corner: three normals from here; also the part's triangle * 3
};

struct Node {
  float lo[3], hi[3];
  std::uint32_t first = 0, count = 0;      // count 0: children at first and first + 1
};

struct Lamp {                              // a light in the model
  LightSource::Kind kind;
  V at, dir, u, v, colour;                 // colour: what falls at 1 mm (or anywhere, for a direction)
  float cosRim = 0, cosFull = 0, size = 0, shadow = 1;
};

}  // namespace

struct RayScene {
  Vec3 centre;
  float size = 1;                          // of everything, mm
  std::vector<Part> parts;
  std::vector<Mat> mats;
  std::vector<Tri> tris;
  std::vector<V> normals;                  // three a triangle
  std::vector<std::uint32_t> local;        // for each triangle its number in its part
  std::vector<Node> nodes;
  struct Clip {
    V n;
    float d;
  };
  std::vector<Clip> clips;
  std::vector<Lamp> lamps;
  std::vector<std::uint32_t> glowing;      // triangles that shine
  std::vector<float> glowSum;
  V sunDir, sunColour;
  float sunCos = 0.99998f;
  lighting::Sun sun;
  lighting::Surroundings round;
  ImagePtr panorama;
  bool ground = false, groundPlain = false, groundShadow = false;
  float groundZ = 0;
  std::uint32_t groundMat = 0;
  Part groundPart;
  V fadeAt;
  float fade = 0;                          // a plain ground runs out into the background from here
  bool studio = true;
  // What is round it, as a table: for choosing where to look for light, and for speed.
  static constexpr int kW = 512, kH = 256;
  std::vector<V> env;
  std::vector<float> rows, cols;           // sums to choose by
  float envTotal = 0;

  V sky(const V& d) const {
    if (panorama) {
      const float t = float(-round.turn / 360);
      const auto c = panorama->look(std::atan2(d.x, d.y) / (2 * kPi) + 0.5f + t, std::acos(std::clamp(d.z, -1.f, 1.f)) / kPi, 0);
      return V{c[0], c[1], c[2]} * float(round.strength / 100);
    }
    const float x = (std::atan2(d.y, d.x) / (2 * kPi) + 0.5f) * kW - 0.5f, y = std::acos(std::clamp(d.z, -1.f, 1.f)) / kPi * kH - 0.5f;
    const int x0 = int(std::floor(x)), y0 = std::clamp(int(std::floor(y)), 0, kH - 1), y1 = std::min(y0 + 1, kH - 1);
    const float fx = x - x0, fy = std::clamp(y - y0, 0.f, 1.f);
    auto at = [&](int i, int j) { return env[std::size_t(j) * kW + std::size_t((i % kW + kW) % kW)]; };
    return mix(mix(at(x0, y0), at(x0 + 1, y0), fx), mix(at(x0, y1), at(x0 + 1, y1), fx), fy);
  }
  // Behind the model: the studio shows an even backdrop, the rest themselves.
  V behind(const V& d) const { return round.kind == lighting::Surroundings::Studio ? V{0.434f, 0.483f, 0.535f} * float(round.strength / 100) : sky(d); }
  float skyPdf(const V& d) const {
    if (envTotal <= 0) return 0;
    const int x = std::clamp(int((std::atan2(d.y, d.x) / (2 * kPi) + 0.5f) * kW), 0, kW - 1), y = std::clamp(int(std::acos(std::clamp(d.z, -1.f, 1.f)) / kPi * kH), 0, kH - 1);
    const float s = std::sin((y + 0.5f) / kH * kPi), row = rows[std::size_t(y)] - (y ? rows[std::size_t(y) - 1] : 0);
    const std::size_t k = std::size_t(y) * kW;
    const float cell = row > 0 ? row * (cols[k + std::size_t(x)] - (x ? cols[k + std::size_t(x) - 1] : 0)) : 0;
    return cell * kW * kH / (2 * kPi * kPi * std::max(s, 1e-4f));
  }
  V skySample(float a, float b, float& pdf) const {
    const auto r = std::lower_bound(rows.begin(), rows.end(), a);
    const int y = std::min(int(r - rows.begin()), kH - 1);
    const auto c0 = cols.begin() + std::ptrdiff_t(y) * kW, c = std::lower_bound(c0, c0 + kW, b);
    const int x = std::min(int(c - c0), kW - 1);
    const float before = y ? rows[std::size_t(y) - 1] : 0, left = x ? *(c0 + x - 1) : 0;
    const float fy = std::clamp((a - before) / std::max(rows[std::size_t(y)] - before, 1e-12f), 0.f, 1.f), fx = std::clamp((b - left) / std::max(*(c0 + x) - left, 1e-12f), 0.f, 1.f);
    const float ph = ((x + fx) / kW - 0.5f) * 2 * kPi, th = (y + fy) / kH * kPi, s = std::sin(th);
    const V d{std::cos(ph) * s, std::sin(ph) * s, std::cos(th)};
    pdf = skyPdf(d);
    return d;
  }
};

std::size_t triangleCount(const RayScene& s) { return s.tris.size(); }

namespace {

// ---- gathering --------------------------------------------------------------------------------------

ImagePtr imageOf(const Document& doc, const TextureMap2D& t, bool colour, std::map<std::string, ImagePtr>& kept, bool bright = false) {
  const std::string key = (t.pattern == TexturePattern::Image ? "file:" + t.image + "|" + pictures::adjustKey(t) : patternKey(t, 1024)) + (bright ? "b" : colour ? "c" : "g");
  if (auto it = kept.find(key); it != kept.end()) return it->second;
  auto im = std::make_shared<Image>();
  im->colour = colour && t.pattern == TexturePattern::Image;
  if (t.pattern == TexturePattern::Image) {
    const auto bytes = pictureBytes(doc, t.image);
    auto pic = bytes ? pictures::decode(*bytes) : std::nullopt;
    if (!pic) return kept[key] = nullptr;
    pictures::adjust(t, pic->rgba);
    im->w = im->fullW = pic->width, im->h = im->fullH = pic->height;
    im->px = std::move(pic->rgba);
    if (bright) im->bright = std::move(pic->light);
  } else {
    PatternImage p = makePattern(t, 1024);
    im->w = im->fullW = p.width, im->h = im->fullH = p.height, im->layers = p.layers, im->px = std::move(p.rgba);
  }
  return kept[key] = im;
}

Slot slotOf(const Document& doc, const TextureMap2D& t, TexSlot s, std::map<std::string, ImagePtr>& images) {
  Slot q;
  if (!t.active()) return q;
  q.t = t;
  q.image = imageOf(doc, t, s == TexSlot::Color || s == TexSlot::Emission, images);
  if (!q.image) return q;
  const double mm = units::mm(doc);
  q.t.depth /= mm;
  q.t.useAlpha = t.useAlpha || (t.mask && t.pattern == TexturePattern::Image);
  q.on = true, q.a = lin(t.a), q.b = lin(t.b), q.real = atRealSize(t);
  q.kind = t.pattern != TexturePattern::Image ? 0 : s == TexSlot::Bump && t.normalMap ? 2 : 1;
  q.hard = t.pattern == TexturePattern::Image || patternHasCells(t.pattern);
  double w, h, k[6];
  repeatSize(t, q.image->fullW, q.image->fullH, w, h);
  textureMatrix(t, w, h, k, mm);
  for (int i = 0; i < 6; ++i) q.m[i] = float(k[i]);
  return q;
}

Mat matOf(const Document& doc, const RenderMaterial& r, std::map<std::string, ImagePtr>& images) {
  Mat m;
  m.base = lin(r.base), m.metal = r.metallic, m.rough = r.roughness, m.f0 = 0.16f * r.reflectivity * r.reflectivity, m.opacity = r.opacity, m.ior = std::clamp(r.ior, 1.0f, 3.f);
  m.coat = r.clearcoat, m.coatRough = r.clearcoatRoughness, m.sheen = r.sheen, m.glow = lin(r.emission) * r.emissionStrength, m.unlit = r.unlit;
  m.specTint = clamp01(r.specularTint), m.sheenTint = clamp01(r.sheenTint), m.clarity = r.opacityRoughness;
  m.soft = clamp01(r.subsurface), m.inner = lin(r.subsurfaceColor), m.brush = r.unlit ? 0 : clamp01(r.anisotropy), m.brushTurn = r.anisotropyTurn;
  m.glass = r.opacity < 0.99f;
  // Clear glass has no milky body of its own; only what is meant to be half see-through keeps some.
  if (m.glass) m.opacity = smooth(0.35f, 1.f, r.opacity);
  for (int s = 0; s < kTexSlots; ++s) m.tex[std::size_t(s)] = slotOf(doc, r.tex[std::size_t(s)], TexSlot(s), images);
  m.holes = m.glass || m.tex[int(TexSlot::Opacity)].on || (m.tex[0].on && m.tex[0].t.useAlpha);
  return m;
}

// The material and what it is made of, in the table. Returns its place there.
std::uint32_t enter(const Document& doc, const MaterialPtr& r, std::vector<Mat>& mats, std::map<std::string, ImagePtr>& images, int depth = 0) {
  if (!r || depth > 6) {
    mats.push_back({});
    return std::uint32_t(mats.size() - 1);
  }
  Mat m;
  if (!r->isPair()) {
    m = matOf(doc, *r, images);
  } else {
    auto a = documentMaterial(doc, r->first), b = documentMaterial(doc, r->second);
    if (r->isBlend() && !a) std::swap(a, b);
    if (r->isBlend() && !b) b = a;
    m.pair = r->isBlend() ? 1 : 2, m.mix = clamp01(r->mix);
    m.first = enter(doc, a, mats, images, depth + 1), m.second = enter(doc, b, mats, images, depth + 1);
    m.tex[int(TexSlot::Opacity)] = r->isBlend() ? slotOf(doc, r->slot(TexSlot::Opacity), TexSlot::Opacity, images) : Slot{};
    m.holes = mats[m.first].holes || mats[m.second].holes;
    m.glow = mix(mats[m.first].glow, mats[m.second].glow, m.pair == 1 ? m.mix : 0.5f);   // so that it is looked for
  }
  mats.push_back(std::move(m));
  return std::uint32_t(mats.size() - 1);
}

// Fills in what mappings of a part need to be known per corner.
void prepare(Part& p, const std::vector<Mat>& mats, const Mat& m, const Object& o, const DisplayMesh& mesh) {
  if (m.pair) prepare(p, mats, mats[m.first], o, mesh), prepare(p, mats, mats[m.second], o, mesh);
  for (auto& s : m.tex) {
    if (!s.on || s.t.projection == TexProjection::Flat) continue;
    const TextureMapping* c = p.mapping ? p.mapping->channel(s.t.channel) : nullptr;
    if (s.t.projection == TexProjection::Box && !c) continue;
    if (!c || c->type == MappingType::Surface) {
      if (p.own.uv.empty()) p.own = mapping::surfaceCoordinates(o.shape, mesh);
    } else if ((c->type == MappingType::Custom || c->type == MappingType::Unwrap) && !p.custom.count(c->channel)) {
      p.custom[c->channel] = mapping::customCoordinates(o.shape, *c, mesh);
    }
  }
}

struct Builder {                           // the box tree
  std::vector<Tri>& t;
  std::vector<Node>& nodes;
  std::vector<V> lo, hi, mid;
  std::vector<std::uint32_t> order;
  Builder(std::vector<Tri>& tris, std::vector<Node>& n) : t(tris), nodes(n), lo(tris.size()), hi(tris.size()), mid(tris.size()), order(tris.size()) {
    std::iota(order.begin(), order.end(), 0u);
    for (std::size_t i = 0; i < t.size(); ++i) {
      const V b = t[i].a + t[i].e1, c = t[i].a + t[i].e2;
      lo[i] = {std::min({t[i].a.x, b.x, c.x}), std::min({t[i].a.y, b.y, c.y}), std::min({t[i].a.z, b.z, c.z})};
      hi[i] = {std::max({t[i].a.x, b.x, c.x}), std::max({t[i].a.y, b.y, c.y}), std::max({t[i].a.z, b.z, c.z})};
      mid[i] = (lo[i] + hi[i]) * 0.5f;
    }
    nodes.clear();
    if (t.empty()) return;
    nodes.reserve(t.size() * 2);
    nodes.push_back({});
    struct Job { std::uint32_t node, from, to; };
    std::vector<Job> todo{{0, 0, std::uint32_t(t.size())}};
    while (!todo.empty()) {
      const Job j = todo.back();
      todo.pop_back();
      V a(kFar), b(-kFar), ca(kFar), cb(-kFar);
      for (auto i = j.from; i < j.to; ++i) grow(a, b, lo[order[i]], hi[order[i]]), grow(ca, cb, mid[order[i]], mid[order[i]]);
      set(nodes[j.node], a, b);
      const std::uint32_t n = j.to - j.from;
      std::uint32_t cut = 0;
      if (n > 2) cut = split(j.from, j.to, a, b, ca, cb);
      if (!cut) {
        nodes[j.node].first = j.from, nodes[j.node].count = n;
        continue;
      }
      const std::uint32_t kid = std::uint32_t(nodes.size());
      nodes.push_back({}), nodes.push_back({});
      nodes[j.node].first = kid, nodes[j.node].count = 0;
      todo.push_back({kid, j.from, cut}), todo.push_back({kid + 1, cut, j.to});
    }
  }
  static void grow(V& a, V& b, const V& p, const V& q) {
    a = {std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)}, b = {std::max(b.x, q.x), std::max(b.y, q.y), std::max(b.z, q.z)};
  }
  static float area(const V& a, const V& b) {
    const V d = b - a;
    return d.x < 0 ? 0 : d.x * d.y + d.y * d.z + d.z * d.x;
  }
  static void set(Node& n, const V& a, const V& b) {
    for (int k = 0; k < 3; ++k) n.lo[k] = a[k], n.hi[k] = b[k];
  }
  std::uint32_t split(std::uint32_t from, std::uint32_t to, const V& a, const V& b, const V& ca, const V& cb) {
    constexpr int kBins = 16;
    const std::uint32_t n = to - from;
    float best = kFar;
    int axis = -1, at = 0;
    for (int k = 0; k < 3; ++k) {
      const float w = cb[k] - ca[k];
      if (w <= 0) continue;
      struct Bin { V a{kFar, kFar, kFar}, b{-kFar, -kFar, -kFar}; std::uint32_t n = 0; } bin[kBins];
      for (auto i = from; i < to; ++i) {
        auto& q = bin[std::min(kBins - 1, int((mid[order[i]][k] - ca[k]) / w * kBins))];
        grow(q.a, q.b, lo[order[i]], hi[order[i]]), ++q.n;
      }
      float right[kBins];
      V x(kFar), y(-kFar);
      std::uint32_t c = 0;
      for (int q = kBins - 1; q > 0; --q) grow(x, y, bin[q].a, bin[q].b), c += bin[q].n, right[q] = c ? area(x, y) * float(c) : kFar;
      x = V(kFar), y = V(-kFar), c = 0;
      for (int q = 0; q + 1 < kBins; ++q) {
        grow(x, y, bin[q].a, bin[q].b), c += bin[q].n;
        if (!c || c == n) continue;
        if (const float cost = area(x, y) * float(c) + right[q + 1]; cost < best) best = cost, axis = k, at = q;
      }
    }
    if (axis < 0) return n > 8 ? from + n / 2 : 0;           // all in one place
    if (best >= area(a, b) * float(n) && n <= 8) return 0;
    const float w = cb[axis] - ca[axis], c0 = ca[axis];
    const auto m = std::partition(order.begin() + from, order.begin() + to, [&](std::uint32_t i) { return std::min(kBins - 1, int((mid[i][axis] - c0) / w * kBins)) <= at; });
    const auto cut = std::uint32_t(m - order.begin());
    return cut == from || cut == to ? from + n / 2 : cut;
  }
};

}  // namespace

std::shared_ptr<const RayScene> gatherRays(const Document& doc, const RayGather& how) {
  auto sp = std::make_shared<RayScene>();
  RayScene& s = *sp;
  std::map<std::string, ImagePtr> images;
  std::map<std::string, std::uint32_t> matAt;   // material id, or "#" and a colour
  auto material = [&](const MaterialPtr& m, const Color& shown) {
    const std::string key = m ? m->id + "|" + m->name : "#" + shown.toHex();
    if (auto it = matAt.find(key); it != matAt.end()) return it->second;
    if (m) enter(doc, m, s.mats, images);
    else s.mats.push_back({}), s.mats.back().base = lin(shown);
    return matAt[key] = std::uint32_t(s.mats.size() - 1);
  };
  const auto planes = clip::active(doc, clip::kMaxPlanes, how.view);
  BBox box;
  std::vector<std::pair<ObjectPtr, std::shared_ptr<const DisplayMesh>>> all;
  if (how.objects)
    for (auto& [id, o] : doc.state().objects) {
      if (!doc.isVisible(*o, how.view) || o->light || clip::isClippingPlane(*o)) continue;
      auto take = [&](const ObjectPtr& p) {
        const GeomKind k = p->kind();
        if (k != GeomKind::Surface && k != GeomKind::PolySurface && k != GeomKind::Solid && k != GeomKind::Mesh) return;
        auto m = how.mesh && !o->block ? how.mesh(*p) : nullptr;
        if (!m) m = std::make_shared<DisplayMesh>(tessellate(p->shape));
        if (m->indices.empty()) return;
        box.add(m->box);
        all.push_back({p, m});
      };
      if (o->block) {
        for (auto& m : blocks::drawn(doc, *o))
          if (doc.isVisible(*m, how.view)) take(m);
      } else {
        take(o);
      }
    }
  s.centre = box.valid() ? box.center() : Vec3{};
  s.size = float(box.valid() ? std::max(box.diagonal(), 1.0) : 1000);
  for (auto& c : planes) s.clips.push_back({V(c.normal), float((c.origin - s.centre).dot(c.normal))});
  for (auto& [o, m] : all) {
    Part p;
    p.origin = V(m->origin - s.centre), p.meshOrigin = m->origin, p.mapping = o->mapping;
    p.casts = o->castsShadows, p.receives = o->receivesShadows;
    p.frame = o->mapping ? o->mapping->frame : Plane::worldXY(), p.mirrored = o->mapping && o->mapping->mirrored;
    p.grain = p.frame, p.grainMirrored = p.mirrored;
    if (o->mapping) p.grain = mapping::grainFrame(*o->mapping, p.grainMirrored);
    const auto k = o->kind();
    p.closed = k == GeomKind::Solid;
    if (k == GeomKind::Mesh)
      if (auto q = mesh::of(o->shape)) p.closed = mesh::closed(*q);
    for (std::size_t c = 0; c < planes.size(); ++c)
      if (clip::cuts(planes[c], *o)) p.clips.push_back(int(c));
    Color shown = how.arctic ? Color{235, 235, 235} : doc.displayColor(*o, how.view);
    if (int(shown.r) + shown.g + shown.b < 90) shown = Color{205, 205, 200};
    if (o->decals && !how.arctic)
      for (auto& d : *o->decals) {
        Sticker k{slotOf(doc, mapping::decalTexture(d), TexSlot::Color, images), mapping::decalMapping(d), d.side};
        if (!k.slot.on) continue;
        if (k.place.type == MappingType::Surface && p.own.uv.empty()) p.own = mapping::surfaceCoordinates(o->shape, *m);
        p.stickers.push_back(std::move(k));
      }
    std::map<std::uint32_t, std::uint32_t> byFace;
    const std::uint32_t part = std::uint32_t(s.parts.size());
    p.index = m->indices;
    for (std::size_t t = 0; t < m->triangleCount(); ++t) {
      const std::uint32_t face = t < m->triangleFace.size() ? m->triangleFace[t] : 0;
      auto it = byFace.find(face);
      if (it == byFace.end()) {
        const auto mt = how.arctic ? nullptr : o->faceMaterials.empty() || !face ? materialOf(doc, *o) : materialOfFace(doc, *o, face);
        it = byFace.emplace(face, material(mt, shown)).first;
        prepare(p, s.mats, s.mats[it->second], *o, *m);
      }
      auto corner = [&](int c) {
        const std::uint32_t i = m->indices[t * 3 + std::size_t(c)];
        return V{m->positions[i * 3], m->positions[i * 3 + 1], m->positions[i * 3 + 2]} + p.origin;
      };
      const V a = corner(0), b = corner(1), c = corner(2);
      if ((b - a).cross(c - a).len() <= 0) continue;
      s.tris.push_back({a, b - a, c - a, part, it->second, std::uint32_t(t)});
      for (int q = 0; q < 3; ++q) {
        const std::uint32_t i = m->indices[t * 3 + std::size_t(q)];
        s.normals.push_back({m->normals[i * 3], m->normals[i * 3 + 1], m->normals[i * 3 + 2]});
      }
    }
    s.parts.push_back(std::move(p));
  }
  {
    Builder b(s.tris, s.nodes);
    std::vector<Tri> t(s.tris.size());
    std::vector<V> n(s.normals.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
      t[i] = s.tris[b.order[i]];
      for (std::size_t q = 0; q < 3; ++q) n[i * 3 + q] = s.normals[b.order[i] * 3 + q];
    }
    s.tris = std::move(t), s.normals = std::move(n);
  }
  // What shines by itself is also looked for directly.
  float sum = 0;
  for (std::size_t i = 0; i < s.tris.size(); ++i) {
    const Mat& m = s.mats[s.tris[i].mat];
    if (m.unlit || (lum(m.glow) <= 1e-4f)) continue;
    sum += s.tris[i].e1.cross(s.tris[i].e2).len() * 0.5f * lum(m.glow);
    s.glowing.push_back(std::uint32_t(i)), s.glowSum.push_back(sum);
  }
  for (auto& o : how.arctic ? std::vector<ObjectPtr>{} : lighting::lights(doc)) {
    const auto q = lighting::read(*o);
    if (!q) continue;
    const auto& l = *o->light;
    Lamp k;
    k.kind = l.kind, k.at = V(q->at - s.centre), k.dir = V(q->dir), k.u = V(q->u), k.v = V(q->v), k.cosRim = float(q->cosRim), k.cosFull = float(q->cosFull), k.shadow = float(l.shadow / 100);
    k.colour = V(lighting::linear(l.color)) * float(2.4 * l.power / 100);
    if (l.kind != LightSource::Directional) k.colour = k.colour * float(l.reach * l.reach);
    k.size = float(l.reach) * 0.012f;      // lamps are not points: shadows soften
    s.lamps.push_back(k);
  }
  s.sun = how.sun ? *how.sun : lighting::sun(doc);
  if (how.arctic) s.sun.on = false;
  s.sunDir = V(lighting::towards(s.sun)).unit(), s.sunColour = V(lighting::sunColor(s.sun));
  s.round = how.arctic ? lighting::Surroundings{lighting::Surroundings::Plain, Color{235, 240, 245}} : lighting::surroundings(doc);
  if (s.round.kind == lighting::Surroundings::Picture) {
    TextureMap2D t;
    t.pattern = TexturePattern::Image, t.image = s.round.picture;
    s.panorama = imageOf(doc, t, true, images, true);
    if (!s.panorama) s.round.kind = lighting::Surroundings::Gradient;
  }
  // The table of light from all round.
  s.env.resize(std::size_t(RayScene::kW) * RayScene::kH), s.rows.assign(RayScene::kH, 0), s.cols.assign(s.env.size(), 0);
  float total = 0;
  for (int y = 0; y < RayScene::kH; ++y) {
    const float th = (y + 0.5f) / RayScene::kH * kPi, st = std::sin(th);
    float row = 0;
    for (int x = 0; x < RayScene::kW; ++x) {
      const float ph = ((x + 0.5f) / RayScene::kW - 0.5f) * 2 * kPi;
      const V d{std::cos(ph) * st, std::sin(ph) * st, std::cos(th)};
      const std::size_t k = std::size_t(y) * RayScene::kW + std::size_t(x);
      s.env[k] = s.panorama ? s.sky(d) : V(lighting::skyAt(s.round, s.sun, wide(d)));
      // The Rendered views take a paler, calmer light from the studio than it shows in a mirror.
      if (s.round.kind == lighting::Surroundings::Studio) s.env[k] = mix(V(lum(s.env[k])), s.env[k], 0.5f) * 0.6f;
      row += std::max(lum(s.env[k]), 0.f) * st;
      s.cols[k] = row;
    }
    for (int x = 0; x < RayScene::kW && row > 0; ++x) s.cols[std::size_t(y) * RayScene::kW + std::size_t(x)] /= row;
    total += row, s.rows[std::size_t(y)] = total;
  }
  for (auto& r : s.rows)
    if (total > 0) r /= total;
  s.envTotal = total;
  const auto g = lighting::ground(doc);
  if (g.on && box.valid()) {
    s.ground = true, s.groundShadow = g.shadowOnly;
    s.groundZ = float((g.automatic ? box.min.z : g.height) - s.centre.z) - (g.automatic ? s.size * 2e-5f : 0);
    const auto m = g.material.empty() || how.arctic ? nullptr : documentMaterial(doc, g.material);
    s.groundPlain = !m, s.fade = s.size * 3, s.fadeAt = V{0, 0, 0};
    if (m) enter(doc, m, s.mats, images);
    else s.mats.push_back({}), s.mats.back().base = {0.49f, 0.47f, 0.44f}, s.mats.back().rough = 0.9f, s.mats.back().f0 = 0.02f;
    s.groundMat = std::uint32_t(s.mats.size() - 1);
    s.groundPart.frame = s.groundPart.grain = Plane::worldXY(), s.groundPart.closed = true;
    s.groundPart.meshOrigin = s.centre;
  }
  return sp;
}

namespace {

// ---- hits -------------------------------------------------------------------------------------------

struct Ray3 {
  V o, d;
  float most = kFar;
};
struct Hit {
  float t = kFar, u = 0, v = 0;
  std::uint32_t tri = ~0u;                 // ~1: the ground
  bool any() const { return tri != ~0u; }
};
constexpr std::uint32_t kGround = ~1u;

bool cutAway(const RayScene& s, const Part& p, const V& at) {
  for (int c : p.clips)
    if (at.dot(s.clips[std::size_t(c)].n) > s.clips[std::size_t(c)].d) return true;
  return false;
}

template <bool kAnyHit>
bool walk(const RayScene& s, const Ray3& r, Hit& h) {
  if (s.nodes.empty()) return false;
  const V inv{1 / (std::abs(r.d.x) > 1e-20f ? r.d.x : std::copysign(1e-20f, r.d.x)), 1 / (std::abs(r.d.y) > 1e-20f ? r.d.y : std::copysign(1e-20f, r.d.y)), 1 / (std::abs(r.d.z) > 1e-20f ? r.d.z : std::copysign(1e-20f, r.d.z))};
  auto enter = [&](const Node& n) {
    const float ax = (n.lo[0] - r.o.x) * inv.x, bx = (n.hi[0] - r.o.x) * inv.x, ay = (n.lo[1] - r.o.y) * inv.y, by = (n.hi[1] - r.o.y) * inv.y, az = (n.lo[2] - r.o.z) * inv.z, bz = (n.hi[2] - r.o.z) * inv.z;
    const float t0 = std::max({std::min(ax, bx), std::min(ay, by), std::min(az, bz), 0.f}), t1 = std::min({std::max(ax, bx), std::max(ay, by), std::max(az, bz), h.t});
    return t0 <= t1 * 1.0000004f ? t0 : kFar;
  };
  std::uint32_t stack[96];
  int n = 0;
  if (enter(s.nodes[0]) == kFar) return false;
  std::uint32_t at = 0;
  for (;;) {
    const Node& q = s.nodes[at];
    if (q.count) {
      for (std::uint32_t i = q.first; i < q.first + q.count; ++i) {
        const Tri& t = s.tris[i];
        const V p = r.d.cross(t.e2);
        const float det = t.e1.dot(p);
        if (det == 0) continue;
        const float k = 1 / det;
        const V w = r.o - t.a;
        const float u = w.dot(p) * k;
        if (u < 0 || u > 1) continue;
        const V c = w.cross(t.e1);
        const float v = r.d.dot(c) * k;
        if (v < 0 || u + v > 1) continue;
        const float d = t.e2.dot(c) * k;
        if (d <= 0 || d >= h.t) continue;
        if (!s.parts[t.part].clips.empty() && cutAway(s, s.parts[t.part], r.o + r.d * d)) continue;
        if (kAnyHit) {
          if (!s.parts[t.part].casts) continue;
          const Mat& m = s.mats[t.mat];
          if (!m.holes) return true;
        }
        h.t = d, h.u = u, h.v = v, h.tri = i;
      }
    } else {
      const std::uint32_t a = q.first, b = a + 1;
      const float da = enter(s.nodes[a]), db = enter(s.nodes[b]);
      if (da != kFar && db != kFar) {
        at = da <= db ? a : b;
        if (n < 96) stack[n++] = da <= db ? b : a;
        continue;
      }
      if (da != kFar) { at = a; continue; }
      if (db != kFar) { at = b; continue; }
    }
    if (!n) break;
    at = stack[--n];
  }
  return h.any();
}

Hit nearest(const RayScene& s, const Ray3& r) {
  Hit h;
  h.t = r.most;
  walk<false>(s, r, h);
  if (s.ground && std::abs(r.d.z) > 1e-7f) {
    const float t = (s.groundZ - r.o.z) / r.d.z;
    if (t > 0 && t < h.t) h.t = t, h.tri = kGround;
  }
  if (!h.any()) h.t = kFar;
  return h;
}

// ---- what a surface is like where it was hit -----------------------------------------------------------

struct Surface {
  V p, ng, n;                              // the side turned to the ray
  bool inside = false;                     // the ray came from behind
  V base, glow;
  float metal = 0, rough = 0.5f, f0 = 0.04f, opacity = 1, ior = 1.5f, coat = 0, coatRough = 0.05f, sheen = 0;
  float specTint = 0, sheenTint = 0.7f, clarity = 0.5f, brush = 0;
  V along{1, 0, 0};                        // the way it is brushed
  bool unlit = false, glass = false, solid = false;
  bool takesShadows = true;
};

struct At {                                // for textures
  const Part* part;
  Vec3 p;                                  // in the model
  V n;
  std::uint32_t tri = ~0u;                 // in the part
  float u = 0, v = 0;
};

int boxSide(const V& n) {
  const V a{std::abs(n.x), std::abs(n.y), std::abs(n.z)};
  int axis = a.x >= a.y * 0.9999f ? 0 : 1;
  if (a.z > std::max(a.x, a.y) * 1.0001f) axis = 2;
  return 2 * axis + (n[axis] < 0 ? 1 : 2);
}
void onSide(int side, const Vec3& r, float& u, float& v) {
  switch (side) {
    case 1: u = float(-r.y), v = float(r.z); break;
    case 2: u = float(r.y), v = float(r.z); break;
    case 3: u = float(r.x), v = float(r.z); break;
    case 4: u = float(-r.x), v = float(r.z); break;
    case 5: u = float(-r.x), v = float(r.y); break;
    default: u = float(r.x), v = float(r.y);
  }
}

struct Look {
  V c;
  float alpha = 1, rough = 0, height = 0, amount = 0;
  V tilt;
};

// Where in the image a place on the part is: in one place, or for the box style in up to three.
struct Spot {
  float a[3] = {}, b[3] = {}, w[3] = {0, 0, 1};
  int layer[3] = {};
  int count = 1;
};
Spot spotAt(const Slot& s, const At& h, const TextureMapping* by = nullptr) {
  Spot o;
  const TextureMapping* c = by ? by : s.t.projection == TexProjection::Flat || !h.part->mapping ? nullptr : h.part->mapping->channel(s.t.channel);
  float u[3] = {}, v[3] = {};
  auto &w = o.w;
  auto &layer = o.layer;
  auto &count = o.count;
  if (s.t.projection == TexProjection::Channel || (s.t.projection == TexProjection::Box && c)) {
    auto between = [&](const std::vector<float>& q, float& x, float& y) {
      if (h.tri == ~0u || h.tri * 3 + 2 >= h.part->index.size()) return;
      const std::uint32_t a = h.part->index[h.tri * 3], b = h.part->index[h.tri * 3 + 1], d = h.part->index[h.tri * 3 + 2];
      if (std::max({a, b, d}) * 2 + 1 >= q.size()) return;
      const float k = 1 - h.u - h.v;
      x = q[a * 2] * k + q[b * 2] * h.u + q[d * 2] * h.v, y = q[a * 2 + 1] * k + q[b * 2 + 1] * h.u + q[d * 2 + 1] * h.v;
    };
    float x = 0, y = 0;
    if (!c || c->type == MappingType::Surface) {
      if (h.tri == ~0u) x = float(h.p.x), y = float(h.p.y);
      else between(h.part->own.uv, x, y);
      if (c) {
        const Vec3 q = mapping::adjust(*c, {x, y, 0});
        x = float(q.x), y = float(q.y);
      }
      if (s.real && h.tri != ~0u && h.tri * 3 + 2 < h.part->index.size()) {
        // Real lengths differ from face to face: found from the two kept forms, as in the views.
        const auto &uv = h.part->own.uv, &mm = h.part->own.mm;
        float top[4] = {};
        for (std::uint32_t k = 0; k < 3; ++k) {
          const std::size_t i = std::size_t(h.part->index[h.tri * 3 + k]) * 2;
          if (i + 1 >= uv.size() || i + 1 >= mm.size()) continue;
          for (std::size_t j = 0; j < 2; ++j) top[j] = std::max(top[j], std::abs(uv[i + j])), top[j + 2] = std::max(top[j + 2], std::abs(mm[i + j]));
        }
        x *= top[2] / std::max(top[0], 1e-9f), y *= top[3] / std::max(top[1], 1e-9f);
      }
    } else if (c->type == MappingType::Custom || c->type == MappingType::Unwrap) {
      if (auto it = h.part->custom.find(c->channel); it != h.part->custom.end()) between(it->second, x, y);
      const Vec3 q = mapping::adjust(*c, {x, y, 0});
      const double unit = s.real ? c->layout ? c->layout->mmPerUnit : c->size.x : 1;
      x = float(q.x * unit), y = float(q.y * unit);
    } else {
      int side = 1;
      const Vec3 q = mapping::adjust(*c, mapping::evaluate(*c, h.p, wide(h.n), &side));
      double mu = 1, mv = 1;
      if (s.real) mapping::unitSize(*c, side, mu, mv);
      x = float(q.x * mu), y = float(q.y * mv);
    }
    u[0] = x, v[0] = y, w[0] = 1;
  } else {
    const bool grain = s.t.alongGrain;
    const Plane& f = grain ? h.part->grain : h.part->frame;
    const Vec3 z = f.normal() * ((grain ? h.part->grainMirrored : h.part->mirrored) ? -1.0 : 1.0), d = h.p - f.origin;
    const Vec3 r{d.dot(f.xAxis), d.dot(f.yAxis), d.dot(z)};
    const V n{float(wide(h.n).dot(f.xAxis)), float(wide(h.n).dot(f.yAxis)), float(wide(h.n).dot(z))};
    if (s.t.projection == TexProjection::Flat) {
      u[0] = float(r.x), v[0] = float(r.y), w[0] = 1;
    } else {
      count = 3;
      if (s.hard) {
        const int side = boxSide(n);
        w[0] = side <= 2, w[1] = side == 3 || side == 4, w[2] = side >= 5;
      } else {
        w[0] = std::pow(std::abs(n.x), 14.f), w[1] = std::pow(std::abs(n.y), 14.f), w[2] = std::pow(std::abs(n.z), 14.f);
        const float t = std::max(w[0] + w[1] + w[2], 1e-9f);
        float left = 0;
        for (float& q : w) q = std::max(q / t - 0.04f, 0.f), left += q;
        for (float& q : w) q /= std::max(left, 1e-9f);
      }
      for (int k = 0; k < 3; ++k) {
        onSide(2 * k + (n[k] < 0 ? 1 : 2), r, u[k], v[k]);
        layer[k] = grain && k == 0 && s.image->layers > 1 ? 1 : 0;
      }
    }
  }
  for (int k = 0; k < count; ++k) o.a[k] = s.m[0] * u[k] + s.m[1] * v[k] + s.m[2], o.b[k] = s.m[3] * u[k] + s.m[4] * v[k] + s.m[5];
  return o;
}

// One place of a texture. For normal maps, `step` holds four places near by, along the surface's x and y, to find the image's own directions with.
Look lookAt(const Slot& s, const At& h, bool bump, const TextureMapping* by = nullptr, const Spot* step = nullptr) {
  Look out;
  const Spot at = spotAt(s, h, by);
  const auto &w = at.w;
  const auto &layer = at.layer;
  const int count = at.count;
  const float px = 1.f / float(s.image->w), py = 1.f / float(s.image->h);
  auto texel = [&](int k, float& inside) {
    float a = at.a[k], b = at.b[k];
    if (s.t.mirror) {
      a -= 2 * std::floor(a * 0.5f), b -= 2 * std::floor(b * 0.5f);
      if (a > 1) a = 2 - a;
      if (b > 1) b = 2 - b;
    }
    if (!s.t.repeat) {
      if (a < 0 || a > 1 || b < 0 || b > 1) inside = 0;
      a = std::clamp(a, px * 0.5f, 1 - px * 0.5f), b = std::clamp(b, py * 0.5f, 1 - py * 0.5f);
    }
    if (!s.t.smooth) a = (std::floor(a / px) + 0.5f) * px, b = (std::floor(b / py) + 0.5f) * py;
    return s.image->look(a, 1 - b, layer[k]);
  };
  for (int k = 0; k < count; ++k) {
    if (w[k] <= 0) continue;
    float inside = 1;
    const auto q = texel(k, inside);
    if (bump) {
      if (s.kind == 2) {
        // The nearer step of the two: one of them may cross a seam.
        auto grow = [&](int one, int two, const float (Spot::*c)[3]) {
          const float f = (step[one].*c)[k] - (at.*c)[k], g = (at.*c)[k] - (step[two].*c)[k];
          return std::abs(f) < std::abs(g) ? f : g;
        };
        const float ax = grow(0, 1, &Spot::a), ay = grow(2, 3, &Spot::a), bx = grow(0, 1, &Spot::b), by = grow(2, 3, &Spot::b);
        const float turn = ax * by - ay * bx < 0 ? -1.f : 1.f;
        const V T = V{by, -bx, 0} * turn, B = V{-ay, ax, 0} * turn;   // where u grows and v stays, and the other way
        if (T.dot(T) <= 0 || B.dot(B) <= 0) continue;
        out.tilt += (T.unit() * (q[0] * 2 - 1) + B.unit() * (q[1] * 2 - 1)) * (w[k] * inside / std::max(q[2] * 2 - 1, 0.1f));
      } else {
        float g = s.kind == 0 ? q[1] : lum({q[0], q[1], q[2]});
        if (s.t.invert) g = 1 - g;
        out.height += w[k] * g * inside;
      }
      continue;
    }
    if (s.kind == 0) {
      const float t = s.t.invert ? 1 - q[0] : q[0];
      out.c += mix(s.a, s.b, t) * (w[k] * (1 + 0.35f * (q[3] * 2 - 1)));
      out.rough += w[k] * (q[2] - 0.502f);
    } else {
      V x{q[0], q[1], q[2]};
      if (s.t.grayscale) x = V(lum(x));
      if (s.t.invert) x = V(1) - x;
      out.c += x * w[k];
      out.alpha += w[k] * (s.t.useAlpha ? q[3] - 1 : 0);
    }
    out.amount += w[k] * inside * float(std::clamp(s.t.amount, 0.0, 1.0));
  }
  return out;
}

// Four places near by, one step each way along x and y.
struct Around {
  At at[4];
  Around(const RayScene& s, const At& at0, std::uint32_t tri, const V& x, const V& y, float e) {
    const V to[4] = {x * e, x * -e, y * e, y * -e};
    for (int k = 0; k < 4; ++k) {
      at[k] = at0;
      at[k].p += wide(to[k]);
      if (tri == kGround) continue;
      // Coordinates kept with the mesh move with u and v.
      const Tri& t = s.tris[tri];
      const V n = t.e1.cross(t.e2);
      const float q = 1 / std::max(n.dot(n), 1e-30f);
      at[k].u += to[k].cross(t.e2).dot(n) * q, at[k].v += t.e1.cross(to[k]).dot(n) * q;
    }
  }
};

// The look of a material at a place, with its own normal in o.n.
void skin(const RayScene& s, const Mat& m, const At& at, std::uint32_t tri, Surface& o) {
  if (m.pair == 2) return skin(s, s.mats[o.inside ? m.second : m.first], at, tri, o);
  if (m.pair == 1) {
    float k = m.mix;
    if (const Slot& q = m.tex[int(TexSlot::Opacity)]; q.on) {
      const Look l = lookAt(q, at, false);
      k *= mix(1.f, lum(l.c), clamp01(l.amount));
    }
    k = clamp01(k);
    if (k <= 0) return skin(s, s.mats[m.first], at, tri, o);
    if (k >= 1) return skin(s, s.mats[m.second], at, tri, o);
    Surface a = o, b = o;
    skin(s, s.mats[m.first], at, tri, a), skin(s, s.mats[m.second], at, tri, b);
    for (Surface* q : {&a, &b})   // flat, without light: as if it glowed
      if (q->unlit && a.unlit != b.unlit) q->glow += q->base, q->base = {}, q->f0 = 0, q->metal = 0, q->coat = 0, q->unlit = false;
    o = k < 0.5f ? a : b;
    o.base = mix(a.base, b.base, k), o.glow = mix(a.glow, b.glow, k), o.n = mix(a.n, b.n, k).unit();
    for (float Surface::*f : {&Surface::metal, &Surface::rough, &Surface::f0, &Surface::opacity, &Surface::ior, &Surface::coat, &Surface::coatRough, &Surface::sheen, &Surface::specTint, &Surface::sheenTint, &Surface::clarity, &Surface::brush})
      o.*f = mix(a.*f, b.*f, k);
    o.glass = a.glass || b.glass;
    return;
  }
  o.base = m.base, o.glow = m.glow, o.metal = m.metal, o.rough = m.rough, o.f0 = m.f0, o.opacity = m.opacity, o.ior = m.ior;
  o.coat = m.coat, o.coatRough = m.coatRough, o.sheen = m.sheen, o.unlit = m.unlit, o.glass = m.glass;
  o.specTint = m.specTint, o.sheenTint = m.sheenTint, o.brush = m.brush;
  for (int k = 0; k < kTexSlots; ++k) {
    const Slot& q = m.tex[std::size_t(k)];
    if (!q.on || k == int(TexSlot::Bump)) continue;
    const Look l = lookAt(q, at, false);
    if (k == int(TexSlot::Color)) o.base = mix(o.base, l.c, clamp01(l.amount)), o.opacity *= mix(1.f, clamp01(l.alpha), clamp01(float(q.t.amount))), o.rough += l.rough * l.amount;
    else if (k == int(TexSlot::Roughness)) o.rough = mix(o.rough, lum(l.c), l.amount);
    else if (k == int(TexSlot::Metallic)) o.metal = mix(o.metal, lum(l.c), l.amount);
    else if (k == int(TexSlot::Opacity)) o.opacity *= mix(1.f, lum(l.c), l.amount);
    else o.glow = mix(o.glow, l.c * std::max(1.f, lum(o.glow)), l.amount);
  }
  // Light that goes in comes out in the colour inside.
  o.base = mix(o.base, m.inner, m.soft);
  o.clarity = m.clarity < 0 ? o.rough : m.clarity;
  if (m.brush > 0) {
    V x = V(at.part->grain.xAxis);
    x = x - o.n * x.dot(o.n);
    if (x.dot(x) < 1e-4f) x = V(at.part->grain.yAxis), x = x - o.n * x.dot(o.n);
    x = x.unit();
    const float q = m.brushTurn * 2 * kPi;
    o.along = x * std::cos(q) + o.n.cross(x) * std::sin(q);
  }
  if (const Slot& b = m.tex[int(TexSlot::Bump)]; b.on) {
    V x, y;
    basis(o.n, x, y);
    // Steps of one pixel of the picture, or about.
    const float per = std::max(std::hypot(b.m[0], b.m[3]), 1e-9f) * float(b.image->w);
    const float e = std::clamp(b.real ? 1.5f / per : s.size * 1e-4f, s.size * 1e-7f, s.size * 0.01f);
    const Around q(s, at, tri, x, y, e);
    if (b.kind == 2) {
      Spot near[4];
      for (int k = 0; k < 4; ++k) near[k] = spotAt(b, q.at[k]);
      const Look l = lookAt(b, at, true, nullptr, near);
      o.n = (o.n + (x * l.tilt.x + y * l.tilt.y) * float(b.t.amount)).unit();
    } else {
      const float k = float(b.t.depth * b.t.amount) / (2 * e);
      const float gx = (lookAt(b, q.at[0], true).height - lookAt(b, q.at[1], true).height) * k, gy = (lookAt(b, q.at[2], true).height - lookAt(b, q.at[3], true).height) * k;
      o.n = (o.n - x * gx - y * gy).unit();
    }
  }
}

Surface surfaceAt(const RayScene& s, const Ray3& r, const Hit& h) {
  Surface o;
  o.p = r.o + r.d * h.t;
  const Mat* m;
  At at;
  V ns;
  if (h.tri == kGround) {
    m = &s.mats[s.groundMat];
    o.ng = ns = {0, 0, 1};
    o.p.z = s.groundZ;
    at.part = &s.groundPart;
    at.p = s.centre + wide(o.p);
    o.solid = true;
  } else {
    const Tri& t = s.tris[h.tri];
    m = &s.mats[t.mat];
    o.ng = t.e1.cross(t.e2).unit();
    const V* n = &s.normals[std::size_t(h.tri) * 3];
    ns = (n[0] * (1 - h.u - h.v) + n[1] * h.u + n[2] * h.v).unit();
    if (ns.dot(o.ng) < 0) o.ng = -o.ng;    // the corners know which side is out
    at.part = &s.parts[t.part];
    o.takesShadows = at.part->receives;
    at.p = s.centre + wide(o.p);
    at.tri = t.corner, at.u = h.u, at.v = h.v;
    o.solid = at.part->closed;
  }
  at.n = ns;
  o.inside = o.ng.dot(r.d) > 0;
  o.n = ns;
  skin(s, *m, at, h.tri, o);
  for (auto& d : at.part->stickers) {
    if (d.side != Decal::Both && d.place.type != MappingType::Surface) {
      V to = V(d.place.frame.normal()) * (d.place.size.z < 0 ? -1.f : 1.f);
      if (d.place.type != MappingType::Planar) {
        const Vec3 q = at.p - d.place.frame.origin;
        to = V(d.place.type == MappingType::Spherical ? q : q - d.place.frame.normal() * q.dot(d.place.frame.normal()));
      }
      if ((ns.dot(to) > 0) != (d.side == Decal::Forward)) continue;
    }
    const Look l = lookAt(d.slot, at, false, &d.place);
    const float k = clamp01(l.amount) * clamp01(l.alpha);
    if (k <= 0.004f) continue;
    if (o.unlit) { o.base = mix(o.base, l.c, k); continue; }
    o.base = mix(o.base, l.c, k), o.metal *= 1 - k, o.opacity = mix(o.opacity, 1.f, k), o.glow = o.glow * (1 - k);
  }
  ns = o.n;
  if (o.inside) o.ng = -o.ng, ns = -ns;
  const V v = -r.d;
  if (const float c = ns.dot(v); c < 0.02f) ns = (ns + v * (0.02f - c)).unit();
  o.n = ns;
  o.rough = std::clamp(o.rough, 0.02f, 1.f), o.metal = clamp01(o.metal), o.opacity = clamp01(o.opacity);
  o.base = {clamp01(o.base.x), clamp01(o.base.y), clamp01(o.base.z)};
  return o;
}

// ---- reflection ----------------------------------------------------------------------------------------

float ggxD(float nh, float a) { const float a2 = a * a, d = nh * nh * (a2 - 1) + 1; return a2 / (kPi * d * d); }
// The same for a brushed surface, whose highlights are stretched: roughness along x and along y.
float ggxD(const V& h, float ax, float ay) { const float q = sq(h.x / ax) + sq(h.y / ay) + h.z * h.z; return 1 / (kPi * ax * ay * q * q); }
float ggxG1(const V& v, float ax, float ay) { return 2 * v.z / (v.z + std::sqrt(sq(ax * v.x) + sq(ay * v.y) + v.z * v.z)); }
float ggxG1(float n, float a) { const float a2 = a * a; return 2 * n / (n + std::sqrt(a2 + (1 - a2) * n * n)); }
float fresnel(float c) { return std::pow(clamp01(1 - c), 5.f); }
// A visible facet for a view direction (both about the normal +z).
V facet(const V& v, float ax, float ay, float r1, float r2) {
  const V h = V{ax * v.x, ay * v.y, v.z}.unit();
  const float l = h.x * h.x + h.y * h.y;
  const V t1 = l > 0 ? V{-h.y, h.x, 0} / std::sqrt(l) : V{1, 0, 0}, t2 = h.cross(t1);
  const float r = std::sqrt(r1), ph = 2 * kPi * r2, x = r * std::cos(ph), s = 0.5f * (1 + h.z), y = (1 - s) * std::sqrt(std::max(0.f, 1 - x * x)) + s * r * std::sin(ph);
  const V n = t1 * x + t2 * y + h * std::sqrt(std::max(0.f, 1 - x * x - y * y));
  return V{ax * n.x, ay * n.y, std::max(0.f, n.z)}.unit();
}
V facet(const V& v, float a, float r1, float r2) { return facet(v, a, a, r1, r2); }

struct Bsdf {                              // everything but what goes through
  const Surface& s;
  V x, y, v;
  V f0, body;
  float a, ax, ay, ca, nv, pSpec, pCoat, coatF;
  Bsdf(const Surface& q, const V& view) : s(q) {
    if (s.brush > 0) x = (s.along - s.n * s.along.dot(s.n)).unit(), y = s.n.cross(x);
    else basis(s.n, x, y);
    v = {view.dot(x), view.dot(y), view.dot(s.n)};
    nv = std::max(v.z, 1e-3f);
    f0 = mix(mix(V(1), s.base / std::max(lum(s.base), 1e-4f), s.specTint) * s.f0, s.base, s.metal), body = s.base * (1 - s.metal);
    a = std::max(s.rough * s.rough, 0.0012f), ca = std::max(s.coatRough * s.coatRough, 0.0012f);
    const float stretch = std::sqrt(1 - 0.9f * s.brush);
    ax = std::max(a / stretch, 0.0012f), ay = std::max(a * stretch, 0.0012f);
    const float fr = lum(f0 + (V(std::max(1 - s.rough, f0.top())) - f0) * fresnel(nv)), bd = lum(body);
    coatF = s.coat > 0 ? (0.04f + 0.96f * fresnel(nv)) * s.coat : 0;
    pCoat = coatF > 0 ? std::clamp(coatF, 0.1f, 0.9f) : 0;
    pSpec = std::clamp(fr / std::max(fr + bd * (1 - fr), 1e-6f), 0.08f, bd > 0 ? 0.92f : 1.f);
  }
  // Value times the cosine, and how likely `sample` is to give this direction.
  V eval(const V& to, float& pdf) const {
    const V l{to.dot(x), to.dot(y), to.dot(s.n)};
    pdf = 0;
    if (l.z <= 0) return {};
    const V h = (l + v).unit();
    const float vh = std::max(v.dot(h), 1e-4f), g1 = ggxG1({v.x, v.y, nv}, ax, ay), d = ggxD(h, ax, ay);
    const V f = f0 + (V(1) - f0) * fresnel(vh);
    V out = f * (d * g1 * ggxG1(l, ax, ay) / (4 * nv));
    const V share = f0 + (V(std::max(1 - s.rough, f0.top())) - f0) * fresnel(nv);
    out += body * (V(1) - share) * (l.z / kPi);
    if (s.sheen > 0) out += mix(V(1), s.base, s.sheenTint) * (s.sheen * 0.5f * std::pow(1 - nv, 3.f) * l.z / kPi);
    float p = pSpec * d * g1 / (4 * nv) + (1 - pSpec) * l.z / kPi;
    if (s.coat > 0) {
      const float cd = ggxD(h.z, ca), cg = ggxG1(nv, ca), cf = (0.04f + 0.96f * fresnel(vh)) * s.coat;
      out = out * (1 - coatF) + V(cf * cd * cg * ggxG1(l.z, ca) / (4 * nv));
      p = pCoat * cd * cg / (4 * nv) + (1 - pCoat) * p;
    }
    pdf = p;
    return out;
  }
  V sample(Dice& r) const {
    const float pick = r.one(), r1 = r.one(), r2 = r.one();
    V l;
    const bool coat = pick < pCoat;
    const float k = coat ? 0 : (pick - pCoat) / std::max(1 - pCoat, 1e-6f);
    if (coat || k < pSpec) {
      const V h = facet({v.x, v.y, nv}, coat ? ca : ax, coat ? ca : ay, r1, r2);
      l = h * (2 * h.dot(v)) - v;
    } else {
      const float q = std::sqrt(r1), ph = 2 * kPi * r2;
      l = {q * std::cos(ph), q * std::sin(ph), std::sqrt(std::max(0.f, 1 - r1))};
    }
    return (x * l.x + y * l.y + s.n * l.z).unit();
  }
};

float power(float a, float b) { return a <= 0 ? 0 : sq(a) / (sq(a) + sq(b)); }

struct Tracer {
  const RayScene& s;
  int bounces;
  float eps;

  V lift(const V& p, const V& n) const { return p + n * eps; }

  // How much light gets from one place to another: through glass it is tinted.
  V open(const V& from, const V& to, float dist) const {
    Ray3 r{from, to, dist};
    V left(1);
    if (s.ground && to.z < -1e-6f && from.z > s.groundZ && (s.groundZ - from.z) / to.z < dist && !s.groundShadow) return {};
    for (int k = 0; k < 24; ++k) {
      Hit h;
      h.t = r.most;
      if (!walk<true>(s, r, h)) return left;
      if (!h.any()) return {};
      const Surface q = surfaceAt(s, r, h);
      if (q.unlit) return {};
      // Straight through; glass bends light, but its shadow is close to this.
      const float through = 1 - q.opacity;
      if (through <= 0.001f) return {};
      const float f = q.glass ? 0.04f + 0.96f * fresnel(std::abs(q.n.dot(r.d))) : 0;
      left *= (q.glass ? mix(V(1), q.base, q.solid && q.inside ? 0.f : 1.f) : V(1)) * (through * (1 - f));
      if (left.top() < 0.002f) return {};
      const float step = h.t + eps * 4;
      r.o = r.o + to * step, r.most -= step;
      if (r.most <= 0) return left;
    }
    return left;
  }

  // Light that comes straight from the sun, the lamps, glowing things and the sky. `bare`: as if nothing stood in the way.
  V direct(const Surface& q, const Bsdf& b, Dice& r, V* bare = nullptr) const {
    V sum;
    const V from = lift(q.p, q.ng);
    auto add = [&](const V& to, float dist, const V& light, float weight, float shadow = 1) {
      if (to.dot(q.ng) <= 0) return;
      float pdf;
      const V f = b.eval(to, pdf) * light * weight;
      if (f.top() <= 0) return;
      if (bare) *bare += f;
      sum += f * mix(V(1), q.takesShadows ? open(from, to, dist) : V(1), shadow);
    };
    if (s.sunColour.top() > 0) {
      // The sun is a small disc, a little larger here so that shadows stay soft in few passes.
      const float r1 = r.one(), r2 = r.one(), c = 1 - r1 * (1 - s.sunCos), t = std::sqrt(std::max(0.f, 1 - c * c));
      V x, y;
      basis(s.sunDir, x, y);
      add((x * (t * std::cos(2 * kPi * r2)) + y * (t * std::sin(2 * kPi * r2)) + s.sunDir * c).unit(), kFar, s.sunColour, 1);
    }
    for (auto& l : s.lamps) {
      const float r1 = r.one(), r2 = r.one();
      if (l.kind == LightSource::Directional) {
        add(-l.dir, kFar, l.colour, 1, l.shadow);
        continue;
      }
      V at = l.at;
      float k = 1;
      if (l.kind == LightSource::Rectangular) at += l.u * (2 * r1 - 1) + l.v * (2 * r2 - 1);
      else if (l.kind == LightSource::Linear) at += l.u * (2 * r1 - 1);
      else {
        const float z = 1 - 2 * r1, t = std::sqrt(std::max(0.f, 1 - z * z));
        at += V{t * std::cos(2 * kPi * r2), t * std::sin(2 * kPi * r2), z} * l.size;
      }
      const V d = at - q.p;
      const float d2 = std::max(d.dot(d), 1.f), dist = std::sqrt(d2);
      const V to = d / dist;
      if (l.kind == LightSource::Rectangular) k = std::max(0.f, -to.dot(l.dir));
      if (l.kind == LightSource::Spot) k = l.cosFull - l.cosRim < 1e-6f ? float(-to.dot(l.dir) >= l.cosRim) : smooth(l.cosRim, l.cosFull, -to.dot(l.dir));
      if (l.kind == LightSource::Linear) k = std::sqrt(std::max(0.f, 1 - sq(to.dot(l.u.unit()))));
      if (k > 0) add(to, dist - eps * 2, l.colour / d2, k, l.shadow);
    }
    if (!s.glowing.empty()) {
      const float all = s.glowSum.back(), r0 = r.one() * all;
      const std::size_t i = std::min(std::size_t(std::lower_bound(s.glowSum.begin(), s.glowSum.end(), r0) - s.glowSum.begin()), s.glowing.size() - 1);
      const Tri& t = s.tris[s.glowing[i]];
      float a = r.one(), c = r.one();
      if (a + c > 1) a = 1 - a, c = 1 - c;
      const V d = t.a + t.e1 * a + t.e2 * c - q.p, n = t.e1.cross(t.e2);
      const float d2 = std::max(d.dot(d), 1e-6f), dist = std::sqrt(d2), area = n.len() * 0.5f;
      const V to = d / dist, glow = s.mats[t.mat].glow;
      const float cosL = std::abs(to.dot(n)) / (2 * area);
      if (cosL > 1e-4f) {
        const float pdf = lum(glow) * area / all / area * d2 / cosL;
        float own;
        b.eval(to, own);
        add(to, dist * 0.9995f - eps * 2, glow / pdf, power(pdf, own));
      }
    }
    if (s.envTotal > 0) {
      const float r1 = r.one(), r2 = r.one();
      float pdf, own;
      const V to = s.skySample(r1, r2, pdf);
      if (pdf > 0) {
        b.eval(to, own);
        add(to, kFar, s.sky(to) / pdf, power(pdf, own));
      }
    }
    return sum;
  }

  struct Pixel {
    V light, albedo, normal;
    float alpha = 1, depth = 0;
  };

  Pixel follow(Ray3 r, Dice& dice) const {
    Pixel out;
    V left(1), light;
    float last = 0;                        // how likely the last bounce was to go this way; 0: it had no choice
    bool first = true, seen = true;        // seen: straight from the eye, or through glass or a mirror
    out.alpha = 0;
    auto limit = [&](V c) {
      // One stray bright ray would leave a speck.
      if (first || seen) return c;
      const float t = c.top();
      return t > 8 ? c * (8 / t) : c;
    };
    for (int k = 0, clear = 0; k <= bounces; ++k) {
      const Hit h = nearest(s, r);
      if (!h.any()) {
        if (first) out.albedo = V(1), out.normal = {};
        if (seen && last == 0) light += left * s.behind(r.d);
        else light += limit(left * s.sky(r.d) * (last > 0 ? power(last, s.skyPdf(r.d)) : 1));
        break;
      }
      const Surface q = surfaceAt(s, r, h);
      if (h.tri == kGround && s.groundPlain && seen) {
        // A plain ground runs out into the backdrop.
        const float f = smooth(0.35f, 0.98f, std::hypot(q.p.x - s.fadeAt.x, q.p.y - s.fadeAt.y) / s.fade);
        if (q.inside || dice.one() < f) {
          if (first) out.albedo = V(1), out.normal = {};
          light += left * s.behind(r.d);
          break;
        }
      }
      if (h.tri == kGround && s.groundShadow && seen) {
        // Only what is missing from the light shows.
        if (first) out.albedo = V(1), out.normal = {};
        if (q.inside) { light += left * s.behind(r.d); break; }
        Surface g = q;
        g.base = V(1), g.f0 = 0, g.rough = 1, g.metal = 0;
        const Bsdf b(g, -r.d);
        V all;
        const float lit = lum(direct(g, b, dice, &all)), full = lum(all), dark = full > 0 ? clamp01(1 - lit / full) : 0;
        light += left * s.behind(r.d) * (1 - dark);
        if (first) out.alpha += dark;
        break;
      }
      if (first) out.alpha = 1, out.depth = h.t, out.normal = q.n, out.albedo = q.glass ? V(1) : q.base * (1 - q.metal) + V(q.metal);
      if (q.unlit) { light += left * (q.base + q.glow); break; }
      if (q.glow.top() > 0) {
        float w = 1;
        if (last > 0 && !s.glowing.empty() && h.tri < s.tris.size() && lum(s.mats[s.tris[h.tri].mat].glow) > 1e-4f) {
          const Tri& t = s.tris[h.tri];
          const float area = t.e1.cross(t.e2).len() * 0.5f, cosL = std::max(std::abs(q.ng.dot(r.d)), 1e-4f);
          w = power(last, lum(s.mats[t.mat].glow) / s.glowSum.back() * h.t * h.t / cosL);
          (void)area;
        }
        light += limit(left * q.glow * w);
      }
      // Through it?
      if (q.opacity < 0.999f && dice.one() >= q.opacity) {
        if (clear++ < 24) --k;             // looking through things costs no bounce
        if (!q.glass) {                    // a hole in a picture
          r = {lift(q.p, -q.ng), r.d, kFar};
          continue;
        }
        const float c = std::min(q.n.dot(-r.d), 1.f);
        const float eta = !q.solid ? 1 : q.inside ? q.ior : 1 / q.ior;
        const float t2 = 1 - eta * eta * (1 - c * c);
        float f = 1;
        if (t2 > 0) {
          const float ct = std::sqrt(t2), n1 = !q.solid ? 1 : q.inside ? q.ior : 1, n2 = !q.solid ? q.ior : q.inside ? 1 : q.ior;
          const float ci = !q.solid ? std::sqrt(std::max(0.f, 1 - (1 - c * c) / (n2 * n2))) : ct;
          f = 0.5f * (sq((n1 * c - n2 * ci) / (n1 * c + n2 * ci)) + sq((n1 * ci - n2 * c) / (n1 * ci + n2 * c)));
          if (!q.solid) f = 2 * f / (1 + f);
        }
        // The facet it meets: on the surface for a reflection, by the clarity for what goes through.
        auto bent = [&](float rough) {
          if (rough <= 0.06f) return q.n;
          V x, y;
          basis(q.n, x, y);
          const V v{-r.d.dot(x), -r.d.dot(y), std::max(c, 1e-3f)};
          const V w = facet(v, sq(rough), dice.one(), dice.one());
          return (x * w.x + y * w.y + q.n * w.z).unit();
        };
        if (dice.one() < f) {
          const V m = bent(q.rough);
          r = {lift(q.p, q.ng), (r.d + m * (2 * std::max(m.dot(-r.d), 1e-3f))).unit(), kFar};
          if (r.d.dot(q.ng) <= 0) r.d = (r.d + q.ng * (0.01f - r.d.dot(q.ng))).unit();
        } else {
          const V m = bent(q.clarity);
          const float cm = std::max(m.dot(-r.d), 1e-3f), t3 = std::max(0.f, 1 - eta * eta * (1 - cm * cm));
          V d = q.solid ? (r.d * eta + m * (eta * cm - std::sqrt(t3))).unit() : q.clarity > 0.06f ? (r.d + (m - q.n) * -1.f).unit() : r.d;
          if (d.dot(q.ng) >= 0) d = (d - q.ng * (d.dot(q.ng) + 0.01f)).unit();
          r = {lift(q.p, -q.ng), d, kFar};
          if (!(q.solid && q.inside)) left *= q.base;   // tinted once, going in
        }
        last = 0;
        continue;
      }
      const Bsdf b(q, -r.d);
      light += limit(left * direct(q, b, dice));
      const V d = b.sample(dice);
      float pdf;
      const V f = b.eval(d, pdf);
      if (pdf <= 1e-9f || f.top() <= 0 || d.dot(q.ng) <= 0) break;
      left *= f / pdf;
      seen = seen && q.rough < 0.05f && lum(b.body) < 0.02f;
      first = false;
      if (k > 2) {
        const float go = std::clamp(left.top(), 0.05f, 0.95f);
        if (dice.one() > go) break;
        left = left / go;
      }
      last = pdf;
      r = {lift(q.p, q.ng), d, kFar};
    }
    if (!(std::isfinite(light.x) && std::isfinite(light.y) && std::isfinite(light.z))) light = {};
    out.light = light;
    return out;
  }
};

float toneOne(float c) { return c <= 0 ? 0 : std::pow(std::min(c, 1.f), 1 / 2.2f); }
V tone(V c) {
  // As in the Rendered views.
  constexpr float start = 0.72f, d = 1 - start;
  const float peak = c.top();
  if (peak >= start) {
    const float top = 1 - d * d / (peak + d - start), g = 1 - 1 / (0.15f * (peak - top) + 1);
    c = mix(c * (top / peak), V(top), g);
  }
  return {toneOne(c.x), toneOne(c.y), toneOne(c.z)};
}

}  // namespace

// ---- the picture ---------------------------------------------------------------------------------------

struct RayPicture::Impl {
  std::shared_ptr<const RayScene> scene;
  Camera cam;
  int w, h, want;
  lighting::Settings set;
  static constexpr int kTile = 32;
  int tilesX, tilesY, tiles;

  struct Sum {
    V light, albedo, normal;
    float alpha = 0, depth = 0, n = 0, square = 0;   // square: of the brightness, for how noisy it is
  };
  std::vector<Sum> px;
  std::atomic<int> next{0}, finished{0};
  std::atomic<bool> stopping{false}, over{false};
  std::mutex m;
  std::condition_variable cv;
  std::vector<std::thread> crew;
  std::atomic<int> working{0};
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  std::atomic<double> took{0};

  void tile(int k, int pass) {
    const Tracer t{*scene, set.bounces, std::max(scene->size, 1.f) * 4e-6f + float(cam.distance) * 1e-7f};
    const V fwd(cam.forward()), up(cam.up()), right(cam.right());
    const bool persp = cam.perspective();
    // A picture of only a part of the view (Camera::crop) is as large as asked for.
    const Camera::Crop part = cam.crop ? *cam.crop : Camera::Crop{};
    const double pw = part.x1 - part.x0, ph = part.y1 - part.y0;
    const double hh = persp ? std::tan(cam.fovYDeg * 3.14159265358979 / 360) : cam.orthoHeight / 2, ww = hh * (w / pw) / (h / ph);
    const V eye(cam.eye() - scene->centre), target(cam.target - scene->centre);
    const float back = scene->size * 4 + (eye - target).len();
    const int x0 = k % tilesX * kTile, y0 = k / tilesX * kTile, x1 = std::min(x0 + kTile, w), y1 = std::min(y0 + kTile, h);
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) {
        if (stopping && pass > 0) return;
        Dice d(std::uint32_t(y) * std::uint32_t(w) + std::uint32_t(x), std::uint32_t(pass));
        // A soft pixel: a tent two pixels wide.
        auto tent = [](float r) { return r < 0.5f ? std::sqrt(2 * r) - 1 : 1 - std::sqrt(2 - 2 * r); };
        const float jx = tent(d.one()), jy = tent(d.one());
        const float a = float(((part.x0 + (x + 0.5 + jx) / w * pw) * 2 - 1) * ww), b = float((1 - (part.y0 + (y + 0.5 + jy) / h * ph) * 2) * hh);
        Ray3 r;
        if (persp) {
          r.o = eye, r.d = (fwd + right * a + up * b);
          if (set.aperture > 0 && set.focus > 0) {
            const V at = r.o + r.d * float(set.focus);
            const float q = std::sqrt(d.one()) * float(set.aperture / 2), ph = 2 * kPi * d.one();
            r.o = r.o + right * (q * std::cos(ph)) + up * (q * std::sin(ph));
            r.d = at - r.o;
          }
          r.d = r.d.unit();
        } else {
          r.o = target + right * a + up * b - fwd * back, r.d = fwd;
        }
        const auto p = t.follow(r, d);
        Sum& s = px[std::size_t(y) * std::size_t(w) + std::size_t(x)];
        s.light += p.light, s.albedo += p.albedo, s.normal += p.normal, s.alpha += p.alpha, s.depth += p.depth, s.n += 1;
        s.square += sq(lum(p.light));
      }
  }

  void work() {
    for (;;) {
      if (stopping) break;
      const int k = next++;
      const int pass = k / tiles;
      if (pass >= want) break;
      {
        // Nobody starts a pass before the one ahead is whole: two threads never share a pixel.
        std::unique_lock l(m);
        cv.wait(l, [&] { return finished >= pass * tiles || stopping; });
      }
      if (stopping) break;
      tile(k % tiles, pass);
      {
        std::lock_guard l(m);
        ++finished;
      }
      cv.notify_all();
    }
    if (--working == 0) took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), over = true;
    cv.notify_all();
  }
};

RayPicture::RayPicture(std::shared_ptr<const RayScene> scene, const Camera& cam, int width, int height, const lighting::Settings& s, int threads) : impl_(std::make_unique<Impl>()) {
  auto& i = *impl_;
  i.scene = std::move(scene), i.cam = cam, i.w = std::max(width, 1), i.h = std::max(height, 1), i.want = std::max(s.passes, 1), i.set = s;
  i.tilesX = (i.w + Impl::kTile - 1) / Impl::kTile, i.tilesY = (i.h + Impl::kTile - 1) / Impl::kTile, i.tiles = i.tilesX * i.tilesY;
  i.px.resize(std::size_t(i.w) * std::size_t(i.h));
  const int cores = int(std::thread::hardware_concurrency());
  const int n = threads > 0 ? threads : std::max(1, cores - 1);
  i.working = n;
  for (int k = 0; k < n; ++k) i.crew.emplace_back([this] { impl_->work(); });
}
RayPicture::~RayPicture() { stop(); }
void RayPicture::stop() {
  {
    std::lock_guard l(impl_->m);
    impl_->stopping = true;
  }
  impl_->cv.notify_all();
  wait();
}
void RayPicture::wait() {
  for (auto& t : impl_->crew)
    if (t.joinable()) t.join();
}
int RayPicture::width() const { return impl_->w; }
int RayPicture::height() const { return impl_->h; }
int RayPicture::passes() const { return impl_->finished / impl_->tiles; }
int RayPicture::wanted() const { return impl_->want; }
bool RayPicture::done() const { return impl_->over; }
double RayPicture::seconds() const { return impl_->over ? impl_->took.load() : std::chrono::duration<double>(std::chrono::steady_clock::now() - impl_->start).count(); }

std::vector<float> RayPicture::light() const {
  std::vector<float> out(impl_->px.size() * 3);
  for (std::size_t k = 0; k < impl_->px.size(); ++k) {
    const auto& p = impl_->px[k];
    const V c = p.light / std::max(p.n, 1.f);
    out[k * 3] = c.x, out[k * 3 + 1] = c.y, out[k * 3 + 2] = c.z;
  }
  return out;
}

std::vector<std::uint8_t> RayPicture::picture(bool clean, double exposure) const {
  const auto& i = *impl_;
  const std::size_t n = i.px.size();
  const int w = i.w, h = i.h;
  std::vector<V> c(n), albedo(n), normal(n);
  std::vector<float> depth(n), alpha(n);
  for (std::size_t k = 0; k < n; ++k) {
    const auto& p = i.px[k];
    const float q = 1 / std::max(p.n, 1.f);
    c[k] = p.light * q, albedo[k] = p.albedo * q, normal[k] = p.normal * q, depth[k] = p.depth * q, alpha[k] = clamp01(p.alpha * q);
  }
  if (clean) {
    // The light without the surfaces' own colours, so that textures stay sharp, is evened out in
    // steps of 1, 2, 4 ... pixels wherever neighbours lie on the same surface and differ by no more
    // than the noise there: how much each pixel's rays disagree says how noisy it is.
    std::vector<float> var(n), vt(n);
    for (std::size_t k = 0; k < n; ++k) {
      const auto& p = i.px[k];
      const float m = lum(c[k]), a = lum(albedo[k]) + 0.02f, few = std::max(p.n, 1.f);
      var[k] = p.n < 2 ? sq(m / a) : std::max(p.square / few - m * m, 0.f) / (few - 1) / (a * a);
      c[k] = {c[k].x / (albedo[k].x + 0.02f), c[k].y / (albedo[k].y + 0.02f), c[k].z / (albedo[k].z + 0.02f)};
      if (const float l = normal[k].len(); l > 1e-6f) normal[k] = normal[k] / l;
    }
    std::vector<V> t(n);
    const float far = std::max(i.scene->size, 1.f);
    auto rows = [&](const std::function<void(int)>& f) {
      std::atomic<int> y{0};
      std::vector<std::thread> crew;
      const int cores = std::max(1, int(std::thread::hardware_concurrency()));
      for (int k = 0; k < cores; ++k)
        crew.emplace_back([&] {
          for (int r; (r = y++) < h;) f(r);
        });
      for (auto& q : crew) q.join();
    };
    // Few rays judge their own noise badly: neighbours are asked too.
    rows([&](int y) {
      for (int x = 0; x < w; ++x) {
        float sum = 0, all = 0;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const int xx = x + dx, yy = y + dy;
            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            const float g = float((2 - std::abs(dx)) * (2 - std::abs(dy)));
            sum += var[std::size_t(yy) * std::size_t(w) + std::size_t(xx)] * g, all += g;
          }
        vt[std::size_t(y) * std::size_t(w) + std::size_t(x)] = sum / all;
      }
    });
    var.swap(vt);
    static constexpr float kernel[5] = {1.f / 16, 1.f / 4, 3.f / 8, 1.f / 4, 1.f / 16};
    for (int level = 0; level < 5; ++level) {
      const int step = 1 << level;
      rows([&](int y) {
        for (int x = 0; x < w; ++x) {
          const std::size_t k = std::size_t(y) * std::size_t(w) + std::size_t(x);
          const float lk = lum(c[k]), noise = 1 / (3.5f * std::sqrt(var[k]) + 0.004f * (0.1f + lk));
          V sum;
          float all = 0, v2 = 0;
          for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
              const int xx = x + dx * step, yy = y + dy * step;
              if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
              const std::size_t q = std::size_t(yy) * std::size_t(w) + std::size_t(xx);
              float g = kernel[dx + 2] * kernel[dy + 2];
              if (q != k) {
                const float dl = std::abs(lum(c[q]) - lk) * noise, dn = std::max(0.f, 1 - normal[q].dot(normal[k])), dz = std::abs(depth[q] - depth[k]) / far, da = std::abs(alpha[q] - alpha[k]);
                g *= std::exp(-dl - dn * 60 - dz * 90 / float(step) - da * 8 - (albedo[q] - albedo[k]).len() * 6);
              }
              sum += c[q] * g, all += g, v2 += var[q] * g * g;
            }
          t[k] = sum / all, vt[k] = v2 / (all * all);
        }
      });
      c.swap(t), var.swap(vt);
    }
    for (std::size_t k = 0; k < n; ++k) c[k] = c[k] * (albedo[k] + V(0.02f));
  }
  std::vector<std::uint8_t> out(n * 4);
  const float gain = 1.4f * std::exp2(float(exposure));
  for (std::size_t k = 0; k < n; ++k) {
    V q = c[k];
    const float a = i.set.clearBackground ? alpha[k] : 1;
    if (i.set.clearBackground && a < 0.999f) {
      // Take the backdrop out of pixels it shares.
      const int x = int(k % std::size_t(w)), y = int(k / std::size_t(w));
      const Ray r = i.cam.rayAt(x + 0.5, y + 0.5, w, h);
      q = a > 0.004f ? (q - i.scene->behind(V(r.dir)) * (1 - a)) / a : V{};
      q = {std::max(q.x, 0.f), std::max(q.y, 0.f), std::max(q.z, 0.f)};
    }
    const V t = tone(q * gain);
    out[k * 4] = std::uint8_t(t.x * 255 + 0.5f), out[k * 4 + 1] = std::uint8_t(t.y * 255 + 0.5f), out[k * 4 + 2] = std::uint8_t(t.z * 255 + 0.5f), out[k * 4 + 3] = std::uint8_t(a * 255 + 0.5f);
  }
  return out;
}

std::vector<std::uint8_t> rayPicture(const Document& doc, const Camera& cam, int width, int height, const lighting::Settings& s, const RayGather& how) {
  RayPicture p(gatherRays(doc, how), cam, width, height, s, int(std::max(1u, std::thread::hardware_concurrency())));
  p.wait();
  return p.picture(s.clean, s.exposure);
}

}  // namespace ak::render
