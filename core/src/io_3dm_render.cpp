#if AKRITI_HAVE_3DM
#include "io_3dm_render.hpp"

#include "texture_json.hpp"

#include <akriti/mapping.hpp>
#include <akriti/procedural.hpp>
#include <akriti/tessellate.hpp>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace ak::render3dm {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr const wchar_t* kMaterialJson = L"akriti.material";
constexpr const wchar_t* kMappingJson = L"akriti.mapping";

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

bool grainy(const RenderMaterial& m) {
  for (auto& t : m.tex)
    if (t.active() && t.projection == TexProjection::Box && t.alongGrain) return true;
  return false;
}
std::string plainId(const Object& o) { return "akriti.plain." + std::to_string(o.id); }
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

  // The picture for a texture slot: its own, or the pattern drawn out.
  std::string picture(const TextureMap2D& t, TexSlot s, int& w, int& h) {
    w = h = 0;
    if (t.pattern == TexturePattern::Image) {
      auto b = pictureBytes(doc, t.image);
      if (!b) return t.image;
      std::string name = fileName(t.image);
      embed(name, *b);
      return name;
    }
    TextureMap2D k = t;
    const bool grey = s == TexSlot::Bump;
    PatternImage p = makePattern(k, 1024);
    w = p.width, h = p.height;
    std::vector<std::uint8_t> rgb;
    if (grey) {
      rgb.resize(std::size_t(w) * h * 3);
      for (std::size_t i = 0; i < std::size_t(w) * h; ++i) rgb[i * 3] = rgb[i * 3 + 1] = rgb[i * 3 + 2] = t.invert ? 255 - p.rgba[i * 4 + 1] : p.rgba[i * 4 + 1];
    } else {
      rgb = colourPattern(k, p);
    }
    std::string bytes;
    stbi_write_jpg_to_func([](void* c, void* d, int n) { static_cast<std::string*>(c)->append(static_cast<char*>(d), std::size_t(n)); }, &bytes, w, h, 3, rgb.data(), 92);
    // The same pattern in the same colours is one file.
    std::size_t hash = std::hash<std::string>{}(bytes);
    char tail[24];
    std::snprintf(tail, sizeof tail, "_%08x.jpg", unsigned(hash ^ (hash >> 32)));
    std::string name = std::string("akriti_") + patternName(t.pattern) + tail;
    embed(name, bytes);
    return name;
  }

  // `unit`: real length of a unit of the object's mapping, when its textures go by a channel.
  int material(const RenderMaterial& m, const std::map<int, std::pair<double, double>>& unit) {
    std::string key = m.id;
    for (auto& t : m.tex)
      if (t.active() && t.projection == TexProjection::Box)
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
      x.m_blend_constant_A = slot == TexSlot::Bump ? std::clamp(t.amount * t.depth, 0.0, 1.0) : t.amount;
      x.m_wrapu = x.m_wrapv = t.repeat ? ON_Texture::WRAP::repeat_wrap : ON_Texture::WRAP::clamp_wrap;
      double rw, rh, q[6];
      if (t.pattern == TexturePattern::Image) pictureSize(t.image, w, h);
      repeatSize(t, w, h, rw, rh);
      textureMatrix(t, rw, rh, q);
      double ku = 1, kv = 1;
      if (t.projection == TexProjection::Channel) {
        x.m_mapping_channel_id = unsigned(t.channel);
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
    nlohmann::json j = texjson::material(m);
    j["gist"] = gist(o);
    o.SetUserString(kMaterialJson, wide(j.dump()).Array());
    if (auto it = faceUse.find(m.id); it != faceUse.end())
      for (auto& id : it->second) o.MaterialChannelIndexFromId(id, true);
    auto* added = ON_Material::Cast(model.AddModelComponent(o, true).ModelComponent());
    return index[key] = added ? added->Index() : -1;
  }

  void pictureSize(const std::string& image, int& w, int& h);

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
      u = v = 1;
      for (std::size_t i = 0; i + 1 < s.mm.size(); i += 2) u = std::max(u, double(s.mm[i])), v = std::max(v, double(s.mm[i + 1]));
    } else {
      mapping::unitSize(c, c.type == MappingType::Box ? 3 : 1, u, v);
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
    const Vec3 z = mapping::adjust(c, {}), x = mapping::adjust(c, {1, 0, 0}) - z, y = mapping::adjust(c, {0, 1, 0}) - z, w = mapping::adjust(c, {0, 0, 1}) - z;
    t.m_uvw = ON_Xform::IdentityTransformation;
    for (int r = 0; r < 3; ++r) {
      auto at = [&](const Vec3& v) { return r == 0 ? v.x : r == 1 ? v.y : v.z; };
      t.m_uvw[r][0] = at(x), t.m_uvw[r][1] = at(y), t.m_uvw[r][2] = at(w), t.m_uvw[r][3] = at(z);
    }
    return add(t);
  }

  ON_UUID add(ON_TextureMapping& t) {
    ON_UUID id;
    ON_CreateUuid(id);
    t.SetId(id);
    auto* a = ON_TextureMapping::Cast(model.AddModelComponent(t, true).ModelComponent());
    return a ? a->Id() : ON_nil_uuid;
  }
};

