// check3dm: measures how faithfully Akriti reads and writes Rhino .3dm files.
// For each file it compares what openNURBS itself reads (the reference) with what Akriti
// imports, then writes the file back out and compares again. Prints one row per file.
//   check3dm file1.3dm [file2.3dm ...]
#include <akriti/document.hpp>
#include <akriti/io.hpp>

#include "opennurbs_public.h"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

struct Totals {
  int faces = 0, meshless = 0, curves = 0, breps = 0, rationalCurves = 0, periodicCurves = 0, meshes = 0, points = 0;
  double area = 0, length = 0;
};

double unitsToMm(const ONX_Model& m) {
  return ON::UnitScale(m.m_settings.m_ModelUnitsAndTolerances.m_unit_system, ON::LengthUnitSystem::Millimeters);
}

Totals reference(const std::string& path) {
  ONX_Model m;
  Totals t;
  if (!m.Read(path.c_str())) return t;
  const double s = unitsToMm(m);
  ONX_ModelComponentIterator it(m, ON_ModelComponent::Type::ModelGeometry);
  for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
    auto* g = ON_ModelGeometryComponent::Cast(c);
    if (!g) continue;
    const ON_Geometry* geo = g->Geometry(nullptr);
    if (!geo) continue;
    if (auto* cv = ON_Curve::Cast(geo)) {
      ++t.curves;
      // Length by fine sampling (public openNURBS has no exact length).
      ON_Interval dom = cv->Domain();
      ON_3dPoint prev = cv->PointAt(dom.Min());
      for (int k = 1; k <= 4000; ++k) {
        ON_3dPoint p = cv->PointAt(dom.ParameterAt(k / 4000.0));
        t.length += prev.DistanceTo(p) * s;
        prev = p;
      }
      ON_NurbsCurve nc;
      if (cv->GetNurbForm(nc)) {
        t.rationalCurves += nc.IsRational() ? 1 : 0;
        t.periodicCurves += nc.IsPeriodic() ? 1 : 0;
      }
      continue;
    }
    if (ON_Mesh::Cast(geo)) {
      ++t.meshes;
      continue;
    }
    if (ON_Point::Cast(geo) || ON_PointCloud::Cast(geo)) {
      ++t.points;
      continue;
    }
    ON_Brep* owned = nullptr;
    const ON_Brep* b = ON_Brep::Cast(geo);
    if (!b) {
      if (auto* srf = ON_Surface::Cast(geo)) owned = srf->BrepForm();
      else if (auto* ex = ON_Extrusion::Cast(geo)) owned = ex->BrepForm();
      b = owned;
    }
    if (b && std::getenv("CHECK3DM_TRIMS")) {
      for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_BrepFace& f = b->m_F[fi];
        ON_Interval ud = f.Domain(0), vd = f.Domain(1);
        std::printf("ref face %d srf u[%g,%g] v[%g,%g] closed u%d v%d periodic u%d v%d\n", fi, ud[0], ud[1], vd[0], vd[1],
                    int(f.IsClosed(0)), int(f.IsClosed(1)), int(f.IsPeriodic(0)), int(f.IsPeriodic(1)));
        for (int li = 0; li < f.m_li.Count(); ++li) {
          const ON_BrepLoop& L = b->m_L[f.m_li[li]];
          for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
            const ON_BrepTrim& T = b->m_T[L.m_ti[ti]];
            ON_3dPoint a = T.PointAtStart(), z = T.PointAtEnd(), m = T.PointAt(T.Domain().Mid());
            std::printf("   loop %d trim %d type %d iso %d edge %d rev %d (%g,%g)->(%g,%g) mid (%g,%g)\n", li, ti, int(T.m_type),
                        int(T.m_iso), T.m_ei, int(T.m_bRev3d), a.x, a.y, z.x, z.y, m.x, m.y);
          }
        }
      }
    }
    if (b) {
      ++t.breps;
      t.faces += b->m_F.Count();
      // Rhino saves a render mesh with each face: its area is a close, independent reference.
      for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_Mesh* rm = b->m_F[fi].Mesh(ON::render_mesh);
        if (!rm) {
          t.meshless++;
          continue;
        }
        for (int k = 0; k < rm->m_F.Count(); ++k) {
          const ON_MeshFace& mf = rm->m_F[k];
          ON_3dPoint a = rm->m_V[mf.vi[0]], bb = rm->m_V[mf.vi[1]], c = rm->m_V[mf.vi[2]], dd = rm->m_V[mf.vi[3]];
          t.area += 0.5 * ON_CrossProduct(bb - a, c - a).Length() * s * s;
          if (mf.IsQuad()) t.area += 0.5 * ON_CrossProduct(c - a, dd - a).Length() * s * s;
        }
      }
    }
    delete owned;
  }
  return t;
}

