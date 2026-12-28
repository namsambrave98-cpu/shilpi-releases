#if AKRITI_HAVE_3DM
#include "io_3dm_render.hpp"

#include "on_convert.hpp"

#include "texture_json.hpp"
#include "xform.hpp"

#include <akriti/blocks.hpp>
#include <akriti/mapping.hpp>
#include <akriti/mesh.hpp>
#include <akriti/pictures.hpp>
#include <akriti/procedural.hpp>
#include <akriti/tessellate.hpp>
#include <akriti/units.hpp>

#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace ak::render3dm {

namespace on3 = io::on3;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr const wchar_t* kMaterialJson = L"akriti.material";
constexpr const wchar_t* kMappingJson = L"akriti.mapping";
constexpr const wchar_t* kByLayer = L"AkritiByLayer";   // on an object: the name of the material that stands for its layer's

std::string utf8(const ON_wString& w) {
  ON_String s(w);
  return s.Array() ? std::string(s.Array()) : std::string();
}
ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }
ON_Color color(const Color& c) { return ON_Color(c.r, c.g, c.b); }
Color color(const ON_Color& c) { return Color{std::uint8_t(c.Red()), std::uint8_t(c.Green()), std::uint8_t(c.Blue())}; }
ON_4fColor color4(const Color& c, float k = 1) { return ON_4fColor(c.r / 255.f * k, c.g / 255.f * k, c.b / 255.f * k, 1.f); }
Color color(const ON_4fColor& c) {
  auto b = [](float v) { return std::uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255)); };
  return Color{b(c.Red()), b(c.Green()), b(c.Blue())};
}
ON_3dPoint pnt(const Vec3& v) { return ON_3dPoint(v.x, v.y, v.z); }
ON_3dVector dir(const Vec3& v) { return ON_3dVector(v.x, v.y, v.z); }
std::string fileName(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }

const std::pair<TexSlot, ON_Texture::TYPE> kTypes[] = {
    {TexSlot::Color, ON_Texture::TYPE::diffuse_texture},         {TexSlot::Bump, ON_Texture::TYPE::bump_texture},
    {TexSlot::Roughness, ON_Texture::TYPE::pbr_roughness_texture}, {TexSlot::Metallic, ON_Texture::TYPE::pbr_metallic_texture},
    {TexSlot::Opacity, ON_Texture::TYPE::opacity_texture},       {TexSlot::Emission, ON_Texture::TYPE::pbr_emission_texture}};

// What the plain fields of a material say, to see whether another program has changed it since.
std::string gist(const ON_Material& from) {
  ON_Material m(from);
  auto pbr = m.PhysicallyBased();
  ON_wString s;
  if (pbr) {
    ON_4fColor c = pbr->BaseColor();
    s.Format(L"%.3f %.3f %.3f %.3f %.3f %.3f", double(c.Red()), double(c.Green()), double(c.Blue()), pbr->Metallic(), pbr->Roughness(), pbr->Opacity());
  }
  s += L" ";
  s += m.Name();
  for (int i = 0; i < m.m_textures.Count(); ++i) {
    ON_wString t;
    const auto& x = m.m_textures[i];
    t.Format(L" %u:%u:%.4g:%.4g", unsigned(x.m_type), x.m_mapping_channel_id, x.m_uvw[0][0], x.m_uvw[1][1]);
    s += t;
  }
  return utf8(s);
}

// The same for everything Rhino can change in one.
std::string wholeGist(const ON_Material& from) {
  ON_Material m(from);
  std::string s;
  auto add = [&](double v) {
    char t[32];
    std::snprintf(t, sizeof t, " %.3f", std::abs(v) < 5e-4 ? 0.0 : v);
    s += t;
  };
  auto colour = [&](const ON_4fColor& c) { add(c.Red()), add(c.Green()), add(c.Blue()); };
  if (auto p = m.PhysicallyBased()) {
    colour(p->BaseColor()), colour(p->Emission()), colour(p->SubsurfaceScatteringColor());
    for (double v : {p->Metallic(), p->Roughness(), p->Opacity(), p->Specular(), p->SpecularTint(), p->OpacityIOR(), p->OpacityRoughness(), p->Clearcoat(), p->ClearcoatRoughness(), p->Sheen(), p->SheenTint(), p->Subsurface(),
                     p->Anisotropic(), p->AnisotropicRotation()})
      add(v);
    s += p->UseBaseColorTextureAlphaForObjectAlphaTransparencyTexture() ? " a" : "";
  }
  s += " " + utf8(m.Name());
  std::vector<std::string> tex;
  for (int i = 0; i < m.m_textures.Count(); ++i) {
    const auto& x = m.m_textures[i];
    std::string was = std::move(s);
    s = " " + std::to_string(unsigned(x.m_type)) + ":" + std::to_string(x.m_mapping_channel_id) + (x.m_bOn ? "" : " off") + (x.m_wrapu == ON_Texture::WRAP::clamp_wrap ? " once" : "");
    add(x.m_blend_constant_A);
    for (int r = 0; r < 2; ++r)
      for (int c : {0, 1, 3}) {
        char t[32];
        std::snprintf(t, sizeof t, " %.4g", std::abs(x.m_uvw[r][c]) < 1e-9 ? 0.0 : x.m_uvw[r][c]);
        s += t;
      }
    s += " " + fileName(utf8(x.m_image_file_reference.FullPath()));
    tex.push_back(std::move(s)), s = std::move(was);
  }
  std::sort(tex.begin(), tex.end());
  for (auto& t : tex) s += t;
  return s;
}
// What an object's mapping channels say, likewise. Moving the object leaves this alone.
std::string mappingGist(const ONX_Model& model, const ON_MappingRef& ref) {
  std::vector<std::string> all;
  for (int i = 0; i < ref.m_mapping_channels.Count(); ++i) {
    const auto& mc = ref.m_mapping_channels[i];
    auto* t = ON_TextureMapping::Cast(model.ComponentFromId(ON_ModelComponent::Type::TextureMapping, mc.m_mapping_id).ModelComponent());
    if (!t) continue;
    std::string s = std::to_string(mc.m_mapping_channel_id) + ":" + std::to_string(unsigned(t->m_type)) + ":" + std::to_string(unsigned(t->m_projection)) + ":" + std::to_string(unsigned(t->m_texture_space)) + (t->m_bCapped ? "c" : "");
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 4; ++c) {
        char q[48];
        auto calm = [](double v) { return std::abs(v) < 1e-9 ? 0.0 : v; };
        std::snprintf(q, sizeof q, " %.5g %.5g", calm(t->m_Pxyz[r][c]), calm(t->m_uvw[r][c]));
        s += q;
      }
    if (auto* m = t->CustomMappingMeshPrimitive()) {   // moved corners of an unwrapped one
      double u = 0, v = 0;
      for (int k = 0; k < m->m_T.Count(); ++k) u += double(m->m_T[k].x) * (k % 7 + 1), v += double(m->m_T[k].y) * (k % 5 + 1);
      char q[64];
      std::snprintf(q, sizeof q, " %d %.4g %.4g", m->m_V.Count(), u, v);
      s += q;
    }
    all.push_back(std::move(s));
  }
  std::sort(all.begin(), all.end());
  std::string out;
  for (auto& x : all) out += x + ";";
  return out;
}
// Do all its faces look the way back from their surfaces? Then Surface mapping runs the other way here than in openNURBS.
bool turnedOver(const TopoDS_Shape& s) {
  bool any = false;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next())
    if (e.Current().Orientation() != TopAbs_REVERSED) return false;
    else any = true;
  return any && !mesh::isMesh(s);
}

bool grainy(const RenderMaterial& m) {
  for (auto& t : m.tex)
    if (t.active() && t.projection == TexProjection::Box && t.alongGrain) return true;
  return false;
}
std::string plainId(const Object& o) { return "akriti.plain." + std::to_string(o.id) + "." + (o.names.faces.empty() ? "" : o.names.faces.front()); }
bool shaped(MappingType t) { return t == MappingType::Planar || t == MappingType::Box || t == MappingType::Cylindrical || t == MappingType::Spherical; }

}  // namespace

