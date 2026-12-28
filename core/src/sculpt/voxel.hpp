// A grid over a mesh: where its lines meet the surface, which of its cells hold some of it, and the
// four-sided faces that go across its cut edges. Shared by DynaMesh and the offset tools.
#pragma once

#include "internal.hpp"

#include <array>
#include <bit>

namespace ak::sculpt {

struct Grid {
  double o[3] = {0, 0, 0}, h = 1;
  int n[3] = {1, 1, 1};  // grid points along each axis
  Grid() = default;
  // `resolution` cells along the longest side of the box, and `room` free cells round it.
  Grid(const Box3& b, int resolution, int room);
  V3 at(double i, double j, double k) const { return {float(o[0] + h * i), float(o[1] + h * j), float(o[2] + h * k)}; }
  std::vector<std::array<double, 3>> steps(const std::vector<V3>& v) const;  // the points in grid steps
};

// Crossings of the surface with the grid lines that run along one axis.
struct GridLines {
  int axis = 0, u = 1, v = 2;
  std::vector<std::uint32_t> start;  // per line, into the two below
  std::vector<float> at;             // where along the axis, in grid steps, sorted
  std::vector<std::int16_t> wind;    // the winding after passing this crossing

  std::size_t line(int iu, int iv, const Grid& g) const { return std::size_t(iv) * std::size_t(g.n[u]) + std::size_t(iu); }
  bool inside(const int p[3], const Grid& g) const {
    const std::size_t l = line(p[u], p[v], g);
    const auto from = at.begin() + start[l], to = at.begin() + start[l + 1];
    const auto it = std::lower_bound(from, to, float(p[axis]));
    return it != from && wind[std::size_t(it - at.begin()) - 1] != 0;
  }
};
GridLines scan(const TriMesh& m, const std::vector<std::array<double, 3>>& steps, const Grid& g, int axis);

// Edge a*4 + du + 2*dv of a cell runs along axis a at offsets du, dv on the other two.
inline int cellCorner(const int c[3]) { return c[0] + 2 * c[1] + 4 * c[2]; }
void cellEdgeEnds(int edge, int& a, int& b);

// Which of a cell's twelve edges belong together, for each of the 256 ways its corners can be in.
// Where a face has its inside corners on a diagonal they are kept apart, the same from both cells
// that share the face.
struct CellTable {
  std::array<std::array<std::int8_t, 12>, 256> group;  // -1: the edge is not cut
  std::array<std::uint8_t, 256> groups;
  static const CellTable& get();

 private:
  CellTable();
};

// The cells in use, kept in blocks, so that a fine grid costs what its surface costs.
class Cells {
 public:
  explicit Cells(const Grid& g);
  void mark(int i, int j, int k) {
    Block& b = blockFor(i, j, k);
    const int bit = local(i, j, k);
    b.bits[std::size_t(bit >> 6)] |= 1ull << (bit & 63);
  }
  bool marked(int i, int j, int k) const {
    const int b = top_[blockAt(i, j, k)], bit = local(i, j, k);
    return b >= 0 && ((blocks_[std::size_t(b)].bits[std::size_t(bit >> 6)] >> (bit & 63)) & 1);
  }
  void number();                               // after the marking: gives every cell its place
  std::size_t count() const { return pos_.size(); }
  int find(int i, int j, int k) const {        // the cell's place, or -1
    if (i < 0 || j < 0 || k < 0 || i >= n_[0] * B || j >= n_[1] * B || k >= n_[2] * B) return -1;
    const int b = top_[blockAt(i, j, k)];
    if (b < 0) return -1;
    const int bit = local(i, j, k);
    const std::uint64_t w = blocks_[std::size_t(b)].bits[std::size_t(bit >> 6)], one = 1ull << (bit & 63);
    if (!(w & one)) return -1;
    return blocks_[std::size_t(b)].first[std::size_t(bit >> 6)] + std::popcount(w & (one - 1));
  }
  void where(std::size_t cell, int c[3]) const {
    const std::uint64_t p = pos_[cell];
    c[0] = int(p & 0xffff), c[1] = int((p >> 16) & 0xffff), c[2] = int((p >> 32) & 0xffff);
  }

 private:
  static constexpr int B = 16;
  struct Block {
    std::array<std::uint64_t, 64> bits{};
    std::array<int, 64> first{};
    int at[3];
  };
  std::size_t blockAt(int i, int j, int k) const {
    return std::size_t(i / B) + std::size_t(n_[0]) * (std::size_t(j / B) + std::size_t(n_[1]) * std::size_t(k / B));
  }
  static int local(int i, int j, int k) { return (i & 15) | ((j & 15) << 4) | ((k & 15) << 8); }
  Block& blockFor(int i, int j, int k) {
    int& b = top_[blockAt(i, j, k)];
    if (b < 0) {
      b = int(blocks_.size());
      blocks_.emplace_back();
      blocks_.back().at[0] = i / B, blocks_.back().at[1] = j / B, blocks_.back().at[2] = k / B;
    }
    return blocks_[std::size_t(b)];
  }
  int n_[3];
  std::vector<int> top_;
  std::vector<Block> blocks_;
  std::vector<std::uint64_t> pos_;
};

using Quad = std::array<int, 4>;

// One four-sided face across every cut grid edge. `cut(cell, axis)` is 1 when the edge at the cell's
// low corner leaves the form going up the axis, -1 when it enters it, 0 when it is not cut;
// `point(cell, edge)` is the new point that this edge of this cell belongs to, or -1.
template <class Cut, class Point>
std::vector<Quad> facesAcross(const Cells& cells, const Cut& cut, const Point& point) {
  constexpr std::size_t kPart = 65536;
  const std::size_t parts = cells.count() / kPart + 1;
  std::vector<std::vector<Quad>> made(parts);
  parallelFor(parts, 1, [&](std::size_t from, std::size_t to) {
    for (std::size_t part = from; part < to; ++part)
      for (std::size_t c = part * kPart; c < std::min((part + 1) * kPart, cells.count()); ++c) {
        int base[3];
        cells.where(c, base);
        for (int axis = 0; axis < 3; ++axis) {
          const int way = cut(c, axis);
          if (!way) continue;
          const int u = (axis + 1) % 3, v = (axis + 2) % 3;
          static constexpr int du[4] = {0, 1, 1, 0}, dv[4] = {0, 0, 1, 1};
          Quad q;
          bool whole = true;
          for (int k = 0; k < 4 && whole; ++k) {
            int at[3] = {base[0], base[1], base[2]};
            at[u] -= du[k], at[v] -= dv[k];
            const int other = k == 0 ? int(c) : cells.find(at[0], at[1], at[2]);
            q[std::size_t(k)] = other < 0 ? -1 : point(std::size_t(other), axis * 4 + du[k] + 2 * dv[k]);
            whole = q[std::size_t(k)] >= 0;
          }
          if (!whole) continue;
          if (way < 0) std::swap(q[1], q[3]);  // outwards runs from the inside end to the outside end
          made[part].push_back(q);
        }
      }
  });
  std::vector<Quad> out;
  std::size_t n = 0;
  for (auto& p : made) n += p.size();
  out.reserve(n);
  for (auto& p : made) {
    out.insert(out.end(), p.begin(), p.end());
    p = {};
  }
  return out;
}

}  // namespace ak::sculpt
