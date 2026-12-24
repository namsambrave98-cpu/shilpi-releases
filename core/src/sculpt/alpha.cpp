// Brush alphas made by formulas (none are taken from anyone), and alphas from a picture.
#include <akriti/sculpt/session.hpp>

#include <algorithm>
#include <cmath>

namespace ak::sculpt {
namespace {

float hash2(int x, int y, int seed) {
  std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + std::uint32_t(seed) * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return float(h ^ (h >> 16)) / 4294967295.0f;
}
float noise(float x, float y, int seed) {
  const int xi = int(std::floor(x)), yi = int(std::floor(y));
  const float fx = x - float(xi), fy = y - float(yi);
  const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  const float a = hash2(xi, yi, seed), b = hash2(xi + 1, yi, seed), c = hash2(xi, yi + 1, seed), d = hash2(xi + 1, yi + 1, seed);
  return a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
}
float fbm(float x, float y, int seed, int octaves) {
  float s = 0, a = 0.5f;
  for (int i = 0; i < octaves; ++i) s += a * noise(x, y, seed + i), x *= 2.03f, y *= 2.03f, a *= 0.5f;
  return s;
}
// Distance to the nearest of one scattered point per cell; `second` the next one.
float cells(float x, float y, int seed, float& second) {
  const int xi = int(std::floor(x)), yi = int(std::floor(y));
  float best = 9, next = 9;
  for (int i = -1; i <= 1; ++i)
    for (int j = -1; j <= 1; ++j) {
      const float px = float(xi + i) + hash2(xi + i, yi + j, seed), py = float(yi + j) + hash2(xi + i, yi + j, seed + 7);
      const float d = std::hypot(px - x, py - y);
      if (d < best) next = best, best = d;
      else next = std::min(next, d);
    }
  second = next;
  return best;
}
float soft(float r) {
  const float t = std::clamp(1 - r, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
float edge(float r, float from) { return std::clamp((1 - r) / std::max(1 - from, 1e-3f), 0.0f, 1.0f); }

template <class F>
Alpha make(const char* name, F f) {
  Alpha a;
  a.name = name, a.size = 256;
  a.px.resize(256 * 256);
  for (int j = 0; j < 256; ++j)
    for (int i = 0; i < 256; ++i) {
      const float u = (float(i) + 0.5f) / 128 - 1, v = 1 - (float(j) + 0.5f) / 128;
      a.px[std::size_t(j * 256 + i)] = std::clamp(f(u, v), 0.0f, 1.0f);
    }
  return a;
}

}  // namespace

float Alpha::sample(float u, float v) const {
  if (size <= 0 || u <= -1 || u >= 1 || v <= -1 || v >= 1) return 0;
  const float x = std::clamp((u + 1) * 0.5f * float(size) - 0.5f, 0.0f, float(size - 1));
  const float y = std::clamp((1 - v) * 0.5f * float(size) - 0.5f, 0.0f, float(size - 1));
  const int xi = std::min(int(x), size - 2), yi = std::min(int(y), size - 2);
  if (size < 2) return px[0];
  const float fx = x - float(xi), fy = y - float(yi);
  const float* r = px.data() + std::size_t(yi) * std::size_t(size) + xi;
  return (r[0] * (1 - fx) + r[1] * fx) * (1 - fy) + (r[size] * (1 - fx) + r[size + 1] * fx) * fy;
}

const std::vector<Alpha>& builtInAlphas() {
  static const std::vector<Alpha> all = [] {
    std::vector<Alpha> a;
    a.push_back(make("Soft round", [](float u, float v) { return soft(std::hypot(u, v)); }));
    a.push_back(make("Hard round", [](float u, float v) { return edge(std::hypot(u, v), 0.9f); }));
    a.push_back(make("Dome", [](float u, float v) { return std::sqrt(std::max(0.0f, 1 - u * u - v * v)); }));
    a.push_back(make("Square", [](float u, float v) { return edge(std::max(std::abs(u), std::abs(v)) * 1.15f, 0.92f); }));
    a.push_back(make("Ring", [](float u, float v) { return soft(std::abs(std::hypot(u, v) - 0.65f) / 0.22f); }));
    a.push_back(make("Line", [](float u, float v) { return soft(std::abs(u) / 0.14f) * edge(std::abs(v), 0.7f); }));
    a.push_back(make("Twin line", [](float u, float v) { return soft(std::abs(std::abs(u) - 0.28f) / 0.14f) * edge(std::abs(v), 0.7f); }));
    a.push_back(make("Grooves", [](float u, float v) {
      return (0.5f - 0.5f * std::cos(u * 18.85f)) * edge(std::hypot(u, v), 0.75f);
    }));
    a.push_back(make("Grain", [](float u, float v) { return fbm(u * 9 + 20, v * 9 + 20, 3, 4) * 1.4f * edge(std::hypot(u, v), 0.6f); }));
    a.push_back(make("Stone", [](float u, float v) {
      float second;
      const float d = cells(u * 4 + 10, v * 4 + 10, 11, second);
      return (0.55f * std::min(1.0f, (second - d) * 2.2f) + 0.45f * fbm(u * 6 + 3, v * 6 + 9, 5, 5)) * edge(std::hypot(u, v), 0.65f);
    }));
    a.push_back(make("Cracks", [](float u, float v) {
      float second;
      const float d = cells(u * 3 + fbm(u * 5, v * 5, 2, 3) + 5, v * 3 + fbm(u * 5, v * 5, 9, 3) + 5, 21, second);
      return soft((second - d) / 0.16f) * edge(std::hypot(u, v), 0.6f);
    }));
    a.push_back(make("Pores", [](float u, float v) {
      float second;
      const float d = cells(u * 7 + 30, v * 7 + 30, 31, second);
      return soft(d / 0.42f) * edge(std::hypot(u, v), 0.6f);
    }));
    a.push_back(make("Scales", [](float u, float v) {
      const float y = v * 3.5f + 10, row = std::floor(y);
      const float x = u * 3.5f + (std::fmod(row, 2.0f) != 0 ? 0.5f : 0.0f) + 10;
      const float dx = x - std::floor(x) - 0.5f, dy = y - row - 0.15f;
      return std::max(0.0f, 1 - std::hypot(dx * 1.6f, dy * 1.1f)) * edge(std::hypot(u, v), 0.7f);
    }));
    a.push_back(make("Weave", [](float u, float v) {
      const float x = u * 5 + 10, y = v * 5 + 10;
      const bool over = (int(std::floor(x)) + int(std::floor(y))) % 2 == 0;
      const float t = over ? x - std::floor(x) : y - std::floor(y);
      return std::sin(t * 3.14159f) * 0.9f * edge(std::max(std::abs(u), std::abs(v)), 0.85f);
    }));
    a.push_back(make("Petal", [](float u, float v) {
      const float r = std::hypot(u, v), t = std::atan2(v, u);
      const float rim = 0.35f + 0.6f * std::abs(std::cos(4 * t));
      return r < rim ? std::sqrt(std::max(0.0f, 1 - (r / rim) * (r / rim))) : 0.0f;
    }));
    return a;
  }();
  return all;
}

Alpha alphaFromGrey(const std::string& name, int w, int h, const unsigned char* grey) {
  Alpha a;
  a.name = name;
  a.size = std::clamp(std::max(w, h), 2, 1024);
  a.px.assign(std::size_t(a.size) * std::size_t(a.size), 0);
  const int side = std::max(w, h);
  if (w <= 0 || h <= 0) return a;
  for (int j = 0; j < a.size; ++j)
    for (int i = 0; i < a.size; ++i) {
      // The picture sits in the middle of a square.
      const int x = int((double(i) + 0.5) * side / a.size) - (side - w) / 2;
      const int y = int((double(j) + 0.5) * side / a.size) - (side - h) / 2;
      if (x >= 0 && y >= 0 && x < w && y < h) a.px[std::size_t(j) * std::size_t(a.size) + std::size_t(i)] = float(grey[std::size_t(y) * std::size_t(w) + std::size_t(x)]) / 255;
    }
  return a;
}

}  // namespace ak::sculpt
