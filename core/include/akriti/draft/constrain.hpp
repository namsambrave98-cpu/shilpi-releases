// Constraints: rules that lines, circles and other objects keep while the drawing changes, and sizes with names.
// The solver is Akriti's own: it looks for the smallest change that makes every rule true again.
#pragma once

#include "db.hpp"

#include <functional>

namespace ak::draft {

// Which place of an object a rule is about: a point >= 0, the whole curve, or one side of a polyline.
constexpr int kWhole = -1;
constexpr int sideOf(int segment) { return -2 - segment; }
// Points: line 0 start 1 end 2 middle; polyline its corners; circle, ellipse 0 centre; arc 0 centre 1 start 2 end;
// spline 0 start 1 end; texts, blocks and points 0 where they lie.
std::optional<P2> placeOf(const Entity& e, int part);
int pointsOf(const Entity& e);                           // how many of them
int nearestPoint(const Entity& e, P2 p);                 // -1 when it has none
std::optional<std::pair<P2, P2>> sideAt(const Entity& e, int part);   // the straight piece it means
int nearestSide(const Entity& e, P2 p);                  // kWhole for a line; the side of a polyline; kWhole otherwise

struct ConstraintKind { const char* name; const char* key; const char* about; int refs; bool size; };
const std::vector<ConstraintKind>& constraintKinds();    // geometric first, then sizes

// How far off a rule is, in drawing units or radians. Empty when it no longer makes sense.
std::vector<double> offBy(const Constraint& c, const std::function<const Entity*(Id)>& get, const Constraint* sides = nullptr);
double sizeNow(const Constraint& c, const std::function<const Entity*(Id)>& get);   // what a size measures, degrees for angles

// Work out every named size. False when one does not: `why` says which.
bool workOutSizes(Tables& t, std::string& why);
std::string freeName(const Tables& t, const std::string& stem);

// The changed objects that make all rules true that `changed` takes part in, directly or through others.
// `hold` moves only when nothing else helps; `was` tells how those looked before, so that a corner just dragged stays
// where it was put. Nothing when it cannot be done.
struct Solved { std::vector<std::pair<Id, Entity>> moved; bool ok = false; };
Solved solve(const std::vector<Constraint>& all, const std::function<const Entity*(Id)>& get, const std::vector<Id>& changed, const std::vector<Id>& hold,
             const std::function<const Entity*(Id)>& was = {});

// Add a rule, or give named sizes another worth, and change the drawing to suit. Empty when it worked, or why it did not.
std::string addRule(MemDb& db, Constraint c, bool holdFirst = true);
std::string setSizes(MemDb& db, Tables t);               // `t` with new worths, names or parameters

std::vector<Entity> sizeShape(const Constraint& c, const MemDb& db, double textHeight);   // how a size is shown
std::string sizeText(const Constraint& c, const Tables& t);

}  // namespace ak::draft
