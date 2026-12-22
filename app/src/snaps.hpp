// Object snaps: end, mid, centre, near, point, plus grid snap and ortho.
#pragma once

#include <akriti/document.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/render/viewport.hpp>

#include <optional>
#include <string>

namespace ak::app {

struct SnapSettings {
  bool end = true;
  bool mid = true;
  bool center = true;
  bool near = false;
  bool point = true;
  bool grid = false;
  bool ortho = false;   // F8: lock to the construction plane axes from the last point
  bool osnap = true;    // the Osnap button: all object snaps on or off (remembered between sessions)
  bool enabled = true;  // Alt held: object snaps off for now
  bool hideBehind = true;  // in shaded views, ignore snap points hidden behind surfaces
  double gridStep = 1.0;
  double radiusPx = 12;
};

struct SnapResult {
  Vec3 point;
  std::string kind;  // "End", "Mid", "Cen", "Near", "Point", "Grid", ""
  bool snapped = false;
};

// Find the snapped model point for a cursor position in a viewport.
SnapResult snap(const Document& doc, const render::SceneCache& cache, const render::Camera& cam, double px, double py,
                double w, double h, const SnapSettings& s, const std::optional<Vec3>& lastPoint);

// Where a view ray first meets one object's shaded faces, if it does.
std::optional<Vec3> hitObject(const render::SceneCache& cache, const render::Ray& ray, ObjectId id);

}  // namespace ak::app
