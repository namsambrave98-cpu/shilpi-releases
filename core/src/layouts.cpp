// Pages and details: making, copying and changing them. What they print is in layout_print.cpp.
#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>

#include <BRepBuilderAPI_MakePolygon.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace ak::layouts {

namespace {
constexpr double kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180; }

Vec3 plainDir(const DetailView& d) {
  if (d.kind == "Top") return {0, 0, -1};
  if (d.kind == "Bottom") return {0, 0, 1};
  if (d.kind == "Front") return {0, 1, 0};
  if (d.kind == "Back") return {0, -1, 0};
  if (d.kind == "Right") return {-1, 0, 0};
  if (d.kind == "Left") return {1, 0, 0};
  double cp = std::cos(rad(d.pitch)), sp = std::sin(rad(d.pitch));
  return Vec3{-cp * std::cos(rad(d.yaw)), -cp * std::sin(rad(d.yaw)), -sp}.normalized();
}
Vec3 plainUp(const std::string& kind, const Vec3& f) {
  if (kind == "Top") return {0, 1, 0};
  if (kind == "Bottom") return {0, -1, 0};
  if (kind != "Perspective") return {0, 0, 1};
  Vec3 r = f.cross({0, 0, 1});
  if (r.length() < 1e-9) r = {1, 0, 0};
  return r.normalized().cross(f).normalized();
}
}  // namespace

// ---- pages ----------------------------------------------------------------------------------------

const std::vector<PageSize>& pageSizes() {
  static const std::vector<PageSize> v = {
      {"A4", 210, 297},     {"A3", 297, 420},     {"A2", 420, 594},      {"A1", 594, 841},      {"A0", 841, 1189},
      {"A5", 148, 210},     {"B3", 353, 500},     {"B2", 500, 707},      {"B1", 707, 1000},     {"Letter", 215.9, 279.4},
      {"Legal", 215.9, 355.6}, {"Tabloid", 279.4, 431.8}, {"ANSI C", 431.8, 558.8}, {"ANSI D", 558.8, 863.6}, {"ANSI E", 863.6, 1117.6},
      {"Arch A", 228.6, 304.8}, {"Arch B", 304.8, 457.2}, {"Arch C", 457.2, 609.6}, {"Arch D", 609.6, 914.4}, {"Arch E", 914.4, 1219.2}};
  return v;
}

std::string pageSizeName(double w, double h) {
  double a = std::min(w, h), b = std::max(w, h);
  for (auto& s : pageSizes())
    if (std::abs(s.width - a) < 0.3 && std::abs(s.height - b) < 0.3) return s.name;
  return "";
}

std::string freeName(const Document& doc, const std::string& base) {
  auto used = [&](const std::string& n) {
    for (auto& l : doc.state().layouts)
      if (l.name == n) return true;
    return false;
  };
  if (!base.empty() && !used(base)) return base;
  std::string stem = base.empty() ? "Page" : base;
  for (int i = base.empty() ? int(doc.state().layouts.size()) + 1 : 2;; ++i)
    if (std::string n = stem + " " + std::to_string(i); !used(n)) return n;
}

const Layout* byName(const Document& doc, const std::string& name) {
  for (auto& l : doc.state().layouts)
    if (l.name == name) return &l;
  char* end = nullptr;
  long n = std::strtol(name.c_str(), &end, 10);
  if (!name.empty() && !*end && n >= 1 && n <= long(doc.state().layouts.size())) return &doc.state().layouts[std::size_t(n - 1)];
  return nullptr;
}

