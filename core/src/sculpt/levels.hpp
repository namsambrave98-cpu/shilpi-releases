// Subdivision: how a mesh divides, and a stack of levels that remembers fine detail while a coarser
// level is worked on.
#pragma once

#include "internal.hpp"

#include <cstdint>

namespace ak::sculpt {

// Every triangle into four. The points there were keep their places in the list and one new point
// for each side follows them; triangle i becomes 4i .. 4i + 3 (its corners in order, then the middle).
// Halves of a quad become halves of its four quads. The same faces always divide the same way.
class Division {
 public:
  explicit Division(const TriMesh& m);
  std::size_t points() const { return nv_ + edge_.size(); }
  // Places for the new points. Smooth: Catmull and Clark's rounding on quads, Loop's on triangles;
  // open and creased sides are rounded only along themselves, and their meetings stay put.
  std::vector<V3> place(const std::vector<V3>& v, bool smooth) const;
  std::vector<float> mask(const std::vector<float>& was) const;   // halfway between the ends
  void faces(TriMesh& out) const;                                  // t, mate, group and crease

 private:
  struct Edge {
    int a, b;            // a < b
    int f = -1, g = -1;  // the faces on it
    bool hard = false;   // open, creased, or shared by more than two
    bool open = false;
  };
  int far(int f) const;  // the corner of f's other half that f does not have
  const TriMesh& m_;
  std::size_t nv_;
  Adjacency at_;
  std::vector<Edge> edge_;
  std::vector<std::array<int, 3>> side_;  // per face: the edge from corner k to k + 1
};

// Takes one division back, faces only: 4i .. 4i + 3 become triangle i again.
void undivide(TriMesh& fine);

// Levels below and above the one being worked on. The current level's mesh is held by the caller.
//
// Going down keeps the fine points as they are together with the coarse ones they belong to. Going up
// again gives back exactly the same numbers where nothing changed, and elsewhere puts each point's
// offset from the smooth surface back in that surface's own directions, so detail rides on the form.
struct Levels {
  struct Below {
    bool smooth = true;            // how the level above it is made
    std::vector<V3> v;             // its points
    std::vector<V3> arrive;        // where the same points were in the level above when that was entered
  };
  struct Above {
    bool smooth = true;
    std::vector<V3> v, base;       // its points, and the coarser ones they go with
    std::vector<float> mask, baseMask;
    std::vector<std::uint16_t> group, baseGroup;
    std::vector<std::uint8_t> crease, baseCrease;
    std::size_t bytes() const;
  };
  std::vector<Below> below;        // coarsest first
  std::vector<Above> above;        // the next one up is last

  int level() const { return int(below.size()); }                       // 0: the coarsest
  int count() const { return int(below.size() + above.size()) + 1; }
  std::size_t bytes() const;

  void divide(TriMesh& m, bool smooth);     // a new finest level; only from the finest
  // Each gives back the record it used up when something had changed since that was made, so that undo
  // can put the very same numbers back; empty otherwise.
  Above up(TriMesh& m);
  Below down(TriMesh& m);
  void entered(const TriMesh& m);           // m's points were placed anew: what follows is measured from here
};

// Levels made again over a new coarse mesh: it is divided until it has more faces than `source`, and at
// each level takes `source`'s detail. Gives the finest mesh back, with the levels under it.
TriMesh relevel(TriMesh base, const TriMesh& source, Levels& out);

}  // namespace ak::sculpt