// ---- writing ----------------------------------------------------------------------------------------

struct Writer::Impl {
  ONX_Model& model;
  const Document& doc;
  std::map<std::string, int> index;           // material id (and variant) -> index in the model
  std::set<std::string> files;                // pictures already inside
  std::map<std::string, std::vector<ON_UUID>> faceUse;   // materials that need others for single faces

  void embed(const std::string& name, const std::string& bytes) {
    if (!files.insert(name).second) return;
    ON_Buffer b;
    b.Write(bytes.size(), bytes.data());
    b.SeekFromStart(0);
    ON_EmbeddedFile f;
    if (!f.LoadFromBuffer(b)) return;
    f.SetFilename(wide(name).Array());  // after loading, which clears it
    model.AddModelComponent(f, true);
  }

  static std::string named(const std::string& stem, const std::string& bytes, const char* ext) {
    const std::size_t hash = std::hash<std::string>{}(bytes);
    char tail[24];
    std::snprintf(tail, sizeof tail, "_%08x.%s", unsigned(hash ^ (hash >> 32)), ext);
    return stem + tail;
  }

  // The picture for a texture slot: its own, or the pattern drawn out. What Rhino has no setting for
  // (inverted, grey, mirrored, the adjustments) is worked into a copy.
  std::string picture(const TextureMap2D& t, TexSlot s, int& w, int& h) {
    w = h = 0;
    std::vector<std::uint8_t> px;           // red, green, blue, cover
    const bool image = t.pattern == TexturePattern::Image;
    if (image) {
      auto b = pictureBytes(doc, t.image);
      if (!b) return t.image;
      const std::string name = fileName(t.image);
      pictures::size(*b, w, h);
      embed(name, *b);
      if (!t.invert && !t.grayscale && !t.mirror && !t.adjusted()) return name;
      auto p = pictures::decode(*b);
      if (!p) return name;
      px = std::move(p->rgba), w = p->width, h = p->height;
      pictures::adjust(t, px);
      for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
        if (t.grayscale) px[i] = px[i + 1] = px[i + 2] = std::uint8_t(std::lround(0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2]));
        if (t.invert)
          for (std::size_t k = 0; k < 3; ++k) px[i + k] = std::uint8_t(255 - px[i + k]);
      }
    } else {
      const PatternImage p = makePattern(t, 1024);
      w = p.width, h = p.height;
      px.assign(std::size_t(w) * h * 4, 255);
      const auto rgb = s == TexSlot::Bump ? std::vector<std::uint8_t>{} : colourPattern(t, p);
      for (std::size_t i = 0; i < std::size_t(w) * h; ++i)
        for (std::size_t k = 0; k < 3; ++k) px[i * 4 + k] = rgb.empty() ? std::uint8_t(t.invert ? 255 - p.rgba[i * 4 + 1] : p.rgba[i * 4 + 1]) : rgb[i * 3 + k];
    }
    int pw = w, ph = h;
    if (t.mirror) {                         // four tiles as one, turned over where they are in Design Studio
      std::vector<std::uint8_t> q(px.size() * 4);
      pw = w * 2, ph = h * 2;
      for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x)
          std::memcpy(&q[(std::size_t(y) * pw + x) * 4], &px[(std::size_t(y < h ? h - 1 - y : y - h) * w + std::size_t(x < w ? x : pw - 1 - x)) * 4], 4);
      px = std::move(q);
    }
    std::string bytes, name;
    if (image) {
      bytes = pictures::png(pw, ph, px);
      const std::string own = fileName(t.image);
      name = named(own.substr(0, own.find_last_of('.')), bytes, "png");
    } else {
      stbi_write_jpg_to_func([](void* c, void* d, int n) { static_cast<std::string*>(c)->append(static_cast<char*>(d), std::size_t(n)); }, &bytes, pw, ph, 4, px.data(), 92);
      name = named(std::string("akriti_") + patternName(t.pattern), bytes, "jpg");   // the same pattern in the same colours is one file
    }
    embed(name, bytes);
    return name;
  }

  // A material made of two, as near as one plain one comes: the front of a two-sided one, a mean of a blend.
  RenderMaterial flat(const RenderMaterial& m, int depth = 0) const {
    if (!m.isPair() || depth > 6) return m;
    auto a = documentMaterial(doc, m.first), b = documentMaterial(doc, m.second);
    if (!a) std::swap(a, b);
    RenderMaterial x = a ? flat(*a, depth + 1) : newMaterial("PBR");
    if (m.isBlend() && b) {
      const RenderMaterial y = flat(*b, depth + 1);
      const float k = std::clamp(m.mix, 0.f, 1.f);
      auto c = [&](const Color& p, const Color& q) {
        auto one = [&](int u, int v) { return std::uint8_t(std::lround(u + (v - u) * k)); };
        return Color{one(p.r, q.r), one(p.g, q.g), one(p.b, q.b)};
      };
      x.base = c(x.base, y.base), x.emission = c(x.emission, y.emission);
      for (auto f : {&RenderMaterial::metallic, &RenderMaterial::roughness, &RenderMaterial::reflectivity, &RenderMaterial::opacity, &RenderMaterial::clearcoat, &RenderMaterial::sheen}) x.*f += (y.*f - x.*f) * k;
      if (k > 0.5f) x.tex = y.tex;
    }
    x.id = m.id, x.name = m.name;
    return x;
  }

  // A texture of real size that can go by a channel of the object: then the size of that channel counts.
  static bool byLength(const TextureMap2D& t) { return t.projection == TexProjection::Box || (t.projection == TexProjection::Channel && t.realSize); }

  // `unit`: real length of a unit of the object's mapping, when its textures go by a channel.
  int material(const RenderMaterial& whole, const std::map<int, std::pair<double, double>>& unit) {
    if (whole.isPair())
      for (auto& k : {whole.first, whole.second})
        if (auto c = documentMaterial(doc, k); c && c->id != whole.id && !index.count(c->id)) material(*c, {});
    const RenderMaterial m = flat(whole);
    const double mm = units::mm(doc);
    std::string key = m.id;
    for (auto& t : m.tex)
      if (t.active() && byLength(t))
        if (auto it = unit.find(t.channel); it != unit.end())
          key += "|" + std::to_string(t.channel) + ":" + std::to_string(std::lround(it->second.first * 100)) + ":" + std::to_string(std::lround(it->second.second * 100));
    if (auto it = index.find(key); it != index.end()) return it->second;
    ON_Material o;
    std::string name = m.name;
    if (key != m.id) name += " (mapped " + std::to_string(index.size()) + ")";
    o.SetName(wide(name).Array());
    if (key == m.id) o.SetId(idFor(m.id));
    o.SetDiffuse(color(m.base));
    o.SetTransparency(1 - m.opacity);
    o.SetShine((1 - m.roughness) * ON_Material::MaxShine);
    o.SetReflectivity(m.metallic > 0.5f ? 1 - m.roughness * 0.7 : 0);
    o.m_index_of_refraction = m.ior;
    o.ToPhysicallyBased();
    if (auto p = o.PhysicallyBased()) {
      p->SetBaseColor(color4(m.base));
      p->SetMetallic(m.metallic);
      p->SetRoughness(m.roughness);
      p->SetSpecular(m.reflectivity);
      p->SetOpacity(m.opacity);
      p->SetOpacityIOR(m.ior);
      p->SetClearcoat(m.clearcoat);
      p->SetClearcoatRoughness(m.clearcoatRoughness);
      p->SetSheen(m.sheen);
      p->SetEmission(color4(m.emission, m.emissionStrength));
      p->SetSpecularTint(m.specularTint), p->SetSheenTint(m.sheenTint);
      p->SetOpacityRoughness(m.opacityRoughness < 0 ? m.roughness : m.opacityRoughness);
      p->SetSubsurface(m.subsurface), p->SetSubsurfaceScatteringColor(color4(m.subsurfaceColor));
      p->SetAnisotropic(m.anisotropy), p->SetAnisotropicRotation(m.anisotropyTurn);
      if (const auto& c = m.slot(TexSlot::Color); c.active() && c.pattern == TexturePattern::Image && (c.useAlpha || c.mask)) p->SetUseBaseColorTextureAlphaForObjectAlphaTransparencyTexture(true);
    }
    for (auto& [slot, type] : kTypes) {
      const auto& t = m.slot(slot);
      if (!t.active()) continue;
      int w, h;
      std::string file = picture(t, slot, w, h);
      ON_Texture x;
      x.m_type = type;
      x.m_bOn = true;
      x.m_image_file_reference.SetFullPath(wide(file).Array(), false);
      x.m_blend_constant_A = slot == TexSlot::Bump ? std::clamp(t.amount * t.depth, 0.0, 10.0) : t.amount;
      x.m_wrapu = x.m_wrapv = t.repeat ? ON_Texture::WRAP::repeat_wrap : ON_Texture::WRAP::clamp_wrap;
      double rw, rh, q[6];
      repeatSize(t, w, h, rw, rh);
      textureMatrix(t, rw, rh, q, mm);
      if (t.mirror)                         // the picture written holds two repeats each way
        for (double& v : q) v /= 2;
      double ku = 1, kv = 1;
      if (t.projection == TexProjection::Channel) {
        x.m_mapping_channel_id = unsigned(t.channel);
        if (auto it = unit.find(t.channel); t.realSize && it != unit.end()) ku = it->second.first, kv = it->second.second;
      } else if (auto it = unit.find(t.channel); t.projection == TexProjection::Box && it != unit.end()) {
        x.m_mapping_channel_id = unsigned(t.channel);
        ku = it->second.first, kv = it->second.second;
      } else {
        x.m_mapping_channel_id = unsigned(t.projection == TexProjection::Flat ? ON_Texture::MAPPING_CHANNEL::wcs_channel : ON_Texture::MAPPING_CHANNEL::wcs_box_channel);
      }
      x.m_uvw = ON_Xform::IdentityTransformation;
      x.m_uvw[0][0] = q[0] * ku, x.m_uvw[0][1] = q[1] * kv, x.m_uvw[0][3] = q[2];
      x.m_uvw[1][0] = q[3] * ku, x.m_uvw[1][1] = q[4] * kv, x.m_uvw[1][3] = q[5];
      o.AddTexture(x);
    }
    nlohmann::json j = texjson::material(whole);
    j["gist"] = gist(o);                   // for versions before 0.5
    j["whole"] = wholeGist(o);
    o.SetUserString(kMaterialJson, wide(j.dump()).Array());
    if (auto it = faceUse.find(m.id); it != faceUse.end())
      for (auto& id : it->second) o.MaterialChannelIndexFromId(id, true);
    auto* added = ON_Material::Cast(model.AddModelComponent(o, true).ModelComponent());
    return index[key] = added ? added->Index() : -1;
  }

  // As Rhino keeps them: a decal with a texture of its own among the file's render contents.
  std::map<std::string, ON_UUID> decalTextures;
  void decal(const Decal& d, ON_3dmObjectAttributes& a) {
    TextureMap2D t = mapping::decalTexture(d);
    int w, h;
    const std::string file = picture(t, TexSlot::Color, w, h);
    auto it = decalTextures.find(file);
    if (it == decalTextures.end()) {
      ON_RenderTexture x;
      ON_UUID id;
      ON_CreateUuid(id);
      x.SetId(id);
      x.SetName(wide(file.substr(0, file.find_last_of('.'))).Array());
      x.SetTypeId(ON_RenderContentType_BitmapTexture), x.SetTypeName(L"bitmap-texture");
      x.SetFilename(wide(file).Array());
      auto* added = model.AddModelComponent(x, true).ModelComponent();
      it = decalTextures.emplace(file, added ? added->Id() : ON_nil_uuid).first;
    }
    auto q = a.AddDecalEx();
    if (!q) return;
    const auto& c = d.place;
    const Vec3 up = c.frame.normal() * (c.size.z < 0 ? -1.0 : 1.0);
    q->SetAssetInstanceId(it->second);
    q->SetTransparency(d.transparency), q->SetIsVisible(d.on);
    q->SetProjection(d.side == Decal::Forward ? ON_Decal::Projections::Forward : d.side == Decal::Backward ? ON_Decal::Projections::Backward : ON_Decal::Projections::Both);
    if (c.type == MappingType::Planar) {
      q->SetMapping(ON_Decal::Mappings::Planar);
      q->SetOrigin(pnt(c.frame.toWorld(-c.size.x / 2, -c.size.y / 2, 0)));
      q->SetVectorAcross(dir(c.frame.xAxis * c.size.x)), q->SetVectorUp(dir(c.frame.yAxis * c.size.y));
    } else if (c.type == MappingType::Surface) {
      q->SetMapping(ON_Decal::Mappings::UV);
      q->SetUVBounds(d.areaLow.x, d.areaLow.y, d.areaHigh.x, d.areaHigh.y);
    } else {
      const bool ball = c.type == MappingType::Spherical;
      q->SetMapping(ball ? ON_Decal::Mappings::Spherical : ON_Decal::Mappings::Cylindrical);
      q->SetOrigin(pnt(c.frame.origin)), q->SetVectorUp(dir(up)), q->SetVectorAcross(dir(c.frame.xAxis));
      q->SetRadius(c.size.x / 2), q->SetHeight(std::abs(c.size.z));
      q->SetHorzSweep(d.from * kPi / 180, d.to * kPi / 180), q->SetVertSweep(d.low * kPi / 180, d.high * kPi / 180);
    }
  }

  // Known before a material is written, so that materials can name each other for single faces.
  std::map<std::string, ON_UUID> ids;
  ON_UUID idFor(const std::string& id) {
    auto it = ids.find(id);
    if (it == ids.end()) {
      it = ids.emplace(id, ON_nil_uuid).first;
      ON_CreateUuid(it->second);
    }
    return it->second;
  }

  // Real size of a unit of a channel, for textures at real size that go by it.
  std::pair<double, double> unitOf(const Object& o, const TextureMapping& c) {
    double u = 1000, v = 1000;
    if (c.type == MappingType::Surface) {
      auto mesh = tessellate(o.shape);
      auto s = mapping::surfaceCoordinates(o.shape, mesh);
      u = v = 1e-9;
      for (std::size_t i = 0; i + 1 < s.mm.size(); i += 2) u = std::max(u, double(s.mm[i])), v = std::max(v, double(s.mm[i + 1]));
    } else {
      if (c.layout) u = v = c.layout->mmPerUnit;
      else mapping::unitSize(c, c.type == MappingType::Box ? 3 : 1, u, v);
    }
    return {u, v};
  }

  ON_UUID mapping(const Object& o, const TextureMapping& c) {
    ON_TextureMapping t;
    ON_Plane pl(pnt(c.frame.origin), dir(c.frame.xAxis), dir(c.frame.yAxis));
    auto iv = [](double s) { return ON_Interval(-std::abs(s) / 2, std::abs(s) / 2); };
    switch (c.type) {
      case MappingType::Planar: t.SetPlaneMapping(pl, iv(c.size.x), iv(c.size.y), iv(c.size.z)); break;
      case MappingType::Spherical:
      case MappingType::Cylindrical:
      case MappingType::Box:
        t.SetBoxMapping(pl, iv(c.size.x), iv(c.size.y), iv(c.size.z), c.capped);
        t.m_type = c.type == MappingType::Box ? ON_TextureMapping::TYPE::box_mapping : c.type == MappingType::Spherical ? ON_TextureMapping::TYPE::sphere_mapping
                                                                                                                 : ON_TextureMapping::TYPE::cylinder_mapping;
        break;
      case MappingType::Surface: t = ON_TextureMapping::SurfaceParameterTextureMapping; break;
      case MappingType::Custom:
      case MappingType::Unwrap: {
        // As a mesh with its texture coordinates, which is how Rhino keeps an unwrapped object.
        TextureMapping plain = c;
        plain.offset = {}, plain.repeat = {1, 1, 1}, plain.rotation = {};
        auto mesh = tessellate(o.shape);
        auto uv = mapping::coordinates(o.shape, plain, mesh);
        auto* q = new ON_Mesh();
        for (std::size_t i = 0; i < mesh.positions.size() / 3; ++i) {
          q->m_V.Append(ON_3fPoint(float(mesh.positions[i * 3] + mesh.origin.x), float(mesh.positions[i * 3 + 1] + mesh.origin.y), float(mesh.positions[i * 3 + 2] + mesh.origin.z)));
          q->m_N.Append(ON_3fVector(mesh.normals[i * 3], mesh.normals[i * 3 + 1], mesh.normals[i * 3 + 2]));
          q->m_T.Append(ON_2fPoint(uv[i * 2], uv[i * 2 + 1]));
        }
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
          ON_MeshFace f;
          f.vi[0] = int(mesh.indices[i]), f.vi[1] = int(mesh.indices[i + 1]), f.vi[2] = f.vi[3] = int(mesh.indices[i + 2]);
          q->m_F.Append(f);
        }
        t.m_type = ON_TextureMapping::TYPE::mesh_mapping_primitive;
        t.SetCustomMappingPrimitive(q);
        break;
      }
    }
    if (c.size.z < 0 && shaped(c.type))
      for (int k = 0; k < 4; ++k) t.m_Pxyz[2][k] = -t.m_Pxyz[2][k], t.m_Nxyz[2][k] = -t.m_Nxyz[2][k];
    t.m_projection = c.ray ? ON_TextureMapping::PROJECTION::ray_projection : ON_TextureMapping::PROJECTION::clspt_projection;
    t.m_texture_space = c.divided ? ON_TextureMapping::TEXTURE_SPACE::divided : ON_TextureMapping::TEXTURE_SPACE::single;
    TextureMapping seen = c;
    if (c.type == MappingType::Surface && turnedOver(o.shape)) seen.offset = seen.offset + (mapping::adjust(c, {1, 0, 0}) - mapping::adjust(c, {})), seen.repeat.x = -seen.repeat.x;
    adjustOf(seen, t);
    return add(t);
  }
  static void adjustOf(const TextureMapping& c, ON_TextureMapping& t) {
    const Vec3 z = mapping::adjust(c, {}), x = mapping::adjust(c, {1, 0, 0}) - z, y = mapping::adjust(c, {0, 1, 0}) - z, w = mapping::adjust(c, {0, 0, 1}) - z;
    t.m_uvw = ON_Xform::IdentityTransformation;
    for (int r = 0; r < 3; ++r) {
      auto at = [&](const Vec3& v) { return r == 0 ? v.x : r == 1 ? v.y : v.z; };
      t.m_uvw[r][0] = at(x), t.m_uvw[r][1] = at(y), t.m_uvw[r][2] = at(w), t.m_uvw[r][3] = at(z);
    }
  }

  ON_UUID add(ON_TextureMapping& t) {
    ON_UUID id;
    ON_CreateUuid(id);
    t.SetId(id);
    auto* a = ON_TextureMapping::Cast(model.AddModelComponent(t, true).ModelComponent());
    return a ? a->Id() : ON_nil_uuid;
  }
};

