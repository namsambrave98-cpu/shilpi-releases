#include <akriti/geometry.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <cmath>

namespace ak {

namespace {

void pushRel(std::vector<float>& v, const gp_Pnt& p, const Vec3& o) {
  v.push_back(float(p.X() - o.x));
  v.push_back(float(p.Y() - o.y));
  v.push_back(float(p.Z() - o.z));
}

}  // namespace

DisplayMesh tessellate(const TopoDS_Shape& shape, const TessellationOptions& opt) {
  DisplayMesh m;
  if (shape.IsNull()) return m;
  m.box = geom::boundingBox(shape);
  m.origin = m.box.valid() ? m.box.center() : Vec3{};
  double diag = std::max(m.box.diagonal(), 1e-6);
  double lin = opt.linearDeflection > 0 ? opt.linearDeflection : std::clamp(diag * opt.relativeQuality, 1e-5, 50.0);
  double ang = opt.angularDeflectionDeg * 3.14159265358979323846 / 180.0;

  TopTools_IndexedMapOfShape faces, edges, verts;
  TopExp::MapShapes(shape, TopAbs_FACE, faces);
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  TopExp::MapShapes(shape, TopAbs_VERTEX, verts);

  if (faces.Extent() > 0) {
    BRepMesh_IncrementalMesh mesher(shape, lin, false, ang, true);
    (void)mesher;
  }

  // ---- faces
  for (int fi = 1; fi <= faces.Extent(); ++fi) {
    const TopoDS_Face& face = TopoDS::Face(faces(fi));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
    if (tri.IsNull()) continue;
    gp_Trsf tr = loc.Transformation();
    bool reversed = face.Orientation() == TopAbs_REVERSED;
    if (!tri->HasNormals()) tri->ComputeNormals();
    std::uint32_t base = std::uint32_t(m.positions.size() / 3);
    for (int i = 1; i <= tri->NbNodes(); ++i) {
      gp_Pnt p = tri->Node(i).Transformed(tr);
      pushRel(m.positions, p, m.origin);
      gp_Dir n = tri->Normal(i);
      n.Transform(tr);
      if (reversed) n.Reverse();
      m.normals.push_back(float(n.X()));
      m.normals.push_back(float(n.Y()));
      m.normals.push_back(float(n.Z()));
    }
    for (int i = 1; i <= tri->NbTriangles(); ++i) {
      int a, b, c;
      tri->Triangle(i).Get(a, b, c);
      if (reversed) std::swap(b, c);
      m.indices.push_back(base + a - 1);
      m.indices.push_back(base + b - 1);
      m.indices.push_back(base + c - 1);
      m.triangleFace.push_back(std::uint32_t(fi));
    }
  }

  // ---- edges, sampled by deflection so curves look smooth at any zoom
  for (int ei = 1; ei <= edges.Extent(); ++ei) {
    const TopoDS_Edge& e = TopoDS::Edge(edges(ei));
    if (BRep_Tool::Degenerated(e)) continue;
    std::vector<Vec3> poly;
    try {
      BRepAdaptor_Curve c(e);
      GCPnts_TangentialDeflection d(c, ang * 0.5, lin * 0.5, 2);
      for (int i = 1; i <= d.NbPoints(); ++i) {
        gp_Pnt p = d.Value(i);
        poly.push_back({p.X(), p.Y(), p.Z()});
      }
      if (c.GetType() == GeomAbs_Circle) {
        gp_Pnt cc = c.Circle().Location();
        m.arcCenters.push_back({cc.X(), cc.Y(), cc.Z()});
      }
      gp_Pnt mid = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
      m.edgeMidpoints.push_back({mid.X(), mid.Y(), mid.Z()});
    } catch (...) {
      continue;
    }
    for (std::size_t i = 1; i < poly.size(); ++i) {
      for (const Vec3* p : {&poly[i - 1], &poly[i]}) {
        m.edgePoints.push_back(float(p->x - m.origin.x));
        m.edgePoints.push_back(float(p->y - m.origin.y));
        m.edgePoints.push_back(float(p->z - m.origin.z));
      }
      m.segmentEdge.push_back(std::uint32_t(ei));
    }
    m.edgePolylines.push_back(std::move(poly));
  }

  for (int vi = 1; vi <= verts.Extent(); ++vi) {
    gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(verts(vi)));
    m.vertices.push_back({p.X(), p.Y(), p.Z()});
  }
  return m;
}

}  // namespace ak
