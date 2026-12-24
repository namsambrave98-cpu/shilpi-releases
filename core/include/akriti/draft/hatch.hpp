// Akriti drafting: hatch patterns and finding the area around a point.
#pragma once

#include <akriti/draft/db.hpp>

#include <functional>
#include <optional>

namespace ak::draft {

struct HatchPattern { std::string name, description; std::vector<HatchLine> lines; };

const std::vector<HatchPattern>& hatchPatterns();
const HatchPattern* hatchPattern(const std::string& name);
std::string hatchPatternList();
// Patterns are defined in inches, as is usual; metric drawings use them 25.4 times larger.
// Writes the pattern's own lines into the hatch, scaled and turned.
// `origin` is where the pattern starts from.
void setPattern(Entity& hatch, const std::string& name, double scale, double angle, bool metric, P2 origin = {});

// Everything about a hatch but its area, as the commands and the hatch window hold it.
struct HatchLook {
  std::string kind = "pattern";                      // pattern, lines (evenly spaced ones), solid, gradient
  std::string pattern = "ANSI31";
  double scale = 1, angle = 0;
  double spacing = 100;                              // lines: how far apart
  bool crossed = false;                              // lines: also square to them
  std::string origin;                                // "" = 0,0 of the drawing, "corner" and "middle" of the area, or "x,y"
  std::string gradient;                              // see Gradient
  std::optional<std::uint32_t> background;           // 0xRRGGBB behind the lines
  bool operator==(const HatchLook&) const = default;
};
// The look of a hatch, and a hatch given a look. A pattern Akriti does not know keeps its own lines.
HatchLook lookOf(const Entity& hatch, bool metric);
void dress(Entity& hatch, const HatchLook& look, bool metric);
// What the next hatch looks like, and the pattern scale that suits the drawing, which it has until one is typed.
class Session;
HatchLook hatchLook(const Session& s);
void rememberLook(Session& s, const HatchLook& look);
double hatchFit(const Session& s);
std::optional<std::uint32_t> background(const Entity& hatch);   // kept in Entity::own

using Loops = std::vector<std::vector<Vertex>>;
// Closed loops made by joining curves; outer ones first.
Loops loopsFrom(const std::vector<Entity>& curves);
enum class Islands { Ignore, Outer, Nested };        // filled over, left out, or left out with what lies in them filled again
struct AreaOptions {
  Islands islands = Islands::Outer;
  double gap = 0;                                    // openings up to this wide count as closed
  std::size_t maxObjects = 20000;
  std::vector<P2>* loose = nullptr;                  // when no area is found: ends near the click that touch nothing
};
// The area a click falls in: its outer loop and the islands inside it.
std::optional<Loops> boundaryAround(const Db& db, P2 p, const AreaOptions& o = {});
bool insideLoops(const Loops& loops, P2 p);          // counting islands out
// The objects those loops run along, looking only at `among` when given. Empty when some stretch belongs to none.
std::vector<Id> boundarySources(const Db& db, const Loops& loops, const std::vector<Id>* among = nullptr);
// The loops again after the objects around a hatch changed. `was` gives an object as it stood when the loops were right.
std::optional<Loops> refill(const Db& db, const Entity& hatch, const std::function<const Entity*(Id)>& was);
// Roughly how many lines the pattern needs.
double hatchLineCount(const Entity& hatch);
// The pattern's strokes inside the loops, as line pieces (a, b, a, b ...). Dots come out as zero-length pieces.
std::vector<P2> hatchStrokes(const Entity& hatch, std::size_t limit = 400000);

}  // namespace ak::draft
