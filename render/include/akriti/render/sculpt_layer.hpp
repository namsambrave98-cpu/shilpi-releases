// The mesh being sculpted, drawn in place of its object: the surface in pieces that are sent again
// only when the brush changed them, shaded like a clay sample (our own, no picture is loaded).
#pragma once

#include <akriti/render/viewport.hpp>
#include <akriti/sculpt/session.hpp>

namespace ak::render {

// The materials of the sculpt view: how light falls on the clay. Formulas, no pictures.
enum class Clay { RedWax, Grey, White, Skin, Plasticine, Stone, Granite, Bronze, Copper, Gold, Silver, Jade, Black, Flat, Normals, Count };
struct ClayLook {
  const char* name;
  float base[3], spec[3], sharp;
  int mode;       // 0 lit, 1 flat silhouette, 2 the way each face looks as colour
  float grain;    // speckle, 0..1
};
const ClayLook& clayLook(Clay c);
const char* clayName(Clay c);

class SculptLayer final : public LiveLayer {
 public:
  SculptLayer(const ak::sculpt::Session& s, const Vec3& origin, std::vector<ObjectId> objects);
  ~SculptLayer() override;
  SculptLayer(const SculptLayer&) = delete;
  SculptLayer& operator=(const SculptLayer&) = delete;

  bool replaces(ObjectId id) const override;
  std::uint64_t version() const override;
  void draw(Gpu& gpu, WGPURenderPassEncoder pass, WGPUBindGroupLayout frameLayout, WGPUBindGroup frame, const Camera& cam,
            const Vec3& anchor, int msaa) override;

  Clay clay = Clay::RedWax;
  bool wire = false;    // polyframe
  bool flat = false;    // faceted shading
  bool groups = false;  // the polygroups in their colours, also without the faces

 private:
  struct Buffers {
    WGPUBuffer verts = nullptr, faces = nullptr, lines = nullptr, creases = nullptr;
    std::uint64_t version = 0, vertRoom = 0, faceRoom = 0, lineRoom = 0, creaseRoom = 0;
    std::uint32_t faceCount = 0, lineCount = 0, creaseCount = 0;
    bool wired = false;
  };
  void release();
  void pipelines(WGPUDevice d, WGPUBindGroupLayout frameLayout, int msaa);
  const ak::sculpt::Session& session_;
  Vec3 origin_;
  std::vector<ObjectId> objects_;
  std::vector<Buffers> buffers_;
  std::uint64_t layout_ = 0;
  WGPUShaderModule module_ = nullptr;
  WGPUBindGroupLayout own_ = nullptr;
  WGPUBindGroup group_ = nullptr;
  WGPUBuffer uniform_ = nullptr;
  WGPURenderPipeline solid_ = nullptr, lines_ = nullptr, creases_ = nullptr;
  int msaa_ = 0;
  WGPUDevice device_ = nullptr;
};

}  // namespace ak::render
