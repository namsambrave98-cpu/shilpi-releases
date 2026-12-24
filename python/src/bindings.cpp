// The `akriti` Python module. Functions mirror the typed commands, take and
// return plain Python values (tuples for points, ints for object ids) so
// scripts stay short:
//
//     import akriti as ak
//     plate = ak.box((0, 0, 0), (600, 400, 18))
//     hole = ak.cylinder((300, 200, -1), 17.5, 20)
//     ak.difference(plate, [hole])
//     ak.fillet(plate, 2)
//     print(ak.volume(plate))
#include "bindings.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/version.hpp>

#include <pybind11/stl.h>

#include <stdexcept>

namespace pyb = pybind11;

namespace ak::py {

namespace {
Document* g_doc = nullptr;
Document g_ownDoc;  // used when the module is imported from plain Python

using P = std::tuple<double, double, double>;
Vec3 v(const P& p) { return {std::get<0>(p), std::get<1>(p), std::get<2>(p)}; }
P tup(const Vec3& p) { return {p.x, p.y, p.z}; }

NamedShape named(ObjectId id) {
  auto o = currentDocument().get(id);
  if (!o) throw pyb::value_error("no object #" + std::to_string(id));
  return {o->shape, o->names};
}

ObjectId add(const NamedShape& s) {
  Object o;
  o.shape = s.shape;
  o.names = s.names;
  o.layer = currentDocument().state().currentLayer;
  return currentDocument().add(std::move(o));
}

void setShape(ObjectId id, const NamedShape& s) { currentDocument().replaceShape(id, s.shape, s.names); }

Plane at(const P& origin) {
  Plane p = Plane::worldXY();
  p.origin = v(origin);
  return p;
}

std::vector<Vec3> pts(const std::vector<P>& in) {
  std::vector<Vec3> out;
  for (auto& p : in) out.push_back(v(p));
  return out;
}
}  // namespace

void setCurrentDocument(Document* d) { g_doc = d; }
Document& currentDocument() { return g_doc ? *g_doc : g_ownDoc; }

void defineModule(pyb::module_& m) {
  m.doc() = "Akriti CAD scripting. Units are millimetres; points are (x, y, z) tuples; objects are integer ids.";
  pyb::register_exception<GeometryError>(m, "GeometryError", PyExc_RuntimeError);

  m.def("version", &ak::version);
  m.def("build_info", &ak::buildInfo);

  // ---- commands
  m.def(
      "run",
      [](const std::string& line) {
        // Printed afterwards: the command may run on another thread, which must not touch Python.
        std::vector<std::string> said;
        auto ids = CommandSession::runLine(currentDocument(), line, Plane::worldXY(), [&](const std::string& s) { said.push_back(s); });
        for (const auto& s : said) pyb::print(s);
        return ids;
      },
      "Run a typed command line, e.g. run('Box 0,0 100,50 18'). Returns the ids it created.", pyb::arg("line"));
  m.def("commands", [] {
    std::vector<std::string> v;
    for (auto* c : CommandRegistry::instance().all()) v.push_back(c->name);
    return v;
  });

  // ---- document
  m.def("objects", [] { return currentDocument().objectIds(); }, "Ids of every object.");
  m.def("selected", [] {
    auto& s = currentDocument().selection();
    return std::vector<ObjectId>(s.begin(), s.end());
  });
  m.def("select", [](const std::vector<ObjectId>& ids) { currentDocument().selectOnly(ids); });
  m.def("delete", [](ObjectId id) { return currentDocument().remove(id); });
  m.def("clear", [] { currentDocument().clear(); });
  m.def("undo", [] { return currentDocument().undo(); });
  m.def("redo", [] { return currentDocument().redo(); });
  m.def("summary", [] { return currentDocument().summary(); });
  m.def("kind", [](ObjectId id) { return std::string(geomKindName(currentDocument().get(id)->kind())); });
  m.def(
      "layer",
      [](const std::string& name, const std::string& color) {
        auto& d = currentDocument();
        LayerId id = d.addLayer(name, Color::fromHex(color));
        d.setCurrentLayer(id);
        return id;
      },
      "Make a layer current, creating it if needed.", pyb::arg("name"), pyb::arg("color") = "#000000");
  m.def("set_layer", [](ObjectId id, const std::string& name) {
    auto& d = currentDocument();
    Object o = *d.get(id);
    o.layer = d.addLayer(name);
    d.replace(id, o);
  });
  m.def("name", [](ObjectId id) { return currentDocument().get(id)->name; });
  m.def("set_name", [](ObjectId id, const std::string& n) {
    Object o = *currentDocument().get(id);
    o.name = n;
    currentDocument().replace(id, o);
  });
  m.def("user_text", [](ObjectId id) { return currentDocument().get(id)->userText; });
  m.def("set_user_text", [](ObjectId id, const std::string& k, const std::string& val) {
    Object o = *currentDocument().get(id);
    o.userText[k] = val;
    currentDocument().replace(id, o);
  });
  m.def("face_names", [](ObjectId id) { return currentDocument().get(id)->names.faces; });
  m.def("edge_names", [](ObjectId id) {
    auto o = currentDocument().get(id);
    return edgeNames(o->shape, o->names);
  });
  m.def("open", [](const std::string& path) { return io::importFile(currentDocument(), path).summary(); });
  m.def("save", [](const std::string& path, bool selectedOnly) {
    io::ExportOptions o;
    o.selectedOnly = selectedOnly;
    io::exportFile(currentDocument(), path, o);
  }, pyb::arg("path"), pyb::arg("selected_only") = false);

  // ---- curves
  m.def("point", [](P p) { return add(geom::point(v(p))); });
  m.def("line", [](P a, P b) { return add(geom::line(v(a), v(b))); });
  m.def("polyline", [](std::vector<P> p, bool closed) { return add(geom::polyline(pts(p), closed)); }, pyb::arg("points"),
        pyb::arg("closed") = false);
  m.def("circle", [](P c, double r) { return add(geom::circle(at(c), r)); });
  m.def("arc", [](P a, P mid, P b) { return add(geom::arc3pt(v(a), v(mid), v(b))); });
  m.def("rectangle", [](P a, P b) { return add(geom::rectangle(Plane::worldXY(), v(a), v(b))); });
  m.def("interp_curve", [](std::vector<P> p, bool closed) { return add(geom::interpCurve(pts(p), closed)); },
        pyb::arg("points"), pyb::arg("closed") = false);
  m.def("curve", [](std::vector<P> p, int degree) { return add(geom::controlPointCurve(pts(p), degree)); },
        pyb::arg("points"), pyb::arg("degree") = 3);
  m.def("offset_curve", [](ObjectId id, double d) { return add(geom::offsetCurve(named(id).shape, d, Plane::worldXY())); });

  // ---- solids
  m.def("box", [](P a, P b) { return add(geom::box(v(a), v(b))); }, "Box from two opposite corners.");
  m.def("sphere", [](P c, double r) { return add(geom::sphere(v(c), r)); });
  m.def("cylinder", [](P base, double r, double h) { return add(geom::cylinder(at(base), r, h)); });
  m.def("cone", [](P base, double r1, double r2, double h) { return add(geom::cone(at(base), r1, r2, h)); });
  m.def("torus", [](P c, double R, double r) { return add(geom::torus(at(c), R, r)); });
  m.def("extrude", [](ObjectId id, P dir, bool solid) { return add(geom::extrude(named(id), v(dir), solid)); },
        pyb::arg("id"), pyb::arg("direction"), pyb::arg("solid") = true);
  m.def("revolve", [](ObjectId id, P a, P axis, double deg) { return add(geom::revolve(named(id), v(a), v(axis), deg)); },
        pyb::arg("id"), pyb::arg("axis_point"), pyb::arg("axis_direction"), pyb::arg("angle") = 360.0);
  m.def("loft", [](std::vector<ObjectId> ids, bool solid) {
    std::vector<NamedShape> s;
    for (auto id : ids) s.push_back(named(id));
    return add(geom::loft(s, solid));
  }, pyb::arg("ids"), pyb::arg("solid") = false);
  m.def("sweep", [](ObjectId rail, ObjectId profile, bool solid) { return add(geom::sweep1(named(rail), named(profile), solid)); },
        pyb::arg("rail"), pyb::arg("profile"), pyb::arg("solid") = true);
  m.def("pipe", [](ObjectId rail, double r) { return add(geom::pipe(named(rail), r)); });
  m.def("planar_surface", [](std::vector<ObjectId> ids) {
    std::vector<TopoDS_Shape> s;
    for (auto id : ids) s.push_back(named(id).shape);
    return add(geom::planarSurface(s));
  });

  // ---- editing (in place; the id stays the same)
  m.def("union", [](std::vector<ObjectId> ids) {
    std::vector<NamedShape> s;
    for (auto id : ids) s.push_back(named(id));
    auto r = geom::booleanUnion(s);
    for (std::size_t i = 1; i < ids.size(); ++i) currentDocument().remove(ids[i]);
    setShape(ids[0], r);
    return ids[0];
  });
  m.def("difference", [](ObjectId a, std::vector<ObjectId> tools, bool deleteTools) {
    std::vector<NamedShape> t;
    for (auto id : tools) t.push_back(named(id));
    setShape(a, geom::booleanDifference(named(a), t));
    if (deleteTools)
      for (auto id : tools) currentDocument().remove(id);
    return a;
  }, pyb::arg("target"), pyb::arg("tools"), pyb::arg("delete_tools") = true);
  m.def("intersection", [](ObjectId a, ObjectId b) {
    setShape(a, geom::booleanIntersection(named(a), named(b)));
    currentDocument().remove(b);
    return a;
  });
  m.def("fillet", [](ObjectId id, double r, std::vector<std::string> edges) {
    setShape(id, geom::fillet(named(id), r, edges));
    return id;
  }, pyb::arg("id"), pyb::arg("radius"), pyb::arg("edges") = std::vector<std::string>{});
  m.def("chamfer", [](ObjectId id, double d) { setShape(id, geom::chamfer(named(id), d)); return id; });
  m.def("shell", [](ObjectId id, double t, std::vector<std::string> open) { setShape(id, geom::shell(named(id), t, open)); return id; },
        pyb::arg("id"), pyb::arg("thickness"), pyb::arg("open_faces") = std::vector<std::string>{});
  m.def("move", [](ObjectId id, P d) { setShape(id, geom::move(named(id), v(d))); return id; });
  m.def("rotate", [](ObjectId id, P c, double deg, P axis) { setShape(id, geom::rotate(named(id), v(c), v(axis), deg)); return id; },
        pyb::arg("id"), pyb::arg("center"), pyb::arg("angle"), pyb::arg("axis") = P{0, 0, 1});
  m.def("scale", [](ObjectId id, P c, double f) { setShape(id, geom::scale(named(id), v(c), f)); return id; });
  m.def("mirror", [](ObjectId id, P p, P n) { setShape(id, geom::mirror(named(id), v(p), v(n))); return id; });
  m.def("copy", [](ObjectId id, P d) {
    auto src = currentDocument().get(id);
    Object o = *src;
    o.id = kNoObject;
    auto mv = geom::move({src->shape, src->names}, v(d));
    o.shape = mv.shape;
    o.names = nameFresh(mv.shape, nextTag("copy"));
    return currentDocument().add(o);
  });
  m.def("section", [](ObjectId id, P origin, P normal) {
    Plane p;
    p.origin = v(origin);
    Vec3 n = v(normal).normalized();
    Vec3 x = std::abs(n.z) < 0.9 ? Vec3{0, 0, 1}.cross(n).normalized() : Vec3{1, 0, 0};
    p.xAxis = x;
    p.yAxis = n.cross(x);
    return add(geom::section(named(id).shape, p));
  });
  m.def("flat_profile", [](ObjectId id) { return add(geom::flatProfile(named(id).shape)); });

  // ---- measuring
  m.def("volume", [](ObjectId id) { return geom::volume(named(id).shape); });
  m.def("area", [](ObjectId id) { return geom::area(named(id).shape); });
  m.def("length", [](ObjectId id) { return geom::length(named(id).shape); });
  m.def("centroid", [](ObjectId id) { return tup(geom::centroid(named(id).shape)); });
  m.def("bbox", [](ObjectId id) {
    auto b = geom::boundingBox(named(id).shape, true);
    return std::make_tuple(tup(b.min), tup(b.max));
  });
  m.def("distance", [](ObjectId a, ObjectId b) { return geom::distance(named(a).shape, named(b).shape); });
  m.def("describe", [](ObjectId id) { return geom::describe(named(id).shape); });
  m.def("is_valid", [](ObjectId id) { return geom::isValid(named(id).shape); });
}

}  // namespace ak::py
