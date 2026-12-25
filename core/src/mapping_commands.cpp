// Texture mapping commands, named as in Rhino.
#include "command_helpers.hpp"

#include <akriti/mapping.hpp>
#include <akriti/mesh.hpp>
#include <akriti/materials.hpp>
#include <akriti/pictures.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <set>

namespace ak {

using namespace cmdutil;

namespace {

InputSpec onlyWhenPicked(InputSpec s, std::size_t choiceIndex) {
  s.when = [choiceIndex](const std::vector<InputValue>& v) {
    auto* t = choiceIndex < v.size() ? std::get_if<std::string>(&v[choiceIndex]) : nullptr;
    return t && *t == "Pick";
  };
  return s;
}
// Numbers that some settings have no use for.
InputSpec unlessWhole(InputSpec s) {
  s.when = [](const std::vector<InputValue>& v) {
    auto* t = v.size() > 2 ? std::get_if<std::string>(&v[2]) : nullptr;
    return !t || (*t != "Fit" && *t != "EqualSize" && *t != "PictureShape");
  };
  return s;
}
InputSpec channelInput() {
  InputSpec s = num("Mapping channel", "1");
  s.kind = InputKind::Integer;
  return s;
}
int channelOf(CommandContext& c, std::size_t i) {
  int n = c.integer(i);
  if (n < 1 || n > 99999) throw GeometryError("a mapping channel is a number from 1 up");
  return n;
}
InputSpec fitInput(bool pick = true) {
  std::vector<std::string> ch = {"Object", "CPlane", "World"};
  if (pick) ch.push_back("Pick");
  return choice("Fit to the parts along the axes of", ch, "Object");
}

// Put a mapping of this kind on the picked objects, fitted along the chosen axes.
void applyFitted(CommandContext& c, MappingType type, const std::string& axes, int channel, const std::function<void(TextureMapping&)>& tune) {
  auto ids = c.objects(0);
  if (axes == "Object") {
    for (auto id : ids) {
      auto o = c.doc().get(id);
      Plane f = o->mapping ? o->mapping->frame : Plane{};
      auto pts = mapping::shapePoints(o->shape);
      TextureMapping m = mapping::fit(type, f, pts);
      if (type == MappingType::Planar) {
        // Look at the part's largest side.
        Vec3 e = m.size, z = f.normal();
        if (e.x <= e.y && e.x < e.z) f = Plane{f.origin, f.yAxis, z};
        else if (e.y < e.x && e.y < e.z) f = Plane{f.origin, f.xAxis, z};
        m = mapping::fit(type, f, pts);
      } else if (type == MappingType::Cylindrical) {
        // About the axis whose other two sides are most alike, else the longest.
        Vec3 e = m.size;
        TextureMapping b = mapping::fit(MappingType::Box, f, pts);
        e = b.size;
        double dz = std::abs(e.x - e.y), dx = std::abs(e.y - e.z), dy = std::abs(e.x - e.z);
        Vec3 z = f.normal();
        if (dx < dz * 0.999 && dx <= dy) f = Plane{f.origin, f.yAxis, z};
        else if (dy < dz * 0.999 && dy < dx) f = Plane{f.origin, z, f.xAxis};
        m = mapping::fit(type, f, pts);
      }
      m.channel = channel;
      tune(m);
      mapping::setChannel(c.doc(), id, m);
    }
    return;
  }
  std::vector<Vec3> pts;
  for (auto id : ids) {
    auto p = mapping::shapePoints(c.doc().get(id)->shape);
    pts.insert(pts.end(), p.begin(), p.end());
  }
  TextureMapping m = mapping::fit(type, axes == "World" ? Plane{} : c.cplane(), pts);
  m.channel = channel;
  tune(m);
  for (auto id : ids) mapping::setChannel(c.doc(), id, m);
}

// The mapping of three or four picked points: corner, end of the first side, second side, height.
TextureMapping fromCorners(MappingType t, const Vec3& a, const Vec3& b, const Vec3& w, const std::optional<Vec3>& h, const Plane& cp) {
  TextureMapping m;
  m.type = t;
  Vec3 x = b - a;
  double dx = x.length();
  if (dx < 1e-6) throw GeometryError("the first two points are the same");
  x = x / dx;
  Vec3 y = w - a;
  y -= x * y.dot(x);
  double dy = y.length();
  if (dy < 1e-6) throw GeometryError("the three points are on one line");
  m.frame = Plane{a, x, y / dy};
  double dz = std::min(dx, dy);
  if (h) {
    double k = (*h - a).dot(m.frame.normal());
    if (std::abs(k) < 1e-6) throw GeometryError("the height is zero");
    dz = std::abs(k);
    m.frame.origin = m.frame.toWorld(dx / 2, dy / 2, k / 2);
  } else {
    m.frame.origin = m.frame.toWorld(dx / 2, dy / 2, 0);
  }
  (void)cp;
  m.size = {dx, dy, dz};
  return m;
}

// Do two shapes have the same faces, number for number?
bool sameFaces(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  auto p = mesh::of(a), q = mesh::of(b);
  if (p || q) return p && q && p->f == q->f;
  TopTools_IndexedMapOfShape x, y;
  TopExp::MapShapes(a, TopAbs_FACE, x), TopExp::MapShapes(b, TopAbs_FACE, y);
  if (x.Extent() != y.Extent()) return false;
  for (int i = 1; i <= x.Extent(); ++i)
    if (BRepAdaptor_Surface(TopoDS::Face(x(i)), false).GetType() != BRepAdaptor_Surface(TopoDS::Face(y(i)), false).GetType()) return false;
  return true;
}

void setLayout(CommandContext& c, ObjectId id, int channel, std::shared_ptr<const UvLayout> l) {
  TextureMapping m;
  m.channel = channel;
  m.type = MappingType::Unwrap;
  if (auto o = c.doc().get(id); l && o->names.faces.size() == l->faces.size() && l->names.empty() && !mesh::isMesh(o->shape)) {
    auto k = std::make_shared<UvLayout>(*l);
    k->names = o->names.faces;
    l = k;
  }
  m.layout = std::move(l);
  mapping::setChannel(c.doc(), id, m);
}

}  // namespace

void registerMappingCommands(CommandRegistry& r) {
  const char* group = "Texture mapping";
  add(r, {"ApplyPlanarMapping", {}, "Lay a texture on objects from one side, like a slide on a wall", group, Persona::All,
          {objs("Objects", cuttable), fitInput(), onlyWhenPicked(pt("First corner of the mapping plane"), 1), onlyWhenPicked(pt("End of its first side"), 1),
           onlyWhenPicked(pt("Its width"), 1), choice("Depth: UV ignores it, UVW keeps it", {"UV", "UVW"}, "UV"), channelInput()},
          [](CommandContext& c) {
            const int ch = channelOf(c, 6);
            const bool uvw = c.text(5) == "UVW";
            if (c.text(1) == "Pick") {
              TextureMapping m = fromCorners(MappingType::Planar, c.point(2), c.point(3), c.point(4), {}, c.cplane());
              m.channel = ch, m.uvw = uvw;
              for (auto id : c.objects(0)) mapping::setChannel(c.doc(), id, m);
            } else {
              applyFitted(c, MappingType::Planar, c.text(1), ch, [&](TextureMapping& m) { m.uvw = uvw; });
            }
          }});
  add(r, {"ApplyBoxMapping", {}, "Lay a texture on objects from the six sides of a box", group, Persona::All,
          {objs("Objects", cuttable), fitInput(), onlyWhenPicked(pt("First corner of the base"), 1), onlyWhenPicked(pt("End of its first side"), 1),
           onlyWhenPicked(pt("Its width"), 1), onlyWhenPicked(pt("Height"), 1), choice("Capped (top and bottom too)", {"Yes", "No"}, "Yes"), channelInput()},
          [](CommandContext& c) {
            const int ch = channelOf(c, 7);
            const bool capped = c.text(6) == "Yes";
            if (c.text(1) == "Pick") {
              TextureMapping m = fromCorners(MappingType::Box, c.point(2), c.point(3), c.point(4), c.point(5), c.cplane());
              m.channel = ch, m.capped = capped;
              for (auto id : c.objects(0)) mapping::setChannel(c.doc(), id, m);
            } else {
              applyFitted(c, MappingType::Box, c.text(1), ch, [&](TextureMapping& m) { m.capped = capped; });
            }
          }});
  add(r, {"ApplyCylindricalMapping", {}, "Wrap a texture round objects like a label round a tin", group, Persona::All,
          {objs("Objects", cuttable), fitInput(), onlyWhenPicked(pt("Centre of the base"), 1), onlyWhenPicked(pt("Radius"), 1),
           onlyWhenPicked(pt("Other end"), 1), choice("Capped (the ends too)", {"Yes", "No"}, "Yes"), channelInput()},
          [](CommandContext& c) {
            const int ch = channelOf(c, 6);
            const bool capped = c.text(5) == "Yes";
            if (c.text(1) == "Pick") {
              Vec3 a = c.point(2), z = c.point(4) - a;
              double h = z.length();
              if (h < 1e-6) throw GeometryError("the two ends are the same point");
              z = z / h;
              Vec3 x = c.point(3) - a;
              x -= z * x.dot(z);
              double rad = x.length();
              if (rad < 1e-6) throw GeometryError("the radius is zero");
              TextureMapping m;
              m.type = MappingType::Cylindrical;
              m.frame = Plane{a + z * (h / 2), x / rad, z.cross(x / rad)};
              m.size = {2 * rad, 2 * rad, h};
              m.channel = ch, m.capped = capped;
              for (auto id : c.objects(0)) mapping::setChannel(c.doc(), id, m);
            } else {
              applyFitted(c, MappingType::Cylindrical, c.text(1), ch, [&](TextureMapping& m) { m.capped = capped; });
            }
          }});
  add(r, {"ApplySphericalMapping", {}, "Wrap a texture round objects like a map round a globe", group, Persona::All,
          {objs("Objects", cuttable), fitInput(), onlyWhenPicked(pt("Centre"), 1), onlyWhenPicked(pt("Radius"), 1), channelInput()},
          [](CommandContext& c) {
            const int ch = channelOf(c, 4);
            if (c.text(1) == "Pick") {
              double rad = (c.point(3) - c.point(2)).length();
              if (rad < 1e-6) throw GeometryError("the radius is zero");
              TextureMapping m;
              m.type = MappingType::Spherical;
              m.frame = planeAt(c.cplane(), c.point(2));
              m.size = {2 * rad, 2 * rad, 2 * rad};
              m.channel = ch;
              for (auto id : c.objects(0)) mapping::setChannel(c.doc(), id, m);
            } else {
              applyFitted(c, MappingType::Spherical, c.text(1), ch, [](TextureMapping&) {});
            }
          }});
  add(r, {"ApplySurfaceMapping", {}, "Lay a texture along each surface's own U and V", group, Persona::All, {objs("Objects", cuttable), channelInput()},
          [](CommandContext& c) {
            TextureMapping m;
            m.channel = channelOf(c, 1);
            for (auto id : c.objects(0)) mapping::setChannel(c.doc(), id, m);
          }});
  add(r, {"ApplyCustomMapping", {}, "Lay a texture by the U and V of another surface held close", group, Persona::All,
          {objs("Objects to map", cuttable), obj1("Surface, or mesh with texture coordinates, to map them by", cuttable), channelInput(),
           choice("Look for it", {"ClosestPoint", "AlongNormal"}, "ClosestPoint")},
          [](CommandContext& c) {
            TextureMapping m;
            m.type = MappingType::Custom;
            m.channel = channelOf(c, 2);
            m.custom = c.doc().get(c.object(1))->shape;
            m.ray = c.text(3) == "AlongNormal";
            if (auto q = mesh::of(m.custom); q && q->uv.size() != q->v.size()) throw GeometryError("that mesh has no texture coordinates to map by; meshes made from surfaces have them");
            for (auto id : c.objects(0))
              if (id != c.object(1)) mapping::setChannel(c.doc(), id, m);
          }});
  add(r, {"BakeMapping", {}, "Turn a texture mapping into coordinates of the object's own, as it lies now; the UV editor can then change them", group, Persona::All, {objs("Objects", cuttable), channelInput()},
          [](CommandContext& c) {
            const int ch = channelOf(c, 1);
            int n = 0;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              auto* m = o->mapping ? o->mapping->channel(ch) : nullptr;
              if (!m || m->type == MappingType::Unwrap) continue;
              const DisplayMesh shown = tessellate(o->shape);
              setLayout(c, id, ch, mapping::baked(o->shape, *m, shown)), ++n;
            }
            if (!n) throw GeometryError("none of these has a mapping on that channel to bake; unwrapped objects have coordinates of their own already");
            c.resultMessage = n == 1 ? "1 object has its own coordinates now" : std::to_string(n) + " objects have their own coordinates now";
          }});
  add(r, {"ExtractCustomMappingObject", {}, "Get back the surface kept in a custom mapping", group, Persona::All, {obj1("Object", cuttable), channelInput()},
          [](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            auto* m = o->mapping ? o->mapping->channel(channelOf(c, 1)) : nullptr;
            if (!m || m->custom.IsNull()) throw GeometryError("that channel has no custom mapping");
            c.addResult({m->custom, nameFresh(m->custom, nextTag("mapping"))});
          }});
  add(r, {"ApplyOcsMapping", {}, "Set the axes real-size textures follow on a part: X is the grain", group, Persona::All,
          {objs("Objects", cuttable), pt("Origin"), pt("X direction (along the grain)"), pt("Y direction")},
          [](CommandContext& c) {
            Vec3 o = c.point(1), x = (c.point(2) - o).normalized(), y = c.point(3) - o;
            y = (y - x * y.dot(x)).normalized();
            if (x.length() < 0.5 || y.length() < 0.5) throw GeometryError("the points do not give two directions");
            for (auto id : c.objects(0)) {
              Object n = *c.doc().get(id);
              auto m = n.mapping ? std::make_shared<ObjectMapping>(*n.mapping) : std::make_shared<ObjectMapping>();
              m->frame = Plane{o, x, y};
              m->mirrored = false, m->frameSet = true;
              n.mapping = m;
              c.doc().replace(id, n);
            }
          }});
  add(r, {"GrainDirection", {}, "Turn the grain of wood and brushed metal on parts", group, Persona::All,
          {objs("Parts", cuttable), choice("Run the grain", {"Length", "Turn", "Pick"}, "Turn"),
           onlyWhenPicked(pt("Start of the grain direction"), 1), onlyWhenPicked(pt("End of the grain direction"), 1)},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              Object n = *c.doc().get(id);
              auto m = n.mapping ? std::make_shared<ObjectMapping>(*n.mapping) : std::make_shared<ObjectMapping>();
              if (c.text(1) == "Length") {
                m->frameSet = false, m->mirrored = false;
                m->frame = mapping::autoFrame(n.shape);
              } else {
                bool mir;
                Plane f = mapping::grainFrame(*m, mir);
                if (c.text(1) == "Turn") {
                  // A quarter turn within the part's two longest sides.
                  TextureMapping b = mapping::fit(MappingType::Box, f, mapping::shapePoints(n.shape));
                  Vec3 z = f.normal();
                  if (b.size.y >= b.size.z) f = Plane{f.origin, f.yAxis, -f.xAxis};
                  else f = Plane{f.origin, z, f.yAxis};
                } else {
                  Vec3 x = (c.point(3) - c.point(2)).normalized();
                  if (x.length() < 0.5) throw GeometryError("the two points are the same");
                  // Keep the part's own axes otherwise: Z stays on the axis squarest to the grain.
                  Vec3 z = f.normal(), best = z;
                  for (Vec3 a : {z, f.yAxis, f.xAxis})
                    if (std::abs(a.dot(x)) < std::abs(best.dot(x)) - 1e-6) best = a;
                  z = (best - x * best.dot(x)).normalized();
                  f = Plane{f.origin, x, z.cross(x)};
                }
                m->frame = f;
                m->frameSet = true;
              }
              n.mapping = m;
              c.doc().replace(id, n);
            }
          }});
  add(r, {"MatchMapping", {}, "Give objects the texture mapping of another object", group, Persona::All,
          {objs("Objects to change", cuttable), obj1("Object to match", cuttable)},
          [](CommandContext& c) {
            auto src = c.doc().get(c.object(1));
            for (auto id : c.objects(0)) {
              if (id == c.object(1)) continue;
              Object n = *c.doc().get(id);
              auto m = n.mapping ? std::make_shared<ObjectMapping>(*n.mapping) : std::make_shared<ObjectMapping>();
              m->channels = src->mapping ? src->mapping->channels : std::vector<TextureMapping>{};
              // A net belongs to the faces it was made for. On another shape it is held close instead, as a mesh.
              for (auto& ch : m->channels)
                if (ch.layout && !sameFaces(src->shape, n.shape)) ch.custom = mapping::asMesh(src->shape, ch), ch.layout = nullptr, ch.type = MappingType::Custom, ch.offset = {}, ch.repeat = {1, 1, 1}, ch.rotation = {};
              if (src->mapping) m->frame = src->mapping->frame, m->mirrored = src->mapping->mirrored, m->frameSet = true;
              n.mapping = m;
              c.doc().replace(id, n);
            }
          }});
  add(r, {"RemoveMappingChannel", {}, "Take a mapping channel off objects (0 = all of them)", group, Persona::All,
          {objs("Objects", cuttable), [] { InputSpec s = channelInput(); s.prompt = "Mapping channel (0 = all)"; return s; }()},
          [](CommandContext& c) {
            int ch = c.integer(1), n = 0;
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (!o->mapping) continue;
              std::vector<int> go;
              for (auto& m : o->mapping->channels)
                if (ch == 0 || m.channel == ch) go.push_back(m.channel);
              for (int k : go) n += mapping::removeChannel(c.doc(), id, k) ? 1 : 0;
            }
            c.print(std::to_string(n) + " channel(s) removed");
          }});
  add(r, {"EditMapping", {}, "Change a mapping channel by typing numbers", group, Persona::All,
          {objs("Objects", cuttable), channelInput(), choice("Setting", {"Size", "Position", "Repeat", "Offset", "Rotation", "Turn", "Fit", "EqualSize", "PictureShape", "Channel"}, "Size"),
           unlessWhole(num("X or U (for Channel its new number)")), unlessWhole(num("Y or V", "0")), unlessWhole(num("Z or W", "0"))},
          [](CommandContext& c) {
            const int ch = channelOf(c, 1);
            const std::string k = c.text(2);
            const bool whole = k == "Fit" || k == "EqualSize" || k == "PictureShape";
            const Vec3 v = whole ? Vec3{} : Vec3{c.number(3), c.number(4), c.number(5)};
            const int to = k == "Channel" ? int(std::lround(v.x)) : 0;
            if (k == "Channel" && (to < 1 || to > 99999)) throw GeometryError("a mapping channel is a number from 1 up");
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              TextureMapping m;
              if (auto* cur = o->mapping ? o->mapping->channel(ch) : nullptr) m = *cur;
              else m.channel = ch;
              if (k == "Size") {
                auto keep = [](double now, double want) { return want == 0 ? now : std::copysign(std::abs(want), now); };
                m.size = {keep(m.size.x, v.x), keep(m.size.y, v.y), keep(m.size.z, v.z)};
              } else if (k == "Position") m.frame.origin = v;
              else if (k == "Channel") {
                if (!o->mapping || !o->mapping->channel(ch) || to == ch) continue;
                if (o->mapping->channel(to)) throw GeometryError("object " + std::to_string(id) + " has a mapping on channel " + std::to_string(to) + " already");
                mapping::removeChannel(c.doc(), id, ch);
                m.channel = to;
              } else if (k == "Fit") {
                if (m.type != MappingType::Planar && m.type != MappingType::Box && m.type != MappingType::Cylindrical && m.type != MappingType::Spherical) continue;
                const TextureMapping f = mapping::fit(m.type, m.frame, mapping::shapePoints(o->shape));
                m.frame = f.frame, m.size = {f.size.x, f.size.y, std::copysign(f.size.z, m.size.z)};
              } else if (k == "EqualSize") {
                const double most = std::max({std::abs(m.size.x), std::abs(m.size.y), m.type == MappingType::Planar ? 0.0 : std::abs(m.size.z)});
                m.size = {most, most, std::copysign(most, m.size.z)};
              } else if (k == "PictureShape") {
                // As high as the picture on it asks for, so that nothing in it is stretched.
                int w = 0, h = 0;
                if (auto q = materialOf(c.doc(), *o))
                  for (auto& t : q->tex)
                    if (!w && t.active() && t.channel == ch && t.pattern == TexturePattern::Image)
                      if (auto b = pictureBytes(c.doc(), t.image)) pictures::size(*b, w, h);
                if (w < 1 || h < 1) throw GeometryError("the material of object " + std::to_string(id) + " shows no picture by this channel");
                (m.type == MappingType::Planar ? m.size.y : m.size.z) = m.type == MappingType::Planar ? m.size.x * h / w : std::copysign(m.size.x * (m.type == MappingType::Box ? 1 : kPi) * h / w, m.size.z);
              } else if (k == "Repeat") m.repeat = {v.x == 0 ? 1 : v.x, v.y == 0 ? 1 : v.y, v.z == 0 ? 1 : v.z};
              else if (k == "Offset") m.offset = v;
              else if (k == "Rotation") m.rotation = v;
              else {
                // Turn the mapping itself about its own axes, degrees.
                auto spin = [](Vec3& a, Vec3& b, double deg) {
                  double q = deg * kPi / 180, cs = std::cos(q), sn = std::sin(q);
                  Vec3 x = a * cs + b * sn, y = b * cs - a * sn;
                  a = x, b = y;
                };
                Vec3 x = m.frame.xAxis, y = m.frame.yAxis, z = m.frame.normal();
                spin(y, z, v.x), spin(z, x, v.y), spin(x, y, v.z);
                m.frame.xAxis = x, m.frame.yAxis = y;
              }
              mapping::setChannel(c.doc(), id, m);
            }
          }});
  {
    InputSpec seams = objs("Edges to cut along (none = " AK_APP_NAME " chooses)", nullptr, 0);
    seams.filter = isCurve;
    seams.acceptEdges = true;
    add(r, {"Unwrap", {}, "Cut parts along seams and lay their faces flat for a texture", group, Persona::All,
            {objs("Parts", cuttable), seams, choice("Method", {"AsRigidAsPossible", "Conformal"}, "AsRigidAsPossible"), channelInput(),
             choice("Several parts: each a picture of its own, or all on one", {"Each", "Together"}, "Each"), num("Sharp angle: cut where faces turn more than this", "35"),
             sized(num("Room between the pieces", "5"))},
            [](CommandContext& c) {
              std::map<ObjectId, std::vector<int>> cut;
              if (c.has(1))
                for (auto e : c.objects(1))
                  if (isEdgeRef(e)) cut[refObject(e)].push_back(refEdge(e));
              const int ch = channelOf(c, 3);
              const auto ids = c.objects(0);
              const bool together = ids.size() > 1 && c.text(4) == "Together";
              std::vector<std::shared_ptr<UvLayout>> made;
              for (auto id : ids) {
                unwrap::Options o;
                o.method = c.text(2) == "Conformal" ? unwrap::Method::Conformal : unwrap::Method::AsRigidAsPossible;
                o.seams = cut[id];
                o.automatic = o.seams.empty();
                o.sharpAngle = std::clamp(c.number(5), 1.0, 180.0), o.gapMm = std::max(c.number(6), 0.0);
                made.push_back(std::make_shared<UvLayout>(unwrap::run(c.doc().get(id)->shape, o)));
              }
              if (together) {
                std::vector<UvLayout*> all;
                double size = 0;
                for (auto& l : made) all.push_back(l.get()), size = std::hypot(size, l->mmPerUnit);
                unwrap::packTogether(all, std::clamp(std::max(c.number(6), 0.0) / std::max(size, 1e-9), 0.0005, 0.02));
              }
              for (std::size_t i = 0; i < ids.size(); ++i) {
                auto& l = made[i];
                auto q = unwrap::quality(c.doc().get(ids[i])->shape, *l);
                std::set<int> islands;
                for (auto& f : l->faces) islands.insert(f.island);
                c.print("Unwrapped #" + std::to_string(ids[i]) + ": " + std::to_string(islands.size()) + " piece(s), one picture is " + fmt(l->mmPerUnit, l->mmPerUnit < 10 ? 3 : 0) +
                        " " + unitName(c.doc().state().units) + " wide, largest stretch " + fmt((q.stretch - 1) * 100, 1) + " %");
                if (q.stretch > 3 && !cut[ids[i]].empty()) c.print("The edges picked do not open #" + std::to_string(ids[i]) + " enough to lie flat: a tube needs a cut along it, a closed shape one round it");
                setLayout(c, ids[i], ch, l);
              }
              if (together) c.resultMessage = std::to_string(ids.size()) + " parts share one picture";
            }});
  }
  add(r, {"PackTextures", {"PackSubDFaces"}, "Give every face its own part of the picture", group, Persona::All, {objs("Parts", cuttable), channelInput()},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto shape = c.doc().get(id)->shape;
              unwrap::Options o;
              if (auto t = mesh::topologyOf(shape)) {
                for (std::size_t i = 1; i <= t->edges.size(); ++i) o.seams.push_back(int(i));
              } else {
                TopTools_IndexedMapOfShape edges;
                TopExp::MapShapes(shape, TopAbs_EDGE, edges);
                for (int i = 1; i <= edges.Extent(); ++i) o.seams.push_back(i);
              }
              setLayout(c, id, channelOf(c, 1), std::make_shared<UvLayout>(unwrap::run(shape, o)));
            }
          }});
  add(r, {"UnpackTextures", {}, "Every face shows the whole picture again", group, Persona::All, {objs("Parts", cuttable), channelInput()},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              TextureMapping m;
              m.channel = channelOf(c, 1);
              mapping::setChannel(c.doc(), id, m);
            }
          }});
  // These need a viewport or a window; the app runs them itself.
  for (auto [n, h] : {std::pair{"MappingWidget", "Show the handles of the selected objects' texture mapping"},
                      std::pair{"MappingWidgetOff", "Hide the texture mapping handles"},
                      std::pair{"UVEditor", "Open the editor for unwrapped textures"}})
    add(r, {n, {}, h, group, Persona::All, {}, [](CommandContext&) { throw GeometryError("this works in the app"); }});
}

}  // namespace ak