// Width and height from a picture's own header, without unpacking it (PNG, JPEG and BMP).
void Writer::Impl::pictureSize(const std::string& image, int& w, int& h) {
  auto b = pictureBytes(doc, image);
  if (!b) return;
  auto* p = reinterpret_cast<const std::uint8_t*>(b->data());
  const std::size_t n = b->size();
  if (n > 24 && p[0] == 0x89 && p[1] == 'P') {
    w = p[16] << 24 | p[17] << 16 | p[18] << 8 | p[19], h = p[20] << 24 | p[21] << 16 | p[22] << 8 | p[23];
  } else if (n > 26 && p[0] == 'B' && p[1] == 'M') {
    w = p[18] | p[19] << 8 | p[20] << 16, h = std::abs(int(p[22] | p[23] << 8 | p[24] << 16 | p[25] << 24));
  } else if (n > 4 && p[0] == 0xff && p[1] == 0xd8) {
    for (std::size_t i = 2; i + 9 < n;) {
      if (p[i] != 0xff) break;
      const int m = p[i + 1], len = p[i + 2] << 8 | p[i + 3];
      if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
        h = p[i + 5] << 8 | p[i + 6], w = p[i + 7] << 8 | p[i + 8];
        break;
      }
      i += 2 + std::size_t(len);
    }
  }
}

Writer::Writer(ONX_Model& model, const Document& doc, bool all) : p_(new Impl{model, doc, {}, {}, {}, {}}) {
  for (auto& [id, o] : doc.state().objects)
    for (auto& [face, mat] : o->faceMaterials)
      if (auto m = documentMaterial(doc, mat)) {
        auto base = materialOf(doc, *o);
        p_->faceUse[base ? base->id : plainId(*o)].push_back(p_->idFor(m->id));
      }
  for (auto& [id, o] : doc.state().objects)
    for (auto& [face, mat] : o->faceMaterials)
      if (auto m = documentMaterial(doc, mat)) p_->material(*m, {});
  for (auto& m : doc.state().materials)
    if (all) p_->material(*m, {});
  for (auto& l : doc.state().layers)
    if (auto m = l.material.empty() ? nullptr : documentMaterial(doc, l.material)) p_->material(*m, {});
}
Writer::~Writer() = default;

