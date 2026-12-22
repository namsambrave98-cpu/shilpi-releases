#include <akriti/naming.hpp>

#include <BRepBuilderAPI_MakeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepTools_History.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <atomic>
#include <map>
#include <tuple>

namespace ak {

namespace {

std::atomic<std::uint64_t> g_tagCounter{0};

// Deterministic order for faces that came from one source: by centroid, then area.
std::tuple<double, double, double, double> faceKey(const TopoDS_Shape& f) {
  GProp_GProps p;
  BRepGProp::SurfaceProperties(f, p);
  gp_Pnt c = p.CentreOfMass();
  auto r = [](double v) { return std::round(v * 1e6) / 1e6; };
  return {r(c.X()), r(c.Y()), r(c.Z()), r(p.Mass())};
}

// Generic access to Modified / Generated / IsDeleted for both history kinds.
struct HistoryView {
  BRepBuilderAPI_MakeShape* mk = nullptr;
  const BRepTools_History* h = nullptr;
  bool valid() const { return mk || h; }
  TopTools_ListOfShape modified(const TopoDS_Shape& s) const {
    if (mk) return mk->Modified(s);
    if (h && h->HasModified()) return h->Modified(s);
    return {};
  }
  TopTools_ListOfShape generated(const TopoDS_Shape& s) const {
    if (mk) return mk->Generated(s);
    if (h && h->HasGenerated()) return h->Generated(s);
    return {};
  }
  bool deleted(const TopoDS_Shape& s) const {
    if (mk) return mk->IsDeleted(s);
    if (h) return h->IsRemoved(s);
    return false;
  }
};

FaceNames propagate(const std::vector<NamedShape>& inputs, const TopoDS_Shape& result, const HistoryView& hv,
                    const std::string& tag) {
  FaceNames out;
  if (result.IsNull()) return out;
  TopTools_IndexedMapOfShape resFaces;
  TopExp::MapShapes(result, TopAbs_FACE, resFaces);
  out.faces.assign(resFaces.Extent(), std::string());

  // Collect candidate (result face index -> list of name candidates).
  std::vector<std::vector<std::string>> cands(resFaces.Extent());
  auto assignFrom = [&](const std::string& baseName, const TopTools_ListOfShape& imgs, bool generated) {
    std::vector<int> idx;
    for (auto it = imgs.cbegin(); it != imgs.cend(); ++it) {
      if (it->ShapeType() != TopAbs_FACE) continue;
      int i = resFaces.FindIndex(*it);
      if (i > 0) idx.push_back(i - 1);
    }
    if (idx.empty()) return;
    if (idx.size() > 1)
      std::sort(idx.begin(), idx.end(), [&](int a, int b) { return faceKey(resFaces(a + 1)) < faceKey(resFaces(b + 1)); });
    for (std::size_t k = 0; k < idx.size(); ++k) {
      std::string n = generated ? tag + "(" + baseName + ")" : baseName;
      if (idx.size() > 1) n += "/" + std::to_string(k + 1);
      cands[idx[k]].push_back(n);
    }
  };

  for (auto& in : inputs) {
    TopTools_IndexedMapOfShape inFaces;
    TopExp::MapShapes(in.shape, TopAbs_FACE, inFaces);
    for (int i = 1; i <= inFaces.Extent(); ++i) {
      const TopoDS_Shape& f = inFaces(i);
      std::string nm = (i - 1 < (int)in.names.faces.size() && !in.names.faces[i - 1].empty())
                           ? in.names.faces[i - 1]
                           : tag + ".I" + std::to_string(i);
      // Unchanged face still present in the result.
      int same = resFaces.FindIndex(f);
      if (same > 0) {
        cands[same - 1].push_back(nm);
        continue;
      }
      if (hv.valid()) {
        assignFrom(nm, hv.modified(f), false);
        assignFrom(nm, hv.generated(f), true);
      }
    }
    if (hv.valid()) {
      // Faces generated from edges (fillets, chamfers, sweeps of a profile edge).
      TopTools_IndexedMapOfShape inEdges;
      TopExp::MapShapes(in.shape, TopAbs_EDGE, inEdges);
      auto en = edgeNames(in.shape, in.names);
      for (int i = 1; i <= inEdges.Extent(); ++i) assignFrom(en[i - 1], hv.generated(inEdges(i)), true);
      // Faces generated from vertices (corner patches of fillets).
      TopTools_IndexedMapOfShape inVerts;
      TopExp::MapShapes(in.shape, TopAbs_VERTEX, inVerts);
      for (int i = 1; i <= inVerts.Extent(); ++i)
        assignFrom(tag + ".V" + std::to_string(i), hv.generated(inVerts(i)), true);
    }
  }

  // Pick one name per face; ties broken by the first candidate. Names must be unique.
  std::map<std::string, int> used;
  int fresh = 0;
  for (int i = 0; i < resFaces.Extent(); ++i) {
    std::string n = cands[i].empty() ? tag + ".N" + std::to_string(++fresh) : cands[i].front();
    if (used[n]++ > 0) n += "#" + std::to_string(used[n]);
    out.faces[i] = n;
  }
  return out;
}

std::string edgeNameFromFaces(std::vector<std::string> fs) {
  std::sort(fs.begin(), fs.end());
  fs.erase(std::unique(fs.begin(), fs.end()), fs.end());
  std::string n = "E[";
  for (std::size_t i = 0; i < fs.size(); ++i) {
    if (i) n += "|";
    n += fs[i];
  }
  if (fs.size() == 1) n += "|free";
  return n + "]";
}

}  // namespace

FaceNames nameFresh(const TopoDS_Shape& shape, const std::string& tag) {
  FaceNames n;
  if (shape.IsNull()) return n;
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  n.faces.reserve(faces.Extent());
  for (int i = 1; i <= faces.Extent(); ++i) n.faces.push_back(tag + ".F" + std::to_string(i));
  return n;
}

FaceNames propagateNames(const std::vector<NamedShape>& inputs, const TopoDS_Shape& result,
                         BRepBuilderAPI_MakeShape* history, const std::string& tag) {
  HistoryView hv;
  hv.mk = history;
  return propagate(inputs, result, hv, tag);
}

FaceNames propagateNames(const std::vector<NamedShape>& inputs, const TopoDS_Shape& result,
                         const BRepTools_History* history, const std::string& tag) {
  HistoryView hv;
  hv.h = history;
  return propagate(inputs, result, hv, tag);
}

std::vector<std::string> edgeNames(const TopoDS_Shape& shape, const FaceNames& names) {
  std::vector<std::string> out;
  if (shape.IsNull()) return out;
  TopTools_IndexedMapOfShape edges, faces;
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  TopTools_IndexedDataMapOfShapeListOfShape e2f;
  TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, e2f);
  out.resize(edges.Extent());
  std::map<std::string, int> used;
  for (int i = 1; i <= edges.Extent(); ++i) {
    std::vector<std::string> fs;
    int k = e2f.FindIndex(edges(i));
    if (k > 0) {
      for (auto it = e2f(k).cbegin(); it != e2f(k).cend(); ++it) {
        int fi = faces.FindIndex(*it);
        if (fi > 0 && fi - 1 < (int)names.faces.size()) fs.push_back(names.faces[fi - 1]);
      }
    }
    std::string n = fs.empty() ? "E" + std::to_string(i) : edgeNameFromFaces(fs);
    // Two faces can meet along more than one edge (a cylinder seam, a split edge).
    if (used[n]++ > 0) n += "#" + std::to_string(used[n]);
    out[i - 1] = n;
  }
  return out;
}

TopoDS_Shape findFace(const TopoDS_Shape& shape, const FaceNames& names, const std::string& name) {
  TopTools_IndexedMapOfShape faces;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  for (int i = 1; i <= faces.Extent() && i - 1 < (int)names.faces.size(); ++i)
    if (names.faces[i - 1] == name) return faces(i);
  return {};
}

TopoDS_Shape findEdge(const TopoDS_Shape& shape, const FaceNames& names, const std::string& name) {
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  auto en = edgeNames(shape, names);
  for (int i = 1; i <= edges.Extent(); ++i)
    if (en[i - 1] == name) return edges(i);
  return {};
}

std::string nextTag(const std::string& op) { return op + "#" + std::to_string(++g_tagCounter); }

}  // namespace ak
