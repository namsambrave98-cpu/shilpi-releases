// Akriti render: pictures without a window (snapshots, tests, batch renders).
#pragma once

#include <akriti/document.hpp>
#include <akriti/render/viewport.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace ak::render {

// Render `doc` from a named view (Top, Front, Right, Perspective ...) and save a PNG.
void snapshot(const Document& doc, const std::string& pngPath, const std::string& view = "Perspective", int width = 1280,
              int height = 800, const DisplayOptions& opt = {});

// The same as writePng, into memory. Empty when it fails.
std::vector<std::uint8_t> encodePng(const std::vector<std::uint8_t>& rgba, int width, int height);
std::vector<std::uint8_t> encodeJpeg(const std::vector<std::uint8_t>& rgba, int width, int height, int quality);
bool writePng(const std::string& path, const std::vector<std::uint8_t>& rgba, int width, int height);

}  // namespace ak::render
