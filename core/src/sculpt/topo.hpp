// A triangle mesh whose connections can change: edges split, collapsed and turned in place. Used by
// the brushes that add detail as they go (Sculptris Pro) and by remeshing.
//
// Faces that are gone stay in their place, marked, until the mesh is stored again.
#pragma once

#include "internal.hpp"

namespace ak::sculpt {

class Topo {
 public:
  // Told before anything changes, so that it can be undone and drawn again.
  struct Hooks {
    virtual ~Hooks() = default;
    virtual void vert(int) {}                    // point is about to move or change
    virtual void face(int) {}                    // face is about to change or die
    virtual void born(int /*face*/, int /*from*/) {}
    virtual void bornVert(int) {}
    virtual void died(int /*face*/) {}
  };
  Hooks* hooks = nullptr;

  std::vector<V3> v;
  std::vector<float> mask;   // as long as v
  std::vector<Tri> t;        // {-1,-1,-1}: gone
  std::vector<int> mate;     // as long as t

  struct Span {
    const int* b;
    const int* e;
    const int* begin() const { return b; }
    const int* end() const { return e; }
    int size() const { return int(e - b); }
  };

  void load(const TriMesh& m);
  TriMesh store(std::vector<int>* newPoint = nullptr) const;  // without the gaps
  void rebuildFans();                                         // after the arrays were written directly

  Span fan(int p) const {
    const Fan& f = fans_[std::size_t(p)];
    return {pool_.data() + f.off, pool_.data() + f.off + f.n};
  }
  bool alive(int f) const { return t[std::size_t(f)][0] >= 0; }
  std::size_t faces() const { return live_; }

  int facesOn(int a, int b, int out[2]) const;               // faces on edge ab; returns how many (may be more than 2)
  bool onBorder(int p) const;
  void ring(int p, std::vector<int>& out) const;             // neighbours, sorted, once each
  V3 normal(int f) const {
    const Tri& x = t[std::size_t(f)];
    return (v[std::size_t(x[1])] - v[std::size_t(x[0])]).cross(v[std::size_t(x[2])] - v[std::size_t(x[0])]);
  }
  V3 pointNormal(int p) const {
    V3 n;
    for (int f : fan(p)) n += normal(f);
    return n.normalized();
  }

  int split(int a, int b, const V3& at);                     // the new point, or -1
  bool mayCollapse(int a, int b, const V3& to, float longest2);
  void collapse(int a, int b, const V3& to);                 // b goes into a
  bool flip(int a, int b);                                   // turns the edge the other way across its two faces
  void unmate(int f);
  void put(int f, const Tri& x, int m);                      // writes a face directly (undo); fans follow

 private:
  struct Fan {
    std::uint32_t off = 0;
    std::uint16_t n = 0, cap = 0;
  };
  void add(int p, int f);
  void remove(int p, int f);
  int newFace(const Tri& x, int from);
  void kill(int f);
  std::vector<Fan> fans_;
  std::vector<int> pool_;
  std::vector<int> freeFaces_, freePoints_;
  std::size_t live_ = 0;
  std::vector<int> ra_, rb_;
};

}  // namespace ak::sculpt
