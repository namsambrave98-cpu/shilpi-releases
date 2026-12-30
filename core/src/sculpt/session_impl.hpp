// The inside of a sculpt session: shared by session.cpp and the other sources that work on one.
#pragma once

#include <akriti/sculpt/session.hpp>

#include "contact.hpp"
#include "levels.hpp"
#include "topo.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <numeric>
#include <queue>
#include <numeric>

namespace ak::sculpt {

namespace session {

constexpr int kLeaf = 3000;                       // triangles in a piece
constexpr std::size_t kUndoBytes = 700u << 20;

struct VertSave {
  int i;
  V3 p;
  float mask;
};
struct FaceSave {
  int f;
  Tri t;
  int mate, leaf;
  std::uint16_t group = 0;
  std::uint8_t crease = 0, hidden = 0;
};
struct Raw {
  std::vector<V3> v;
  std::vector<float> mask;
  std::vector<Tri> t;
  std::vector<int> mate;
  std::vector<std::uint16_t> group;
  std::vector<std::uint8_t> crease;
};
struct Layer {
  std::string name;
  float strength = 1;
  std::shared_ptr<const std::vector<V3>> offsets;
};
struct Kept {  // what stands beside the mesh, on its faces
  std::vector<Layer> layers;
  int recording = -1;
  std::shared_ptr<const std::vector<V3>> base, morph;  // base: the points as recording began
  std::uint64_t faces = 0;
  bool empty() const { return layers.empty() && !morph; }
};
struct Step {
  // Edit: points and faces put back one by one. Whole: another mesh. Go: to another level. Divide: a new
  // level. Cut: levels below or above taken away.
  // Hide: faces shown or hidden.
  enum Kind { Edit, Whole, Go, Divide, Cut, Hide } kind = Edit;
  std::vector<std::uint8_t> hidden;              // Whole, Go, Divide, Hide: as it was; empty: all shown
  std::vector<VertSave> verts;
  std::vector<FaceSave> faces;
  std::unique_ptr<Raw> whole;
  std::shared_ptr<std::map<int, std::string>> names;  // of the polygroups as they were, if this changed them
  std::shared_ptr<Kept> kept;                    // layers and morph target as they were, if this changed them
  bool topology = false;
  Levels levels;                                 // Whole and Cut: those to put back
  int level = 0;                                 // Go: where to
  std::size_t points = 0, slots = 0;             // Edit: how long the point and face lists were before
  std::vector<std::pair<V3, float>> tail;        // Edit: the points (and masks) cut off their end
  bool smooth = true;                            // Divide
  std::vector<Levels::Above> usedUp;             // Go: what the way there used, last step last
  std::vector<Levels::Below> usedDown;
  std::size_t bytes() const {
    std::size_t n = sizeof(Step) + verts.size() * sizeof(VertSave) + faces.size() * sizeof(FaceSave) + tail.size() * sizeof(V3) * 2;
    if (whole) n += whole->v.size() * 16 + whole->t.size() * 19;
    n += levels.bytes() + hidden.size();
    for (auto& a : usedUp) n += a.bytes();
    for (auto& b : usedDown) n += (b.v.size() + b.arrive.size()) * sizeof(V3);
    return n;
  }
};

struct Leaf {
  std::vector<int> faces;                        // those shown
  std::vector<int> away;                         // those hidden
  Box3 box;
  std::uint64_t version = 1;
  bool stale = true;
};

struct Turn {  // a mirror or turn about the middle
  float m[9];
  bool mirrored = false;
  V3 dir(const V3& d) const {
    return {m[0] * d.x + m[1] * d.y + m[2] * d.z, m[3] * d.x + m[4] * d.y + m[5] * d.z, m[6] * d.x + m[7] * d.y + m[8] * d.z};
  }
  V3 point(const V3& p, const V3& c) const { return dir(p - c) + c; }
};

inline std::vector<Turn> turns(const Symmetry& s) {
  std::vector<Turn> out;
  const int radial = std::clamp(s.radial, 1, 64);
  const int a = std::clamp(s.radialAxis, 0, 2), u = (a + 1) % 3, v = (a + 2) % 3;
  for (int k = 0; k < radial; ++k) {
    const float t = 6.28318531f * float(k) / float(radial), c = std::cos(t), sn = std::sin(t);
    for (int bits = 0; bits < 8; ++bits) {
      if (((bits & 1) && !s.x) || ((bits & 2) && !s.y) || ((bits & 4) && !s.z)) continue;
      Turn T{};
      float r[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
      r[a][a] = 1, r[u][u] = c, r[u][v] = -sn, r[v][u] = sn, r[v][v] = c;
      for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) T.m[i * 3 + j] = (bits & (1 << i) ? -r[i][j] : r[i][j]);
      T.mirrored = ((bits & 1) + ((bits >> 1) & 1) + ((bits >> 2) & 1)) % 2 == 1;
      out.push_back(T);
    }
  }
  return out;
}

inline float smooth01(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

struct Grab {
  int i;
  V3 origin;
  float a[9];  // how this point follows the pull, mirrors included
  float w;     // Twist: how much of the turn it takes
};

}  // namespace session

using namespace session;

struct Session::Impl : Topo::Hooks {
  Topo tp;
  std::vector<V3> n;                             // point normals
  std::vector<Leaf> leaves;
  std::vector<int> faceLeaf, faceSlot;
  std::vector<std::uint8_t> hidden;              // per face
  std::uint64_t versions = 1, layout = 1;
  std::deque<Step> undo, redo;
  Levels levels;
  int topologySteps = 0;
  Kept kept;
  std::string note;
  bool transforming = false;
  std::uint64_t faceKey() const;                 // deform.cpp, as the next few are
  void tie(Step& s);
  void shift(int p, const V3& to);
  template <class F>
  void reshape(std::shared_ptr<Kept> before, F&& change);
  void fold();
  void addOffsets(const Layer& l, float times);
  bool dropLayer(Session& s, int i, bool keepShape);
  std::size_t edits = 0, made = 0, letGo = 0;    // steps made, undone and redone; only those made; those trim() dropped
  std::map<int, std::string> groupNames;         // also groups made without faces yet
  void renamed(std::map<int, std::string> before, std::size_t editsBefore);

  // ---- contact.cpp: strokes that keep clear of the other polygroups
  std::uint64_t joins = 1, piecesAt = 0;         // joins: goes up when faces are made, taken away or replaced
  std::vector<int> pieceOf;                      // the loose part each point is in
  int pieceCount = 0;
  struct Contact {
    bool any = false;                            // something stands still at all
    float gap = 0;
    std::vector<std::unique_ptr<StillTree>> trees;  // of each leaf, once looked at
    std::vector<char> looked;
    std::vector<const StillTree*> near;          // those by the stamp
    std::vector<std::uint8_t> closed;            // of each loose part
    std::vector<Box3> inBox;                     // of the closed ones, the box
    std::vector<int> closedOnes;
    std::vector<std::uint32_t> begun;            // of each point: the stroke, and whether it was inside something
    std::vector<int> place;                      // of each point: where in `moved` it is
    std::vector<std::uint32_t> faceMark;
    std::uint32_t facePass = 0;
    std::vector<V3> goal;
  } contact;
  struct Barrier {
    int axis;
    float at;
  };
  std::vector<Barrier> barriers;                 // mirrors that two worked groups stand on either side of
  V3 lastPull;                                   // Move and its kind: the pull of the stamp before
  float pulledBy = 0;                            // and how far this one goes on from it
  std::vector<V3> was;                           // where the points of `moved` stood before the stamp
  void findPieces();
  bool still(int f) const;
  void startContact();
  bool readyStill(const Box3& box, bool near = true);
  bool insideStill(int p, const V3& q) const;
  V3 slide(const V3& from, const V3& to) const;
  V3 apart(const V3& from, V3 to) const;
  static bool passed(const V3 old[3], const V3 now[3], const V3& w);
  template <class Free>
  void push(const std::vector<int>& faces, const std::vector<V3>& from, const Free& free, int rounds);
  void keepClear();
  bool besideStill(const V3& p, float reach);

