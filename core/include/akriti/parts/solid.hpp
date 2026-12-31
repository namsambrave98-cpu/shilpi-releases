// The thin layer to the geometry kernel: exact solids made from a part's numbers, for
// editing, drawing and export. Nothing above this header needs the kernel to describe a part.
#pragma once

#include <akriti/parts/part.hpp>

#include <TopoDS_Shape.hxx>

namespace ak::parts {

// The exact solid in part coordinates, with root and toe radii, true round holes and every
// cut. Null when the numbers make nothing. Kept and shared between equal parts.
TopoDS_Shape exactSolid(const Part& p);
TopoDS_Shape placed(const TopoDS_Shape& shape, const Frame& f);  // the same geometry, moved there
double exactVolume(const Part& p);                               // mm3
void forgetSolids();                                             // drops what is kept

}  // namespace ak::parts
