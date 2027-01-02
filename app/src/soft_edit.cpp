// The gumball on parts of objects: faces, edges and points of SubD objects, faces, edges and
// vertices of meshes, faces and edges of solids, and picked control points.
#include "app.hpp"

#include <Standard_Failure.hxx>

#include <akriti/annotation.hpp>
#include <akriti/cage.hpp>
#include <akriti/corners.hpp>
#include <akriti/geometry.hpp>
#include <akriti/history.hpp>
#include <akriti/mesh.hpp>
#include <akriti/nurbs.hpp>
#include <akriti/subd.hpp>
#include <akriti/surfaces.hpp>

#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>

namespace ak::app {

using subd::Net;

// Where the points of a SubD's cage pull its surface to: what is picked as its vertices.
const std::vector<Vec3>* App::softVertices(ObjectId id) const {
  const auto o = doc_.get(id);
  if (!o || !o->subd) return nullptr;
  auto& c = softCache_[id];
  if (c.first != o->subd) c = {o->subd, o->subd->cage.flat ? o->subd->cage.v : subd::onSurface(o->subd->cage)};
  return &c.second;
}

const std::vector<App::PickedPart>& App::pickedParts() {
  PartsCache& k = partsCache_;
  if (k.seen == doc_.changeCounter() && k.sub == subSel_ && k.points == cpSel_) return k.parts;
  k = {doc_.changeCounter(), subSel_, cpSel_, {}, {}};
  using W = PickedPart::What;
  std::map<ObjectId, PickedPart> by;
  if (!cpSel_.empty()) {
    for (auto& [id, i] : cpSel_)
      if (auto* n = controlNet(id); n && i < int(n->points.size())) {
        auto& p = by[id];
        p.id = id, p.what = W::Points, p.at.insert(i);
        k.box.add(n->points[std::size_t(i)]);
      }
  } else {
    for (auto r : subSel_) {
      const auto o = doc_.get(refObject(r));
      if (!o) continue;
      const int i = refEdge(r) - 1;
      std::set<int> at;
      if (o->subd) {
        const auto& f = *o->subd;
        if (isVertexRef(r)) at.insert(i);
        else if (isFaceRef(r)) {
          if (i < int(f.faceOf.size()) && f.faceOf[std::size_t(i)] >= 0) for (int v : f.cage.f[std::size_t(f.faceOf[std::size_t(i)])]) at.insert(v);
        } else if (i < int(f.edgeOf.size()) && f.edgeOf[std::size_t(i)] >= 0) {
          const Net n(f.cage);
          for (int v : n.edges[std::size_t(f.edgeOf[std::size_t(i)])]) at.insert(v);
        }
        const auto* s = softVertices(o->id);
        for (int v : at) if (v < int(s->size())) k.box.add((*s)[std::size_t(v)]);
      } else if (o->kind() == GeomKind::Mesh) {
        const auto m = mesh::of(o->shape);
        const auto t = mesh::topologyOf(o->shape);
        if (isVertexRef(r)) at.insert(i);
        else if (isFaceRef(r)) {
          if (i < int(m->f.size())) for (int c = 0; c < m->f[std::size_t(i)].size(); ++c) at.insert(t->at[std::size_t(m->f[std::size_t(i)][c])]);
        } else if (i < int(t->edges.size())) {
          at = {t->edges[std::size_t(i)].a, t->edges[std::size_t(i)].b};
        }
        for (int v : at) k.box.add(m->v[std::size_t(t->first[std::size_t(v)])]);
      } else if (corners::holds(*o)) {
        TopTools_IndexedMapOfShape all;
        TopExp::MapShapes(o->shape, isFaceRef(r) ? TopAbs_FACE : TopAbs_EDGE, all);
        if (i < all.Extent())
          for (TopExp_Explorer v(all(i + 1), TopAbs_VERTEX); v.More(); v.Next()) {
            const gp_Pnt q = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
            const Vec3 p{q.X(), q.Y(), q.Z()};
            at.insert(corners::nearest(o->shape, p));
            k.box.add(p);
          }
      }
      if (at.empty()) continue;
      auto& p = by[o->id];
      p.id = o->id, p.what = o->subd ? W::Soft : o->kind() == GeomKind::Mesh ? W::Mesh : W::Corners;
      p.at.insert(at.begin(), at.end());
    }
  }
  for (auto& [id, p] : by) k.parts.push_back(p);
  return k.parts;
}

// Whether the gumball is for parts of objects now, and not for whole ones.
bool App::gumballOnParts() { return doc_.selection().empty() && !pickedParts().empty(); }

bool App::changeParts(const char* undo, const std::function<Vec3(const Vec3&)>& f, const std::optional<gp_Trsf>& rigid) {
  using W = PickedPart::What;
  const auto parts = pickedParts();
  try {
    Transaction t(doc_, undo);
    std::set<ObjectId> changed;
    for (auto& p : parts) {
      Object o = *doc_.get(p.id);
      const auto net = p.what == W::Points ? *controlNet(p.id) : CpCache{};
      auto each = [&](auto move) {   // points one by one
        for (int i : p.at)
          if (const Vec3 d = f(net.points[std::size_t(i)]) - net.points[std::size_t(i)]; d.length() > 1e-12) move(std::vector<int>{i}, d);
      };
      if (p.what == W::Points && !annotation::grips(o).empty()) {
        annotation::moveGrips(doc_, o, {p.at.begin(), p.at.end()}, f);
      } else if (o.subd) {
        const SubD was = o.subd->cage;
        subd::reshape(o, subd::alike(subd::moved(was, p.at, f), was));
      } else if (p.what == W::Mesh) {
        Mesh m = *mesh::of(o.shape);
        const auto top = mesh::topologyOf(o.shape);
        for (std::size_t i = 0; i < m.v.size(); ++i)
          if (p.at.count(top->at[i])) m.v[i] = f(m.v[i]);
        m.n.clear();
        o.shape = mesh::toShape(std::move(m));
      } else if (corners::holds(o)) {
        o.shape = rigid ? corners::move(o.shape, {p.at.begin(), p.at.end()}, *rigid) : corners::moveBy(o.shape, {p.at.begin(), p.at.end()}, f);
        o.names = nameFresh(o.shape, nextTag("corner"));
      } else if (o.cage) {
        each([&](auto i, const Vec3& d) { o.shape = cage::movePoints(o, i, d); });
      } else if (editPoints_.count(o.id)) {
        each([&](auto i, const Vec3& d) { o.shape = nurbs::moveEditPoint(o.shape, i[0], net.points[std::size_t(i[0])] + d); });
      } else {
        each([&](auto i, const Vec3& d) { o.shape = srf::moveControlPoints(o.shape, i, d); });
      }
      o.history.reset();  // an output edited by hand no longer follows its inputs
      doc_.replace(o.id, o);
      changed.insert(o.id);
    }
    history::update(doc_, changed, [this](const std::string& m) { print(m); });
    annotation::refresh(doc_, changed);
    return true;
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Could not change the picked parts: the shape does not allow it");
    return false;
  } catch (const std::exception& e) {
    print(std::string("Could not change the picked parts: ") + e.what());
    return false;
  }
}

// The gumball's dots on faces and open edges of SubD objects and meshes: new faces on the way.
void App::extrudeParts(const Vec3& delta) {
  try {
    Transaction t(doc_, "Extrude");
    std::vector<ObjectId> top;
    for (auto& p : std::vector<PickedPart>(pickedParts())) {
      Object o = *doc_.get(p.id);
      const bool isMesh = o.kind() == GeomKind::Mesh && !o.subd;
      if (!isMesh && !o.subd) throw GeometryError("only faces and open edges of SubD objects and meshes; MoveFace and ExtrudeSrf are for solids");
      SubD s;
      std::set<int> faces, edges;
      if (isMesh) {
        const auto m = mesh::of(o.shape);
        const auto top2 = mesh::topologyOf(o.shape);
        for (int k : top2->first) s.v.push_back(m->v[std::size_t(k)]);
        for (auto& f : m->f) {
          std::vector<int> g;
          for (int k = 0; k < f.size(); ++k) g.push_back(top2->at[std::size_t(f[k])]);
          s.f.push_back(g);
        }
        const Net n(s);
        for (auto r : subSel_)
          if (refObject(r) == o.id) {
            const int i = refEdge(r) - 1;
            if (isFaceRef(r)) faces.insert(i);
            else if (isEdgeRef(r)) if (const int e = n.edge(top2->edges[std::size_t(i)].a, top2->edges[std::size_t(i)].b); e >= 0 && n.open(e)) edges.insert(e);
          }
      } else {
        s = o.subd->cage;
        const Net n(s);
        for (auto r : subSel_)
          if (refObject(r) == o.id) {
            const std::size_t i = std::size_t(refEdge(r) - 1);
            if (isFaceRef(r) && i < o.subd->faceOf.size() && o.subd->faceOf[i] >= 0) faces.insert(o.subd->faceOf[i]);
            else if (isEdgeRef(r) && i < o.subd->edgeOf.size() && o.subd->edgeOf[i] >= 0 && n.open(o.subd->edgeOf[i])) edges.insert(o.subd->edgeOf[i]);
          }
      }
      if (faces.empty() && edges.empty()) throw GeometryError("pick faces, or edges at an opening");
      std::vector<int> made;
      const SubD r = subd::extruded(s, faces, faces.empty() ? edges : std::set<int>{}, [&](int, const Vec3& q) { return q + delta; }, &made);
      if (isMesh) o.shape = mesh::toShape(mesh::keptLooks(subd::cageMesh(r), {mesh::of(o.shape)}));
      else subd::reshape(o, subd::alike(r, s));
      o.history.reset();
      doc_.replace(o.id, o);
      // What was pushed out stays picked.
      if (isMesh) for (int f : made) top.push_back(faceRef(o.id, f + 1));
      else
        for (std::size_t k = 0; k < o.subd->faceOf.size(); ++k)
          if (std::find(made.begin(), made.end(), o.subd->faceOf[k]) != made.end()) top.push_back(faceRef(o.id, int(k) + 1));
    }
    if (!top.empty()) subSel_ = top;
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Could not extrude: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("Could not extrude: ") + e.what());
  }
}

