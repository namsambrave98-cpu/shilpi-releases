#include <akriti/render/offscreen.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include <stdexcept>

namespace ak::render {

bool writePng(const std::string& path, const std::vector<std::uint8_t>& rgba, int w, int h) {
  return stbi_write_png(path.c_str(), w, h, 4, rgba.data(), w * 4) != 0;
}

void snapshot(const Document& doc, const std::string& path, const std::string& view, int w, int h,
              const DisplayOptions& opt) {
  Gpu gpu;
  SceneCache cache(gpu);
  ViewportRenderer vr(gpu, cache);
  vr.resize(std::uint32_t(w), std::uint32_t(h));
  Camera cam;
  cam.kind = viewFromName(view);
  cam.zoomExtents(doc.boundingBox(), double(w) / h);
  vr.render(doc, cam, opt);
  auto px = vr.readPixels();
  if (px.empty() || !writePng(path, px, w, h)) throw std::runtime_error("could not write " + path);
}

}  // namespace ak::render
