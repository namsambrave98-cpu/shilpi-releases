// Akriti core: what clipping planes cut. For every object a plane passes through this
// gives the cut region (faces with holes) and its outline, and turns hatch patterns into
// lines inside a region for print.
#pragma once

#include <akriti/clipping.hpp>
#include <akriti/document.hpp>

#include <TopoDS_Shape.hxx>

#include <array>
#include <vector>

namespace ak::sections {

struct Cut {
  ObjectId object = kNoObject;
  ObjectId plane = kNoObject;
  int planeIndex = 0;          // in clip::active's order
  TopoDS_Shape region;         // faces; null when the object is open and its style does not fill it
  TopoDS_Shape outline;        // edges
  Plane frame;                 // axes for hatches: x runs level, the normal points at whoever looks at the cut
  bool back = false;           // where a depth ends: wireframes draw no hatch there
};

// The plane's own axes: fixed to the world, so hatches of neighbouring objects line up.
Plane frameOf(const clip::ClipPlane& p);
// Cut one shape. `fillOpen`: closed outlines of open surfaces are filled too.
void cut(const TopoDS_Shape& shape, const Plane& frame, bool fillOpen, TopoDS_Shape& region, TopoDS_Shape& outline);
// The part of a shape clipping planes leave.
TopoDS_Shape clipped(const TopoDS_Shape& s, const std::vector<clip::ClipPlane>& planes);
// Every cut to be seen from a view. Results are kept, so asking again every frame is cheap.
std::vector<Cut> cuts(const Document& doc, const ViewContext& view, std::size_t planes = clip::kMaxPlanes);

// Closed loops of a region in its frame (u, v), curves as fine polylines.
using Loop = std::vector<std::array<double, 2>>;
std::vector<Loop> loops(const TopoDS_Shape& region, const Plane& frame, double deflection);
// The pattern's lines inside loops (even-odd, so inner loops are holes). `scale` is loop
// units for one mm of pattern.
std::vector<std::array<double, 4>> hatchLines(const std::vector<Loop>& loops, const HatchPattern& pattern, double scale,
                                              double angleDeg);

}  // namespace ak::sections