Totals akriti(const ak::Document& d) {
  Totals t;
  for (auto id : d.objectIds()) {
    auto o = d.get(id);
    if (!o) continue;
    switch (o->kind()) {
      case ak::GeomKind::Curve: {
        ++t.curves;
        GProp_GProps g;
        BRepGProp::LinearProperties(o->shape, g);
        t.length += g.Mass();
        break;
      }
      case ak::GeomKind::Surface:
      case ak::GeomKind::PolySurface:
      case ak::GeomKind::Solid: {
        ++t.breps;
        GProp_GProps g;
        BRepGProp::SurfaceProperties(o->shape, g, 1e-9);
        t.area += g.Mass();
        for (TopExp_Explorer e(o->shape, TopAbs_FACE); e.More(); e.Next()) ++t.faces;
        break;
      }
      case ak::GeomKind::Mesh: ++t.meshes; break;
      case ak::GeomKind::Point: ++t.points; break;
      default: break;
    }
  }
  return t;
}

double rel(double a, double b) { return std::abs(a - b) / std::max({1e-9, std::abs(a), std::abs(b)}); }

}  // namespace

int main(int argc, char** argv) {
  std::printf("%-34s %6s %6s %6s | %10s %10s %8s | %8s %8s\n", "file", "crv", "brep", "mesh", "ref area", "akriti",
              "err", "back", "err");
  int bad = 0;
  for (int i = 1; i < argc; ++i) {
    std::string path = argv[i];
    Totals ref = reference(path);
    ak::Document d;
    std::string note;
    try {
      auto rep = ak::io::importFile(d, path);
      if (rep.skipped) note += " skipped " + std::to_string(rep.skipped);
    } catch (const std::exception& e) {
      note += std::string(" import failed: ") + e.what();
    }
    Totals got = akriti(d);
    auto out = (std::filesystem::temp_directory_path() / "check3dm-out.3dm").string();
    ak::io::ExportOptions opt;
    opt.visibleOnly = false;
    Totals back;
    try {
      ak::io::exportFile(d, out, opt);
      back = reference(out);
    } catch (const std::exception& e) {
      note += std::string(" export failed: ") + e.what();
    }
    // Exact Akriti area against Rhino's render mesh (a mesh is a little smaller), then
    // Akriti's own reading of the file it wrote, which must match to the digit.
    ak::Document again;
    Totals back2;
    try {
      ak::io::importFile(again, out);
      back2 = akriti(again);
    } catch (...) {
    }
    if (rel(got.length, ref.length) > 1e-3) note += " length differs";
    if (std::getenv("CHECK3DM_DETAIL")) {
      // Object by object: area as read, and after writing that one object alone and reading it back.
      for (auto id : d.objectIds()) {
        auto o = d.get(id);
        if (!o || o->kind() < ak::GeomKind::Surface) continue;
        ak::Document one;
        ak::Object copy = *o;
        copy.id = 0;
        one.add(copy);
        auto p1 = (std::filesystem::temp_directory_path() / "check3dm-one.3dm").string();
        Totals a = akriti(one), b;
        try {
          ak::io::exportFile(one, p1, opt);
          ak::Document r;
          ak::io::importFile(r, p1);
          b = akriti(r);
        } catch (...) {
        }
        bool valid = BRepCheck_Analyzer(o->shape).IsValid();
        if (!valid) std::printf("   object #%d as read is not valid\n", int(id));
        if (rel(a.area, b.area) > 1e-6 || a.faces != b.faces)
          std::printf("   object #%d %s: area %.6g -> %.6g, faces %d -> %d\n", int(id), ak::geomKindName(o->kind()), a.area,
                      b.area, a.faces, b.faces);
      }
    }
    double e1 = ref.meshless ? 0 : rel(ref.area, got.area), e2 = rel(got.area, back2.area);
    bool ok = e1 < 2e-2 && e2 < 1e-5 && got.faces == ref.faces && got.curves == ref.curves && back.curves == got.curves &&
              back.rationalCurves >= std::min(ref.rationalCurves, got.curves) && back.periodicCurves >= ref.periodicCurves &&
              got.breps == ref.breps;
    if (!ok) ++bad;
    std::printf("%-34s %2d/%-3d %2d/%-3d %2d/%-3d | %10.4g %10.4g %8.1e | %8.4g %8.1e %s faces %d/%d len %.4g/%.4g crv-back %d rat %d/%d per %d/%d%s\n",
                std::filesystem::path(path).filename().string().c_str(), got.curves, ref.curves, got.breps, ref.breps,
                got.meshes, ref.meshes, ref.area, got.area, e1, back2.area, e2, ok ? "ok" : "CHECK", got.faces, ref.faces, got.length, ref.length, back.curves,
                back.rationalCurves, ref.rationalCurves, back.periodicCurves, ref.periodicCurves, note.c_str());
  }
  std::printf("%d of %d files need a look\n", bad, argc - 1);
  return bad ? 1 : 0;
}
