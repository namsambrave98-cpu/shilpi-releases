// Keeping what a stroke moves from passing through what stands still (BrushSettings::wrap).
//
// The still faces are copied, piece by piece and only near the brush, into small trees. A point that
// would cross one of them stops a little before it and slides on along it; a face that would still cut
// one goes back towards where it was, which was clear. So what did not overlap before does not after.
#pragma once

#include "internal.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace ak::sculpt::session {

struct StillFace {
  V3 a, b, c;
  Tri t;                       // its points, to know neighbours by
};

// The still faces of one piece.
class StillTree {
 public:
  explicit StillTree(std::vector<StillFace> faces);
  const Box3& box() const { return box_; }
  // The first face crossed on the way from p by d: t in 0..1 (only below the t given).
  bool crossed(const V3& p, const V3& d, float& t, int& face) const;
  // How often a ray from p comes out of the surface, less how often it goes in.
  int outOf(const V3& p, const V3& d, const std::function<bool(int)>& takes) const;
  // The nearest place within the distance whose square is given.
  bool nearest(const V3& p, float& d2, V3& at, int& face) const;
  bool any(const Box3& b) const;               // may a face be in the box?
  // The faces that may be in the box; `skip` can leave out more of them, a box at a time.
  template <class F, class Skip>
  void touching(const Box3& b, F&& f, Skip&& skip) const {
    int todo[64], n = 0;
    todo[n++] = 0;
    while (n) {
      const Node& k = nodes_[std::size_t(todo[--n])];
      if (!meet(k.box, b) || skip(k.box)) continue;
      if (k.count)
        for (int i = k.first; i < k.first + k.count; ++i) f(faces[std::size_t(i)]);
      else todo[n++] = k.first, todo[n++] = k.first + 1;
    }
  }
  template <class F>
  void touching(const Box3& b, F&& f) const {
    touching(b, f, [](const Box3&) { return false; });
  }
  static bool meet(const Box3& a, const Box3& b) {
    return a.lo.x <= b.hi.x && b.lo.x <= a.hi.x && a.lo.y <= b.hi.y && b.lo.y <= a.hi.y && a.lo.z <= b.hi.z && b.lo.z <= a.hi.z;
  }
  std::vector<StillFace> faces;

 private:
  struct Node {
    Box3 box;
    int first = 0, count = 0;  // count 0: two nodes from `first` on
  };
  std::vector<Node> nodes_;
  Box3 box_;
};

// Do two triangles cut through each other? Touching at a point or along a side does not count.
bool cutsThrough(const V3 a[3], const V3 b[3]);

}  // namespace ak::sculpt::session