// The objects as lines, with their picked parts where they would go.
void App::partsMoved(std::vector<render::OverlayLine>& out, const std::function<Vec3(const Vec3&)>& f, Color col) {
  using W = PickedPart::What;
  for (auto& p : pickedParts()) {
    const auto o = doc_.get(p.id);
    if (!o) continue;
    if (o->subd) {
      // The surface as a net, one or two steps finer than the cage.
      const SubD& c = o->subd->cage;
      const int fine = c.flat ? 0 : c.f.size() < 300 ? 2 : c.f.size() < 3000 ? 1 : 0;
      const SubD now = subd::refined(subd::moved(c, p.at, f), fine), was = subd::refined(c, fine);
      const auto at = c.flat ? now.v : subd::onSurface(now), from = c.flat ? was.v : subd::onSurface(was);
      for (auto& e : Net(now).edges) {
        const std::size_t a = std::size_t(e[0]), b = std::size_t(e[1]);
        if ((at[a] - from[a]).length() + (at[b] - from[b]).length() > 1e-9) out.push_back({at[a], at[b], col});
      }
    } else if (p.what == W::Mesh) {
      const auto m = mesh::of(o->shape);
      const auto t = mesh::topologyOf(o->shape);
      auto at = [&](int k) { const Vec3 q = m->v[std::size_t(t->first[std::size_t(k)])]; return p.at.count(k) ? f(q) : q; };
      for (auto& e : t->edges)
        if (p.at.count(e.a) || p.at.count(e.b)) out.push_back({at(e.a), at(e.b), col});
    } else if (p.what == W::Corners) {
      const auto pts = corners::of(o->shape);
      auto at = [&](const TopoDS_Vertex& v, bool& moves) {
        const gp_Pnt q = BRep_Tool::Pnt(v);
        const int k = corners::nearest(o->shape, {q.X(), q.Y(), q.Z()});
        moves = moves || p.at.count(k) > 0;
        return p.at.count(k) ? f(pts[std::size_t(k)]) : pts[std::size_t(k)];
      };
      TopTools_IndexedMapOfShape all;
      TopExp::MapShapes(o->shape, TopAbs_EDGE, all);
      if (all.Extent() > 2000) continue;
      for (int i = 1; i <= all.Extent(); ++i) {
        TopoDS_Vertex a, b;
        TopExp::Vertices(TopoDS::Edge(all(i)), a, b);
        if (a.IsNull() || b.IsNull()) continue;
        bool moves = false;
        const Vec3 x = at(a, moves), y = at(b, moves);
        if (moves) out.push_back({x, y, col});
      }
    } else if (const auto* n = controlNet(p.id)) {
      auto at = [&](int k) { return p.at.count(k) ? f(n->points[std::size_t(k)]) : n->points[std::size_t(k)]; };
      auto line = [&](int a, int b) {
        if (p.at.count(a) || p.at.count(b)) out.push_back({at(a), at(b), col});
      };
      const int nu = n->uCount, nv = n->vCount, all = int(n->points.size());
      if (n->edit) for (int k : p.at) out.push_back({n->points[std::size_t(k)], at(k), col});
      else if (!nu) {
        for (int i = 0; i + 1 < all; ++i) line(i, i + 1);
        if (n->closedU) line(all - 1, 0);
      } else {
        for (int i = 0; i < nu; ++i)
          for (int j = 0; j < nv; ++j) {
            if (j + 1 < nv) line(i * nv + j, i * nv + j + 1);
            if (i + 1 < nu) line(i * nv + j, (i + 1) * nv + j);
          }
      }
    }
  }
}

