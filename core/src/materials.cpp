#include <akriti/materials.hpp>

#include "texture_json.hpp"

#include <akriti/blocks.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/lighting.hpp>
#include <akriti/mapping.hpp>
#include <akriti/pictures.hpp>
#include <akriti/procedural.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <random>
#include <set>
#include <sstream>

namespace ak {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string trimmed(std::string s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  while (!s.empty() && s.front() == ' ') s.erase(s.begin());
  return s;
}
std::string newId() {
  static std::mt19937_64 rng{std::random_device{}()};
  std::ostringstream os;
  os << "m" << std::hex << (rng() & 0xffffffffffffull);
  return os.str();
}
std::string baseName(const std::string& p) {
  auto s = p.find_last_of("/\\");
  return s == std::string::npos ? p : p.substr(s + 1);
}
std::filesystem::path utf8Path(const std::string& p) {
  return std::filesystem::path(std::u8string(p.begin(), p.end()));
}
std::shared_ptr<const std::string> readFile(const std::string& path) {
  std::error_code ec;
  auto fp = utf8Path(path);
  if (!std::filesystem::is_regular_file(fp, ec)) return nullptr;
  std::ifstream f(fp, std::ios::binary);
  if (!f) return nullptr;
  std::ostringstream ss;
  ss << f.rdbuf();
  return std::make_shared<const std::string>(ss.str());
}

const char* kPatternNames[] = {"Plain", "Wood", "Marble", "Brick", "Concrete", "Tiles", "Checker", "Brushed", "Stone", "Fabric",
                               "Granite", "Noise", "Grid", "Dots", "Gradient", "Hatch", "CrossHatch", "Leather", "Speckle",
                               "Terrazzo", "Waves", "Stucco", "Image"};
static_assert(sizeof(kPatternNames) / sizeof(kPatternNames[0]) == kPatternCount);

}  // namespace

const char* patternName(TexturePattern p) { return kPatternNames[std::clamp(int(p), 0, kPatternCount - 1)]; }
std::optional<TexturePattern> patternFromName(const std::string& name) {
  for (int i = 0; i < kPatternCount; ++i)
    if (lower(kPatternNames[i]) == lower(name)) return TexturePattern(i);
  return std::nullopt;
}
const char* texSlotName(TexSlot s) {
  static const char* n[] = {"Color", "Bump", "Roughness", "Metallic", "Opacity", "Emission"};
  return n[int(s)];
}

const std::vector<std::string>& materialTypes() {
  static const std::vector<std::string> t = {"Custom", "PBR", "Metal", "Glass", "Paint", "Plaster", "Plastic", "Picture", "Gem", "Emission", "Blend", "DoubleSided"};
  return t;
}

RenderMaterial newMaterial(const std::string& type) {
  RenderMaterial m;
  m.type = type;
  m.name = type;
  if (type == "Custom") {
    // As in Rhino: white, matte, no reflection.
    m.roughness = 1, m.reflectivity = 0;
  } else if (type == "PBR") {
    m.name = "Physically based";
    m.base = {204, 204, 204}, m.roughness = 0.5f;
  } else if (type == "Metal") {
    m.base = {200, 202, 206}, m.metallic = 1, m.roughness = 0.2f;
  } else if (type == "Glass") {
    m.base = {232, 242, 244}, m.roughness = 0.02f, m.opacity = 0.18f, m.ior = 1.52f;
  } else if (type == "Paint") {
    m.base = {214, 84, 60}, m.roughness = 0.4f, m.clearcoat = 0.4f;
  } else if (type == "Plaster") {
    m.base = {240, 238, 232}, m.roughness = 1, m.reflectivity = 0;
  } else if (type == "Plastic") {
    m.base = {236, 236, 232}, m.roughness = 0.3f;
  } else if (type == "Picture") {
    m.base = {255, 255, 255}, m.roughness = 0.9f, m.reflectivity = 0.2f;
    auto& t = m.slot(TexSlot::Color);
    t.pattern = TexturePattern::Image;
    t.projection = TexProjection::Channel;
    t.realSize = false, t.repeat = false, t.width = 1;
  } else if (type == "Gem") {
    m.base = {200, 30, 60}, m.roughness = 0.02f, m.opacity = 0.45f, m.ior = 1.76f;
  } else if (type == "Emission") {
    m.base = {0, 0, 0}, m.roughness = 1, m.reflectivity = 0, m.emission = {255, 244, 224}, m.emissionStrength = 2;
  }
  return m;
}

bool typeHas(const std::string& type, const std::string& what) {
  auto in = [](const std::string& x, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* k) { return x == k; }); };
  if (type == "DoubleSided") return false;
  if (type == "Blend") return what == "Opacity";   // the texture that says how much of the second shows
  if (type == "Custom" || type == "PBR") return true;
  if (type == "Emission") return in(what, {"emission", "Emission"});
  if (what == "base" || what == "Color") return true;
  if (what == "Bump") return !in(type, {"Glass", "Gem"});
  if (what == "roughness") return in(type, {"Metal", "Plastic", "Paint", "Glass", "Gem"});
  if (what == "Roughness") return in(type, {"Metal", "Plastic", "Paint"});
  if (what == "reflectivity") return in(type, {"Plastic", "Paint", "Picture"});
  if (what == "opacity") return in(type, {"Glass", "Gem", "Plastic", "Picture"});
  if (what == "Opacity") return in(type, {"Plastic", "Picture"});
  if (what == "ior" || what == "opacityRoughness") return in(type, {"Glass", "Gem"});
  if (what == "anisotropy") return type == "Metal";
  if (what == "clearcoat") return type == "Paint";
  if (what == "unlit") return type == "Picture";
  return false;
}