LayoutId create(Document& doc, const NewLayout& w) {
  if (!(w.width >= 10 && w.height >= 10 && w.width <= 20000 && w.height <= 20000))
    throw GeometryError("a page must be between 10 mm and 20 m on each side");
  if (!w.name.empty() && freeName(doc, w.name) != w.name) throw GeometryError("there is already a layout called " + w.name);
  LayoutId id = 1;
  Transaction tx(doc, "New layout");
  doc.editState("New layout", [&](Document::State& s) {
    for (auto& l : s.layouts) id = std::max(id, l.id + 1);
    // Undo can leave objects of a deleted page only in older states, never in this one.
    Layout l;
    l.id = id;
    l.name = w.name.empty() ? freeName(doc) : w.name;
    l.width = w.width, l.height = w.height;
    s.layouts.push_back(l);
  });
  const double m = std::clamp(std::min(w.width, w.height) * 0.035, 5.0, 20.0), g = m / 2;
  const double x0 = m, x1 = w.width - m, y0 = m, y1 = w.height - m, xm = w.width / 2, ym = w.height / 2;
  auto put = [&](double ax, double ay, double bx, double by, const char* kind) { return addDetail(doc, id, {ax, ay, bx, by}, kind); };
  std::vector<ObjectId> made;
  switch (std::clamp(w.details, 0, 4)) {
    case 1: put(x0, y0, x1, y1, "Top"); break;
    case 2:
      made.push_back(put(x0, y0, xm - g / 2, y1, "Top"));
      put(xm + g / 2, y0, x1, y1, "Perspective");
      break;
    case 3:
      made.push_back(put(x0, ym + g / 2, xm - g / 2, y1, "Top"));
      made.push_back(put(x0, y0, xm - g / 2, ym - g / 2, "Front"));
      put(xm + g / 2, y0, x1, y1, "Perspective");
      break;
    case 4: {
      // Third angle: the top view above the front view, the right view beside it. First angle: below and
      // the left view beside it.
      const char* over = w.thirdAngle ? "Top" : "Front";
      const char* under = w.thirdAngle ? "Front" : "Top";
      made.push_back(put(x0, ym + g / 2, xm - g / 2, y1, over));
      made.push_back(put(x0, y0, xm - g / 2, ym - g / 2, under));
      if (w.thirdAngle) {
        made.push_back(put(xm + g / 2, y0, x1, ym - g / 2, "Right"));
        put(xm + g / 2, ym + g / 2, x1, y1, "Perspective");
      } else {
        made.push_back(put(xm + g / 2, ym + g / 2, x1, y1, "Left"));
        put(xm + g / 2, y0, x1, ym - g / 2, "Perspective");
      }
      break;
    }
    default: break;
  }
  // Views of one drawing share a scale, the smallest that all of them need.
  double scale = 0;
  for (auto d : made) scale = std::max(scale, doc.get(d)->detail->scale);
  for (auto d : made) editDetail(doc, d, "New layout", [&](DetailView& v) { v.scale = scale; });
  return id;
}

LayoutId copy(Document& doc, LayoutId id, const std::string& name) {
  const Layout* src = doc.layout(id);
  if (!src) throw GeometryError("there is no such layout");
  Transaction tx(doc, "Copy layout");
  Layout l = *src;
  LayoutId nid = 1;
  l.name = freeName(doc, name.empty() ? src->name + " - Copy" : name);
  doc.editState("Copy layout", [&](Document::State& s) {
    for (auto& x : s.layouts) nid = std::max(nid, x.id + 1);
    l.id = nid;
    auto at = std::find_if(s.layouts.begin(), s.layouts.end(), [&](const Layout& x) { return x.id == id; });
    s.layouts.insert(at == s.layouts.end() ? at : at + 1, l);
  });
  for (auto& o : objectsOn(doc, id)) {
    Object n = *o;
    n.id = kNoObject;
    n.space = nid;
    doc.add(n);
  }
  return nid;
}

void remove(Document& doc, LayoutId id) {
  Transaction tx(doc, "Delete layout");
  for (auto& o : objectsOn(doc, id)) doc.remove(o->id);
  doc.editState("Delete layout", [&](Document::State& s) {
    std::erase_if(s.layouts, [&](const Layout& l) { return l.id == id; });
  });
}

void rename(Document& doc, LayoutId id, const std::string& name) {
  auto* l = doc.layout(id);
  if (!l || l->name == name) return;
  if (name.empty()) throw GeometryError("a layout needs a name");
  if (freeName(doc, name) != name) throw GeometryError("there is already a layout called " + name);
  doc.editState("Rename layout", [&](Document::State& s) {
    for (auto& x : s.layouts)
      if (x.id == id) x.name = name;
  });
}

void move(Document& doc, LayoutId id, int places) {
  doc.editState("Move layout", [&](Document::State& s) {
    auto it = std::find_if(s.layouts.begin(), s.layouts.end(), [&](const Layout& l) { return l.id == id; });
    if (it == s.layouts.end()) return;
    long at = it - s.layouts.begin(), to = std::clamp<long>(at + places, 0, long(s.layouts.size()) - 1);
    Layout l = *it;
    s.layouts.erase(it);
    s.layouts.insert(s.layouts.begin() + to, l);
  });
}

std::vector<ObjectPtr> objectsOn(const Document& doc, LayoutId id) {
  std::vector<ObjectPtr> out;
  if (id)
    for (auto& [oid, o] : doc.state().objects)
      if (o->space == id) out.push_back(o);
  return out;
}

std::vector<ObjectPtr> detailsOn(const Document& doc, LayoutId id) {
  auto v = objectsOn(doc, id);
  std::erase_if(v, [](const ObjectPtr& o) { return !o->detail; });
  return v;
}

