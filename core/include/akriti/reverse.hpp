// Reverse engineering: from a finished mesh to a polysurface that can be saved as STEP.
//
// The stages, in the order a person works through them:
//   1. examine / repair     a "mesh doctor": holes, pinched edges, spikes, crossing faces, loose bits
//   2. contours             the main edges and the lines where the curvature peaks
//   3. layout               a network of four-sided patches that run with the form, with their
//                           borders along the folds and open borders of the mesh
//   4. fit                  one smooth spline skin over the network, with finer cells only where the
//                           mesh asks for them, and then as few surfaces as say the same
// and, for machined parts, `exact`, which finds planes, cylinders, cones, spheres and tori and
// cuts them against each other instead.
#pragma once

#include <akriti/mesh.hpp>

#include <functional>
#include <string>
#include <vector>

namespace ak::reverse {

// Called with what is being done, and often in between with nothing: throw from it to stop the work.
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
// What to mend before surfaces are laid: an open sheet stays open, only small holes are filled.
Repairs beforeSurfaces(const Mesh& m);

// ---- 2. contour lines ---------------------------------------------------------------------------
struct Contours {
  std::vector<std::vector<Vec3>> edges;    // folds sharper than the angle, and open borders
  std::vector<std::vector<Vec3>> ridges;   // lines along which the surface bends most (rounded edges)
};
Contours contours(const Mesh& m, double foldAngle = 35, double sensitivity = 0.5);

// ---- 3. patch layout ----------------------------------------------------------------------------
struct LayoutOptions {
  int patches = 0;                     // about how many; 0 = by the form of the mesh
  double tolerance = 0;                // mm; 0 = by the size of the mesh
  double foldAngle = 35;               // folds sharper than this stay as patch borders
  double follow = 0.4;                 // patch sizes: 0 = all alike, 1 = small where it bends, large where it is flat
};
// A coarse mesh of four-sided faces lying on `m`.
Mesh layout(const Mesh& m, const LayoutOptions& how, const Progress& progress = {});

// ---- the auto estimate --------------------------------------------------------------------------
// What the stages start from when a value is left at 0: everything follows from the tolerance and
// the form of the mesh, and any of it may be changed. None of it is a limit.
struct Estimate {
  double tolerance = 0;                // the one given, or one that suits the size
  int patches = 0;                     // as few as the form asks for
  int control = 7;                     // control points along a patch side to start with
  int resolution = 12;                 // grid points along a patch side
  std::size_t triangles = 0;
  double size = 0;                     // diagonal of the mesh
};
Estimate estimate(const Mesh& m, double tolerance = 0, double foldAngle = 35);
// Memory (bytes) that fitting takes with these numbers, before any refining.
double memoryFor(std::size_t triangles, double patches, int control);

// ---- 3b. the grid on each patch -----------------------------------------------------------------
struct Grid {
  Mesh mesh;                           // resolution x resolution cells on every patch, lying on the mesh
  int resolution = 0;                  // as drawn (lower than asked when that would be too much to show)
  std::size_t tangled = 0;             // cells that turn over: those patches want a look
};
Grid grid(const Mesh& m, const Mesh& network, int resolution, const Progress& progress = {});

// ---- 4. surfaces --------------------------------------------------------------------------------
struct Deviation {
  double max = 0, mean = 0, rms = 0;
  double within = 1;                   // share of the measured points within the tolerance
  std::size_t points = 0;
  std::string describe(double tolerance) const;
};

struct FitOptions {
  double tolerance = 0;                // mm: how far the surface may lie from the mesh; 0 = by size
  int control = 0;                     // control points along a patch side to start with; 0 = auto (7)
  int maxControl = 0;                  // along a side at most; 0 = as fine as the mesh itself
  bool adaptive = true;                // finer cells where a patch is not within tolerance
  double outliers = 0.5;               // % of a patch's points that may lie farther than the tolerance (stray points)
  bool tangent = true;                 // neighbouring patches meet without a kink
  double foldAngle = 35;               // patch borders over folds sharper than this may kink
  double fairness = 0.3;               // more = smoother, less = closer
  double join = 2.5;                   // patches that run on into each other become one surface, as long as it takes no
                                       // more than this many times the control points; 0 = a surface for every patch
  double memory = 0;                   // bytes it may take; refining stops there. 0 = 4 GB
};

struct Result {
  TopoDS_Shape shape;
  bool solid = false, valid = false;
  int faces = 0;                       // surfaces
  int patches = 0;                     // patches they were joined from
  Deviation deviation;                 // from the mesh's points to the surface
  double overshoot = 0;                // farthest the surface lies from the mesh, the other way round
  int control = 0;                     // control points along a patch side, where most
  std::size_t controlPoints = 0;       // in all
  double worstKink = 0;                // degrees: largest angle between neighbouring patches across a smooth border
  double kinked = 0;                   // share of the smooth borders with more than one degree
  int folded = 0;                      // patches that turn back on themselves somewhere
  int crossing = 0;                    // patches where the surface runs through itself
  int planes = 0, cylinders = 0, cones = 0, spheres = 0, tori = 0, freeform = 0;
  std::vector<std::string> notes;      // what did not go well, in plain words
  std::string summary(double tolerance) const;
};

// Smooth surfaces over a given network (from layout(), or one the user moved about).
Result fit(const Mesh& m, const Mesh& network, const FitOptions& how, const Progress& progress = {});

struct AutoOptions {
  LayoutOptions layout;
  FitOptions fit;
  int maxPatches = 0;                  // the network is made finer up to this; 0 = as many as it takes
  // Asked while a first result is being bettered: true ends that, and the best so far is the result.
  std::function<bool()> enough;
  // A scan (a dense mesh) is covered all at once with one smooth net of many patches; a modelled mesh with few
  // patches that are then joined. `New` and `Old` choose, whatever the mesh.
  enum class Engine { Auto, Old, New };
  Engine engine = Engine::Auto;
};
// What the progress says first once there is a result that `enough` can settle for.
inline constexpr const char* kBettering = "bettering: ";
// The tolerance estimate() would give, without the rest of the estimate, which takes long on a scan.
double defaultTolerance(const Mesh& m);
// Will autoSurface() take the mesh for a scan and lay one net over it? Such a mesh is best mended lightly.
bool takesScanEngine(const Mesh& m, const AutoOptions& how);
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
// The mesh cut into coloured parts by distance (from deviation's `at`), to be shown as objects of
// those colours: blue to green well within the limit, yellow near it, orange and red over.
struct Band {
  Mesh mesh;
  Color color;
  std::string name;
};
std::vector<Band> deviationBands(const Mesh& m, const std::vector<double>& at, double tolerance);

// How far the points of `m` lie from the surfaces of `s`. `at` gets one distance for each vertex.
Deviation deviation(const Mesh& m, const TopoDS_Shape& s, double tolerance, std::vector<double>* at = nullptr,
                    double* overshoot = nullptr);
// The figures of `r` measured afresh on the finished shape, from all points of the mesh as it was given: the work itself
// goes by a mended copy, and knows nothing of what the mending took away.
void measure(const Mesh& given, Result& r, double tolerance);

}  // namespace ak::reverse
