// The materials Akriti comes with. All are Akriti's own: colours and patterns, no picture files.
// Sizes are real ones: a brick is 230 x 75 mm with a 10 mm joint, a floor tile 600 mm.
#include <akriti/materials.hpp>

namespace ak {

namespace {

using P = TexturePattern;

struct Maker {
  std::vector<RenderMaterial> lib;
  std::string group;

  RenderMaterial& plain(const std::string& name, const std::string& type, Color c, float rough, float metal = 0) {
    RenderMaterial m;
    m.name = name, m.group = group, m.type = type;
    m.base = c, m.roughness = rough, m.metallic = metal;
    lib.push_back(m);
    return lib.back();
  }
  // A patterned material: the same pattern gives colour and, when `depth` is set, relief.
  RenderMaterial& pattern(const std::string& name, P p, Color a, Color b, float rough, double w, double h = 0, double joint = 0,
                          double depth = 0, float metal = 0) {
    auto& m = plain(name, "PBR", a, rough, metal);
    auto& t = m.slot(TexSlot::Color);
    t.pattern = p, t.a = a, t.b = b, t.width = w, t.height = h, t.joint = joint;
    t.alongGrain = patternHasGrain(p);
    if (depth > 0) {
      auto& k = m.slot(TexSlot::Bump);
      k = t;
      k.depth = depth;
    }
    return m;
  }
  void wood(const std::string& name, Color a, Color b, float rough = 0.5f, double w = 1200, float lacquer = 0) {
    pattern(name, P::Wood, a, b, rough, w, 0, 0, 0.15).clearcoat = lacquer;
  }
  void metal(const std::string& name, Color c, float rough) { plain(name, "Metal", c, rough, 1); }
  void brushed(const std::string& name, Color c, float rough) {
    Color d{std::uint8_t(c.r * 0.82), std::uint8_t(c.g * 0.82), std::uint8_t(c.b * 0.82)};
    pattern(name, P::Brushed, c, d, rough, 250, 0, 0, 0.01, 1).type = "Metal";
  }
};

std::vector<RenderMaterial> build() {
  Maker m;
  m.group = "Wood";
  m.wood("Teak wood", {181, 122, 68}, {104, 62, 30}, 0.5f);
  m.wood("Oak wood", {205, 168, 118}, {150, 110, 66}, 0.55f);
  m.wood("Walnut wood", {122, 82, 55}, {62, 38, 24}, 0.45f);
  m.wood("Rosewood", {112, 54, 38}, {46, 20, 16}, 0.4f, 1200, 0.3f);
  m.wood("Sheesham wood", {150, 96, 58}, {72, 40, 24}, 0.45f);
  m.wood("Sal wood", {158, 108, 70}, {104, 66, 42}, 0.6f);
  m.wood("Mango wood", {206, 164, 112}, {150, 104, 64}, 0.55f);
  m.wood("Pine wood", {228, 192, 138}, {190, 138, 82}, 0.6f);
  m.wood("White ash", {226, 208, 178}, {186, 158, 122}, 0.55f);
  m.wood("Ebony", {58, 44, 38}, {26, 18, 16}, 0.35f, 1200, 0.3f);
  m.wood("Teak polished", {168, 104, 54}, {92, 50, 24}, 0.35f, 1200, 0.8f);
  m.wood("Plywood birch", {228, 204, 164}, {204, 174, 130}, 0.6f, 1600);
  m.wood("Bamboo", {220, 192, 128}, {178, 146, 84}, 0.45f, 500);
  m.plain("MDF", "Plaster", {190, 158, 120}, 0.85f);
  m.group = "Stone";
  m.pattern("Concrete", P::Concrete, {182, 182, 178}, {128, 128, 126}, 0.9f, 1500, 0, 0, 0.4);
  m.pattern("Exposed concrete", P::Concrete, {150, 152, 150}, {98, 100, 100}, 0.85f, 1000, 0, 0, 1);
  m.pattern("White marble", P::Marble, {240, 238, 234}, {128, 130, 138}, 0.12f, 1500).clearcoat = 0.3f;
  m.pattern("Green marble", P::Marble, {38, 78, 62}, {176, 196, 184}, 0.12f, 1200).clearcoat = 0.3f;
  m.pattern("Black granite", P::Granite, {52, 52, 56}, {22, 22, 24}, 0.15f, 300).clearcoat = 0.3f;
  m.pattern("Grey granite", P::Granite, {168, 166, 162}, {62, 60, 60}, 0.25f, 300);
  m.pattern("Kota stone", P::Stone, {128, 140, 128}, {92, 104, 96}, 0.45f, 1500, 0, 0, 0.2);
  m.pattern("Kadappa stone", P::Stone, {62, 64, 68}, {40, 42, 46}, 0.35f, 1500, 0, 0, 0.2);
  m.pattern("Jaisalmer stone", P::Stone, {222, 178, 92}, {190, 140, 62}, 0.55f, 1500, 0, 0, 0.2);
  m.pattern("Sandstone", P::Stone, {208, 176, 138}, {176, 138, 100}, 0.85f, 1200, 0, 0, 0.6);
  m.pattern("Terrazzo", P::Terrazzo, {228, 224, 216}, {120, 96, 84}, 0.25f, 500);
  m.group = "Masonry";
  m.pattern("Red brick", P::Brick, {156, 72, 48}, {196, 190, 178}, 0.85f, 230, 75, 10, 4);
  m.pattern("White brick", P::Brick, {232, 230, 224}, {206, 204, 198}, 0.8f, 230, 75, 10, 4);
  m.pattern("Terracotta", P::Concrete, {194, 106, 68}, {150, 74, 44}, 0.8f, 800, 0, 0, 0.3);
  m.pattern("White plaster", P::Stucco, {240, 238, 232}, {222, 220, 214}, 0.95f, 600, 0, 0, 0.3);
  m.pattern("Rough stucco", P::Stucco, {232, 226, 212}, {200, 192, 176}, 0.95f, 300, 0, 0, 2.5);
  m.group = "Tiles";
  m.pattern("Ceramic tiles white", P::Tiles, {240, 240, 238}, {170, 170, 166}, 0.15f, 300, 300, 3, 1);
  m.pattern("Ceramic tiles grey", P::Tiles, {150, 152, 154}, {90, 90, 92}, 0.3f, 600, 600, 3, 1);
  m.pattern("Terracotta tiles", P::Tiles, {186, 102, 66}, {150, 132, 112}, 0.75f, 300, 300, 8, 2);
  m.pattern("Checker", P::Checker, {235, 235, 235}, {40, 40, 40}, 0.4f, 100, 100);
  m.group = "Metal";
  m.brushed("Stainless steel", {200, 202, 206}, 0.28f);
  m.metal("Stainless steel polished", {212, 214, 218}, 0.08f);
  m.brushed("Brushed aluminium", {210, 212, 216}, 0.36f);
  m.metal("Chrome", {235, 236, 240}, 0.04f);
  m.brushed("Brass", {222, 182, 96}, 0.3f);
  m.metal("Brass polished", {232, 192, 104}, 0.1f);
  m.metal("Bronze", {150, 104, 66}, 0.35f);
  m.metal("Copper", {222, 140, 100}, 0.25f);
  m.metal("Gold", {244, 196, 92}, 0.18f);
  m.metal("Rose gold", {232, 172, 150}, 0.18f);
  m.metal("Platinum", {214, 212, 206}, 0.14f);
  m.metal("Titanium", {166, 156, 146}, 0.32f);
  m.metal("Nickel", {196, 188, 174}, 0.18f);
  m.metal("Zinc galvanised", {172, 178, 182}, 0.48f);
  m.metal("Black anodised aluminium", {48, 48, 52}, 0.32f);
  m.metal("Mild steel", {126, 124, 122}, 0.5f);
  m.plain("Mild steel painted black", "Paint", {34, 34, 36}, 0.45f);
  m.pattern("Powder coat black", P::Speckle, {42, 42, 44}, {48, 48, 50}, 0.6f, 40, 0, 0, 0.03);
  m.pattern("Powder coat white", P::Speckle, {232, 232, 228}, {238, 238, 234}, 0.6f, 40, 0, 0, 0.03);
  m.group = "Glass";
  {
    auto& g = m.plain("Clear glass", "Glass", {226, 238, 240}, 0.02f);
    g.opacity = 0.16f, g.ior = 1.52f;
  }
  {
    auto& g = m.plain("Frosted glass", "Glass", {234, 240, 242}, 0.6f);
    g.opacity = 0.6f, g.ior = 1.52f;
  }
  {
    auto& g = m.plain("Bronze glass", "Glass", {120, 92, 64}, 0.02f);
    g.opacity = 0.45f, g.ior = 1.52f;
  }
  m.metal("Mirror", {244, 246, 248}, 0.03f);
  // Cut stones: clear colour that bends light strongly.
  struct Gem { const char* name; Color colour; float ior, opacity; };
  for (const Gem& gem : {Gem{"Diamond", {242, 246, 250}, 2.42f, 0.14f}, Gem{"Ruby", {176, 18, 52}, 1.77f, 0.55f},
                         Gem{"Sapphire", {26, 62, 164}, 1.77f, 0.55f}, Gem{"Emerald", {12, 132, 84}, 1.58f, 0.55f},
                         Gem{"Amethyst", {130, 80, 170}, 1.54f, 0.45f}}) {
    auto& g = m.plain(gem.name, "Glass", gem.colour, 0.02f);
    g.opacity = gem.opacity, g.ior = gem.ior;
  }
  m.group = "Paint and laminate";
  m.plain("White laminate", "Plastic", {240, 240, 236}, 0.35f);
  m.plain("Grey laminate", "Plastic", {150, 152, 154}, 0.35f);
  m.plain("White gloss paint", "Paint", {242, 242, 240}, 0.3f).clearcoat = 0.8f;
  m.plain("Matt wall paint", "Plaster", {234, 230, 220}, 0.95f).reflectivity = 0.2f;
  m.group = "Plastic";
  m.plain("White plastic", "Plastic", {236, 236, 232}, 0.3f);
  m.plain("Black plastic", "Plastic", {28, 28, 30}, 0.35f);
  m.plain("Red plastic", "Plastic", {196, 36, 40}, 0.3f);
  m.plain("Rubber", "Plastic", {44, 44, 46}, 0.9f);
  {
    auto& g = m.plain("Clear acrylic", "Plastic", {238, 244, 246}, 0.04f);
    g.opacity = 0.2f, g.ior = 1.49f;
  }
  m.group = "Fabric";
  m.pattern("Linen fabric", P::Fabric, {222, 212, 192}, {166, 152, 128}, 0.95f, 60, 0, 0, 0.3).sheen = 0.3f;
  m.pattern("Indigo fabric", P::Fabric, {62, 76, 126}, {32, 40, 78}, 0.95f, 60, 0, 0, 0.3).sheen = 0.3f;
  m.pattern("Jute", P::Fabric, {190, 154, 104}, {120, 90, 54}, 0.95f, 200, 0, 0, 1);
  m.pattern("Brown leather", P::Leather, {122, 72, 44}, {66, 36, 22}, 0.5f, 120, 0, 0, 0.3);
  m.pattern("Black leather", P::Leather, {44, 42, 42}, {22, 20, 20}, 0.45f, 120, 0, 0, 0.3);
  m.group = "Light";
  {
    auto& l = m.plain("Warm light 3000K", "Emission", {0, 0, 0}, 1);
    l.reflectivity = 0, l.emission = {255, 214, 160}, l.emissionStrength = 2.5f;
  }
  {
    auto& l = m.plain("White light 4000K", "Emission", {0, 0, 0}, 1);
    l.reflectivity = 0, l.emission = {255, 240, 220}, l.emissionStrength = 2.5f;
  }
  return m.lib;
}

}  // namespace

const std::vector<RenderMaterial>& materialLibrary() {
  static const std::vector<RenderMaterial> lib = build();
  return lib;
}

}  // namespace ak