Writer::Writer(ONX_Model& model, const Document& doc, bool all) : p_(new Impl{model, doc, {}, {}, {}, {}}) {
  std::vector<const Object*> every;
  for (auto& [id, o] : doc.state().objects) every.push_back(o.get());
  for (auto& b : doc.state().blocks)
    for (auto& o : b->objects) every.push_back(o.get());
  for (auto* o : every)
    for (auto& [face, mat] : o->faceMaterials)
      if (auto m = documentMaterial(doc, mat)) {
        auto base = materialOf(doc, *o);
        p_->faceUse[base ? base->id : plainId(*o)].push_back(p_->idFor(m->id));
      }
  for (auto* o : every)
    for (auto& [face, mat] : o->faceMaterials)
      if (auto m = documentMaterial(doc, mat)) p_->material(*m, {});
  for (auto& m : doc.state().materials)
    if (all) p_->material(*m, {});
  for (auto& l : doc.state().layers)
    if (auto m = l.material.empty() ? nullptr : documentMaterial(doc, l.material)) p_->material(*m, {});
}
Writer::~Writer() = default;

void Writer::object(const Object& o, ON_3dmObjectAttributes& a, ON_Object* geometry) {
  if (o.material == kMaterialByParent) a.SetMaterialSource(ON::material_from_parent);
  auto m = o.material == kMaterialByParent ? nullptr : materialOf(p_->doc, o);
  if (o.block) {
    if (m && !materialFromLayer(o)) a.m_material_index = p_->material(*m, {}), a.SetMaterialSource(ON::material_from_object);
    return;
  }
  if (!o.mapping) return;
  auto& r = a.m_rendering_attributes;
  const ON_UUID renderer = ON_UniversalRenderEngineId;
  std::map<int, std::pair<double, double>> unit;
  auto measure = [&](const RenderMaterial& q) {
    for (auto& t : q.tex)
      if (t.active() && Impl::byLength(t) && !unit.count(t.channel)) {
        if (auto* c = o.mapping->channel(t.channel)) unit[t.channel] = p_->unitOf(o, *c);
        else if (t.projection == TexProjection::Channel) unit[t.channel] = p_->unitOf(o, TextureMapping{});
      }
  };
  if (m) measure(p_->flat(*m));
  const bool faces = !o.faceMaterials.empty();
  if (m && (!materialFromLayer(o) || !unit.empty() || faces || (p_->doc.layer(o.layer) && p_->doc.layer(o.layer)->material.empty()))) {
    int i = p_->material(*m, unit);
    a.m_material_index = i;
    a.SetMaterialSource(ON::material_from_object);
    // Sizes on the object's own mapping, or single faces, need a material of its own in Rhino. It is still its layer's.
    if (auto* k = ON_Material::Cast(p_->model.MaterialFromIndex(i).ModelComponent()); k && materialFromLayer(o)) a.SetUserString(kByLayer, k->Name());
  }
  auto* brep = faces ? ON_Brep::Cast(geometry) : nullptr;
  auto* soft = faces ? ON_SubD::Cast(geometry) : nullptr;
  if ((brep && std::size_t(brep->m_F.Count()) == o.names.faces.size()) || (soft && std::size_t(soft->FaceCount()) == o.names.faces.size())) {
    auto* base = ON_Material::Cast(p_->model.MaterialFromIndex(a.m_material_index).ModelComponent());
    if (!base || a.MaterialSource() != ON::material_from_object) {
      // Faces with a material on a part without one: a plain material under them.
      RenderMaterial plain;
      plain.id = plainId(o), plain.name = "Plain " + std::to_string(o.id);
      plain.base = p_->doc.displayColor(o);
      a.m_material_index = p_->material(plain, {});
      if (a.MaterialSource() != ON::material_from_parent) a.SetMaterialSource(ON::material_from_object);
      base = ON_Material::Cast(p_->model.MaterialFromIndex(a.m_material_index).ModelComponent());
    }
    auto channelOf = [&](std::size_t f) {
      auto it = o.faceMaterials.find(o.names.faces[f]);
      auto k = it == o.faceMaterials.end() ? nullptr : documentMaterial(p_->doc, it->second);
      return base && k ? const_cast<ON_Material*>(base)->MaterialChannelIndexFromId(p_->idFor(k->id), false) : 0;
    };
    if (brep)
      for (int f = 0; f < brep->m_F.Count(); ++f)
        if (int ch = channelOf(std::size_t(f)); ch > 0) brep->m_F[f].SetMaterialChannelIndex(ch);
    if (soft) {
      std::size_t f = 0;
      auto it = soft->FaceIterator();
      for (auto* q = it.FirstFace(); q; q = it.NextFace(), ++f)
        if (int ch = channelOf(f); ch > 0) q->SetMaterialChannelIndex(ch);
    }
  }
  for (auto& c : o.mapping->channels)
    if (ON_UUID id = p_->mapping(o, c); ON_UuidIsNotNil(id)) r.AddMappingChannel(renderer, c.channel, id);
  // A plain picture on a face seen from behind reads the other way round in Rhino.
  if (m && turnedOver(o.shape))
    for (auto& t : p_->flat(*m).tex)
      if (t.active() && t.projection == TexProjection::Channel && !o.mapping->channel(t.channel)) {
        TextureMapping c;
        c.channel = t.channel;
        bool done = false;
        if (auto* have = r.MappingRef(renderer))
          for (int i = 0; i < have->m_mapping_channels.Count(); ++i) done = done || have->m_mapping_channels[i].m_mapping_channel_id == t.channel;
        if (ON_UUID id = done ? ON_nil_uuid : p_->mapping(o, c); ON_UuidIsNotNil(id)) r.AddMappingChannel(renderer, c.channel, id);
      }
  if (o.decals)
    for (auto& d : *o.decals) p_->decal(d, a);
  // The part's own axes, and beside them everything exactly as Design Studio has it.
  const bool world = o.mapping->frame.xAxis == Vec3{1, 0, 0} && o.mapping->frame.yAxis == Vec3{0, 1, 0} && o.mapping->frame.origin == Vec3{};
  if (((m || faces) && !world) || !o.mapping->channels.empty() || (o.decals && !o.decals->empty()) || (m && grainy(p_->flat(*m)))) {
    bool mir = false;
    Plane f = m && grainy(p_->flat(*m)) ? mapping::grainFrame(*o.mapping, mir) : o.mapping->frame;
    ON_TextureMapping t;
    t.SetOcsMapping(ON_Plane(pnt(f.origin), dir(f.xAxis), dir(f.yAxis)));
    auto j = texjson::mapping(*o.mapping);
    if (o.decals)
      for (auto& d : *o.decals) j["decals"].push_back(texjson::decal(d));
    if (auto* ref = r.MappingRef(renderer)) j["gist"] = mappingGist(p_->model, *ref);
    j["decalCount"] = o.decals ? o.decals->size() : 0;
    t.SetUserString(kMappingJson, wide(j.dump()).Array());
    if (ON_UUID id = p_->add(t); ON_UuidIsNotNil(id)) r.AddMappingChannel(renderer, ON_ObjectRenderingAttributes::OCSMappingChannelId(), id);
  }
}

