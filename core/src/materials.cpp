#include <akriti/materials.hpp>

#include <algorithm>
#include <cctype>

namespace ak {

const char* patternName(TexturePattern p) {
  static const char* n[] = {"Plain", "Wood", "Marble", "Brick", "Concrete", "Tiles", "Checker", "Brushed", "Stone", "Fabric"};
  return n[int(p)];
}

const std::vector<RenderMaterial>& materialLibrary() {
  using P = TexturePattern;
  static const std::vector<RenderMaterial> lib = {
      // name, group, base, second, metallic, roughness, opacity, pattern, scale (mm)
      {"Teak wood", "Wood", {150, 96, 52}, {104, 62, 30}, 0, 0.55f, 1, P::Wood, 60},
      {"Oak wood", "Wood", {196, 158, 108}, {150, 112, 70}, 0, 0.6f, 1, P::Wood, 50},
      {"Walnut wood", "Wood", {100, 66, 44}, {62, 38, 24}, 0, 0.5f, 1, P::Wood, 45},
      {"Plywood birch", "Wood", {222, 196, 154}, {196, 166, 120}, 0, 0.65f, 1, P::Wood, 80},
      {"Bamboo", "Wood", {214, 186, 120}, {176, 146, 82}, 0, 0.5f, 1, P::Wood, 30},
      {"Concrete", "Stone", {160, 160, 156}, {120, 120, 118}, 0, 0.9f, 1, P::Concrete, 200},
      {"Exposed concrete", "Stone", {130, 132, 130}, {96, 98, 98}, 0, 0.85f, 1, P::Concrete, 120},
      {"White marble", "Stone", {236, 234, 230}, {150, 150, 156}, 0, 0.18f, 1, P::Marble, 400},
      {"Black granite", "Stone", {40, 40, 44}, {110, 110, 116}, 0, 0.25f, 1, P::Stone, 30},
      {"Kota stone", "Stone", {108, 120, 112}, {86, 98, 92}, 0, 0.45f, 1, P::Stone, 60},
      {"Red brick", "Masonry", {156, 72, 48}, {196, 190, 178}, 0, 0.85f, 1, P::Brick, 230},
      {"Terracotta", "Masonry", {184, 96, 60}, {150, 74, 44}, 0, 0.8f, 1, P::Concrete, 80},
      {"White plaster", "Masonry", {236, 234, 228}, {220, 218, 212}, 0, 0.9f, 1, P::Concrete, 300},
      {"Ceramic tiles white", "Tiles", {240, 240, 238}, {170, 170, 166}, 0, 0.2f, 1, P::Tiles, 300},
      {"Ceramic tiles grey", "Tiles", {150, 152, 154}, {90, 90, 92}, 0, 0.3f, 1, P::Tiles, 600},
      {"Checker", "Tiles", {235, 235, 235}, {40, 40, 40}, 0, 0.4f, 1, P::Checker, 100},
      {"Stainless steel", "Metal", {200, 202, 206}, {170, 172, 176}, 1, 0.22f, 1, P::Brushed, 40},
      {"Brushed aluminium", "Metal", {210, 212, 216}, {180, 182, 186}, 1, 0.35f, 1, P::Brushed, 30},
      {"Mild steel painted black", "Metal", {34, 34, 36}, {30, 30, 32}, 0, 0.45f, 1, P::Plain, 100},
      {"Chrome", "Metal", {235, 236, 240}, {235, 236, 240}, 1, 0.05f, 1, P::Plain, 100},
      {"Brass", "Metal", {222, 182, 96}, {196, 156, 76}, 1, 0.3f, 1, P::Brushed, 40},
      {"Copper", "Metal", {222, 140, 100}, {190, 112, 76}, 1, 0.3f, 1, P::Plain, 100},
      {"Gold", "Metal", {244, 196, 92}, {244, 196, 92}, 1, 0.2f, 1, P::Plain, 100},
      {"Clear glass", "Glass", {220, 236, 240}, {220, 236, 240}, 0, 0.03f, 0.25f, P::Plain, 100},
      {"Frosted glass", "Glass", {230, 238, 240}, {230, 238, 240}, 0, 0.5f, 0.55f, P::Plain, 100},
      {"White plastic", "Plastic", {236, 236, 232}, {236, 236, 232}, 0, 0.35f, 1, P::Plain, 100},
      {"Black plastic", "Plastic", {28, 28, 30}, {28, 28, 30}, 0, 0.4f, 1, P::Plain, 100},
      {"Red plastic", "Plastic", {196, 36, 40}, {196, 36, 40}, 0, 0.35f, 1, P::Plain, 100},
      {"Rubber", "Plastic", {44, 44, 46}, {44, 44, 46}, 0, 0.9f, 1, P::Plain, 100},
      {"Linen fabric", "Fabric", {214, 204, 184}, {186, 176, 156}, 0, 0.95f, 1, P::Fabric, 4},
      {"Indigo fabric", "Fabric", {52, 64, 112}, {36, 44, 84}, 0, 0.95f, 1, P::Fabric, 4},
  };
  return lib;
}

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
}  // namespace

const RenderMaterial* findMaterial(const std::string& name) {
  std::string n = lower(name);
  while (!n.empty() && n.back() == ' ') n.pop_back();
  if (n.empty()) return nullptr;
  for (auto& m : materialLibrary())
    if (lower(m.name) == n) return &m;
  for (auto& m : materialLibrary())
    if (lower(m.name).rfind(n, 0) == 0) return &m;
  for (auto& m : materialLibrary())
    if (lower(m.name).find(n) != std::string::npos) return &m;
  return nullptr;
}

const RenderMaterial* materialOf(const Object& o) {
  if (auto it = o.userText.find(kMaterialKey); it != o.userText.end())
    if (auto* m = findMaterial(it->second)) return m;
  if (o.bim && !o.bim->material.empty()) return findMaterial(o.bim->material);
  return nullptr;
}

const RenderMaterial* materialOf(const Document& doc, const Object& o) {
  if (auto* m = materialOf(o)) return m;
  auto* l = doc.layer(o.layer);
  return l && !l->material.empty() ? findMaterial(l->material) : nullptr;
}

std::optional<TextureMap> textureOf(const Object& o) {
  auto it = o.userText.find(kTextureKey);
  if (it == o.userText.end()) return std::nullopt;
  auto bar = it->second.find('|');
  if (bar == std::string::npos) return std::nullopt;
  TextureMap t;
  try {
    t.size = std::stod(it->second.substr(0, bar));
  } catch (...) {
    return std::nullopt;
  }
  t.path = it->second.substr(bar + 1);
  if (t.path.empty() || t.size <= 0) return std::nullopt;
  return t;
}

std::string encodeTexture(const TextureMap& t) { return std::to_string(t.size) + "|" + t.path; }

}  // namespace ak
