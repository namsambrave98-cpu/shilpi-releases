#include <akriti/blocks.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/sections.hpp>

#include "occt_util.hpp"

#include <BOPAlgo_Tools.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ak::sections {

Plane frameOf(const clip::ClipPlane& p) {
  Plane f;
  Vec3 n = p.normal.normalized();
  Vec3 x = std::abs(n.z) > 0.999 ? Vec3{n.z > 0 ? 1.0 : -1.0, 0, 0} : Vec3{0, 0, 1}.cross(n);
  f.xAxis = x.normalized();
  f.yAxis = n.cross(f.xAxis).normalized();
  f.origin = n * p.origin.dot(n);   // the point of the plane nearest the world origin
  return f;
}

namespace {

bool inside(const Plane& f, const BBox& b, double& u0, double& u1, double& v0, double& v1) {
  Vec3 n = f.normal();
  double lo = 1e300, hi = -1e300;
  u0 = v0 = 1e300, u1 = v1 = -1e300;
  for (int i = 0; i < 8; ++i) {
    Vec3 p{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
    Vec3 d = p - f.origin;
    double w = d.dot(n), u = d.dot(f.xAxis), v = d.dot(f.yAxis);
    lo = std::min(lo, w), hi = std::max(hi, w);
    u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
  }
  double pad = std::max({1.0, (u1 - u0) * 0.05, (v1 - v0) * 0.05});
  u0 -= pad, u1 += pad, v0 -= pad, v1 += pad;
  return lo <= 1e-9 && hi >= -1e-9;
}

TopoDS_Shape compoundOf(const std::vector<TopoDS_Shape>& v) {
  if (v.empty()) return {};
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  for (auto& s : v) b.Add(c, s);
  return c;
}

}  // namespace

void cut(const TopoDS_Shape& shape, const Plane& f, bool fillOpen, TopoDS_Shape& region, TopoDS_Shape& outline) {
  region.Nullify(), outline.Nullify();
  if (shape.IsNull()) return;
  BBox box = geom::boundingBox(shape);
  if (!box.valid()) return;
  gp_Pln pln(gp_Ax3(occ::P(f.origin), occ::D(f.normal()), occ::D(f.xAxis)));
  if (auto m = mesh::of(shape)) {
    double u0, u1, v0, v1;
    if (!inside(f, box, u0, u1, v0, v1)) return;
    std::vector<TopoDS_Shape> lines, loops;
    for (auto& l : mesh::section(*m, f)) {
      if (l.size() < 2) continue;
      const bool ring = l.size() > 3 && (l.front() - l.back()).length() < 1e-5;
      if (ring) l.pop_back();
      auto s = geom::polyline(l, ring).shape;
      lines.push_back(s);
      if (ring) loops.push_back(s);
    }
    outline = compoundOf(lines);
    if (!loops.empty() && (fillOpen || mesh::closed(*m))) try {
        region = geom::planarSurface(loops).shape;
      } catch (const std::exception&) {
      }
    return;
  }
  std::vector<TopoDS_Shape> faces, edges;
  auto addFaces = [&](const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape em;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
      faces.push_back(e.Current());
      TopExp::MapShapes(e.Current(), TopAbs_EDGE, em);
    }
    for (int i = 1; i <= em.Extent(); ++i)
      if (!BRep_Tool::Degenerated(TopoDS::Edge(em(i)))) edges.push_back(em(i));
  };
  auto cutOpen = [&](const TopoDS_Shape& s) {
    BRepAlgoAPI_Section sec(s, pln, false);
    sec.Approximation(true);
    sec.Build();
    if (!sec.IsDone() || sec.HasErrors()) return;
    if (fillOpen) {
      TopoDS_Shape wires, filled;
      if (BOPAlgo_Tools::EdgesToWires(sec.Shape(), wires) == 0 && BOPAlgo_Tools::WiresToFaces(wires, filled)) {
        TopExp_Explorer e(filled, TopAbs_FACE);
        if (e.More()) {
          addFaces(filled);
          return;
        }
      }
    }
    for (TopExp_Explorer e(sec.Shape(), TopAbs_EDGE); e.More(); e.Next()) edges.push_back(e.Current());
  };
  try {
    double u0, u1, v0, v1;
    if (!inside(f, box, u0, u1, v0, v1)) return;
    bool anySolid = false;
    for (TopExp_Explorer e(shape, TopAbs_SOLID); e.More(); e.Next()) {
      anySolid = true;
      BBox sb = geom::boundingBox(e.Current());
      if (!sb.valid() || !inside(f, sb, u0, u1, v0, v1)) continue;
      TopoDS_Face tool = BRepBuilderAPI_MakeFace(pln, u0, u1, v0, v1).Face();
      BRepAlgoAPI_Common com(tool, e.Current());
      if (com.IsDone() && !com.HasErrors()) addFaces(com.Shape());
      else cutOpen(e.Current());
    }
    // Shells and faces that belong to no solid.
    if (!anySolid && TopExp_Explorer(shape, TopAbs_FACE).More()) cutOpen(shape);
  } catch (const Standard_Failure&) {
    // Keep whatever was found; a failed cut must not stop the drawing.
  }
  region = compoundOf(faces);
  outline = compoundOf(edges);
}