// ---- reading ------------------------------------------------------------------------------------------

struct Reader::Impl {
  const ONX_Model& model;
  Document& doc;
  double scale;
  std::map<std::string, std::string> embedded;     // file name -> name in the document
  std::map<int, std::string> made;                 // material index -> id in the document
  std::map<std::string, std::string> byOwnId;      // Akriti's id in the file -> id in the document
  std::map<std::string, int> ownIndex;             // and -> its place in the file
  std::set<std::string> said;                      // what could not be read

  // A decal, with the picture of the texture it names.
  std::optional<Decal> decal(const ON_Decal& q) {
    Decal d;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::RenderContent);
    for (auto* c = it.FirstComponent(); c && d.image.empty(); c = it.NextComponent())
      if (auto* t = ON_RenderTexture::Cast(c); t && c->Id() == q.AssetInstanceId()) d.image = picture(utf8(t->Filename()));
    if (d.image.empty()) {
      said.insert("a decal is left out: its texture is no picture");
      return std::nullopt;
    }
    auto v = [](const ON_3dVector& a) { return Vec3{a.x, a.y, a.z}; };
    const Vec3 up = v(q.VectorUp()), across = v(q.VectorAcross()), at = Vec3{q.Origin().x, q.Origin().y, q.Origin().z} * scale;
    d.transparency = std::clamp(q.Transparency(), 0.0, 1.0), d.on = q.IsVisible();
    d.side = q.Projection() == ON_Decal::Projections::Forward ? Decal::Forward : q.Projection() == ON_Decal::Projections::Backward ? Decal::Backward : Decal::Both;
    auto& c = d.place;
    if (q.Mapping() == ON_Decal::Mappings::UV) {
      q.GetUVBounds(d.areaLow.x, d.areaLow.y, d.areaHigh.x, d.areaHigh.y);
      return d;
    }
    if (up.length() < 1e-9 || across.length() < 1e-9) return std::nullopt;
    if (q.Mapping() == ON_Decal::Mappings::Planar) {
      c.type = MappingType::Planar;
      c.frame = Plane{at + (up + across) * (scale / 2), across.normalized(), (up - across.normalized() * up.dot(across.normalized())).normalized()};
      c.size = {across.length() * scale, up.length() * scale, std::min(across.length(), up.length()) * scale};
      return d;
    }
    const Vec3 z = up.normalized(), x = (across - z * across.dot(z)).normalized();
    c.type = q.Mapping() == ON_Decal::Mappings::Spherical ? MappingType::Spherical : MappingType::Cylindrical;
    c.frame = Plane{at, x, z.cross(x)};
    const double r = q.Radius() * scale;
    c.size = {2 * r, 2 * r, c.type == MappingType::Spherical ? 2 * r : q.Height() * scale};
    double a = 0, b = 0;
    q.GetHorzSweep(a, b), d.from = a * 180 / kPi, d.to = b * 180 / kPi;
    if (c.type == MappingType::Spherical) q.GetVertSweep(a, b), d.low = a * 180 / kPi, d.high = b * 180 / kPi;
    if (q.MapToInside()) d.side = Decal::Backward;
    return d;
  }

  // The mesh or surface of a custom mapping, where it stands in the document. `out`: from the mapping's space to the file's.
  TopoDS_Shape primitive(const ON_TextureMapping& t, const ON_Xform& out) {
    TopoDS_Shape s;
    try {
      if (auto* m = t.CustomMappingMeshPrimitive()) {
        Mesh q;
        const bool good = m->m_T.Count() == m->m_V.Count();
        if (!good && m->m_S.Count() != m->m_V.Count()) return {};
        for (int i = 0; i < m->m_V.Count(); ++i) {
          const ON_3dPoint p = m->Vertex(i);
          q.v.push_back({p.x, p.y, p.z});
          q.uv.push_back(good ? std::array<double, 2>{m->m_T[i].x, m->m_T[i].y} : std::array<double, 2>{m->m_S[i].x, m->m_S[i].y});
        }
        for (int i = 0; i < m->m_F.Count(); ++i) {
          const auto& f = m->m_F[i].vi;
          q.f.push_back(f[2] == f[3] ? Mesh::Face(f[0], f[1], f[2]) : Mesh::Face(f[0], f[1], f[2], f[3]));
        }
        s = mesh::toShape(std::move(q));
      } else if (auto* g = ON_Geometry::Cast(t.CustomMappingPrimitive())) {
        s = on3::convertAll({{g, 1}}, 0.001).front().shape;
      }
    } catch (const std::exception&) {
      return {};
    }
    if (s.IsNull()) return s;
    xf::Map by;
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) by.m[r][c] = out[r][c] * scale;
    by.t = Vec3{out[0][3], out[1][3], out[2][3]} * scale;
    return by.identity() ? s : xf::apply(s, by);
  }

  std::string picture(const std::string& path) {
    if (path.empty()) return "";
    const std::string name = fileName(path);
    if (auto it = embedded.find(name); it != embedded.end()) return it->second;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::EmbeddedFile);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) {
      auto* f = ON_EmbeddedFile::Cast(c);
      if (!f || fileName(utf8(f->Filename())) != name) continue;
      ON_Buffer b;
      if (!f->SaveToBuffer(b) || !b.Size()) continue;
      std::string bytes(std::size_t(b.Size()), '\0');
      b.SeekFromStart(0);
      b.Read(b.Size(), bytes.data());
      std::string as = name;
      // Another picture of that name may be here already.
      for (int n = 2; doc.state().pictures.count(as) && *doc.state().pictures.at(as) != bytes; ++n) {
        auto dot = name.find_last_of('.');
        as = name.substr(0, dot) + " " + std::to_string(n) + (dot == std::string::npos ? "" : name.substr(dot));
      }
      doc.editMaterials("Import pictures", [&](Document::State& st) { st.pictures[as] = std::make_shared<const std::string>(std::move(bytes)); });
      return embedded[name] = as;
    }
    try {
      return embedded[name] = keepPicture(doc, path);
    } catch (...) {
      return embedded[name] = path;  // reported by RenderReportMissingImageFiles
    }
  }

  static const char* unread(ON_Texture::TYPE t) {
    switch (unsigned(t)) {
      case 10: case 11: case 12: return "light inside";
      case 14: case 15: return "reflectivity";
      case 17: case 18: return "brushing";
      case 19: case 20: return "sheen";
      case 21: case 22: case 29: return "lacquer";
      case 23: case 24: return "refraction";
      case 26: return "ambient occlusion";
      case 28: return "displacement";
      default: return nullptr;
    }
  }
  // Pictures of directions are nearly all light blue; pictures of heights are grey.
  bool looksLikeNormals(const std::string& image) {
    auto b = pictureBytes(doc, image);
    auto p = b ? pictures::decode(*b) : std::nullopt;
    if (!p || p->rgba.size() < 4) return false;
    double sum[3] = {};
    std::size_t n = 0, ok = 0;
    for (std::size_t i = 0, step = std::max<std::size_t>(1, p->rgba.size() / 4 / 5000) * 4; i + 3 < p->rgba.size(); i += step, ++n) {
      double l = 0;
      for (std::size_t k = 0; k < 3; ++k) sum[k] += p->rgba[i + k], l += std::pow(p->rgba[i + k] / 127.5 - 1, 2);
      ok += p->rgba[i + 2] > 110 && std::abs(std::sqrt(l) - 1) < 0.2;
    }
    return ok > n * 9 / 10 && sum[2] / double(n) > 170 && std::abs(sum[0] / double(n) - 128) < 40 && std::abs(sum[1] / double(n) - 128) < 40;
  }

  RenderMaterial plain(const ON_Material& from) {
    ON_Material m(from);
    RenderMaterial r;
    const double mm = scale * units::mm(doc);   // of a unit of the file
    r.name = utf8(m.Name());
    r.type = "PBR";
    if (auto p = m.PhysicallyBased(); p && m.IsPhysicallyBased()) {
      r.base = color(p->BaseColor());
      r.metallic = float(p->Metallic()), r.roughness = float(p->Roughness()), r.reflectivity = float(p->Specular());
      r.opacity = float(p->Opacity()), r.ior = float(std::clamp(p->OpacityIOR(), 1.0, 3.0));
      r.clearcoat = float(p->Clearcoat()), r.clearcoatRoughness = float(p->ClearcoatRoughness()), r.sheen = float(p->Sheen());
      // Brighter than white: a colour and a strength.
      const ON_4fColor glow = p->Emission();
      const float top = std::max({glow.Red(), glow.Green(), glow.Blue(), 1.f});
      r.emission = color(ON_4fColor(glow.Red() / top, glow.Green() / top, glow.Blue() / top, 1.f)), r.emissionStrength = top;
      r.specularTint = float(p->SpecularTint()), r.sheenTint = float(p->SheenTint());
      if (r.opacity < 0.99f && std::abs(p->OpacityRoughness() - p->Roughness()) > 1e-4) r.opacityRoughness = float(p->OpacityRoughness());
      r.subsurface = float(p->Subsurface()), r.subsurfaceColor = color(p->SubsurfaceScatteringColor());
      r.anisotropy = float(p->Anisotropic()), r.anisotropyTurn = float(p->AnisotropicRotation());
    } else {
      r.type = "Custom";
      r.base = color(m.Diffuse());
      r.opacity = float(1 - m.Transparency());
      r.ior = float(std::clamp(m.m_index_of_refraction, 1.0, 3.0));
      r.roughness = float(1 - m.Shine() / ON_Material::MaxShine);
      const double k = m.Reflectivity();
      if (k > 0.01) {
        // Rhino's older materials: strong reflection in the reflection colour is metal, weak is polish.
        if (k > 0.5 && r.opacity > 0.9f) r.metallic = float(k), r.base = color(m.m_reflection), r.roughness = float(1 - m.m_reflection_glossiness);
        else r.reflectivity = float(std::min(1.0, 0.3 + k)), r.roughness = std::min(r.roughness, float(1 - m.m_reflection_glossiness));
      } else {
        r.reflectivity = m.Shine() > 0 ? 0.5f : 0;
      }
      Color e = color(m.Emission());
      if (!(e == Color{0, 0, 0})) r.emission = e;
    }
    for (int i = 0; i < m.m_textures.Count(); ++i) {
      const ON_Texture& x = m.m_textures[i];
      if (const char* what = unread(x.m_type)) said.insert("the texture for " + std::string(what) + " of " + (r.name.empty() ? "a material" : r.name) + " is left out: " AK_APP_NAME " has no place for it");
      for (auto& [slot, type] : kTypes) {
        if (x.m_type != type || r.slot(slot).used()) continue;
        TextureMap2D t;
        t.pattern = TexturePattern::Image;
        t.image = picture(utf8(x.m_image_file_reference.FullPath()));
        if (t.image.empty()) continue;
        t.on = x.m_bOn;
        t.amount = std::clamp(x.m_blend_constant_A, 0.0, 1.0);
        if (slot == TexSlot::Bump) {
          t.normalMap = looksLikeNormals(t.image);
          if (!t.normalMap) t.amount = 1, t.depth = std::max(x.m_blend_constant_A, 0.0);
        }
        if (slot == TexSlot::Color) {
          auto p = m.IsPhysicallyBased() ? m.PhysicallyBased() : nullptr;
          t.useAlpha = p ? p->UseBaseColorTextureAlphaForObjectAlphaTransparencyTexture() : m.UseDiffuseTextureAlphaForObjectTransparencyTexture();
        }
        t.repeat = x.m_wrapu != ON_Texture::WRAP::clamp_wrap;
        // u' = a u + b v + e, v' = c u + d v + f, taken apart into size, turn and place.
        double a = x.m_uvw[0][0], b = x.m_uvw[0][1], e = x.m_uvw[0][3], c = x.m_uvw[1][0], d = x.m_uvw[1][1], f = x.m_uvw[1][3];
        double ku = std::hypot(a, b), q = std::atan2(b, a), kv = d * std::cos(q) - c * std::sin(q);
        if (ku < 1e-12) ku = 1;
        if (std::abs(kv) < 1e-12) kv = 1;
        t.rotation = q * 180 / kPi;
        const double det = a * d - b * c;
        double ou = 0, ov = 0;
        if (std::abs(det) > 1e-18) ou = -(d * e - b * f) / det, ov = -(-c * e + a * f) / det;
        if (x.IsWcsBoxProjected() || x.IsWcsProjected()) {
          t.projection = x.IsWcsProjected() ? TexProjection::Flat : TexProjection::Box;
          t.width = mm / ku, t.height = mm / std::abs(kv);
          if (kv < 0) t.repeatV = -1;
          t.offsetU = ou * mm, t.offsetV = ov * mm;
          t.channel = 0;                    // Rhino lays these by the axes, whatever mappings the object has
        } else {
          t.projection = TexProjection::Channel, t.realSize = false;
          t.channel = x.m_mapping_channel_id > 0 && x.m_mapping_channel_id < 100000 ? int(x.m_mapping_channel_id) : 1;
          t.repeatU = ku, t.repeatV = kv, t.offsetU = ou, t.offsetV = ov;
        }
        r.slot(slot) = t;
      }
    }
    return r;
  }

  // Rhino's blend and double sided materials: two materials inside one of its render contents.
  std::optional<RenderMaterial> pairOf(const ON_Material& m, int depth = 0) {
    if (ON_UuidIsNil(m.RdkMaterialInstanceId())) return std::nullopt;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::RenderContent);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent())
      if (auto* q = ON_RenderMaterial::Cast(c); q && c->Id() == m.RdkMaterialInstanceId()) return pairOf(*q, depth);
    return std::nullopt;
  }
  std::optional<RenderMaterial> pairOf(const ON_RenderMaterial& q, int depth) {
    const ON_UUID type = q.TypeId();
    const bool two = type == ON_RenderContentType_DoubleSidedMaterial, blend = type == ON_RenderContentType_BlendMaterial || type == ON_RenderContentType_BlendMaterial_V8;
    if ((!two && !blend) || depth > 6) return std::nullopt;
    RenderMaterial r = newMaterial(two ? "DoubleSided" : "Blend");
    r.name = utf8(q.Name());
    std::vector<std::string> made2;
    auto kids = q.GetChildIterator();
    while (auto* k = kids.GetNextChild())
      if (auto* c = ON_RenderMaterial::Cast(k); c && made2.size() < 2) {
        RenderMaterial x;
        if (auto deeper = pairOf(*c, depth + 1)) x = *deeper;
        else x = plain(c->ToOnMaterial());
        if (x.name.empty()) x.name = utf8(c->Name()).empty() ? (r.name + (made2.empty() ? " 1" : " 2")) : utf8(c->Name());
        made2.push_back(shared(x));
      }
    if (made2.size() < 2) return std::nullopt;
    r.first = made2[0], r.second = made2[1];
    if (blend)
      for (auto* name : {L"mix-amount", L"mixer-amount", L"blend-amount"})
        if (auto v = q.GetParameter(name); !v.IsNull()) {
          r.mix = float(std::clamp(v.AsDouble(), 0.0, 1.0));
          break;
        }
    return r;
  }
  // The very same material may be there already: share it.
  std::string shared(const RenderMaterial& r) {
    for (auto& x : doc.state().materials) {
      RenderMaterial k = r;
      k.id = x->id;
      if (k == *x) return x->id;
    }
    return addMaterial(doc, r);
  }

  std::string material(int i) {
    if (i < 0) return "";
    if (auto it = made.find(i); it != made.end()) return it->second;
    auto* m = ON_Material::Cast(model.MaterialFromIndex(i).ModelComponent());
    if (!m || m->Index() != i) return made[i] = "";
    RenderMaterial r;
    bool own = false;
    ON_wString text;
    if (m->GetUserString(kMaterialJson, text)) {
      try {
        auto j = nlohmann::json::parse(utf8(text));
        if (j.contains("whole") ? j["whole"] == wholeGist(*m) : j.value("gist", "") == gist(*m)) r = texjson::material(j), own = true;
      } catch (...) {
      }
    }
    if (own) {
      if (r.id.rfind("akriti.plain.", 0) == 0) return made[i] = "";
      if (auto it = byOwnId.find(r.id); it != byOwnId.end()) return made[i] = it->second;
      for (auto& t : r.tex)
        if (t.pattern == TexturePattern::Image) t.image = picture(t.image);
      if (r.isPair()) {
        const std::string self = r.id;
        made[i] = "";                       // one that is made of itself ends here
        for (auto* k : {&r.first, &r.second}) {
          auto at = ownIndex.find(*k);
          *k = at == ownIndex.end() || *k == self ? "" : material(at->second);
        }
      }
    } else if (auto two = pairOf(*m)) {
      r = *two;
    } else {
      r = plain(*m);
      if (r.name.empty()) r.name = "Material";
    }
    std::string was = r.id, id = shared(r);
    if (own) byOwnId[was] = id;
    return made[i] = id;
  }
};

