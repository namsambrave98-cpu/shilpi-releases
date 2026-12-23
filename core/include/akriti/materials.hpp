// Render materials for the Rendered display mode: a small built-in library of
// physically based materials with procedural textures (no image files needed),
// assigned per object. All definitions here are Akriti's own.
#pragma once

#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <optional>
#include <string>
#include <vector>

namespace ak {

enum class TexturePattern { Plain = 0, Wood, Marble, Brick, Concrete, Tiles, Checker, Brushed, Stone, Fabric };
const char* patternName(TexturePattern p);

struct RenderMaterial {
  std::string name;
  std::string group;            // "Wood", "Stone", "Metal" ...
  Color base{200, 200, 200};    // main colour (sRGB)
  Color second{150, 150, 150};  // pattern colour: grain, veins, mortar ...
  float metallic = 0;           // 0 dielectric .. 1 metal
  float roughness = 0.5f;       // 0 mirror .. 1 matte
  float opacity = 1;            // < 1 for glass
  TexturePattern pattern = TexturePattern::Plain;
  float scale = 100;            // pattern size in mm (one board, one brick, one tile)
};

// The built-in library, grouped.
const std::vector<RenderMaterial>& materialLibrary();
// By name, ignoring case; also matches a library name that starts with the text ("teak" finds "Teak wood").
const RenderMaterial* findMaterial(const std::string& name);

// The user-text key an object's render material is stored under.
inline const char* kMaterialKey = "akriti.render.material";
// The material an object renders with: its own, else its BIM material if the library knows it, else none.
const RenderMaterial* materialOf(const Object& o);
// The same, then its layer's material.
const RenderMaterial* materialOf(const Document& doc, const Object& o);

// An image texture laid on an object from three sides (no UVs needed), as Rhino's box mapping does.
// Stored in user text as "size|path"; size is the width of one repeat of the image in mm.
inline const char* kTextureKey = "akriti.render.texture";
struct TextureMap {
  std::string path;
  double size = 1000;
};
std::optional<TextureMap> textureOf(const Object& o);
std::string encodeTexture(const TextureMap& t);

}  // namespace ak
