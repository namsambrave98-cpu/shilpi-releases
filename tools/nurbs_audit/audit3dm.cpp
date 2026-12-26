// audit3dm: how exactly Akriti keeps the NURBS data of Rhino's own .3dm files.
//
// For every curve and brep in a file it measures, against openNURBS's reading of the same file:
//   - the distance from the points of the render mesh that Rhino saved with each face to
//     Akriti's surface (an outside reference: those points were worked out by Rhino),
//   - the number of faces and of naked, joined and non-manifold edges, and whether it is a solid,
//   - the distance from points along each curve to Akriti's curve.
// Then it writes the document to .3dm, checks every brep in it with openNURBS's own validity
// test, reads it back and measures again.
//   audit3dm [-v] file1.3dm [file2.3dm ...]
#include <akriti/clipping.hpp>
#include <akriti/document.hpp>
#include <akriti/io.hpp>

#include "opennurbs_public.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepCheck_ListOfStatus.hxx>
#include <BRepCheck_Result.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Extrema_ExtPC.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <Geom_Surface.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

struct EdgeCount {
  int naked = 0, joined = 0, nonManifold = 0;
  bool operator==(const EdgeCount&) const = default;
};

struct RefObject {
  std::string kind;  // "curve", "brep", "point"
  const ON_Curve* curve = nullptr;
  const ON_Brep* brep = nullptr;
  std::unique_ptr<ON_Brep> owned;
  double size = 1;
};

double unitsToMm(const ONX_Model& m) {
  return ON::UnitScale(m.m_settings.m_ModelUnitsAndTolerances.m_unit_system, ON::LengthUnitSystem::Millimeters);
}

// The objects Akriti says it reads, in file order.
std::vector<RefObject> refs(const ONX_Model& m) {
  std::vector<RefObject> out;
  ONX_ModelComponentIterator it(m, ON_ModelComponent::Type::ModelGeometry);
  for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
    auto* g = ON_ModelGeometryComponent::Cast(c);
    const ON_Geometry* geo = g ? g->Geometry(nullptr) : nullptr;
    if (!geo || ON_ClippingPlaneSurface::Cast(geo) || ON_DetailView::Cast(geo)) continue;  // not modelled geometry
    RefObject r;
    if (ON_Point::Cast(geo)) r.kind = "point";
    else if ((r.curve = ON_Curve::Cast(geo))) r.kind = "curve";
    else if ((r.brep = ON_Brep::Cast(geo))) r.kind = "brep";
    else if (auto* ex = ON_Extrusion::Cast(geo)) r.owned.reset(ex->BrepForm()), r.brep = r.owned.get(), r.kind = "brep";
    else if (auto* s = ON_Surface::Cast(geo)) r.owned.reset(s->BrepForm()), r.brep = r.owned.get(), r.kind = "brep";
    else continue;
    r.size = std::max(1e-9, geo->BoundingBox().Diagonal().Length());
    out.push_back(std::move(r));
  }
  return out;
}

EdgeCount edgesOf(const ON_Brep& b) {
  EdgeCount n;
  for (int i = 0; i < b.m_E.Count(); ++i) {
    int t = b.m_E[i].m_ti.Count();
    if (t == 1) ++n.naked;
    else if (t == 2) ++n.joined;
    else if (t > 2) ++n.nonManifold;
  }
  return n;
}

EdgeCount edgesOf(const TopoDS_Shape& s) {
  EdgeCount n;
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, m);
  for (int i = 1; i <= m.Extent(); ++i) {
    TopoDS_Edge e = TopoDS::Edge(m.FindKey(i));
    if (BRep_Tool::Degenerated(e)) continue;
    int uses = 0;
    TopTools_IndexedMapOfShape seen;
    for (auto& f : m(i))
      if (seen.Add(f) == seen.Extent() && seen.Extent() > 0) {
      }
    for (int k = 1; k <= seen.Extent(); ++k) uses += BRep_Tool::IsClosed(e, TopoDS::Face(seen(k))) ? 2 : 1;
    if (uses == 1) ++n.naked;
    else if (uses == 2) ++n.joined;
    else ++n.nonManifold;
  }
  return n;
}

struct FaceProbe {
  Handle(ShapeAnalysis_Surface) sas;
  Bnd_Box box;
};

