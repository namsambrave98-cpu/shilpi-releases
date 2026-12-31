#include <akriti/draft/box_tree.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ak::draft {

namespace {
constexpr std::size_t kMany = 16;   // to a node
constexpr float kFar = std::numeric_limits<float>::infinity();
float down(double v) {
  const float f = float(v);
  return double(f) > v ? std::nextafter(f, -kFar) : f;
}
float up(double v) {
  const float f = float(v);
  return double(f) < v ? std::nextafter(f, kFar) : f;
}
}  // namespace

void BoxTree::build(const std::vector<Box2>& boxes) {
  clear();
  at_.reserve(boxes.size());
  for (std::size_t i = 0; i < boxes.size(); ++i)
    if (boxes[i].valid()) at_.push_back(std::uint32_t(i));
  if (at_.empty()) return;
  // Into upright strips, then each strip from bottom to top: neighbours come to lie in the same node.
  struct Middle {
    double x, y;
    std::uint32_t at;
  };
  std::vector<Middle> m;
  m.reserve(at_.size());
  for (auto i : at_) m.push_back({boxes[i].lo.x + boxes[i].hi.x, boxes[i].lo.y + boxes[i].hi.y, i});
  std::sort(m.begin(), m.end(), [](const Middle& a, const Middle& b) { return a.x < b.x; });
  const std::size_t strip = std::max<std::size_t>(1, std::size_t(std::ceil(std::sqrt(double(m.size()) / double(kMany))))) * kMany;
  for (std::size_t i = 0; i < m.size(); i += strip)
    std::sort(m.begin() + std::ptrdiff_t(i), m.begin() + std::ptrdiff_t(std::min(m.size(), i + strip)), [](const Middle& a, const Middle& b) { return a.y < b.y; });
  nodes_.reserve(m.size() + m.size() / (kMany - 1) + 8);
  for (std::size_t i = 0; i < m.size(); ++i) {
    const Box2& b = boxes[at_[i] = m[i].at];
    nodes_.push_back({down(b.lo.x), down(b.lo.y), up(b.hi.x), up(b.hi.y)});
  }
  levels_ = {0};
  for (std::size_t from = 0, to = nodes_.size(); to - from > 1; from = to, to = nodes_.size()) {
    levels_.push_back(to);
    for (std::size_t i = from; i < to; i += kMany) {
      Node n = nodes_[i];
      for (std::size_t k = i + 1; k < std::min(to, i + kMany); ++k)
        n = {std::min(n.x0, nodes_[k].x0), std::min(n.y0, nodes_[k].y0), std::max(n.x1, nodes_[k].x1), std::max(n.y1, nodes_[k].y1)};
      nodes_.push_back(n);
    }
  }
}

void BoxTree::find(const Box2& b, std::vector<std::uint32_t>& out) const {
  if (levels_.empty() || !b.valid()) return;
  struct Look {
    std::size_t level, i;
  };
  std::vector<Look> open{{levels_.size() - 1, 0}};
  while (!open.empty()) {
    const auto [level, i] = open.back();
    open.pop_back();
    const Node& n = nodes_[levels_[level] + i];
    if (double(n.x0) > b.hi.x || double(n.x1) < b.lo.x || double(n.y0) > b.hi.y || double(n.y1) < b.lo.y) continue;
    if (!level) {
      out.push_back(at_[i]);
      continue;
    }
    const std::size_t below = levels_[level] - levels_[level - 1];
    for (std::size_t k = i * kMany; k < std::min(below, (i + 1) * kMany); ++k) open.push_back({level - 1, k});
  }
}

}  // namespace ak::draft