std::vector<Cut> cuts(const Document& doc, const ViewContext& view, std::size_t limit) {
  std::vector<Cut> out;
  auto planes = clip::active(doc, limit, view);
  if (planes.empty()) return out;
  struct Kept {
    TopoDS_Shape shape;
    Plane frame;
    bool fillOpen;
    TopoDS_Shape region, outline;
  };
  // By the shape's own data, which the entry keeps alive so its address stays its own.
  thread_local std::unordered_multimap<const void*, Kept> cache;
  auto looks = doc.layerLooks(view);
  const auto objects = blocks::flat(doc, view);
  for (std::size_t k = 0; k < planes.size(); ++k) {
    if (planes[k].back && planes[k].options.depth < 1e-6) continue;   // a slice with no thickness has one face
    Plane frame = frameOf(planes[k]);
    auto planeObj = doc.get(planes[k].id);
    for (auto& o : objects) {
      const ObjectId id = o->id;
      if (o->space != 0 || o->annotation || o->detail || clip::isClippingPlane(*o)) continue;
      auto lk = looks.find(o->layer);
      if (lk != looks.end() && !lk->second.visible) continue;
      if (!doc.isVisible(*o, view) || !clip::cuts(planes[k], *o)) continue;
      auto kind = o->kind();
      if (kind != GeomKind::Solid && kind != GeomKind::PolySurface && kind != GeomKind::Surface && kind != GeomKind::Mesh) continue;
      auto* st = doc.sectionStyle(*o, planeObj.get());
      bool fill = st && st->fillOpen;
      const void* key = o->shape.TShape().get();
      const Kept* it = nullptr;
      auto range = cache.equal_range(key);
      for (auto e = range.first; e != range.second; ++e)
        if (e->second.shape.IsEqual(o->shape) && e->second.frame == frame && e->second.fillOpen == fill) it = &e->second;
      if (!it) {
        if (cache.size() > 4000) cache.clear();
        Kept c{o->shape, frame, fill, {}, {}};
        cut(o->shape, frame, fill, c.region, c.outline);
        it = &cache.emplace(key, c)->second;
      }
      if (it->region.IsNull() && it->outline.IsNull()) continue;
      out.push_back({id, planes[k].id, int(k), it->region, it->outline, frame, planes[k].back});
    }
  }
  return out;
}

std::vector<Loop> loops(const TopoDS_Shape& region, const Plane& f, double deflection) {
  std::vector<Loop> out;
  if (region.IsNull()) return out;
  for (TopExp_Explorer w(region, TopAbs_WIRE); w.More(); w.Next()) {
    Loop loop;
    for (BRepTools_WireExplorer e(TopoDS::Wire(w.Current())); e.More(); e.Next()) {
      TopoDS_Edge ed = e.Current();
      if (BRep_Tool::Degenerated(ed)) continue;
      BRepAdaptor_Curve c(ed);
      std::vector<gp_Pnt> pts;
      if (c.GetType() == GeomAbs_Line) pts = {c.Value(c.FirstParameter()), c.Value(c.LastParameter())};
      else {
        GCPnts_QuasiUniformDeflection q(c, std::max(deflection, 1e-5));
        if (!q.IsDone()) continue;
        for (int i = 1; i <= q.NbPoints(); ++i) pts.push_back(q.Value(i));
      }
      if (ed.Orientation() == TopAbs_REVERSED) std::reverse(pts.begin(), pts.end());
      for (std::size_t i = loop.empty() ? 0 : 1; i < pts.size(); ++i) {
        Vec3 d = occ::toVec(pts[i]) - f.origin;
        loop.push_back({d.dot(f.xAxis), d.dot(f.yAxis)});
      }
    }
    if (loop.size() >= 3) out.push_back(loop);
  }
  return out;
}

