#include <akriti/render/offscreen.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include <stdexcept>

namespace ak::render {

std::vector<std::uint8_t> encodePng(const std::vector<std::uint8_t>& rgba, int w, int h) {
  std::vector<std::uint8_t> out;
  if (w <= 0 || h <= 0 || rgba.size() < std::size_t(w) * std::size_t(h) * 4) return out;
  stbi_write_png_to_func(
      [](void* to, void* data, int n) {
        auto* p = static_cast<std::uint8_t*>(data);
        static_cast<std::vector<std::uint8_t>*>(to)->insert(static_cast<std::vector<std::uint8_t>*>(to)->end(), p, p + n);
      },
      &out, w, h, 4, rgba.data(), w * 4);
  return out;
}

std::vector<std::uint8_t> encodeJpeg(const std::vector<std::uint8_t>& rgba, int w, int h, int quality) {
  std::vector<std::uint8_t> out;
  if (w <= 0 || h <= 0 || rgba.size() < std::size_t(w) * std::size_t(h) * 4) return out;
  stbi_write_jpg_to_func(
      [](void* to, void* data, int n) {
        auto* p = static_cast<std::uint8_t*>(data);
        static_cast<std::vector<std::uint8_t>*>(to)->insert(static_cast<std::vector<std::uint8_t>*>(to)->end(), p, p + n);
      },
      &out, w, h, 4, rgba.data(), quality);
  return out;
}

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
  for (int i = 0; i < opt.refine && vr.refining(); ++i) vr.render(doc, cam, opt);
  auto px = vr.readPixels();
  if (px.empty() || !writePng(path, px, w, h)) throw std::runtime_error("could not write " + path);
}

}  // namespace ak::render