std::vector<std::string> changeMaterialType(RenderMaterial& m, const std::string& type) {
  std::vector<std::string> lost;
  if (m.type == type) return lost;
  const RenderMaterial std = newMaterial(m.type);   // what was never touched needs no keeping
  RenderMaterial n = newMaterial(type);
  n.id = m.id, n.name = m.name, n.group = m.group, n.notes = m.notes;
  n.first = m.first, n.second = m.second, n.mix = m.mix;
  if (m.type != "Emission" && type != "Emission" && type != "Picture" && !m.isPair()) n.base = m.base;
  if (type == "Emission" && m.type != "Emission") n.emission = m.base;
  if (m.type == "Emission" && type != "Emission") n.base = m.emission;
  const bool whole = type == "Custom" || type == "PBR";
  auto keep = [&](const char* what, const char* said, auto RenderMaterial::* v) {
    if (m.isPair()) return;
    if (m.*v == std.*v && !whole) return;
    if (typeHas(type, what)) n.*v = m.*v;
    else if (!(m.*v == std.*v)) lost.push_back(said);
  };
  if (m.type != "Emission" || !whole) {
    keep("metallic", "metallic", &RenderMaterial::metallic), keep("roughness", "gloss", &RenderMaterial::roughness);
    keep("reflectivity", "reflectivity", &RenderMaterial::reflectivity), keep("opacity", "transparency", &RenderMaterial::opacity);
    keep("ior", "refraction", &RenderMaterial::ior), keep("clearcoat", "lacquer", &RenderMaterial::clearcoat);
    keep("clearcoat", "lacquer gloss", &RenderMaterial::clearcoatRoughness), keep("sheen", "sheen", &RenderMaterial::sheen);
    keep("sheen", "sheen tint", &RenderMaterial::sheenTint), keep("reflectivity", "reflection tint", &RenderMaterial::specularTint);
    keep("opacityRoughness", "clarity", &RenderMaterial::opacityRoughness), keep("anisotropy", "brushing", &RenderMaterial::anisotropy);
    keep("anisotropy", "brushing direction", &RenderMaterial::anisotropyTurn), keep("subsurface", "light inside", &RenderMaterial::subsurface);
    keep("subsurface", "colour inside", &RenderMaterial::subsurfaceColor), keep("unlit", "flat, without light", &RenderMaterial::unlit);
    if (type != "Emission") keep("emission", "glow", &RenderMaterial::emission), keep("emission", "glow strength", &RenderMaterial::emissionStrength);
  } else {
    n.reflectivity = 0.5f;   // what glowed becomes the colour
  }
  for (int k = 0; k < kTexSlots; ++k) {
    const auto& t = m.tex[std::size_t(k)];
    if (!t.used()) continue;
    bool fits = typeHas(type, texSlotName(TexSlot(k)));
    if (type == "Picture" && TexSlot(k) == TexSlot::Color && t.pattern != TexturePattern::Image) fits = false;
    if (m.isBlend() || type == "Blend") fits = false;   // there the slot means something else
    if (fits) n.tex[std::size_t(k)] = t;
    else lost.push_back(std::string(TexSlot(k) == TexSlot::Color ? "colour" : lower(texSlotName(TexSlot(k)))) + " texture");
  }
  m = n;
  return lost;
}

// ---- lookup -----------------------------------------------------------------------------------

const RenderMaterial* findMaterial(const std::string& name) {
  const std::string n = lower(trimmed(name));
  if (n.empty()) return nullptr;
  for (auto& m : materialLibrary())
    if (lower(m.name) == n) return &m;
  for (auto& m : materialLibrary())
    if (lower(m.name).rfind(n, 0) == 0) return &m;
  for (auto& m : materialLibrary())
    if (lower(m.name).find(n) != std::string::npos) return &m;
  return nullptr;
}

MaterialPtr documentMaterial(const Document& doc, const std::string& key) {
  if (key.empty()) return nullptr;
  const auto& ms = doc.state().materials;
  for (auto& m : ms)
    if (m->id == key) return m;
  const std::string n = lower(trimmed(key));
  for (auto& m : ms)
    if (lower(m->name) == n) return m;
  return nullptr;
}

