// A curve made of several pieces (a polyline, a rectangle, a joined curve) edited as NURBS: its pieces
// stay pieces, lines stay lines, and the control points are counted through, joints once (internal).
#pragma once
#include "curve_chain.hpp"
#include "nurbs_core.hpp"

#include <Geom_BSplineCurve.hxx>

#include <vector>

namespace ak::nurbs {

bool isJoined(const TopoDS_Shape& s);  // a curve of more than one edge

struct Joined {
  struct Piece {
    Chain::Seg was;                 // as it is in the object; used again unless it changed
    Handle(Geom_BSplineCurve) c;    // running the way the whole curve does
    bool changed = false;
    bool line() const { return c->Degree() == 1 && c->NbPoles() == 2; }
  };
  std::vector<Piece> pieces;
  bool closed = false;

  explicit Joined(const TopoDS_Shape& s);  // throws when the pieces are not end to end
  int count() const;                       // control points
  // Calls f(piece, number of the control point in it) for each piece that has control point k: two at a joint.
  template <class F>
  void at(int k, F f) {
    int off = 0;
    const int n = count();
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      const int last = pieces[i].c->NbPoles() - 1;
      if (k >= off && k <= off + last) f(i, k - off);
      else if (closed && k == 0 && off + last == n) f(i, last);
      off += last;
    }
  }
  std::size_t nearestPiece(const Vec3& p) const;
  std::size_t endPiece(const Vec3& nearTo) const;  // the first or the last, whichever ends nearer; open curves
  void set(std::size_t piece, const Handle(Geom_BSplineCurve)& c) { pieces[piece].c = c, pieces[piece].changed = true; }
  void set(std::size_t piece, const TopoDS_Shape& s) { set(piece, curveNurbs(s)); }
  void remove(int k);                              // control point k
  TopoDS_Shape shape() const;
};

}  // namespace ak::nurbs
