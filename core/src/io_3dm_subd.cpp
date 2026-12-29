// SubD cages to and from openNURBS (internal to akriti_core; io_3dm.cpp calls these).
#include "io_3dm_subd.hpp"

#if AKRITI_HAVE_3DM
#include <map>
#include <vector>

namespace ak::subd3dm {

ON_SubD* write(const SubD& s) {
  const subd::Net n(s);
  auto* q = new ON_SubD();
  std::vector<int> sharp(s.v.size(), 0);
  for (std::size_t e = 0; e < n.edges.size(); ++e)
    if (n.edgeFaces[e].size() != 2 || sharpness(s.crease, {n.edges[e][0], n.edges[e][1]}) >= kSharp)
      for (int v : n.edges[e]) ++sharp[std::size_t(v)];
  std::vector<ON_SubDVertex*> v;
  for (std::size_t i = 0; i < s.v.size(); ++i) {
    const int k = sharp[i];
    const auto tag = s.corner.count(int(i)) || k > 2 ? ON_SubDVertexTag::Corner : k == 2 ? ON_SubDVertexTag::Crease : k == 1 ? ON_SubDVertexTag::Dart : ON_SubDVertexTag::Smooth;
    const double p[3] = {s.v[i].x, s.v[i].y, s.v[i].z};
    v.push_back(q->AddVertex(tag, p));
  }
  std::vector<ON_SubDEdge*> es;
  for (std::size_t e = 0; e < n.edges.size(); ++e) {
    const double h = n.edgeFaces[e].size() != 2 ? kSharp : sharpness(s.crease, {n.edges[e][0], n.edges[e][1]});
    es.push_back(q->AddEdge(h >= kSharp ? ON_SubDEdgeTag::Crease : ON_SubDEdgeTag::Smooth, v[std::size_t(n.edges[e][0])], v[std::size_t(n.edges[e][1])]));
    if (h > 0 && h < kSharp) es.back()->SetSharpnessForExperts(ON_SubDEdgeSharpness::FromConstant(h));
  }
  for (std::size_t i = 0; i < s.f.size(); ++i) {
    ON_SimpleArray<ON_SubDEdgePtr> side;
    for (std::size_t k = 0; k < s.f[i].size(); ++k) {
      const int e = n.faceEdges[i][k];
      side.Append(ON_SubDEdgePtr::Create(es[std::size_t(e)], n.edges[std::size_t(e)][0] == s.f[i][k] ? 0 : 1));
    }
    q->AddFace(side);
  }
  q->UpdateAllTagsAndSectorCoefficients(false);
  return q;
}

std::optional<SubD> read(const ON_SubD& q, double k) {
  SubD s;
  std::map<unsigned, int> at;
  ON_SubDVertexIterator vs = q.VertexIterator();
  for (const ON_SubDVertex* v = vs.FirstVertex(); v; v = vs.NextVertex()) {
    at[v->m_id] = int(s.v.size());
    const ON_3dPoint p = v->ControlNetPoint();
    if (v->m_vertex_tag == ON_SubDVertexTag::Corner) s.corner.insert(int(s.v.size()));
    s.v.push_back({p.x * k, p.y * k, p.z * k});
  }
  ON_SubDEdgeIterator es = q.EdgeIterator();
  for (const ON_SubDEdge* e = es.FirstEdge(); e; e = es.NextEdge()) {
    if (e->m_face_count != 2 || !e->Vertex(0) || !e->Vertex(1)) continue;
    // A soft crease that is sharper at one end than the other is taken at its middle.
    const double h = e->m_edge_tag == ON_SubDEdgeTag::Crease ? kSharp : std::min((e->EndSharpness(0u) + e->EndSharpness(1u)) / 2, kSoftest);
    if (h > 0) s.crease[subd::key(at[e->Vertex(0)->m_id], at[e->Vertex(1)->m_id])] = h;
  }
  ON_SubDFaceIterator fs = q.FaceIterator();
  for (const ON_SubDFace* f = fs.FirstFace(); f; f = fs.NextFace()) {
    std::vector<int> c;
    for (unsigned i = 0; i < f->EdgeCount(); ++i)
      if (const ON_SubDVertex* v = f->Vertex(i)) c.push_back(at[v->m_id]);
    s.f.push_back(c);
  }
  if (!subd::trouble(s).empty()) return std::nullopt;
  return subd::compact(std::move(s));
}

}  // namespace ak::subd3dm
#endif