std::vector<std::array<double, 4>> hatchLines(const std::vector<Loop>& ls, const HatchPattern& pat, double scale,
                                              double angleDeg) {
  std::vector<std::array<double, 4>> out;
  if (ls.empty() || scale <= 0) return out;
  const double kRad = 3.14159265358979323846 / 180;
  for (auto& h : pat.lines) {
    double a = (h.angleDeg + angleDeg) * kRad, c = std::cos(a), s = std::sin(a);
    double off = h.offsetY * scale, shift = h.offsetX * scale;
    if (std::abs(off) < 1e-9) continue;
    // The base point turns with the whole pattern, then the loops go into the line's axes.
    double r = angleDeg * kRad;
    double bx = (h.baseX * std::cos(r) - h.baseY * std::sin(r)) * scale, by = (h.baseX * std::sin(r) + h.baseY * std::cos(r)) * scale;
    std::vector<Loop> q = ls;
    double y0 = 1e300, y1 = -1e300;
    for (auto& l : q)
      for (auto& p : l) {
        double x = p[0] - bx, y = p[1] - by;
        p = {x * c + y * s, -x * s + y * c};
        y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
      }
    long long n0 = (long long)std::floor(std::min(y0 / off, y1 / off)), n1 = (long long)std::ceil(std::max(y0 / off, y1 / off));
    if (n1 - n0 > 200000) continue;
    double total = 0;
    for (double d : h.dashes) total += d * scale;
    for (long long n = n0; n <= n1; ++n) {
      double y = double(n) * off;
      std::vector<double> xs;
      for (auto& l : q)
        for (std::size_t i = 0; i < l.size(); ++i) {
          auto &p0 = l[i], &p1 = l[(i + 1) % l.size()];
          if ((p0[1] <= y) == (p1[1] <= y)) continue;
          xs.push_back(p0[0] + (p1[0] - p0[0]) * (y - p0[1]) / (p1[1] - p0[1]));
        }
      std::sort(xs.begin(), xs.end());
      auto put = [&](double xa, double xb) {
        if (xb - xa < 1e-9) return;
        out.push_back({bx + xa * c - y * s, by + xa * s + y * c, bx + xb * c - y * s, by + xb * s + y * c});
      };
      for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
        double xa = xs[i], xb = xs[i + 1];
        if (h.dashes.size() < 2 || total <= 1e-9) {
          put(xa, xb);
          continue;
        }
        double start = double(n) * shift;
        double k = std::floor((xa - start) / total);
        if ((xb - xa) / total > 100000) {
          put(xa, xb);
          continue;
        }
        for (double at = start + k * total; at < xb;) {
          for (std::size_t d = 0; d < h.dashes.size(); ++d) {
            double len = h.dashes[d] * scale;
            if (d % 2 == 0) put(std::max(at, xa), std::min(at + std::max(len, 1e-6), xb));
            at += len;
          }
        }
      }
    }
  }
  return out;
}

TopoDS_Shape clipped(const TopoDS_Shape& s, const std::vector<clip::ClipPlane>& planes) {
  TopoDS_Shape cur = s;
  for (auto& p : planes) {
    BBox b = geom::boundingBox(cur);
    if (!b.valid()) return {};
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i < 8; ++i) {
      Vec3 q{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
      double h = (q - p.origin).dot(p.normal);
      lo = std::min(lo, h), hi = std::max(hi, h);
    }
    if (hi <= 1e-9) continue;    // nothing to take away
    if (lo >= -1e-9) return {};  // all of it goes
    Plane f = sections::frameOf(p);
    Vec3 c = b.center() - f.origin;
    double r = b.diagonal() + 1, u = c.dot(f.xAxis), v = c.dot(f.yAxis);
    gp_Pln pln(gp_Ax3(occ::P(f.origin), occ::D(f.normal()), occ::D(f.xAxis)));
    TopoDS_Face face = BRepBuilderAPI_MakeFace(pln, u - r, u + r, v - r, v + r).Face();
    TopoDS_Shape away = BRepPrimAPI_MakePrism(face, occ::V(f.normal() * (hi + r))).Shape();
    BRepAlgoAPI_Cut cut(cur, away);
    if (cut.IsDone() && !cut.HasErrors()) cur = cut.Shape();
  }
  return cur;
}

}  // namespace ak::sections
