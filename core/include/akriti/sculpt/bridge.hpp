// Between the document's meshes (ak::Mesh, doubles, quads) and the ones being sculpted (floats,
// triangles that remember which quad they were half of).
#pragma once

#include <akriti/mesh.hpp>
#include <akriti/sculpt/trimesh.hpp>

namespace ak::sculpt {

// Positions are kept relative to `origin`, so that floats hold them finely far from zero. Points of
// the mesh at the same place become one; `pointOf` says which for each mesh point.
TriMesh fromMesh(const Mesh& m, const Vec3& origin, std::vector<int>* pointOf = nullptr);
Mesh toMesh(const TriMesh& s, const Vec3& origin);
// The mesh it came from, with its points moved: faces, texture coordinates, colours and unwelded
// seams as they were. Only for work that added and removed no faces.
Mesh moved(const Mesh& original, const TriMesh& before, const std::vector<V3>& now, const std::vector<int>& pointOf, const Vec3& origin);

}  // namespace ak::sculpt