  // the stroke under way
  bool stroking = false;
  Step step;
  BrushSettings brush;
  Symmetry sym;
  Detail detail;
  std::vector<Turn> turn;
  std::vector<std::uint32_t> savedV, savedF;     // stroke number that saved it
  std::uint32_t stroke = 0;
  std::vector<Grab> grabbed;
  bool grabbing = false;
  std::vector<std::uint32_t> layerStamp;
  std::vector<float> layerHeight;
  std::vector<V3> layerOrigin, layerNormal;

  // scratch
  std::vector<std::uint32_t> mark, accMark;
  std::uint32_t pass = 0, accPass = 0;
  std::vector<V3> acc;
  std::vector<float> wsum, wmax;
  std::vector<int> accList, moved;
  mutable std::vector<std::uint32_t> pieceMark;
  mutable std::vector<std::uint32_t> pieceIndex;
  mutable std::vector<std::uint16_t> pieceGroup;
  mutable std::uint32_t piecePass = 0;
  mutable std::vector<int> pointsCache;
  mutable std::uint64_t pointsAt = 0;

  void grow() {
    const std::size_t nv = tp.v.size();
    if (n.size() < nv) {
      const std::size_t room = n.empty() ? nv : nv + nv / 8 + 64;  // room to grow only once it does
      n.resize(room), savedV.resize(room, 0), mark.resize(room, 0), accMark.resize(room, 0), acc.resize(room), wsum.resize(room),
          wmax.resize(room), pieceMark.resize(room, 0), pieceIndex.resize(room);
      if (!layerStamp.empty()) needLayer();
    }
    const std::size_t nf = tp.t.size();
    if (faceLeaf.size() < nf) {
      const std::size_t room = faceLeaf.empty() ? nf : nf + nf / 8 + 64;
      faceLeaf.resize(room, -1), faceSlot.resize(room, -1), savedF.resize(room, 0), hidden.resize(room, 0);
    }
  }

  void needLayer() {  // only the Layer brush asks for these
    const std::size_t room = n.size();
    layerStamp.resize(room, 0), layerHeight.resize(room), layerOrigin.resize(room), layerNormal.resize(room);
  }

