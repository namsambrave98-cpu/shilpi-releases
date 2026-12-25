// Joined curves edited piece by piece. See nurbs_joined.hpp.
#include "nurbs_joined.hpp"

#include <akriti/geometry.hpp>
#include <akriti/nurbs.hpp>

#include "occt_util.hpp"

#include <Geom_Line.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TopExp_Explorer.hxx>

#include <algorithm>

namespace ak::nurbs {

using occ::P;
using occ::toVec;

namespace {
Chain::Seg lineSeg(const gp_Pnt& a, const gp_Pnt& b) { return {new Geom_Line(a, gp_Dir(gp_Vec(a, b))), 0, a.Distance(b)}; }
Handle(Geom_BSplineCurve) lineCurve(const gp_Pnt& a, const gp_Pnt& b) {
  TColgp_Array1OfPnt p(1, 2);
  p(1) = a, p(2) = b;
  TColStd_Array1OfReal k(1, 2);
  k(1) = 0, k(2) = std::max(a.Distance(b), 1e-9);
  TColStd_Array1OfInteger m(1, 2);
  m(1) = m(2) = 2;
  return new Geom_BSplineCurve(p, k, m, 1);
}
constexpr double kSame = 1e-7;
}  // namespace

bool isJoined(const TopoDS_Shape& s) {
  if (!isCurveShape(s)) return false;
  TopExp_Explorer e(s, TopAbs_EDGE);
  e.Next();
  return e.More();
}

Joined::Joined(const TopoDS_Shape& s) {
  const Chain k(s);
  for (auto& g : k.segs) {
    Chain one;
    one.segs = {g};
    const Handle(Geom_BSplineCurve) c = curveNurbs(one.shape());
    if (!pieces.empty() && pieces.back().c->EndPoint().Distance(c->StartPoint()) > 1e-3) throw GeometryError("the pieces of this curve are not joined end to end; Explode it first");
    if (c->Degree() == 1 && c->NbPoles() > 2) {  // straight pieces in one edge
      for (int i = 1; i < c->NbPoles(); ++i) {
        if (c->Pole(i).Distance(c->Pole(i + 1)) < kSame) continue;
        pieces.push_back({lineSeg(c->Pole(i), c->Pole(i + 1)), lineCurve(c->Pole(i), c->Pole(i + 1)), false});
      }
    } else {
      pieces.push_back({g, c, false});
    }
  }
  closed = k.closed(1e-5);
}

int Joined::count() const {
  int n = 0;
  for (auto& p : pieces) n += p.c->NbPoles() - 1;
  return closed ? n : n + 1;
}

std::size_t Joined::nearestPiece(const Vec3& p) const {
  std::size_t best = 0;
  double d = 1e300;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    auto& c = pieces[i].c;
    const double x = c->Value(nearestParameter(c, c->FirstParameter(), c->LastParameter(), P(p))).Distance(P(p));
    if (x < d - 1e-9) d = x, best = i;
  }
  return best;
}

std::size_t Joined::endPiece(const Vec3& p) const {
  if (closed) throw GeometryError("the curve is closed, so it has no end to change");
  return pieces.back().c->EndPoint().Distance(P(p)) < pieces.front().c->StartPoint().Distance(P(p)) ? pieces.size() - 1 : 0;
}

void Joined::remove(int k) {
  std::vector<std::size_t> in;
  int pole = 0;
  at(k, [&](std::size_t i, int j) { in.push_back(i), pole = j; });
  if (in.empty()) throw GeometryError("no such control point");
  if (in.size() == 1) {
    Piece& p = pieces[in[0]];
    if (p.line()) {  // the open end of a line: the line goes
      if (pieces.size() == 1) throw GeometryError("two control points have to stay");
      pieces.erase(pieces.begin() + std::ptrdiff_t(in[0]));
      return;
    }
    set(in[0], removeControlPoint(curveShape(p.c), toVec(p.c->Pole(pole + 1))));
    return;
  }
  // A joint. Between two lines, one line takes their place.
  std::size_t a = in[0], b = in[1];
  if (a == 0 && b + 1 == pieces.size() && k == 0) std::swap(a, b);  // where a closed curve starts
  if (!pieces[a].line() || !pieces[b].line()) throw GeometryError("two different pieces meet at that point, so it cannot be taken out; Explode the curve first");
  if (pieces.size() < 3 || (closed && pieces.size() < 4)) throw GeometryError(closed ? "three corners have to stay" : "two control points have to stay");
  const gp_Pnt from = pieces[a].c->StartPoint(), to = pieces[b].c->EndPoint();
  set(a, lineCurve(from, to));
  pieces.erase(pieces.begin() + std::ptrdiff_t(b));
}

TopoDS_Shape Joined::shape() const {
  Chain r;
  for (auto& p : pieces) {
    if (!p.changed) {
      r.segs.push_back(p.was);
    } else if (p.c->Degree() == 1) {
      for (int i = 1; i < p.c->NbPoles(); ++i)
        if (p.c->Pole(i).Distance(p.c->Pole(i + 1)) >= kSame) r.segs.push_back(lineSeg(p.c->Pole(i), p.c->Pole(i + 1)));
    } else {
      r.segs.push_back({Handle(Geom_Curve)(p.c), p.c->FirstParameter(), p.c->LastParameter()});
    }
  }
  return r.shape();
}

}  // namespace ak::nurbs
