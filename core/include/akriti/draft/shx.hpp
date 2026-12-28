// Shape fonts (.shx): the single-stroke letters of DWG drawings, read from the files that a drafting
// program put on this computer or that came beside a drawing. Nothing of them is kept by Design Studio.
//
// The reading of the three kinds of file and the pen program follow craft-shx of CADCraft,
// Copyright (c) 2026 ArtCraft Team and the CADCraft contributors, MIT or Apache-2.0; see
// THIRD_PARTY_LICENSES.md. Rewritten in C++ for Design Studio's own fonts.
#pragma once

#include <akriti/draft/text.hpp>

#include <cstdint>
#include <unordered_map>

namespace ak::draft {

class ShxFile {
 public:
  enum class Kind { Shapes, BigFont, Unicode };
  struct Glyph { std::vector<std::vector<P2>> strokes; P2 advance; };   // in the font's own units

  // Null when it is not a shape font, is cut short, or has no letters.
  static std::unique_ptr<ShxFile> parse(std::string bytes);

  Kind kind() const { return kind_; }
  double above() const { return above_; }              // height of a capital
  bool has(std::uint16_t number) const { return records_.count(number) != 0; }
  // The shape that draws a letter, 0 = none.
  std::uint16_t shapeOf(char32_t c) const;
  // False for a shape that is broken; steps: pieces of a full turn.
  bool draw(std::uint16_t number, int steps, Glyph& out) const;

 private:
  struct Record { std::size_t at, end; };
  friend struct ShxPen;
  bool record(std::uint16_t number, std::size_t at, std::size_t end);
  void header(std::size_t at, std::size_t end);
  std::string data_;
  Kind kind_ = Kind::Shapes;
  double above_ = 0, width_ = 0;
  bool dual_ = false, headed_ = false;
  int encoding_ = 0;
  std::unordered_map<std::uint16_t, Record> records_;
};

// The font in an .shx file, null when there is none to read.
std::unique_ptr<Font> shxFont(std::string bytes);

}  // namespace ak::draft
