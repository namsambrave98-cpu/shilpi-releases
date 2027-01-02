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
  const int F = int(L.p.size());
  // the knots of a patch of the usual cells [0], and of one with finer ones [1]
  const int cells[2] = {N.cells, 2 * N.cells};
  TColStd_Array1OfReal knots0(1, cells[0] + 1), knots1(1, cells[1] + 1);
  TColStd_Array1OfInteger times0(1, cells[0] + 1), times1(1, cells[1] + 1);
  for (int i = 0; i <= cells[0]; ++i) knots0(i + 1) = double(i) / cells[0], times0(i + 1) = i == 0 || i == cells[0] ? 4 : 1;
  for (int i = 0; i <= cells[1]; ++i) knots1(i + 1) = double(i) / cells[1], times1(i + 1) = i == 0 || i == cells[1] ? 4 : 1;
  const auto R = halved(N.cells);
  auto point = [&](int f, int i, int j) {
    const Vec3& c = N.of(f)[std::size_t(j * (N.along(f) + 3) + i)];
    // to a thousandth of a millimetre: far under any tolerance, and a STEP file a quarter smaller. Points that two
    // patches share round alike.
    auto round = [](double x) { return std::round(x * 1000) / 1000; };
    return gp_Pnt(round(c.x), round(c.y), round(c.z));
  };
  BRep_Builder B;
  constexpr double tol = 1e-4;
  std::vector<TopoDS_Vertex> vertex(std::size_t(L.corners));
  // the point `a` steps along a patch's side, and where that is in its net
  auto place = [&](int f, int s, int a) {
    const int n = N.along(f) + 3;
    return s == 0 ? std::pair{a, 0} : s == 1 ? std::pair{n - 1, a} : s == 2 ? std::pair{n - 1 - a, n - 1} : std::pair{0, n - 1 - a};
  };
  auto sidePoint = [&](int f, int s, int a) {
    const auto [i, j] = place(f, s, a);
    return point(f, i, j);
  };
  for (int f = 0; f < F; ++f) {
    const int n = N.along(f) + 3;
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
    const int n = N.along(f) + 3;
    const bool fine = N.along(f) != N.cells;
    const auto &knots = fine ? knots1 : knots0;
    const auto &times = fine ? times1 : times0;
    TColgp_Array2OfPnt poles(1, n, 1, n);
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) poles(i + 1, j + 1) = point(f, i, j);
    // a finer patch beside a usual one takes that one's edge, in its own finer terms: no gap between them
    for (int s = 0; fine && s < 4; ++s) {
      const int g = p.nb[std::size_t(s)];
      if (g < 0 || N.along(g) != N.cells) continue;
      const int m = N.cells + 3;
      for (int a = 0; a < n; ++a) {
        gp_XYZ sum(0, 0, 0);
        for (int b = 0; b < m; ++b)
          if (R[std::size_t(a)][std::size_t(b)] != 0) sum += sidePoint(g, p.ns[std::size_t(s)], m - 1 - b).XYZ() * R[std::size_t(a)][std::size_t(b)];
        const auto [i, j] = place(f, s, a);
        poles(i + 1, j + 1) = gp_Pnt(sum);
      }
    }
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
        const int g = p.nb[S];
        const bool theirs = g >= 0 && N.along(g) < N.along(f);  // the coarser one's curve is both's
        const int m = theirs ? N.along(g) + 3 : n;
        TColgp_Array1OfPnt along(1, m);
        for (int i = 0; i < m; ++i) along(i + 1) = theirs ? sidePoint(g, p.ns[S], m - 1 - i) : sidePoint(f, s, i);
        TopoDS_Edge e;
        B.MakeEdge(e, new Geom_BSplineCurve(along, theirs ? knots0 : knots, theirs ? times0 : times, 3), tol);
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
      double away = 0;
      closest(L, N, e.p[i], L.at[i], &away);
      far[i] = float(away);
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
  const double fair = 1e-3 * std::max(how.fit.fairness, 0.0) / 0.3;
  Nets N;
  auto fitNet = [&](const Last& last) {
    while (cells > 4 && bytes(cells) > memory) --cells;
    tell("fitting one smooth net over all of them");
    N = solve(even, L, cells, fair, progress, last);
  };
  // Where the surfaces ripple, the patches were too large for what they cross: laid again, smaller there, and fitted
  // anew. Not when a number of patches was asked for. The net that stays gets a last look and is mended where needed.
  // (The points put by a crease are straightened for the net that stays only, so that the patches are laid as ever.)
  std::vector<char> rough;
  Last first{tolerance, {}};
  const bool again = !asked && !limit, toStraighten = !even.rounded.empty();
  if (again)
    first.stays = [&](const Nets& fitted) { return (rough = ripples(even, L, fitted)).empty() && !toStraighten; };
  else
    straighten(even);
  fitNet(first);
  if (!rough.empty()) {
    tell("smaller patches where the surfaces ripple");
    N = {};
    even = plain;
    setSizes(even, least, most, how.layout.follow, scale, &rough);
    L = coarsen(even, progress);
    relax(even, L, progress);
    straighten(even);
    fitNet({tolerance, {}});
  } else if (again && toStraighten) {
    straighten(even);
    fitNet({tolerance, {}});
  }
  // Ripples that are left are narrower than two cells: finer cells in those patches only. Not when the number of
  // control points was asked for, or memory has made them fewer.
  int finest = 0;
  if (how.fit.control <= 0 && cells == 10) {
    tell("finer detail where the surfaces still ripple");
    finest = finer(even, L, N, fair, tolerance, progress);
  }

  tell("making the surfaces");
  Result r;
  r.shape = shellOf(L, N, r.solid);
  r.faces = r.patches = int(L.p.size());
  r.freeform = r.faces;
  r.control = cells + 3;
  r.controlPoints = 0;
  for (int f = 0; f < int(L.p.size()); ++f) r.controlPoints += std::size_t(N.along(f) + 3) * std::size_t(N.along(f) + 3);
  r.folded = int(std::count(N.turned.begin(), N.turned.end(), char(1)));
  kinks(L, N, r);
  tell("checking the result");
  r.valid = BRepCheck_Analyzer(r.shape).IsValid();
  r.deviation = distances(even, L, N, tolerance);
  if (finest) r.notes.push_back(std::to_string(finest) + " patches have finer control points, to hold narrow detail");
  if (r.folded) r.notes.push_back(std::to_string(r.folded) + " patches turn back on themselves");
  if (!N.stray.empty()) {
    const auto at = [](const Vec3& p) { return "(" + std::to_string(std::llround(p.x)) + ", " + std::to_string(std::llround(p.y)) + ", " + std::to_string(std::llround(p.z)) + ")"; };
    std::string where = at(N.stray[0]);
    for (std::size_t i = 1; i < std::min<std::size_t>(N.stray.size(), 3); ++i) where += " " + at(N.stray[i]);
    r.notes.push_back("the surface strays from the mesh in " + std::to_string(N.stray.size()) + (N.stray.size() == 1 ? " place, at " : " places, the worst at ") + where + ": look there");
  }
  if (r.deviation.within < 0.99) r.notes.push_back("parts of the mesh lie farther off than the tolerance: more patches would follow it closer");
  return r;
}

}  // namespace ak::reverse::wrap
