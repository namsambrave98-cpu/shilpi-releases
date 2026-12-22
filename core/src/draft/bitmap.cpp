// Reading picture files for drawings.
#include <akriti/draft/display.hpp>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include <stb_image.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <filesystem>
#include <fstream>

namespace ak::draft {

namespace {
std::vector<stbi_uc> bytes(const std::string& path, std::size_t most) {
  std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary | std::ios::ate);
  if (!f) return {};
  const auto n = std::size_t(std::max<std::streamoff>(0, f.tellg()));
  std::vector<stbi_uc> b(std::min(n, most));
  f.seekg(0);
  f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()));
  return b;
}
}  // namespace

std::optional<std::pair<int, int>> bitmapSize(const std::string& path) {
  auto b = bytes(path, 1u << 20);
  int w = 0, h = 0, n = 0;
  if (b.empty() || !stbi_info_from_memory(b.data(), int(b.size()), &w, &h, &n) || w < 1 || h < 1) return std::nullopt;
  return std::pair{w, h};
}

std::optional<Bitmap> loadBitmap(const std::string& path) {
  auto b = bytes(path, 1u << 30);
  int w = 0, h = 0, n = 0;
  if (b.empty()) return std::nullopt;
  stbi_uc* p = stbi_load_from_memory(b.data(), int(b.size()), &w, &h, &n, 4);
  if (!p) return std::nullopt;
  Bitmap m;
  m.w = w;
  m.h = h;
  m.rgba.assign(p, p + std::size_t(w) * std::size_t(h) * 4);
  stbi_image_free(p);
  if (n == 2 || n == 4) for (std::size_t i = 3; i < m.rgba.size() && !m.clear; i += 4) m.clear = m.rgba[i] != 255;
  return m;
}

}  // namespace ak::draft
