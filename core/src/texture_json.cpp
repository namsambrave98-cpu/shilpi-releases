#include "texture_json.hpp"

#include <algorithm>

namespace ak::texjson {

using json = nlohmann::json;

namespace {

json v3(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
Vec3 v3(const json& v, const Vec3& def = {}) {
  if (!v.is_array() || v.size() != 3) return def;
  return {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()};
}
json plane(const Plane& p) { return json::array({v3(p.origin), v3(p.xAxis), v3(p.yAxis)}); }
Plane plane(const json& j) {
  if (!j.is_array() || j.size() != 3) return {};
  return {v3(j[0]), v3(j[1], {1, 0, 0}), v3(j[2], {0, 1, 0})};
}
// Only what differs from the defaults is written, so files stay small and readable.
template <class T>
void put(json& j, const char* key, const T& v, const T& def) {
  if (!(v == def)) j[key] = v;
}
void put(json& j, const char* key, const Color& v, const Color& def) {
  if (!(v == def)) j[key] = v.toHex();
}
template <class T>
void get(const json& j, const char* key, T& v) {
  if (auto it = j.find(key); it != j.end()) v = it->get<T>();
}
void get(const json& j, const char* key, Color& v) {
  if (auto it = j.find(key); it != j.end()) v = Color::fromHex(it->get<std::string>(), v);
}

template <class J, class M, class F>
void textureFields(J& j, M& t, const TextureMap2D& d, F&& f) {
  f(j, "on", t.on, d.on);
  f(j, "image", t.image, d.image);
  f(j, "a", t.a, d.a);
  f(j, "b", t.b, d.b);
  f(j, "amount", t.amount, d.amount);
  f(j, "depth", t.depth, d.depth);
  f(j, "normalMap", t.normalMap, d.normalMap);
  f(j, "invert", t.invert, d.invert);
  f(j, "grayscale", t.grayscale, d.grayscale);
  f(j, "useAlpha", t.useAlpha, d.useAlpha);
  f(j, "mirror", t.mirror, d.mirror);
  f(j, "repeat", t.repeat, d.repeat);
  f(j, "channel", t.channel, d.channel);
  f(j, "realSize", t.realSize, d.realSize);
  f(j, "width", t.width, d.width);
  f(j, "height", t.height, d.height);
  f(j, "joint", t.joint, d.joint);
  f(j, "offsetU", t.offsetU, d.offsetU);
  f(j, "offsetV", t.offsetV, d.offsetV);
  f(j, "repeatU", t.repeatU, d.repeatU);
  f(j, "repeatV", t.repeatV, d.repeatV);
  f(j, "rotation", t.rotation, d.rotation);
  f(j, "alongGrain", t.alongGrain, d.alongGrain);
}
template <class J, class M, class F>
void materialFields(J& j, M& m, const RenderMaterial& d, F&& f) {
  f(j, "id", m.id, d.id);
  f(j, "name", m.name, d.name);
  f(j, "group", m.group, d.group);
  f(j, "type", m.type, d.type);
  f(j, "notes", m.notes, d.notes);
  f(j, "base", m.base, d.base);
  f(j, "metallic", m.metallic, d.metallic);
  f(j, "roughness", m.roughness, d.roughness);
  f(j, "reflectivity", m.reflectivity, d.reflectivity);
  f(j, "opacity", m.opacity, d.opacity);
  f(j, "ior", m.ior, d.ior);
  f(j, "clearcoat", m.clearcoat, d.clearcoat);
  f(j, "clearcoatRoughness", m.clearcoatRoughness, d.clearcoatRoughness);
  f(j, "sheen", m.sheen, d.sheen);
  f(j, "emission", m.emission, d.emission);
  f(j, "emissionStrength", m.emissionStrength, d.emissionStrength);
  f(j, "unlit", m.unlit, d.unlit);
}
const char* kSlotKeys[kTexSlots] = {"color", "bump", "roughness", "metallic", "opacity", "emission"};

const char* projectionKey(TexProjection p) {
  return p == TexProjection::Box ? "box" : p == TexProjection::Flat ? "flat" : "channel";
}

}  // namespace

json material(const RenderMaterial& m) {
  json j = json::object();
  auto w = [](json& o, const char* k, const auto& v, const auto& d) { put(o, k, v, d); };
  materialFields(j, m, RenderMaterial{}, w);
  for (int i = 0; i < kTexSlots; ++i) {
    const auto& t = m.tex[i];
    if (!t.used()) continue;
    json jt = json::object();
    jt["pattern"] = patternName(t.pattern);
    jt["projection"] = projectionKey(t.projection);
    textureFields(jt, t, TextureMap2D{}, w);
    j["textures"][kSlotKeys[i]] = std::move(jt);
  }
  return j;
}

RenderMaterial material(const json& j) {
  RenderMaterial m;
  auto r = [](const json& o, const char* k, auto& v, const auto&) { get(o, k, v); };
  materialFields(j, m, RenderMaterial{}, r);
  if (auto tx = j.find("textures"); tx != j.end())
    for (int i = 0; i < kTexSlots; ++i)
      if (auto it = tx->find(kSlotKeys[i]); it != tx->end()) {
        auto& t = m.tex[i];
        t.pattern = patternFromName(it->value("pattern", "Plain")).value_or(TexturePattern::Plain);
        std::string p = it->value("projection", "box");
        t.projection = p == "flat" ? TexProjection::Flat : p == "channel" ? TexProjection::Channel : TexProjection::Box;
        textureFields(*it, t, TextureMap2D{}, r);
      }
  return m;
}

json mapping(const ObjectMapping& m) {
  json j = json::object();
  j["frame"] = plane(m.frame);
  if (m.mirrored) j["mirrored"] = true;
  if (m.frameSet) j["frameSet"] = true;
  for (auto& c : m.channels) {
    json jc;
    jc["channel"] = c.channel;
    jc["type"] = mappingTypeName(c.type);
    if (!c.name.empty()) jc["name"] = c.name;
    jc["frame"] = plane(c.frame);
    jc["size"] = v3(c.size);
    put(jc, "capped", c.capped, true);
    put(jc, "divided", c.divided, false);
    put(jc, "uvw", c.uvw, false);
    put(jc, "ray", c.ray, false);
    if (!(c.offset == Vec3{})) jc["offset"] = v3(c.offset);
    if (!(c.repeat == Vec3{1, 1, 1})) jc["repeat"] = v3(c.repeat);
    if (!(c.rotation == Vec3{})) jc["rotation"] = v3(c.rotation);
    if (!c.custom.IsNull()) jc["custom"] = shapeText(c.custom);
    if (c.layout) {
      json jl;
      jl["mmPerUnit"] = c.layout->mmPerUnit;
      jl["seams"] = c.layout->seams;
      jl["faces"] = json::array();
      for (auto& f : c.layout->faces) jl["faces"].push_back({{"st", f.st}, {"uv", f.uv}, {"tri", f.tri}, {"island", f.island}});
      jc["layout"] = std::move(jl);
    }
    j["channels"].push_back(std::move(jc));
  }
  return j;
}

std::shared_ptr<const ObjectMapping> mapping(const json& j) {
  auto m = std::make_shared<ObjectMapping>();
  m->frame = plane(j.value("frame", json()));
  m->mirrored = j.value("mirrored", false);
  m->frameSet = j.value("frameSet", false);
  for (auto& jc : j.value("channels", json::array())) {
    TextureMapping c;
    c.channel = jc.value("channel", 1);
    c.type = mappingTypeFromName(jc.value("type", "Surface")).value_or(MappingType::Surface);
    c.name = jc.value("name", "");
    c.frame = plane(jc.value("frame", json()));
    c.size = v3(jc.value("size", json()), {1000, 1000, 1000});
    c.capped = jc.value("capped", true);
    c.divided = jc.value("divided", false);
    c.uvw = jc.value("uvw", false);
    c.ray = jc.value("ray", false);
    c.offset = v3(jc.value("offset", json()));
    c.repeat = v3(jc.value("repeat", json()), {1, 1, 1});
    c.rotation = v3(jc.value("rotation", json()));
    if (jc.contains("custom")) c.custom = textShape(jc["custom"].get<std::string>());
    if (jc.contains("layout")) {
      auto l = std::make_shared<UvLayout>();
      const auto& jl = jc["layout"];
      l->mmPerUnit = jl.value("mmPerUnit", 1000.0);
      l->seams = jl.value("seams", std::vector<int>{});
      for (auto& jf : jl.value("faces", json::array())) {
        UvFace f;
        f.st = jf.value("st", std::vector<float>{});
        f.uv = jf.value("uv", std::vector<float>{});
        f.tri = jf.value("tri", std::vector<std::uint32_t>{});
        f.island = jf.value("island", 0);
        // A damaged net must not read past its corners later.
        const std::size_t n = std::min(f.st.size(), f.uv.size()) / 2;
        if (f.tri.size() % 3 || std::any_of(f.tri.begin(), f.tri.end(), [&](auto i) { return i >= n; })) f.tri.clear();
        l->faces.push_back(std::move(f));
      }
      c.layout = l;
    }
    m->channels.push_back(std::move(c));
  }
  return m;
}

void writeState(json& j, const Document::State& st) {
  for (auto& m : st.materials) j["materials"].push_back(material(*m));
  for (auto& [name, bytes] : st.pictures)
    if (bytes) j["pictures"][name] = toBase64(*bytes);
}

void readState(const json& j, Document& doc) {
  doc.editMaterials("Open", [&](Document::State& st) {
    st.materials.clear();
    st.pictures.clear();
    for (auto& jm : j.value("materials", json::array())) st.materials.push_back(std::make_shared<const RenderMaterial>(material(jm)));
    if (auto it = j.find("pictures"); it != j.end())
      for (auto& [k, v] : it->items()) st.pictures[k] = std::make_shared<const std::string>(fromBase64(v.get<std::string>()));
  });
}

void writeObject(json& jo, const Object& o) {
  if (!o.material.empty()) jo["material"] = o.material;
  if (!o.faceMaterials.empty()) jo["faceMaterials"] = o.faceMaterials;
  if (o.mapping) jo["mapping"] = mapping(*o.mapping);
}

void readObject(const json& jo, Object& o) {
  o.material = jo.value("material", "");
  if (jo.contains("faceMaterials")) o.faceMaterials = jo["faceMaterials"].get<std::map<std::string, std::string>>();
  if (jo.contains("mapping")) o.mapping = mapping(jo["mapping"]);
}

std::string toBase64(const std::string& in) {
  static const char* d = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < in.size(); i += 3) {
    std::uint32_t v = std::uint32_t(std::uint8_t(in[i])) << 16;
    if (i + 1 < in.size()) v |= std::uint32_t(std::uint8_t(in[i + 1])) << 8;
    if (i + 2 < in.size()) v |= std::uint8_t(in[i + 2]);
    out += d[v >> 18];
    out += d[(v >> 12) & 63];
    out += i + 1 < in.size() ? d[(v >> 6) & 63] : '=';
    out += i + 2 < in.size() ? d[v & 63] : '=';
  }
  return out;
}

std::string fromBase64(const std::string& in) {
  std::string out;
  out.reserve(in.size() / 4 * 3);
  std::uint32_t v = 0;
  int bits = 0;
  for (char ch : in) {
    int x = ch >= 'A' && ch <= 'Z' ? ch - 'A' : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 : ch >= '0' && ch <= '9' ? ch - '0' + 52
            : ch == '+' ? 62 : ch == '/' ? 63 : -1;
    if (x < 0) continue;
    v = (v << 6) | std::uint32_t(x);
    if ((bits += 6) >= 8) out += char((v >> (bits -= 8)) & 255);
  }
  return out;
}

}  // namespace ak::texjson
