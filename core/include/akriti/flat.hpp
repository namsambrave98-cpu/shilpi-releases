// A solid of flat faces and straight edges as numbers: corners, edges and faces, a twentieth of what the exact shape
// takes. Walls with openings, slabs, boxes and plates are of this kind. The exact solid is made from it again with
// everything in the same order, so that "#5.f2" is the same face as before.
#pragma once

#include <akriti/tessellate.hpp>

#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace ak::flat {

class Solid {
 public:
  // Null when the shape is anything else, or has something in it that these numbers would lose.
  static std::shared_ptr<const Solid> of(const TopoDS_Shape& shape);

  TopoDS_Shape shape() const;      // the exact solid, made anew
  TopoDS_Shape meshed() const;     // the same with the triangles of mesh() in its faces, for what reads them there; null when mesh() is empty
  // What the screen shows of it, as tessellate() gives it, without making the solid.
  DisplayMesh mesh() const;
  void addFaces(DisplayMesh& m) const;  // the triangles alone, in the order of mesh()
  BBox box(const TopLoc_Location& at = {}) const;  // from its corners
  double volume() const;           // below 0 for one turned inside out
  double area() const;
  std::size_t faceCount() const { return faces_.size(); }
  std::size_t bytes() const;

 private:
  // The triangles of a face over its corners, outer ones first. False when they do not fill it.
  bool pieces(std::size_t face, std::vector<std::uint32_t>& corners, std::vector<std::array<int, 3>>& triangles) const;
  struct Point {
    double x, y, z;
  };
  struct Edge {                    // from corner a to corner b, which lie at `first` and further along its line
    std::uint32_t a, b;
    double first;
    bool turned;                   // b is kept before a
    std::uint8_t smooth;           // one and the same plane goes on across it: 1 and how it is marked, or 0
  };
  struct Face {
    double at[3], normal[3], x[3]; // the plane's own axes, for textures and isocurves
    bool left, reversed;           // a left handed plane; the face looks against its normal in its shell
    bool turned;                   // ... and in the whole
    std::uint32_t wires;           // where its wires begin in wires_
  };
  struct Wire {
    std::uint32_t edges;           // where its edges begin in uses_
    std::uint8_t state;            // orientation, and whether it is marked closed
  };
  std::vector<Point> points_;
  std::vector<Edge> edges_;
  std::vector<Face> faces_;
  std::vector<Wire> wires_;
  std::vector<std::uint32_t> uses_;    // edge * 2, and 1 when it is run through backwards
  std::vector<std::uint32_t> shells_;  // where the faces of each begin
  std::vector<std::uint8_t> shellState_;
  double areaOf(std::size_t face) const;
  std::vector<std::uint32_t> beside(std::size_t edge) const;  // the faces it lies in
  Vec3 outward(const Face& f) const { return Vec3{f.normal[0], f.normal[1], f.normal[2]} * (f.left != f.turned ? -1.0 : 1.0); }
  std::uint8_t state_ = 0;
  std::vector<float> tolerances_;      // of corners, edges, then faces; empty when all have the usual one
};

}  // namespace ak::flat
