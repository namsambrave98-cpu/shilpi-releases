// Object snaps: end, mid, centre, near, point, plus grid snap and ortho.
#pragma once

#include <akriti/document.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/render/viewport.hpp>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak::app {

struct SnapSettings {
  bool end = true;
  bool mid = true;
  bool center = true;
  bool near = false;
  bool point = true;
  bool intersection = true;
  bool perpendicular = false;
  bool tangent = false;
  bool quadrant = false;
  bool knot = false;
  bool vertex = false;  // mesh vertices
  bool project = false; // snapped points go down onto the construction plane
  bool grid = false;
  bool ortho = false;   // F8: hold to multiples of orthoAngle from the last point
  double orthoAngle = 90;
  bool planar = false;  // stay level with the last point
  bool osnap = true;    // the Osnap button: all object snaps on or off (remembered between sessions)
  bool hideBehind = true;  // in shaded views, ignore snap points hidden behind surfaces
  bool meshes = true;      // meshes are snapped to
  bool subd = true;        // SubD objects are snapped to
  bool locked = true;      // locked objects are snapped to
  double gridStep = 1.0;
  double radiusPx = 12;
  std::optional<Vec3> level; // Planar: Project goes to the level through this point instead
  std::optional<Vec3> from;  // the last point: Perp and Tan are measured from it
  // More places the Point snap takes: shown control points, where blocks were inserted.
  const std::vector<std::pair<ObjectId, Vec3>>* extra = nullptr;
  const std::set<ObjectId>* skip = nullptr;  // objects being dragged: not snapped to
  const std::set<ObjectId>* only = nullptr;  // when given, nothing else is snapped to
  std::function<bool(const Object&)> wanted; // when given, only objects it takes are snapped to
  bool apparent = false;   // Int also where two lines cross on screen without meeting
  bool references = false; // a steel member's own points come first (the Structural screen)
};

struct SnapResult {
  Vec3 point;
  std::string kind;  // "End", "Mid", "Cen", "Near", "Point", "Grid", ""
  bool snapped = false;  // an object snap found it
  std::optional<Vec3> from3d;  // Project: the true point it was projected from
  Vec3 at;               // where the marker goes (the snapped point, even when a lock holds the cursor elsewhere)
  ObjectId object = kNoObject;  // what was snapped to
};

// The snaps by name, for the Osnap panel, one-shot snaps and the settings file.
struct SnapName {
  const char* name;   // as typed for a one-shot snap, and shown on the marker
  const char* label;  // on the panel
  bool SnapSettings::*flag;
  const char* tip;
};
const std::vector<SnapName>& snapNames();

// Find the object snap under a cursor position in a viewport. Grid snap, ortho and the other
// drawing aids are applied afterwards (akriti/cursor.hpp).
SnapResult snap(const Document& doc, const render::SceneCache& cache, const render::Camera& cam, double px, double py,
                double w, double h, const SnapSettings& s);

// Where a view ray first meets one object's shaded faces, if it does.
std::optional<Vec3> hitObject(const render::SceneCache& cache, const render::Ray& ray, ObjectId id);

}  // namespace ak::app