int importFrom(Document& doc, const Document& other, const std::vector<LayoutId>& which) {
  Transaction tx(doc, "Import layouts");
  std::map<LayerId, LayerId> layerMap;
  auto mapLayer = [&](LayerId from) {
    if (auto it = layerMap.find(from); it != layerMap.end()) return it->second;
    std::string path = other.layerPath(from);
    LayerId to = doc.state().currentLayer;
    if (!path.empty()) {
      bool had = false;
      for (auto& l : doc.state().layers) had |= doc.layerPath(l.id) == path;
      to = doc.addLayer(path);
      if (!had) {
        Layer l = *other.layer(from);
        l.id = to, l.name = doc.layer(to)->name, l.parent = doc.layer(to)->parent;
        doc.setLayer(l);
      }
    }
    return layerMap[from] = to;
  };
  auto mapOver = [&](const LayerOverrides& m) {
    LayerOverrides out;
    for (auto& [id, o] : m) out[mapLayer(id)] = o;
    return out;
  };
  int n = 0;
  for (auto id : which) {
    auto* src = other.layout(id);
    if (!src) continue;
    Layout l = *src;
    l.name = freeName(doc, src->name);
    l.layers = mapOver(src->layers);
    doc.editState("Import layouts", [&](Document::State& s) {
      l.id = 1;
      for (auto& x : s.layouts) l.id = std::max(l.id, x.id + 1);
      s.layouts.push_back(l);
    });
    for (auto& o : objectsOn(other, id)) {
      Object c = *o;
      c.id = kNoObject;
      c.space = l.id;
      c.layer = mapLayer(o->layer);
      if (c.detail) {
        c.detail->layers = mapOver(c.detail->layers);
        c.detail->hidden.clear();     // ids of the other model
        c.detail->clipping.reset();
      }
      doc.add(c);
    }
    ++n;
  }
  return n;
}

// ---- details ---------------------------------------------------------------------------------------

Rect frameOf(const Object& o) {
  BBox b = geom::boundingBox(o.shape, true);
  if (!b.valid()) return {};
  return {b.min.x, b.min.y, b.max.x, b.max.y};
}

TopoDS_Shape frameShape(const Rect& r) {
  return BRepBuilderAPI_MakePolygon(gp_Pnt(r.x0, r.y0, 0), gp_Pnt(r.x1, r.y0, 0), gp_Pnt(r.x1, r.y1, 0), gp_Pnt(r.x0, r.y1, 0), true).Wire();
}

Axes axesOf(const DetailView& d) {
  Axes a;
  a.dir = plainDir(d);
  a.up = plainUp(d.kind, a.dir);
  if (d.roll != 0) {
    Vec3 r = a.dir.cross(a.up).normalized();
    a.up = (a.up * std::cos(rad(d.roll)) + r * std::sin(rad(d.roll))).normalized();
  }
  a.right = a.dir.cross(a.up).normalized();
  return a;
}

void setView(DetailView& d, const std::string& kind) {
  d.roll = 0;
  if (kind == "Isometric") {
    d.kind = "Perspective", d.parallel = true, d.yaw = -45, d.pitch = 35.264389682754654;
    return;
  }
  d.kind = kind;
  d.parallel = kind != "Perspective";
  if (kind == "Perspective") d.yaw = -60, d.pitch = 30, d.fov = 35;
}

void setDirection(DetailView& d, const Vec3& dirIn, const Vec3& upIn, bool parallel) {
  Vec3 dir = dirIn.normalized(), up = (upIn - dir * upIn.dot(dir)).normalized();
  d.parallel = parallel;
  d.kind = "Perspective";
  if (parallel)
    for (const char* k : {"Top", "Bottom", "Front", "Back", "Right", "Left"}) {
      DetailView t;
      t.kind = k;
      if ((plainDir(t) - dir).length() < 1e-7) d.kind = k;
    }
  if (d.kind == "Perspective") {
    d.pitch = std::asin(std::clamp(-dir.z, -1.0, 1.0)) * 180 / kPi;
    if (std::abs(dir.z) < 1 - 1e-12) d.yaw = std::atan2(-dir.y, -dir.x) * 180 / kPi;
  }
  Vec3 u = plainUp(d.kind, plainDir(d)), r = plainDir(d).cross(u).normalized();
  d.roll = std::atan2(up.dot(r), up.dot(u)) * 180 / kPi;
  if (std::abs(d.roll) < 1e-7) d.roll = 0;
}

double niceScale(double s) {
  static const double steps[] = {1, 2, 2.5, 5, 10, 20, 25, 50, 75, 100, 150, 200, 250, 500, 1000, 1250, 2000, 2500, 5000, 10000};
  if (s <= 1)
    for (double e : {100.0, 50.0, 20.0, 10.0, 5.0, 2.0})
      if (1 / e >= s - 1e-12) return 1 / e;
  for (double v : steps)
    if (v >= s - 1e-9) return v;
  return std::ceil(s / 10000) * 10000;
}

