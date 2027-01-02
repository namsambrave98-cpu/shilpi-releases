// The patches as surfaces: one bicubic spline each, with edges and corners shared, and how good the whole is.
#include "wrap.hpp"

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

namespace ak::reverse::wrap {
namespace {

TopoDS_Shape shellOf(const Layout& L, const Nets& N, bool& solid) {
  const int F = int(L.p.size()), k = N.cells, n = k + 3;
  TColStd_Array1OfReal knots(1, k + 1);
  TColStd_Array1OfInteger times(1, k + 1);
  for (int i = 0; i <= k; ++i) knots(i + 1) = double(i) / k, times(i + 1) = i == 0 || i == k ? 4 : 1;
  auto point = [&](int f, int i, int j) {
    const Vec3& c = N.c[std::size_t(f) * std::size_t(n) * std::size_t(n) + std::size_t(j * n + i)];
    // to a thousandth of a millimetre: far under any tolerance, and a STEP file a quarter smaller. Points that two
    // patches share round alike.
    auto round = [](double x) { return std::round(x * 1000) / 1000; };
    return gp_Pnt(round(c.x), round(c.y), round(c.z));
  };
  BRep_Builder B;
  constexpr double tol = 1e-4;
  std::vector<TopoDS_Vertex> vertex(std::size_t(L.corners));
  for (int f = 0; f < F; ++f) {
    const int at[4][2] = {{0, 0}, {n - 1, 0}, {n - 1, n - 1}, {0, n - 1}};
    for (std::size_t s = 0; s < 4; ++s) {
      TopoDS_Vertex& v = vertex[std::size_t(L.p[std::size_t(f)].v[s])];
      if (v.IsNull()) B.MakeVertex(v, point(f, at[s][0], at[s][1]), tol);
    }
  }
  // patches that join, edge to edge, are one shell
  std::vector<int> part(std::size_t(F), -1);
  int parts = 0;
  for (int f = 0; f < F; ++f) {
    if (part[std::size_t(f)] >= 0) continue;
    std::vector<int> todo{f};
    part[std::size_t(f)] = parts;
    while (!todo.empty()) {
      const int g = todo.back();
      todo.pop_back();
      for (int h : L.p[std::size_t(g)].nb)
        if (h >= 0 && part[std::size_t(h)] < 0) part[std::size_t(h)] = parts, todo.push_back(h);
    }
    ++parts;
  }
  std::vector<TopoDS_Shell> shells(std::size_t(parts), TopoDS_Shell{});
  std::vector<char> closed(std::size_t(parts), 1);
  for (auto& x : shells) B.MakeShell(x);
  std::vector<std::array<TopoDS_Edge, 4>> edge(std::size_t(F), std::array<TopoDS_Edge, 4>{});
  for (int f = 0; f < F; ++f) {
    const Patch& p = L.p[std::size_t(f)];
    TColgp_Array2OfPnt poles(1, n, 1, n);
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) poles(i + 1, j + 1) = point(f, i, j);
    const Handle(Geom_BSplineSurface) surface = new Geom_BSplineSurface(poles, knots, knots, times, times, 3, 3);
    TopoDS_Face face;
    B.MakeFace(face, surface, tol);
    TopoDS_Wire wire;
    B.MakeWire(wire);
    for (int s = 0; s < 4; ++s) {
      const std::size_t S = std::size_t(s);
      const bool mine = edge[std::size_t(f)][S].IsNull();
      if (p.nb[S] < 0) closed[std::size_t(part[std::size_t(f)])] = 0;
      if (mine) {
        TColgp_Array1OfPnt along(1, n);
        for (int i = 0; i < n; ++i) along(i + 1) = s == 0 ? point(f, i, 0) : s == 1 ? point(f, n - 1, i) : s == 2 ? point(f, n - 1 - i, n - 1) : point(f, 0, n - 1 - i);
        TopoDS_Edge e;
        B.MakeEdge(e, new Geom_BSplineCurve(along, knots, times, 3), tol);
        B.Range(e, 0, 1);
        TopoDS_Vertex v0 = vertex[std::size_t(p.v[S])], v1 = vertex[std::size_t(p.v[(S + 1) % 4])];
        v0.Orientation(TopAbs_FORWARD), v1.Orientation(TopAbs_REVERSED);
        B.Add(e, v0), B.Add(e, v1);
        edge[std::size_t(f)][S] = e;
        if (p.nb[S] >= 0) edge[std::size_t(p.nb[S])][std::size_t(p.ns[S])] = e;
      }
      gp_Pnt2d from(s == 1 || s == 2 ? 1 : 0, s >= 2 ? 1 : 0);
      gp_Dir2d way(s == 0 ? 1 : s == 2 ? -1 : 0, s == 1 ? 1 : s == 3 ? -1 : 0);
      if (!mine) {
        from.Translate(gp_Vec2d(way));
        way.Reverse();
      }
      TopoDS_Edge& e = edge[std::size_t(f)][S];
      B.UpdateEdge(e, new Geom2d_Line(from, way), face, tol);
      B.Range(e, face, 0, 1);
      B.SameParameter(e, true), B.SameRange(e, true);
      TopoDS_Edge turned = e;
      turned.Orientation(mine ? TopAbs_FORWARD : TopAbs_REVERSED);
      B.Add(wire, turned);
    }
    wire.Closed(true);
    B.Add(face, wire);
    B.Add(shells[std::size_t(part[std::size_t(f)])], face);
    if ((f & 511) == 0) work::check();
  }
  // a closed shell is a solid that faces outwards
  std::vector<TopoDS_Shape> out;
  solid = parts > 0;
  for (std::size_t i = 0; i < shells.size(); ++i) {
    if (!closed[i]) {
      solid = false;
      out.push_back(shells[i]);
      continue;
    }
    shells[i].Closed(true);
    TopoDS_Solid body = BRepBuilderAPI_MakeSolid(shells[i]).Solid();
    GProp_GProps props;
    BRepGProp::VolumeProperties(body, props);
    if (props.Mass() < 0) body.Reverse();
    out.push_back(body);
  }
  if (out.size() == 1) return out[0];
  TopoDS_Compound all;
  B.MakeCompound(all);
  for (auto& x : out) B.Add(all, x);
  return all;
}

// The angle between neighbouring patches along the sides that are meant to be smooth.
void kinks(const Layout& L, const Nets& N, Result& r) {
  constexpr int kAlong = 8;
  const std::size_t F = L.p.size();
  std::vector<double> worst(F, 0);
  std::vector<int> kinked(F, 0), measured(F, 0);
  pieces(F, 32, [&](std::size_t lo, std::size_t hi) {
    for (std::size_t f = lo; f < hi; ++f)
      for (int s = 0; s < 4; ++s) {
        const Patch& p = L.p[f];
        const int g = p.nb[std::size_t(s)];
        if (g < int(f) || p.line[std::size_t(s)]) continue;
        for (int q = 0; q < kAlong; ++q) {
          const double x = (q + .5) / kAlong;
          double u, v, u2, v2;
          fromLocal(s, x, 0, u, v);
          fromLocal(p.ns[std::size_t(s)], 1 - x, 0, u2, v2);
          Vec3 a, b, c, d;
          onNet(N, int(f), u, v, &a, &b);
          onNet(N, g, u2, v2, &c, &d);
          const double angle = angleBetween(a.cross(b), c.cross(d));
          worst[f] = std::max(worst[f], angle);
          kinked[f] += angle > 1, ++measured[f];
        }
      }
  });
  r.worstKink = worst.empty() ? 0 : *std::max_element(worst.begin(), worst.end());
  const double all = std::accumulate(measured.begin(), measured.end(), 0.0);
  r.kinked = all > 0 ? std::accumulate(kinked.begin(), kinked.end(), 0.0) / all : 0;
}

// How far the mesh's points lie from the net. Each knows its place on a patch, so the foot point is found from there,
// over into the next patch where it lies across a side: exact, and a small part of the time of measuring afresh.
Deviation distances(const Even& e, const Layout& L, const Nets& N, double tolerance) {
  const std::size_t n = e.p.size();
  std::vector<float> far(n, -1);
  pieces(n, 4096, [&](std::size_t lo, std::size_t hi) {
    for (std::size_t i = lo; i < hi; ++i) {
      if (!e.given[i]) continue;
      Spot at = L.at[i];
      double best = 1e300;
      for (int step = 0; step < 8; ++step) {
        Vec3 du, dv;
        const Vec3 d = e.p[i] - onNet(N, at.f, at.u, at.v, &du, &dv);
        best = std::min(best, d.length());
        const double a = du.dot(du), b = du.dot(dv), c = dv.dot(dv), x = d.dot(du), y = d.dot(dv), det = a * c - b * b;
        if (!(det > 1e-12 * a * c)) break;
        double u = at.u + (c * x - b * y) / det, v = at.v + (a * y - b * x) / det;
        // the side it would leave by, if any
        const double out[4] = {-v, u - 1, v - 1, -u};
        const int side = int(std::max_element(out, out + 4) - out);
        const Patch& p = L.p[std::size_t(at.f)];
        const double cu = std::clamp(u, 0.0, 1.0), cv = std::clamp(v, 0.0, 1.0);
        if (out[side] > 0 && p.nb[std::size_t(side)] >= 0) {
          double along, in;
          toLocal(side, cu, cv, along, in);
          Spot next;
          next.f = p.nb[std::size_t(side)];
          fromLocal(p.ns[std::size_t(side)], 1 - along, std::min(out[side], 0.5), next.u, next.v);
          if (step < 6) {
            at = next;
            continue;
          }
        }
        at.u = cu, at.v = cv;
      }
      far[i] = float(std::min(best, (e.p[i] - onNet(N, at.f, at.u, at.v)).length()));
    }
  });
  Deviation d;
  std::size_t in = 0;
  for (float x : far) {
    if (x < 0) continue;
    const double v = x;
    d.max = std::max(d.max, v), d.mean += v, d.rms += v * v, in += v <= tolerance, ++d.points;
  }
  if (d.points) d.mean /= double(d.points), d.rms = std::sqrt(d.rms / double(d.points)), d.within = double(in) / double(d.points);
  return d;
}

}  // namespace