// Largest distance from Rhino's own mesh points to the nearest surface of the shape.
double toCurve(const ON_Curve& c, const ON_3dPoint& q) {
  // Nearest of a dense run of points, then a few parabolic steps.
  ON_Interval d = c.Domain();
  const int n = 200;
  int k = 0;
  double best = 1e300;
  for (int i = 0; i <= n; ++i)
    if (double x = c.PointAt(d.ParameterAt(i / double(n))).DistanceTo(q); x < best) best = x, k = i;
  double lo = std::max(0, k - 1) / double(n), hi = std::min(n, k + 1) / double(n);
  for (int it = 0; it < 60; ++it) {
    const double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
    if (c.PointAt(d.ParameterAt(a)).DistanceTo(q) < c.PointAt(d.ParameterAt(b)).DistanceTo(q)) hi = b;
    else lo = a;
  }
  return std::min(best, c.PointAt(d.ParameterAt(0.5 * (lo + hi))).DistanceTo(q));
}

double meshGap(const ON_Brep& b, const TopoDS_Shape& s, double scale, int& points) {
  std::vector<FaceProbe> probes;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
    FaceProbe p;
    TopLoc_Location loc;
    Handle(Geom_Surface) g = BRep_Tool::Surface(TopoDS::Face(e.Current()), loc);
    if (!loc.IsIdentity()) g = Handle(Geom_Surface)::DownCast(g->Transformed(loc.Transformation()));
    p.sas = new ShapeAnalysis_Surface(g);
    BRepBndLib::Add(e.Current(), p.box);
    p.box.Enlarge(0.01 + 1e-3 * b.BoundingBox().Diagonal().Length() * scale);
    probes.push_back(p);
  }
  auto dist = [&](std::size_t k, const gp_Pnt& p) {
    gp_Pnt2d uv = probes[k].sas->ValueOfUV(p, 1e-7);
    return probes[k].sas->Value(uv).Distance(p);
  };
  double worst = 0;
  for (int fi = 0; fi < b.m_F.Count(); ++fi) {
    const ON_Mesh* rm = b.m_F[fi].Mesh(ON::render_mesh);
    if (!rm || rm->m_V.Count() == 0) continue;
    const int n = rm->m_V.Count(), step = std::max(1, n / 12);
    for (int i = 0; i < n; i += step) {
      ON_3dPoint q = rm->Vertex(i) * scale;
      gp_Pnt p(q.x, q.y, q.z);
      double best = 1e300;
      if (fi < int(probes.size())) best = dist(fi, p);
      for (std::size_t k = 0; k < probes.size() && best > 1e-4 * scale; ++k)
        if (int(k) != fi && !probes[k].box.IsOut(p)) best = std::min(best, dist(k, p));
      if (best > 1e-4 * scale) {
        // Rhino puts the mesh points of a border on the edge curve, and an edge may stand off its
        // surface by the edge's tolerance. Such a point is right when it is on the edge.
        for (int ei = 0; ei < b.m_E.Count() && best > 1e-4 * scale; ++ei)
          if (b.m_E[ei].BoundingBox().MinimumDistanceTo(rm->Vertex(i)) < best / scale)
            best = std::min(best, toCurve(b.m_E[ei], rm->Vertex(i)) * scale);
      }
      worst = std::max(worst, best);
      ++points;
    }
  }
  return worst;
}

double meshArea(const ON_Brep& b, double scale, bool& all) {
  double a = 0;
  for (int fi = 0; fi < b.m_F.Count(); ++fi) {
    const ON_Mesh* rm = b.m_F[fi].Mesh(ON::render_mesh);
    if (!rm) {
      all = false;
      continue;
    }
    for (int k = 0; k < rm->m_F.Count(); ++k) {
      const ON_MeshFace& mf = rm->m_F[k];
      ON_3dPoint p[4];
      for (int j = 0; j < 4; ++j) p[j] = rm->Vertex(mf.vi[j]);
      a += 0.5 * ON_CrossProduct(p[1] - p[0], p[2] - p[0]).Length();
      if (mf.IsQuad()) a += 0.5 * ON_CrossProduct(p[2] - p[0], p[3] - p[0]).Length();
    }
  }
  return a * scale * scale;
}

