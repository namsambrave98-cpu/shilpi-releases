// Render materials: what a surface looks like in Rendered views.
//
// A document has a table of materials (Document::State::materials). An object uses its own
// material, or its layer's, and single faces can have their own (Rhino's rules). Every
// material, whatever its type, is a set of physically based values plus up to six texture
// slots; the type only decides which controls the editor shows.
//
// Textures are pictures or patterns. Patterns are worked out by Akriti as seamless images
// of a known real size (procedural.hpp), so both kinds are drawn the same, cheap way.
#pragma once

#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak {

// Numbers are kept in files: add new ones at the end.
enum class TexturePattern {
  Plain = 0, Wood, Marble, Brick, Concrete, Tiles, Checker, Brushed, Stone, Fabric,
  Granite, Noise, Grid, Dots, Gradient, Hatch, CrossHatch, Leather, Speckle, Terrazzo, Waves, Stucco,
  Image
};
constexpr int kPatternCount = int(TexturePattern::Image) + 1;
const char* patternName(TexturePattern p);
std::optional<TexturePattern> patternFromName(const std::string& name);
// Patterns made of cells (bricks, tiles, squares): their size is one cell, not the whole repeat.
bool patternHasCells(TexturePattern p);
bool patternHasGrain(TexturePattern p);

// Where a texture's coordinates come from.
enum class TexProjection {
  Box = 0,   // real size: by the object's mapping channel once it has one, else laid on each side of the
             // part in the part's own axes (like Rhino's WCS/OCS box style)
  Flat = 1,  // real size, straight down the part's Z axis (WCS/OCS)
  Channel = 2,  // always the object's mapping channel, its surface's own coordinates without one (planar, box, cylinder, sphere, surface, custom, unwrap)
};

enum class TexSlot { Color = 0, Bump, Roughness, Metallic, Opacity, Emission };
constexpr int kTexSlots = 6;
const char* texSlotName(TexSlot s);

struct TextureMap2D {
  bool on = true;
  TexturePattern pattern = TexturePattern::Plain;  // Plain = no texture in this slot
  std::string image;            // Image: the picture's file; its bytes are kept in the document too
  Color a{200, 200, 200};       // patterns: ground colour
  Color b{120, 120, 120};       // patterns: figure colour (grain, veins, joints)
  double amount = 1;            // how much it counts, 0..1
  double depth = 0.5;           // Bump: height between black and white, mm
  bool normalMap = false;       // Bump: the picture is a normal map
  bool invert = false;
  bool grayscale = false;
  bool useAlpha = false;        // Color: the picture's alpha makes holes
  bool mirror = false;          // mirror alternate tiles
  bool repeat = true;           // off: laid once, nothing outside it
  // Mapping
  TexProjection projection = TexProjection::Box;
  int channel = 1;
  bool realSize = true;         // sizes in mm (Box and Flat always); off: repeats over the mapping
  double width = 1000;          // mm of one repeat (or of one cell)
  double height = 0;            // 0 = keeps the picture's or pattern's proportions
  double joint = 0;             // cells: width of the joint, mm
  double offsetU = 0, offsetV = 0;    // mm with realSize, else parts of a repeat
  double repeatU = 1, repeatV = 1;    // extra repeats
  double rotation = 0;          // degrees
  bool alongGrain = false;      // U runs along the longest side of the part
  // Adjustments, worked into the picture before it is drawn (pictures.hpp)
  bool smooth = true;           // off: pixels stay squares when seen close
  double gamma = 1, multiply = 1, gain = 0.5, saturation = 1;
  double hue = 0;               // turn of the colours, degrees
  double low = 0, high = 1;     // values are held between these
  bool mask = false;            // Color: this colour is a hole
  Color maskColor{255, 255, 255};
  double maskTolerance = 0.05;  // 0..1
  bool adjusted() const {
    return gamma != 1 || multiply != 1 || gain != 0.5 || saturation != 1 || hue != 0 || low != 0 || high != 1 || mask;
  }
  bool used() const { return pattern != TexturePattern::Plain; }
  bool active() const { return used() && on && amount > 0; }
  bool operator==(const TextureMap2D&) const = default;
};

