// The patch layout: four-sided patches that run with the form, with their borders along the folds
// and open borders of the mesh. Internal to akriti_core.
#pragma once
#include "reverse_common.hpp"

#include <memory>
#include <unordered_map>

namespace ak::reverse {

// The nearest point of the mesh, taking only triangles that face about the same way as `like`:
// on a thin ear or between strands of hair the nearest point of all can be on the far side.
struct Skin {
  const Soup& s;
  std::vector<Vec3> n;
  std::unique_ptr<meshtree::Tree> tree;
  double size = 0, area = 0;
  explicit Skin(const Soup& in);
  Vec3 nearest(const Vec3& p, const Vec3& like, int* face = nullptr) const;
  std::vector<Vec3> vn;                            // of each point; none on edges
  Vec3 raised(int tri, const Vec3& q) const;       // a place on a triangle, moved to where the form runs that the triangle cuts short
};
// How much of each corner of a triangle there is in a place on it.
std::array<float, 3> shares(const std::vector<Vec3>& p, const Tri& t, const Vec3& at);
// The flat triangles of a mesh lie a little under the round form they stand for, their corners do not. A
// surface through both would be all ripples, so places inside a triangle are raised by what the normals at
// its corners say, except where it is not round but bent (half of what "Phong tessellation", Boubekeur and
// Alexa 2008, does, which is right for an evenly round form).
Vec3 raised(const std::vector<Vec3>& p, const std::vector<Vec3>& normal, const Tri& t, const std::array<float, 3>& share, const Vec3& at);

// The folds and open borders of a mesh as lines that run between corners.
struct Folds {
  struct Piece {
    int a, b, line;
  };
  std::vector<Piece> piece;
  std::vector<char> corner;      // of each point: a place where lines meet, end or turn sharply
  std::vector<char> border;      // of each line: an open border of the mesh, else a fold
  std::vector<char> round;       // of each line: the form is rounded there; patches follow it, but run on over it
  std::vector<double> length;    // of each line
  int lines() const { return int(border.size()); }
  Folds sharp() const;           // without the rounded ones
};
Folds findFolds(const Soup& s, double foldAngle, double shortest);

// Points on those lines, nearest to a place.
struct FoldLines {
  Soup thin;                     // the pieces, as triangles without width
  std::vector<int> line;
  std::unique_ptr<meshtree::Tree> tree;
  FoldLines(const Soup& s, const Folds& f);
  double nearest(const Vec3& p, int line, Vec3& at) const;  // line < 0: any
};

struct Quads {
  std::vector<Vec3> v;
  std::vector<std::array<int, 4>> f;
  std::vector<char> corner;                        // corners of the folds stay where they are
  std::unordered_map<std::uint64_t, int> fold;     // sides that run along a line of Folds
  // A mesh of even triangles over the same form, and where each of its points lies on the patches.
  std::vector<Vec3> place;
  std::vector<Tri> even;
  struct Spot {
    int face = -1;
    float u = 0, v = 0;
  };
  std::vector<Spot> spot;
  std::vector<int> line;                           // of each of its points: the fold it is on, or -1
  // The mesh itself, its long sides cut, and the triangle of the even one that each of its points lies in.
  struct Fine {
    std::vector<Vec3> p;
    std::vector<Tri> t;
    std::vector<int> line, in;
    std::vector<std::array<float, 3>> at;
  } fine;
  void release(const Folds& folds);                // rounded folds have done their work once the patches lie
};

struct QuadOptions {
  double patches = 0;            // about how many
  double follow = 0.6;           // how far patch sizes follow the form: 0 = all alike, 1 = small where it bends, large where it is flat
  // Places where the patches must be smaller, each with how far round it: a good half of the side for
  // each round of them.
  std::vector<std::vector<std::pair<Vec3, double>>> tight = {};
  std::shared_ptr<void>* ready = nullptr;          // keeps the first even mesh for the next layout of the same folds and count
  bool light = false;                              // the same layout, without `fine`
};
// About how many patches the form asks for, as few as will do.
int patchesFor(const Skin& on, const Folds& folds, double tolerance);
// The same for a network that comes from elsewhere: which sides are on folds, and where the mesh lies on it.
Quads quadsFrom(const Skin& on, const Folds& folds, const Mesh& network, const Progress& progress = {});
Quads quadLayout(const Skin& on, const Folds& folds, const QuadOptions& how, const Progress& progress = {});

}  // namespace ak::reverse