void upgradeTextureSizes(Document& doc) {
  // Before this, a texture's millimetres were taken as units of the model. What was typed to look right in a
  // file in metres stays as it looked; a library material nobody touched gets its true size at last.
  const double mm = units::mm(doc);
  if (mm == 1 || doc.state().materials.empty()) return;
  doc.editMaterials("Texture sizes", [&](Document::State& st) {
    for (auto& m : st.materials) {
      RenderMaterial n = *m;
      const RenderMaterial* lib = nullptr;
      for (auto& l : materialLibrary())
        if (l.name == m->name) lib = &l;
      for (int k = 0; k < kTexSlots; ++k) {
        auto& t = n.tex[std::size_t(k)];
        if (!t.used()) continue;
        if (lib && lib->tex[std::size_t(k)].width == t.width && lib->tex[std::size_t(k)].height == t.height) continue;
        if (atRealSize(t)) t.width *= mm, t.height *= mm, t.joint *= mm, t.offsetU *= mm, t.offsetV *= mm;
        t.depth *= mm;
      }
      if (!(n == *m)) m = std::make_shared<const RenderMaterial>(std::move(n));
    }
  });
}

bool materialFromLayer(const Object& o) { return o.material.empty() && !o.userText.count(kMaterialKey); }

namespace {
// A library material by name, as a shared pointer that stays the same between calls.
MaterialPtr libraryPtr(const std::string& name) {
  auto* m = findMaterial(name);
  return m ? MaterialPtr(MaterialPtr{}, m) : nullptr;
}
}  // namespace

MaterialPtr materialOf(const Document& doc, const Object& o) {
  if (o.material == kMaterialByParent) {
    // Parts drawn for a use of a block carry its number.
    auto u = doc.get(o.id);
    return u && u->block && u->material != kMaterialByParent ? materialOf(doc, *u) : nullptr;
  }
  if (!o.material.empty())
    if (auto m = documentMaterial(doc, o.material)) return m;
  if (!o.userText.empty())
    if (auto it = o.userText.find(kMaterialKey); it != o.userText.end())
      if (auto m = libraryPtr(it->second)) return m;
  if (auto* l = doc.layer(o.layer); l && !l->material.empty()) {
    if (auto m = documentMaterial(doc, l->material)) return m;
    if (auto m = libraryPtr(l->material)) return m;
  }
  if (o.bim && !o.bim->material.empty()) {
    if (auto m = documentMaterial(doc, o.bim->material)) return m;
    return libraryPtr(o.bim->material);
  }
  return nullptr;
}

MaterialPtr materialOfFace(const Document& doc, const Object& o, std::size_t face) {
  if (!o.faceMaterials.empty() && face >= 1 && face <= o.names.faces.size())
    if (auto it = o.faceMaterials.find(o.names.faces[face - 1]); it != o.faceMaterials.end())
      if (auto m = documentMaterial(doc, it->second)) return m;
  return materialOf(doc, o);
}

// ---- the table --------------------------------------------------------------------------------

std::string freeMaterialName(const Document& doc, const std::string& wanted) {
  std::string base = trimmed(wanted).empty() ? "Material" : trimmed(wanted);
  auto taken = [&](const std::string& n) {
    for (auto& m : doc.state().materials)
      if (lower(m->name) == lower(n)) return true;
    return false;
  };
  if (!taken(base)) return base;
  // "Oak (2)" counts on from "Oak".
  if (auto p = base.rfind(" ("); p != std::string::npos && base.back() == ')' && p + 2 < base.size() - 1 &&
                                 std::all_of(base.begin() + long(p) + 2, base.end() - 1, [](unsigned char c) { return std::isdigit(c); }))
    base = base.substr(0, p);
  for (int i = 2;; ++i)
    if (std::string n = base + " (" + std::to_string(i) + ")"; !taken(n)) return n;
}

std::string addMaterial(Document& doc, RenderMaterial m) {
  auto idTaken = [&](const std::string& id) {
    for (auto& x : doc.state().materials)
      if (x->id == id) return true;
    return false;
  };
  if (m.id.empty() || idTaken(m.id)) do m.id = newId(); while (idTaken(m.id));
  m.name = freeMaterialName(doc, m.name);
  std::string id = m.id;
  doc.editMaterials("Add material", [&](Document::State& st) { st.materials.push_back(std::make_shared<const RenderMaterial>(std::move(m))); });
  return id;
}

std::string ensureMaterial(Document& doc, const std::string& name) {
  if (auto m = documentMaterial(doc, name)) return m->id;
  if (auto* lib = findMaterial(name)) {
    if (auto m = documentMaterial(doc, lib->name)) return m->id;
    return addMaterial(doc, *lib);
  }
  // Part of a name, as the library allows.
  const std::string n = lower(trimmed(name));
  if (!n.empty())
    for (auto& m : doc.state().materials)
      if (lower(m->name).find(n) != std::string::npos) return m->id;
  return "";
}

namespace {
// Every object of the document: in the model, on pages, in blocks, and the use of a block being edited.
template <class F>
void everyObject(const Document::State& st, F&& f) {
  for (auto& [id, o] : st.objects) f(*o);
  for (auto& b : st.blocks)
    for (auto& o : b->objects) f(*o);
  if (st.blockEdit && st.blockEdit->use) f(*st.blockEdit->use);
}
}  // namespace