// Delete with faces of surfaces or solids picked: they go, and the solid stays as an open polysurface.
bool App::deleteFaces() {
  if (pushPulling() || !doc_.selection().empty() || subSel_.empty()) return false;
  std::map<ObjectId, std::vector<TopoDS_Shape>> faces;
  for (auto r : subSel_) {
    const auto o = doc_.get(refObject(r));
    if (!o || o->subd || (o->kind() != GeomKind::Solid && o->kind() != GeomKind::Surface && o->kind() != GeomKind::PolySurface)) return false;
    if (isFaceRef(r)) faces[o->id].push_back(shapeOfRef(doc_, r));
  }
  if (faces.empty()) return print("Pick faces to delete; an edge or a point of a solid cannot go alone"), true;
  try {
    Transaction t(doc_, "Delete faces");
    int n = 0;
    for (auto& [id, gone] : faces) {
      Object o = *doc_.get(id);
      n += int(gone.size());
      const TopoDS_Shape rest = srf::extractFaces(o.shape, gone).first;
      if (rest.IsNull()) {
        doc_.remove(id);
        continue;
      }
      o.shape = rest, o.names = nameFresh(rest, nextTag("erase"));
      o.history.reset();
      doc_.replace(id, o);
    }
    subSel_.clear();
    print("Deleted " + std::to_string(n) + (n == 1 ? " face" : " faces"));
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Those faces could not be deleted: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("Those faces could not be deleted: ") + e.what());
  }
  return true;
}

