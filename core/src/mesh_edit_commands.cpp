// Mesh commands, part two: welding, repair, single faces, edges and vertices, taking parts out,
// selecting, colours. Names and prompts follow McNeel's public command help; the workings are
// Akriti's own.
#include "mesh_cmd.hpp"

#include <algorithm>
#include <map>
#include <random>
#include <set>

namespace ak {

using namespace meshcmd;
using Part = InputSpec::MeshPart;

namespace {

// Commands that change each picked mesh in place.
using Change = std::function<Mesh(const Mesh&, const Answers&, std::string& note)>;
void change(CommandRegistry& r, const std::string& name, std::vector<std::string> aliases, const std::string& help, std::vector<InputSpec> more, std::vector<Opt> opts,
            Change fn) {
  std::vector<InputSpec> in{keyed(meshes(), "obj")};
  in.insert(in.end(), more.begin(), more.end());
  add(r, flow({name, std::move(aliases), help, "Mesh", Persona::All, std::move(in), [fn](CommandContext& c) {
                 auto a = c.a();
                 std::string note;
                 for (auto id : a.objects("obj")) replaceMesh(c, id, fn(*meshOf(c.doc(), id), a, note));
                 c.resultMessage = note;
               }},
              std::move(opts)));
}
// Commands that work on picked faces, edges or vertices.
using PartChange = std::function<Mesh(const Mesh&, const std::vector<int>&)>;
void partChange(CommandRegistry& r, const std::string& name, const std::string& help, const std::string& prompt, Part p, bool many, PartChange fn) {
  add(r, {name, {}, help, "Mesh", Persona::All, {parts(prompt, p, many)}, [fn](CommandContext& c) {
            for (auto& [id, k] : byObject(c.objects(0))) replaceMesh(c, id, fn(*meshOf(c.doc(), id), k));
          }});
}

void extract(CommandContext& c, ObjectId id, const std::vector<int>& faces, bool copy) {
  if (faces.empty()) return;
  auto m = meshOf(c.doc(), id);
  std::set<int> on(faces.begin(), faces.end());
  if (on.size() >= m->f.size()) {
    if (copy) addLike(c, id, mesh::toShape(*m));
    return;
  }
  addLike(c, id, mesh::toShape(mesh::withFaces(*m, faces)));
  if (!copy) replaceMesh(c, id, mesh::withoutFaces(*m, faces));
}

// ---- by a measure: area, shape, edge length, slope ---------------------------------------------------

struct Measure {
  const char* suffix;
  const char* what;
  mesh::By by;
  const char *lowPrompt, *highPrompt, *low, *high;
};
const Measure kMeasures[] = {
    {"ByArea", "with an area in a range", mesh::By::Area, "Smallest area", "Largest area", "0", "1"},
    {"ByAspectRatio", "that are long and thin", mesh::By::Aspect, "Smallest aspect ratio", "Largest aspect ratio (0 = any)", "10", "0"},
    {"ByEdgeLength", "with an edge length in a range", mesh::By::EdgeLength, "Shortest edge", "Longest edge", "0", "1"},
    {"ByDraftAngle", "by their slope to the construction plane", mesh::By::Draft, "Smallest angle", "Largest angle", "0", "90"},
};
std::vector<int> measured(const Mesh& m, const Measure& k, const Answers& a) {
  double lo = a.number("lo"), hi = a.number("hi");
  if (k.by == mesh::By::Aspect && hi <= 0) hi = 1e300;
  if (lo > hi) std::swap(lo, hi);
  return mesh::facesBy(m, k.by, lo, hi, a.cplane.normal());
}
std::vector<InputSpec> range(const Measure& k) {
  return {keyed(meshes(), "obj"), keyed(num(k.lowPrompt, k.low), "lo"), keyed(num(k.highPrompt, k.high), "hi")};
}

void registerMeasured(CommandRegistry& r) {
  for (auto& k : kMeasures) {
    add(r, flow({std::string("ExtractMeshFaces") + k.suffix, {}, std::string("Take out mesh faces ") + k.what, "Mesh", Persona::All, range(k),
                 [&k](CommandContext& c) {
                   auto a = c.a();
                   std::size_t n = 0;
                   for (auto id : a.objects("obj")) {
                     auto f = measured(*meshOf(c.doc(), id), k, a);
                     n += f.size();
                     extract(c, id, f, a.on("Copy"));
                   }
                   c.resultMessage = count(n, "face") + " found";
                 }},
                {Opt::toggle("Copy", false)}));
    add(r, flow({std::string("SelMeshFaces") + k.suffix, {}, std::string("Pick mesh faces ") + k.what, "Select", Persona::All, range(k),
                 [&k](CommandContext& c) {
                   auto a = c.a();
                   for (auto id : a.objects("obj"))
                     for (int f : measured(*meshOf(c.doc(), id), k, a)) c.parts.push_back(faceRef(id, f + 1));
                   c.resultMessage = count(c.parts.size(), "face") + " picked";
                 },
                 false}));
    if (k.by == mesh::By::Draft) continue;
    add(r, flow({std::string("CollapseMeshFaces") + k.suffix, {}, std::string("Shrink mesh faces ") + k.what + " to nothing", "Mesh", Persona::All, range(k),
                 [&k](CommandContext& c) {
                   auto a = c.a();
                   std::size_t n = 0;
                   for (auto id : a.objects("obj")) {
                     auto m = meshOf(c.doc(), id);
                     std::vector<int> edges;
                     const mesh::Topology t(*m);
                     double lo = a.number("lo"), hi = a.number("hi");
                     if (k.by == mesh::By::EdgeLength) {
                       // Only the edges of that length, not whole faces.
                       for (std::size_t e = 0; e < t.edges.size(); ++e)
                         if (double l = (m->v[t.first[t.edges[e].a]] - m->v[t.first[t.edges[e].b]]).length(); l >= std::min(lo, hi) && l <= std::max(lo, hi)) edges.push_back(int(e));
                     } else {
                       // The shortest edge of each: a sliver closes up without pulling its neighbours far.
                       for (int f : measured(*m, k, a)) {
                         int best = -1;
                         double d = 1e300;
                         for (int s : t.sides[f])
                           if (s >= 0)
                             if (double l = (m->v[t.first[t.edges[s].a]] - m->v[t.first[t.edges[s].b]]).length(); l < d) d = l, best = s;
                         if (best >= 0) edges.push_back(best);
                       }
                     }
                     n += edges.size();
                     if (!edges.empty()) replaceMesh(c, id, mesh::collapseEdges(*m, edges));
                   }
                   c.resultMessage = count(n, "edge") + " collapsed";
                 }}));
  }
}

// ---- welding, normals, repair --------------------------------------------------------------------------

Mesh repaired(const Mesh& in, double gap, bool fill, std::string& note) {
  std::vector<std::string> did;
  auto say = [&](std::size_t n, const std::string& one, const std::string& many = "") {
    if (n) did.push_back(count(n, one, many));
  };
  int gone = 0, closedEdges = 0, turned = 0;
  Mesh m = mesh::withoutDegenerate(in, 1e-7, &gone);
  say(std::size_t(gone), "face without an area removed", "faces without an area removed");
  auto dup = mesh::duplicateFaces(m);
  if (!dup.empty() && dup.size() < m.f.size()) m = mesh::withoutFaces(m, dup), say(dup.size(), "double face removed", "double faces removed");
  // Faces hanging on edges that already have two others: the smaller side goes.
  if (!mesh::manifold(m)) {
    const mesh::Topology t(m);
    std::set<int> off;
    for (auto& e : t.edges)
      if (e.uses.size() > 2)
        for (auto& u : e.uses) {
          int open = 0;
          for (int s : t.sides[u[0]]) open += s >= 0 && t.edges[s].uses.size() == 1;
          if (open) off.insert(u[0]);
        }
    if (!off.empty() && off.size() < m.f.size()) m = mesh::withoutFaces(m, {off.begin(), off.end()}), say(off.size(), "loose flap removed", "loose flaps removed");
  }
  if (gap > 0) {
    m = mesh::matchedEdges(m, gap, &closedEdges);
    say(std::size_t(std::max(0, closedEdges)), "open edge closed", "open edges closed");
  }
  if (fill) {
    const mesh::Topology t(m);
    auto l = mesh::nakedLoops(m, t);
    if (!l.empty()) m = mesh::filled(m, l), say(l.size(), "hole filled", "holes filled");
  }
  m = mesh::unified(m, &turned);
  say(std::size_t(turned), "face turned round", "faces turned round");
  if (did.empty()) note += "Nothing to mend. ";
  for (std::size_t i = 0; i < did.size(); ++i) note += (i ? ", " : "") + did[i];
  if (!did.empty()) note += ". ";
  note += mesh::describe(m);
  return m;
}

void registerWelding(CommandRegistry& r) {
  change(r, "Weld", {}, "Smooth over mesh edges flatter than an angle, by sharing their vertices", {keyed(num("Angle tolerance", "180"), "angle")}, {},
         [](const Mesh& m, const Answers& a, std::string& note) {
           Mesh o = mesh::welded(m, a.number("angle"));
           note = count(m.v.size(), "vertex", "vertices") + " before, " + std::to_string(o.v.size()) + " after";
           return o;
         });
  change(r, "Unweld", {}, "Make mesh edges sharper than an angle crisp, by giving each face its own vertices", {keyed(num("Angle tolerance", "0"), "angle")}, {},
         [](const Mesh& m, const Answers& a, std::string& note) {
           Mesh o = mesh::unwelded(m, a.number("angle"));
           note = count(m.v.size(), "vertex", "vertices") + " before, " + std::to_string(o.v.size()) + " after";
           return o;
         });
  partChange(r, "WeldEdge", "Smooth over picked mesh edges", "Mesh edges to weld", Part::Edge, true, mesh::weldEdges);
  partChange(r, "UnweldEdge", "Make picked mesh edges crisp", "Mesh edges to unweld", Part::Edge, true, mesh::unweldEdges);
  partChange(r, "WeldVertices", "Join the vertices at picked places into one", "Mesh vertices to weld", Part::Vertex, true, mesh::weldVertices);
  partChange(r, "UnweldVertex", "Give each face its own vertex at picked places", "Mesh vertices to unweld", Part::Vertex, true, mesh::unweldVertices);
  change(r, "UnifyMeshNormals", {}, "Turn mesh faces so that they all look out the same side", {}, {}, [](const Mesh& m, const Answers&, std::string& note) {
    int n = 0;
    Mesh o = mesh::unified(m, &n);
    note = n ? count(std::size_t(n), "face") + " turned round" : "The faces already agree";
    return o;
  });
  change(r, "RebuildMeshNormals", {}, "Work the shading of meshes out again from their faces", {}, {}, [](const Mesh& m, const Answers&, std::string&) {
    Mesh o = m;
    o.n.clear();
    return o;
  });
  change(r, "RebuildMesh", {}, "Strip meshes down to vertices and faces: no colours, texture coordinates or stored shading", {},
         {Opt::toggle("KeepTextureCoordinates", false), Opt::toggle("KeepVertexColors", false)}, [](const Mesh& m, const Answers& a, std::string&) {
           Mesh o = m;
           o.n.clear(), o.faceColor.clear(), o.ngons.clear();
           if (!a.on("KeepTextureCoordinates")) o.uv.clear();
           if (!a.on("KeepVertexColors")) o.color.clear();
           return mesh::compact(o);
         });
  change(r, "CullDegenerateMeshFaces", {}, "Remove mesh faces without an area", {}, {}, [](const Mesh& m, const Answers&, std::string& note) {
    int n = 0;
    Mesh o = mesh::withoutDegenerate(m, 1e-9, &n);
    note = count(std::size_t(n), "face") + " removed";
    return o;
  });
  change(r, "MatchMeshEdge", {}, "Close gaps between open mesh edges that lie near each other", {}, {Opt::number("DistanceToAdjust", "0.1").as("Largest gap to close")},
         [](const Mesh& m, const Answers& a, std::string& note) {
           int n = 0;
           const double d = a.num("DistanceToAdjust", 0.1);
           if (d <= 0) throw GeometryError("the gap must be larger than zero");
           Mesh o = mesh::matchedEdges(m, d, &n);
           note = count(std::size_t(std::max(0, n)), "open edge") + " closed";
           return o;
         });
  change(r, "MeshRepair", {}, "Check and mend meshes: bad and double faces, gaps, holes, faces the wrong way round", {},
         {Opt::number("CloseGaps", "0.01").as("Close gaps up to (0 = leave them)"), Opt::toggle("FillHoles", false)},
         [](const Mesh& m, const Answers& a, std::string& note) { return repaired(m, a.num("CloseGaps", 0), a.on("FillHoles"), note); });
  change(r, "FillMeshHoles", {}, "Close every hole of a mesh", {}, {}, [](const Mesh& m, const Answers&, std::string& note) {
    const mesh::Topology t(m);
    auto l = mesh::nakedLoops(m, t);
    const auto borders = mesh::sheetBorders(m, t, l);
    std::vector<std::vector<int>> holes;
    for (std::size_t i = 0; i < l.size(); ++i)
      if (!borders.count(i)) holes.push_back(l[i]);
    note = count(holes.size(), "hole") + " filled" + (borders.empty() ? "" : "; the outer border of an open sheet is left as it is");
    if (holes.empty()) return m;
    return mesh::filled(m, holes);
  });
  add(r, {"FillMeshHole", {}, "Close one hole of a mesh: pick an edge of its border", "Mesh", Persona::All, {parts("Edges on the border of holes", Part::Edge)},
          [](CommandContext& c) {
            for (auto& [id, k] : byObject(c.objects(0))) {
              auto m = meshOf(c.doc(), id);
              const mesh::Topology t(*m);
              std::vector<std::vector<int>> use;
              for (auto& l : mesh::nakedLoops(*m, t)) {
                bool hit = false;
                for (int e : k)
                  for (std::size_t i = 0; i < l.size(); ++i) {
                    const int a = l[i], b = l[(i + 1) % l.size()];
                    hit |= t.edges[e].a == std::min(a, b) && t.edges[e].b == std::max(a, b);
                  }
                if (hit) use.push_back(l);
              }
              if (use.empty()) throw GeometryError("that edge is not on the border of a hole");
              replaceMesh(c, id, mesh::filled(*m, use));
            }
          }});
}

// ---- faces and edges ---------------------------------------------------------------------------------

void registerParts(CommandRegistry& r) {
  partChange(r, "CollapseMeshEdge", "Shrink picked mesh edges to a point", "Mesh edges to collapse", Part::Edge, true, mesh::collapseEdges);
  partChange(r, "CollapseMeshFace", "Shrink picked mesh faces to a point", "Mesh faces to collapse", Part::Face, true, mesh::collapseFaces);
  partChange(r, "CollapseMeshVertex", "Take a mesh vertex out by moving it onto a neighbour", "Mesh vertex to collapse", Part::Vertex, false,
             [](const Mesh& m, const std::vector<int>& k) { return mesh::collapseVertex(m, k[0]); });
  partChange(r, "SwapMeshEdge", "Turn the edge between two mesh triangles the other way", "Mesh edge between two triangles", Part::Edge, false,
             [](const Mesh& m, const std::vector<int>& k) { return mesh::swapEdge(m, k[0]); });
  partChange(r, "DeleteMeshFaces", "Delete picked mesh faces", "Mesh faces to delete", Part::Face, true, [](const Mesh& m, const std::vector<int>& k) {
    if (k.size() >= m.f.size()) throw GeometryError("that would leave nothing of the mesh; use Delete");
    return mesh::withoutFaces(m, k);
  });
  add(r, {"Merge2MeshFaces", {}, "Merge two mesh triangles that share an edge into one quad", "Mesh", Persona::All,
          {[] {
            auto s = parts("Two triangles side by side", Part::Face, false);
            s.minCount = 2;
            return s;
          }()},
          [](CommandContext& c) {
            auto k = byObject(c.objects(0));
            if (k.size() != 1 || k.begin()->second.size() < 2) throw GeometryError("pick two faces of the same mesh");
            replaceMesh(c, k.begin()->first, mesh::mergeTwo(*meshOf(c.doc(), k.begin()->first), k.begin()->second[0], k.begin()->second[1]));
          }});
  {
    CommandDef d{"SplitMeshEdge", {}, "Put a vertex on a mesh edge and divide the faces beside it", "Mesh", Persona::All,
                 {keyed(parts("Mesh edge to split", Part::Edge, false), "edge"), keyed(pt("Where to split it"), "at")}, nullptr};
    d = flow(std::move(d));
    auto next = d.next;
    auto line = [](const Answers& a) {
      const ObjectId ref = a.object("edge");
      auto m = meshOf(a.doc, ref);
      const mesh::Topology t(*m);
      const auto& e = t.edges.at(std::size_t(refEdge(ref) - 1));
      return std::pair{m->v[t.first[e.a]], m->v[t.first[e.b]]};
    };
    d.next = [next, line](const Answers& a) {
      auto s = next(a);
      if (s && s->key == "at") {
        auto [p, q] = line(a);
        s->rubberBand = false;
        s->adjust = [p, q](const Vec3& x) { return p + (q - p) * std::clamp((x - p).dot(q - p) / std::max(1e-300, (q - p).dot(q - p)), 0.001, 0.999); };
      }
      return s;
    };
    d.run = [line](CommandContext& c) {
      auto a = c.a();
      const ObjectId ref = a.object("edge");
      auto [p, q] = line(a);
      const double s = std::clamp((a.point("at") - p).dot(q - p) / std::max(1e-300, (q - p).dot(q - p)), 0.001, 0.999);
      replaceMesh(c, refObject(ref), mesh::splitEdge(*meshOf(c.doc(), ref), refEdge(ref) - 1, p + (q - p) * s));
    };
    add(r, std::move(d));
  }
  CommandDef pull = flow({"ExtrudeMesh", {}, "Pull picked mesh faces out, with walls along their border", "Mesh", Persona::All,
               {keyed(parts("Mesh faces to extrude", Part::Face), "faces"),
                [] {
                  auto s = keyed(num("Distance, along the faces' average direction", "10"), "by");
                  return s;
                }()},
               [](CommandContext& c) {
                 auto a = c.a();
                 for (auto& [id, k] : byObject(a.objects("faces"))) {
                   auto m = meshOf(c.doc(), id);
                   Vec3 n{};
                   const std::string way = a.opt("Direction");
                   if (way == "X") n = a.cplane.xAxis;
                   else if (way == "Y") n = a.cplane.yAxis;
                   else if (way == "Z") n = a.cplane.normal();
                   else if (way == "Points") n = a.point("to") - a.point("from");
                   else
                     for (int f : k) n += mesh::faceNormal(*m, f) * mesh::faceArea(*m, f);
                   if (n.length() < 1e-12) throw GeometryError("the picked faces have no common direction");
                   replaceMesh(c, id, mesh::extruded(*m, k, n.normalized() * a.number("by"), a.on("KeepBase")));
                 }
               }},
              {Opt::list("Direction", {"Average", "X", "Y", "Z", "Points"}, "Average").as("Direction (X, Y, Z of the construction plane, or two points)"),
               Opt::toggle("KeepBase", false)});
  // Direction=Points asks for its two points before the distance.
  pull.next = [next = pull.next](const Answers& a) -> std::optional<InputSpec> {
    auto in = next(a);
    if (in && in->key == "by" && a.opt("Direction") == "Points") {
      auto point = [&](const char* prompt, const char* key) {
        InputSpec s = pt(prompt);
        s.key = key, s.options = in->options;
        return s;
      };
      if (!a.has("from")) return point("Start of the direction", "from");
      if (!a.has("to")) return point("End of the direction", "to");
    }
    return in;
  };
  add(r, std::move(pull));
  change(r, "TriangulateMesh", {}, "Divide every quad of meshes into two triangles", {}, {}, [](const Mesh& m, const Answers&, std::string&) { return mesh::triangulated(m); });
  change(r, "TriangulateNonPlanarQuads", {}, "Divide mesh quads that are not flat into two triangles", {keyed(num("How far out of flat is allowed", "0.01"), "tol")}, {},
         [](const Mesh& m, const Answers& a, std::string& note) {
           Mesh o = mesh::triangulated(m, a.number("tol"));
           note = count(o.f.size() - m.f.size(), "quad") + " divided";
           return o;
         });
  change(r, "QuadrangulateMesh", {}, "Merge pairs of mesh triangles into quads where they are flat enough", {},
         {Opt::number("AngleTolerance", "2").as("Largest bend (degrees)"), Opt::number("MinimumRatio", "0.05").as("Smallest ratio of the sides")},
         [](const Mesh& m, const Answers& a, std::string& note) {
           Mesh o = mesh::quadrangulated(m, a.num("AngleTolerance", 2), a.num("MinimumRatio", 0));
           note = count(m.f.size() - o.f.size(), "quad") + " made";
           return o;
         });
  change(r, "AddNgonsToMesh", {}, "Show flat groups of mesh faces as one face each", {},
         {Opt::number("AngleTolerance", "1"), Opt::number("MinimumFaces", "3")}, [](const Mesh& m, const Answers& a, std::string& note) {
           Mesh o = mesh::withNgons(m, a.num("AngleTolerance", 1), std::max(2, int(a.num("MinimumFaces", 3))));
           note = count(o.ngons.size(), "ngon") + " in the mesh";
           return o;
         });
  change(r, "DeleteMeshNgons", {}, "Show the single faces of mesh ngons again", {}, {}, [](const Mesh& m, const Answers&, std::string& note) {
    Mesh o = m;
    note = count(o.ngons.size(), "ngon") + " removed";
    o.ngons.clear();
    return o;
  });
  change(r, "ReduceMesh", {}, "Make do with fewer mesh faces, changing the shape as little as possible", {},
         {Opt::number("Percent", "50").as("Take away (percent)"), Opt::number("Faces", "0").as("Or: faces to keep (0 = by percent)"), Opt::toggle("KeepBorder", true)},
         [](const Mesh& m, const Answers& a, std::string& note) {
           const std::size_t tri = mesh::triangles(m).size();
           const double keep = a.num("Faces", 0) > 0 ? a.num("Faces", 0) : tri * (100 - std::clamp(a.num("Percent", 50), 0.0, 99.99)) / 100;
           // Texture coordinates and colours go over to the new faces from where they lie on the old.
           Mesh o = mesh::keptLooks(mesh::unwelded(mesh::reduced(m, int(keep), a.on("KeepBorder")), 40), {std::make_shared<const Mesh>(m)});
           note = count(tri, "triangle") + " before, " + std::to_string(o.f.size()) + " after";
           return o;
         });
  change(r, "SubdivideMesh", {}, "Divide every mesh face into four, keeping the shape", {keyed(num("How many times", "1"), "times")}, {},
         [](const Mesh& m, const Answers& a, std::string&) { return mesh::subdivided(m, std::clamp(int(a.number("times")), 1, 6)); });
  add(r, flow({"OffsetMesh", {}, "Copy meshes at a distance, or thicken them into closed ones", "Mesh", Persona::All, {keyed(meshes(), "obj"), keyed(num("Offset distance", "1"), "by")},
               [](CommandContext& c) {
                 auto a = c.a();
                 const double d = a.number("by") * (a.on("FlipSide") ? -1 : 1);
                 if (std::abs(d) < 1e-9) throw GeometryError("the distance must not be zero");
                 for (auto id : a.objects("obj")) {
                   auto m = meshOf(c.doc(), id);
                   if (a.on("BothSides") && !a.on("Solid")) {   // a skin on either side, each a mesh of its own
                     for (double side : {std::abs(d), -std::abs(d)})
                       addLike(c, id, mesh::toShape(mesh::unwelded(mesh::welded(mesh::offset(*m, side, false), 180), 30)));
                     if (a.on("DeleteInput")) c.doc().remove(id);
                     continue;
                   }
                   Mesh o = a.on("BothSides") ? mesh::offset(mesh::offset(*m, -std::abs(d), false), 2 * std::abs(d), a.on("Solid")) : mesh::offset(*m, d, a.on("Solid"));
                   addLike(c, id, mesh::toShape(mesh::unwelded(mesh::welded(o, 180), 30)));
                   if (a.on("DeleteInput")) c.doc().remove(id);
                 }
               }},
              {Opt::toggle("Solid", false), Opt::toggle("FlipSide", false), Opt::toggle("BothSides", false), Opt::toggle("DeleteInput", true)}));
}

// ---- taking parts out ---------------------------------------------------------------------------------

void registerExtraction(CommandRegistry& r) {
  const std::vector<Opt> copy{Opt::toggle("Copy", false)};
  add(r, flow({"ExtractMeshFaces", {}, "Take picked faces out of meshes", "Mesh", Persona::All, {parts("Mesh faces to extract", Part::Face)}, [](CommandContext& c) {
                 auto a = c.a();
                 for (auto& [id, k] : byObject(a.objects("a0"))) extract(c, id, k, a.on("Copy"));
               }}, copy));
  auto around = [](const Mesh& m, const std::vector<int>& k, double angle) {
    std::set<int> all;
    for (int f : k)
      if (!all.count(f))
        for (int g : mesh::connected(m, f, angle)) all.insert(g);
    return std::vector<int>(all.begin(), all.end());
  };
  add(r, flow({"ExtractConnectedMeshFaces", {}, "Take out the mesh faces around a picked one, as far as the mesh bends less than an angle", "Mesh", Persona::All,
               {keyed(parts("Mesh face to start from", Part::Face), "faces"), keyed(num("Largest bend (degrees)", "10"), "angle")}, [around](CommandContext& c) {
                 auto a = c.a();
                 for (auto& [id, k] : byObject(a.objects("faces"))) extract(c, id, around(*meshOf(c.doc(), id), k, a.number("angle")), a.on("Copy"));
               }}, copy));
  add(r, flow({"SelConnectedMeshFaces", {}, "Pick the mesh faces around one, as far as the mesh bends less than an angle", "Select", Persona::All,
               {keyed(parts("Mesh face to start from", Part::Face), "faces"), keyed(num("Largest bend (degrees)", "10"), "angle")},
               [around](CommandContext& c) {
                 auto a = c.a();
                 for (auto& [id, k] : byObject(a.objects("faces")))
                   for (int f : around(*meshOf(c.doc(), id), k, a.number("angle"))) c.parts.push_back(faceRef(id, f + 1));
                 c.resultMessage = count(c.parts.size(), "face") + " picked";
               },
               false}));
  // A "part" ends where the mesh is unwelded.
  auto partAt = [](const Mesh& m, const std::vector<int>& k) {
    std::set<int> all;
    for (auto& p : mesh::pieces(m, true))
      for (int f : k)
        if (std::binary_search(p.begin(), p.end(), f)) all.insert(p.begin(), p.end());
    return std::vector<int>(all.begin(), all.end());
  };
  add(r, flow({"ExtractMeshPart", {}, "Take out the part of a mesh around a picked face, up to its unwelded edges", "Mesh", Persona::All, {parts("Face in the part", Part::Face)},
               [partAt](CommandContext& c) {
                 auto a = c.a();
                 for (auto& [id, k] : byObject(a.objects("a0"))) extract(c, id, partAt(*meshOf(c.doc(), id), k), a.on("Copy"));
               }}, copy));
  add(r, {"SelMeshPart", {}, "Pick the part of a mesh around a face, up to its unwelded edges", "Select", Persona::All, {parts("Face in the part", Part::Face)},
          [partAt](CommandContext& c) {
            for (auto& [id, k] : byObject(c.objects(0)))
              for (int f : partAt(*meshOf(c.doc(), id), k)) c.parts.push_back(faceRef(id, f + 1));
            c.resultMessage = count(c.parts.size(), "face") + " picked";
          },
          false});
  add(r, {"ExtractDuplicateMeshFaces", {}, "Take out mesh faces that lie twice in the same place", "Mesh", Persona::All, {meshes()}, [](CommandContext& c) {
            std::size_t n = 0;
            for (auto id : c.objects(0)) {
              auto f = mesh::duplicateFaces(*meshOf(c.doc(), id));
              n += f.size();
              extract(c, id, f, false);
            }
            c.resultMessage = count(n, "double face") + " taken out";
          }});
  add(r, {"ExtractNonManifoldMeshEdges", {}, "Take out the mesh faces at edges shared by more than two faces", "Mesh", Persona::All, {meshes()}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto m = meshOf(c.doc(), id);
              const mesh::Topology t(*m);
              std::set<int> on;
              for (auto& e : t.edges)
                if (e.uses.size() > 2)
                  for (auto& u : e.uses) on.insert(u[0]);
              extract(c, id, {on.begin(), on.end()}, false);
            }
            if (c.created.empty()) c.resultMessage = "No such edges";
          }});
  auto edgesBy = [](const Mesh& m, const Answers& a) {
    const mesh::Topology t(m);
    std::vector<int> out;
    const std::string which = a.opt("Edges");
    for (std::size_t i = 0; i < t.edges.size(); ++i) {
      const auto& e = t.edges[i];
      bool welded = e.uses.size() == 2;
      if (welded) {
        std::set<int> v;
        for (auto& u : e.uses) v.insert(m.f[u[0]][u[1]]), v.insert(m.f[u[0]][(u[1] + 1) % m.f[u[0]].size()]);
        welded = v.size() == 2;
      }
      const double bend = e.uses.size() == 2 ? std::acos(std::clamp(mesh::faceNormal(m, e.uses[0][0]).dot(mesh::faceNormal(m, e.uses[1][0])), -1.0, 1.0)) * 180 / kPi : 180;
      if (which == "Naked" ? e.uses.size() == 1 : which == "Unwelded" ? e.uses.size() == 2 && !welded : which == "NonManifold" ? e.uses.size() > 2 : which == "All" ? true : bend >= a.num("Angle", 30))
        out.push_back(int(i));
    }
    return out;
  };
  const std::vector<Opt> which{Opt::list("Edges", {"Unwelded", "Naked", "ByAngle", "NonManifold", "All"}, "Unwelded"), Opt::number("Angle", "30")};
  add(r, flow({"ExtractMeshEdges", {}, "Copy mesh edges as curves: unwelded, open, or bent more than an angle", "Mesh", Persona::All, {meshes()},
               [edgesBy](CommandContext& c) {
                 auto a = c.a();
                 for (auto id : a.objects("a0")) {
                   auto m = meshOf(c.doc(), id);
                   const mesh::Topology t(*m);
                   std::vector<std::array<Vec3, 2>> seg;
                   for (int e : edgesBy(*m, a)) seg.push_back({m->v[t.first[t.edges[e].a]], m->v[t.first[t.edges[e].b]]});
                   auto lines = mesh::chained(std::move(seg), 1e-6);
                   if (lines.size() > 20000) throw GeometryError("that would make " + std::to_string(lines.size()) + " curves; choose fewer edges");
                   addLines(c, lines, "edge");
                 }
                 if (c.created.empty()) c.resultMessage = "No such edges";
               }}, which));
  add(r, flow({"SelMeshEdges", {}, "Pick mesh edges: unwelded, open, or bent more than an angle", "Select", Persona::All, {meshes()},
               [edgesBy](CommandContext& c) {
                 auto a = c.a();
                 for (auto id : a.objects("a0"))
                   for (int e : edgesBy(*meshOf(c.doc(), id), a)) c.parts.push_back(edgeRef(id, e + 1));
                 c.resultMessage = count(c.parts.size(), "edge") + " picked";
               },
               false}, which));
  add(r, {"DupMeshEdge", {}, "Copy picked mesh edges as curves", "Mesh", Persona::All, {parts("Mesh edges to copy", Part::Edge)}, [](CommandContext& c) {
            for (auto& [id, k] : byObject(c.objects(0))) {
              auto m = meshOf(c.doc(), id);
              const mesh::Topology t(*m);
              std::vector<std::array<Vec3, 2>> seg;
              for (int e : k) seg.push_back({m->v[t.first[t.edges[e].a]], m->v[t.first[t.edges[e].b]]});
              addLines(c, mesh::chained(std::move(seg), 1e-6), "edge");
            }
          }});
  add(r, {"DupMeshHoleBoundary", {}, "Copy the border of mesh holes as curves: pick an edge of each", "Mesh", Persona::All, {parts("Edges on the border of holes", Part::Edge)},
          [](CommandContext& c) {
            for (auto& [id, k] : byObject(c.objects(0))) {
              auto m = meshOf(c.doc(), id);
              const mesh::Topology t(*m);
              std::vector<std::vector<Vec3>> out;
              for (auto& l : mesh::nakedLoops(*m, t)) {
                bool hit = false;
                std::vector<Vec3> p;
                for (std::size_t i = 0; i < l.size(); ++i) {
                  const int a = l[i], b = l[(i + 1) % l.size()];
                  for (int e : k) hit |= t.edges[e].a == std::min(a, b) && t.edges[e].b == std::max(a, b);
                  p.push_back(m->v[t.first[a]]);
                }
                p.push_back(p[0]);
                if (hit) out.push_back(p);
              }
              addLines(c, out, "edge");
            }
            if (c.created.empty()) throw GeometryError("that edge is not on the border of a hole");
          }});
  add(r, {"SplitDisjointMesh", {}, "Make separate meshes of parts that do not touch", "Mesh", Persona::All, {meshes()}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto m = meshOf(c.doc(), id);
              auto p = mesh::pieces(*m);
              if (p.size() < 2) continue;
              if (p.size() > 5000) throw GeometryError("this mesh has " + std::to_string(p.size()) + " loose parts; weld it first");
              for (auto& f : p) addLike(c, id, mesh::toShape(mesh::withFaces(*m, f)));
              c.doc().remove(id);
            }
            c.resultMessage = c.created.empty() ? "Every mesh is in one piece" : count(c.created.size(), "mesh", "meshes");
          }});
}

