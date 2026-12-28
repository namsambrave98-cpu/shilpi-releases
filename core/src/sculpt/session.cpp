// The brush session (session.hpp).
#include <akriti/sculpt/session.hpp>

#include "levels.hpp"
#include "topo.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <numeric>

namespace ak::sculpt {

const char* brushName(Brush b) {
  static const char* n[] = {"Standard", "Clay", "ClayBuildup", "Move", "SnakeHook", "Inflate", "Pinch", "Crease",
                            "DamStandard", "Flatten", "hPolish", "TrimDynamic", "Layer", "Nudge", "Smooth", "Mask"};
  return n[std::size_t(b)];
}
const char* brushHelp(Brush b) {
  static const char* n[] = {"Raises the surface along its normal. Alt presses it in.",
                            "Fills up to a plane just above the surface, like pressing clay on.",
                            "Builds up clay fast, stroke over stroke.",
                            "Grabs and pulls what is under the brush.",
                            "Pulls long shapes out; use with Sculptris Pro.",
                            "Swells every point along its own normal.",
                            "Gathers the surface towards the middle of the brush.",
                            "Cuts a sharp fold. Alt raises a ridge.",
                            "A fine, deep cut for folds and seams. Alt for a sharp edge.",
                            "Levels the surface to its average plane.",
                            "Shaves the high places flat, leaving the low ones.",
                            "Trims flat planes into the form.",
                            "Raises by one even height however often the stroke crosses.",
                            "Pushes the surface along in the direction of the stroke.",
                            "Evens out the surface (Shift with any brush).",
                            "Paints what must not move (Ctrl with any brush). Alt takes it off."};
  return n[std::size_t(b)];
}

namespace {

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
  std::uint8_t crease = 0;
};
struct Raw {
  std::vector<V3> v;
  std::vector<float> mask;
  std::vector<Tri> t;
  std::vector<int> mate;
  std::vector<std::uint16_t> group;
  std::vector<std::uint8_t> crease;
};
struct Step {
  // Edit: points and faces put back one by one. Whole: another mesh. Go: to another level. Divide: a new
  // level. Cut: levels below or above taken away.
  enum Kind { Edit, Whole, Go, Divide, Cut } kind = Edit;
  std::vector<VertSave> verts;
  std::vector<FaceSave> faces;
  std::unique_ptr<Raw> whole;
  bool topology = false;
  Levels levels;                                 // Whole and Cut: those to put back
  int level = 0;                                 // Go: where to
  bool smooth = true;                            // Divide
  std::vector<Levels::Above> usedUp;             // Go: what the way there used, last step last
  std::vector<Levels::Below> usedDown;
  std::size_t bytes() const {
    std::size_t n = sizeof(Step) + verts.size() * sizeof(VertSave) + faces.size() * sizeof(FaceSave);
    if (whole) n += whole->v.size() * 16 + whole->t.size() * 19;
    n += levels.bytes();
    for (auto& a : usedUp) n += a.bytes();
    for (auto& b : usedDown) n += (b.v.size() + b.arrive.size()) * sizeof(V3);
    return n;
  }
};

struct Leaf {
  std::vector<int> faces;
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

std::vector<Turn> turns(const Symmetry& s) {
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

float smooth01(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

struct Grab {
  int i;
  V3 origin;
  float a[9];  // how this point follows the pull, mirrors included
};

}  // namespace

struct Session::Impl : Topo::Hooks {
  Topo tp;
  std::vector<V3> n;                             // point normals
  std::vector<Leaf> leaves;
  std::vector<int> faceLeaf, faceSlot;
  std::uint64_t versions = 1, layout = 1;
  std::deque<Step> undo, redo;
  Levels levels;
  int topologySteps = 0;
  std::size_t edits = 0;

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
      faceLeaf.resize(room, -1), faceSlot.resize(room, -1), savedF.resize(room, 0);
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
    faceSlot[std::size_t(f)] = int(leaves[std::size_t(leaf)].faces.size());
    leaves[std::size_t(leaf)].faces.push_back(f);
    touch(leaf);
  }
  void removeFromLeaf(int f) {
    const int leaf = faceLeaf[std::size_t(f)];
    if (leaf < 0) return;
    auto& l = leaves[std::size_t(leaf)].faces;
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
    cut(itemsOf(faces), -1);
    ++layout;
    refit();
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
      step.faces.push_back({f, tp.t[std::size_t(f)], tp.mate[std::size_t(f)], faceLeaf[std::size_t(f)], tp.group[std::size_t(f)], tp.crease[std::size_t(f)]});
    }
    touch(faceLeaf[std::size_t(f)]);
  }
  void born(int f, int from) override {
    grow();
    step.topology = true;
    if (stroking && savedF[std::size_t(f)] != stroke) {  // a slot that did not exist before
      savedF[std::size_t(f)] = stroke;
      step.faces.push_back({f, {-1, -1, -1}, -1, -1});
    }
    if (faceLeaf[std::size_t(f)] < 0) addToLeaf(f, std::max(faceLeaf[std::size_t(from)], 0));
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
    step.topology = true;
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

  float falloff(float x) const {  // x: distance over radius
    const float focal = std::clamp(brush.focalShift / 100, -1.0f, 1.0f);
    float core = brush.alpha ? 0.75f : 0.0f;
    if (focal < 0) core = core + (0.95f - core) * -focal;
    const float t = smooth01((x - core) / std::max(1 - core, 1e-3f));
    return focal > 0 ? std::pow(1 - t, 1 + focal * 4) : 1 - t;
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
        if (na.dot(nb) > 0.5f) mid += (na + nb).normalized() * ((nb - na).dot(e) * 0.125f);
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
  Frame sample(const Dab& d, const Turn& T, float r) {
    Frame f;
    f.r = r;
    f.c = T.point(d.centre, sym.centre);
    const V3 view = T.dir(d.view).normalized();
    samples.clear();
    V3 N, P;
    float total = 0;
    eachPointNear(f.c, r, [&](int p, float dist) {
      const V3 np = n[std::size_t(p)];
      const float facing = np.dot(view);
      if (brush.frontOnly && facing < -0.25f) return;
      const float w = falloff(dist / r);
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
          for (int q : ring)
            if (tp.facesOn(p, q, on) == 1) border = true;
          for (int q : ring)
            if (!border || tp.facesOn(p, q, on) == 1) s += tp.v[std::size_t(q)], ++count;
          to[i] = count ? tp.v[std::size_t(p)] + (s / float(count) - tp.v[std::size_t(p)]) * (samples[i].w * k) : tp.v[std::size_t(p)];
        }
        moved.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
          const int p = samples[i].p;
          if (to[i] == tp.v[std::size_t(p)]) continue;
          saveVert(p);
          tp.v[std::size_t(p)] = to[i];
          moved.push_back(p);
        }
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

  // Move: what is grabbed at the first stamp follows the pull until the stroke ends.
  void grab(const Dab& d, float r) {
    ++accPass;
    accList.clear();
    std::vector<std::array<float, 9>> A;
    std::vector<int> slot(0);
    std::vector<std::pair<int, std::pair<float, int>>> hits;  // point, weight, turn
    for (std::size_t t = 0; t < turn.size(); ++t) {
      sample(d, turn[t], r);
      for (auto& s : samples)
        if (s.w > 1e-4f) hits.push_back({s.p, {s.w, int(t)}});
    }
    std::sort(hits.begin(), hits.end());
    grabbed.clear();
    for (std::size_t i = 0; i < hits.size();) {
      std::size_t j = i;
      float sum = 0, top = 0;
      Grab g{hits[i].first, tp.v[std::size_t(hits[i].first)], {}};
      for (; j < hits.size() && hits[j].first == hits[i].first; ++j) {
        const float w = hits[j].second.first;
        sum += w, top = std::max(top, w);
        for (int k = 0; k < 9; ++k) g.a[k] += w * turn[std::size_t(hits[j].second.second)].m[k];
      }
      for (float& x : g.a) x *= top / sum;
      grabbed.push_back(g);
      i = j;
    }
    grabbing = true;
  }
  void pull(const V3& drag) {
    moved.clear();
    for (const Grab& g : grabbed) {
      if (std::size_t(g.i) >= tp.v.size() || !tp.fan(g.i).size()) continue;
      const V3 to = g.origin + V3{g.a[0] * drag.x + g.a[1] * drag.y + g.a[2] * drag.z, g.a[3] * drag.x + g.a[4] * drag.y + g.a[5] * drag.z,
                                  g.a[6] * drag.x + g.a[7] * drag.y + g.a[8] * drag.z};
      saveVert(g.i);
      tp.v[std::size_t(g.i)] = to;
      moved.push_back(g.i);
    }
    renormal(moved);
    moved.clear();
    refit();
  }

  void stamp(const Dab& d) {
    const float r = brush.radius * std::max(d.radiusScale, 0.02f);
    const float I = std::clamp(brush.intensity * d.strength, 0.0f, 1.0f);
    if (!(r > 0)) return;
    const Brush b = brush.brush;
    if (b == Brush::Move) {
      if (!grabbing) grab(d, r);
      pull(d.drag * std::clamp(brush.intensity * 1.0f, 0.0f, 1.0f));
      return;
    }
    if (b == Brush::Mask) return maskStamp(d, r, I);
    if (detail.on) {
      moved.clear();
      for (const Turn& T : turn) refine(T.point(d.centre, sym.centre), r, detail.edge);
    }
    if (b == Brush::Smooth) return smoothStamp(d, r, I);
    if (b == Brush::Layer) needLayer();
    ++accPass;
    accList.clear();
    const float sign = brush.subtract ? -1.0f : 1.0f;
    for (const Turn& T : turn) {
      const Frame f = sample(d, T, r);
      const V3 N = f.N;
      const V3 step = T.dir(d.drag);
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
            h = std::max(h, smooth01(w * 1.5f));
            m = layerOrigin[std::size_t(p)] + layerNormal[std::size_t(p)] * (sign * r * 0.4f * I * h) - q;
            break;
          }
          case Brush::Nudge: m = (step - N * step.dot(N)) * (w * std::min(1.0f, I * 2)); break;
          case Brush::SnakeHook: m = step * w; break;
          default: break;
        }
        if (m.x != 0 || m.y != 0 || m.z != 0) add(p, m, w);
      }
    }
    moved.clear();
    for (int p : accList) {
      // Where stamps of a mirror meet they count as one, not two.
      const float k = wsum[std::size_t(p)] > 0 ? wmax[std::size_t(p)] / wsum[std::size_t(p)] : 0;
      saveVert(p);
      tp.v[std::size_t(p)] += acc[std::size_t(p)] * k;
      moved.push_back(p);
    }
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
      undo.pop_front();
    }
  }
  int lostTopology = 0;
  std::unique_ptr<Raw> raw() const {
    return std::make_unique<Raw>(Raw{tp.v, tp.mask, tp.t, tp.mate, tp.group, tp.crease});
  }
  void load(Raw&& r) {
    tp.v = std::move(r.v), tp.mask = std::move(r.mask), tp.t = std::move(r.t), tp.mate = std::move(r.mate);
    tp.group = std::move(r.group), tp.crease = std::move(r.crease);
    tp.rebuildFans();
    shrink();
    grow();
    buildLeaves();
    allNormals();
  }
  // After a much smaller mesh took the place of a large one, the lists let the memory go.
  void shrink() {
    if (n.size() > tp.v.size() * 2 + 100000) {
      auto drop = [](auto& list) { std::remove_reference_t<decltype(list)>().swap(list); };
      drop(n), drop(savedV), drop(mark), drop(accMark), drop(acc), drop(wsum), drop(wmax), drop(pieceMark), drop(pieceIndex);
      drop(layerStamp), drop(layerHeight), drop(layerOrigin), drop(layerNormal);
      drop(faceLeaf), drop(faceSlot), drop(savedF);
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
    TriMesh m = take();
    while (levels.level() < level) {
      s.usedUp.push_back(levels.up(m));
      if (s.usedDown.empty()) continue;
      if (!s.usedDown.back().v.empty()) levels.below.back() = std::move(s.usedDown.back());
      s.usedDown.pop_back();
    }
    while (levels.level() > level) {
      s.usedDown.push_back(levels.down(m));
      if (s.usedUp.empty()) continue;
      if (!s.usedUp.back().v.empty()) levels.above.back() = std::move(s.usedUp.back());
      s.usedUp.pop_back();
    }
    give(std::move(m));
  }
  void done(Step&& s) {
    s.topology = true;
    ++topologySteps, ++edits;
    undo.push_back(std::move(s));
    redo.clear();
    trim();
  }
  void swapWith(Step& s) {
    if (s.kind == Step::Whole) {
      auto now = raw();
      load(std::move(*s.whole));
      s.whole = std::move(now);
      std::swap(levels, s.levels);
      return;
    }
    if (s.kind == Step::Go) {
      const int from = levels.level();
      go(s.level, s);
      s.level = from;
      return;
    }
    if (s.kind == Step::Divide) {
      TriMesh m = take();
      if (s.level) levels.divide(m, s.smooth);
      else levels.down(m), levels.above.pop_back();
      s.level = !s.level;
      give(std::move(m));
      return;
    }
    if (s.kind == Step::Cut) {
      std::swap(levels, s.levels);
      return;
    }
    std::vector<int> points;
    for (auto& v : s.verts) {
      std::swap(tp.v[std::size_t(v.i)], v.p);
      std::swap(tp.mask[std::size_t(v.i)], v.mask);
      points.push_back(v.i);
      for (int f : tp.fan(v.i)) touch(faceLeaf[std::size_t(f)]);
    }
    for (auto& f : s.faces) {
      const FaceSave now{f.f, tp.t[std::size_t(f.f)], tp.mate[std::size_t(f.f)], faceLeaf[std::size_t(f.f)], tp.group[std::size_t(f.f)], tp.crease[std::size_t(f.f)]};
      for (int p : now.t)
        if (p >= 0) points.push_back(p);
      removeFromLeaf(f.f);
      tp.put(f.f, f.t, f.mate, f.group, f.crease);
      if (f.t[0] >= 0) addToLeaf(f.f, f.leaf >= 0 ? f.leaf : std::max(now.leaf, 0));
      for (int p : f.t)
        if (p >= 0) points.push_back(p);
      f = now;
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    std::erase_if(points, [&](int p) { return !tp.fan(p).size(); });
    renormal(points);
    refit();
  }
};

Session::Session(const TriMesh& m) : d_(std::make_unique<Impl>()) {
  d_->tp.load(m);
  d_->tp.hooks = d_.get();
  d_->grow();
  d_->buildLeaves();
  d_->allNormals();
}
Session::~Session() = default;

bool Session::raycast(const V3& o, const V3& dir, Hit& hit) const {
  const V3 inv{1 / (dir.x != 0 ? dir.x : 1e-30f), 1 / (dir.y != 0 ? dir.y : 1e-30f), 1 / (dir.z != 0 ? dir.z : 1e-30f)};
  std::vector<std::pair<float, int>> order;
  for (std::size_t i = 0; i < d_->leaves.size(); ++i) {
    const Leaf& l = d_->leaves[i];
    if (l.faces.empty()) continue;
    float t0 = 0, t1 = 1e30f;
    for (int a = 0; a < 3; ++a) {
      float x = (l.box.lo[a] - o[a]) * inv[a], y = (l.box.hi[a] - o[a]) * inv[a];
      if (x > y) std::swap(x, y);
      t0 = std::max(t0, x), t1 = std::min(t1, y * 1.00001f);
    }
    if (t0 <= t1) order.push_back({t0, int(i)});
  }
  std::sort(order.begin(), order.end());
  hit = {};
  for (auto [enter, li] : order) {
    if (enter > hit.t) break;
    for (int f : d_->leaves[std::size_t(li)].faces) {
      const Tri& t = d_->tp.t[std::size_t(f)];
      const V3 a = d_->tp.v[std::size_t(t[0])], e1 = d_->tp.v[std::size_t(t[1])] - a, e2 = d_->tp.v[std::size_t(t[2])] - a;
      const V3 p = dir.cross(e2);
      const float det = e1.dot(p);
      if (std::abs(det) < 1e-20f) continue;
      const V3 s = o - a;
      const float u = s.dot(p) / det;
      if (u < -1e-5f || u > 1 + 1e-5f) continue;
      const V3 q = s.cross(e1);
      const float v = dir.dot(q) / det;
      if (v < -1e-5f || u + v > 1 + 1e-5f) continue;
      const float tt = e2.dot(q) / det;
      if (tt <= 0 || tt >= hit.t) continue;
      hit.t = tt, hit.face = f;
      hit.normal = e1.cross(e2).normalized();
    }
  }
  if (hit.face < 0) return false;
  hit.point = o + dir * hit.t;
  return true;
}

V3 Session::normalAt(const V3& p, float radius, const V3& view) const {
  V3 sum;
  const float r2 = radius * radius;
  for (const Leaf& l : d_->leaves) {
    if (l.faces.empty() || l.box.distance2(p) > r2) continue;
    for (int f : l.faces) {
      const Tri& t = d_->tp.t[std::size_t(f)];
      const V3 c = d_->centreOf(f);
      if ((c - p).length2() > r2) continue;
      const V3 nn = d_->tp.normal(f);
      (void)t;
      if (nn.dot(view) > 0) sum += nn;
    }
  }
  return sum.length2() > 0 ? sum.normalized() : view;
}

void Session::beginStroke(const BrushSettings& s, const Symmetry& sym, const Detail& detail) {
  if (d_->stroking) endStroke();
  d_->brush = s, d_->sym = sym, d_->detail = detail;
  if (d_->levels.count() > 1) d_->detail.on = false;  // the levels stand on these faces
  d_->turn = turns(sym);
  d_->step = {};
  d_->stroking = true;
  d_->grabbing = false;
  d_->grabbed.clear();
  ++d_->stroke;
}

void Session::dab(const Dab& d) {
  if (d_->stroking) d_->stamp(d);
}

void Session::endStroke() {
  if (!d_->stroking) return;
  // A pull that stretched the faces out gets its detail when it is let go.
  if (d_->grabbing && d_->detail.on && !d_->grabbed.empty()) {
    V3 c;
    float n = 0;
    for (auto& g : d_->grabbed) c += d_->tp.v[std::size_t(g.i)], n += 1;
    c = c / std::max(n, 1.0f);
    float r = 0;
    for (auto& g : d_->grabbed) r = std::max(r, (d_->tp.v[std::size_t(g.i)] - c).length());
    if (d_->turn.size() == 1) d_->refine(c, std::min(r, d_->brush.radius * 4), d_->detail.edge);
  }
  d_->stroking = false;
  d_->grabbed.clear();
  d_->splitBigLeaves();
  if (d_->step.verts.empty() && d_->step.faces.empty()) return;
  if (d_->step.topology) ++d_->topologySteps;
  d_->undo.push_back(std::move(d_->step));
  d_->step = {};
  d_->redo.clear();
  ++d_->edits;
  d_->trim();
}

bool Session::stroking() const { return d_->stroking; }

bool Session::undo() {
  endStroke();
  if (d_->undo.empty()) return false;
  Step s = std::move(d_->undo.back());
  d_->undo.pop_back();
  d_->swapWith(s);
  if (s.topology) --d_->topologySteps;
  d_->redo.push_back(std::move(s));
  ++d_->edits;
  return true;
}
bool Session::redo() {
  endStroke();
  if (d_->redo.empty()) return false;
  Step s = std::move(d_->redo.back());
  d_->redo.pop_back();
  d_->swapWith(s);
  if (s.topology) ++d_->topologySteps;
  d_->undo.push_back(std::move(s));
  ++d_->edits;
  return true;
}
std::size_t Session::undoDepth() const { return d_->undo.size(); }
std::size_t Session::redoDepth() const { return d_->redo.size(); }

TriMesh Session::mesh() const { return d_->tp.store(); }

void Session::replace(const TriMesh& m) {
  endStroke();
  Step s;
  s.kind = Step::Whole;
  s.whole = d_->raw();
  std::swap(s.levels, d_->levels);
  d_->give(TriMesh(m));
  d_->done(std::move(s));
}

int Session::level() const { return d_->levels.level() + 1; }
int Session::levels() const { return d_->levels.count(); }

bool Session::divide(bool smooth) {
  endStroke();
  Levels& l = d_->levels;
  if (!l.above.empty() || d_->tp.faces() * 4 > kMaxTriangles) return false;
  Step s;
  s.smooth = smooth;
  if (d_->gaps()) {  // the gaps go first, and undo has to bring them back
    s.kind = Step::Whole;
    s.whole = d_->raw();
    s.levels = l;
    TriMesh m = d_->tp.store();
    l.divide(m, smooth);
    d_->give(std::move(m));
  } else {
    s.kind = Step::Divide;
    TriMesh m = d_->take();
    l.divide(m, smooth);
    d_->give(std::move(m));
  }
  d_->done(std::move(s));
  return true;
}

bool Session::goTo(int level) {
  endStroke();
  const int to = level - 1, from = d_->levels.level();
  if (to < 0 || to >= d_->levels.count() || to == from) return false;
  Step s;
  s.kind = Step::Go;
  s.level = from;
  d_->go(to, s);
  d_->done(std::move(s));
  return true;
}

bool Session::deleteLower() {
  endStroke();
  if (d_->levels.below.empty()) return false;
  Step s;
  s.kind = Step::Cut;
  s.levels = d_->levels;
  d_->levels.below.clear();
  d_->done(std::move(s));
  return true;
}

bool Session::deleteHigher() {
  endStroke();
  if (d_->levels.above.empty()) return false;
  Step s;
  s.kind = Step::Cut;
  s.levels = d_->levels;
  d_->levels.above.clear();
  d_->done(std::move(s));
  return true;
}

TriMesh Session::finest() const {
  if (d_->levels.above.empty()) return mesh();
  TriMesh m{d_->tp.v, d_->tp.t, d_->tp.mask, d_->tp.mate, d_->tp.group, d_->tp.crease};
  Levels l;
  l.above = d_->levels.above;
  while (!l.above.empty()) l.up(m), l.below.clear();
  return m;
}

void Session::replaceAndRelevel(const TriMesh& base) {
  endStroke();
  Levels made;
  TriMesh m = relevel(base, finest(), made);
  Step s;
  s.kind = Step::Whole;
  s.whole = d_->raw();
  s.levels = std::move(d_->levels);
  d_->levels = std::move(made);
  d_->give(std::move(m));
  d_->done(std::move(s));
}

std::size_t Session::bytes() const {
  const auto& d = *d_;
  std::size_t n = d.n.size() * 52 + d.layerStamp.size() * 32 + d.faceLeaf.size() * 12 + d.tp.bytes() + d.levels.bytes();
  for (auto& l : d.leaves) n += sizeof(Leaf) + l.faces.capacity() * 4;
  for (auto& s : d.undo) n += s.bytes();
  for (auto& s : d.redo) n += s.bytes();
  return n;
}

bool Session::sameTopology() const { return d_->topologySteps == 0; }
bool Session::changed() const { return !d_->undo.empty() || d_->lostTopology; }
const std::vector<V3>& Session::positions() const { return d_->tp.v; }
std::size_t Session::triangles() const { return d_->tp.faces(); }
std::size_t Session::points() const {
  if (d_->pointsAt != d_->versions) {
    std::size_t n = 0;
    for (std::size_t p = 0; p < d_->tp.v.size(); ++p) n += d_->tp.fan(int(p)).size() > 0;
    d_->pointsCache = {int(n)};
    d_->pointsAt = d_->versions;
  }
  return d_->pointsCache.empty() ? 0 : std::size_t(d_->pointsCache[0]);
}

Box3 Session::box() const {
  Box3 b;
  for (const Leaf& l : d_->leaves)
    if (!l.faces.empty()) b.add(l.box);
  return b;
}

double Session::surfaceArea() const {
  std::vector<double> part(d_->leaves.size(), 0);
  parallelFor(part.size(), 16, [&](std::size_t a, std::size_t b) {
    for (std::size_t i = a; i < b; ++i)
      for (int f : d_->leaves[i].faces) part[i] += d_->tp.normal(f).length() / 2;
  });
  return std::accumulate(part.begin(), part.end(), 0.0);
}

float Session::meanEdge() const {
  double sum = 0;
  std::size_t n = 0;
  const std::size_t step = std::max<std::size_t>(1, d_->tp.t.size() / 4000);
  for (std::size_t f = 0; f < d_->tp.t.size(); f += step) {
    if (!d_->tp.alive(int(f))) continue;
    const Tri& t = d_->tp.t[f];
    for (int k = 0; k < 3; ++k) sum += (d_->tp.v[std::size_t(t[k])] - d_->tp.v[std::size_t(t[(k + 1) % 3])]).length(), ++n;
  }
  return n ? float(sum / double(n)) : 1;
}

namespace {
template <class F>
void changeMask(Session& s, F f) {
  TriMesh m = s.mesh();
  m.mask.resize(m.v.size(), 0);
  f(m);
  s.replace(m);
}
}  // namespace

void Session::fillMask(float value) {
  endStroke();
  d_->stroking = true, ++d_->stroke, d_->step = {};
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p)
    if (d_->tp.fan(int(p)).size() && d_->tp.mask[p] != value) d_->saveVert(int(p)), d_->tp.mask[p] = value;
  for (std::size_t l = 0; l < d_->leaves.size(); ++l) d_->touch(int(l));
  endStroke();
}
void Session::invertMask() {
  endStroke();
  d_->stroking = true, ++d_->stroke, d_->step = {};
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p)
    if (d_->tp.fan(int(p)).size()) d_->saveVert(int(p)), d_->tp.mask[p] = 1 - d_->tp.mask[p];
  for (std::size_t l = 0; l < d_->leaves.size(); ++l) d_->touch(int(l));
  endStroke();
}
void Session::blurTheMask(bool sharpen) {
  endStroke();
  d_->stroking = true, ++d_->stroke, d_->step = {};
  std::vector<float> to = d_->tp.mask;
  std::vector<int> ring;
  for (std::size_t p = 0; p < d_->tp.v.size(); ++p) {
    if (!d_->tp.fan(int(p)).size()) continue;
    if (sharpen) {
      to[p] = std::clamp((d_->tp.mask[p] - 0.5f) * 3 + 0.5f, 0.0f, 1.0f);
      continue;
    }
    d_->tp.ring(int(p), ring);
    float s = d_->tp.mask[p];
    for (int q : ring) s += d_->tp.mask[std::size_t(q)];
    to[p] = s / float(ring.size() + 1);
  }
  for (std::size_t p = 0; p < to.size(); ++p)
    if (to[p] != d_->tp.mask[p]) d_->saveVert(int(p)), d_->tp.mask[p] = to[p];
  for (std::size_t l = 0; l < d_->leaves.size(); ++l) d_->touch(int(l));
  endStroke();
}