std::set<std::string> materialsInUse(const Document& doc) {
  std::set<std::string> in;
  auto use = [&](const std::string& key) {
    if (auto m = documentMaterial(doc, key)) in.insert(m->id);
  };
  everyObject(doc.state(), [&](const Object& o) {
    use(o.material);
    for (auto& [f, m] : o.faceMaterials) use(m);
    if (o.bim) use(o.bim->material);
    if (auto it = o.userText.find(kMaterialKey); it != o.userText.end()) use(it->second);
  });
  for (auto& l : doc.state().layers) use(l.material);
  for (auto& s : doc.state().layerStates)
    for (auto& l : s.layers) use(l.material);
  use(lighting::ground(doc).material);
  // Materials made of others need those.
  std::vector<std::string> todo(in.begin(), in.end());
  while (!todo.empty()) {
    auto m = documentMaterial(doc, todo.back());
    todo.pop_back();
    if (!m || !m->isPair()) continue;
    for (auto& k : {m->first, m->second})
      if (auto x = documentMaterial(doc, k); x && in.insert(x->id).second) todo.push_back(x->id);
  }
  return in;
}

void replaceMaterials(Document& doc, const std::map<std::string, std::string>& into) {
  Transaction tx(doc, "Materials");
  auto swap = [&](std::string& id) {
    auto it = id.empty() ? into.end() : into.find(id);
    if (it == into.end()) return false;
    id = it->second;
    return true;
  };
  auto object = [&](const Object& o) -> std::optional<Object> {
    const bool hit = into.count(o.material) || std::any_of(o.faceMaterials.begin(), o.faceMaterials.end(), [&](auto& f) { return into.count(f.second) > 0; });
    if (!hit) return std::nullopt;
    Object n = o;
    swap(n.material);
    for (auto& [f, m] : n.faceMaterials) swap(m);
    std::erase_if(n.faceMaterials, [](auto& f) { return f.second.empty(); });
    return n;
  };
  for (auto id : doc.objectIds())
    if (auto n = object(*doc.get(id))) doc.replace(id, std::move(*n));
  for (auto& b : std::vector<BlockPtr>(doc.state().blocks)) {
    auto parts = b->objects;
    bool any = false;
    for (auto& p : parts)
      if (auto n = object(*p)) p = std::make_shared<const Object>(std::move(*n)), any = true;
    if (any) blocks::edit(doc, b->id, [&](BlockDef& d) { d.objects = parts; });
  }
  doc.editState("Materials", [&](Document::State& st) {
    for (auto& l : st.layers) swap(l.material);
    for (auto& s : st.layerStates)
      for (auto& l : s.layers) swap(l.material);
    if (st.blockEdit && st.blockEdit->use)
      if (auto n = object(*st.blockEdit->use)) st.blockEdit->use = std::make_shared<const Object>(std::move(*n));
  });
  if (auto g = lighting::ground(doc); swap(g.material)) lighting::setGround(doc, g);
  doc.editMaterials("Materials", [&](Document::State& st) {
    for (auto& m : st.materials)
      if (into.count(m->first) || into.count(m->second)) {
        RenderMaterial n = *m;
        swap(n.first), swap(n.second);
        m = std::make_shared<const RenderMaterial>(std::move(n));
      }
  });
}

void deleteMaterial(Document& doc, const std::string& id) {
  if (!documentMaterial(doc, id)) return;
  Transaction tx(doc, "Delete material");
  const auto before = picturesUsed(doc);
  replaceMaterials(doc, {{id, ""}});
  doc.editMaterials("Delete material", [&](Document::State& st) { std::erase_if(st.materials, [&](auto& m) { return m->id == id; }); });
  // Only the pictures it had: others may be waiting for something.
  const auto after = picturesUsed(doc);
  std::set<std::string> gone(before.begin(), before.end());
  for (auto& p : after) gone.erase(p);
  if (!gone.empty())
    doc.editMaterials("Pictures", [&](Document::State& st) {
      for (auto& p : gone) st.pictures.erase(p), st.pictureFiles.erase(p);
    });
}

int deleteUnusedMaterials(Document& doc) {
  const auto in = materialsInUse(doc);
  Transaction tx(doc, "Delete unused materials");
  int n = 0;
  for (auto& m : std::vector<MaterialPtr>(doc.state().materials))
    if (!in.count(m->id)) deleteMaterial(doc, m->id), ++n;
  return n;
}

std::string bringMaterial(Document& doc, const Document::State& from, const std::string& id) {
  if (id.empty() || id == kMaterialByParent) return id;
  auto src = std::find_if(from.materials.begin(), from.materials.end(), [&](auto& m) { return m->id == id; });
  if (src == from.materials.end()) return "";
  RenderMaterial m = **src;
  if (m.isPair() && m.first != id && m.second != id) m.first = bringMaterial(doc, from, m.first), m.second = bringMaterial(doc, from, m.second);
  Transaction tx(doc, "Materials");
  for (auto& t : m.tex) {
    if (t.pattern != TexturePattern::Image) continue;
    auto it = from.pictures.find(t.image);
    if (it == from.pictures.end() || !it->second) continue;
    std::string name = t.image;
    for (int i = 2; doc.state().pictures.count(name) && *doc.state().pictures.at(name) != *it->second; ++i) name = std::to_string(i) + "-" + t.image;
    if (!doc.state().pictures.count(name))
      doc.editMaterials("Pictures", [&](Document::State& st) {
        st.pictures[name] = it->second;
        if (auto f = from.pictureFiles.find(t.image); f != from.pictureFiles.end()) st.pictureFiles[name] = f->second;
      });
    t.image = name;
  }
  for (auto& x : doc.state().materials) {
    RenderMaterial k = m;
    k.id = x->id;
    if (k == *x) return x->id;
  }
  return addMaterial(doc, m);
}

