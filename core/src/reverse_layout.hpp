// The patch network with every point of the mesh placed on it. Internal to akriti_core.
#pragma once
#include "reverse_common.hpp"

namespace ak::reverse {

struct Layout {
  Mesh network;               // four-sided faces; side k of a face runs from its corner k to k+1
  std::vector<Vec3> points;   // the mesh's corners and the middles of its triangles
  struct Datum {
    int face;
    double u, v;              // u from corner 0 towards corner 1, v from corner 0 towards corner 3
    int point;
  };
  std::vector<Datum> data;
};

Layout makeLayout(const Mesh& m, const LayoutOptions& how, const Progress& progress = {});

}  // namespace ak::reverse
