// Clipping planes: ClippingPlane, EnableClippingPlane, DisableClippingPlane,
// ClippingPlaneProperties and ClippingSections. The viewports do the clipping.
#include <akriti/clipping.hpp>
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>

#include "command_helpers.hpp"

#include <BRepBuilderAPI_MakePolygon.hxx>
#include <TopoDS_Wire.hxx>

#include <cstdio>

namespace ak {

using namespace cmdutil;

namespace {

bool isClip(const Object& o) { return clip::isClippingPlane(o); }

std::string fmt3(const Vec3& v) {
  char b[96];
  std::snprintf(b, sizeof b, "%.3f, %.3f, %.3f", v.x, v.y, v.z);
  return b;
}

void setState(CommandContext& c, const char* state) {
  int n = 0;
  for (auto id : c.objects(0)) {
    Object o = *c.doc().get(refObject(id));
    o.userText[clip::kKey] = state;
    c.doc().replace(o.id, o);
    ++n;
  }
  c.resultMessage = std::string(state[1] == 'n' ? "Enabled " : "Disabled ") + std::to_string(n) + " clipping plane" +
                    (n == 1 ? "" : "s");
}

}  // namespace

void registerClippingCommands(CommandRegistry& r) {
  add(r, {"ClippingPlane", {}, "A clipping plane: everything on the side its normal points to is hidden in the views",
          "View", Persona::Model, {pt("First corner of the clipping plane"), pt("Other corner")},
          [](CommandContext& c) {
            Plane cp = c.cplane();
            Vec3 a = c.point(0), b = c.point(1);
            // The rectangle lies in a plane parallel to the construction plane, through the first corner.
            Vec3 o = a;
            double x0 = 0, y0 = 0, x1 = (b - a).dot(cp.xAxis), y1 = (b - a).dot(cp.yAxis);
            if (std::abs(x1) < 1e-9 || std::abs(y1) < 1e-9) throw GeometryError("the corners must make a rectangle");
            if (x1 < x0) std::swap(x0, x1);
            if (y1 < y0) std::swap(y0, y1);
            auto at = [&](double x, double y) { return occ::P(o + cp.xAxis * x + cp.yAxis * y); };
            // Corners anticlockwise seen from the plane's normal side: the normal is the plane's.
            BRepBuilderAPI_MakePolygon poly(at(x0, y0), at(x1, y0), at(x1, y1), at(x0, y1), true);
            Object obj;
            obj.shape = poly.Wire();
            obj.name = "Clipping plane";
            obj.userText[clip::kKey] = "on";
            obj.layer = c.doc().state().currentLayer;
            ObjectId id = c.doc().add(std::move(obj));
            c.created.push_back(id);
            c.resultMessage = "Clipping plane made: it hides everything on the side you drew it from (Flip turns it round, "
                              "DisableClippingPlane switches it off)";
          }});
  add(r, {"EnableClippingPlane", {}, "Switch clipping planes on", "View", Persona::Model, {objs("Clipping planes", isClip)},
          [](CommandContext& c) { setState(c, "on"); }});
  add(r, {"DisableClippingPlane", {}, "Switch clipping planes off (they stay in the model)", "View", Persona::Model,
          {objs("Clipping planes", isClip)}, [](CommandContext& c) { setState(c, "off"); }});
  add(r, {"ClippingPlaneProperties", {}, "Say where clipping planes are, which way they cut and whether they are on",
          "View", Persona::Model, {objs("Clipping planes", isClip)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(refObject(id));
              auto p = clip::planeOf(*o);
              c.print("#" + std::to_string(o->id) + " " + (clip::isEnabled(*o) ? "on" : "off") + ", centre " +
                      fmt3(p.origin) + ", cuts away the side towards " + fmt3(p.normal));
            }
          },
          false});
  add(r, {"ClippingSections", {}, "Section curves where the clipping planes that are on cut the objects", "View",
          Persona::Model, {},
          [](CommandContext& c) {
            auto planes = clip::active(c.doc(), 64);
            if (planes.empty()) throw GeometryError("no clipping plane is on");
            int n = 0;
            std::vector<std::pair<ObjectId, TopoDS_Shape>> targets;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (o && !clip::isClippingPlane(*o) && c.doc().isVisible(*o) && hasFaces(*o)) targets.push_back({id, o->shape});
            }
            for (auto& pl : planes) {
              Plane p;
              p.origin = pl.origin;
              Vec3 x = std::abs(pl.normal.z) < 0.9 ? Vec3{0, 0, 1}.cross(pl.normal) : Vec3{1, 0, 0}.cross(pl.normal);
              p.xAxis = x.normalized();
              p.yAxis = pl.normal.cross(p.xAxis).normalized();
              for (auto& [id, s] : targets) {
                auto sec = geom::section(s, p);
                if (sec.shape.IsNull()) continue;
                c.addResult(sec);
                ++n;
              }
            }
            c.resultMessage = n ? "Made section curves on " + std::to_string(n) + " object" + (n == 1 ? "" : "s")
                                : "The clipping planes cut nothing";
          }});
}

}  // namespace ak
