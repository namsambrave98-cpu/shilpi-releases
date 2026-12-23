// Splines through a few values at given places, for surfaces made from curves (internal to akriti_core).
#pragma once

#include "nurbs_core.hpp"

#include <algorithm>
#include <cmath>

namespace ak::nurbs {

// Knots and values of a spline of degree q through points at given parameters (dense solve: a
// network has few curves).
inline Num throughKnots(int q, const Num& at) {
  Num in;
  const int n = int(at.size());
  for (int j = 1; j < n - q; ++j) {
    double s = 0;
    for (int i = j; i < j + q; ++i) s += at[std::size_t(i)];
    in.push_back(s / q);
  }
  return clampedKnots(q, at.front(), at.back(), in);
}
// The matrix that takes values at the parameters to control points.
inline std::vector<Num> toPoints(int q, const Num& t, const Num& at) {
  const std::size_t n = at.size();
  std::vector<Num> m(n, Num(2 * n, 0.0));
  Spline s;
  s.deg = q, s.t = t, s.cp.assign(n, Num(1, 0.0));
  for (std::size_t i = 0; i < n; ++i) {
    const int k = s.span(at[i]);
    const Num b = s.basis(k, at[i]);
    for (int j = 0; j <= q; ++j) m[i][std::size_t(k - q + j)] = b[std::size_t(j)];
    m[i][n + i] = 1;
  }
  for (std::size_t c = 0; c < n; ++c) {
    std::size_t p = c;
    for (std::size_t r = c; r < n; ++r)
      if (std::abs(m[r][c]) > std::abs(m[p][c])) p = r;
    std::swap(m[c], m[p]);
    const double d = m[c][c];
    for (double& x : m[c]) x /= d;
    for (std::size_t r = 0; r < n; ++r)
      if (r != c && m[r][c] != 0) {
        const double f = m[r][c];
        for (std::size_t k = 0; k < 2 * n; ++k) m[r][k] -= f * m[c][k];
      }
  }
  std::vector<Num> r(n);
  for (std::size_t i = 0; i < n; ++i) r[i].assign(m[i].begin() + long(n), m[i].end());
  return r;
}

// A smooth rising function through (x, y): a cubic spline where that rises, otherwise one that
// keeps to the data's own slopes.
class Pace {
 public:
  Pace(Num x, Num y) : x_(std::move(x)), y_(std::move(y)) {
    const std::size_t n = x_.size();
    double worst = 0;
    for (std::size_t i = 0; i < n; ++i) worst = std::max(worst, std::abs((y_[i] - y_[0]) / (y_[n - 1] - y_[0]) - (x_[i] - x_[0]) / (x_[n - 1] - x_[0])));
    if (worst < 1e-10) {
      straight_ = true;
      return;
    }
    const int q = std::min<int>(3, int(n) - 1);
    s_.deg = q, s_.t = throughKnots(q, x_);
    const auto m = toPoints(q, s_.t, x_);
    for (std::size_t i = 0; i < n; ++i) {
      double v = 0;
      for (std::size_t j = 0; j < n; ++j) v += m[i][j] * y_[j];
      s_.cp.push_back({v});
    }
    const double mean = (y_[n - 1] - y_[0]) / (x_[n - 1] - x_[0]);
    const Spline d = s_.derivative();
    for (int i = 0; i <= 200 && !steps_; ++i)
      if (d.eval(x_[0] + (x_[n - 1] - x_[0]) * i / 200)[0] < 0.1 * mean) steps_ = true;
  }
  double operator()(double u) const {
    const std::size_t n = x_.size();
    if (straight_) return y_[0] + (y_[n - 1] - y_[0]) * (u - x_[0]) / (x_[n - 1] - x_[0]);
    if (!steps_) return s_.eval(u)[0];
    std::size_t i = 0;
    while (i + 2 < n && u > x_[i + 1]) ++i;
    auto slope = [&](std::size_t k) { return (y_[k + 1] - y_[k]) / (x_[k + 1] - x_[k]); };
    auto tangent = [&](std::size_t k) {  // harmonic mean: never overshoots
      if (k == 0) return slope(0);
      if (k == n - 1) return slope(n - 2);
      return 2 * slope(k - 1) * slope(k) / (slope(k - 1) + slope(k));
    };
    const double h = x_[i + 1] - x_[i], f = (u - x_[i]) / h, g = f * f, c = g * f;
    return (2 * c - 3 * g + 1) * y_[i] + (c - 2 * g + f) * h * tangent(i) + (3 * g - 2 * c) * y_[i + 1] + (c - g) * h * tangent(i + 1);
  }
  double inverse(double v) const {
    double a = x_.front(), b = x_.back();
    for (int i = 0; i < 100 && b - a > 1e-15; ++i) ((*this)(0.5 * (a + b)) < v ? a : b) = 0.5 * (a + b);
    return 0.5 * (a + b);
  }

 private:
  Num x_, y_;
  Spline s_;
  bool straight_ = false, steps_ = false;
};

}  // namespace ak::nurbs
