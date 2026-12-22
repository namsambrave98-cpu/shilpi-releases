// Patterns as seamless images. Each is worked out once as masks (how much of the second
// colour, height, gloss, tint) so colours can change without working it out again.
#pragma once

#include <akriti/materials.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace ak {

struct PatternImage {
  int width = 0, height = 0;
  int layers = 1;                      // 2: the second is the end grain
  // RGBA per pixel, layer after layer. R: share of colour b. G: height. B: roughness, 128 = no change.
  // A: tint, 128 = no change.
  std::vector<std::uint8_t> rgba;
};
// `resolution` is the width in pixels (a power of two).
PatternImage makePattern(const TextureMap2D& t, int resolution = 1024);
// Same key, same image.
std::string patternKey(const TextureMap2D& t, int resolution);
// Real size of the whole image, mm. For pictures give their pixel size.
void repeatSize(const TextureMap2D& t, int pixelsW, int pixelsH, double& w, double& h);
// The pattern in its colours as RGB, for files that only know pictures.
std::vector<std::uint8_t> colourPattern(const TextureMap2D& t, const PatternImage& p);

}  // namespace ak