struct RenderMaterial {
  std::string id;               // stays the same when renamed; empty in the built-in library
  std::string name;
  std::string group;            // "Wood", "Stone", "Metal" ... (library folder)
  std::string type = "Custom";  // Custom, PBR, Metal, Glass, Paint, Plaster, Plastic, Picture, Gem, Emission, Blend, DoubleSided
  std::string notes;
  Color base{255, 255, 255};
  float metallic = 0;           // 0 dielectric .. 1 metal
  float roughness = 0.5f;       // 0 mirror .. 1 matte
  float reflectivity = 0.5f;    // dielectric reflection at a square look: 0.5 = 4 %
  float opacity = 1;            // < 1 for glass
  float ior = 1.5f;
  float clearcoat = 0;          // lacquer on top
  float clearcoatRoughness = 0.05f;
  float sheen = 0;              // cloth
  Color emission{0, 0, 0};
  float emissionStrength = 1;
  float specularTint = 0;       // the reflection of a dielectric takes the base colour
  float sheenTint = 0.7f;       // 0: white sheen, 1: the base colour
  float opacityRoughness = -1;  // how blurred things look through it; below 0: as rough as the surface
  float subsurface = 0;         // light that goes in and comes out again: wax, skin, milk
  Color subsurfaceColor{255, 255, 255};
  float anisotropy = 0;         // brushed: highlights stretched one way, 0..1
  float anisotropyTurn = 0;     // 0..1 of a full turn
  // Blend and DoubleSided: made of two others of the document, by id. The rest of the values are not used then.
  std::string first, second;    // Blend: under and over. DoubleSided: front and back
  float mix = 0.5f;             // Blend: how much of the second; the Opacity slot's texture multiplies it
  bool unlit = false;           // drawn flat, without light (Rhino's self-illumination off)
  std::array<TextureMap2D, kTexSlots> tex;

  const TextureMap2D& slot(TexSlot s) const { return tex[std::size_t(s)]; }
  TextureMap2D& slot(TexSlot s) { return tex[std::size_t(s)]; }
  bool isBlend() const { return type == "Blend"; }
  bool isDoubleSided() const { return type == "DoubleSided"; }
  bool isPair() const { return isBlend() || isDoubleSided(); }
  bool seeThrough() const { return opacity < 0.99f || slot(TexSlot::Opacity).active() || (slot(TexSlot::Color).active() && (slot(TexSlot::Color).useAlpha || slot(TexSlot::Color).mask)); }
  bool operator==(const RenderMaterial&) const = default;
};
const std::vector<std::string>& materialTypes();
// The starting values of a type ("New glass material").
RenderMaterial newMaterial(const std::string& type);
// The settings the editor offers for a type. Textures by the slot's name, values by the names below.
bool typeHas(const std::string& type, const std::string& what);
// Move a material to another type, keeping what the new type also has. Returns what had to go.
std::vector<std::string> changeMaterialType(RenderMaterial& m, const std::string& type);

// ---- the built-in library -----------------------------------------------------------------
const std::vector<RenderMaterial>& materialLibrary();
// By name, ignoring case; also matches a library name that starts with the text ("teak" finds "Teak wood").
const RenderMaterial* findMaterial(const std::string& name);