std::vector<ObjectId> objectsWithMaterial(const Document& doc, const std::string& id) {
  std::vector<ObjectId> out;
  if (id.empty()) return out;
  // Uses of a block count when a part of it shows the material.
  std::map<int, bool> shows;
  std::function<bool(const Document&, int, int)> inBlock = [&](const Document& d, int b, int depth) {
    if (auto it = shows.find(b); it != shows.end()) return it->second;
    auto def = blocks::find(d, b);
    bool yes = false;
    if (def && depth < 40)
      for (auto& p : def->objects) {
        if (p->block) yes = yes || inBlock(d, p->block->block, depth + 1);
        auto m = p->material == kMaterialByParent ? nullptr : materialOf(d, *p);
        yes = yes || (m && m->id == id && !p->block);
        for (auto& [f, mid] : p->faceMaterials) yes = yes || mid == id;
      }
    return shows[b] = yes;
  };
  for (auto& [oid, o] : doc.state().objects) {
    if (o->block) {
      auto m = materialOf(doc, *o);
      const auto def = blocks::find(doc, o->block->block);
      const bool follows = def && std::any_of(def->objects.begin(), def->objects.end(), [](auto& p) { return p->material == kMaterialByParent; });
      if (inBlock(doc, o->block->block, 0) || (follows && m && m->id == id)) out.push_back(oid);
      continue;
    }
    auto k = o->kind();
    if (k != GeomKind::Surface && k != GeomKind::PolySurface && k != GeomKind::Solid && k != GeomKind::Mesh) continue;
    auto m = materialOf(doc, *o);
    bool yes = m && m->id == id;
    for (auto& [f, mid] : o->faceMaterials) yes = yes || mid == id;
    if (yes) out.push_back(oid);
  }
  return out;
}
int materialUses(const Document& doc, const std::string& id) { return int(objectsWithMaterial(doc, id).size()); }

void assignMaterial(Document& doc, const std::vector<ObjectId>& ids, const std::string& id, OwnFaces faces) {
  if (!id.empty() && id != kMaterialByParent && !documentMaterial(doc, id)) throw GeometryError("that material is not in this document");
  Transaction tx(doc, "Assign material");
  for (auto ref : ids) {
    auto o = doc.get(refObject(ref));
    if (!o) continue;
    Object n = *o;
    if (isFaceRef(ref)) {
      std::size_t f = std::size_t(refFace(ref));
      if (f < 1 || f > n.names.faces.size()) throw GeometryError("that face has no name to keep a material by");
      if (id.empty()) n.faceMaterials.erase(n.names.faces[f - 1]);
      else n.faceMaterials[n.names.faces[f - 1]] = id;
    } else {
      n.material = id;
      if (faces == OwnFaces::Remove) n.faceMaterials.clear();
      n.userText.erase(kMaterialKey);
      n.userText.erase(kTextureKey);
    }
    doc.replace(refObject(ref), std::move(n));
  }
}

void assignMaterialToLayer(Document& doc, LayerId layer, const std::string& id) {
  if (!id.empty() && !documentMaterial(doc, id)) throw GeometryError("that material is not in this document");
  auto* l = doc.layer(layer);
  if (!l) throw GeometryError("no such layer");
  Layer n = *l;
  n.material = id;
  doc.setLayer(n);
}

int mergeIdenticalMaterials(Document& doc) {
  std::map<std::string, std::string> into;  // id that goes -> id that stays
  std::vector<MaterialPtr> kept;
  for (auto& m : doc.state().materials) {
    RenderMaterial a = *m;
    a.id.clear(), a.name.clear(), a.group.clear(), a.notes.clear();
    bool same = false;
    for (auto& k : kept) {
      RenderMaterial b = *k;
      b.id.clear(), b.name.clear(), b.group.clear(), b.notes.clear();
      if (a == b) {
        into[m->id] = k->id;
        same = true;
        break;
      }
    }
    if (!same) kept.push_back(m);
  }
  if (into.empty()) return 0;
  Transaction tx(doc, "Merge identical materials");
  replaceMaterials(doc, into);
  std::erase_if(kept, [&](auto& k) { return !documentMaterial(doc, k->id); });
  for (auto& k : kept) k = documentMaterial(doc, k->id);   // a blend may name others now
  doc.editMaterials("Merge identical materials", [&](Document::State& st) { st.materials = kept; });
  return int(into.size());
}

