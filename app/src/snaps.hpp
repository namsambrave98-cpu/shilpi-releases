// Object snaps: end, mid, centre, near, point, plus grid snap and ortho.
#pragma once

#include <akriti/document.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/render/viewport.hpp>

#include <optional>
#include <set>
#include <string>

namespace ak::app {

struct SnapSettings {
  bool end = true;
  bool mid = true;
  bool center = true;
  bool near = false;
  bool point = true;
  bool grid = false;
  bool ortho = false;   // F8: hold to multiples of orthoAngle from the last point
  double orthoAngle = 90;
  bool planar = false;  // stay level with the last point
  bool osnap = true;    // the Osnap button: all object snaps on or off (remembered between sessions)
  bool hideBehind = true;  // in shaded views, ignore snap points hidden behind surfaces
  double gridStep = 1.0;
  double radiusPx = 12;
  const std::set<ObjectId>* skip = nullptr;  // objects being dragged: not snapped to
};

struct SnapResult {
  Vec3 point;
  std::string kind;  // "End", "Mid", "Cen", "Near", "Point", "Grid", ""
  bool snapped = false;  // an object snap found it
  Vec3 at;               // where the marker goes (the snapped point, even when a lock holds the cursor elsewhere)
};

// Find the object snap under a cursor position in a viewport. Grid snap, ortho and the other
// drawing aids are applied afterwards (akriti/cursor.hpp).
SnapResult snap(const Document& doc, const render::SceneCache& cache, const render::Camera& cam, double px, double py,
                double w, double h, const SnapSettings& s);

// Where a view ray first meets one object's shaded faces, if it does.
std::optional<Vec3> hitObject(const render::SceneCache& cache, const render::Ray& ray, ObjectId id);

}  // namespace ak::app
