// Pictures made by following light: Render. Runs on the processor, on every core, in passes that
// get cleaner; no graphics card needed.
#pragma once

#include <akriti/document.hpp>
#include <akriti/lighting.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/tessellate.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ak::render {

struct RayScene;  // everything seen, as it was when it was gathered

struct RayGather {
  ViewContext view;                         // layers, objects and clipping as in this view
  // Meshes already made for the screen; may give null.
  std::function<std::shared_ptr<const DisplayMesh>(const Object&)> mesh;
  // Used in place of the document's own, for a sun that moves in an animation.
  std::optional<lighting::Sun> sun;
  bool arctic = false;                      // everything white, in even light
  bool objects = true;                      // false: only what is round the model
};
std::shared_ptr<const RayScene> gatherRays(const Document& doc, const RayGather& how = {});
std::size_t triangleCount(const RayScene& s);

class RayPicture {
 public:
  // Starts at once in the background. threads 0: all but one of the processor's.
  RayPicture(std::shared_ptr<const RayScene> scene, const Camera& cam, int width, int height, const lighting::Settings& s, int threads = 0);
  ~RayPicture();                            // stops
  RayPicture(const RayPicture&) = delete;
  RayPicture& operator=(const RayPicture&) = delete;

  int width() const;
  int height() const;
  int passes() const;                       // finished
  int wanted() const;
  bool done() const;                        // finished or stopped
  double seconds() const;                   // spent so far
  void stop();
  void wait();
  // As it is now, for the screen or a file: RGBA rows, the top one first. `clean` takes noise away.
  std::vector<std::uint8_t> picture(bool clean, double exposure) const;
  // Linear light, three floats a pixel, for HDR files.
  std::vector<float> light() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// A finished picture, for files and tests.
std::vector<std::uint8_t> rayPicture(const Document& doc, const Camera& cam, int width, int height, const lighting::Settings& s, const RayGather& how = {});

}  // namespace ak::render