// ---- selecting, counting, colours -----------------------------------------------------------------------

void registerLooking(CommandRegistry& r) {
  auto sel = [&](const char* name, const char* help, std::function<bool(const Object&)> want) {
    add(r, {name, {}, help, "Select", Persona::All, {}, [want](CommandContext& c) {
              std::size_t n = 0;
              for (auto id : c.doc().objectIds()) {
                auto o = c.doc().get(id);
                if (!o || !c.doc().isSelectable(*o) || c.doc().selection().count(id) || !want(*o)) continue;
                c.doc().select(id), ++n;
              }
              c.resultMessage = count(n, "object") + " added to the selection";
            },
            false});
  };
  sel("SelMesh", "Select all meshes", isMesh);
  sel("SelClosedMesh", "Select all closed meshes", [](const Object& o) { return isMesh(o) && mesh::closed(*mesh::of(o.shape)); });
  sel("SelOpenMesh", "Select all meshes with open edges", [](const Object& o) { return isMesh(o) && !mesh::closed(*mesh::of(o.shape)); });
  sel("SelPtCloud", "Select all point clouds", [](const Object& o) { return o.kind() == GeomKind::Point && !o.annotation && o.shape.ShapeType() == TopAbs_COMPOUND; });
  add(r, {"SelNakedMeshEdgePt", {}, "Pick the vertices along the open edges of meshes", "Select", Persona::All, {meshes()}, [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              const auto t = mesh::topologyOf(c.doc().get(id)->shape);
              std::set<int> on;
              for (auto& e : t->edges)
                if (e.uses.size() == 1) on.insert(e.a), on.insert(e.b);
              for (int v : on) c.parts.push_back(vertexRef(id, v + 1));
            }
            c.resultMessage = count(c.parts.size(), "vertex", "vertices") + " picked";
          },
          false});
  add(r, {"PolygonCount", {}, "Count the mesh faces of objects, or of the shading of surfaces", "Analyze", Persona::All, {objs("Objects", meshable)}, [](CommandContext& c) {
            std::size_t tri = 0, quad = 0;
            for (auto id : c.objects(0)) {
              const auto s = c.doc().get(id)->shape;
              const Mesh m = mesh::of(s) ? *mesh::of(s) : mesh::fromShape(s, std::clamp(geom::boundingBox(s).diagonal() * 0.002, 1e-5, 50.0), 15, 0, false);
              for (auto& f : m.f) ++(f.quad() ? quad : tri);
            }
            c.resultMessage = count(tri, "triangle") + ", " + count(quad, "quad") + "; " + count(tri + 2 * quad, "triangle") + " in all once quads are divided";
          },
          false});
  change(r, "ComputeVertexColors", {}, "Colour a mesh's vertices from its object's colour or a slope", {}, {Opt::list("From", {"Height", "Slope"}, "Height")},
         [](const Mesh& m, const Answers& a, std::string&) {
           Mesh o = m;
           const Vec3 up = a.cplane.normal();
           const auto n = mesh::normals(m);
           double lo = 1e300, hi = -1e300;
           for (auto& p : m.v) lo = std::min(lo, p.dot(up)), hi = std::max(hi, p.dot(up));
           o.color.clear();
           for (std::size_t i = 0; i < m.v.size(); ++i) {
             const double t = a.opt("From") == "Slope" ? (n[i].dot(up) + 1) / 2 : (m.v[i].dot(up) - lo) / std::max(1e-12, hi - lo);
             // Blue over green to red.
             auto part = [&](double c) { return std::uint8_t(std::lround(255 * std::clamp(1.5 - std::abs(4 * t - c), 0.0, 1.0))); };
             o.color.push_back({part(3), part(2), part(1), 255});
           }
           return o;
         });
  change(r, "RemovePerFaceColors", {}, "Take single face colours off meshes", {}, {}, [](const Mesh& m, const Answers&, std::string&) {
    Mesh o = m;
    o.faceColor.clear();
    return o;
  });
  change(r, "SetPerFaceColorByFacePack", {}, "Give each flat group of mesh faces its own colour", {}, {Opt::number("AngleTolerance", "1")},
         [](const Mesh& m, const Answers& a, std::string& note) {
           const Mesh g = mesh::withNgons(m, a.num("AngleTolerance", 1), 2);
           Mesh o = m;
           std::mt19937 rng(7);
           auto any = [&] { return Color{std::uint8_t(70 + rng() % 180), std::uint8_t(70 + rng() % 180), std::uint8_t(70 + rng() % 180), 255}; };
           o.faceColor.resize(m.f.size());
           for (auto& c : o.faceColor) c = any();
           for (auto& k : g.ngons) {
             const Color c = any();
             for (int f : k) o.faceColor[std::size_t(f)] = c;
           }
           note = count(g.ngons.size(), "flat group");
           return o;
         });
}

}  // namespace

void registerMeshEditCommands(CommandRegistry& r) {
  registerMeasured(r);
  registerWelding(r);
  registerParts(r);
  registerExtraction(r);
  registerLooking(r);
}

}  // namespace ak
