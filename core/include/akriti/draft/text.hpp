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
// Looks for shape fonts (.shx) in this folder too: the one of a drawing that is being opened.
void addFontFolder(const std::string& utf8Path);
// Font names to offer in the text style list.
std::vector<std::string> fontNames();
bool fontThere(const std::string& name);     // false: fontNamed gives another in its place

struct TextLayout {
  // Letters that look the same, one after another. x, y: where the first one stands, in the text's own axes.
  struct Run {
    std::u32string s;
    double x = 0, y = 0, w = 0;
    const Font* font = nullptr;
    double height = 1, wide = 1, lean = 0;                         // a letter's x times wide plus its y times lean
    double spread = 1;                                             // letters further apart
    int color = -1;                                                // -1: as the text
    std::optional<std::uint32_t> trueColor;
  };
  struct Rule { P2 a, b; int color = -1; std::optional<std::uint32_t> trueColor; };   // under, over and through letters, and between those of a fraction
  struct Line { std::u32string s; double x = 0, y = 0, w = 0; std::vector<Run> runs; };   // baseline start, in the text's own axes
  std::vector<Line> lines;
  std::vector<Rule> rules;
  const Font* font = nullptr;
  double height = 1, widthFactor = 1, oblique = 0;
  Box2 box;                                                       // in the text's own axes
  Xform place;                                                    // own axes to the drawing

  // Every letter: f(run, letter, x), where x is where it starts along its line, in the text's own axes.
  template <class F>
  void starts(F f) const {
    for (auto& l : lines)
      for (auto& r : l.runs) {
        double x = r.x;
        for (char32_t c : r.s) {
          f(r, c, x);
          x += r.font->advance(c) * r.wide * r.spread;
        }
      }
  }
  // Every letter: f(run, letter, at), where at(p) takes a point of the letter to the drawing.
  template <class F>
  void letters(F f) const {
    starts([&](const Run& r, char32_t c, double x) {
      f(r, c, [&](P2 g) { return place(P2{x + g.x * r.wide + g.y * r.lean, r.y + g.y * r.height}); });
    });
  }
};
// The letters of a dimension with a font of its own name the font in place of a style.
bool ownFont(const std::string& style, TextStyleDef& out);
TextLayout layoutText(const Entity& e, const Tables& t);
double textWidth(const std::string& s, const TextStyleDef& style, double height);

std::u32string decode(const std::string& utf8);
std::string encode(char32_t c);
// Text as DWG files keep it: %%c %%d %%p, and for multiline text \P, {\f...;}, \H, \S ... Gives the plain words.
// `from`, `till`: for every byte of them, where what it was made of begins and ends in `raw`.
std::string plainText(const std::string& raw, bool multiline, std::vector<std::size_t>* from = nullptr, std::vector<std::size_t>* till = nullptr);
// signs: Ø ° ± as %%c %%d %%p, which every font of a drafting program knows.
std::string rawText(const std::string& plain, bool multiline, bool signs = true);
// Other words for a text: what stays the same keeps its fonts, heights and colours.
void changeWords(Entity& e, const std::string& words);
// The same from what somebody typed, where formatting codes such as \S1/2; or \C1; may be among the words.
void typeWords(Entity& e, const std::string& typed);

// Closed outlines cut into four-sided pieces. nonzero: letters; otherwise islands are holes.
std::vector<std::array<P2, 4>> fillPieces(const std::vector<std::vector<P2>>& loops, bool nonzero);

}  // namespace ak::draft