Reader::Reader(const ONX_Model& model, Document& doc, double scale) : p_(new Impl{model, doc, scale, {}, {}, {}, {}, {}}) {
  // Layers were read with the name of their material.
  std::map<std::string, int> named;
  ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::RenderMaterial);
  for (auto* c = it.FirstComponent(); c; c = it.NextComponent())
    if (auto* m = ON_Material::Cast(c)) {
      named.emplace(utf8(m->Name()), m->Index());
      ON_wString text;
      if (m->GetUserString(kMaterialJson, text)) try {
          p_->ownIndex.emplace(nlohmann::json::parse(utf8(text)).value("id", ""), m->Index());
        } catch (...) {
        }
    }
  std::map<LayerId, std::string> set;
  for (auto& l : doc.state().layers)
    if (auto k = named.find(l.material); !l.material.empty() && k != named.end()) set[l.id] = "";
  for (auto& [id, m] : set) m = p_->material(named[doc.layer(id)->material]);
  if (!set.empty())
    doc.editMaterials("Layer materials", [&](Document::State& st) {
      for (auto& l : st.layers)
        if (auto k = set.find(l.id); k != set.end()) l.material = k->second;
    });
}
void Reader::rest() {
  // Named materials that nothing uses are kept too; the unnamed ones are left behind.
  ONX_ModelComponentIterator it(p_->model, ON_ModelComponent::Type::RenderMaterial);
  std::vector<int> all;
  for (auto* c = it.FirstComponent(); c; c = it.NextComponent())
    if (auto* m = ON_Material::Cast(c); m && m->Name().IsNotEmpty()) all.push_back(m->Index());
  for (int i : all) p_->material(i);
}