std::size_t Session::pieces() const { return d_->leaves.size(); }
std::uint64_t Session::pieceVersion(std::size_t i) const { return d_->leaves[i].version; }
std::uint64_t Session::layout() const { return d_->layout; }

void Session::fillPiece(std::size_t i, Piece& out, bool lines) const {
  out.verts.clear(), out.faces.clear(), out.lines.clear();
  const Leaf& l = d_->leaves[i];
  const std::uint32_t pass = ++d_->piecePass;
  out.verts.reserve(l.faces.size() * 4);
  out.faces.reserve(l.faces.size() * 3);
  std::uint32_t count = 0;
  for (int f : l.faces) {
    const Tri& t = d_->tp.t[std::size_t(f)];
    const V3 nf = d_->tp.normal(f).normalized();
    std::uint32_t own[3];
    int k = 0;
    for (int p : t) {
      // Beside a sharp edge between even faces the shading does not run round the corner.
      if (d_->n[std::size_t(p)].dot(nf) < 0.995f && nf.length2() > 0) {
        V3 sum, plain;
        float faces = 0;
        bool edge = false;
        for (int g : d_->tp.fan(p)) {
          const V3 raw = d_->tp.normal(g), u = raw.normalized();
          if (u.dot(nf) > 0.8f) sum += raw, plain += u, faces += 1;
          else edge = true;
        }
        if (edge && plain.length() > 0.985f * faces) {
          const V3 v = d_->tp.v[std::size_t(p)];
          sum = sum.normalized();
          out.verts.insert(out.verts.end(), {v.x, v.y, v.z, sum.x, sum.y, sum.z, d_->tp.mask[std::size_t(p)]});
          out.faces.push_back(own[k++] = count++);
          continue;
        }
      }
      if (d_->pieceMark[std::size_t(p)] != pass) {
        d_->pieceMark[std::size_t(p)] = pass;
        d_->pieceIndex[std::size_t(p)] = count++;
        const V3 v = d_->tp.v[std::size_t(p)], nn = d_->n[std::size_t(p)];
        out.verts.insert(out.verts.end(), {v.x, v.y, v.z, nn.x, nn.y, nn.z, d_->tp.mask[std::size_t(p)]});
      }
      out.faces.push_back(own[k++] = d_->pieceIndex[std::size_t(p)]);
    }
    if (lines) {
      const int g = d_->tp.mate[std::size_t(f)];
      for (k = 0; k < 3; ++k) {
        const int a = t[k], b = t[(k + 1) % 3];
        if (g >= 0 && holds(d_->tp.t[std::size_t(g)], a) && holds(d_->tp.t[std::size_t(g)], b)) continue;  // inside a quad
        out.lines.push_back(own[k]), out.lines.push_back(own[(k + 1) % 3]);
      }
    }
  }
}

}  // namespace ak::sculpt
