// What a surface that leaves an edge has to start with (internal to akriti_core).
//
// A surface leaving an edge of another one is written as the other surface run on past its edge,
// S(s, t) = B(-k(t) s, t). Its first rows of control points follow from the value and the first two
// derivatives across the edge, so position, tangent plane and curvature agree along the whole edge
// and not only at sample points. Targets give those derivatives: whole sides of a NURBS surface
// exactly, any other edge from the face next to it, and a chain of edges piece by piece.
#pragma once

#include <akriti/nurbs.hpp>

#include "nurbs_core.hpp"

#include <Geom2d_Curve.hxx>
#include <Geom_Curve.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace ak::nurbs {

TopoDS_Edge oneEdge(const TopoDS_Shape& s);
gp_Vec euclid(const double* h, const double* d);  // velocity from homogeneous value and derivative
inline gp_Pnt place(const Num& p) { return gp_Pnt(p[0] / p[3], p[1] / p[3], p[2] / p[3]); }

// ---- the face next to an edge, seen from a point of the edge
struct Local {
  gp_Pnt p;
  gp_Vec t;    // along the edge, unit
  gp_Vec n;    // surface normal, unit
  gp_Vec out;  // in the tangent plane, across the edge, away from the face, unit
  double k = 0;  // normal curvature in that direction, along n
  bool ok = false;
  double bend(const gp_Vec& dir) const;  // normal curvature in any direction of the tangent plane
  gp_Vec du, dv;
  double E = 0, F = 0, G = 0, L = 0, M = 0, N = 0;
};

class EdgeOnFace {
 public:
  EdgeOnFace(const TopoDS_Edge& e, const TopoDS_Face& f);
  double a() const { return a_; }
  double b() const { return b_; }
  const Handle(Geom_Curve)& curve() const { return curve_; }
  Local at(double x) const;

 private:
  TopoDS_Face face_;
  bool rev_ = false;
  Handle(Geom_Curve) curve_;
  Handle(Geom_Surface) s_;
  Handle(Geom2d_Curve) pc_;
  double a_ = 0, b_ = 1;
};

// ---- sides of a NURBS surface
// The side of the surface an edge runs along from corner to corner: 0 u start, 1 u end,
// 2 v start, 3 v end; -1 when it is not a whole side.
int sideOf(const Handle(Geom_BSplineSurface)& s, const TopoDS_Edge& e, double tol);
Net fromSide(const Handle(Geom_BSplineSurface)& s, int side);  // turned so the side is at the start of u
Handle(Geom_BSplineSurface) backToSurface(Net n, int side);
Num flat(const Spline& s);
struct Rows {  // value and first two derivatives across a side, as splines along it over [0, 1]
  Spline h0, h1, h2;
};
Rows rowsAt(const Net& n);

// ---- targets
struct Start {  // homogeneous value and derivatives across
  std::array<Num, 3> h;
};
struct Cross {        // how the surface leaves the edge at one place
  double speed = 1;   // mm per unit
  double turn = 0;    // radians from the usual direction, towards where t rises
  double slide = 0;   // speeding up along that direction, as a share of the speed
  gp_Vec toward;      // when not zero: the direction to take instead, as it falls on the tangent plane
};
class Target {
 public:
  virtual ~Target() = default;
  Start at(double t) const;
  Start straight(double t) const { return plain(t); }  // whatever `cross` asks for
  // Unit direction in the tangent plane, turned from the usual one towards where t rises.
  gp_Vec direction(double t, double turn) const;
  gp_Pnt point(double t) const { return rawPoint(xOf(t)); }
  virtual gp_Pnt rawPoint(double x) const = 0;
  virtual double nearest(const gp_Pnt& p) const = 0;  // x of the place nearest p
  // Interior knots over t for a spline of this degree along the edge.
  std::vector<double> knotsFor(int deg) const;
  bool isExact() const { return exact && !pace && !cross; }
  // Run the same way as the curve p(t) over [0, 1]; on closed edges start at the same place too.
  void align(const std::function<gp_Pnt(double)>& p, bool closed);

  int degree = 3;               // along the edge, enough to hold it exactly when `exact`
  std::vector<double> knots;    // interior, over x in [0, 1]
  std::vector<double> joints;   // where the edges of a chain meet
  bool exact = false;
  bool flip = false;            // run the other way
  double shift = 0;             // closed edges: where t = 0 is
  std::function<double(double)> pace;  // t to x, instead of flip and shift
  std::function<Cross(double)> cross;  // when not set: straight on with `speed`
  double speed0 = 1, speed1 = 1;       // linear from one end to the other
  double weight = 1;            // scale of the homogeneous numbers
  double speed(double t) const { return speed0 + (speed1 - speed0) * t; }
  double xOf(double t) const;
  double tOf(double x) const;   // the way back
  int run() const;              // 1 when x rises with t

 protected:
  virtual Start raw(double x, const Cross& c, int run) const = 0;
  virtual Start plain(double t) const { Cross c; c.speed = speed(t); return raw(xOf(t), c, run()); }
};

class SideTarget : public Target {  // a whole side of a NURBS surface
 public:
  SideTarget(const Handle(Geom_BSplineSurface)& s, int side);
  gp_Pnt rawPoint(double x) const override { return place(r_.h0.eval(x)); }
  double nearest(const gp_Pnt& p) const override;
  double unit(double t) const;  // speed of the surface itself across the side
  void settle();                // from speeds in mm to factors of the surface's own speed
  bool varying() const { return k0 != k1; }
  double k0 = 1, k1 = 1;

 protected:
  Start raw(double x, const Cross& c, int run) const override;
  Start plain(double t) const override;

 private:
  Rows r_;
  Spline x0_, xx0_, x1_;  // derivatives along the side of the value and of the first row
  Handle(Geom_BSplineCurve) c_;
};

// The target for a chain of edges, in order (one edge is the usual case). Free curves have no face.
std::unique_ptr<Target> targetOf(const std::vector<EdgeOf>& chain, double tol);

// ---- rows of control points
// First three control points of a clamped spline from its value and derivatives at the start.
void startRows(int d, const Num& t, const Start& s, Num& r0, Num& r1, Num& r2);
// Splines along the edge for functions of t, as light as they can be within `goal`: exact ones are
// taken as they are, others get knots where they need them. `knots` starts as what is known.
struct Fit {
  std::function<Num(double)> f;
  bool exact = false;
};
std::vector<Spline> fitRows(int deg, std::vector<double>& knots, const std::vector<Fit>& rows, double goal);

}  // namespace ak::nurbs
