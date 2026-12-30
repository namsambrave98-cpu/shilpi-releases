// Between the document's meshes (ak::Mesh, doubles, quads) and the ones being sculpted (floats,
// triangles that remember which quad they were half of).
#pragma once

#include <akriti/mesh.hpp>
#include <akriti/sculpt/trimesh.hpp>

#include <map>
#include <string>

namespace ak::sculpt {

// Positions are kept relative to `origin`, so that floats hold them finely far from zero. Points of
// the mesh at the same place become one; `pointOf` says which for each mesh point, and
// `faceOf` which face of the mesh each triangle is of.
TriMesh fromMesh(const Mesh& m, const Vec3& origin, std::vector<int>* pointOf = nullptr, std::vector<int>* faceOf = nullptr);
// `triOf`: a triangle of `s` for each face made.
Mesh toMesh(const TriMesh& s, const Vec3& origin, std::vector<int>* triOf = nullptr);
// The mesh it came from, with its points moved: faces, texture coordinates, colours and unwelded
// seams as they were. Only for work that added and removed no faces.
Mesh moved(const Mesh& original, const TriMesh& before, const std::vector<V3>& now, const std::vector<int>& pointOf, const Vec3& origin);

// Polygroups as a text to keep with an object (its user text under kGroupsKey): the group of each face of
// `m`, and the names. It is for that mesh only: with other faces reading it gives nothing. Empty when all
// faces are in none, or when they are so finely mixed that the text would be past kMostGroupsText.
inline constexpr std::size_t kMostGroupsText = std::size_t(8) << 20;
inline constexpr const char* kGroupsKey = "SculptGroups";
std::string writeGroups(const Mesh& m, const std::vector<std::uint16_t>& ofFace, const std::map<int, std::string>& names);
bool readGroups(const std::string& text, const Mesh& m, std::vector<std::uint16_t>& ofFace, std::map<int, std::string>& names);
// toMesh, with the text for its polygroups.
Mesh toMesh(const TriMesh& s, const Vec3& origin, const std::map<int, std::string>& names, std::string& groups);

}  // namespace ak::sculpt
