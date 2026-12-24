// Akriti drafting: letters. A single-stroke drafting font of our own (used for
// SHX fonts and "txt"), and TrueType fonts read from the computer.
#pragma once

#include <akriti/draft/db.hpp>

#include <array>
#include <memory>

namespace ak::draft {

// Heights are in capital letters: a capital is 1 high.
class Font {
 public:
  virtual ~Font() = default;
  virtual double advance(char32_t c) const = 0;
  virtual bool stroke() const = 0;
  // Stroke fonts: pen paths. detail 0 (tiny) .. 2 (large on screen).
  virtual const std::vector<std::vector<P2>>& strokes(char32_t c, int detail) const = 0;
  // Outline fonts: filled four-sided pieces.
  virtual const std::vector<std::array<P2, 4>>& fill(char32_t c, int detail) const = 0;
  // Outline fonts: the closed outlines the fills are made from.
  virtual std::vector<std::vector<P2>> outline(char32_t, int) const { return {}; }
};

// "Arial", "arial.ttf", "romans.shx" ... falls back to something readable, never null.
const Font& fontNamed(const std::string& name);
const Font& strokeFont();
// Font names to offer in the text style list.
std::vector<std::string> fontNames();

struct TextLayout {
  struct Line { std::u32string s; double x = 0, y = 0, w = 0; };   // baseline start, in the text's own axes
  std::vector<Line> lines;
  const Font* font = nullptr;
  double height = 1, widthFactor = 1, oblique = 0;
  Box2 box;                                                       // in the text's own axes
  Xform place;                                                    // own axes to the drawing
};
// The letters of a dimension with a font of its own name the font in place of a style.
bool ownFont(const std::string& style, TextStyleDef& out);
TextLayout layoutText(const Entity& e, const Tables& t);
double textWidth(const std::string& s, const TextStyleDef& style, double height);

std::u32string decode(const std::string& utf8);
std::string encode(char32_t c);
// Text as DWG files keep it: %%c %%d %%p, and for multiline text \P, {\f...;}, \H, \S ... Gives the plain words.
std::string plainText(const std::string& raw, bool multiline);
std::string rawText(const std::string& plain, bool multiline);

// Closed outlines cut into four-sided pieces. nonzero: letters; otherwise islands are holes.
std::vector<std::array<P2, 4>> fillPieces(const std::vector<std::vector<P2>>& loops, bool nonzero);

}  // namespace ak::draft
