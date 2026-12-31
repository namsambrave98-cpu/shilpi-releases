// Finds which of very many boxes lie near a place without looking at them all: each group of sixteen
// neighbours has a box round it, and so on up to one round everything. Made in one go from a list.
#pragma once

#include <akriti/draft/entity.hpp>

#include <cstdint>
#include <vector>

namespace ak::draft {

class BoxTree {
 public:
  void build(const std::vector<Box2>& boxes);
  void clear() { nodes_ = {}, levels_ = {}, at_ = {}; }
  // Adds the places in the list of all boxes that may overlap `b`, in no order. The boxes in here are a hair
  // larger than those given (they are kept in half the room), so what comes out is to be looked at once more.
  void find(const Box2& b, std::vector<std::uint32_t>& out) const;

 private:
  struct Node {
    float x0, y0, x1, y1;
  };
  std::vector<Node> nodes_;             // the boxes themselves, then the level above, and so on
  std::vector<std::size_t> levels_;     // where each level begins
  std::vector<std::uint32_t> at_;       // which box of the list each of the first is
};

}  // namespace ak::draft
