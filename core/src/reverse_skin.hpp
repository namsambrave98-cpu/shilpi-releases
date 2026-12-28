// One smooth skin of B-spline patches over a layout of four-sided patches, fitted to a mesh.
// Internal to akriti_core.
#pragma once
#include "reverse_quads.hpp"

#include <TopoDS_Shape.hxx>

namespace ak::reverse {

struct SkinOptions {
  double asked = 0;              // what the points are counted by, where that is more than the tolerance worked to; 0 = the same
  double tolerance = 0;
  int cells = 4;                 // spline cells along a patch side, to start with (control points = cells + 3)
  int most = 0;                  // cells along a side at most; 0 = as fine as the mesh itself
  bool adaptive = true;          // finer cells where the error asks for them
  bool tangent = true;           // patches meet without a kink
  double fairness = 1;           // more = smoother, less = closer
  double stray = 0.005;          // share of the points that may lie farther off
  double memory = 6e9;           // bytes it may take
  int knots = 0;                 // give up before any fitting when the form ties more knots than this in the layout; 0 = never
  bool draft = false;            // only the first fit, which gives `knots` and `bare`
};

class SplineSkin {
 public:
  struct Edge {
    int a, b;                    // corners; it runs from a to b
    int face[2] = {-1, -1}, side[2] = {-1, -1};
    bool sharp = false;          // a fold or an open border: the patches meet there, no more
    int line = -1;
  };
  struct Face {
    std::array<int, 4> corner, edge;
    std::array<bool, 4> forward;
    int k = 0;                   // cells along a side
    std::vector<Vec3> c;         // (k + 3) x (k + 3) control points
    Vec3& at(int i, int j) { return c[std::size_t(j * (k + 3) + i)]; }
    const Vec3& at(int i, int j) const { return c[std::size_t(j * (k + 3) + i)]; }
  };
  std::vector<Vec3> v;
  std::vector<Edge> e;
  std::vector<Face> f;

  struct Report {
    double max = 0, mean = 0, rms = 0, within = 1, rimMax = 0, rimWithin = 1;
    std::size_t points = 0;
    int finest = 0;              // cells along a side, where most
    std::size_t control = 0;     // control points in all
    int refined = 0;             // patches that were given finer cells
    std::vector<int> far;        // patches with points of the mesh more than four times the tolerance away
    bool outOfMemory = false;
    bool meshLimit = false;      // the mesh's own triangles were the end of it
  };

  SplineSkin(const Quads& q);
  Report fit(const Skin& on, const Folds& folds, const Quads& q, const SkinOptions& how, const Progress& progress = {});
  // Then finer cells where the mesh is still too far.
  Report finer(const Skin& on, const SkinOptions& how, const Progress& progress, bool go = true);
  Vec3 eval(int face, double u, double v, Vec3* du = nullptr, Vec3* dv = nullptr) const;
  // Does it say what the mesh says? The patches that turn back on themselves or stray to the wrong
  // side somewhere, how far it lies from the mesh at most, and the share of it clearly beyond the limit.
  // Without a limit only what faces the wrong way counts.
  struct Look {
    std::vector<int> folded;
    std::vector<int> off;        // others that stand more than four times the limit off the mesh somewhere
    double farthest = 0, away = 0;
  };
  std::pair<Vec3, double> spot(int face) const;  // the middle of a patch, and how far it reaches
  int knots = 0;  // after fit: triangles of the form that lie wrong on the patches, where there are many together
  int bare = 0;   // and patches that stood far off the form after the first fit
  Look look(const Skin& on, double limit) const;
  void fill(const Skin& on);
  void seatStray(double far);
  std::vector<char> turned(const Skin& on, const std::vector<int>& which) const;
  double worstKink(double* share = nullptr, std::vector<int>* where = nullptr) const;   // degrees, across borders meant to be smooth; share over one degree
  struct Joined {
    int surfaces = 0, edges = 0;
    std::size_t control = 0;
  };
  // The polysurface. Patches that run on into each other exactly become one surface, as long as
  // that does not take more than `grow` times the control points; grow = 0 keeps every patch.
  TopoDS_Shape build(double grow = 2.5, Joined* made = nullptr) const;

 private:
  static constexpr signed char kFilled = -2;  // of a sample's `rim`: put there where the mesh gave none
  struct Sample {
    int face;
    float u, v, w;
    signed char rim;             // the side it stays on, or -1
    Vec3 to;
    std::array<float, 3> facing;   // the mesh's normal there; none for a point on a fold
  };
  struct Stage;
  struct Block;
  std::vector<Block> blocks(double grow) const;
  std::vector<std::vector<int>> facesAt_, edgesAt_;
  std::vector<char> corner_;
  std::vector<char> odd_;        // corners where the slopes need matching: not four patches, or an uneven share of them beside a fold
  std::vector<float> stiff_, wide_;     // of each patch: how much smoother than the others it is kept
  void stiffen();
  bool seenFrom(int face, int other, double& u, double& v) const;
  void settle(int& face, double& u, double& v) const;
  std::vector<std::array<Quads::Spot, 2>> relax(const Quads& q, const std::vector<std::array<Quads::Spot, 2>>& onFold);
  void findOdd();
  void reseat(double beyond);
  std::vector<Sample> s_;
  std::vector<int> from_;        // samples of each face: from_[f] .. from_[f+1]
  void sort();
  void walk(Sample& q, bool cross) const;
  void walkAll(bool cross);
  void solve(Stage& g, double fair, int most, bool whole, const Progress& alive);
  void smooth(int k);
};

}  // namespace ak::reverse
