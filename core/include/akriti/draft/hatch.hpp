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
void setPattern(Entity& hatch, const std::string& name, double scale, double angle, bool metric);

using Loops = std::vector<std::vector<Vertex>>;
// Closed loops made by joining curves; outer ones first.
Loops loopsFrom(const std::vector<Entity>& curves);
// The area a click falls in: its outer loop and the islands inside it.
std::optional<Loops> boundaryAround(const Db& db, P2 p, std::size_t maxObjects = 20000);
// The objects those loops run along, looking only at `among` when given. Empty when some stretch belongs to none.
std::vector<Id> boundarySources(const Db& db, const Loops& loops, const std::vector<Id>* among = nullptr);
// The loops again after the objects around a hatch changed. `was` gives an object as it stood when the loops were right.
std::optional<Loops> refill(const Db& db, const Entity& hatch, const std::function<const Entity*(Id)>& was);
// Roughly how many lines the pattern needs.
double hatchLineCount(const Entity& hatch);
// The pattern's strokes inside the loops, as line pieces (a, b, a, b ...). Dots come out as zero-length pieces.
std::vector<P2> hatchStrokes(const Entity& hatch, std::size_t limit = 400000);

}  // namespace ak::draft
