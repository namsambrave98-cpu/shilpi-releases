// Cubic splines with equal cells, as the skin's patches use them. Internal to akriti_core.
#pragma once
#include "reverse_common.hpp"

namespace ak::reverse {

using std::size_t;

// ---- one cubic spline on 0..1 with `k` equal cells and its ends held ----------------------------------

struct Basis {
  int first = 0;
  double v[4], d[4];
};
inline Basis basis(double t, int k) {
  t = std::clamp(t, 0.0, 1.0) * k;
  const int i = std::min(k - 1, int(t));
  auto knot = [&](int j) { return double(std::clamp(j, 0, k)); };  // knot(i) is the start of cell i
  double N[4][4];
  double left[4], right[4];
  N[0][0] = 1;
  for (int j = 1; j <= 3; ++j) {
    left[j] = t - knot(i + 1 - j), right[j] = knot(i + j) - t;
    double saved = 0;
    for (int r = 0; r < j; ++r) {
      const double temp = N[j - 1][r] / (right[r + 1] + left[j - r]);
      N[j][r] = saved + right[r + 1] * temp;
      saved = left[j - r] * temp;
    }
    N[j][j] = saved;
  }
  Basis b;
  b.first = i;
  for (int r = 0; r < 4; ++r) {
    b.v[r] = N[3][r];
    double d = 0;
    if (r > 0) d += N[2][r - 1] / (knot(i + r) - knot(i + r - 3));
    if (r < 3) d -= N[2][r] / (knot(i + r + 1) - knot(i + r - 2));
    b.d[r] = 3 * d * k;
  }
  return b;
}

// Row i of the matrix that turns the control points of k cells into those of 2k cells.
struct Refine {
  std::vector<std::array<double, 4>> w;
  std::vector<int> first;
};
inline Refine refine(int k) {
  Refine r;
  auto old = [&](int j) { return double(std::clamp(j, 0, k)); };
  auto fresh = [&](int j) { return std::clamp(j, 0, 2 * k) / 2.0; };
  for (int i = 0; i < 2 * k + 3; ++i) {
    // the blossom of the old spline at the three knots of the new point
    const double a[3] = {fresh(i - 2), fresh(i - 1), fresh(i)};
    const int cell = std::clamp(int(std::floor((a[1]))), 0, k - 1);
    std::array<double, 4> out{};
    for (int c = 0; c < 4; ++c) {
      double d[4] = {};
      d[c] = 1;
      for (int s = 1; s <= 3; ++s)
        for (int j = 3; j >= s; --j) {
          const double lo = old(cell + j - 3), hi = old(cell + j + 1 - s), t = (a[s - 1] - lo) / (hi - lo);
          d[j] = d[j - 1] * (1 - t) + d[j] * t;
        }
      out[size_t(c)] = d[3];
    }
    r.w.push_back(out), r.first.push_back(cell);
  }
  return r;
}

// Where the control points lie along a side, in cells.
inline double greville(int i, int k) {
  auto knot = [&](int j) { return double(std::clamp(j, 0, k)); };
  return (knot(i - 2) + knot(i - 1) + knot(i)) / 3;
}

struct UV {
  double u, v;
};
// a place `s` along side k (from corner k to the next), `in` deep inside
inline UV onSide(int k, double s, double in = 0) {
  switch (k) {
    case 0: return {s, in};
    case 1: return {1 - in, s};
    case 2: return {1 - s, 1 - in};
    default: return {in, 1 - s};
  }
}

}  // namespace ak::reverse
