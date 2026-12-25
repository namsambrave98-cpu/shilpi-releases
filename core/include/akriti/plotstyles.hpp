// Akriti core: colour-dependent plot styles (AutoCAD and GstarCAD .ctb files).
//
// A table says, for each of the 255 drawing colours, how that colour prints: in which colour,
// how strong (screening) and how wide. An object's own colour picks the row; objects with a
// colour of their own that is none of the 255 print as they are.
#pragma once

#include <akriti/types.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ak::plotstyles {

struct Style {
  std::optional<std::uint32_t> color;   // 0xRRGGBB; empty = the object's own
  int screen = 100;                     // how strong, percent
  double width = -1;                    // mm; negative = the object's own
  bool grayscale = false;
};

struct Table {
  std::string name, description;
  std::array<Style, 256> styles;        // by colour index; 0 is not used
  const Style& at(int index) const { return styles[index >= 1 && index <= 255 ? std::size_t(index) : 7]; }
};

// The bytes of a .ctb file. Throws std::runtime_error when they are not one.
Table parse(const std::string& bytes, const std::string& name);
// "monochrome" (every colour black), "grayscale", or the path of a .ctb file. Null for "" or "none".
// Files are read once and kept until they change.
std::shared_ptr<const Table> find(const std::string& nameOrPath);

// The colour index whose colour is exactly this one; black is 7. 0 = none.
int indexOf(std::uint32_t rgb);
// What an object of colour `rgb` prints as with this style.
std::uint32_t printed(const Style& s, std::uint32_t rgb);
Color printed(const Style& s, const Color& c);

}  // namespace ak::plotstyles
