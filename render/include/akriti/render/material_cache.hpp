// Akriti render: materials, their textures and the texture mapping of objects, on the GPU.
//
// One cache serves every viewport and the material editor's little pictures. Each material
// is a small uniform plus six textures; textures are shared by everything that shows the
// same picture or pattern. Editing a colour or a size only rewrites the uniform.
#pragma once

#include <akriti/document.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/render/gpu.hpp>

#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace ak::render {

class Pipelines;

class MaterialCache {
 public:
  // `pixels` is the size of pattern images; pictures are kept to twice that.
  explicit MaterialCache(Gpu& gpu, int pixels = 1024);
  ~MaterialCache();
  MaterialCache(const MaterialCache&) = delete;
  MaterialCache& operator=(const MaterialCache&) = delete;

  WGPUBindGroupLayout materialLayout() const { return materialLayout_; }  // group 2
  WGPUBindGroupLayout mappingLayout() const { return mappingLayout_; }    // group 3

  // Draws with the display colour when m is null. `doc` gives the pictures.
  // Over: one of several drawn on the same faces, for blends, two-sided materials and decals.
  struct Over {
    int side = 0;                    // 1: only the front, 2: only the back
    int kind = 0;                    // 1: on top of what is drawn already, 2: a decal
    float cover = 1;                 // how much of it shows
    MaterialPtr mask;                // whose Opacity texture says where
    std::shared_ptr<const std::vector<Decal>> decal;   // `m` is then what the decal lies on
    int number = 0;
  };
  WGPUBindGroup material(const Document& doc, const MaterialPtr& m, const Over& over);
  WGPUBindGroup material(const Document& doc, const MaterialPtr& m) { return material(doc, m, Over{}); }
  // What to draw one after the other for a material; one for most.
  struct Coat {
    WGPUBindGroup group = nullptr;
    MaterialPtr material;
    bool glass = false;              // drawn after everything opaque
    bool over = false;
  };
  std::vector<Coat> coats(const Document& doc, const MaterialPtr& m);
  // The uniform for an object's own axes and mapping channels, for points relative to `origin`.
  WGPUBindGroup mapping(const ObjectMapping* m, const Vec3& origin, WGPUBuffer& keep);
  WGPUBindGroup noMapping() const { return noMapping_; }

  // Wait for big textures instead of showing small stand-ins until they are ready (pictures to files, tests).
  void setWait(bool w) { wait_ = w; }
  // Once per frame: takes in finished textures.
  void tick();
  // A picture is about to be drawn: drops what the last few thousand did not need.
  void drawing();
  // Changes when a picture drawn before would look different now.
  std::uint64_t generation() const { return generation_; }
  // Work is still going on: draw again soon.
  bool busy() const { return pending_ > 0; }
  // The graphics pipelines, shared by every view that shares these materials.
  std::shared_ptr<Pipelines> pipelines(std::uint64_t frameBytes, std::uint64_t objectBytes);
  // Read every picture from its file again.
  void refresh();

 private:
  struct Texture {
    WGPUTexture tex = nullptr;
    WGPUTextureView view = nullptr;
    std::uint64_t used = 0;
    bool standIn = false;
    int w = 0, h = 0;       // of the picture itself
  };
  struct Pixels {
    int w = 0, h = 0, layers = 1, fullW = 0, fullH = 0;
    std::vector<std::vector<std::uint8_t>> levels;  // RGBA, all layers of a level after each other
  };
  struct Job {
    std::future<Pixels> result;
    bool srgb = false;
  };
  struct Group {
    MaterialPtr material, mask;
    std::shared_ptr<const std::vector<Decal>> decal;
    WGPUBuffer buffer = nullptr;
    WGPUBindGroup group = nullptr;
    std::uint64_t used = 0;
    std::vector<std::string> keys;   // textures it holds
    std::uint64_t made = 0;          // texture generation it was made with
  };
  Texture upload(const Pixels& p, bool srgb, const char* label);
  Texture& texture(const Document& doc, const TextureMap2D& t, bool srgb, std::string& key);
  void drop(Texture& t);
  void drop(Group& g);
  WGPUBindGroup makeGroup(WGPUBuffer buffer, WGPUTextureView views[6]);
  static Pixels fromPattern(const TextureMap2D& t, int resolution);
  static Pixels fromPicture(const std::shared_ptr<const std::string>& bytes, const TextureMap2D& t, int most);
  static void makeLevels(Pixels& p);

  Gpu& gpu_;
  int pixels_;
  WGPUBindGroupLayout materialLayout_ = nullptr, mappingLayout_ = nullptr;
  WGPUSampler sampler_ = nullptr;
  Texture white_;
  Group plain_;                      // no material
  WGPUBindGroup noMapping_ = nullptr;
  WGPUBuffer noMappingBuf_ = nullptr;
  std::map<std::string, Texture> textures_;
  std::map<std::string, Job> jobs_;
  std::map<std::tuple<const void*, double, const void*, const void*, int, int, int, float>, Group> groups_;
  std::uint64_t frame_ = 1, generation_ = 1;
  int pending_ = 0;
  std::shared_ptr<Pipelines> pipelines_;
  bool wait_ = true;
};

}  // namespace ak::render