void upgradeOldMaterials(Document& doc) {
  std::map<std::string, std::string> made;  // "name|size|path" -> id
  Transaction tx(doc, "Materials");
  for (auto oid : doc.objectIds()) {
    auto o = doc.get(oid);
    auto im = o->userText.find(kMaterialKey), it = o->userText.find(kTextureKey);
    if (im == o->userText.end() && it == o->userText.end()) continue;
    Object n = *o;
    std::string key = (im != o->userText.end() ? im->second : "") + "|" + (it != o->userText.end() ? it->second : "");
    if (n.material.empty()) {
      if (!made.count(key)) {
        const RenderMaterial* lib = im != o->userText.end() ? findMaterial(im->second) : nullptr;
        std::string id;
        if (it != o->userText.end()) {
          auto bar = it->second.find('|');
          RenderMaterial m = lib ? *lib : newMaterial("Custom");
          auto& t = m.slot(TexSlot::Color);
          t = {};
          t.pattern = TexturePattern::Image;
          t.width = std::max(1.0, std::atof(it->second.c_str()));
          t.image = bar == std::string::npos ? "" : it->second.substr(bar + 1);
          m.name = baseName(t.image);
          if (auto kept = pictureBytes(doc, t.image)) t.image = keepPicture(doc, t.image);
          id = addMaterial(doc, m);
        } else if (lib) {
          id = ensureMaterial(doc, lib->name);
        }
        made[key] = id;
      }
      n.material = made[key];
    }
    if (n.material.empty()) continue;  // an unknown name: leave the old text as it is
    n.userText.erase(kMaterialKey);
    n.userText.erase(kTextureKey);
    doc.replace(oid, std::move(n));
  }
}

// ---- pictures -----------------------------------------------------------------------------------

namespace {
std::vector<std::string>& pictureFolders() {
  static std::vector<std::string> all;
  return all;
}
std::mutex& pictureFoldersLock() {  // pictures are read on other threads too
  static std::mutex m;
  return m;
}
}  // namespace

std::shared_ptr<const std::string> pictureBytes(const Document& doc, const std::string& image) {
  if (image.empty()) return nullptr;
  if (auto it = doc.state().pictures.find(image); it != doc.state().pictures.end() && it->second) return it->second;
  // Only a full path is looked for on disk; a bare name means the copy in the document.
  if (image.find_first_of("/\\") == std::string::npos) return nullptr;
  if (auto found = readFile(image)) return found;
  // Not where it was: the same name in one of the folders the user gave.
  std::lock_guard<std::mutex> hold(pictureFoldersLock());
  const std::string name = image.substr(image.find_last_of("/\\") + 1);
  for (auto& folder : pictureFolders())
    if (auto found = readFile(folder + "/" + name)) return found;
  return nullptr;
}

void setPictureFolders(std::vector<std::string> folders) {
  std::lock_guard<std::mutex> hold(pictureFoldersLock());
  pictureFolders() = std::move(folders);
}

std::string keepPicture(Document& doc, const std::string& path) {
  auto bytes = readFile(path);
  if (!bytes) {
    if (doc.state().pictures.count(path)) return path;
    throw GeometryError("cannot open the picture " + path);
  }
  std::error_code ec;
  const auto full = std::filesystem::absolute(utf8Path(path), ec).u8string();
  const std::string file = ec ? path : std::string(full.begin(), full.end());
  std::string name = baseName(path), stem = name, ext;
  if (auto dot = name.find_last_of('.'); dot != std::string::npos) stem = name.substr(0, dot), ext = name.substr(dot);
  for (int i = 2;; ++i) {
    auto it = doc.state().pictures.find(name);
    if (it == doc.state().pictures.end()) break;
    if (it->second && *it->second == *bytes) {
      if (auto f = doc.state().pictureFiles.find(name); f == doc.state().pictureFiles.end() || f->second != file)
        doc.editMaterials("Add picture", [&](Document::State& st) { st.pictureFiles[name] = file; });
      return name;
    }
    name = stem + " (" + std::to_string(i) + ")" + ext;
  }
  doc.editMaterials("Add picture", [&](Document::State& st) { st.pictures[name] = bytes, st.pictureFiles[name] = file; });
  return name;
}

