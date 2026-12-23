// Cage editing: a simple control object (a lattice of points, a curve or a surface) carries
// other objects, its captives. When the control changes, the captives bend with it. Each
// captive keeps its shape from before, so nothing is lost however often the control moves.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <string>
#include <vector>

namespace ak::cage {

// A lattice object is made of straight edges between its points: all along x first, then y, then z.
Object lattice(const std::vector<Vec3>& points, const CageGrid& grid);
// Points spread evenly over a box: `x`, `y` and `z` are its full sides from `corner`.
Object boxed(const Vec3& corner, const Vec3& x, const Vec3& y, const Vec3& z, const CageGrid& grid);
// Its points, x fastest, then y, then z; read from the shape, so they follow any transform.
std::vector<Vec3> points(const Object& cage);
TopoDS_Shape movePoints(const Object& cage, const std::vector<int>& which, const Vec3& delta);

// Where the control carries a point: `was` and `now` are the control's shapes.
std::function<Vec3(const Vec3&)> warp(const TopoDS_Shape& was, const TopoDS_Shape& now, const CaptiveLink& link);
void capture(Document& doc, ObjectId captive, ObjectId control, bool local, double falloff);
void release(Document& doc, ObjectId captive);
// Called with every change: bends the captives of changed controls and lets go of captives
// that were reshaped by themselves. Returns what it changed.
std::set<ObjectId> follow(Document& doc, const std::set<ObjectId>& changed, const std::function<void(const std::string&)>& print);

}  // namespace ak::cage
