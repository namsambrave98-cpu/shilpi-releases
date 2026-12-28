// Design Studio nesting: true-shape nesting of flat parts on sheets.
//
// Parts are closed polygons with holes, so smaller parts can go inside larger
// ones' holes. The optimiser places them greedily, then works like sparrow
// (Gardeyn and Wauters, "An open-source heuristic to reboot 2D nesting
// research", 2025; github.com/JeroenGar/sparrow, MIT): parts are pushed into
// less room than they have, and overlaps are worked out again with guided local
// search. This is a C++ version of that method with fixed sheets, holes and
// several threads added. Lengths are in the drawing's units.
//
// No geometry kernel, window system or other library.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ak::nest {

struct V {
  double x = 0, y = 0;
};
using Poly = std::vector<V>;                    // closed; the last point is not repeated

struct Part {
  Poly outline;
  std::vector<Poly> holes;
  int quantity = 1;
  std::vector<double> angles;                   // radians it may be turned to; empty = any angle
  bool mayMirror = false;                       // may be turned face down
  int priority = 0;                             // higher goes first: when sheets run out, the lowest is left out
};

struct Result;

// Sheets of one size that may be used.
struct Stock {
  double width = 0, height = 0;
  int quantity = 0;                             // how many there are; 0 = as many as needed
  double cost = 0;                              // of one sheet; when no entry has a cost, the area counts instead
};

// Ways of searching. General takes everything. Ribbons is for long curved strips and Surfaces for large plates
// with curved edges; both need one sheet size and parts that may lie at any angle and are not flipped, and
// for a job they cannot take General is used. Auto picks by the shapes.
enum class Mode { Auto, General, Ribbons, Surfaces };

struct Options {
  Mode mode = Mode::Auto;
  double width = 2440, height = 1220;           // sheet; width <= 0: a strip of this height and any length
  // Sheet sizes to choose from, used in place of width and height unless empty. The mix with the least
  // cost (or area) is looked for. Entries without a size are skipped; a strip only counts as the one entry.
  std::vector<Stock> stock;
  double margin = 5;                            // clear border of the sheet
  double gap = 2;                               // least distance between two parts, kerf included
  double seconds = 30;                          // time to spend improving
  int threads = 0;                              // 0 = one per core
  std::uint64_t seed = 1;
  double tolerance = -1;                        // outlines may be simplified this far (the gap grows to match); < 0: chosen
  bool partInPart = true;                       // small parts may go in the holes of others
  const std::atomic<bool>* stop = nullptr;      // set to end early with the best so far
  std::function<void(double done)> progress;    // 0 .. 1, on the calling thread
  // Each better layout of all parts (of all that the stock has room for) as it is found, on the calling
  // thread. The search waits for it, so it should be quick. The result returned is never a worse one.
  std::function<void(const Result& sofar)> better;
};

// A point p of the part goes to (x, y) + turn(angle) * flip(p); flip negates x when mirrored.
struct Placement {
  int part = 0, copy = 0, sheet = 0;
  double x = 0, y = 0, angle = 0;
  bool mirrored = false;
  V apply(V p) const;
};

struct SheetUse {
  int parts = 0;
  double partArea = 0;                          // holes taken off
  double length = 0;                            // how far along the sheet the parts reach, border included
  double usage = 0;                             // part area of the whole sheet (of the length used, for a strip)
  int stock = 0;                                // index into Options::stock; 0 when that is empty
  double width = 0, height = 0;                 // of the whole sheet (the length used, for a strip)
};

struct Result {
  std::vector<Placement> placements;
  std::vector<SheetUse> sheets;
  std::vector<int> unplaced;                    // for each part, how many copies found no place
  // Part area against the whole sheets, but only the used length of the last one.
  double usage = 0;
  int placed() const { return static_cast<int>(placements.size()); }
  int missing() const { int n = 0; for (int u : unplaced) n += u; return n; }
};

Result nest(const std::vector<Part>& parts, const Options& options);
Mode modeFor(const std::vector<Part>& parts, const Options& options);           // the one nest() will use: never Auto

// Looks again, exactly, at placements (made here or moved by hand). With several sizes in stock, pass the
// sheets of the result as well; without them every sheet is taken to be the only stock entry, or else
// width by height.
struct Clash {
  int a = 0;                                    // index into placements
  int b = -1;                                   // the other one, -1 = the edge of the sheet
  double distance = 0;                          // 0 when they overlap
};
std::vector<Clash> check(const std::vector<Part>& parts, const std::vector<Placement>& placements, const Options& options);
std::vector<Clash> check(const std::vector<Part>& parts, const std::vector<Placement>& placements, const Options& options,
                         const std::vector<SheetUse>& sheets);

// Where a label has the most room: the middle of the largest circle in the material, and its radius.
V labelPoint(const Part& p, double* radius = nullptr);

double area(const Poly& p);                     // always >= 0
double netArea(const Part& p);                  // outline less holes
bool contains(const Poly& p, V q);

}  // namespace ak::nest