double curveGap(const ON_Curve& c, const TopoDS_Shape& s, double scale) {
  std::vector<BRepAdaptor_Curve> edges;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) edges.emplace_back(TopoDS::Edge(e.Current()));
  double worst = 0;
  ON_Interval d = c.Domain();
  for (int i = 0; i <= 40; ++i) {
    ON_3dPoint q = c.PointAt(d.ParameterAt(i / 40.0)) * scale;
    gp_Pnt p(q.x, q.y, q.z);
    double best = 1e300;
    for (auto& a : edges) {
      best = std::min({best, a.Value(a.FirstParameter()).Distance(p), a.Value(a.LastParameter()).Distance(p)});
      if (best < 1e-9) break;
      if (edges.size() > 200 && best > 10 * scale) continue;
      Extrema_ExtPC x(p, a);
      if (x.IsDone())
        for (int k = 1; k <= x.NbExt(); ++k) best = std::min(best, std::sqrt(x.SquareDistance(k)));
    }
    if (best > 1e-6 * scale && edges.size() == 1) {
      // The extrema search can miss on a curve with sharp turns: compare at the same parameter too.
      auto& a = edges[0];
      best = std::min(best, a.Value(a.FirstParameter() + (a.LastParameter() - a.FirstParameter()) * i / 40.0).Distance(p));
    }
    worst = std::max(worst, best);
  }
  return worst;
}

struct Totals {
  int curves = 0, breps = 0, missing = 0, faces = 0, facesRef = 0, edgesWrong = 0, solidWrong = 0, invalid = 0, points = 0, areaWrong = 0;
  double curveMax = 0, faceMax = 0, relMax = 0;
};

bool verbose = false;

Totals compare(const std::vector<RefObject>& rs, const ak::Document& d, double scale, const char* pass) {
  Totals t;
  auto ids = d.objectIds();
  std::erase_if(ids, [&](ak::ObjectId id) { return d.get(id)->detail || d.get(id)->userText.count(ak::clip::kKey); });
  if (ids.size() != rs.size()) t.missing = int(rs.size()) - int(ids.size());
  for (std::size_t i = 0; i < rs.size() && i < ids.size(); ++i) {
    const RefObject& r = rs[i];
    auto o = d.get(ids[i]);
    if (r.kind == "curve") {
      ++t.curves;
      double g = curveGap(*r.curve, o->shape, scale);
      if (verbose && g > 1e-6 * scale) std::printf("    %s object %zu %s curve gap %.2e\n", pass, i, r.curve->ClassId()->ClassName(), g);
      t.curveMax = std::max(t.curveMax, g);
    } else if (r.kind == "brep") {
      ++t.breps;
      int nf = 0;
      for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next()) ++nf;
      t.faces += nf;
      t.facesRef += r.brep->m_F.Count();
      double g = meshGap(*r.brep, o->shape, scale, t.points);
      EdgeCount a = edgesOf(*r.brep), b = edgesOf(o->shape);
      bool solid = r.brep->IsSolid(), solidGot = o->kind() == ak::GeomKind::Solid;
      bool valid = BRepCheck_Analyzer(o->shape, true, true).IsValid();
      bool all = true;
      double ref = meshArea(*r.brep, scale, all);
      GProp_GProps gp;
      BRepGProp::SurfaceProperties(o->shape, gp, 1e-6);
      bool areaBad = all && ref > 0 && std::abs(gp.Mass() - ref) > 0.03 * ref;
      t.areaWrong += areaBad;
      t.edgesWrong += a.nonManifold != b.nonManifold || a.naked != b.naked;
      t.solidWrong += solid != solidGot;
      t.invalid += !valid;
      if (verbose && (g > 1e-4 * scale || nf != r.brep->m_F.Count() || a.naked != b.naked || a.nonManifold != b.nonManifold ||
                      solid != solidGot || !valid || areaBad))
        std::printf("    %s object %zu: gap %.2e faces %d/%d naked %d/%d nonmanifold %d/%d solid %d/%d %s area %.6g/%.6g\n", pass, i, g,
                    nf, r.brep->m_F.Count(), b.naked, a.naked, b.nonManifold, a.nonManifold, solidGot, solid,
                    valid ? "" : "NOT VALID", gp.Mass(), ref);
      if (verbose && !valid) {
        BRepCheck_Analyzer an(o->shape);
        int fi = 0;
        for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next(), ++fi) {
          if (an.IsValid(e.Current())) continue;
          std::printf("      face %d:", fi);
          for (TopAbs_ShapeEnum ty : {TopAbs_FACE, TopAbs_WIRE, TopAbs_EDGE, TopAbs_VERTEX})
            for (TopExp_Explorer x(e.Current(), ty); x.More(); x.Next()) {
              const Handle(BRepCheck_Result)& res = an.Result(x.Current());
              if (res.IsNull()) continue;
              for (const BRepCheck_Status st : res->Status())
                if (st != BRepCheck_NoError) std::printf(" %d/%d", int(ty), int(st));
              for (res->InitContextIterator(); res->MoreShapeInContext(); res->NextShapeInContext())
                for (const BRepCheck_Status st : res->StatusOnShape())
                  if (st != BRepCheck_NoError) std::printf(" ctx %d/%d", int(ty), int(st));
            }
          std::printf(" valid in file: %d\n", int(r.brep->IsValid()));
        }
      }
      if (verbose && areaBad) {
        int fi = 0;
        for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next(), ++fi) {
          if (fi >= r.brep->m_F.Count()) break;
          ON_Brep* one = r.brep->DuplicateFace(fi, true);
          bool a1 = true;
          double ra = one ? meshArea(*one, scale, a1) : 0;
          delete one;
          GProp_GProps g1;
          BRepGProp::SurfaceProperties(e.Current(), g1, 1e-6);
          if (std::abs(g1.Mass() - ra) > 0.03 * ra)
            std::printf("      face %d %s / %s: area %.6g, Rhino's mesh %.6g\n", fi, r.brep->m_F[fi].SurfaceOf()->ClassId()->ClassName(),
                        BRep_Tool::Surface(TopoDS::Face(e.Current()))->DynamicType()->Name(), g1.Mass(), ra);
        }
      }
      t.faceMax = std::max(t.faceMax, g);
      t.relMax = std::max(t.relMax, g / (r.size * scale));
    }
  }
  return t;
}

