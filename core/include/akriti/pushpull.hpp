// The Push Pull mode's modelling: drawing that "sticks" (a line across a face splits it, a
// closed flat outline becomes a surface), pushing and pulling faces, offsetting a face's
// border and erasing edges. Everything stays ordinary geometry of the document; nothing
// here draws. Each call is one undo step.
#pragma once

#include <akriti/commands.hpp>
#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <TopoDS_Edge.hxx>

#include <optional>
#include <vector>

namespace ak::pp {

// ---- outlines, as the edges to draw ------------------------------------------------------
std::vector<TopoDS_Edge> lineEdges(const std::vector<Vec3>& points, bool closed = false);
// The rectangle with two opposite corners, its sides along the plane's axes.
std::vector<TopoDS_Edge> rectangleEdges(const Plane& plane, const Vec3& corner, const Vec3& opposite);
std::vector<TopoDS_Edge> circleEdges(const Vec3& centre, const Vec3& normal, double radius);
// A regular polygon; `corner` is its first corner.
std::vector<TopoDS_Edge> polygonEdges(const Vec3& centre, const Vec3& normal, const Vec3& corner, int sides);
// The arc from `start` to `end` that passes through `through`; a straight line when the three line up.
std::vector<TopoDS_Edge> arcEdges(const Vec3& start, const Vec3& end, const Vec3& through);

struct Drawn {
  std::vector<ObjectId> objects;  // made or changed
  int faces = 0;                  // faces that are new: regions closed or split off
};

// Draws the edges into the model. Coplanar faces they cross are split, outlines that close
// (with each other, with loose lines, or with the borders of faces) become surfaces, and
// what closes nothing stays as lines. `hint` is the plane being drawn on, if any; it
// matters only where the edges alone do not fix one (a single straight line).
Drawn draw(Document& doc, const std::vector<TopoDS_Edge>& edges, const std::optional<Plane>& hint = std::nullopt);

// The outward direction and a middle point of a flat face (a face reference, or a surface
// with one face). Nothing when it is not flat.
std::optional<Plane> facePlane(const Document& doc, ObjectId faceRef);

// Pushes (negative) or pulls a flat face by `distance` along its outward direction. A lone
// surface becomes a solid; a face of a solid adds to it or cuts into it, through to a hole.
// `keep` leaves the face's old outline as edges (SketchUp's Ctrl). Returns the object.
ObjectId pushPull(Document& doc, ObjectId faceRef, double distance, bool keep = false);

// Draws the face's border again `distance` inside it (negative: outside).
Drawn offsetFace(Document& doc, ObjectId faceRef, double distance);

// Erases an edge reference, a whole line, or a whole object. An edge between two faces in
// one plane joins them; any other edge takes its faces with it and leaves their other edges.
void erase(Document& doc, ObjectId ref);
// Takes the referred faces out of their shapes and leaves the rest. A shape left with no face
// keeps its edges as lines, unless one of those edges is in `refs` too.
void removeFaces(Document& doc, const std::vector<ObjectId>& refs);
// Copies the referred faces, moved by `by`, as shapes of their own; with no face among them, the
// referred edges as lines. Returns what was made.
std::vector<ObjectId> copyParts(Document& doc, const std::vector<ObjectId>& refs, const Vec3& by);

// Follow Me: the face swept along a line. The face's own surface goes when it stood alone.
ObjectId followMe(Document& doc, ObjectId faceRef, ObjectId path);
// Follow Me round a face: the profile is swept along the other face's border, mitred at the corners.
// Where both belong to one solid, a profile inside it is carved out and one outside it is added.
ObjectId followMeRound(Document& doc, ObjectId profileFace, ObjectId pathFace);

}  // namespace ak::pp
