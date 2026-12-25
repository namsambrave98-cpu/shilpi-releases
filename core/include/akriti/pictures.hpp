// Picture files as pixels, for textures, decals and panoramas: PNG, JPG, BMP, TGA, GIF, PSD, TIFF, DDS,
// Radiance HDR and OpenEXR. One reader, so the views, the finished pictures and the exporters agree.
#pragma once

#include <akriti/materials.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ak::pictures {

struct Picture {
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgba;      // 4 a pixel, from the top
  std::vector<float> light;            // HDR and EXR: linear red, green, blue a pixel, brighter than white too; else empty
};

// Nothing when it is no picture or of a kind that can't be read; `why` then says so.
std::optional<Picture> decode(const std::string& bytes, std::string* why = nullptr);
bool size(const std::string& bytes, int& width, int& height);   // from the header where it is quick
const std::vector<std::string>& extensions();                   // for file dialogs and dropped files
std::string png(int width, int height, const std::vector<std::uint8_t>& rgba);

// The adjustments of a texture (gamma, gain, colour mask ...), worked into its pixels.
void adjust(const TextureMap2D& t, std::vector<std::uint8_t>& rgba);
std::string adjustKey(const TextureMap2D& t);                   // the same key, the same adjustments; "" = none

}  // namespace ak::pictures
