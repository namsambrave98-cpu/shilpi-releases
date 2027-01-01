// Reverse engineering commands: mesh doctor, contour lines, patch network, surfaces, deviation.
#include "mesh_cmd.hpp"

#include <akriti/reverse.hpp>

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>

namespace ak {

using namespace meshcmd;

namespace {

// Laying patches needs a sound mesh: a faulty one is mended on a copy first.
Mesh sound(CommandContext& c, const Mesh& m) {
  if (reverse::examine(m).problems() == 0) return m;
  std::string done;
  Mesh fixed = reverse::repair(m, reverse::beforeSurfaces(m), &done);
  c.print("Mesh doctor (on a copy): " + done);
  return fixed;
}

InputSpec windowed(InputSpec s) {
  s.window = true;
  return s;
}

ObjectId addMeshObject(CommandContext& c, Mesh m, const std::string& name, const std::string& layer, Color color) {
  Object o;
  o.shape = mesh::toShape(std::move(m));
  o.names = nameFresh(o.shape, nextTag("reverse"));
  o.name = name;
  if (!layer.empty()) o.layer = c.doc().addLayer(layer, color);
  else o.layer = c.doc().state().currentLayer;
  const ObjectId id = c.doc().add(std::move(o));
  c.created.push_back(id);
  return id;
}

void hide(CommandContext& c, ObjectId id) {
  Object o = *c.doc().get(id);
  if (o.hidden) return;
  o.hidden = 1;
  c.doc().replace(id, o);
}

void addSurfaces(CommandContext& c, ObjectId from, reverse::Result r, double tolerance, bool hideMesh) {
  if (r.patches > 0) reverse::measure(*meshOf(c.doc(), from), r, tolerance);
  NamedShape s;
  s.shape = r.shape;
  s.names = nameFresh(s.shape, nextTag("reverse"));
  const std::string name = c.doc().get(from)->name;
  c.addResult(s, name.empty() ? "" : name + " surfaces");
  if (hideMesh) hide(c, from);
  const std::string report = r.summary(tolerance);
  c.print(report);
  c.resultMessage = report;
}

reverse::Progress say(CommandContext& c) {
  return [&c](const std::string& s) {
    if (!s.empty()) c.print(s);
  };
}

}  // namespace

void registerReverseCommands(CommandRegistry& r) {
  add(r, flow({"MeshDoctor", {}, "Find what is wrong with a mesh (holes, pinched edges, spikes, crossing faces) and mend it", "Mesh", Persona::Model,
               {windowed(meshes("Meshes to examine"))},
               [](CommandContext& c) {
                 auto a = c.a();
                 std::string all;
                 for (auto ref : a.objects("a0")) {
                   const ObjectId id = refObject(ref);
                   const auto m = meshOf(c.doc(), id);
                   const reverse::Health before = reverse::examine(*m);
                   std::string report = "Before: " + before.describe();
                   if (a.opt("Do") != "Examine" && before.problems() > 0) {
                     reverse::Repairs how;
                     how.holes = a.on("FillHoles");
                     how.spikes = a.on("Spikes");
                     how.crossing = a.on("CrossingFaces");
                     how.smallShells = a.on("SmallPieces");
                     how.closeGaps = a.num("CloseGaps", 0);
                     std::string done;
                     Mesh fixed = reverse::repair(*m, how, &done);
                     const reverse::Health after = reverse::examine(fixed);
                     report += "\nMended: " + done + "\nAfter: " + after.describe();
                     replaceMesh(c, id, std::move(fixed));
                   }
                   c.created.push_back(id);
                   c.print(report);
                   all += (all.empty() ? "" : "\n") + report;
                 }
                 c.resultMessage = all;
               }},
              {Opt::list("Do", {"Repair", "Examine"}, "Repair"), Opt::toggle("FillHoles", true).as("Fill holes"), Opt::toggle("Spikes", true).as("Flatten spikes"),
               Opt::toggle("CrossingFaces", true).as("Cut out crossing faces"), Opt::toggle("SmallPieces", true).as("Remove small loose pieces"),
               Opt::number("CloseGaps", "0").as("Weld points closer than (mm)")}));

  add(r, flow({"DetectContours", {}, "Draw a mesh's main edges and crest lines as curves", "Mesh", Persona::Model, {windowed(meshes())},
               [](CommandContext& c) {
                 auto a = c.a();
                 std::size_t folds = 0, ridges = 0;
                 for (auto ref : a.objects("a0")) {
                   const auto m = meshOf(c.doc(), refObject(ref));
                   const auto k = reverse::contours(*m, a.num("FoldAngle", 35), a.num("Sensitivity", 0.5));
                   auto draw = [&](const std::vector<std::vector<Vec3>>& lines, const char* layer, Color color) {
                     if (lines.empty()) return;
                     const LayerId on = c.doc().addLayer(layer, color);
                     for (auto l : lines) {
                       const bool ring = l.size() > 3 && (l.front() - l.back()).length() < 1e-9;
                       if (ring) l.pop_back();
                       if (l.size() < 2) continue;
                       Object o;
                       const auto s = geom::polyline(l, ring);
                       o.shape = s.shape;
                       o.names = nameFresh(o.shape, nextTag("contour"));
                       o.layer = on;
                       c.created.push_back(c.doc().add(std::move(o)));
                     }
                   };
                   draw(k.edges, "Contour edges", {230, 60, 40});
                   draw(k.ridges, "Contour crests", {240, 160, 30});
                   folds += k.edges.size(), ridges += k.ridges.size();
                 }
                 c.resultMessage = count(folds, "edge line") + " and " + count(ridges, "crest line");
               }},
              {Opt::number("FoldAngle", "35").as("Edge: fold sharper than (degrees)"), Opt::number("Sensitivity", "0.5").as("Crest lines (0 = few, 1 = many)")}));

  add(r, flow({"ReverseEstimate", {}, "Say what a tolerance asks of a mesh: patches, control points and grid", "Analyze", Persona::Model,
               {windowed(meshes())},
               [](CommandContext& c) {
                 auto a = c.a();
                 std::string all;
                 for (auto ref : a.objects("a0")) {
                   const auto e = reverse::estimate(*meshOf(c.doc(), refObject(ref)), a.num("Tolerance", 0));
                   const std::string line = "Tolerance " + fmt(e.tolerance) + " mm: about " + std::to_string(e.patches) + " patches, " +
                                            std::to_string(e.control) + " control points a side, grid " + std::to_string(e.resolution);
                   c.print(line);
                   all += (all.empty() ? "" : "\n") + line;
                 }
                 c.resultMessage = all;
               }},
              {Opt::number("Tolerance", "0").as("Stay within (mm, 0 = by size)")}));

  add(r, flow({"ConstructGrids", {}, "Lay a grid on every patch of a network, to check before surfacing; tangled cells show red", "Mesh", Persona::Model,
               {obj1("Mesh", isMesh), windowed(obj1("Patch network", isMesh))},
               [](CommandContext& c) {
                 auto a = c.a();
                 const ObjectId mesh = refObject(a.object("a0")), net = refObject(a.object("a1"));
                 if (mesh == net) throw GeometryError("pick the mesh first, then its patch network");
                 auto g = reverse::grid(*meshOf(c.doc(), mesh), *meshOf(c.doc(), net), int(a.num("Resolution", 0)), say(c));
                 const int res = g.resolution;
                 const auto tangled = g.tangled;
                 addMeshObject(c, std::move(g.mesh), "Patch grid", "Patch grid", {120, 170, 215});
                 c.resultMessage = "grid of " + std::to_string(res) + " x " + std::to_string(res) + " on each patch" +
                                   (tangled ? ", " + count(tangled, "tangled cell") + " in red: move the network's points there or use more patches" : ", none tangled");
                 c.print(c.resultMessage);
               }},
              {Opt::number("Resolution", "0").as("Grid points along a patch side (0 = auto)")}));

  add(r, flow({"ConstructPatches", {}, "Lay a network of four-sided patches over a mesh, to check or edit before surfacing", "Mesh", Persona::Model,
               {windowed(meshes())},
               [](CommandContext& c) {
                 auto a = c.a();
                 reverse::LayoutOptions o;
                 o.patches = int(a.num("Patches", 0));
                 o.tolerance = a.num("Tolerance", 0);
                 o.foldAngle = a.num("FoldAngle", 35);
                 o.follow = a.num("FollowForm", 0.4);
                 std::size_t n = 0;
                 for (auto ref : a.objects("a0")) {
                   const auto m = meshOf(c.doc(), refObject(ref));
                   Mesh net = reverse::layout(sound(c, *m), o, say(c));
                   n += net.f.size();
                   addMeshObject(c, std::move(net), "Patch network", "Patch network", {30, 150, 230});
                 }
                 c.resultMessage = count(n, "patch", "patches") + ". Move its vertices if you like, then run FitSurfaces.";
               }},
              {Opt::number("Patches", "0").as("About how many patches (0 = auto)"), Opt::number("Tolerance", "0").as("For a tolerance of (mm, 0 = by size)"),
               Opt::number("FollowForm", "0.4").as("Smaller patches where it bends (0 = all alike, 1 = most)"),
               Opt::number("FoldAngle", "35").as("Keep edges sharper than (degrees)")}));

  add(r, flow({"FitSurfaces", {}, "Fit smooth surfaces to a mesh over a patch network, within a tolerance", "Mesh", Persona::Model,
               {obj1("Mesh", isMesh), windowed(obj1("Patch network", isMesh))},
               [](CommandContext& c) {
                 auto a = c.a();
                 const ObjectId mesh = refObject(a.object("a0")), net = refObject(a.object("a1"));
                 if (mesh == net) throw GeometryError("pick the mesh first, then its patch network");
                 reverse::FitOptions o;
                 o.tolerance = a.num("Tolerance", 0);
                 o.control = int(a.num("Detail", 0));
                 o.maxControl = int(a.num("MaxDetail", 0));
                 o.outliers = a.num("Outliers", 0.5);
                 o.adaptive = a.opt("Method") != "Constant";
                 o.tangent = a.opt("Continuity") != "Position";
                 o.join = a.on("Join") ? 2.5 : 0;
                 o.memory = a.num("Memory", 0) * 1e9;
                 o.fairness = a.num("Smoothness", 0.3);
                 o.foldAngle = a.num("FoldAngle", 35);
                 const auto res = reverse::fit(sound(c, *meshOf(c.doc(), mesh)), *meshOf(c.doc(), net), o, say(c));
                 const double tol = o.tolerance > 0 ? o.tolerance : reverse::estimate(*meshOf(c.doc(), mesh)).tolerance;
                 addSurfaces(c, mesh, res, tol, a.on("HideMesh"));
                 hide(c, net);
               }},
              {Opt::number("Tolerance", "0").as("Stay within (mm, 0 = by size)"), Opt::list("Method", {"Adaptive", "Constant"}, "Adaptive").as("Fitting"),
               Opt::number("Detail", "0").as("Control points per patch side (0 = auto)"), Opt::number("MaxDetail", "0").as("Most control points per side (0 = no limit)"),
               Opt::number("Outliers", "0.5").as("Stray points to ignore (% of points)"),
               Opt::toggle("Join", true).as("Join patches into as few surfaces as possible"), Opt::number("Memory", "0").as("Most memory (GB, 0 = 4)"), Opt::number("Smoothness", "0.3").as("Surface tension"),
               Opt::list("Continuity", {"Tangent", "Position"}, "Tangent").as("Between patches"),
               Opt::number("FoldAngle", "35").as("Sharp borders over folds of (degrees)"), Opt::toggle("HideMesh", true).as("Hide the mesh")}));

  add(r, flow({"AutoSurface", {"MeshToSurfaces"}, "Turn an organic mesh (sculpture, scan) into a smooth polysurface within a tolerance, ready for STEP", "Mesh",
               Persona::Model, {windowed(meshes())},
               [](CommandContext& c) {
                 auto a = c.a();
                 reverse::AutoOptions o;
                 o.fit.tolerance = a.num("Tolerance", 0);
                 o.layout.patches = int(a.num("Patches", 0));
                 o.maxPatches = int(a.num("MaxPatches", 0));
                 o.fit.control = int(a.num("Detail", 0));
                 o.layout.follow = a.num("FollowForm", 0.4);
                 o.fit.join = a.on("Join") ? 2.5 : 0;
                 o.fit.memory = a.num("Memory", 0) * 1e9;
                 o.fit.adaptive = a.opt("Method") != "Constant";
                 if (a.opt("Method") == "Old") o.engine = reverse::AutoOptions::Engine::Old;
                 o.fit.tangent = a.opt("Continuity") != "Position";
                 o.fit.foldAngle = o.layout.foldAngle = a.num("FoldAngle", 35);
                 o.fit.fairness = a.num("Smoothness", 0.3);
                 o.fit.outliers = a.num("Outliers", 0.5);
                 for (auto ref : a.objects("a0")) {
                   const ObjectId id = refObject(ref);
                   Mesh m = *meshOf(c.doc(), id);
                   if (a.on("RepairFirst") && reverse::examine(m).problems() > 0) {
                     std::string done;
                     auto how = reverse::beforeSurfaces(m);
                     // the scan engine follows crossing faces as they are: cut out and filled flat they leave a mark
                     if (reverse::takesScanEngine(m, o)) how.crossing = false;
                     m = reverse::repair(m, how, &done);
                     c.print("Mesh doctor: " + done);
                   }
                   const auto res = reverse::autoSurface(m, o, say(c));
                   const double tol = o.fit.tolerance > 0 ? o.fit.tolerance : reverse::estimate(m).tolerance;
                   addSurfaces(c, id, res, tol, a.on("HideMesh"));
                 }
               }},
              {Opt::number("Tolerance", "0").as("Stay within (mm, 0 = by size)"), Opt::number("Patches", "0").as("Patches to start with (0 = auto)"),
               Opt::number("MaxPatches", "0").as("Most patches (0 = no limit)"), Opt::list("Method", {"Adaptive", "Constant", "Old"}, "Adaptive").as("Fitting"),
               Opt::number("Outliers", "0.5").as("Stray points to ignore (% of points)"),
               Opt::number("Detail", "0").as("Control points per patch side (0 = auto)"), Opt::toggle("Join", true).as("Join patches into as few surfaces as possible"),
               Opt::number("FollowForm", "0.4").as("Smaller patches where it bends (0 = all alike, 1 = most)"), Opt::number("Memory", "0").as("Most memory (GB, 0 = 4)"),
               Opt::list("Continuity", {"Tangent", "Position"}, "Tangent").as("Between patches"), Opt::number("Smoothness", "0.3").as("Surface tension"),
               Opt::number("FoldAngle", "35").as("Keep edges sharper than (degrees)"), Opt::toggle("RepairFirst", true).as("Mend the mesh first"),
               Opt::toggle("HideMesh", true).as("Hide the mesh")}));

  add(r, flow({"ExactSurface", {}, "Turn a mesh of a machined part into exact planes, cylinders, cones, spheres and tori", "Mesh", Persona::Model,
               {windowed(meshes())},
               [](CommandContext& c) {
                 auto a = c.a();
                 reverse::ExactOptions o;
                 o.tolerance = a.num("Tolerance", 0);
                 o.foldAngle = a.num("FoldAngle", 30);
                 for (auto ref : a.objects("a0")) {
                   const ObjectId id = refObject(ref);
                   const auto m = meshOf(c.doc(), id);
                   const auto res = reverse::exact(*m, o, say(c));
                   const double tol = o.tolerance > 0 ? o.tolerance : std::max(mesh::box(*m).diagonal() / 2000, 1e-5);
                   addSurfaces(c, id, res, tol, a.on("HideMesh"));
                 }
               }},
              {Opt::number("Tolerance", "0").as("Stay within (mm, 0 = by size)"), Opt::number("FoldAngle", "30").as("Edges are folds sharper than (degrees)"),
               Opt::toggle("HideMesh", true).as("Hide the mesh")}));

  add(r, flow({"SurfaceDeviation", {}, "Colour a mesh by how far it lies from the surfaces made of it", "Analyze", Persona::Model,
               {obj1("Mesh", isMesh), windowed(objs("Surfaces to compare with", hasFaces))},
               [](CommandContext& c) {
                 auto a = c.a();
                 const double tol = a.num("Tolerance", 1);
                 if (!(tol > 0)) throw GeometryError("the tolerance must be more than zero");
                 const ObjectId id = refObject(a.object("a0"));
                 const auto m = meshOf(c.doc(), id);
                 BRep_Builder b;
                 TopoDS_Compound all;
                 b.MakeCompound(all);
                 for (auto s : a.objects("a1")) b.Add(all, c.doc().get(refObject(s))->shape);
                 std::vector<double> at;
                 double over = 0;
                 const auto d = reverse::deviation(*m, all, tol, &at, &over);
                 for (auto& band : reverse::deviationBands(*m, at, tol)) {
                   const ObjectId shown = addMeshObject(c, std::move(band.mesh), band.name, "Deviation", {160, 160, 160});
                   Object copy = *c.doc().get(shown);
                   copy.color = band.color;
                   copy.userText["Deviation"] = band.name;  // shown without the mesh's wires over it
                   c.doc().replace(shown, copy);
                 }
                 hide(c, id);
                 c.resultMessage = d.describe(tol) + ". Blue to green is well within, yellow is near the limit, orange and red are over.";
                 c.print(c.resultMessage);
               }},
              {Opt::number("Tolerance", "1").as("Limit (mm)")}));
}

}  // namespace ak