RenderMaterial materialFromPictures(Document& doc, const std::vector<std::string>& given, std::vector<std::string>& left) {
  namespace fs = std::filesystem;
  std::vector<std::string> files;
  auto text = [](const fs::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
  };
  for (auto& g : given) {
    std::error_code ec;
    if (!fs::is_directory(utf8Path(g), ec)) {
      files.push_back(g);
      continue;
    }
    for (auto& e : fs::directory_iterator(utf8Path(g), ec)) {
      std::string x = lower(text(e.path().extension()));
      if (!x.empty()) x.erase(0, 1);
      const auto& known = pictures::extensions();
      if (e.is_regular_file(ec) && std::find(known.begin(), known.end(), x) != known.end()) files.push_back(text(e.path()));
    }
  }
  std::sort(files.begin(), files.end());
  if (files.empty()) throw GeometryError("there are no pictures there");
  // The words of a name, the last first: "Oak_Wood-BaseColor2K" says basecolor.
  struct Kind { const char* word; int slot; bool turned, normal; };
  static const Kind kinds[] = {{"basecolor", 0, false, false}, {"basecolour", 0, false, false}, {"albedo", 0, false, false}, {"diffuse", 0, false, false}, {"diff", 0, false, false}, {"color", 0, false, false}, {"colour", 0, false, false}, {"col", 0, false, false},
                               {"normal", 1, false, true}, {"normalgl", 1, false, true}, {"norgl", 1, false, true}, {"nor", 1, false, true}, {"nrm", 1, false, true}, {"n", 1, false, true}, {"bump", 1, false, false}, {"height", 1, false, false},
                               {"roughness", 2, false, false}, {"rough", 2, false, false}, {"r", 2, false, false}, {"gloss", 2, true, false}, {"glossiness", 2, true, false}, {"smoothness", 2, true, false},
                               {"metallic", 3, false, false}, {"metalness", 3, false, false}, {"metal", 3, false, false}, {"m", 3, false, false}, {"opacity", 4, false, false}, {"alpha", 4, false, false}, {"mask", 4, false, false}, {"transparency", 4, true, false},
                               {"emission", 5, false, false}, {"emissive", 5, false, false}, {"glow", 5, false, false}};
  static const char* others[] = {"ao", "ambientocclusion", "occlusion", "displacement", "disp", "specular", "preview", "arm", "orm", "normaldx", "nordx"};
  RenderMaterial m = newMaterial("PBR");
  std::string stem;
  std::vector<std::string> plain;
  for (auto& f : files) {
    std::string name = baseName(f);
    if (auto dot = name.find_last_of('.'); dot != std::string::npos) name.erase(dot);
    std::vector<std::pair<std::string, std::size_t>> words;   // and where each begins
    std::string w;
    for (std::size_t i = 0; i <= name.size(); ++i) {
      const char c = i < name.size() ? name[i] : ' ';
      if (std::isalpha((unsigned char)c)) w += char(std::tolower((unsigned char)c));
      else if (!w.empty()) words.push_back({w, i - w.size()}), w.clear();
    }
    const Kind* k = nullptr;
    bool other = false;
    std::size_t from = 0;
    for (std::size_t i = words.size(); i-- > 0 && !k && !other;) {
      std::string q = words[i].first;
      for (auto& x : kinds)
        if (q == x.word || (std::strlen(x.word) > 5 && q.size() > std::strlen(x.word) && q.compare(q.size() - std::strlen(x.word), std::string::npos, x.word) == 0))
          if (i > 0 || std::strlen(x.word) > 2) k = &x, from = words[i].second;
      // "Base Color", "Oak_Base_Color"
      if (k && k->slot == 0 && i > 0 && words[i - 1].first == "base") from = words[i - 1].second;
      for (auto* x : others) other = other || q == x;
    }
    if (other || (k && m.tex[std::size_t(k->slot)].used())) {
      left.push_back(f);
      continue;
    }
    if (!k) {
      plain.push_back(f);
      continue;
    }
    if (stem.empty() || name.substr(0, from).size() < stem.size()) stem = name.substr(0, from);
    auto& t = m.tex[std::size_t(k->slot)];
    t.pattern = TexturePattern::Image, t.image = keepPicture(doc, f), t.width = 1000;
    t.invert = k->turned, t.normalMap = k->normal;
    if (k->slot == 1 && !k->normal) t.depth = 1;
    if (k->slot == 3) m.metallic = 1;
    if (k->slot == 2) m.roughness = 1;
  }
  // One whose name says nothing is the colour, if that is still open.
  for (auto& f : plain) {
    auto& t = m.slot(TexSlot::Color);
    if (t.used()) {
      left.push_back(f);
      continue;
    }
    t.pattern = TexturePattern::Image, t.image = keepPicture(doc, f), t.width = 1000;
    if (stem.empty()) stem = baseName(f).substr(0, baseName(f).find_last_of('.'));
  }
  if (std::none_of(m.tex.begin(), m.tex.end(), [](auto& t) { return t.used(); })) throw GeometryError("none of these pictures' names says what it is for");
  while (!stem.empty() && !std::isalnum((unsigned char)stem.back())) stem.pop_back();
  m.name = stem.empty() ? "From pictures" : stem;
  return m;
}

PictureNews refreshPictures(Document& doc) {
  PictureNews out;
  std::map<std::string, std::shared_ptr<const std::string>> fresh;
  for (auto& p : picturesUsed(doc)) {
    auto kept = doc.state().pictures.find(p);
    if (kept == doc.state().pictures.end()) {   // read from its file whenever it is drawn
      if (!pictureBytes(doc, p)) out.lost.push_back(p);
      continue;
    }
    auto f = doc.state().pictureFiles.find(p);
    auto now = f == doc.state().pictureFiles.end() ? nullptr : readFile(f->second);
    if (!now || now->empty()) out.lost.push_back(p);
    else if (kept->second && *kept->second == *now) ++out.same;
    else fresh[p] = now, ++out.changed;
  }
  if (!fresh.empty())
    doc.editMaterials("Read pictures again", [&](Document::State& st) {
      for (auto& [n, b] : fresh) st.pictures[n] = b;
    });
  return out;
}

