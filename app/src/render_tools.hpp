// What Render, the Rendering panel and animations keep while the app runs (render_tools.cpp).
#pragma once

#include "mapping_tools.hpp"
#include "materials_panel.hpp"
#include "settings.hpp"

#include <akriti/animation.hpp>
#include <akriti/lighting.hpp>
#include <akriti/render/raytrace.hpp>

#include <webgpu/webgpu.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak::app {

class ScreenPicture {
 public:
  ~ScreenPicture();
  void put(render::Gpu& gpu, const std::vector<std::uint8_t>& rgba, int w, int h);
  void tidy(bool all = false);               // each frame
  WGPUTextureView view() const { return view_; }
  int width() const { return w_; }
  int height() const { return h_; }

 private:
  void drop();
  struct Old {
    WGPUTextureView view;
    WGPUTexture tex;
    int frame;
  };
  std::vector<Old> old_;
  WGPUTexture tex_ = nullptr;
  WGPUTextureView view_ = nullptr;
  int w_ = 0, h_ = 0;
};

struct RenderTools {
  ~RenderTools();
  // the picture
  std::unique_ptr<render::RayPicture> job;
  lighting::Settings set;
  ScreenPicture picture;
  std::vector<std::uint8_t> loaded;          // a picture opened from a file
  int w = 0, h = 0, shown = -1;
  double shownAt = 0, tookToShow = 0;
  bool told = true, open = false, front = false, realSize = false;
  std::string title, saveTo;
  int inView = -1;                           // RenderInWindow: over this view
  render::Camera::Crop inPart;
  std::string inCam;
  // the panel
  bool panel = false, editing = false, wantPanorama = false;
  std::string tab;
  // animations and batches
  struct Shot {
    render::Camera cam;
    std::optional<lighting::Sun> sun;
    std::string path, name;
  };
  std::vector<Shot> queue;
  std::vector<std::string> written;
  std::optional<render::Camera> base;        // the view as it was
  bool playing = false, recording = false, byRays = false, player = false;
  int frame = -1, playView = 3;
  double rate = 20, frameAt = 0;
  // EditLightByLooking
  std::optional<ObjectId> looking;
  bool lookDone = false;                     // Enter was pressed
  int lookView = 3;
  render::Camera lookBack;
  std::set<ObjectId> meshes;                 // ShowRenderMesh
};

}  // namespace ak::app