  // ---- pieces
  void touch(int leaf) {
    if (leaf < 0) return;
    Leaf& l = leaves[std::size_t(leaf)];
    l.version = ++versions;
    l.stale = true;
  }
  void addToLeaf(int f, int leaf) {
    faceLeaf[std::size_t(f)] = leaf;
    auto& l = hidden[std::size_t(f)] ? leaves[std::size_t(leaf)].away : leaves[std::size_t(leaf)].faces;
    faceSlot[std::size_t(f)] = int(l.size());
    l.push_back(f);
    touch(leaf);
  }
  void removeFromLeaf(int f) {
    const int leaf = faceLeaf[std::size_t(f)];
    if (leaf < 0) return;
    auto& l = hidden[std::size_t(f)] ? leaves[std::size_t(leaf)].away : leaves[std::size_t(leaf)].faces;
    const int slot = faceSlot[std::size_t(f)];
    l[std::size_t(slot)] = l.back();
    faceSlot[std::size_t(l.back())] = slot;
    l.pop_back();
    faceLeaf[std::size_t(f)] = -1;
    touch(leaf);
  }
  V3 centreOf(int f) const {
    const Tri& t = tp.t[std::size_t(f)];
    return (tp.v[std::size_t(t[0])] + tp.v[std::size_t(t[1])] + tp.v[std::size_t(t[2])]) / 3.0f;
  }
  // Cuts a run of faces in two until each part is small enough; each part becomes a piece. The first one
  // goes into `into` when that is given.
  struct Item {
    V3 centre;
    int face;
  };
  std::vector<Item> itemsOf(const std::vector<int>& faces) const {
    std::vector<Item> items(faces.size());
    parallelFor(faces.size(), 50000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) items[i] = {centreOf(faces[i]), faces[i]};
    });
    return items;
  }
  void cut(std::vector<Item> items, int into) {
    using Run = std::pair<std::size_t, std::size_t>;
    auto halve = [&](const Run& r) {
      Box3 c;
      for (std::size_t i = r.first; i < r.second; ++i) c.add(items[i].centre);
      const V3 z = c.size();
      const int ax = z.x >= z.y && z.x >= z.z ? 0 : z.y >= z.z ? 1 : 2;
      const std::size_t mid = (r.first + r.second) / 2;
      const auto at = [&](std::size_t i) { return items.begin() + std::ptrdiff_t(i); };
      std::nth_element(at(r.first), at(mid), at(r.second), [ax](const Item& x, const Item& y) { return x.centre[ax] < y.centre[ax]; });
      return mid;
    };
    // The large runs are halved all at the same time, then each is cut up by itself.
    std::vector<Run> runs{{0, items.size()}};
    for (int round = 0; round < 6 && items.size() > 100000; ++round) {
      std::vector<Run> next(runs.size() * 2);
      parallelFor(runs.size(), 1, [&](std::size_t a, std::size_t b) {
        for (std::size_t i = a; i < b; ++i) {
          const std::size_t mid = halve(runs[i]);
          next[i * 2] = {runs[i].first, mid}, next[i * 2 + 1] = {mid, runs[i].second};
        }
      });
      runs = std::move(next);
    }
    std::vector<std::vector<Run>> small(runs.size());
    parallelFor(runs.size(), 1, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        std::vector<Run> todo{runs[i]};
        while (!todo.empty()) {
          const Run r = todo.back();
          todo.pop_back();
          if (r.second - r.first <= std::size_t(kLeaf)) {
            small[i].push_back(r);
            continue;
          }
          const std::size_t mid = halve(r);
          todo.push_back({mid, r.second}), todo.push_back({r.first, mid});
        }
      }
    });
    std::vector<std::pair<int, Run>> made;
    for (auto& list : small)
      for (const Run& r : list) {
        if (into < 0) into = int(leaves.size()), leaves.emplace_back();
        made.push_back({into, r});
        into = -1;
      }
    parallelFor(made.size(), 16, [&](std::size_t a, std::size_t b) {
      for (std::size_t k = a; k < b; ++k) {
        auto& list = leaves[std::size_t(made[k].first)].faces;
        list.reserve(list.size() + made[k].second.second - made[k].second.first);
        for (std::size_t i = made[k].second.first; i < made[k].second.second; ++i) {
          const std::size_t f = std::size_t(items[i].face);
          faceLeaf[f] = made[k].first, faceSlot[f] = int(list.size());
          list.push_back(items[i].face);
        }
      }
    });
    for (auto& [leaf, r] : made) touch(leaf);
  }
  void buildLeaves() {
    leaves.clear();
    std::fill(faceLeaf.begin(), faceLeaf.end(), -1);
    std::vector<int> faces;
    faces.reserve(tp.faces());
    for (std::size_t f = 0; f < tp.t.size(); ++f)
      if (tp.alive(int(f))) faces.push_back(int(f));
    // cut() puts every face among the shown; the hidden ones are set aside after it.
    cut(itemsOf(faces), -1);
    ++layout;
    repartition();
    refit();
  }
  // Puts each piece's faces in the list their state asks for.
  void repartition() {
    std::vector<std::uint8_t> moved_(leaves.size(), 0);
    parallelFor(leaves.size(), 16, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) {
        Leaf& l = leaves[i];
        auto wrong = [&](const std::vector<int>& list, bool away) {
          return std::any_of(list.begin(), list.end(), [&](int f) { return bool(hidden[std::size_t(f)]) != away; });
        };
        if (!wrong(l.faces, false) && !wrong(l.away, true)) continue;
        std::vector<int> all = std::move(l.faces);
        all.insert(all.end(), l.away.begin(), l.away.end());
        l.faces.clear(), l.away.clear();
        for (int f : all) {
          auto& to = hidden[std::size_t(f)] ? l.away : l.faces;
          faceSlot[std::size_t(f)] = int(to.size());
          to.push_back(f);
        }
        moved_[i] = 1;
      }
    });
    for (std::size_t i = 0; i < leaves.size(); ++i)
      if (moved_[i]) touch(int(i));
    refit();
  }
  std::size_t hiddenCount() const {
    std::size_t n = 0;
    for (auto& l : leaves) n += l.away.size();
    return n;
  }
  // As one list, empty when all is shown.
  std::vector<std::uint8_t> hiddenNow() const {
    if (!hiddenCount()) return {};
    return std::vector<std::uint8_t>(hidden.begin(), hidden.begin() + std::ptrdiff_t(tp.t.size()));
  }
  void setHidden(const std::vector<std::uint8_t>& now) {
    for (std::size_t f = 0; f < tp.t.size(); ++f) hidden[f] = f < now.size() && now[f];
    repartition();
  }
  std::vector<std::uint8_t> packed(const std::vector<std::uint8_t>& h) const {  // as store() numbers faces
    std::vector<std::uint8_t> out;
    out.reserve(tp.faces());
    for (std::size_t f = 0; f < tp.t.size(); ++f)
      if (tp.alive(int(f))) out.push_back(f < h.size() && h[f]);
    return out;
  }
  bool visible(int p) const {
    for (int f : tp.fan(p))
      if (!hidden[std::size_t(f)]) return true;
    return false;
  }
  void splitBigLeaves() {
    const std::size_t count = leaves.size();
    for (std::size_t l = 0; l < count; ++l) {
      if (leaves[l].faces.size() <= std::size_t(kLeaf) * 2) continue;
      std::vector<int> faces = std::move(leaves[l].faces);
      leaves[l].faces.clear();
      for (int f : faces) faceLeaf[std::size_t(f)] = -1;
      cut(itemsOf(faces), int(l));
      touch(int(l));
    }
    refit();
  }
  void refit() {
    std::vector<int> stale;
    for (std::size_t i = 0; i < leaves.size(); ++i)
      if (leaves[i].stale) stale.push_back(int(i));
    parallelFor(stale.size(), 8, [&](std::size_t a, std::size_t b) {
      for (std::size_t k = a; k < b; ++k) {
        Leaf& l = leaves[std::size_t(stale[k])];
        l.box = {};
        for (int f : l.faces)
          for (int p : tp.t[std::size_t(f)]) l.box.add(tp.v[std::size_t(p)]);
        l.stale = false;
      }
    });
  }

  void allNormals() {
    parallelFor(tp.v.size(), 20000, [&](std::size_t a, std::size_t b) {
      for (std::size_t p = a; p < b; ++p) n[p] = tp.pointNormal(int(p));
    });
  }
  // The normals of the points that moved and of those next to them.
  void renormal(const std::vector<int>& points) {
    ++pass;
    std::vector<int> all;
    all.reserve(points.size() * 2);
    for (int p : points)
      for (int f : tp.fan(p))
        for (int q : tp.t[std::size_t(f)])
          if (mark[std::size_t(q)] != pass) mark[std::size_t(q)] = pass, all.push_back(q);
    parallelFor(all.size(), 5000, [&](std::size_t a, std::size_t b) {
      for (std::size_t i = a; i < b; ++i) n[std::size_t(all[i])] = tp.pointNormal(all[i]);
    });
    for (int q : all)
      for (int f : tp.fan(q)) touch(faceLeaf[std::size_t(f)]);
  }

  // ---- what undo needs
  void saveVert(int p) {
    if (!stroking || savedV[std::size_t(p)] == stroke) return;
    savedV[std::size_t(p)] = stroke;
    step.verts.push_back({p, tp.v[std::size_t(p)], tp.mask[std::size_t(p)]});
  }
  void vert(int p) override { saveVert(p); }
  void face(int f) override {
    grow();
    if (stroking && savedF[std::size_t(f)] != stroke) {
      savedF[std::size_t(f)] = stroke;
      step.faces.push_back({f, tp.t[std::size_t(f)], tp.mate[std::size_t(f)], faceLeaf[std::size_t(f)], tp.group[std::size_t(f)], tp.crease[std::size_t(f)],
                            hidden[std::size_t(f)]});
    }
    touch(faceLeaf[std::size_t(f)]);
  }
  void born(int f, int from) override {
    grow();
    step.topology = true, ++joins;
    if (stroking && savedF[std::size_t(f)] != stroke) {  // a slot that did not exist before
      savedF[std::size_t(f)] = stroke;
      step.faces.push_back({f, {-1, -1, -1}, -1, -1});
    }
    if (faceLeaf[std::size_t(f)] < 0) hidden[std::size_t(f)] = hidden[std::size_t(from)], addToLeaf(f, std::max(faceLeaf[std::size_t(from)], 0));
    else touch(faceLeaf[std::size_t(f)]);
    for (int p : tp.t[std::size_t(f)]) moved.push_back(p);
  }
  void bornVert(int p) override {
    grow();
    savedV[std::size_t(p)] = stroke;  // new in this stroke: nothing to go back to
    if (!layerStamp.empty()) layerStamp[std::size_t(p)] = 0;
    n[std::size_t(p)] = {};
  }
  void died(int f) override {
    step.topology = true, ++joins;
    removeFromLeaf(f);
  }

  // ---- finding
  template <class F>
  void eachPointNear(const V3& c, float r, F&& f) {
    ++pass;
    const float r2 = r * r;
    for (auto& l : leaves) {
      if (l.faces.empty() || l.box.distance2(c) > r2) continue;
      for (int face : l.faces)
        for (int p : tp.t[std::size_t(face)]) {
          if (mark[std::size_t(p)] == pass) continue;
          mark[std::size_t(p)] = pass;
          const float d2 = (tp.v[std::size_t(p)] - c).length2();
          if (d2 < r2) f(p, std::sqrt(d2));
        }
    }
  }

  // ---- what a stroke is kept to (BrushFeel), worked out as it starts
  std::vector<int> part;                         // loose part of each point
  std::vector<char> partTaken;
  std::vector<std::uint16_t> groupsTaken;
  bool seeded = false;
  std::vector<V3> lastCentre;                    // ClayStrips: where each turn's last stamp was
  std::vector<std::uint8_t> hasLast;
  std::vector<std::uint32_t> reachMark;
  std::vector<float> reach;                      // distance along the surface from the last flood's start
  std::uint32_t reachPass = 0;

  void startStroke() {
    seeded = false;
    barriers.clear(), lastPull = {};
    contact.any = false;
    lastCentre.assign(turn.size(), {}), hasLast.assign(turn.size(), 0);
    groupsTaken.clear();
    part.clear();
    if (!brush.feel.byPart) return;
    part.assign(tp.v.size(), 0);
    std::iota(part.begin(), part.end(), 0);
    auto root = [&](int a) {
      while (part[std::size_t(a)] != a) a = part[std::size_t(a)] = part[std::size_t(part[std::size_t(a)])];
      return a;
    };
    for (std::size_t f = 0; f < tp.t.size(); ++f) {
      if (!tp.alive(int(f))) continue;
      const Tri& t = tp.t[f];
      for (int k = 1; k < 3; ++k) {
        const int a = root(t[0]), b = root(t[k]);
        if (a != b) part[std::size_t(a)] = b;
      }
    }
    for (std::size_t p = 0; p < part.size(); ++p) part[p] = root(int(p));
    partTaken.assign(part.size(), 0);
  }
  int nearestPoint(const V3& c, float r) {
    int best = -1;
    float d = 1e30f;
    eachPointNear(c, r, [&](int p, float dist) {
      if (dist < d) d = dist, best = p;
    });
    return best;
  }
  // The part and the group under the first stamp, mirrors included.
  void seed(const Dab& d, float r) {
    seeded = true;
    std::vector<int> each(turn.size(), -1);
    for (std::size_t ti = 0; ti < turn.size(); ++ti) {
      const V3 c = turn[ti].point(d.centre, sym.centre);
      const int p = nearestPoint(c, r);
      if (p < 0) continue;
      if (!part.empty()) partTaken[std::size_t(part[std::size_t(p)])] = 1;
      if (!brush.feel.byGroup) continue;
      int face = -1;
      float best = 1e30f;
      for (int f : tp.fan(p))
        if (const float dd = (centreOf(f) - c).length2(); dd < best && !hidden[std::size_t(f)]) best = dd, face = f;
      if (face >= 0) groupsTaken.push_back(tp.group[std::size_t(face)]), each[ti] = tp.group[std::size_t(face)];
    }
    if (!brush.wrap) return;
    for (std::size_t ti = 1; ti < turn.size(); ++ti) {  // a plain mirror whose two sides are different groups
      const float* m = turn[ti].m;
      if (each[0] < 0 || each[ti] < 0 || each[ti] == each[0] || std::abs(m[0]) + std::abs(m[4]) + std::abs(m[8]) < 2.999f || m[0] + m[4] + m[8] < 0.999f) continue;
      const int axis = m[0] < 0 ? 0 : m[4] < 0 ? 1 : 2;
      barriers.push_back({axis, sym.centre[axis]});
    }
    startContact();
  }
  // Distances along the surface from the point nearest c, as far as `limit`.
  void flood(const V3& c, float limit) {
    if (reach.size() < tp.v.size()) reach.resize(n.size()), reachMark.resize(n.size(), 0);
    ++reachPass;
    const int from = nearestPoint(c, limit);
    if (from < 0) return;
    std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> next;
    auto offer = [&](int p, float d) {
      if (d > limit || (reachMark[std::size_t(p)] == reachPass && reach[std::size_t(p)] <= d)) return;
      reachMark[std::size_t(p)] = reachPass, reach[std::size_t(p)] = d;
      next.push({d, p});
    };
    offer(from, (tp.v[std::size_t(from)] - c).length());
    std::vector<int> ring;
    while (!next.empty()) {
      const auto [d, p] = next.top();
      next.pop();
      if (d > reach[std::size_t(p)]) continue;
      tp.ring(p, ring);
      for (int q : ring) offer(q, d + (tp.v[std::size_t(q)] - tp.v[std::size_t(p)]).length());
    }
  }
  bool reached(int p) const { return reachMark[std::size_t(p)] == reachPass; }
  float allowed(int p) {
    const BrushFeel& feel = brush.feel;
    // A point made during the stroke came from faces the stroke already held, so it is let through.
    if (feel.byPart && std::size_t(p) < part.size() && !partTaken[std::size_t(part[std::size_t(p)])]) return 0;
    if (feel.byGroup)
      for (int f : tp.fan(p))
        if (std::find(groupsTaken.begin(), groupsTaken.end(), tp.group[std::size_t(f)]) == groupsTaken.end()) return 0;
    if (!feel.byRim) return 1;
    if (tp.onBorder(p)) return 0;
    std::vector<int> ring;
    tp.ring(p, ring);
    for (int q : ring)
      if (tp.onBorder(q)) return 0.5f;
    return 1;
  }

  float falloff(float x) const {  // x: distance over radius
    const float focal = std::clamp(brush.focalShift / 100, -1.0f, 1.0f);
    float core = brush.alpha ? 0.75f : 0.0f;
    if (focal < 0) core = core + (0.95f - core) * -focal;
    if (x >= 1) return 0;
    const float h = falloffAt(brush.feel.falloff, brush.feel.own, (x - core) / std::max(1 - core, 1e-3f));
    return focal > 0 ? std::pow(h, 1 + focal * 4) : h;
  }

  // ---- live detail
  void refine(const V3& c, float r, float L) {
    if (!(L > 0)) return;
    const float R = r * 1.05f, R2 = R * R;
    const float longest2 = L * L * 1.8225f, shortest2 = L * L * 0.2025f;
    std::vector<std::pair<float, std::uint64_t>> long_;
    std::size_t budget = 150000;
    auto facesNear = [&](auto&& fn) {
      for (std::size_t li = 0; li < leaves.size(); ++li) {
        if (leaves[li].faces.empty() || leaves[li].box.distance2(c) > R2) continue;
        for (int f : leaves[li].faces) {
          const Tri& t = tp.t[std::size_t(f)];
          if (brush.wrap && still(f)) continue;
          float u, v, w;
          if ((nearestOnTriangle(c, tp.v[std::size_t(t[0])], tp.v[std::size_t(t[1])], tp.v[std::size_t(t[2])], u, v, w) - c).length2() < R2) fn(t);
        }
      }
    };
    for (int round = 0; round < 8 && budget; ++round) {
      refit();
      long_.clear();
      facesNear([&](const Tri& t) {
        for (int k = 0; k < 3; ++k) {
          const int a = t[k], b = t[(k + 1) % 3];
          const float d2 = (tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2();
          if (d2 > longest2) long_.push_back({d2, edgeKey(a, b)});
        }
      });
      if (long_.empty()) break;
      std::sort(long_.begin(), long_.end(), std::greater<>());
      long_.erase(std::unique(long_.begin(), long_.end()), long_.end());
      std::size_t did = 0;
      for (auto& [d2, key] : long_) {
        if (!budget) break;
        const int a = int(key >> 32), b = int(key & 0xffffffffu);
        if ((tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2() <= longest2) continue;
        // The new point stands a little out on curved ground, so that the form stays round.
        V3 mid = (tp.v[std::size_t(a)] + tp.v[std::size_t(b)]) * 0.5f;
        const V3 na = n[std::size_t(a)], nb = n[std::size_t(b)], e = tp.v[std::size_t(b)] - tp.v[std::size_t(a)];
        if (na.dot(nb) > 0.5f && !brush.wrap) mid += (na + nb).normalized() * ((nb - na).dot(e) * 0.125f);
        const int p = tp.split(a, b, mid);
        if (p >= 0) {
          ++did, --budget;
          n[std::size_t(p)] = (na + nb).normalized();
        }
      }
      if (!did) break;
    }
    refit();
    std::vector<std::uint64_t> short_;
    facesNear([&](const Tri& t) {
      for (int k = 0; k < 3; ++k) {
        const int a = t[k], b = t[(k + 1) % 3];
        if ((tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2() < shortest2) short_.push_back(edgeKey(a, b));
      }
    });
    std::sort(short_.begin(), short_.end());
    short_.erase(std::unique(short_.begin(), short_.end()), short_.end());
    for (std::uint64_t key : short_) {
      const int a = int(key >> 32), b = int(key & 0xffffffffu);
      int on[2];
      if (!tp.fan(a).size() || !tp.fan(b).size() || !tp.facesOn(a, b, on)) continue;
      if ((tp.v[std::size_t(a)] - tp.v[std::size_t(b)]).length2() >= shortest2) continue;
      if (tp.mask[std::size_t(a)] > 0.5f || tp.mask[std::size_t(b)] > 0.5f) continue;
      if (tp.onBorder(a) || tp.onBorder(b)) continue;
      if (brush.wrap && (allowed(a) == 0 || allowed(b) == 0 || (contact.any && besideStill(tp.v[std::size_t(a)], L)))) continue;
      const V3 to = (tp.v[std::size_t(a)] + tp.v[std::size_t(b)]) * 0.5f;
      if (tp.mayCollapse(a, b, to, longest2)) {
        tp.collapse(a, b, to);
        moved.push_back(a);
      }
    }
    // Points that lost all their faces are left out of what follows.
    std::erase_if(moved, [&](int p) { return !tp.fan(p).size(); });
    renormal(moved);
    moved.clear();
  }

  // ---- brushes
  struct Sample {
    int p;
    float w;
  };
  float held(int p) {  // 0..1: how much of the brush this point takes, its own falloff left out
    float h = brush.brush == Brush::Mask ? 1.0f : 1 - tp.mask[std::size_t(p)];
    if (brush.feel.byPart || brush.feel.byGroup || brush.feel.byRim) h *= allowed(p);
    return h;
  }
  std::vector<Sample> samples;

  void add(int p, const V3& d, float w) {
    if (accMark[std::size_t(p)] != accPass) {
      accMark[std::size_t(p)] = accPass;
      acc[std::size_t(p)] = {}, wsum[std::size_t(p)] = 0, wmax[std::size_t(p)] = 0;
      accList.push_back(p);
    }
    acc[std::size_t(p)] += d;
    wsum[std::size_t(p)] += w, wmax[std::size_t(p)] = std::max(wmax[std::size_t(p)], w);
  }

  struct Frame {
    V3 c, N, P, tx, ty;
    float r;
  };
  // Weights of the points under one stamp, and the plane and normal they make.
  Frame sample(const Dab& d, const Turn& T, float r, float wide = 1) {
    Frame f;
    f.r = r;
    f.c = T.point(d.centre, sym.centre);
    const V3 view = T.dir(d.view).normalized();
    samples.clear();
    V3 N, P;
    float total = 0;
    const bool topo = brush.brush == Brush::MoveTopological, along = topo || brush.feel.byReach;
    if (along) flood(f.c, r * wide * (topo ? 1.0f : 1.4f));
    eachPointNear(f.c, r * wide, [&](int p, float dist) {
      if (along && !reached(p)) return;
      if (topo) dist = reach[std::size_t(p)];
      const V3 np = n[std::size_t(p)];
      const float facing = np.dot(view);
      if (brush.frontOnly && facing < -0.25f) return;
      float w = falloff(dist / r);
      if (brush.feel.byPart || brush.feel.byGroup || brush.feel.byRim) w *= allowed(p);
      samples.push_back({p, w});
      if (facing > -0.25f) N += np * w, P += tp.v[std::size_t(p)] * w, total += w;
    });
    f.N = N.length2() > 1e-12f ? N.normalized() : view;
    f.P = total > 0 ? P / total : f.c;
    V3 up = T.dir(d.up);
    V3 ty = up - f.N * up.dot(f.N);
    if (ty.length2() < 1e-8f) ty = std::abs(f.N.z) < 0.9f ? V3{0, 0, 1} - f.N * f.N.z : V3{0, 1, 0} - f.N * f.N.y;
    ty = ty.normalized();
    V3 tx = ty.cross(f.N);
    if (T.mirrored) tx = -tx;
    const float a = d.angle * (T.mirrored ? 1.0f : 1.0f), ca = std::cos(a), sa = std::sin(a);
    f.tx = tx * ca + ty * sa, f.ty = ty * ca - tx * sa;
    // The alpha shapes the weights; held points stay.
    for (auto& s : samples) {
      if (brush.alpha) {
        const V3 q = tp.v[std::size_t(s.p)] - f.c;
        s.w *= brush.alpha->sample(q.dot(f.tx) / r, q.dot(f.ty) / r);
      }
      if (brush.brush != Brush::Mask) s.w *= 1 - tp.mask[std::size_t(s.p)];
    }
    return f;
  }

  std::vector<char> onLine;                      // scratch for smoothStamp
  void smoothStamp(const Dab& d, float r, float I) {
    const int passes = 1 + int(I * 3);
    std::vector<V3> to;
    std::vector<int> ring;
    for (int round = 0; round < passes; ++round)
      for (const Turn& T : turn) {
        sample(d, T, r);
        to.resize(samples.size());
        const float k = std::min(1.0f, I * 2) * 0.8f;
        for (std::size_t i = 0; i < samples.size(); ++i) {
          const int p = samples[i].p;
          tp.ring(p, ring);
          int on[2];
          bool border = false;
          V3 s;
          int count = 0;
          // On an open or creased line a point is evened out along the line only; where creases meet it stays.
          int creased = 0;
          std::vector<char>& line = onLine;
          line.assign(ring.size(), 0);
          for (std::size_t j = 0; j < ring.size(); ++j) {
            const bool fold = tp.creasedEdge(p, ring[j]);
            if (tp.facesOn(p, ring[j], on) == 1 || fold) border = true, line[j] = 1, creased += fold;
          }
          if (!(creased && std::count(line.begin(), line.end(), 1) > 2))
            for (std::size_t j = 0; j < ring.size(); ++j)
              if (!border || line[j]) s += tp.v[std::size_t(ring[j])], ++count;
          V3 m = count ? (s / float(count) - tp.v[std::size_t(p)]) * (samples[i].w * k) : V3{};
          if (brush.brush == Brush::Relax) m -= n[std::size_t(p)] * m.dot(n[std::size_t(p)]);
          to[i] = tp.v[std::size_t(p)] + m;
        }
        moved.clear(), was.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
          const int p = samples[i].p;
          if (to[i] == tp.v[std::size_t(p)]) continue;
          saveVert(p);
          if (brush.wrap) was.push_back(tp.v[std::size_t(p)]);
          tp.v[std::size_t(p)] = to[i];
          moved.push_back(p);
        }
        if (brush.wrap) keepClear();
        renormal(moved);
        moved.clear();
        refit();
      }
  }

  void maskStamp(const Dab& d, float r, float I) {
    for (const Turn& T : turn) {
      sample(d, T, r);
      for (auto& s : samples) {
        const float was = tp.mask[std::size_t(s.p)];
        const float now = std::clamp(was + (brush.subtract ? -1.0f : 1.0f) * s.w * std::min(1.0f, I * 2), 0.0f, 1.0f);
        if (now == was) continue;
        saveVert(s.p);
        tp.mask[std::size_t(s.p)] = now;
        for (int f : tp.fan(s.p)) touch(faceLeaf[std::size_t(f)]);
      }
    }
  }

  // Paints the faces whose middle is under the brush.
  int strokeGroup = 0;
  void groupStamp(const Dab& d, float r) {
    const auto to = std::uint16_t(brush.subtract ? 0 : strokeGroup);
    for (const Turn& T : turn) {
      const V3 c = T.point(d.centre, sym.centre), view = T.dir(d.view);
      for (auto& l : leaves) {
        if (l.faces.empty() || l.box.distance2(c) > r * r) continue;
        for (int f : l.faces) {
          if (tp.group[std::size_t(f)] == to || (centreOf(f) - c).length2() >= r * r) continue;
          if (brush.frontOnly && tp.normal(f).dot(view) < 0) continue;
          face(f);
          tp.group[std::size_t(f)] = to;
        }
      }
    }
  }
  int nextGroup() const {
    std::uint16_t top = 0;
    for (std::size_t f = 0; f < tp.t.size(); ++f)
      if (tp.alive(int(f))) top = std::max(top, tp.group[f]);
    if (!groupNames.empty()) top = std::max(top, std::uint16_t(std::clamp(groupNames.rbegin()->first, 0, 65535)));
    return std::min(int(top) + 1, 65535);
  }

  // Move and its kind: what is grabbed at the first stamp follows the pull until the stroke ends.
  V3 twistAxis, twistCentre, twistRight;
  float twistRadius = 1;
  // ElasticMove: the regularised Kelvinlet of de Goes and James (2017), as a matrix that takes the pull at
  // the middle to the pull at r away. 1 at the middle; cut to nothing at three radii.
  static void kelvinlet(const V3& r, float eps, float radius, float out[9]) {
    const float nu = 0.4f, b = 1 / (4 * (1 - nu));
    const float re = std::sqrt(r.length2() + eps * eps), re3 = re * re * re;
    const float fade = 1 - smooth01((r.length() / radius - 1.5f) / 1.5f);
    const float scale = eps / (1.5f - b) * fade;
    const float diag = (1 - b) / re + eps * eps / (2 * re3);
    const float v[3] = {r.x, r.y, r.z};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) out[i * 3 + j] = scale * ((i == j ? diag : 0) + b / re3 * v[i] * v[j]);
  }
  void grab(const Dab& d, float r) {
    const bool elastic = brush.brush == Brush::ElasticMove;
    struct Held {
      int p;
      float w, mask;
      int turn;
    };
    std::vector<Held> hits;
    for (std::size_t t = 0; t < turn.size(); ++t) {
      const Frame f = sample(d, turn[t], r);
      if (t == 0) {
        twistAxis = f.N, twistCentre = f.c, twistRadius = r;
        twistRight = V3{d.up}.cross(d.view).normalized();
      }
      if (elastic) {  // its own reach and shape; only the masks are taken from the brush
        eachPointNear(f.c, r * 3, [&](int p, float) {
          if (brush.frontOnly && n[std::size_t(p)].dot(turn[t].dir(d.view).normalized()) < -0.25f) return;
          if (const float h = held(p); h > 0) hits.push_back({p, 1, h, int(t)});
        });
      } else {
        for (auto& s : samples)
          if (s.w > 1e-4f) hits.push_back({s.p, s.w, 1, int(t)});
      }
    }
    std::sort(hits.begin(), hits.end(), [](const Held& a, const Held& b) { return a.p != b.p ? a.p < b.p : a.turn < b.turn; });
    grabbed.clear();
    const float eps = r * 0.7f;
    for (std::size_t i = 0; i < hits.size();) {
      std::size_t j = i;
      float sum = 0, top = 0, mask = 0;
      Grab g{hits[i].p, tp.v[std::size_t(hits[i].p)], {}, 0};
      for (; j < hits.size() && hits[j].p == hits[i].p; ++j) {
        const Turn& T = turn[std::size_t(hits[j].turn)];
        float w = hits[j].w, m[9];
        if (elastic) {
          float k[9];
          kelvinlet(g.origin - T.point(d.centre, sym.centre), eps, r, k);
          w = std::max((k[0] + k[4] + k[8]) / 3, 0.0f);
          for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) m[a * 3 + b] = k[a * 3] * T.m[b] + k[a * 3 + 1] * T.m[3 + b] + k[a * 3 + 2] * T.m[6 + b];
          for (int a = 0; a < 9; ++a) g.a[a] += w * m[a];
        } else {
          for (int a = 0; a < 9; ++a) g.a[a] += w * T.m[a];
        }
        sum += w, top = std::max(top, w), mask = std::max(mask, hits[j].mask);
        g.w += w * w * (T.mirrored ? -1.0f : 1.0f);
      }
      i = j;
      if (!(sum > 0)) continue;
      // Where mirrored pulls meet they count as one, not two. The elastic matrices hold their size already.
      for (float& x : g.a) x *= (elastic ? mask : top) / sum;
      g.w /= sum;
      grabbed.push_back(g);
    }
    grabbing = true;
  }
  void pull(const V3& drag) {
    const bool twist = brush.brush == Brush::Twist;
    const float turnBy = twist ? drag.dot(twistRight) / twistRadius * 1.5f * (brush.subtract ? -1.0f : 1.0f) : 0;
    pulledBy = (drag - lastPull).length(), lastPull = drag;
    moved.clear(), was.clear();
    for (const Grab& g : grabbed) {
      if (std::size_t(g.i) >= tp.v.size() || !tp.fan(g.i).size()) continue;
      V3 to;
      if (twist) {  // each mirrored copy turns about its own axis
        const Turn* T = &turn[0];
        float near = 1e30f;
        for (const Turn& t : turn)
          if (const float dd = (g.origin - t.point(twistCentre, sym.centre)).length2(); dd < near) near = dd, T = &t;
        const V3 c = T->point(twistCentre, sym.centre), axis = T->dir(twistAxis).normalized(), v = g.origin - c;
        const float a = turnBy * std::abs(g.w) * (T->mirrored ? -1.0f : 1.0f), ca = std::cos(a), sa = std::sin(a);
        to = c + v * ca + axis.cross(v) * sa + axis * (axis.dot(v) * (1 - ca));
      } else {
        to = g.origin + V3{g.a[0] * drag.x + g.a[1] * drag.y + g.a[2] * drag.z, g.a[3] * drag.x + g.a[4] * drag.y + g.a[5] * drag.z,
                           g.a[6] * drag.x + g.a[7] * drag.y + g.a[8] * drag.z};
      }
      saveVert(g.i);
      if (brush.wrap) was.push_back(tp.v[std::size_t(g.i)]);
      tp.v[std::size_t(g.i)] = to;
      moved.push_back(g.i);
    }
    if (brush.wrap) keepClear();
    renormal(moved);
    moved.clear();
    refit();
  }

  void stamp(const Dab& d) {
    const float r = brush.radius * std::max(d.radiusScale, 0.02f);
    const float I = std::clamp(brush.intensity * d.strength, 0.0f, 1.0f);
    if (!(r > 0)) return;
    const Brush b = brush.brush;
    if ((brush.feel.byPart || brush.feel.byGroup) && !seeded) seed(d, r);
    if (grabs(b)) {
      if (!grabbing) grab(d, r);
      pull(d.drag * I);
      return;
    }
    if (b == Brush::Mask) return maskStamp(d, r, I);
    if (b == Brush::PaintGroup) return groupStamp(d, r);
    if (detail.on) {
      moved.clear();
      for (const Turn& T : turn) refine(T.point(d.centre, sym.centre), r, detail.edge);
    }
    if (b == Brush::Smooth || b == Brush::Relax) return smoothStamp(d, r, I);
    const bool limited = !brush.feel.accumulate && b != Brush::Layer;
    if (b == Brush::Layer || limited) needLayer();
    ++accPass;
    accList.clear();
    const float sign = brush.subtract ? -1.0f : 1.0f;
    for (std::size_t ti = 0; ti < turn.size(); ++ti) {
      const Turn& T = turn[ti];
      Frame f = sample(d, T, r, b == Brush::ClayStrips ? 1.42f : 1.0f);
      const V3 N = f.N;
      const V3 step = T.dir(d.drag);
      f.P += N * (r * brush.feel.planeOffset);
      if (b == Brush::ClayStrips) {  // a square, lined up with the way the stroke is going
        V3 way = hasLast[ti] ? f.c - lastCentre[ti] : V3{};
        way -= N * way.dot(N);
        if (way.length2() > r * r * 1e-4f) f.ty = way.normalized(), f.tx = f.ty.cross(N);
        lastCentre[ti] = f.c, hasLast[ti] = 1;
        for (auto& sm : samples) {
          const V3 q = tp.v[std::size_t(sm.p)] - f.c;
          const float side = std::max(std::abs(q.dot(f.tx)), std::abs(q.dot(f.ty))) / r;
          sm.w = falloff(std::max(0.0f, side - 0.6f) / 0.4f) * held(sm.p);
        }
      }
      for (const auto& s : samples) {
        const int p = s.p;
        const float w = s.w;
        if (w <= 0) continue;
        const V3 q = tp.v[std::size_t(p)];
        V3 in = f.c - q;
        in -= N * in.dot(N);
        V3 m;
        switch (b) {
          case Brush::Standard: m = N * (sign * I * r * 0.16f * w); break;
          case Brush::Clay: {
            const float h = (q - (f.P + N * (sign * r * 0.25f * I))).dot(N) * sign;
            if (h < 0) m = N * (sign * -h * w * std::min(1.0f, I * 2) * 0.7f);
            break;
          }
          case Brush::ClayBuildup: {
            const float h = (q - (f.P + N * (sign * r * (0.1f + 0.4f * I)))).dot(N) * sign;
            if (h < 0) m = N * (sign * std::min(-h, r * 0.4f) * smooth01(w * 1.6f) * std::min(1.0f, I * 1.5f) * 0.6f);
            break;
          }
          case Brush::Inflate: m = n[std::size_t(p)] * (sign * I * r * 0.12f * w); break;
          case Brush::Pinch: m = in * (sign * w * I * 0.4f); break;
          case Brush::Crease: m = in * (w * I * 0.3f) - N * (sign * w * w * I * r * 0.1f); break;
          case Brush::DamStandard: m = in * (w * I * 0.35f) - N * (sign * w * w * w * I * r * 0.22f); break;
          case Brush::Flatten: m = N * (-(q - f.P).dot(N) * w * std::min(1.0f, I * 1.5f)); break;
          case Brush::HPolish: {
            const float h = (q - f.P).dot(N);
            if (h * sign > 0) m = N * (-h * w * std::min(1.0f, I * 2));
            break;
          }
          case Brush::TrimDynamic: {
            const float h = (q - (f.P - N * (sign * r * 0.2f * I))).dot(N);
            if (h * sign > 0) m = N * (-h * w * std::min(1.0f, I * 2));
            break;
          }
          case Brush::Layer: {
            if (layerStamp[std::size_t(p)] != stroke)
              layerStamp[std::size_t(p)] = stroke, layerHeight[std::size_t(p)] = 0, layerOrigin[std::size_t(p)] = q, layerNormal[std::size_t(p)] = n[std::size_t(p)];
            float& h = layerHeight[std::size_t(p)];
            h = std::max(h, smooth01(w * 1.5f) * I);  // a pen let go of does not take it down again
            m = layerOrigin[std::size_t(p)] + layerNormal[std::size_t(p)] * (sign * brush.radius * 0.4f * h) - q;
            break;
          }
          case Brush::Nudge: m = (step - N * step.dot(N)) * (w * std::min(1.0f, I * 2)); break;
          case Brush::SnakeHook: m = step * w; break;
          case Brush::ClayStrips: {
            const float h = (q - (f.P + N * (sign * r * (0.08f + 0.2f * I)))).dot(N) * sign;
            if (h < 0) m = N * (sign * std::min(-h, r * 0.4f) * w * std::min(1.0f, I * 1.5f) * 0.7f);
            break;
          }
          case Brush::Scrape:
          case Brush::Fill: {
            // Scrape takes off what stands above the plane, Fill raises what lies below; Alt changes over.
            const float side = (b == Brush::Fill ? -1.0f : 1.0f) * sign;
            const float h = (q - f.P).dot(N);
            if (h * side > 0) m = N * (-h * smooth01(w * 1.6f) * std::min(1.0f, I * 1.5f));
            break;
          }
          case Brush::ScrapePlanes: {
            // Two planes tipped 30 degrees either side of the line along the stroke (Alt: the other way).
            const float u = (q - f.c).dot(f.tx);
            const V3 nn = (N + f.tx * (sign * (u < 0 ? -0.577f : 0.577f))).normalized();
            const float h = (q - (f.P + N * (r * 0.1f))).dot(nn);
            if (h > 0) m = nn * (-h * smooth01(w * 1.6f) * std::min(1.0f, I));
            break;
          }
          case Brush::Blob: {
            const V3 out = (q - (f.c - N * (r * 0.6f))).normalized();
            m = out * (sign * I * r * 0.14f * w);
            break;
          }
          case Brush::Magnify: m = in * (-sign * w * I * 0.4f); break;
          case Brush::Morph:
            if (kept.morph && std::size_t(p) < kept.morph->size()) m = ((*kept.morph)[std::size_t(p)] - q) * (w * std::min(1.0f, I * 2));
            break;
          default: break;
        }
        if (m.x != 0 || m.y != 0 || m.z != 0) add(p, m, w);
      }
    }
    moved.clear(), was.clear();
    for (int p : accList) {
      // Where stamps of a mirror meet they count as one, not two.
      const float k = wsum[std::size_t(p)] > 0 ? wmax[std::size_t(p)] / wsum[std::size_t(p)] : 0;
      saveVert(p);
      if (brush.wrap) was.push_back(tp.v[std::size_t(p)]);
      const V3 by = acc[std::size_t(p)] * k;
      if (limited) {
        // Held within the longest single stamp of this stroke, measured from where the point began it.
        if (layerStamp[std::size_t(p)] != stroke)
          layerStamp[std::size_t(p)] = stroke, layerHeight[std::size_t(p)] = 0, layerOrigin[std::size_t(p)] = tp.v[std::size_t(p)];
        float& far = layerHeight[std::size_t(p)];
        far = std::max(far, by.length());
        V3 from = tp.v[std::size_t(p)] + by - layerOrigin[std::size_t(p)];
        if (from.length() > far) from = from.normalized() * far;
        tp.v[std::size_t(p)] = layerOrigin[std::size_t(p)] + from;
      } else {
        tp.v[std::size_t(p)] += by;
      }
      moved.push_back(p);
    }
    if (brush.wrap) keepClear();
    renormal(moved);
    moved.clear();
    refit();
  }

  // ---- undo
  void trim() {
    std::size_t total = 0;
    for (auto& s : undo) total += s.bytes();
    while (undo.size() > 1 && total > kUndoBytes) {
      total -= undo.front().bytes();
      if (undo.front().topology) ++lostTopology;
      undo.pop_front(), ++letGo;
    }
  }
  int lostTopology = 0;
  std::unique_ptr<Raw> raw() const {
    return std::make_unique<Raw>(Raw{tp.v, tp.mask, tp.t, tp.mate, tp.group, tp.crease});
  }
  void load(Raw&& r) {
    ++joins;
    tp.v = std::move(r.v), tp.mask = std::move(r.mask), tp.t = std::move(r.t), tp.mate = std::move(r.mate);
    tp.group = std::move(r.group), tp.crease = std::move(r.crease);
    tp.rebuildFans();
    shrink();
    grow();
    std::fill(hidden.begin(), hidden.end(), std::uint8_t(0));
    buildLeaves();
    allNormals();
  }
  // After a much smaller mesh took the place of a large one, the lists let the memory go.
  void shrink() {
    if (n.size() > tp.v.size() * 2 + 100000) {
      auto drop = [](auto& list) { std::remove_reference_t<decltype(list)>().swap(list); };
      drop(n), drop(savedV), drop(mark), drop(accMark), drop(acc), drop(wsum), drop(wmax), drop(pieceMark), drop(pieceIndex);
      drop(layerStamp), drop(layerHeight), drop(layerOrigin), drop(layerNormal);
      drop(faceLeaf), drop(faceSlot), drop(savedF), drop(hidden);
    }
  }

  // ---- levels
  bool gaps() const { return tp.faces() != tp.t.size(); }
  // The mesh out of the session's hands and back; its lists stay as long as they were.
  TriMesh take() {
    TriMesh m;
    auto used = [](auto& list) { return std::any_of(list.begin(), list.end(), [](auto x) { return x != 0; }); };
    m.v = std::move(tp.v), m.t = std::move(tp.t);
    if (used(tp.mask)) m.mask = std::move(tp.mask);
    if (std::any_of(tp.mate.begin(), tp.mate.end(), [](int x) { return x >= 0; })) m.mate = std::move(tp.mate);
    if (used(tp.group)) m.group = std::move(tp.group);
    if (used(tp.crease)) m.crease = std::move(tp.crease);
    return m;
  }
  void give(TriMesh&& m) {
    Raw r{std::move(m.v), std::move(m.mask), std::move(m.t), std::move(m.mate), std::move(m.group), std::move(m.crease)};
    r.mask.resize(r.v.size(), 0), r.mate.resize(r.t.size(), -1), r.group.resize(r.t.size(), 0), r.crease.resize(r.t.size(), 0);
    load(std::move(r));
  }
  // Notes in `s` what each way uses up, and puts back what the other way did.
  void go(int level, Step& s) {
    std::vector<std::uint8_t> h = hiddenNow();
    TriMesh m = take();
    while (levels.level() < level) {
      if (!h.empty()) h = finer(h);
      s.usedUp.push_back(levels.up(m));
      if (s.usedDown.empty()) continue;
      if (!s.usedDown.back().v.empty()) levels.below.back() = std::move(s.usedDown.back());
      s.usedDown.pop_back();
    }
    while (levels.level() > level) {
      if (!h.empty()) h = coarser(h);
      s.usedDown.push_back(levels.down(m));
      if (s.usedUp.empty()) continue;
      if (!s.usedUp.back().v.empty()) levels.above.back() = std::move(s.usedUp.back());
      s.usedUp.pop_back();
    }
    give(std::move(m));
    if (!h.empty()) setHidden(h);
  }
  // A face's four children are hidden as it was; a face is hidden when all four of them were.
  static std::vector<std::uint8_t> finer(const std::vector<std::uint8_t>& h) {
    std::vector<std::uint8_t> out(h.size() * 4);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = h[i / 4];
    return out;
  }
  static std::vector<std::uint8_t> coarser(const std::vector<std::uint8_t>& h) {
    std::vector<std::uint8_t> out(h.size() / 4);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = h[i * 4] && h[i * 4 + 1] && h[i * 4 + 2] && h[i * 4 + 3];
    return out;
  }
  void done(Step&& s) {
    s.topology = true;
    tie(s);
    ++topologySteps, ++edits, ++made;
    undo.push_back(std::move(s));
    redo.clear();
    trim();
  }
  void swapWith(Step& s) {
    if (s.kept) std::swap(*s.kept, kept);
    if (s.names) std::swap(*s.names, groupNames);
    if (s.kind == Step::Whole || s.kind == Step::Go || s.kind == Step::Divide) {
      std::vector<std::uint8_t> now = hiddenNow();
      if (s.kind == Step::Whole) {
        auto mesh = raw();
        load(std::move(*s.whole));
        s.whole = std::move(mesh);
        std::swap(levels, s.levels);
      } else if (s.kind == Step::Go) {
        const int from = levels.level();
        go(s.level, s);
        s.level = from;
      } else {
        TriMesh m = take();
        if (s.level) levels.divide(m, s.smooth);
        else levels.down(m), levels.above.pop_back();
        s.level = !s.level;
        give(std::move(m));
      }
      setHidden(s.hidden);
      s.hidden = std::move(now);
      return;
    }
    if (s.kind == Step::Hide) {
      std::vector<std::uint8_t> now = hiddenNow();
      setHidden(s.hidden);
      s.hidden = std::move(now);
      return;
    }
    if (s.kind == Step::Cut) {
      std::swap(levels, s.levels);
      return;
    }
    // Points a Sculptris stroke added go when it is undone, so that levels see a mesh without gaps.
    const std::size_t longPoints = tp.v.size(), longSlots = tp.t.size();
    if (s.points > longPoints || s.slots > longSlots) {
      tp.room(s.points, s.slots), grow();
      for (std::size_t i = 0; i < s.tail.size() && longPoints + i < tp.v.size(); ++i)
        tp.v[longPoints + i] = s.tail[i].first, tp.mask[longPoints + i] = s.tail[i].second;
      s.tail.clear();
    }
    std::vector<int> points;
    for (auto& v : s.verts) {
      std::swap(tp.v[std::size_t(v.i)], v.p);
      std::swap(tp.mask[std::size_t(v.i)], v.mask);
      points.push_back(v.i);
      for (int f : tp.fan(v.i)) touch(faceLeaf[std::size_t(f)]);
    }
    for (auto& f : s.faces) {
      const FaceSave now{f.f, tp.t[std::size_t(f.f)], tp.mate[std::size_t(f.f)], faceLeaf[std::size_t(f.f)], tp.group[std::size_t(f.f)], tp.crease[std::size_t(f.f)],
                         hidden[std::size_t(f.f)]};
      if (now.t == f.t && now.mate == f.mate && now.hidden == f.hidden) {  // only its group or creases
        tp.group[std::size_t(f.f)] = f.group, tp.crease[std::size_t(f.f)] = f.crease;
        touch(faceLeaf[std::size_t(f.f)]);
        f = now;
        continue;
      }
      for (int p : now.t)
        if (p >= 0) points.push_back(p);
      removeFromLeaf(f.f);
      tp.put(f.f, f.t, f.mate, f.group, f.crease);
      ++joins;
      grow();
      hidden[std::size_t(f.f)] = f.hidden;
      if (f.t[0] >= 0) addToLeaf(f.f, f.leaf >= 0 ? f.leaf : std::max(now.leaf, 0));
      for (int p : f.t)
        if (p >= 0) points.push_back(p);
      f = now;
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (s.points) {
      std::vector<std::pair<V3, float>> end;
      for (std::size_t p = s.points; p < tp.v.size(); ++p) end.emplace_back(tp.v[p], tp.mask[p]);
      tp.cut(s.points, s.slots);
      if (tp.v.size() < longPoints) s.tail.assign(end.begin() + std::ptrdiff_t(tp.v.size() - s.points), end.end());
      s.points = longPoints, s.slots = longSlots;
    }
    std::erase_if(points, [&](int p) { return std::size_t(p) >= tp.v.size() || !tp.fan(p).size(); });
    renormal(points);
    refit();
  }

  // Undo steps made whole: `edit` records what `change` saves, `keep` takes a step ready made.
  void begin() {
    step = {};
    step.points = tp.v.size(), step.slots = tp.t.size();
  }
  template <class F>
  void edit(F&& change) {
    stroking = true, ++stroke, begin();
    change();
    stroking = false;
    splitBigLeaves();
    if (step.verts.empty() && step.faces.empty()) return;
    keep(std::move(step));
    step = {};
  }
  void keep(Step&& s) {
    tie(s);
    undo.push_back(std::move(s));
    redo.clear();
    ++edits, ++made;
    trim();
  }

  // ---- select.cpp
  template <class F>
  bool hideWhere(F&& hide);
  template <class F>
  void remask(F&& value);
  std::vector<float> hollowness(float& strong, bool hollowsOnly) const;
  void regroup(const std::vector<int>& faces, const std::vector<std::uint16_t>& to);
  std::vector<int> shownFaces() const;
  template <class F>
  int groupAreas(F&& joined);
  template <class F>
  std::size_t recrease(F&& want);
};

}  // namespace ak::sculpt
