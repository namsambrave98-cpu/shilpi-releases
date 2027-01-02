// Akriti core: turns B-rep shapes into triangles and polylines for display,
// picking and object snaps. Coordinates are stored relative to `origin`
// (the centre of the shape's box) so they stay precise as 32-bit floats.
#pragma once

#include <akriti/shape.hpp>
#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

class gp_Trsf;

#include <cstdint>
#include <string>
#include <vector>

namespace ak {

// What an edge line is to the faces round it, which a view can show each in its own way.
enum class LineKind : std::uint8_t {
  Sharp,        // two faces meet at an angle
  Smooth,       // two faces run on into each other
  Seam,         // where a closed face meets itself
  Naked,        // the edge of one face only: open
  NonManifold,  // more than two faces
  Wire,         // between the faces of a polygon mesh that is smooth there
  Curve,        // no face at all
  Isocurve,     // along a face
};

struct DisplayMesh {
  Vec3 origin;                         // local origin in model mm (double)
  BBox box;                            // in model mm
  std::vector<float> positions;        // xyz, relative to origin
  std::vector<float> normals;          // xyz
  std::vector<std::uint32_t> indices;  // triangles
  std::vector<std::uint32_t> triangleFace;  // face index (1-based, TopExp order) per triangle

  // Edges as line strips flattened to a line list for the GPU.
  std::vector<float> edgePoints;             // xyz pairs, relative to origin
  std::vector<std::uint32_t> segmentEdge;    // edge index (1-based) per segment
  std::vector<LineKind> edgeKind;            // of each edge, by its index less one
  std::size_t wiresFrom = std::size_t(-1);   // from this segment on there are only mesh wires; set in fine meshes

  // Exact-ish data for snapping, in model mm.
  std::vector<std::vector<Vec3>> edgePolylines;
  std::vector<Vec3> vertices;                // topological vertices
  std::vector<Vec3> edgeMidpoints;
  std::vector<Vec3> meshVertices;            // of a polygon mesh
  std::vector<Vec3> arcCenters;              // centres of circular edges

  void dropFaces();                          // the triangles only: the shape has them too, and addFaces() puts them back
  std::size_t bytes() const;                 // of memory it takes
  std::size_t triangleCount() const { return indices.size() / 3; }
  LineKind kindOf(std::uint32_t edge) const { return !edge ? LineKind::Isocurve : edge <= edgeKind.size() ? edgeKind[edge - 1] : LineKind::Sharp; }
};

struct TessellationOptions {
  double linearDeflection = -1.0;  // mm; negative = automatic from size
  double angularDeflectionDeg = 15.0;
  double relativeQuality = 0.002;  // automatic deflection as a share of the box diagonal
  int isocurves = 0;               // lines along faces, added to the edge lines with segmentEdge 0
  // For Rendered views: normals of the surface itself instead of its triangles', the same on both sides of an edge
  // where faces run on into each other; edge lines right on the triangles; polygon meshes shaded smoothly but for
  // edges sharper than `creaseDeg`.
  bool fine = false;
  double creaseDeg = 30;
};

// How finely curved surfaces are drawn: "Jagged", "Normal" (also ""), "Smooth", or "Custom <degrees> <distance>"
// with the largest turn between two triangles and the farthest they may lie from the surface (0 = by size).
// `base` keeps what else it holds. Triangles already in a shape are kept when fine enough, so for a
// rougher setting throw them away first (BRepTools::Clean).
TessellationOptions displayQuality(const std::string& setting, TessellationOptions base = {});

DisplayMesh together(const std::vector<DisplayMesh>& parts);  // as one; faces and edges are numbered on
DisplayMesh tessellate(const TopoDS_Shape& shape, const TessellationOptions& opt = {});
DisplayMesh tessellate(const Shape& shape, const TessellationOptions& opt = {});  // straight from the numbers when it is kept so
// The triangles of a shape once more for a mesh that dropped them, with the quality it was made with. They are read
// from the shape, which keeps them; only when it does not have that many `triangles` (any more) are they made again.
void addFaces(DisplayMesh& mesh, const TopoDS_Shape& shape, const TessellationOptions& opt = {}, std::size_t triangles = 0);
void addFaces(DisplayMesh& mesh, const Shape& shape, const TessellationOptions& opt = {}, std::size_t triangles = 0);
// The same at another place, for objects that share a shape: moved and turned, not scaled.
DisplayMesh moved(const DisplayMesh& mesh, const gp_Trsf& at);
// Would a fine mesh of it look any different? Not when there is nothing but flat faces and straight edges.
bool isRound(const TopoDS_Shape& shape);
bool isRound(const Shape& shape);
// A shape of very many free-form faces is drawn with finer triangles than usual. Triangles already on it are kept
// by the mesher however coarse their turns are, so whoever brings coarser ones (an older file, a print) asks this.
bool shadedFinerThanUsual(const TopoDS_Shape& shape);
// Only the triangles of the faces, kept in the shape, so that tessellate() finds them ready.
void meshForDisplay(const TopoDS_Shape& shape, const TessellationOptions& opt = {});
void meshForDisplay(const Shape& shape, const TessellationOptions& opt = {});

}  // namespace ak