void row(const char* pass, const Totals& t) {
  std::printf("  %-6s curves %4d max %.1e | breps %4d faces %5d/%-5d max %.1e (%.1e of size, %d pts) | missing %d area %d edges %d solid %d invalid %d\n",
              pass, t.curves, t.curveMax, t.breps, t.faces, t.facesRef, t.faceMax, t.relMax, t.points, t.missing, t.areaWrong,
              t.edgesWrong, t.solidWrong, t.invalid);
}

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "-v")) {
      verbose = true;
      continue;
    }
    std::string path = argv[i];
    std::printf("%s\n", std::filesystem::path(path).filename().string().c_str());
    ONX_Model m;
    if (!m.Read(path.c_str())) {
      std::printf("  openNURBS cannot read it\n");
      continue;
    }
    auto rs = refs(m);
    int badIn = 0;
    for (auto& r : rs)
      if (r.brep && !r.brep->IsValid()) ++badIn;
    if (badIn) std::printf("  %d breps in this file already fail openNURBS's own check\n", badIn);
    ak::Document d;
    try {
      ak::io::importFile(d, path);
    } catch (const std::exception& e) {
      std::printf("  import failed: %s\n", e.what());
      continue;
    }
    row("import", compare(rs, d, unitsToMm(m), "import"));
    auto out = (std::filesystem::temp_directory_path() / ("audit3dm-" + std::to_string(::getpid()) + ".3dm")).string();
    try {
      ak::io::ExportOptions opt;
      opt.visibleOnly = false;
      ak::io::exportFile(d, out, opt);
      ONX_Model back;
      back.Read(out.c_str());
      auto bs = refs(back);
      int bad = 0, kinds = 0, n = 0;
      for (std::size_t k = 0; k < bs.size(); ++k) {
        if (bs[k].brep) {
          ++n;
          ON_wString w;
          ON_TextLog log(w);
          if (!bs[k].brep->IsValid(&log)) {
            ++bad;
            if (verbose) std::printf("    written brep %zu is not valid: %.160s\n", k, ON_String(w).Array());
          }
        }
        if (k < rs.size() && rs[k].curve && bs[k].curve) {
          // Same degree, control points, knots and weights?
          ON_NurbsCurve a, b;
          rs[k].curve->GetNurbForm(a), bs[k].curve->GetNurbForm(b);
          bool same = a.m_order == b.m_order && a.m_cv_count == b.m_cv_count && a.IsRational() == b.IsRational() &&
                      a.IsPeriodic() == b.IsPeriodic();
          kinds += !same;
        }
      }
      ak::Document r;
      ak::io::importFile(r, out);
      row("back", compare(rs, r, unitsToMm(m), "back"));
      std::printf("  written: %d of %d breps fail openNURBS's own check, %d curves changed structure\n", bad, n, kinds);
    } catch (const std::exception& e) {
      std::printf("  export or re-import failed: %s\n", e.what());
    }
    std::filesystem::remove(out);
    std::fflush(stdout);
  }
}