void fit(const Document& doc, DetailView& d, double w, double h) {
  Axes a = axesOf(d);
  BBox all;
  double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
  for (auto& [id, o] : doc.state().objects) {
    if (o->space != 0 || d.hidden.count(id) || clip::isClippingPlane(*o) || !doc.isVisible(*o, {})) continue;
    BBox b = geom::boundingBox(o->shape);
    if (!b.valid()) continue;
    all.add(b);
    for (int i = 0; i < 8; ++i) {
      Vec3 p{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
      double u = p.dot(a.right), v = p.dot(a.up);
      u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
    }
  }
  if (!all.valid()) return;
  Vec3 c = all.center();
  // Middle of what is seen, at the depth of the model's middle.
  d.target = c + a.right * ((u0 + u1) / 2 - c.dot(a.right)) + a.up * ((v0 + v1) / 2 - c.dot(a.up));
  double need = std::max((u1 - u0) / std::max(w * 0.92, 1.0), (v1 - v0) / std::max(h * 0.92, 1.0));
  const double mm = unitToMm(doc.state().units);  // d.scale is model units per mm of paper
  d.scale = (need > 0 ? niceScale(need * mm) : 1) / mm;
  double r = std::max(all.diagonal() / 2, 1e-3);
  d.distance = r * 1.1 / std::sin(rad(d.fov) / 2) / std::min(1.0, w / std::max(h, 1e-9));
}

std::string scaleText(const DetailView& d, double unitMm) {
  if (!d.isParallel()) return "NTS";
  char b[48];
  const double n = d.scale * unitMm;
  if (n >= 1 - 1e-12) std::snprintf(b, sizeof b, "1:%.6g", n);
  else std::snprintf(b, sizeof b, "%.6g:1", 1 / n);
  return b;
}

namespace {
// Model mm at the target for one mm of page.
double perPage(const DetailView& d, const Rect& f) {
  if (d.isParallel()) return d.scale;
  return 2 * d.distance * std::tan(rad(d.fov) / 2) / std::max(f.height(), 1e-9);
}
}  // namespace

Vec3 toModel(const Object& o, double x, double y) {
  Rect f = frameOf(o);
  Axes a = axesOf(*o.detail);
  double k = perPage(*o.detail, f);
  return o.detail->target + a.right * ((x - f.cx()) * k) + a.up * ((y - f.cy()) * k);
}

bool toPage(const Object& o, const Vec3& p, double& x, double& y) {
  Rect f = frameOf(o);
  Axes a = axesOf(*o.detail);
  Vec3 d = p - o.detail->target;
  double k = 1 / perPage(*o.detail, f);
  if (!o.detail->isParallel()) {
    double z = o.detail->distance + d.dot(a.dir);
    if (z < o.detail->distance * 1e-3) return false;
    k *= o.detail->distance / z;
  }
  x = f.cx() + d.dot(a.right) * k;
  y = f.cy() + d.dot(a.up) * k;
  return true;
}

ObjectPtr detailAt(const Document& doc, LayoutId id, double x, double y) {
  ObjectPtr best;
  double bestD = 1e300;
  for (auto& o : detailsOn(doc, id)) {
    if (!doc.isVisible(*o, {id, 0})) continue;
    Rect f = frameOf(*o);
    if (!f.contains(x, y)) continue;
    // Among details that overlap, the one whose middle is nearest, as in Rhino.
    double d = std::hypot(x - f.cx(), y - f.cy());
    if (d < bestD) bestD = d, best = o;
  }
  return best;
}

ObjectId addDetail(Document& doc, LayoutId id, const Rect& r0, const std::string& kind, double scale) {
  if (!doc.layout(id)) throw GeometryError("open a layout first: details sit on a page");
  Rect r{std::min(r0.x0, r0.x1), std::min(r0.y0, r0.y1), std::max(r0.x0, r0.x1), std::max(r0.y0, r0.y1)};
  if (r.width() < 1 || r.height() < 1) throw GeometryError("a detail must be at least 1 mm wide and high");
  Object o;
  o.shape = frameShape(r);
  o.space = id;
  o.layer = doc.state().currentLayer;
  DetailView d;
  setView(d, kind);
  d.title = kind;
  fit(doc, d, r.width(), r.height());
  if (scale > 0) d.scale = scale;
  if (!d.isParallel()) d.display = "Shaded";
  for (auto& l : doc.state().layers)
    if (!l.newDetailOn) d.layers[l.id].visible = false;
  o.detail = d;
  return doc.add(o);
}

void editDetail(Document& doc, ObjectId id, const std::string& label, const std::function<void(DetailView&)>& f) {
  auto src = doc.get(id);
  if (!src || !src->detail) throw GeometryError("that is not a detail");
  Object o = *src;
  f(*o.detail);
  if (*o.detail == *src->detail) return;
  Transaction tx(doc, label);
  doc.replace(id, o);
}

}  // namespace ak::layouts
