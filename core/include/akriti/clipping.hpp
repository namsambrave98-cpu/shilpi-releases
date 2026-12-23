// Clipping planes: rectangle objects marked as clipping planes hide everything on the
// side their normal points to, in the views they cut, while they are enabled. A plane may
// cut only chosen objects and layers, and may leave only a slice of some depth behind it.
#pragma once

#include <akriti/document.hpp>

#include <vector>

namespace ak::clip {

constexpr const char* kKey = "ClippingPlane";  // user text on the rectangle: "on" or "off"
constexpr std::size_t kMaxPlanes = 8;          // at once in one view; a plane with a depth counts twice

struct ClipPlane {
  ObjectId id = kNoObject;
  Vec3 origin, normal;     // points with (p - origin) . normal > 0 are cut away
  bool back = false;       // the end of a depth, not the plane itself
  ClipOptions options;     // which objects it cuts
};

bool isClippingPlane(const Object& o);
bool isEnabled(const Object& o);
// Its corners, in the order they turn about the hidden side.
std::vector<Vec3> corners(const Object& o);
// The plane of a clipping-plane object: its centre and the normal its corners turn about.
ClipPlane planeOf(const Object& o);
// Does this clipping-plane object cut a view? A model view with no pane given asks: any of them.
bool cutsView(const Document& doc, const Object& plane, const ViewContext& view);
// Change the views a plane cuts, in the open transaction or as an undo step.
void setCutsView(Document& doc, ObjectId plane, const ViewContext& view, bool on);
// Does the plane cut this object?
bool cuts(const ClipPlane& p, const Object& o);
// Every visible clipping plane that cuts a view. A layout's page itself is never cut.
std::vector<ClipPlane> active(const Document& doc, std::size_t limit = kMaxPlanes, const ViewContext& view = {});
// Is a point clipped away by any of these planes?
bool clipped(const std::vector<ClipPlane>& planes, const Vec3& p);
// The planes of a list that cut one object.
std::vector<ClipPlane> onlyFor(const std::vector<ClipPlane>& planes, const Object& o);

}  // namespace ak::clip
