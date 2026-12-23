// Geometry between openNURBS (Rhino's .3dm) and OpenCASCADE, both ways, without approximation
// wherever the two have the same kind of curve or surface. Internal to akriti_core; include
// opennurbs_public.h first.
#pragma once

#include <TopoDS_Shape.hxx>

#include <string>
#include <vector>

class ON_Brep;
class ON_Curve;
class ON_Geometry;
class ON_Mesh;
class ON_Surface;

namespace ak::io::on3 {

// Lines, arcs and circles stay lines, arcs and circles; everything else keeps its degree,
// control points, knots and weights. Polycurves become joined curves.
TopoDS_Shape curveToShape(const ON_Curve& c, double scale);
// Faces, edges, seams and poles are taken over one for one; nothing is sewn. `notes` counts
// things that could not be carried over exactly.
TopoDS_Shape brepToShape(const ON_Brep& b, double scale, double tol, int& notes);
TopoDS_Shape surfaceToShape(const ON_Surface& s, double scale, double tol, int& notes);

// One file object as a shape. The shape is null for kinds Akriti does not read; `error` says
// why when it should have been readable.
struct Converted {
  TopoDS_Shape shape;
  int notes = 0;
  std::string error;
};
struct Source {
  const ON_Geometry* geometry = nullptr;
  double scale = 1;  // from its units to mm
};
// Every object at once, on all processor cores. Same order as given.
std::vector<Converted> convertAll(const std::vector<Source>& objects, double tol);

TopoDS_Shape meshToShape(const ON_Mesh& m, double scale);
ON_Mesh* shapeToMesh(const TopoDS_Shape& s);
ON_Curve* shapeToCurve(const TopoDS_Shape& s);  // null when there is no curve in it
ON_Brep* shapeToBrep(const TopoDS_Shape& s, std::string& problem);

}  // namespace ak::io::on3
