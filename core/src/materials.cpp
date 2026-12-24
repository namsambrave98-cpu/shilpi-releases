#include <akriti/materials.hpp>

#include "texture_json.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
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
  static const std::vector<std::string> t = {"Custom", "PBR", "Metal", "Glass", "Paint", "Plaster", "Plastic", "Picture", "Gem", "Emission"};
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

void changeMaterialType(RenderMaterial& m, const std::string& type) {
  if (m.type == type) return;
  RenderMaterial n = newMaterial(type);
  n.id = m.id, n.name = m.name, n.group = m.group, n.notes = m.notes;
  if (m.type != "Emission" && type != "Emission" && type != "Picture") n.base = m.base;
  if (type == "Emission" && m.type != "Emission") n.emission = m.base;
  if (m.type == "Emission" && type != "Emission") n.base = m.emission;
  if (type == "Custom" || type == "PBR") {
    // These two show everything, so nothing is lost.
    n.metallic = m.metallic, n.roughness = m.roughness, n.reflectivity = m.reflectivity, n.opacity = m.opacity, n.ior = m.ior;
    n.clearcoat = m.clearcoat, n.clearcoatRoughness = m.clearcoatRoughness, n.sheen = m.sheen;
    n.emission = m.emission, n.emissionStrength = m.emissionStrength, n.unlit = m.unlit;
    if (m.type == "Emission") n.emission = {0, 0, 0}, n.reflectivity = 0.5f;
    n.tex = m.tex;
  } else {
    if (type != "Picture" || m.slot(TexSlot::Color).pattern == TexturePattern::Image) n.slot(TexSlot::Color) = m.slot(TexSlot::Color);
    n.slot(TexSlot::Bump) = m.slot(TexSlot::Bump);
  }
  m = n;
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

bool materialFromLayer(const Object& o) { return o.material.empty() && !o.userText.count(kMaterialKey); }

namespace {
// A library material by name, as a shared pointer that stays the same between calls.
MaterialPtr libraryPtr(const std::string& name) {
  auto* m = findMaterial(name);
  return m ? MaterialPtr(MaterialPtr{}, m) : nullptr;
}
}  // namespace

MaterialPtr materialOf(const Document& doc, const Object& o) {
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

void deleteMaterial(Document& doc, const std::string& id) {
  Transaction tx(doc, "Delete material");
  for (auto oid : doc.objectIds()) {
    auto o = doc.get(oid);
    bool face = std::any_of(o->faceMaterials.begin(), o->faceMaterials.end(), [&](auto& f) { return f.second == id; });
    if (o->material != id && !face) continue;
    Object n = *o;
    if (n.material == id) n.material.clear();
    std::erase_if(n.faceMaterials, [&](auto& f) { return f.second == id; });
    doc.replace(oid, std::move(n));
  }
  auto layers = doc.state().layers;
  for (auto& l : layers)
    if (l.material == id) {
      l.material.clear();
      doc.setLayer(l);
    }
  doc.editMaterials("Delete material", [&](Document::State& st) { std::erase_if(st.materials, [&](auto& m) { return m->id == id; }); });
  dropUnusedPictures(doc);
}

std::vector<ObjectId> objectsWithMaterial(const Document& doc, const std::string& id) {
  std::vector<ObjectId> out;
  if (id.empty()) return out;
  for (auto& [oid, o] : doc.state().objects) {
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

void assignMaterial(Document& doc, const std::vector<ObjectId>& ids, const std::string& id) {
  if (!id.empty() && !documentMaterial(doc, id)) throw GeometryError("that material is not in this document");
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
      n.faceMaterials.clear();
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
  for (auto oid : doc.objectIds()) {
    auto o = doc.get(oid);
    Object n = *o;
    bool changed = false;
    if (auto it = into.find(n.material); it != into.end()) n.material = it->second, changed = true;
    for (auto& [f, mid] : n.faceMaterials)
      if (auto it = into.find(mid); it != into.end()) mid = it->second, changed = true;
    if (changed) doc.replace(oid, std::move(n));
  }
  auto layers = doc.state().layers;
  for (auto& l : layers)
    if (auto it = into.find(l.material); it != into.end()) {
      l.material = it->second;
      doc.setLayer(l);
    }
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
  std::string name = baseName(path), stem = name, ext;
  if (auto dot = name.find_last_of('.'); dot != std::string::npos) stem = name.substr(0, dot), ext = name.substr(dot);
  for (int i = 2;; ++i) {
    auto it = doc.state().pictures.find(name);
    if (it == doc.state().pictures.end()) break;
    if (it->second && *it->second == *bytes) return name;
    name = stem + " (" + std::to_string(i) + ")" + ext;
  }
  doc.editMaterials("Add picture", [&](Document::State& st) { st.pictures[name] = bytes; });
  return name;
}

std::vector<std::string> picturesUsed(const Document& doc) {
  std::set<std::string> s;
  for (auto& m : doc.state().materials)
    for (auto& t : m->tex)
      if (t.pattern == TexturePattern::Image && !t.image.empty()) s.insert(t.image);
  return {s.begin(), s.end()};
}

void dropUnusedPictures(Document& doc) {
  auto used = picturesUsed(doc);
  std::set<std::string> keep(used.begin(), used.end());
  bool any = false;
  for (auto& [n, b] : doc.state().pictures) any = any || !keep.count(n);
  if (any) doc.editMaterials("Pictures", [&](Document::State& st) { std::erase_if(st.pictures, [&](auto& p) { return !keep.count(p.first); }); });
}

// ---- files ---------------------------------------------------------------------------------------

std::string materialToText(const RenderMaterial& m) { return texjson::material(m).dump(1); }
RenderMaterial materialFromText(const std::string& text) { return texjson::material(nlohmann::json::parse(text)); }

void saveMaterialFile(const Document& doc, const RenderMaterial& m, const std::string& path) {
  nlohmann::json j;
  j["format"] = "akriti-material";
  j["version"] = 1;
  RenderMaterial c = m;
  c.id.clear();
  for (auto& t : c.tex)
    if (t.pattern == TexturePattern::Image)
      if (auto b = pictureBytes(doc, t.image)) {
        t.image = baseName(t.image);
        j["pictures"][t.image] = texjson::toBase64(*b);
      }
  j["material"] = texjson::material(c);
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
  RenderMaterial m = texjson::material(j["material"]);
  m.id.clear();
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
  return m;
}

}  // namespace ak
