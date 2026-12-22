#include <akriti/clipping.hpp>

#include <BRep_Tool.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

namespace ak::clip {

bool isClippingPlane(const Object& o) { return o.userText.count(kKey) > 0; }

bool isEnabled(const Object& o) {
  auto it = o.userText.find(kKey);
  return it != o.userText.end() && it->second != "off";
}

ClipPlane planeOf(const Object& o) {
  ClipPlane c;
  c.id = o.id;
  // Corners in order round the wire; Newell's method gives the normal they turn about.
  std::vector<Vec3> pts;
  for (TopExp_Explorer w(o.shape, TopAbs_WIRE); w.More() && pts.empty(); w.Next())
    for (BRepTools_WireExplorer e(TopoDS::Wire(w.Current())); e.More(); e.Next()) {
      gp_Pnt p = BRep_Tool::Pnt(e.CurrentVertex());
      pts.push_back({p.X(), p.Y(), p.Z()});
    }
  Vec3 n{0, 0, 0}, sum{0, 0, 0};
  for (std::size_t i = 0; i < pts.size(); ++i) {
    const Vec3& a = pts[i];
    const Vec3& b = pts[(i + 1) % pts.size()];
    n.x += (a.y - b.y) * (a.z + b.z);
    n.y += (a.z - b.z) * (a.x + b.x);
    n.z += (a.x - b.x) * (a.y + b.y);
    sum = sum + a;
  }
  c.origin = pts.empty() ? Vec3{0, 0, 0} : sum * (1.0 / pts.size());
  c.normal = n.length() > 1e-12 ? n.normalized() : Vec3{0, 0, 1};
  return c;
}

std::vector<ClipPlane> active(const Document& doc, std::size_t limit, const ViewContext& view) {
  std::vector<ClipPlane> out;
  if (view.space() != 0) return out;
  if (view.detail)
    if (auto d = doc.get(view.detail); d && d->detail && d->detail->clipping) {
      for (auto id : *d->detail->clipping)
        if (auto o = doc.get(id); o && isClippingPlane(*o) && out.size() < limit) out.push_back(planeOf(*o));
      return out;
    }
  for (auto& [id, o] : doc.state().objects) {
    if (out.size() >= limit) break;
    if (isClippingPlane(*o) && isEnabled(*o) && doc.isVisible(*o, {})) out.push_back(planeOf(*o));
  }
  return out;
}

bool clipped(const std::vector<ClipPlane>& planes, const Vec3& p) {
  for (auto& c : planes)
    if ((p - c.origin).dot(c.normal) > 1e-9) return true;
  return false;
}

}  // namespace ak::clip
