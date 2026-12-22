// Clipping planes: rectangle objects marked as clipping planes hide everything on the
// side their normal points to, in every view, while they are enabled.
#pragma once

#include <akriti/document.hpp>

#include <vector>

namespace ak::clip {

constexpr const char* kKey = "ClippingPlane";  // user text on the rectangle: "on" or "off"

struct ClipPlane {
  ObjectId id = kNoObject;
  Vec3 origin, normal;  // points with (p - origin) . normal > 0 are cut away
};

bool isClippingPlane(const Object& o);
bool isEnabled(const Object& o);
// The plane of a clipping-plane object: its centre and the normal its corners turn about.
ClipPlane planeOf(const Object& o);
// Every enabled, visible clipping plane in the document (at most `limit`), or those that cut
// a detail when `view` is one. A layout's page itself is never cut.
std::vector<ClipPlane> active(const Document& doc, std::size_t limit = 4, const ViewContext& view = {});
// Is a point clipped away by any of these planes?
bool clipped(const std::vector<ClipPlane>& planes, const Vec3& p);

}  // namespace ak::clip