Reader::~Reader() = default;

std::vector<std::string> Reader::said() const { return {p_->said.begin(), p_->said.end()}; }

void Reader::instance(const ON_3dmObjectAttributes& a, Object& o) {
  if (a.MaterialSource() == ON::material_from_parent) o.material = kMaterialByParent;
  else if (a.MaterialSource() == ON::material_from_object && a.m_material_index >= 0) o.material = p_->material(a.m_material_index);
}

void Reader::object(const ON_3dmObjectAttributes& a, const ON_Geometry& g, Object& o) {
  const int index = a.m_material_index;
  instance(a, o);
  auto* base = index < 0 ? nullptr : const_cast<ON_Material*>(ON_Material::Cast(p_->model.MaterialFromIndex(index).ModelComponent()));
  const std::string shown = o.material;
  if (ON_wString by; base && o.material != kMaterialByParent && a.GetUserString(kByLayer, by) && by == base->Name()) o.material.clear();
  // Single faces: their channel names a material through the one under them.
  auto face = [&](std::size_t f, int ch) {
    if (ch <= 0 || !base) return;
    if (auto* m = ON_Material::Cast(p_->model.ComponentFromId(ON_ModelComponent::Type::RenderMaterial, base->MaterialChannelIdFromIndex(ch)).ModelComponent()))
      if (std::string id = p_->material(m->Index()); !id.empty()) o.faceMaterials[o.names.faces[f]] = id;
  };
  if (auto* b = ON_Brep::Cast(&g); b && std::size_t(b->m_F.Count()) == o.names.faces.size())
    for (int f = 0; f < b->m_F.Count(); ++f) face(std::size_t(f), b->m_F[f].MaterialChannelIndex());
  if (auto* q = ON_SubD::Cast(&g); q && std::size_t(q->FaceCount()) == o.names.faces.size()) {
    std::size_t f = 0;
    auto it = q->FaceIterator();
    for (auto* x = it.FirstFace(); x; x = it.NextFace()) face(f++, x->MaterialChannelIndex());
  }
  // Which textures the object shows: some need more than the file says.
  bool byAxes = false;
  std::set<int> byChannel;
  auto look = [&](const std::string& id) {
    if (auto m = documentMaterial(p_->doc, id))
      for (auto& t : m->tex)
        if (t.active()) t.projection == TexProjection::Channel ? void(byChannel.insert(t.channel)) : void(byAxes = byAxes || !t.alongGrain);
  };
  look(shown);
  if (auto* l = p_->doc.layer(o.layer); l && shown.empty()) look(l->material);
  for (auto& [n, id] : o.faceMaterials) look(id);

  auto decals = std::make_shared<std::vector<Decal>>();
  {
    std::vector<std::shared_ptr<ON_Decal>> all;
    a.GetDecalArray(all);
    for (auto& q : all)
      if (q)
        if (auto d = p_->decal(*q)) decals->push_back(std::move(*d));
  }
  const auto& refs = a.m_rendering_attributes.m_mappings;
  const ON_MappingRef* ref = a.m_rendering_attributes.MappingRef(ON_UniversalRenderEngineId);
  if (!ref && refs.Count()) ref = &refs[0];
  auto out = std::make_shared<ObjectMapping>();
  bool any = false, axes = false;
  // Design Studio's own copy, where Rhino changed nothing: exact, and moved along if the object was.
  for (int i = 0; ref && i < ref->m_mapping_channels.Count(); ++i) {
    const ON_MappingChannel& mc = ref->m_mapping_channels[i];
    auto* t = ON_TextureMapping::Cast(p_->model.ComponentFromId(ON_ModelComponent::Type::TextureMapping, mc.m_mapping_id).ModelComponent());
    ON_wString text;
    if (!t || !t->GetUserString(kMappingJson, text)) continue;
    try {
      const auto j = nlohmann::json::parse(utf8(text));
      if (j.contains("gist")) {
        ON_MappingRef rest(*ref);           // it was taken before the axes were added
        for (int k = rest.m_mapping_channels.Count() - 1; k >= 0; --k)
          if (rest.m_mapping_channels[k].m_mapping_channel_id == ON_ObjectRenderingAttributes::OCSMappingChannelId()) rest.m_mapping_channels.Remove(k);
        if (j["gist"] != mappingGist(p_->model, rest)) break;
      }
      auto m = std::make_shared<ObjectMapping>(*texjson::mapping(j));
      if (j.contains("decals") && j["decals"].size() == decals->size()) {
        for (std::size_t k = 0; k < decals->size(); ++k) {
          // The picture's name here, and the rest as it was written unless Rhino changed it.
          Decal d = texjson::decal(j["decals"][k]);
          d.image = p_->picture(d.image);
          (*decals)[k] = std::move(d);
        }
      } else if (j.contains("decals") && decals->empty() && !j.contains("decalCount")) {
        for (auto& jd : j["decals"]) decals->push_back(texjson::decal(jd));
      }
      xf::Map by;
      for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) by.m[r][c] = mc.m_object_xform[r][c] * p_->scale;
      by.t = Vec3{mc.m_object_xform[0][3], mc.m_object_xform[1][3], mc.m_object_xform[2][3]} * p_->scale;
      if (!by.identity()) mapping::carryAlong(*m, *decals, o.shape, {by.m[0][0], by.m[1][0], by.m[2][0]}, {by.m[0][1], by.m[1][1], by.m[2][1]}, {by.m[0][2], by.m[1][2], by.m[2][2]}, by.t);
      o.mapping = m;
      if (!decals->empty()) o.decals = decals;
      return;
    } catch (...) {
    }
    break;
  }
  if (!decals->empty()) o.decals = decals;
  for (int i = 0; ref && i < ref->m_mapping_channels.Count(); ++i) {
    const ON_MappingChannel& mc = ref->m_mapping_channels[i];
    auto* t = ON_TextureMapping::Cast(p_->model.ComponentFromId(ON_ModelComponent::Type::TextureMapping, mc.m_mapping_id).ModelComponent());
    if (!t) continue;
    // The object may have been moved since: the mapping goes with it.
    ON_Xform back = mc.m_object_xform, P = t->m_Pxyz;
    if (!back.Invert()) back = ON_Xform::IdentityTransformation;
    P = P * back;
    Vec3 row[3];
    double k[3];
    for (int r = 0; r < 3; ++r) {
      row[r] = {P[r][0], P[r][1], P[r][2]};
      k[r] = row[r].length();
      if (k[r] > 1e-15) row[r] = row[r] / k[r];
    }
    if (k[0] < 1e-15 || k[1] < 1e-15 || k[2] < 1e-15) continue;
    TextureMapping c;
    c.frame.xAxis = row[0];
    c.frame.yAxis = (row[1] - row[0] * row[1].dot(row[0])).normalized();
    const bool mirrored = row[0].cross(row[1]).dot(row[2]) < 0;
    // The point that lands on the middle of the mapping.
    ON_Xform inv = P;
    if (!inv.Invert()) continue;
    ON_3dPoint mid = inv * ON_3dPoint(0, 0, 0);
    const double s = p_->scale;
    c.frame.origin = Vec3{mid.x, mid.y, mid.z} * s;
    c.size = {2 / k[0] * s, 2 / k[1] * s, 2 / k[2] * s * (mirrored ? -1 : 1)};
    if (t->m_type == ON_TextureMapping::TYPE::ocs_mapping || mc.m_mapping_channel_id == ON_ObjectRenderingAttributes::OCSMappingChannelId()) {
      ON_3dPoint corner = inv * ON_3dPoint(-1, -1, -1);
      out->frame = Plane{Vec3{corner.x, corner.y, corner.z} * s, c.frame.xAxis, c.frame.yAxis};
      out->mirrored = mirrored, out->frameSet = axes = true;
      continue;
    }
    c.channel = mc.m_mapping_channel_id;
    c.name = utf8(t->Name());
    c.capped = t->m_bCapped;
    c.divided = t->m_texture_space == ON_TextureMapping::TEXTURE_SPACE::divided;
    c.ray = t->m_projection == ON_TextureMapping::PROJECTION::ray_projection;
    switch (t->m_type) {
      case ON_TextureMapping::TYPE::plane_mapping: c.type = MappingType::Planar; break;
      case ON_TextureMapping::TYPE::box_mapping: c.type = MappingType::Box; break;
      case ON_TextureMapping::TYPE::cylinder_mapping: c.type = MappingType::Cylindrical; break;
      case ON_TextureMapping::TYPE::sphere_mapping: c.type = MappingType::Spherical; break;
      case ON_TextureMapping::TYPE::srfp_mapping: c.type = MappingType::Surface; break;
      case ON_TextureMapping::TYPE::srf_mapping_primitive:
      case ON_TextureMapping::TYPE::brep_mapping_primitive:
      case ON_TextureMapping::TYPE::mesh_mapping_primitive:
        // Unwrapped or custom: by the coordinates of the mesh or surface kept with it.
        c.type = MappingType::Custom, c.custom = p_->primitive(*t, inv);
        c.frame = Plane{}, c.size = {1000, 1000, 1000};
        if (c.custom.IsNull()) {
          c.type = MappingType::Surface;
          p_->said.insert("a custom texture mapping had nothing to go by and lies along the surface now");
        }
        break;
      default: continue;
    }
    // Rhino's own repeat, turn and offset.
    const ON_Xform& u = t->m_uvw;
    double ku = std::hypot(u[0][0], u[1][0]), q = std::atan2(u[1][0], u[0][0]), kv = u[1][1] * std::cos(q) - u[0][1] * std::sin(q);
    if (ku > 1e-12 && std::abs(kv) > 1e-12) c.repeat = {ku, kv, 1}, c.rotation = {0, 0, q * 180 / kPi}, c.offset = {u[0][3], u[1][3], 0};
    if (c.type == MappingType::Surface && turnedOver(o.shape)) c.offset = c.offset + (mapping::adjust(c, {1, 0, 0}) - mapping::adjust(c, {})), c.repeat.x = -c.repeat.x;
    byChannel.erase(c.channel);
    out->channels.push_back(std::move(c));
    any = true;
  }
  // A picture on a face seen from behind runs along its surface there, and is not turned round.
  if (turnedOver(o.shape))
    for (int ch : byChannel) {
      TextureMapping c;
      c.channel = std::max(ch, 1), c.repeat.x = -1, c.offset.x = 1;
      out->channels.push_back(c), any = true;
    }
  // Without axes of their own, textures of real size lie by the world's.
  if (!axes && byAxes) {
    const Plane own = mapping::autoFrame(o.shape);
    if (!(own.xAxis == Vec3{1, 0, 0} && own.yAxis == Vec3{0, 1, 0})) out->frame = Plane{}, out->frameSet = axes = true;
  }
  if (!any && !axes) return;
  std::sort(out->channels.begin(), out->channels.end(), [](auto& x, auto& y) { return x.channel < y.channel; });
  if (!axes) out->frame = mapping::autoFrame(o.shape);
  o.mapping = out;
}

}  // namespace ak::render3dm
#endif
