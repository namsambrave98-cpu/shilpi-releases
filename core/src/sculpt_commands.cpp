// The sculpt tools that work on whole meshes, as commands: they can be typed, scripted, and called
// by an AI as well as pressed in the Sculpt panel.
#include <akriti/sculpt/bridge.hpp>
#include <akriti/sculpt/session.hpp>

#include "mesh_cmd.hpp"

#include <cmath>

namespace ak {

using namespace meshcmd;

namespace {

Vec3 middle(const std::vector<MeshPtr>& parts) {
  BBox b;
  for (auto& m : parts)
    for (auto& p : m->v) b.add(p);
  return b.valid() ? b.center() : Vec3{};
}

void say(CommandContext& c, const sculpt::TriMesh& m) { c.resultMessage = sculpt::report(m).text(); }

// Puts a sculpted mesh back. Where only points moved, it keeps its faces as they were, quads too, so that a
// sculpt of it that is open keeps its levels.
void putBack(CommandContext& c, ObjectId id, const Mesh& was, const sculpt::TriMesh& before, const std::vector<int>& pointOf, const sculpt::TriMesh& now, const Vec3& o) {
  const bool same = now.t == before.t && now.v.size() == before.v.size();
  replaceMesh(c, id, same ? sculpt::moved(was, before, now.v, pointOf, o) : sculpt::toMesh(now, o));
}

// Each picked mesh by itself.
void each(CommandContext& c, const std::function<sculpt::TriMesh(const sculpt::TriMesh&)>& f) {
  std::string note;
  for (auto id : c.a().objects("obj")) {
    const auto m = meshOf(c.doc(), id);
    const Vec3 o = middle({m});
    std::vector<int> pointOf;
    const auto in = sculpt::fromMesh(*m, o, &pointOf);
    const auto out = f(in);
    if (out.t.empty()) throw GeometryError("nothing would be left of the mesh");
    putBack(c, id, *m, in, pointOf, out, o);
    note = sculpt::report(out).text();
  }
  c.resultMessage = note;
}

}  // namespace

namespace {
int axisOf(const std::string& a) {
  if (a.empty() || (a.size() == 1 && std::string("XxYyZz").find(a[0]) != std::string::npos)) return a.empty() || a[0] == 'X' || a[0] == 'x' ? 0 : a[0] == 'Y' || a[0] == 'y' ? 1 : 2;
  throw GeometryError("Axis is X, Y or Z");
}
}  // namespace

void registerSculptCommands(CommandRegistry& r) {
  // The plane goes through the world origin, as the axes do.
  auto mirror = [](CommandContext& c, const std::function<sculpt::TriMesh(const sculpt::TriMesh&, int, float)>& f) {
    const int axis = axisOf(c.a().opt("Axis"));
    for (auto id : c.a().objects("obj")) {
      const auto m = meshOf(c.doc(), id);
      const Vec3 o = middle({m});
      const auto out = f(sculpt::fromMesh(*m, o), axis, float(-(axis == 0 ? o.x : axis == 1 ? o.y : o.z)));
      if (out.t.empty()) throw GeometryError("nothing is on that side");
      replaceMesh(c, id, sculpt::toMesh(out, o));
      say(c, out);
    }
  };
  add(r, flow({"MirrorAndWeld", {}, "Add the mirror image of meshes across a world plane and join the two", "Mesh", Persona::All, {keyed(meshes(), "obj")},
               [mirror](CommandContext& c) { mirror(c, [](const sculpt::TriMesh& m, int a, float at) { return sculpt::mirrorWeld(m, a, at); }); }},
              {Opt::text("Axis", "X")}));
  add(r, flow({"Symmetrize", {}, "Mirror one side of meshes over the other, across a world plane", "Mesh", Persona::All, {keyed(meshes(), "obj")},
               [mirror](CommandContext& c) {
                 const bool positive = c.a().on("KeepPositive");
                 mirror(c, [&](const sculpt::TriMesh& m, int a, float at) { return sculpt::symmetrize(m, a, at, positive); });
               }},
              {Opt::text("Axis", "X"), Opt::toggle("KeepPositive", true)}));
  add(r, flow({"DeformMesh", {}, "Smooth, polish, inflate, roughen, bend, twist, taper or stretch meshes", "Mesh", Persona::All, {keyed(meshes(), "obj")},
               [](CommandContext& c) {
                 sculpt::FormChange change;
                 const std::string form = c.a().opt("Form");
                 int f = 0;
                 while (f < int(sculpt::Form::Count) && form != sculpt::formName(sculpt::Form(f))) ++f;
                 if (f == int(sculpt::Form::Count)) throw GeometryError("Form is Smooth, Relax, Inflate, Polish, PolishByFeatures, Sharpen, Noise, Bend, Twist, Taper or Stretch");
                 change.form = sculpt::Form(f);
                 change.amount = float(c.a().num("Amount", 50) / 100);
                 change.axis = axisOf(c.a().opt("Axis"));
                 each(c, [&](const sculpt::TriMesh& m) {
                   sculpt::Session s(m);
                   s.deform(change);
                   return s.mesh();
                 });
               }},
              {Opt::text("Form", "Smooth"), Opt::number("Amount", "50"), Opt::text("Axis", "Z")}));
  // What the hand does on the screen, given by places: for scripts and AI.
  add(r, flow({"SculptStroke", {}, "One sculpt brush stroke over a mesh, along points on or near it (Clay, Move, Inflate, Smooth and the other brushes)", "Mesh", Persona::All,
               {keyed(obj1("Mesh to sculpt", isMesh), "obj"), keyed(pts("Points the brush goes along", 1), "pts")},
               [](CommandContext& c) {
                 sculpt::BrushSettings b;
                 int n = 0;
                 std::string all;
                 const std::string name = c.a().opt("Brush");
                 for (; n < int(sculpt::Brush::Count) && name != sculpt::brushName(sculpt::Brush(n)); ++n) all += (n ? ", " : "") + std::string(sculpt::brushName(sculpt::Brush(n)));
                 if (n == int(sculpt::Brush::Count) || sculpt::Brush(n) == sculpt::Brush::Morph) throw GeometryError("Brush is one of " + all);
                 b.brush = sculpt::Brush(n);
                 const ObjectId id = c.a().objects("obj").front();
                 const auto m = meshOf(c.doc(), id);
                 const Vec3 o = middle({m});
                 std::vector<int> pointOf;
                 const auto in = sculpt::fromMesh(*m, o, &pointOf);
                 sculpt::Session s(in);
                 const double radius = c.a().num("Radius", 0), strength = c.a().num("Strength", 25), detail = c.a().num("Detail", 0);
                 if (!(radius >= 0) || !(strength > 0 && strength <= 100) || !(detail >= 0)) throw GeometryError("Radius and Detail are lengths, Strength goes from 1 to 100");
                 b.radius = radius > 0 ? float(radius) : s.box().diagonal() / 12;
                 b.intensity = float(strength / 100);
                 b.subtract = c.a().on("Subtract");
                 sculpt::Symmetry sym;
                 for (char a : c.a().opt("Mirror")) (a == 'X' || a == 'x' ? sym.x : a == 'Y' || a == 'y' ? sym.y : sym.z) |= std::string("XYZxyz").find(a) != std::string::npos;
                 std::vector<sculpt::V3> way;
                 for (auto& p : c.a().points("pts")) way.push_back({float(p.x - o.x), float(p.y - o.y), float(p.z - o.z)});
                 float length = 0;
                 for (std::size_t i = 1; i < way.size(); ++i) length += (way[i] - way[i - 1]).length();
                 const float gap = std::max(b.radius * 0.15f, length / 2000);
                 // The nearest place of the surface, and which way is out there.
                 const std::vector<sculpt::V3> normals = sculpt::vertexNormals(s.mesh());
                 const std::vector<sculpt::V3> began = s.positions();
                 const bool pulls = sculpt::grabs(b.brush) || b.brush == sculpt::Brush::SnakeHook || b.brush == sculpt::Brush::Nudge;
                 auto onSurface = [&](const sculpt::V3& p, sculpt::V3& out) {
                   std::size_t at = 0;
                   float best = 1e30f;
                   for (std::size_t i = 0; i < began.size(); ++i)
                     if (const float d = (began[i] - p).length2(); d < best) best = d, at = i;
                   out = at < normals.size() ? normals[at].normalized() : sculpt::V3{0, 0, 1};
                   sculpt::Hit h;
                   const float reach = std::sqrt(best) + b.radius;
                   if (s.raycast(p + out * reach, -out, h) && h.t < 3 * reach) return h.point;
                   return began[at];
                 };
                 s.beginStroke(b, sym, {detail > 0, float(detail)});
                 sculpt::V3 out, start = onSurface(way.front(), out), last = way.front();
                 s.dab({start, out, {}, {0, 0, 1}, 0, 1, 1});
                 for (std::size_t i = 1; i < way.size(); ++i) {
                   const sculpt::V3 along = way[i] - way[i - 1];
                   const int steps = std::max(1, int(std::ceil(along.length() / gap)));
                   for (int k = 1; k <= steps; ++k) {
                     const sculpt::V3 p = way[i - 1] + along * (float(k) / float(steps));
                     sculpt::Dab d;
                     if (sculpt::grabs(b.brush)) d.centre = start, d.view = out, d.drag = p - way.front();
                     else if (pulls) d.centre = start + (p - way.front()), d.view = out, d.drag = p - last;
                     else d.centre = onSurface(p, d.view);
                     s.dab(d);
                     last = p;
                   }
                 }
                 s.endStroke();
                 const auto done = s.mesh();
                 putBack(c, id, *m, in, pointOf, done, o);
                 say(c, done);
               }},
              {Opt::text("Brush", "Clay"), Opt::number("Radius", "0").as("Radius (0: a twelfth of the mesh)"), Opt::number("Strength", "25"), Opt::toggle("Subtract", false),
               Opt::text("Mirror", ""), Opt::number("Detail", "0").as("Detail: edge length kept under the brush (0: faces stay)")}));
  add(r, flow({"DynaMesh", {}, "Make meshes again as even quads, joining overlapping parts into one (ZBrush DynaMesh)", "Mesh", Persona::All,
               {keyed(meshes("Meshes to DynaMesh into one"), "obj")}, [](CommandContext& c) {
                 const auto ids = c.a().objects("obj");
                 std::vector<MeshPtr> parts;
                 for (auto id : ids) parts.push_back(meshOf(c.doc(), id));
                 const Vec3 o = middle(parts);
                 std::vector<sculpt::TriMesh> tm;
                 for (auto& p : parts) tm.push_back(sculpt::fromMesh(*p, o));
                 std::vector<const sculpt::TriMesh*> ptr;
                 for (auto& t : tm) ptr.push_back(&t);
                 sculpt::DynaMeshOptions opt;
                 opt.resolution = int(c.a().num("Resolution", 256));
                 opt.project = c.a().on("Project");
                 opt.keep.sharp = c.a().on("KeepSharpEdges");
                 opt.keep.angle = float(c.a().num("SharperThan", 30));
                 opt.closeHoles = c.a().on("CloseHoles");
                 const double extra = c.a().num("ExtraDetail", 0);
                 if (opt.resolution < 16 || opt.resolution > sculpt::kMaxResolution) throw GeometryError("Resolution goes from 16 to 4096");
                 if (!(opt.keep.angle > 0 && opt.keep.angle < 180)) throw GeometryError("SharperThan goes from 0 to 180 degrees");
                 if (!(extra >= 0 && extra <= 100)) throw GeometryError("ExtraDetail goes from 0 to 100");
                 opt.detail = sculpt::extraDetail(float(extra));
                 const auto out = sculpt::dynamesh(sculpt::join(ptr), opt);
                 if (out.t.empty()) throw GeometryError("there is no volume to remake");
                 replaceMesh(c, ids.front(), sculpt::toMesh(out, o));
                 for (std::size_t i = 1; i < ids.size(); ++i) c.doc().remove(refObject(ids[i]));
                 say(c, out);
               }},
              {Opt::number("Resolution", "256"), Opt::toggle("Project", true), Opt::toggle("KeepSharpEdges", true), Opt::number("SharperThan", "30"),
               Opt::toggle("CloseHoles", false), Opt::number("ExtraDetail", "0")}));
  add(r, flow({"ZRemesher", {}, "Remesh to four-sided faces that run along the form and keep its folds", "Mesh", Persona::All, {keyed(meshes(), "obj")},
               [](CommandContext& c) {
                 sculpt::RemeshOptions opt;
                 const double faces = c.a().num("TargetFaces", 5000);
                 if (faces < 4 || faces > 4e6) throw GeometryError("TargetFaces goes from 4 to 4000000");
                 opt.target = std::size_t(faces * (c.a().on("Quads") ? 2 : 1));
                 opt.quads = c.a().on("Quads");
                 opt.sharpAngle = float(c.a().num("KeepFoldsSharperThan", 40));
                 const double adapt = c.a().num("AdaptiveSize", 0);
                 if (!(adapt >= 0 && adapt <= 100)) throw GeometryError("AdaptiveSize goes from 0 to 100");
                 opt.adapt = float(adapt / 100);
                 each(c, [&](const sculpt::TriMesh& m) { return opt.quads ? sculpt::quadFlow(m, opt) : sculpt::remesh(m, opt); });
               }},
              {Opt::number("TargetFaces", "5000"), Opt::toggle("Quads", true), Opt::number("KeepFoldsSharperThan", "40"), Opt::number("AdaptiveSize", "0")}));
  add(r, flow({"DecimationMaster", {"Decimate"}, "Fewer triangles with the least change of form", "Mesh", Persona::All, {keyed(meshes(), "obj")},
               [](CommandContext& c) {
                 const double pct = c.a().num("Percent", 20);
                 if (!(pct > 0 && pct <= 100)) throw GeometryError("Percent goes from 0 to 100");
                 const bool border = c.a().on("KeepBorder");
                 each(c, [&](const sculpt::TriMesh& m) {
                   sculpt::DecimateOptions opt;
                   opt.target = std::size_t(std::llround(double(m.t.size()) * pct / 100));
                   opt.keepBorder = border;
                   return sculpt::decimate(m, opt);
                 });
               }},
              {Opt::number("Percent", "20").as("Percent of triangles to keep"), Opt::toggle("KeepBorder", true)}));
  add(r, flow({"DivideMesh", {}, "Every face into four, rounding the form (ZBrush Divide)", "Mesh", Persona::All, {keyed(meshes(), "obj")},
               [](CommandContext& c) {
                 const bool smooth = c.a().on("Smooth");
                 each(c, [&](const sculpt::TriMesh& m) {
                   if (m.t.size() * 4 > sculpt::kMaxTriangles) throw GeometryError("the mesh has too many triangles to divide again");
                   sculpt::TriMesh out = m;
                   sculpt::divide(out, smooth);
                   return out;
                 });
               }},
              {Opt::toggle("Smooth", true)}));
}

}  // namespace ak