// ---- a document's materials -----------------------------------------------------------------
// By id, or by name (ignoring case).
MaterialPtr documentMaterial(const Document& doc, const std::string& idOrName);
// The material something is shown with; null = its display colour.
MaterialPtr materialOf(const Document& doc, const Object& o);                          // own, else layer's
MaterialPtr materialOfFace(const Document& doc, const Object& o, std::size_t face);    // 1-based face
bool materialFromLayer(const Object& o);
// Object::material of a part of a block that takes the material of the block's use (Rhino's "by parent").
inline const char* kMaterialByParent = "*parent";
// Add a material (a new id and a free name if needed); returns its id.
std::string addMaterial(Document& doc, RenderMaterial m);
// The document's material of that name, else the built-in one copied into the document; "" if neither has it.
std::string ensureMaterial(Document& doc, const std::string& name);
std::string freeMaterialName(const Document& doc, const std::string& wanted);
// Everything that names a material or a picture, asked in one place: objects, parts of blocks, single faces,
// layers and saved layer states, the ground, BIM names, and materials made of others.
std::set<std::string> materialsInUse(const Document& doc);
// Put other materials in place of some, everywhere ("" = none).
void replaceMaterials(Document& doc, const std::map<std::string, std::string>& into);
// Delete the materials nothing uses, and the pictures only they had. Returns how many materials went.
int deleteUnusedMaterials(Document& doc);
// A material of another document, brought into this one with its pictures; shared if it is here already.
std::string bringMaterial(Document& doc, const Document::State& from, const std::string& id);
// Take a material off the document and everything that used it.
void deleteMaterial(Document& doc, const std::string& id);
// How many objects show it (themselves, by layer or on a face).
int materialUses(const Document& doc, const std::string& id);
std::vector<ObjectId> objectsWithMaterial(const Document& doc, const std::string& id);
// Object or face refs; "" = by layer. Single faces that have a material of their own keep it, or lose it.
enum class OwnFaces { Keep, Remove };
void assignMaterial(Document& doc, const std::vector<ObjectId>& ids, const std::string& id, OwnFaces faces = OwnFaces::Keep);
void assignMaterialToLayer(Document& doc, LayerId layer, const std::string& id);
// Give the same thing one entry: materials that look alike are merged. Returns how many went.
int mergeIdenticalMaterials(Document& doc);
// Files made before the material table kept a library name and an image in user text; turn those into materials.
void upgradeOldMaterials(Document& doc);
// Texture sizes are millimetres in every document now, whatever its unit; older files in another unit took them as units.
void upgradeTextureSizes(Document& doc);

// ---- pictures ------------------------------------------------------------------------------
// A picture's bytes: the copy kept in the document, else the file. Null if neither is there.
std::shared_ptr<const std::string> pictureBytes(const Document& doc, const std::string& image);
// Folders looked in, by file name, for a picture that is not at its full path (Options > Files).
void setPictureFolders(std::vector<std::string> folders);
// Read a picture file and keep a copy in the document, so the file can move or be sent alone.
// Returns the name to put in TextureMap2D::image. Throws if it can't be read.
std::string keepPicture(Document& doc, const std::string& path);
// A physically based material from picture files, or from those in a folder; their names say what each is for
// ("oak_basecolor", "oak-rough", "oak_n"). `left` gets those that could not be placed. Not added to the document yet.
RenderMaterial materialFromPictures(Document& doc, const std::vector<std::string>& files, std::vector<std::string>& left);
// Read the pictures again from the files they came from, where those are still there and have changed.
struct PictureNews {
  int changed = 0, same = 0;
  std::vector<std::string> lost;      // the file is not there, or never was known
};
PictureNews refreshPictures(Document& doc);
// Use another file for a picture, in every material that shows it. Throws if it can't be read.
void replacePicture(Document& doc, const std::string& image, const std::string& path);
std::vector<std::string> picturesUsed(const Document& doc);   // by materials, decals and the surroundings
void dropUnusedPictures(Document& doc);

// ---- files (one material: .akm) --------------------------------------------------------------
std::string materialToText(const RenderMaterial& m);
RenderMaterial materialFromText(const std::string& text);  // throws on nonsense
void saveMaterialFile(const Document& doc, const RenderMaterial& m, const std::string& path);  // with its pictures
RenderMaterial loadMaterialFile(Document& doc, const std::string& path);

// ---- before the material table (kept so old files and scripts still read) ---------------------
inline const char* kMaterialKey = "akriti.render.material";
inline const char* kTextureKey = "akriti.render.texture";

}  // namespace ak