Result surfaces(const Soup& s, const AutoOptions& how, double tolerance, const Progress& progress) {
  auto tell = [&](const std::string& what) {
    if (progress) progress(what);
  };
  tell("evening out the mesh");
  Even even = evenMesh(s, progress);
  // Patches from about three to about twenty of the mesh's own sides: what a scan of this density can hold.
  const double least = std::clamp(3 * even.spacing, even.across * 0.001, even.across * 0.02);
  const double most = std::clamp(21 * even.spacing, 2 * least, even.across * 0.15);
  // a looser tolerance than usual takes larger patches
  const double usual = niceTolerance(even.across);
  double scale = how.fit.tolerance > usual ? std::min(std::sqrt(how.fit.tolerance / usual), 3.0) : 1.0;
  const Even plain = even;
  setSizes(even, least, most, how.layout.follow, scale);
  const double asked = how.layout.patches > 0 ? how.layout.patches : 0, limit = how.maxPatches > 0 ? how.maxPatches : 0;
  tell("laying patches");
  Layout L = coarsen(even, progress);
  // a number of patches asked for, or a limit: the sizes are set again to suit
  const double have = double(L.p.size());
  double want = asked > 0 ? asked : have;
  if (limit > 0) want = std::min(want, limit);
  if (std::abs(want - have) > 0.25 * want) {
    scale *= std::sqrt(have / want);
    even = plain;
    setSizes(even, least, most * std::max(scale, 1.0), how.layout.follow, scale);
    L = coarsen(even, progress);
  }
  tell(std::to_string(L.p.size()) + " patches: placing every point on them");
  relax(even, L, progress);
  // Ten cells along a patch side; fewer when memory is short.
  const double memory = how.fit.memory > 0 ? how.fit.memory : 4e9;
  int cells = how.fit.control > 0 ? std::clamp(how.fit.control - 3, 4, 16) : 10;
  auto bytes = [&](int k) { return double(L.p.size()) * double(k + 3) * double(k + 3) * 450 + double(even.p.size()) * 420; };
  while (cells > 4 && bytes(cells) > memory) --cells;
  tell("fitting one smooth net over all of them");
  const double fair = 1e-3 * std::max(how.fit.fairness, 0.0) / 0.3;
  Nets N = solve(even, L, cells, fair, progress);
  // Where the surfaces ripple, the patches were too large for what they cross: laid again, smaller there, and fitted
  // anew. Not when a number of patches was asked for.
  if (!asked && !limit) {
    const std::vector<char> rough = ripples(even, L, N);
    if (!rough.empty()) {
      tell("smaller patches where the surfaces ripple");
      N = {};
      even = plain;
      setSizes(even, least, most, how.layout.follow, scale, &rough);
      L = coarsen(even, progress);
      relax(even, L, progress);
      while (cells > 4 && bytes(cells) > memory) --cells;
      tell("fitting one smooth net over all of them");
      N = solve(even, L, cells, fair, progress);
    }
  }

  tell("making the surfaces");
  Result r;
  r.shape = shellOf(L, N, r.solid);
  r.faces = r.patches = int(L.p.size());
  r.freeform = r.faces;
  r.control = cells + 3;
  r.controlPoints = L.p.size() * std::size_t(cells + 3) * std::size_t(cells + 3);
  r.folded = int(std::count(N.turned.begin(), N.turned.end(), char(1)));
  kinks(L, N, r);
  tell("checking the result");
  r.valid = BRepCheck_Analyzer(r.shape).IsValid();
  r.deviation = distances(even, L, N, tolerance);
  if (r.folded) r.notes.push_back(std::to_string(r.folded) + " patches turn back on themselves");
  if (r.deviation.within < 0.99) r.notes.push_back("parts of the mesh lie farther off than the tolerance: more patches would follow it closer");
  return r;
}

}  // namespace ak::reverse::wrap
