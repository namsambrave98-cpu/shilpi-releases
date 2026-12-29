// Akriti core: turns B-rep shapes into triangles and polylines for display,
// picking and object snaps. Coordinates are stored relative to `origin`
// (the centre of the shape's box) so they stay precise as 32-bit floats.
#pragma once

#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <cstdint>
#include <string>
#include <vector>

namespace ak {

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

  // Exact-ish data for snapping, in model mm.
  std::vector<std::vector<Vec3>> edgePolylines;
  std::vector<Vec3> vertices;                // topological vertices
  std::vector<Vec3> edgeMidpoints;
  std::vector<Vec3> meshVertices;            // of a polygon mesh
  std::vector<Vec3> arcCenters;              // centres of circular edges

  std::size_t triangleCount() const { return indices.size() / 3; }
};

struct TessellationOptions {
  double linearDeflection = -1.0;  // mm; negative = automatic from size
  double angularDeflectionDeg = 15.0;
  double relativeQuality = 0.002;  // automatic deflection as a share of the box diagonal
  int isocurves = 0;               // lines along faces, added to the edge lines with segmentEdge 0
};

// How finely curved surfaces are drawn: "Jagged", "Normal" (also ""), "Smooth", or "Custom <degrees> <distance>"
// with the largest turn between two triangles and the farthest they may lie from the surface (0 = by size).
// `base` keeps what else it holds. Triangles already in a shape are kept when fine enough, so for a
// rougher setting throw them away first (BRepTools::Clean).
TessellationOptions displayQuality(const std::string& setting, TessellationOptions base = {});

DisplayMesh together(const std::vector<DisplayMesh>& parts);  // as one; faces and edges are numbered on
DisplayMesh tessellate(const TopoDS_Shape& shape, const TessellationOptions& opt = {});
// Only the triangles of the faces, kept in the shape, so that tessellate() finds them ready.
void meshForDisplay(const TopoDS_Shape& shape, const TessellationOptions& opt = {});

}  // namespace ak