void Writer::object(const Object& o, ON_3dmObjectAttributes& a, ON_Object* geometry) {
  auto m = materialOf(p_->doc, o);
  if (!o.mapping) return;
  auto& r = a.m_rendering_attributes;
  const ON_UUID renderer = ON_UniversalRenderEngineId;
  std::map<int, std::pair<double, double>> unit;
  if (m)
    for (auto& t : m->tex)
      if (t.active() && t.projection == TexProjection::Box)
        if (auto* c = o.mapping->channel(t.channel)) unit[t.channel] = p_->unitOf(o, *c);
  const bool faces = !o.faceMaterials.empty();
  if (m && (!materialFromLayer(o) || !unit.empty() || faces || (p_->doc.layer(o.layer) && p_->doc.layer(o.layer)->material.empty()))) {
    int i = p_->material(*m, unit);
    a.m_material_index = i;
    a.SetMaterialSource(ON::material_from_object);
  }
  if (auto* b = faces ? ON_Brep::Cast(geometry) : nullptr; b && std::size_t(b->m_F.Count()) == o.names.faces.size()) {
    auto* base = ON_Material::Cast(p_->model.MaterialFromIndex(a.m_material_index).ModelComponent());
    if (!base) {
      // Faces with a material on a part without one: a plain material under them.
      RenderMaterial plain;
      plain.id = plainId(o), plain.name = "Plain " + std::to_string(o.id);
      plain.base = p_->doc.displayColor(o);
      a.m_material_index = p_->material(plain, {});
      a.SetMaterialSource(ON::material_from_object);
      base = ON_Material::Cast(p_->model.MaterialFromIndex(a.m_material_index).ModelComponent());
    }
    for (int f = 0; base && f < b->m_F.Count(); ++f)
      if (auto it = o.faceMaterials.find(o.names.faces[std::size_t(f)]); it != o.faceMaterials.end())
        if (auto k = documentMaterial(p_->doc, it->second)) {
          int ch = const_cast<ON_Material*>(base)->MaterialChannelIndexFromId(p_->idFor(k->id), false);
          if (ch > 0) b->m_F[f].SetMaterialChannelIndex(ch);
        }
  }
  for (auto& c : o.mapping->channels)
    if (ON_UUID id = p_->mapping(o, c); ON_UuidIsNotNil(id)) r.AddMappingChannel(renderer, c.channel, id);
  // The part's own axes, and beside them everything exactly as Akriti has it.
  const bool world = o.mapping->frame.xAxis == Vec3{1, 0, 0} && o.mapping->frame.yAxis == Vec3{0, 1, 0} && o.mapping->frame.origin == Vec3{};
  if ((m || faces) && (!world || !o.mapping->channels.empty() || (m && grainy(*m)))) {
    bool mir = false;
    Plane f = m && grainy(*m) ? mapping::grainFrame(*o.mapping, mir) : o.mapping->frame;
    ON_TextureMapping t;
    t.SetOcsMapping(ON_Plane(pnt(f.origin), dir(f.xAxis), dir(f.yAxis)));
    t.SetUserString(kMappingJson, wide(texjson::mapping(*o.mapping).dump()).Array());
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

  RenderMaterial plain(const ON_Material& from) {
    ON_Material m(from);
    RenderMaterial r;
    r.name = utf8(m.Name());
    r.type = "PBR";
    if (auto p = m.PhysicallyBased(); p && m.IsPhysicallyBased()) {
      r.base = color(p->BaseColor());
      r.metallic = float(p->Metallic()), r.roughness = float(p->Roughness()), r.reflectivity = float(p->Specular());
      r.opacity = float(p->Opacity()), r.ior = float(std::clamp(p->OpacityIOR(), 1.0, 3.0));
      r.clearcoat = float(p->Clearcoat()), r.clearcoatRoughness = float(p->ClearcoatRoughness()), r.sheen = float(p->Sheen());
      r.emission = color(p->Emission());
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
      for (auto& [slot, type] : kTypes) {
        if (x.m_type != type || r.slot(slot).used()) continue;
        TextureMap2D t;
        t.pattern = TexturePattern::Image;
        t.image = picture(utf8(x.m_image_file_reference.FullPath()));
        if (t.image.empty()) continue;
        t.on = x.m_bOn;
        t.amount = std::clamp(x.m_blend_constant_A, 0.0, 1.0);
        if (slot == TexSlot::Bump) t.depth = 0.5;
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
          t.width = scale / ku, t.height = scale / std::abs(kv);
          if (kv < 0) t.repeatV = -1;
          t.offsetU = ou * scale, t.offsetV = ov * scale;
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
        if (j.value("gist", "") == gist(*m)) r = texjson::material(j), own = true;
      } catch (...) {
      }
    }
    if (own) {
      if (r.id.rfind("akriti.plain.", 0) == 0) return made[i] = "";
      if (auto it = byOwnId.find(r.id); it != byOwnId.end()) return made[i] = it->second;
      for (auto& t : r.tex)
        if (t.pattern == TexturePattern::Image) t.image = picture(t.image);
    } else {
      r = plain(*m);
      if (r.name.empty()) r.name = "Material";
    }
    // The very same material is there already: share it.
    for (auto& x : doc.state().materials) {
      RenderMaterial k = r;
      k.id = x->id;
      if (k == *x) {
        if (own) byOwnId[r.id] = x->id;
        return made[i] = x->id;
      }
    }
    std::string was = r.id, id = addMaterial(doc, r);
    if (own) byOwnId[was] = id;
    return made[i] = id;
  }
};

Reader::Reader(const ONX_Model& model, Document& doc, double scale) : p_(new Impl{model, doc, scale, {}, {}, {}}) {
  // Layers were read with the name of their material.
  std::map<std::string, int> named;
  ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::RenderMaterial);
  for (auto* c = it.FirstComponent(); c; c = it.NextComponent())
    if (auto* m = ON_Material::Cast(c)) named.emplace(utf8(m->Name()), m->Index());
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

void Reader::object(const ON_3dmObjectAttributes& a, const ON_Geometry& g, Object& o) {
  const int index = a.m_material_index;
  if (a.MaterialSource() == ON::material_from_object && index >= 0) o.material = p_->material(index);
  // Single faces: their channel names a material through the one under them.
  if (auto* b = ON_Brep::Cast(&g); b && index >= 0 && std::size_t(b->m_F.Count()) == o.names.faces.size())
    if (auto* base = const_cast<ON_Material*>(ON_Material::Cast(p_->model.MaterialFromIndex(index).ModelComponent())))
      for (int f = 0; f < b->m_F.Count(); ++f)
        if (int ch = b->m_F[f].MaterialChannelIndex(); ch > 0)
          if (auto* m = ON_Material::Cast(p_->model.ComponentFromId(ON_ModelComponent::Type::RenderMaterial, base->MaterialChannelIdFromIndex(ch)).ModelComponent()))
            if (std::string id = p_->material(m->Index()); !id.empty()) o.faceMaterials[o.names.faces[std::size_t(f)]] = id;
  const auto& refs = a.m_rendering_attributes.m_mappings;
  if (!refs.Count()) return;
  const ON_MappingRef* ref = a.m_rendering_attributes.MappingRef(ON_UniversalRenderEngineId);
  if (!ref) ref = &refs[0];
  auto out = std::make_shared<ObjectMapping>();
  bool any = false, axes = false;
  for (int i = 0; i < ref->m_mapping_channels.Count(); ++i) {
    const ON_MappingChannel& mc = ref->m_mapping_channels[i];
    auto* t = ON_TextureMapping::Cast(p_->model.ComponentFromId(ON_ModelComponent::Type::TextureMapping, mc.m_mapping_id).ModelComponent());
    if (!t) continue;
    ON_wString text;
    if (mc.m_object_xform.IsIdentity(1e-9) && std::abs(p_->scale - 1) < 1e-12 && t->GetUserString(kMappingJson, text)) {
      try {
        o.mapping = texjson::mapping(nlohmann::json::parse(utf8(text)));
        return;  // all of it, exactly
      } catch (...) {
      }
    }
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
      case ON_TextureMapping::TYPE::srfp_mapping:
      case ON_TextureMapping::TYPE::srf_mapping_primitive:
      case ON_TextureMapping::TYPE::brep_mapping_primitive:
      case ON_TextureMapping::TYPE::mesh_mapping_primitive: c.type = MappingType::Surface; break;
      default: continue;
    }
    // Rhino's own repeat, turn and offset.
    const ON_Xform& u = t->m_uvw;
    double ku = std::hypot(u[0][0], u[1][0]), q = std::atan2(u[1][0], u[0][0]), kv = u[1][1] * std::cos(q) - u[0][1] * std::sin(q);
    if (ku > 1e-12 && std::abs(kv) > 1e-12) c.repeat = {ku, kv, 1}, c.rotation = {0, 0, q * 180 / kPi}, c.offset = {u[0][3], u[1][3], 0};
    out->channels.push_back(std::move(c));
    any = true;
  }
  if (!any && !axes) return;
  std::sort(out->channels.begin(), out->channels.end(), [](auto& x, auto& y) { return x.channel < y.channel; });
  if (!axes) out->frame = mapping::autoFrame(o.shape);
  o.mapping = out;
}

}  // namespace ak::render3dm
#endif
