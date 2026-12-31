// One smooth skin of B-spline patches over a layout of four-sided patches, fitted to a mesh.
// Internal to akriti_core.
#pragma once
#include "reverse_quads.hpp"

#include <TopoDS_Shape.hxx>

namespace ak::reverse {

struct UV;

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
  double judged = 0;             // the tolerance folds and poor patches are judged by, where coarser than the fit's; 0 = the same
  double broad = 0;              // the smoothing of the broad strokes and of repairs, where more than the detail's; 0 = the same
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
  void stitch();  // after control points were moved patch by patch: what two patches share is made one again
  std::pair<Vec3, double> spot(int face) const;  // the middle of a patch, and how far it reaches
  int knots = 0;  // after fit: triangles of the form that lie wrong on the patches, where there are many together
  int bare = 0;   // and patches that stood far off the form after the first fit
  Look look(const Skin& on, double limit) const;
  void fill(const Skin& on);
  std::vector<char> turned(const Skin& on, const std::vector<int>& which) const;
  double worstKink(double* share = nullptr, std::vector<int>* where = nullptr) const;   // degrees, across borders meant to be smooth; share over one degree
  struct Joined {
    int surfaces = 0, edges = 0;
    std::size_t control = 0;
  };
  // The polysurface. Patches that run on into each other exactly become one surface, as long as
  // that does not take more than `grow` times the control points; grow = 0 keeps every patch.
  std::vector<int> crossing() const;   // patches where the skin runs through itself
  std::vector<int> buckled() const;    // patches that turn by more than a right angle within a part of a cell
  TopoDS_Shape build(double grow = 2.5, Joined* made = nullptr) const;

 private:
  static constexpr signed char kFilled = -2;  // of a sample's `rim`: put there where the mesh gave none
  struct Sample {
    int face;
    float u, v, w;
    signed char rim;             // the side it stays on, or -1
    int id;                      // the point of the mesh it is, or -2 - the triangle it is the middle of; -1 = neither
    float m;                     // how much of the form it stands for
    Vec3 to;
    std::array<float, 3> facing;   // the mesh's normal there; none for a point on a fold
  };
  struct Stage;
  struct Block;
  std::vector<Block> blocks(double grow) const;
  std::vector<std::vector<int>> facesAt_, edgesAt_;
  bool heal(const Skin& on, const SkinOptions& how, const std::function<void(const std::string&)>& progress);
  std::vector<char> corner_;
  std::vector<char> odd_;        // corners where the slopes need matching: not four patches, or an uneven share of them beside a fold
  std::vector<float> stiff_, thin_, wide_;     // of each patch: how much smoother than the others it is kept
  void stiffen();
  bool seenFrom(int face, int other, double& u, double& v, const UV& to) const;
  bool sees(int face, const std::array<Quads::Spot, 2>& point, const UV& to, UV& at) const;
  void settle(int& face, double& u, double& v) const;
  // The mesh laid out on the patches: each of its points has a place there (one on a fold has one from
  // either side), and as many triangles as can be lie the right way up. As long as they do, the form can
  // tie no knots in the skin, so points move on it only as far as that stays so.
  using Places = std::vector<std::array<Quads::Spot, 2>>;
  std::vector<Vec3> place_, middle_;  // its points, and the middles of its triangles
  std::vector<Tri> even_;
  bool slides_ = false;          // points pull only straight off the skin
  double doubt_ = 0;             // points nearer to the skin than this are where they belong
  std::vector<char> still_;      // points on folds
  std::vector<int> nearFrom_, near_, trisFrom_, trisAt_;
  std::vector<float> weight_, ground_, part_;
  Places at_;
  int seen(const Places& at, int tri, UV (&c)[3], int only = -1) const;
  int lies(const Places& at, int tri) const;       // 1 the right way up, 0 cannot be told, -1 turned over or drawn very thin
  void allow(const Places& was, Places& next) const;
  void mend(int passes, int rings);
  void level(int most, const Places& home, const std::vector<float>& trust, double reach);
  Places relax(const Quads& q, const Places& onFold);
  void layOut(const Quads& q, const Places& onFold);
  bool middleOf(int tri, Sample& q) const;
  void sample(std::size_t step, const std::vector<Sample>& rims);
  void findOdd();
  std::vector<Sample> s_;
  std::vector<int> from_;        // samples of each face: from_[f] .. from_[f+1]
  void sort();
  void walk(Sample& q, bool cross) const;
  void walkAll(bool cross);
  void solve(Stage& g, double fair, int most, bool whole, const Progress& alive);
  double fan(int corner, int edge) const;
  void smooth(int k);
};

}  // namespace ak::reverse
