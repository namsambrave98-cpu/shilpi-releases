// Reverse engineering: from a finished mesh to a polysurface that can be saved as STEP.
//
// The stages, in the order a person works through them:
//   1. examine / repair     a "mesh doctor": holes, pinched edges, spikes, crossing faces, loose bits
//   2. contours             the main edges and the lines where the curvature peaks
//   3. layout               a network of four-sided patches over the mesh (a coarse quad mesh)
//   4. fit                  a smooth B-spline patch on every face of the network, refined until the
//                           surface is within a chosen distance of the mesh
// and, for machined parts, `exact`, which finds planes, cylinders, cones, spheres and tori and
// cuts them against each other instead.
#pragma once

#include <akriti/mesh.hpp>

#include <functional>
#include <string>
#include <vector>

namespace ak::reverse {

using Progress = std::function<void(const std::string&)>;

// ---- 1. the mesh doctor -------------------------------------------------------------------------
struct Health {
  int faces = 0, vertices = 0;
  int shells = 0, smallShells = 0;     // separate pieces; those under 1% of the area
  int holes = 0;                       // open borders
  int openEdges = 0;                   // edges with one face
  int pinchedEdges = 0;                // edges with three or more faces
  int pinchedPoints = 0;               // points where separate fans of faces meet
  int degenerate = 0;                  // faces with (almost) no area
  int doubled = 0;                     // faces that repeat another
  int turned = 0;                      // faces that face the other way from their neighbours
  int spikes = 0;                      // points that stick out sharply from all around them
  int crossing = 0;                    // faces that pass through other faces
  bool closed = false;
  int problems() const;
  std::string describe() const;        // one line for each kind of trouble
};

struct Repairs {
  bool holes = true, pinched = true, degenerate = true, spikes = true, crossing = true, smallShells = true, orientation = true;
  double closeGaps = 0;                // weld points closer than this first (mm); 0 = only those at the same place
  int largestHole = 0;                 // edges; 0 = fill every hole
};

Health examine(const Mesh& m);
Mesh repair(const Mesh& m, const Repairs& how, std::string* report = nullptr);

// ---- 2. contour lines ---------------------------------------------------------------------------
struct Contours {
  std::vector<std::vector<Vec3>> edges;    // folds sharper than the angle, and open borders
  std::vector<std::vector<Vec3>> ridges;   // lines along which the surface bends most (rounded edges)
};
Contours contours(const Mesh& m, double foldAngle = 35, double sensitivity = 0.5);

// ---- 3. patch layout ----------------------------------------------------------------------------
struct LayoutOptions {
  int patches = 300;                   // about how many
  double foldAngle = 35;               // folds sharper than this stay as patch borders
};
// A coarse mesh of four-sided faces lying on `m`.
Mesh layout(const Mesh& m, const LayoutOptions& how, const Progress& progress = {});

// ---- 4. surfaces --------------------------------------------------------------------------------
struct Deviation {
  double max = 0, mean = 0, rms = 0;
  double within = 1;                   // share of the measured points within the tolerance
  std::size_t points = 0;
  std::string describe(double tolerance) const;
};

struct FitOptions {
  double tolerance = 1.0;              // mm: how far the surface may lie from the mesh
  int control = 6;                     // control points along a patch side to start with (4..12)
  int maxControl = 10;
  double foldAngle = 35;               // patch borders over folds sharper than this may kink
  double fairness = 1.0;               // more = smoother, less = closer
};

struct Result {
  TopoDS_Shape shape;
  bool solid = false, valid = false;
  int faces = 0;
  Deviation deviation;                 // from the mesh's points to the surface
  double overshoot = 0;                // farthest the surface lies from the mesh, the other way round
  double worstKink = 0;                // degrees: largest angle between neighbouring patches across a smooth border
  int planes = 0, cylinders = 0, cones = 0, spheres = 0, tori = 0, freeform = 0;
  std::vector<std::string> notes;      // what did not go well, in plain words
  std::string summary(double tolerance) const;
};

// Smooth patches over a given network (from layout(), or one the user moved about).
Result fit(const Mesh& m, const Mesh& network, const FitOptions& how, const Progress& progress = {});

struct AutoOptions {
  LayoutOptions layout;
  FitOptions fit;
  int maxPatches = 4000;               // the network is made finer up to this to meet the tolerance
};
Result autoSurface(const Mesh& m, const AutoOptions& how, const Progress& progress = {});

// ---- machined parts -----------------------------------------------------------------------------
struct ExactOptions {
  double tolerance = 0;                // mm; 0 = a two-thousandth of the size
  double foldAngle = 30;
  double squareAngle = 0.5;            // directions this close to each other or to an axis are made the same
};
struct Region {
  enum Kind { Plane, Cylinder, Cone, Sphere, Torus, Free };
  Kind kind = Free;
  Vec3 origin, axis;                   // point of the plane, or on the axis, apex or centre; unit normal or axis
  double radius = 0, radius2 = 0, halfAngle = 0;
  std::vector<int> faces;              // of the prepared mesh
};
struct Segmentation {
  Mesh mesh;                           // the welded triangles the regions refer to
  std::vector<Region> regions;
  double tolerance = 0;
};
Segmentation segment(const Mesh& m, const ExactOptions& how);
Result exact(const Mesh& m, const ExactOptions& how, const Progress& progress = {});

// ---- checking -----------------------------------------------------------------------------------
// How far the points of `m` lie from the surfaces of `s`. `at` gets one distance for each vertex.
Deviation deviation(const Mesh& m, const TopoDS_Shape& s, double tolerance, std::vector<double>* at = nullptr,
                    double* overshoot = nullptr);

}  // namespace ak::reverse
