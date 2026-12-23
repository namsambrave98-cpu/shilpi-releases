// B-spline arithmetic shared by the NURBS commands (internal to akriti_core).
//
// Everything is done on one kind of object: a B-spline in one parameter whose control points
// are vectors of any length, in homogeneous form (x w, y w, z w, w). A curve has 4 numbers per
// control point; a surface seen along u has 4 numbers for each of its v rows. One routine then
// serves curves and both directions of surfaces, and rational shapes are as exact as others.
#pragma once

#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>

#include <functional>
#include <vector>

namespace ak::nurbs {

using Num = std::vector<double>;

struct Spline {
  int deg = 1;
  Num t;                // full knot list: n + deg + 1 values
  std::vector<Num> cp;  // n control points

  int n() const { return int(cp.size()); }
  double a() const { return t[std::size_t(deg)]; }
  double b() const { return t[cp.size()]; }
  int span(double u) const;
  Num basis(int span, double u) const;  // the deg + 1 non-zero basis values
  Num eval(double u) const;
  Spline derivative() const;
  double greville(int i) const;
  int multiplicity(double u) const;
  void insertKnot(double u);  // the shape does not change
  void raiseDegreeTo(int d);  // the shape does not change
  void setDomain(double a, double b);
  void reverse();
  std::vector<double> interiorKnots() const;  // each with its repeats
};

// The spline of the given degree and knots that agrees with f at its Greville points. When f
// itself is a spline of that kind the result is f, exactly.
Spline interpolate(int deg, const Num& t, const std::function<Num(double)>& f);
// Clamped knots over [a, b] with these interior knots.
Num clampedKnots(int deg, double a, double b, const std::vector<double>& interior);
// Same degree and knots for both (their domains must agree); neither changes shape.
void makeCompatible(Spline& x, Spline& y);
// Union of two sorted interior knot lists, keeping the larger number of repeats of each.
std::vector<double> mergeKnots(const std::vector<double>& x, const std::vector<double>& y, double eps);

// A surface as a net of homogeneous control points.
struct Net {
  Spline u;  // control points hold the whole v row: 4 * nv numbers
  int degV = 1;
  Num tv;
  int nu() const { return u.n(); }
  int nv() const { return int(tv.size()) - degV - 1; }
  Net transposed() const;  // u and v exchanged
  Spline v() const { return transposed().u; }
};

// Periodic curves and surfaces are opened first (the shape stays the same).
Spline fromCurve(const Handle(Geom_BSplineCurve)& c);
Handle(Geom_BSplineCurve) toCurve(const Spline& s);
Net fromSurface(const Handle(Geom_BSplineSurface)& s);
Handle(Geom_BSplineSurface) toSurface(const Net& n);

// ---- shapes
// The one edge of a curve object as a B-spline in the direction the curve runs (a copy).
Handle(Geom_BSplineCurve) curveNurbs(const TopoDS_Shape& s);
// The same for an object of several edges end to end; joints become full knots.
Handle(Geom_BSplineCurve) wholeCurve(const TopoDS_Shape& s);
// The one face of a surface object with a B-spline surface, in place (no location), and a copy of
// that surface. Trims are carried over; analytic surfaces are converted.
TopoDS_Face faceNurbs(const TopoDS_Shape& s, Handle(Geom_BSplineSurface)& surface);
bool isCurveShape(const TopoDS_Shape& s);
bool untrimmed(const TopoDS_Face& f);  // the trims are just the sides of the surface
// The face with another surface of the same parameter range under its trims. With `sameShape` the
// surface only has another structure and the edges stay as they are; otherwise the edges follow.
TopoDS_Face withSurface(const TopoDS_Face& f, const Handle(Geom_BSplineSurface)& s, bool sameShape);
// A net as a surface object: one face, or several joined ones where it has creases.
TopoDS_Shape creasedSurface(const Net& n, double tol);
TopoDS_Shape curveShape(const Handle(Geom_BSplineCurve)& c);

// Parameter of the point of a curve nearest p; finds it on kinked and closed curves too.
double nearestParameter(const Handle(Geom_Curve)& c, double a, double b, const gp_Pnt& p);
gp_Pnt2d nearestParameters(const Handle(Geom_Surface)& s, const gp_Pnt& p);

}  // namespace ak::nurbs
