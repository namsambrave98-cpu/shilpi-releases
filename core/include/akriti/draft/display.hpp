// Akriti drafting: what the drawing looks like, as line pieces and filled
// four-sided pieces. The screen, the plot preview and PDF all use this list.
#pragma once

#include <akriti/draft/text.hpp>
#include <akriti/plotstyles.hpp>

namespace ak::draft {

// Positions are relative to DisplayOptions::origin. width > 0: a line from (x0,y0) to (x1,y1),
// that many pixels wide. width 0: the filled area of all four corners.
struct Piece {
  float x0, y0, x1, y1, x2, y2, x3, y3;
  std::uint32_t rgba = 0xFFFFFFFF;       // 0xAABBGGRR, as the graphics card reads it
  float width = 1;
};
static_assert(sizeof(Piece) == 40);

// The visible part of a picture, in four-sided pieces, relative to DisplayOptions::origin like the lines.
// `uv` are the matching places in the picture file: 0..1 to the right and down.
struct Picture {
  std::string file;                      // as the drawing names it
  P2 corner, across, up;                 // the whole picture: lower left corner, along the bottom, up the side
  std::vector<std::array<P2, 4>> at, uv;
  std::size_t after = 0;                 // how many pieces lie under it
};

struct DisplayOptions {
  P2 origin;
  double pixel = 1;                      // drawing units per pixel, or per 1/10 mm when plotting
  std::uint32_t background = 0x212830;   // 0xRRGGBB
  bool lineweights = false;
  double pixelsPerMm = 3.8;
  bool plotting = false;                 // leave out layers that do not plot, viewport frames
  bool mono = false, grey = false;
  Box2 clip;                             // endless lines are cut to this
  std::string folder;                    // where the drawing is, to look for its pictures
  double ltscale = 1;                    // extra factor (viewport scale)
  const plotstyles::Table* styles = nullptr;   // a plot style table: colour index to colour and width
  std::vector<std::string> frozen;       // layers off in this view only
  bool off(const std::string& layer) const {
    for (auto& f : frozen) if (sameName(f, layer)) return true;
    return false;
  }
};

// Where one object's pieces lie in the list of all of them, as it was last sent to the screen.
struct Span {
  Id id = 0;
  std::uint64_t rev = 0;
  std::size_t at = 0, n = 0;           // first piece and how many
  bool operator==(const Span&) const = default;
};
// What has to be sent again: runs of `now` (first piece, how many) that are not where they were, as they were.
// Neighbouring ones are one run. Both lists in the order of `at`.
std::vector<std::pair<std::size_t, std::size_t>> changedRuns(const std::vector<Span>& was, const std::vector<Span>& now);

// Layers frozen in one viewport.
std::vector<std::string> frozenIn(const Entity& viewport);
// Pictures lie behind all lines; they are only collected when `pictures` is given.
void display(const Entity& e, const Tables& t, const DisplayOptions& o, std::vector<Piece>& out, std::vector<Picture>* pictures = nullptr);
// Where a picture or attached drawing is: as written, beside the drawing, or "" when it cannot be found.
std::string findFile(const std::string& written, const std::string& folder);

struct Bitmap { int w = 0, h = 0; bool clear = false; std::vector<std::uint8_t> rgba; };   // clear: some of it is see-through
std::optional<Bitmap> loadBitmap(const std::string& path);         // PNG, JPEG, BMP, TGA, GIF
std::optional<std::pair<int, int>> bitmapSize(const std::string& path);
bool savePng(const Bitmap& b, const std::string& path);
std::string pngBytes(const Bitmap& b);                            // the same into memory; empty when it fails
std::uint32_t displayColor(const Props& p, const Tables& t, const DisplayOptions& o);
// The flat path cut into the dashes of a line type; ends always carry a dash.
void dashed(const std::vector<P2>& path, const std::vector<double>& pattern, double scale, double pixel,
            const std::function<void(P2, P2)>& piece);

}  // namespace ak::draft
