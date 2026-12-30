// Edges that are not drawn, as SketchUp's hidden and softened edges are not. Kept on the object
// by the names of the faces that meet there, so that they survive moving and most edits.
#pragma once
#include <akriti/document.hpp>
#include <akriti/tessellate.hpp>

#include <set>

class TopoDS_Shape;

namespace ak::edgelooks {

// Stops drawing an edge (its number in the object's shape, from 1). A softened edge also shades
// smoothly across. False when the object has no such edge.
bool hide(Object& object, int edge, bool soften);
// Draws every edge again. False when none was hidden.
bool showAll(Object& object);
// The numbers of the edges that are not drawn; with `softOnly`, of the softened ones.
std::set<int> hidden(const Object& object, bool softOnly = false);
// Takes them out of what is shown.
void apply(DisplayMesh& mesh, const Object& object);

}  // namespace ak::edgelooks
