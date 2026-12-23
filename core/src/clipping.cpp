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

std::vector<Vec3> corners(const Object& o) {
  std::vector<Vec3> pts;
  for (TopExp_Explorer w(o.shape, TopAbs_WIRE); w.More() && pts.empty(); w.Next())
    for (BRepTools_WireExplorer e(TopoDS::Wire(w.Current())); e.More(); e.Next()) {
      gp_Pnt p = BRep_Tool::Pnt(e.CurrentVertex());
      pts.push_back({p.X(), p.Y(), p.Z()});
    }
  return pts;
}

ClipPlane planeOf(const Object& o) {
  ClipPlane c;
  c.id = o.id;
  // Newell's method gives the normal the corners turn about.
  const std::vector<Vec3> pts = corners(o);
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
  if (o.clip) c.options = *o.clip;
  c.normal = n.length() > 1e-12 ? n.normalized() : Vec3{0, 0, 1};
  return c;
}

bool cutsView(const Document& doc, const Object& o, const ViewContext& view) {
  if (view.space() != 0) return false;
  if (view.detail)
    if (auto d = doc.get(view.detail); d && d->detail && d->detail->clipping) return d->detail->clipping->count(o.id) > 0;
  if (!isEnabled(o)) return false;
  if (!o.clip || !o.clip->panes) return true;
  if (view.detail) return false;
  return view.pane < 0 ? !o.clip->panes->empty() : o.clip->panes->count(view.pane) > 0;
}

void setCutsView(Document& doc, ObjectId plane, const ViewContext& view, bool on) {
  auto o = doc.get(plane);
  if (!o || !isClippingPlane(*o)) return;
  Transaction tx(doc, on ? "Clip view" : "Do not clip view");
  if (view.detail) {
    auto d = doc.get(view.detail);
    if (!d || !d->detail) return;
    Object c = *d;
    if (!c.detail->clipping) {
      // From now on the detail has its own list, starting from what cuts it.
      c.detail->clipping.emplace();
      for (auto& [id, x] : doc.state().objects)
        if (isClippingPlane(*x) && cutsView(doc, *x, view)) c.detail->clipping->insert(id);
    }
    if (on) c.detail->clipping->insert(plane);
    else c.detail->clipping->erase(plane);
    doc.replace(c.id, c);
  } else {
    // A plane that cut every view keeps cutting the details once it is taken out of a model view.
    if (o->clip ? !o->clip->panes : true) {
      std::vector<ObjectId> follow;
      for (auto& [id, x] : doc.state().objects)
        if (x->detail && !x->detail->clipping && isEnabled(*o)) follow.push_back(id);
      for (auto id : follow) setCutsView(doc, plane, {doc.get(id)->space, id}, true);
      o = doc.get(plane);
    }
    Object c = *o;
    if (!c.clip) c.clip.emplace();
    if (!c.clip->panes) c.clip->panes = isEnabled(*o) ? std::set<int>{0, 1, 2, 3} : std::set<int>{};
    if (!isEnabled(*o)) c.clip->panes->clear(), c.userText[kKey] = "on";
    if (on) c.clip->panes->insert(view.pane);
    else c.clip->panes->erase(view.pane);
    doc.replace(c.id, c);
  }

}

bool cuts(const ClipPlane& p, const Object& o) {
  if (p.options.cuts == ClipOptions::Cuts::All) return true;
  const bool listed = p.options.objects.count(o.id) || p.options.layers.count(o.layer);
  return listed == (p.options.cuts == ClipOptions::Cuts::Include);
}

std::vector<ClipPlane> active(const Document& doc, std::size_t limit, const ViewContext& view) {
  std::vector<ClipPlane> out;
  if (view.space() != 0) return out;
  for (auto& [id, o] : doc.state().objects) {
    if (!isClippingPlane(*o) || !cutsView(doc, *o, view)) continue;
    if (!view.detail && !doc.isVisible(*o, {})) continue;
    ClipPlane p = planeOf(*o);
    const bool deep = p.options.deep;
    if (out.size() + (deep ? 2 : 1) > limit) break;
    out.push_back(p);
    if (deep) {
      p.back = true;
      p.origin = p.origin - p.normal * std::max(0.0, p.options.depth);
      p.normal = p.normal * -1.0;
      out.push_back(p);
    }
  }
  return out;
}

std::vector<ClipPlane> onlyFor(const std::vector<ClipPlane>& planes, const Object& o) {
  std::vector<ClipPlane> out;
  for (auto& p : planes)
    if (cuts(p, o)) out.push_back(p);
  return out;
}

bool clipped(const std::vector<ClipPlane>& planes, const Vec3& p) {
  for (auto& c : planes)
    if ((p - c.origin).dot(c.normal) > 1e-9) return true;
  return false;
}

}  // namespace ak::clip