// Delete with parts of SubD objects picked: faces go, edges and points melt into one face.
bool App::deleteSoftParts() {
  if (!doc_.selection().empty() || subSel_.empty() || !std::all_of(subSel_.begin(), subSel_.end(), [&](ObjectId r) { auto o = doc_.get(refObject(r)); return o && o->subd; })) return false;
  std::map<ObjectId, std::pair<std::set<int>, std::set<int>>> by;
  for (auto r : subSel_) {
    const auto o = doc_.get(refObject(r));
    const std::size_t i = std::size_t(refEdge(r) - 1);
    auto& [faces, edges] = by[o->id];
    if (isVertexRef(r)) {
      const Net n(o->subd->cage);
      if (i < n.vertexEdges.size()) edges.insert(n.vertexEdges[i].begin(), n.vertexEdges[i].end());
    } else if (isFaceRef(r)) {
      if (i < o->subd->faceOf.size() && o->subd->faceOf[i] >= 0) faces.insert(o->subd->faceOf[i]);
    } else if (i < o->subd->edgeOf.size() && o->subd->edgeOf[i] >= 0) {
      edges.insert(o->subd->edgeOf[i]);
    }
  }
  try {
    Transaction t(doc_, "Delete");
    for (auto& [id, k] : by) {
      Object o = *doc_.get(id);
      const SubD was = o.subd->cage;
      if (k.first.size() == was.f.size()) {
        doc_.remove(id);
        continue;
      }
      subd::reshape(o, subd::alike(k.first.empty() ? subd::dissolved(was, k.second) : subd::withoutFaces(was, k.first), was));
      o.history.reset();
      doc_.replace(id, o);
    }
    subSel_.clear();
    print("Deleted the picked parts");
  } catch (const Standard_Failure&) {   // the geometry kernel's own errors are no std::exception
    print("Could not delete the picked parts: the shape does not allow it");
  } catch (const std::exception& e) {
    print(std::string("Could not delete the picked parts: ") + e.what());
  }
  return true;
}

}  // namespace ak::app
