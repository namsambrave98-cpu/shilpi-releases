// A curve object as an ordered run of pieces, keeping lines and arcs what they are (internal).
// Places on it are numbers: 2.25 is a quarter of the way along the third piece's parameter.
#pragma once
#include <akriti/types.hpp>

#include <Geom_Curve.hxx>
#include <TopoDS_Shape.hxx>

#include <utility>
#include <vector>

namespace ak {

class Chain {
 public:
  struct Seg {
    Handle(Geom_Curve) c;
    double a = 0, b = 1;                 // from a to b; a > b when it runs against the curve
    double at(double f) const { return a + (b - a) * f; }
  };
  std::vector<Seg> segs;

  Chain() = default;
  explicit Chain(const TopoDS_Shape& curve);  // throws GeometryError when it is no curve
  bool closed(double tol = 1e-6) const;
  double end() const { return double(segs.size()); }
  Vec3 point(double s) const;
  Vec3 tangent(double s, bool before = false) const;  // unit; `before`: of the piece that ends there
  double nearest(const Vec3& p) const;
  double length() const { return length(0, end()); }
  double length(double s0, double s1) const;
  double atLength(double l) const;             // the place this far along
  Chain part(double s0, double s1) const;      // s1 < s0 goes round the join of a closed curve
  void reverse();
  void append(const Chain& o);                 // o starts where this ends
  enum class By { Line, Arc, Smooth };         // Arc: arcs go on as arcs, the rest as an arc of the end's curvature
  void extend(bool atEnd, double len, By by);
  std::vector<double> kinks(double degrees = 1) const;  // joints where the direction jumps
  std::vector<Vec3> polyline(double deflection) const;
  // Where this and another curve meet, as places on both.
  std::vector<std::pair<double, double>> crossings(const Chain& o, double tol) const;
  std::vector<std::pair<double, double>> selfCrossings(double tol) const;
  TopoDS_Shape shape() const;

 private:
  std::pair<std::size_t, double> piece(double s) const;
};

}  // namespace ak
