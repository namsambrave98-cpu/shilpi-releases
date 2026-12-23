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

// Values between given places: a cubic spline, smooth to the second derivative. Over a closed
// range of length 1 it is smooth round the seam as well.
class Smooth {
 public:
  Smooth(std::vector<double> x, std::vector<double> y, bool closed) : x_(std::move(x)), y_(std::move(y)), closed_(closed) {
    const std::size_t n = x_.size();
    m_.assign(n, 0.0);
    flat_ = std::all_of(y_.begin(), y_.end(), [&](double v) { return v == y_[0]; });
    if (flat_ || n < 3 - std::size_t(closed)) return;
    if (closed) x_.push_back(x_[0] + 1), y_.push_back(y_[0]), m_.push_back(0);
    // Second derivatives, by relaxation: a handful of places, strongly diagonal.
    const std::size_t e = x_.size();
    for (int it = 0; it < 200; ++it)
      for (std::size_t i = closed ? 0 : 1; i + 1 < e; ++i) {
        const std::size_t p = i ? i - 1 : e - 2;
        const double h0 = i ? x_[i] - x_[p] : x_[e - 1] - x_[e - 2], h1 = x_[i + 1] - x_[i];
        const double s0 = (y_[i] - y_[p]) / h0, s1 = (y_[i + 1] - y_[i]) / h1;
        m_[i] = (6 * (s1 - s0) - h0 * m_[p] - h1 * m_[i + 1]) / (2 * (h0 + h1));
        if (i == 0) m_[e - 1] = m_[0];
      }
  }
  double operator()(double t) const {
    if (flat_ || x_.size() == 1) return y_[0];
    if (closed_ && t < x_[0]) t += 1;
    std::size_t i = 0;
    while (i + 2 < x_.size() && t > x_[i + 1]) ++i;
    const double h = x_[i + 1] - x_[i], b = std::clamp((t - x_[i]) / h, 0.0, 1.0), a = 1 - b;
    return a * y_[i] + b * y_[i + 1] + ((a * a * a - a) * m_[i] + (b * b * b - b) * m_[i + 1]) * h * h / 6;
  }

 private:
  std::vector<double> x_, y_, m_;
  bool closed_, flat_ = false;
};

// Spline interpolation through values at places on [0, 1] as a fixed recipe: knots, and what each
// value adds to each control point. When closed, the last value is the first one again.
struct Through {
  int deg = 3;
  Num t;
  std::vector<Num> m;  // m[control point][value]
  Through(const Num& at, bool closed) {
    const std::size_t n = at.size();
    if (!closed) {
      deg = std::min<int>(3, int(n) - 1);
      t = throughKnots(deg, at);
      m = toPoints(deg, t, at);
      return;
    }
    t = clampedKnots(3, 0, 1, std::vector<double>(at.begin() + 1, at.end() - 1));
    m.assign(n + 2, Num(n, 0.0));
    const std::vector<double> x(at.begin(), at.end() - 1);
    for (std::size_t k = 0; k + 1 < n; ++k) {
      std::vector<double> y(n - 1, 0.0);
      y[k] = 1;
      const Smooth f(x, y, true);
      const Spline s = interpolate(3, t, [&](double u) { return Num{f(u)}; });
      for (std::size_t i = 0; i < s.cp.size(); ++i) m[i][k] = s.cp[i][0];
    }
  }
};

// A smooth rising function through (x, y): a cubic spline where that rises, otherwise one that
// keeps to the data's own slopes.
class Pace {
 public:
  Pace(Num x, Num y, bool closed = false) : x_(std::move(x)), y_(std::move(y)) {
    const std::size_t n = x_.size();
    double worst = 0;
    for (std::size_t i = 0; i < n; ++i) worst = std::max(worst, std::abs((y_[i] - y_[0]) / (y_[n - 1] - y_[0]) - (x_[i] - x_[0]) / (x_[n - 1] - x_[0])));
    if (worst < 1e-10) {
      straight_ = true;
      return;
    }
    const double mean = (y_[n - 1] - y_[0]) / (x_[n - 1] - x_[0]);
    if (closed) {  // even pace plus something smooth all the way round
      std::vector<double> at(x_.begin(), x_.end() - 1), off;
      for (std::size_t i = 0; i + 1 < n; ++i) off.push_back(y_[i] - y_[0] - mean * (x_[i] - x_[0]));
      round_.emplace_back(at, off, true);
      for (int i = 0; i < 200 && !steps_; ++i)
        if ((*this)((i + 1) / 200.0) - (*this)(i / 200.0) < 0.1 * mean / 200) steps_ = true;
      if (steps_) round_.clear();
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
    const Spline d = s_.derivative();
    for (int i = 0; i <= 200 && !steps_; ++i)
      if (d.eval(x_[0] + (x_[n - 1] - x_[0]) * i / 200)[0] < 0.1 * mean) steps_ = true;
  }
  double operator()(double u) const {
    const std::size_t n = x_.size();
    if (straight_) return y_[0] + (y_[n - 1] - y_[0]) * (u - x_[0]) / (x_[n - 1] - x_[0]);
    if (!round_.empty()) return y_[0] + (y_[n - 1] - y_[0]) * u + round_[0](u);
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
  std::vector<Smooth> round_;
  bool straight_ = false, steps_ = false;
};

// Length along a curve as a share of the whole, and the way back.
class Lengths {
 public:
  explicit Lengths(const Handle(Geom_BSplineCurve)& c) : c_(c) {
    at_ = {c->FirstParameter()}, sum_ = {0};
    for (int k = 1; k < c->NbKnots(); ++k)
      for (int i = 1; i <= 8; ++i) {
        const double b = c->Knot(k) + (c->Knot(k + 1) - c->Knot(k)) * i / 8;
        sum_.push_back(sum_.back() + piece(at_.back(), b));
        at_.push_back(b);
      }
  }
  double share(double u) const {
    std::size_t i = std::size_t(std::upper_bound(at_.begin(), at_.end(), u) - at_.begin());
    i = std::clamp<std::size_t>(i, 1, at_.size() - 1) - 1;
    return (sum_[i] + piece(at_[i], u)) / sum_.back();
  }
  double at(double share) const {
    const double want = std::clamp(share, 0.0, 1.0) * sum_.back();
    std::size_t i = std::size_t(std::upper_bound(sum_.begin(), sum_.end(), want) - sum_.begin());
    i = std::clamp<std::size_t>(i, 1, sum_.size() - 1) - 1;
    double u = at_[i] + (at_[i + 1] - at_[i]) * (want - sum_[i]) / std::max(1e-300, sum_[i + 1] - sum_[i]);
    for (int k = 0; k < 8; ++k) {
      const double v = speed(u);
      if (v < 1e-12) break;
      u = std::clamp(u - (sum_[i] + piece(at_[i], u) - want) / v, at_[i], at_[i + 1]);
    }
    return u;
  }

 private:
  double speed(double u) const {
    gp_Pnt p;
    gp_Vec d;
    c_->D1(u, p, d);
    return d.Magnitude();
  }
  double piece(double a, double b) const {  // Gauss, 5 points
    static const double x[] = {0, 0.5384693101056831, 0.9061798459386640}, w[] = {0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
    const double m = 0.5 * (a + b), h = 0.5 * (b - a);
    double s = w[0] * speed(m);
    for (int i = 1; i < 3; ++i) s += w[i] * (speed(m - h * x[i]) + speed(m + h * x[i]));
    return s * h;
  }
  Handle(Geom_BSplineCurve) c_;
  std::vector<double> at_, sum_;
};

}  // namespace ak::nurbs
