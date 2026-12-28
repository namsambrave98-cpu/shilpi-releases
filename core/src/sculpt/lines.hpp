// The lines of a mesh that remeshing has to keep: sharp folds, creases, borders between polygroups
// and open rims. Found once, then asked for the nearest place on them.
#pragma once

#include "internal.hpp"

namespace ak::sculpt {

class KeptLines {
 public:
  struct Seg {
    V3 a, b;
    int va, vb;        // points of the mesh
    int chain;         // segments that run on from each other without a corner share this number
    bool rim, crease;  // an open edge; an edge marked as creased
  };
  // `scale`: the size of the new faces. Folds that are only roughness at that size are left out.
  KeptLines(const TriMesh& m, const Surface& surface, const EdgeRules& rules, float scale);

  std::vector<Seg> seg;
  std::vector<std::pair<int, V3>> corners;  // point and place: line ends, meetings and sharp turns
  bool empty() const { return seg.empty(); }

  struct Near {
    int seg = -1;
    V3 point;
    float dist2 = 1e30f;
  };
  // Looks no farther than twice the scale. chain -1: any; rimOnly: open edges only.
  Near nearest(const V3& p, int chain = -1, bool rimOnly = false) const;

 private:
  std::uint64_t cellOf(const V3& p, int dx = 0, int dy = 0, int dz = 0) const;
  void index();
  float cell_ = 1;
  V3 lo_;
  IntMap head_{16};
  std::vector<std::pair<int, int>> next_;  // segment, next entry
};

}  // namespace ak::sculpt
