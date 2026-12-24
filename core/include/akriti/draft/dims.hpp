// Akriti drafting: what dimensions and leaders look like. The lines, arrows and figures come from
// the 3D side's drafting::draw, so both screens show the same dimension; note.hpp has the settings.
//
// Points of a Dimension (Entity::v):
//   Linear, Aligned  [0] first origin  [1] second origin  [2] dimension line location  [3] text position, optional
//   Radius, Diameter [0] centre  [1] point on the curve  [2] end of the leader  [3] text position, optional
//   Angular          [0] vertex  [1] point on first leg  [2] point on second leg  [3] arc location  [4] text position, optional.
//                    Measures the side the arc is on, which may be more than half a turn
//   Jogged           [0] centre  [1] point on the curve  [2] text position  [3] centre shown instead  [4] where it kinks
//   Ordinate         [0] feature  [1] leader end  [2] origin (datum)  [3] text position, optional
//   ArcLength        [0] centre  [1] arc start  [2] arc end  [3] arc location  [4] text position, optional
// `rotation` is the direction of the dimension line of a Linear one, and of X for Ordinate.
// `fit` holds pairs of places between which its lines are left out (DIMBREAK).
#pragma once

#include <akriti/draft/db.hpp>

namespace ak::draft {

double measured(const Entity& dim);                              // length, or radians for Angular
std::string dimensionText(const Entity& dim, const Tables& t);   // with prefix, override and units
// Turns the legs of an angle between two lines round, so that it measures the corner its arc is in.
void faceLegs(Entity& dim);
std::vector<Entity> drawDimension(const Entity& dim, const Tables& t);
std::vector<Entity> drawLeader(const Entity& leader, const Tables& t);

}  // namespace ak::draft
