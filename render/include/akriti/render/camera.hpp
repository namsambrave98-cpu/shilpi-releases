// Akriti render: viewport cameras (Top, Front, Right, Perspective ...).
// All camera maths is in doubles; matrices handed to the GPU are relative to
// the camera target, so far-from-origin models stay sharp.
#pragma once

#include <akriti/types.hpp>

#include <array>
#include <optional>
#include <string>

namespace ak::render {

enum class ViewKind { Top, Bottom, Front, Back, Right, Left, Perspective };
const char* viewName(ViewKind v);
ViewKind viewFromName(const std::string& name);

using Mat4 = std::array<float, 16>;  // column-major, as WGSL expects

struct Ray {
  Vec3 origin;
  Vec3 dir;
};

struct Camera {
  ViewKind kind = ViewKind::Perspective;
  Vec3 target{0, 0, 0};
  double distance = 1000;   // eye to target, mm
  double yawDeg = -60;      // perspective orbit angles
  double pitchDeg = 30;
  double fovYDeg = 35;
  static inline double extentsBorder = 1.1;  // Zoom Extents: times the model's size
  double orthoHeight = 500; // mm of model visible top to bottom in parallel views
  double sceneRadius = 1000;
  double rollDeg = 0;       // the picture turned about the line of sight (RotateView in a detail)
  bool parallel = false;    // a freely turned view drawn without perspective (isometric and the like)

  bool perspective() const { return kind == ViewKind::Perspective && !parallel; }
  // Switch a turned view between perspective and parallel, keeping its size on screen.
  void setParallel(bool on);
  Vec3 forward() const;  // from eye towards target
  Vec3 up() const;
  Vec3 right() const;
  Vec3 eye() const;
  // A construction plane set by the user (CPlane commands); empty = follow the view.
  std::optional<Plane> customCPlane;
  // The active construction plane: the custom one, or the one that matches the
  // view (Top -> world XY, Front -> XZ ...).
  Plane cplane() const;

  // View-projection relative to `target` (positions must be sent as p - target).
  Mat4 viewProjection(double aspect) const;
  // Draw only a part of the picture, as fractions of its width and height from the top left:
  // a detail zoomed far in is drawn at full sharpness without a huge texture.
  struct Crop {
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
  };
  std::optional<Crop> crop;
  // Pixel (0..w, 0..h, y down) to a ray in model space. With a crop, w x h is the part drawn.
  Ray rayAt(double px, double py, double w, double h) const;
  // Model mm per screen pixel at the target, for pick tolerances and snap radii.
  double mmPerPixel(double h) const;
  // Project a model point to pixels; returns false if behind the eye.
  bool project(const Vec3& p, double w, double h, double& px, double& py) const;

  void orbit(double dxPixels, double dyPixels);
  void pan(double dxPixels, double dyPixels, double h);
  void zoom(double factor);  // < 1 zooms in
  void zoomAt(double factor, double px, double py, double w, double h);
  void zoomExtents(const BBox& box, double aspect);
  void setView(ViewKind k);

 private:
  void uncrop(double& w, double& h, double& x0, double& y0) const;
  Vec3 plainUp() const;
  Mat4 wholeProjection(double aspect) const;
};

// Where a ray meets a plane; false if parallel.
bool intersect(const Ray& r, const Plane& p, Vec3& hit);

}  // namespace ak::render