void replacePicture(Document& doc, const std::string& image, const std::string& path) {
  const auto used = picturesUsed(doc);
  if (std::find(used.begin(), used.end(), image) == used.end()) throw GeometryError("nothing uses a picture called " + image);
  Transaction tx(doc, "Replace picture");
  const std::string now = keepPicture(doc, path);
  if (now == image) return;
  doc.editMaterials("Replace picture", [&](Document::State& st) {
    for (auto& m : st.materials)
      if (std::any_of(m->tex.begin(), m->tex.end(), [&](auto& t) { return t.image == image; })) {
        RenderMaterial n = *m;
        for (auto& t : n.tex)
          if (t.image == image) t.image = now;
        m = std::make_shared<const RenderMaterial>(std::move(n));
      }
    st.pictures.erase(image), st.pictureFiles.erase(image);
  });
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!o->decals || std::none_of(o->decals->begin(), o->decals->end(), [&](auto& d) { return d.image == image; })) continue;
    Object n = *o;
    auto d = std::make_shared<std::vector<Decal>>(*o->decals);
    for (auto& x : *d)
      if (x.image == image) x.image = now;
    n.decals = d;
    doc.replace(id, std::move(n));
  }
  if (auto s = lighting::surroundings(doc); s.picture == image) s.picture = now, lighting::setSurroundings(doc, s);
}

std::vector<std::string> picturesUsed(const Document& doc) {
  std::set<std::string> s;
  for (auto& m : doc.state().materials)
    for (auto& t : m->tex)
      if (t.pattern == TexturePattern::Image && !t.image.empty()) s.insert(t.image);
  everyObject(doc.state(), [&](const Object& o) {
    if (o.decals)
      for (auto& d : *o.decals)
        if (!d.image.empty()) s.insert(d.image);
  });
  if (auto r = lighting::surroundings(doc); !r.picture.empty()) s.insert(r.picture);
  return {s.begin(), s.end()};
}

void dropUnusedPictures(Document& doc) {
  auto used = picturesUsed(doc);
  std::set<std::string> keep(used.begin(), used.end());
  bool any = false;
  for (auto& [n, b] : doc.state().pictures) any = any || !keep.count(n);
  if (any) doc.editMaterials("Pictures", [&](Document::State& st) { std::erase_if(st.pictures, [&](auto& p) { return !keep.count(p.first); }), std::erase_if(st.pictureFiles, [&](auto& p) { return !keep.count(p.first); }); });
}

// ---- files ---------------------------------------------------------------------------------------

std::string materialToText(const RenderMaterial& m) { return texjson::material(m).dump(1); }
RenderMaterial materialFromText(const std::string& text) { return texjson::material(nlohmann::json::parse(text)); }

namespace {
// A material with its pictures, and with those it is made of inside it.
nlohmann::json packed(const Document& doc, const RenderMaterial& m, int depth = 0) {
  nlohmann::json j;
  RenderMaterial c = m;
  c.id.clear();
  for (auto& t : c.tex)
    if (t.pattern == TexturePattern::Image)
      if (auto b = pictureBytes(doc, t.image)) {
        t.image = baseName(t.image);
        j["pictures"][t.image] = texjson::toBase64(*b);
      }
  if (m.isPair() && depth < 6)
    for (auto [key, id] : {std::pair{"first", &m.first}, std::pair{"second", &m.second}})
      if (auto q = documentMaterial(doc, *id)) j[key] = packed(doc, *q, depth + 1);
  c.first.clear(), c.second.clear();
  j["material"] = texjson::material(c);
  return j;
}
RenderMaterial unpacked(Document& doc, const nlohmann::json& j, const std::string& path, int depth = 0) {
  RenderMaterial m = texjson::material(j["material"]);
  m.id.clear(), m.first.clear(), m.second.clear();
  if (m.name.empty()) m.name = baseName(path);
  if (j.contains("pictures")) {
    doc.editMaterials("Add pictures", [&](Document::State& st) {
      for (auto& [n, v] : j["pictures"].items()) {
        auto bytes = std::make_shared<const std::string>(texjson::fromBase64(v.get<std::string>()));
        std::string name = n;
        for (int i = 2; st.pictures.count(name) && *st.pictures[name] != *bytes; ++i) name = std::to_string(i) + "-" + n;
        st.pictures[name] = bytes;
        for (auto& t : m.tex)
          if (t.image == n) t.image = name;
      }
    });
  }
  if (depth < 6)
    for (auto [key, id] : {std::pair{"first", &m.first}, std::pair{"second", &m.second}})
      if (j.contains(key) && j[key].contains("material")) {
        const RenderMaterial q = unpacked(doc, j[key], path, depth + 1);
        for (auto& x : doc.state().materials) {   // the same one may be here
          RenderMaterial k = q;
          k.id = x->id;
          if (k == *x) *id = x->id;
        }
        if (id->empty()) *id = addMaterial(doc, q);
      }
  return m;
}
}  // namespace

void saveMaterialFile(const Document& doc, const RenderMaterial& m, const std::string& path) {
  nlohmann::json j = packed(doc, m);
  j["format"] = "akriti-material";
  j["version"] = 1;
  std::ofstream f(utf8Path(path), std::ios::binary);
  if (!(f << j.dump(1))) throw GeometryError("cannot write " + path);
}

RenderMaterial loadMaterialFile(Document& doc, const std::string& path) {
  auto text = readFile(path);
  if (!text) throw GeometryError("cannot open " + path);
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(*text);
  } catch (const std::exception&) {
    throw GeometryError(baseName(path) + " is not an " AK_APP_NAME " material");
  }
  if (j.value("format", "") != "akriti-material" || !j.contains("material")) throw GeometryError(baseName(path) + " is not an " AK_APP_NAME " material");
  return unpacked(doc, j, path);
}

}  // namespace ak
