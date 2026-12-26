// Meshes about other things: ShrinkWrap (one closed skin round anything), PatchSingleFace, and
// ThicknessAnalysis (how thick solids and closed meshes are, as coloured copies).
#include "mesh_tree.hpp"

#include "mesh_cmd.hpp"
#include <TopoDS.hxx>
#include <TopExp_Explorer.hxx>
#include <BRep_Tool.hxx>

#include <algorithm>
#include <map>
#include <numeric>

namespace ak {

using namespace meshcmd;

namespace {

using namespace meshtree;

Mesh wrapped(const Tris& in, double edge, double offset, int smooth) {
  if (in.t.empty()) throw GeometryError("there is nothing to wrap");
  if (!(edge > 0)) throw GeometryError("the edge length must be more than zero");
  BBox b;
  for (auto& p : in.v) b.add(p);
  // The skin is first taken a little way off, where holes smaller than an edge are closed.
  // An offset below zero is taken inwards from what the outside cannot reach.
  const bool inward = offset < 0;
  const double reach = std::abs(offset), iso = inward ? edge * 0.75 : std::max(offset, edge * 0.75);
  const Vec3 lo = b.min - Vec3{1, 1, 1} * (iso + 2.5 * edge), size = b.size() + Vec3{1, 1, 1} * (2 * iso + 5 * edge);
  const double cells = size.x / edge * (size.y / edge) * (size.z / edge);
  if (cells > 3e7) throw GeometryError("that edge length gives too many cells; try " + fmt(edge * std::cbrt(cells / 1.5e7), 2) + " or more");
  const int nx = int(size.x / edge) + 2, ny = int(size.y / edge) + 2, nz = int(size.z / edge) + 2;
  auto at = [&](int i, int j, int k) { return std::size_t((std::size_t(k) * std::size_t(ny) + std::size_t(j)) * std::size_t(nx) + std::size_t(i)); };
  auto place = [&](int i, int j, int k) { return lo + Vec3{i * edge, j * edge, k * edge}; };
  const double band = std::max(iso, reach) + 2 * edge;
  std::vector<float> f(std::size_t(nx) * std::size_t(ny) * std::size_t(nz), float(band));
  const Tree tree(in);
  // Only nodes near a triangle need their distance.
  std::vector<char> near(f.size(), 0);
  for (auto& t : in.t) {
    BBox q;
    for (int k : t) q.add(in.v[std::size_t(k)]);
    const Vec3 a = (q.min - lo - Vec3{1, 1, 1} * band) / edge, c = (q.max - lo + Vec3{1, 1, 1} * band) / edge;
    for (int k = std::max(0, int(a.z)); k <= std::min(nz - 1, int(c.z) + 1); ++k)
      for (int j = std::max(0, int(a.y)); j <= std::min(ny - 1, int(c.y) + 1); ++j)
        for (int i = std::max(0, int(a.x)); i <= std::min(nx - 1, int(c.x) + 1); ++i) near[at(i, j, k)] = 1;
  }
  for (int k = 0; k < nz; ++k)
    for (int j = 0; j < ny; ++j)
      for (int i = 0; i < nx; ++i)
        if (near[at(i, j, k)]) {
          Vec3 q;
          f[at(i, j, k)] = float(tree.nearest(place(i, j, k), band, q));
        }
  // What cannot be reached from outside belongs to the inside, hollow or not.
  std::vector<char> out(f.size(), 0);
  std::vector<std::array<int, 3>> todo{{0, 0, 0}};
  out[0] = 1;
  while (!todo.empty()) {
    const auto [i, j, k] = todo.back();
    todo.pop_back();
    for (auto [a, c, d] : {std::array{i + 1, j, k}, {i - 1, j, k}, {i, j + 1, k}, {i, j - 1, k}, {i, j, k + 1}, {i, j, k - 1}}) {
      if (a < 0 || c < 0 || d < 0 || a >= nx || c >= ny || d >= nz || out[at(a, c, d)] || f[at(a, c, d)] <= iso) continue;
      out[at(a, c, d)] = 1, todo.push_back({a, c, d});
    }
  }
  auto value = [&](int i, int j, int k) {
    const double d = f[at(i, j, k)];
    if (inward) return out[at(i, j, k)] ? d + reach : reach - d;
    return out[at(i, j, k)] ? d - iso : -std::abs(d - iso) - 1e-6 * edge;
  };
  // One point in every cell the skin passes through, one quad across every grid edge it crosses.
  Mesh m;
  std::map<std::size_t, int> vert;
  auto vertex = [&](int i, int j, int k) {
    if (auto it = vert.find(at(i, j, k)); it != vert.end()) return it->second;
    Vec3 sum;
    int n = 0;
    static constexpr int side[12][6] = {{0, 0, 0, 1, 0, 0}, {0, 1, 0, 1, 1, 0}, {0, 0, 1, 1, 0, 1}, {0, 1, 1, 1, 1, 1}, {0, 0, 0, 0, 1, 0}, {1, 0, 0, 1, 1, 0}, {0, 0, 1, 0, 1, 1}, {1, 0, 1, 1, 1, 1}, {0, 0, 0, 0, 0, 1}, {1, 0, 0, 1, 0, 1}, {0, 1, 0, 0, 1, 1}, {1, 1, 0, 1, 1, 1}};
    for (auto& e : side) {
      const double a = value(i + e[0], j + e[1], k + e[2]), c = value(i + e[3], j + e[4], k + e[5]);
      if ((a < 0) == (c < 0)) continue;
      const double t = a / (a - c);
      sum += place(i + e[0], j + e[1], k + e[2]) * (1 - t) + place(i + e[3], j + e[4], k + e[5]) * t, ++n;
    }
    m.v.push_back(n ? sum / n : place(i, j, k) + Vec3{1, 1, 1} * (edge / 2));
    return vert[at(i, j, k)] = int(m.v.size()) - 1;
  };
  for (int k = 1; k + 1 < nz; ++k)
    for (int j = 1; j + 1 < ny; ++j)
      for (int i = 1; i + 1 < nx; ++i) {
        const bool in0 = value(i, j, k) < 0;
        auto quad = [&](bool in1, std::array<int, 4> q) {
          if (in0 == in1) return;
          if (in0) m.f.push_back({q[0], q[1], q[2], q[3]});
          else m.f.push_back({q[3], q[2], q[1], q[0]});
        };
        if (in0 != (value(i + 1, j, k) < 0)) quad(!in0, {vertex(i, j - 1, k - 1), vertex(i, j, k - 1), vertex(i, j, k), vertex(i, j - 1, k)});
        if (in0 != (value(i, j + 1, k) < 0)) quad(!in0, {vertex(i - 1, j, k - 1), vertex(i - 1, j, k), vertex(i, j, k), vertex(i, j, k - 1)});
        if (in0 != (value(i, j, k + 1) < 0)) quad(!in0, {vertex(i - 1, j - 1, k), vertex(i, j - 1, k), vertex(i, j, k), vertex(i - 1, j, k)});
      }
  if (m.f.empty()) throw GeometryError("nothing came of it; try a shorter edge length");
  // Smoothing evens the skin out; then it goes back to where it was asked to be.
  std::vector<std::vector<int>> by(m.v.size());
  for (auto& q : m.f)
    for (int s = 0; s < 4; ++s) by[std::size_t(q[s])].push_back(q[(s + 1) % 4]);
  for (int pass = 0; pass <= std::clamp(smooth, 0, 50); ++pass) {
    if (pass) {
      auto v = m.v;
      for (std::size_t i = 0; i < v.size(); ++i) {
        Vec3 s;
        for (int q : by[i]) s += m.v[std::size_t(q)] / double(by[i].size());
        if (!by[i].empty()) v[i] = (m.v[i] + s) * 0.5;
      }
      m.v = std::move(v);
    }
    for (auto& p : m.v) {
      Vec3 q;
      const double d = tree.nearest(p, band * 2, q);
      if (d >= band * 2 || d < 1e-9) continue;
      // Across a hole nothing is near: there the skin keeps its own way.
      if (d > std::max(iso, reach) * 1.6) continue;
      p = q + (p - q) * (std::max(inward ? reach : offset, 1e-4 * edge) / d);
    }
  }
  return m;
}

Tris solidOf(const Document& d, const std::vector<ObjectId>& ids, double deflection, double speck = 1e-4) {
  Tris all;
  for (auto id : ids) {
    const auto o = d.get(refObject(id));
    const auto m = mesh::of(o->shape);
    if (o->kind() == GeomKind::Point) {
      // A point or a cloud of them: each as a speck of a triangle.
      for (TopExp_Explorer v(o->shape, TopAbs_VERTEX); v.More(); v.Next()) {
        const Vec3 p = occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
        const int n = int(all.v.size());
        all.v.insert(all.v.end(), {p, p + Vec3{speck, 0, 0}, p + Vec3{0, speck, 0}});
        all.t.push_back({n, n + 1, n + 2});
      }
      continue;
    }
    gather(all, m ? *m : mesh::fromShape(o->shape, deflection, 15, 0, false));
  }
  return all;
}

}  // namespace

void registerMeshWrapCommands(CommandRegistry& r) {
  add(r, {"ShrinkWrap", {}, "One closed mesh round surfaces, solids, meshes and points, whatever holes or overlaps they have", "Mesh", Persona::Model,
          {objs("Objects to wrap", [](const Object& o) { return meshable(o) || o.kind() == GeomKind::Point; }), num("Edge length (0: from the size)", "0"),
           num("Offset (below 0: inwards)", "0"), num("Smoothing steps", "2"), choice("Keep the objects", {"Yes", "No"}, "Yes")}, [](CommandContext& c) {
            double e = c.number(1);
            if (e <= 0) {
              BBox b;
              for (auto id : c.objects(0)) b.add(geom::boundingBox(c.doc().get(refObject(id))->shape));
              e = b.diagonal() / 60;
              if (!(e > 0)) throw GeometryError("give an edge length");
              c.print("Edge length " + fmt(e, 3) + ", from the size of what is wrapped");
            }
            const Tris all = solidOf(c.doc(), c.objects(0), std::max(e / 20, 1e-3), e * 1e-3);
            c.addResult(fresh(wrapped(all, e, c.number(2), c.integer(3)), "wrap"));
            if (c.text(4) == "No")
              for (auto id : c.objects(0)) c.doc().remove(refObject(id));
          }});
  {
    CommandDef d{"PatchSingleFace", {}, "Close a hole of a mesh one face at a time: pick three or four corners of it", "Mesh", Persona::Model, {parts("Three or four mesh vertices", InputSpec::MeshPart::Vertex)}, [](CommandContext& c) {
                   const auto refs = c.objects(0);
                   if (refs.size() < 3 || refs.size() > 4) throw GeometryError("pick three or four vertices");
                   const ObjectId id = refObject(refs[0]);
                   const auto m = meshOf(c.doc(), id);
                   const mesh::Topology t(*m);
                   std::vector<int> v;
                   for (auto x : refs) {
                     if (refObject(x) != id) throw GeometryError("pick vertices of one mesh");
                     v.push_back(refVertex(x) - 1);
                   }
                   // Round the hole: by angle about the middle, then turned so that neighbours agree.
                   Vec3 mid, n;
                   for (int k : v) mid += m->v[std::size_t(t.first[std::size_t(k)])] / double(v.size());
                   auto at = [&](int k) { return m->v[std::size_t(t.first[std::size_t(k)])] - mid; };
                   for (std::size_t i = 0; i + 1 < v.size(); ++i)
                     if (Vec3 q = at(v[i]).cross(at(v[i + 1])); q.length() > n.length()) n = q;
                   if (n.length() < 1e-12) throw GeometryError("those vertices lie on one line");
                   n = n.normalized();
                   const Vec3 x = at(v[0]).normalized(), y = n.cross(x);
                   std::sort(v.begin(), v.end(), [&](int a, int b) { return std::atan2(at(a).dot(y), at(a).dot(x)) < std::atan2(at(b).dot(y), at(b).dot(x)); });
                   int agree = 0;
                   for (std::size_t i = 0; i < v.size(); ++i) {
                     const int a = v[i], b = v[(i + 1) % v.size()];
                     for (auto& e : t.edges)
                       if ((e.a == a && e.b == b) || (e.a == b && e.b == a)) {
                         if (e.uses.size() > 1) throw GeometryError("an edge between those vertices already has two faces");
                         for (auto& [face, side] : e.uses) agree += t.at[std::size_t(m->f[std::size_t(face)][side])] == a ? -1 : 1;
                       }
                   }
                   if (agree < 0) std::reverse(v.begin(), v.end());
                   Mesh k = *m;
                   auto mv = [&](std::size_t i) { return t.first[std::size_t(v[i])]; };
                   k.f.push_back(v.size() == 3 ? Mesh::Face(mv(0), mv(1), mv(2)) : Mesh::Face(mv(0), mv(1), mv(2), mv(3)));
                   k.n.clear();
                   if (!k.faceColor.empty()) k.faceColor.push_back(k.faceColor.back());
                   replaceMesh(c, id, k);
                   c.created.push_back(id);
                 }};
    add(r, d);
  }
  add(r, {"ThicknessAnalysis", {}, "Show how thick solids and closed meshes are: red where they are thin. The model is not changed", "Analyze", Persona::Model,
          {objs("Solids or closed meshes", [](const Object& o) { return isSolid(o) || isMesh(o); }), sized(num("Thin: this and below is red", "2")), sized(num("Thick: this and above is blue", "20")), num("Longest edge of the check", "0")}, [](CommandContext& c) {
            const double lo = c.number(1), hi = c.number(2);
            if (!(hi > lo)) throw GeometryError("the thick value has to be more than the thin one");
            const Color band[6] = {{215, 40, 40}, {235, 130, 40}, {235, 205, 60}, {90, 185, 90}, {60, 170, 200}, {60, 90, 200}};
            // With windows, the colours are drawn over a copy and the model stays as it is.
            std::shared_ptr<Document> shown;
            if (analysisDisplay()) {
              shown = std::make_shared<Document>();
              shown->editState("Thickness", [&](Document::State& s) { s = c.doc().state(); });
            }
            Document& doc = shown ? *shown : c.doc();
            const LayerId layer = doc.addLayer("Thickness");
            double least = 1e300;
            Vec3 where;
            for (auto id : c.objects(0)) {
              const auto o = doc.get(refObject(id));
              const auto own = mesh::of(o->shape);
              if (own && !mesh::closed(*own)) throw GeometryError("one of the meshes is open; thickness needs closed ones");
              const double size = geom::boundingBox(o->shape).diagonal();
              double step = c.number(3) > 0 ? c.number(3) : std::max(size / 60, 1e-3);
              Mesh m = own ? *own : mesh::fromShape(o->shape, size / 2000, 12, step, false);
              m = mesh::triangulated(mesh::unified(m));
              // Long triangles of a mesh are cut until they are short enough.
              for (int k = 0; k < 6 && own; ++k) {
                double longest = 0;
                for (auto& f : m.f)
                  for (int s = 0; s < 3; ++s) longest = std::max(longest, (m.v[std::size_t(f[s])] - m.v[std::size_t(f[(s + 1) % 3])]).length());
                if (longest <= step * 1.5 || m.f.size() > 60000) break;
                Mesh q;
                q.v = m.v;
                std::map<std::pair<int, int>, int> half;
                auto mid = [&](int a, int b) {
                  auto [it, isNew] = half.try_emplace(std::minmax(a, b), int(q.v.size()));
                  if (isNew) q.v.push_back((m.v[std::size_t(a)] + m.v[std::size_t(b)]) * 0.5);
                  return it->second;
                };
                for (auto& f : m.f) {
                  const int x = mid(f.a, f.b), y = mid(f.b, f.c), z = mid(f.c, f.a);
                  q.f.push_back({f.a, x, z}), q.f.push_back({x, f.b, y}), q.f.push_back({z, y, f.c}), q.f.push_back({x, y, z});
                }
                m = std::move(q);
              }
              if (mesh::volume(m) < 0) m = mesh::flipped(m);
              Tris all;
              gather(all, m);
              const Tree tree(all);
              std::vector<std::vector<int>> of(6);
              for (int f = 0; f < int(m.f.size()); ++f) {
                const Vec3 n = mesh::faceNormal(m, f), p = mesh::faceCentre(m, f);
                if (n.length() < 0.5) continue;
                double t = tree.ray(p, n * -1.0, 1e-6 * size);
                if (t > 1e200) t = hi;
                if (t < least) least = t, where = p;
                of[std::size_t(std::clamp(int((t - lo) / (hi - lo) * 5 + 0.999), 0, 5))].push_back(f);
              }
              for (int k = 0; k < 6; ++k) {
                if (of[std::size_t(k)].empty()) continue;
                Object n;
                n.shape = mesh::toShape(mesh::compact(mesh::withFaces(m, of[std::size_t(k)])));
                n.names = nameFresh(n.shape, nextTag("thickness"));
                n.color = band[k], n.layer = layer, n.userText["Thickness"] = k == 0 ? "up to " + fmt(lo) : k == 5 ? "about " + fmt(hi) + " or more" : fmt(lo + (hi - lo) * (k - 1) / 5) + " to " + fmt(lo + (hi - lo) * k / 5);
                n.name = "Thickness " + n.userText["Thickness"];
                n.userText["ThicknessOf"] = std::to_string(o->id);
                {
                  const ObjectId made = doc.add(std::move(n));
                  if (!shown) c.created.push_back(made);
                }
              }
              Object h = *doc.get(o->id);
              if (!h.hidden) h.hidden = 1, h.userText["Hidden by thickness"] = "yes", doc.replace(h.id, h);
            }
            const std::string unit = unitName(c.doc().state().units);
            if (shown) analysisDisplay()(shown);
            c.print("Thinnest: " + fmt(least) + " " + unit + ", near " + fmt(where.x, 1) + ", " + fmt(where.y, 1) + ", " + fmt(where.z, 1));
            c.resultMessage = "Red is " + fmt(lo) + " " + unit + " or less, blue about " + fmt(hi) + " or more. ThicknessAnalysisOff " + (shown ? "takes the colours away; so does any change to the model." : "puts everything back.");
          }});
  add(r, {"ThicknessAnalysisOff", {}, "Take away the colours of ThicknessAnalysis", "Analyze", Persona::Model, {}, [](CommandContext& c) {
            int n = 0;
            for (auto id : c.doc().objectIds()) {
              Object o = *c.doc().get(id);
              if (o.userText.count("Thickness")) c.doc().remove(id), ++n;
              else if (o.userText.erase("Hidden by thickness")) o.hidden = 0, c.doc().replace(id, o);
            }
            if (analysisDisplay()) analysisDisplay()(nullptr), c.resultMessage = "Thickness off";
            else c.resultMessage = n ? "Thickness off" : "There is no thickness display";
          }});
  add(r, {"AlignVertices", {}, "Bring mesh vertices that nearly meet to one place, within one mesh or between several", "Mesh", Persona::Model,
          {objs("Meshes", isMesh), num("Vertices closer than this come together", "0.1")}, [](CommandContext& c) {
            const double near = c.number(1);
            if (!(near > 0)) throw GeometryError("the distance must be more than zero");
            struct At { std::size_t mesh; int v; };
            std::vector<ObjectId> ids;
            std::vector<Mesh> m;
            std::vector<At> all;
            std::map<std::array<long long, 3>, std::vector<std::size_t>> cell;
            auto key = [&](const Vec3& p) { return std::array<long long, 3>{(long long)std::floor(p.x / near), (long long)std::floor(p.y / near), (long long)std::floor(p.z / near)}; };
            for (auto id : c.objects(0)) {
              ids.push_back(refObject(id)), m.push_back(*meshOf(c.doc(), refObject(id)));
              for (int k = 0; k < int(m.back().v.size()); ++k) cell[key(m.back().v[std::size_t(k)])].push_back(all.size()), all.push_back({m.size() - 1, k});
            }
            auto at = [&](std::size_t i) -> Vec3& { return m[all[i].mesh].v[std::size_t(all[i].v)]; };
            // Round each vertex not yet taken, in order: its neighbours within reach go to their middle.
            std::vector<char> done(all.size(), 0);
            std::size_t moved = 0;
            std::vector<std::pair<std::size_t, Vec3>> to;
            for (std::size_t i = 0; i < all.size(); ++i) {
              if (done[i]) continue;
              std::vector<std::size_t> with;
              const auto k = key(at(i));
              for (int x = -1; x <= 1; ++x)
                for (int y = -1; y <= 1; ++y)
                  for (int z = -1; z <= 1; ++z)
                    if (auto it = cell.find({k[0] + x, k[1] + y, k[2] + z}); it != cell.end())
                      for (auto j : it->second)
                        if (!done[j] && (at(j) - at(i)).length() <= near) with.push_back(j);
              Vec3 mid;
              for (auto j : with) mid += at(j) / double(with.size());
              for (auto j : with) {
                done[j] = 1;
                if ((at(j) - mid).length() > 1e-9) to.push_back({j, mid}), ++moved;
              }
            }
            if (!moved) throw GeometryError("no vertices are that close without meeting already");
            for (auto& [j, p] : to) at(j) = p;
            for (std::size_t i = 0; i < ids.size(); ++i) m[i].n.clear(), replaceMesh(c, ids[i], m[i]), c.created.push_back(ids[i]);
            c.resultMessage = std::to_string(moved) + " vertices moved";
          }});
}

}  // namespace ak
