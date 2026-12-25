// Akriti render: little pictures of materials on a ball, for lists and the editor.
#pragma once

#include <akriti/render/viewport.hpp>

#include <map>
#include <memory>
#include <vector>

namespace ak::render {

class MaterialPreviews {
 public:
  explicit MaterialPreviews(Gpu& gpu);
  ~MaterialPreviews();
  MaterialPreviews(const MaterialPreviews&) = delete;
  MaterialPreviews& operator=(const MaterialPreviews&) = delete;

  struct Picture {
    WGPUTextureView view = nullptr;  // null: not drawn yet, ask again next frame
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
  };
  // The picture of a material; `doc` gives its pictures. At most a few are drawn a frame.
  Picture get(const Document& doc, const MaterialPtr& m);
  void newFrame() { budget_ = 3, ++frame_; }

  enum class Shape { Ball, Cube, Cylinder };
  // The document that shows a material on a shape, sized so its texture can be judged.
  // Those a blend or a two-sided material is made of, all the way down. A picture is old when one of them changed.
  static std::vector<MaterialPtr> parts(const Document& doc, const RenderMaterial& m);
  static void scene(Document& out, const Document& from, const RenderMaterial& m, Shape s);
  static Camera camera(const Document& scene, double aspect);
  static DisplayOptions options();
  static constexpr int kSize = 128;

 private:
  struct Cell {
    int index = -1;
    std::uint64_t used = 0;
    MaterialPtr material;
    std::vector<MaterialPtr> parts;
  };
  Gpu& gpu_;
  SceneCache cache_;
  ViewportRenderer view_;
  Document scene_;
  std::vector<std::pair<WGPUTexture, WGPUTextureView>> pages_;
  std::map<const RenderMaterial*, Cell> cells_;
  std::vector<int> free_;
  int next_ = 0, budget_ = 3;
  std::uint64_t frame_ = 0;
};

}  // namespace ak::render
