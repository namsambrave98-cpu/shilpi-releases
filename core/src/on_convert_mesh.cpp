// Meshes between .3dm and Akriti: positions in full precision, quads, ngons, colours, textures.
#if AKRITI_HAVE_3DM

#include <memory>
#include <vector>

#include "opennurbs_public.h"

#include "on_convert.hpp"

#include <akriti/mesh.hpp>

namespace ak::io::on3 {

TopoDS_Shape meshToShape(const ON_Mesh& m, double scale) {
  Mesh out;
  const int nv = m.VertexCount();
  for (int i = 0; i < nv; ++i) {
    const ON_3dPoint p = m.Vertex(i);
    out.v.push_back(Vec3{p.x, p.y, p.z} * scale);
  }
  if (m.HasVertexNormals())
    for (int i = 0; i < nv; ++i) out.n.push_back({m.m_N[i].x, m.m_N[i].y, m.m_N[i].z});
  if (m.HasTextureCoordinates())
    for (int i = 0; i < nv; ++i) out.uv.push_back({m.m_T[i].x, m.m_T[i].y});
  if (m.HasVertexColors())
    for (int i = 0; i < nv; ++i)
      out.color.push_back({std::uint8_t(m.m_C[i].Red()), std::uint8_t(m.m_C[i].Green()), std::uint8_t(m.m_C[i].Blue()), 255});
  std::vector<int> now(std::size_t(m.FaceCount()), -1);
  for (int i = 0; i < m.FaceCount(); ++i) {
    const int* v = m.m_F[i].vi;
    bool ok = true;
    for (int k = 0; k < 4; ++k) ok = ok && v[k] >= 0 && v[k] < nv;
    if (!ok) continue;
    now[std::size_t(i)] = int(out.f.size());
    out.f.push_back({v[0], v[1], v[2], v[3]});
  }
  for (int i = 0; i < m.NgonCount(); ++i)
    if (const ON_MeshNgon* g = m.Ngon(i)) {
      std::vector<int> f;
      for (unsigned k = 0; k < g->m_Fcount; ++k)
        if (g->m_fi[k] < now.size() && now[g->m_fi[k]] >= 0) f.push_back(now[g->m_fi[k]]);
      if (f.size() > 1) out.ngons.push_back(f);
    }
  return mesh::toShape(std::move(out));
}

ON_Mesh* shapeToMesh(const TopoDS_Shape& s) {
  auto m = mesh::of(s);
  if (!m) return nullptr;
  auto out = std::make_unique<ON_Mesh>(int(m->f.size()), int(m->v.size()), true, !m->uv.empty());
  ON_3dPointArray& at = out->DoublePrecisionVertices();  // once: asking again would clear it
  for (auto& p : m->v) at.Append(ON_3dPoint(p.x, p.y, p.z));
  out->UpdateSinglePrecisionVertices();
  const auto n = mesh::normals(*m);
  for (std::size_t i = 0; i < m->v.size(); ++i) {
    out->SetVertexNormal(int(i), ON_3dVector(n[i].x, n[i].y, n[i].z));
    if (!m->uv.empty()) out->SetTextureCoord(int(i), m->uv[i][0], m->uv[i][1]);
    if (!m->color.empty()) out->m_C.Append(ON_Color(m->color[i].r, m->color[i].g, m->color[i].b));
  }
  for (std::size_t i = 0; i < m->f.size(); ++i) {
    const auto& f = m->f[i];
    if (f.quad()) out->SetQuad(int(i), f.a, f.b, f.c, f.d);
    else out->SetTriangle(int(i), f.a, f.b, f.c);
  }
  for (auto& g : m->ngons) {
    ON_SimpleArray<unsigned> f;
    for (int x : g) f.Append(unsigned(x));
    out->AddNgon(f);
  }
  return out.release();
}

}  // namespace ak::io::on3

#endif
