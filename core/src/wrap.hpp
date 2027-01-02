// Surfaces over a scan, all at once. The mesh is evened out, brought down to a few four-sided patches by small local
// steps that carry every point of it along (so each point's place on the patches is known, not searched for), and
// then one smooth net over all the patches together is solved for. Internal to akriti_core.
#pragma once

#include "in_parallel.hpp"
#include "reverse_common.hpp"

#include <functional>
#include <unordered_map>

namespace ak::reverse::wrap {

// f(from, to) over 0..n in pieces of `size`, on as many threads as help. The pieces are the same whatever the threads.
template <class F>
void pieces(std::size_t n, std::size_t size, F f) {
  ak::inParallel((n + size - 1) / size, [&](std::size_t i) { f(i * size, std::min(n, (i + 1) * size)); });
}
// The sum of f(i) over 0..n, added in the same order whatever the threads.
template <class F>
double summed(std::size_t n, F f) {
  constexpr std::size_t kPiece = 4096;
  std::vector<double> part((n + kPiece - 1) / kPiece, 0.0);
  pieces(n, kPiece, [&](std::size_t from, std::size_t to) {
    double s = 0;
    for (std::size_t i = from; i < to; ++i) s += f(i);
    part[from / kPiece] = s;
  });
  return std::accumulate(part.begin(), part.end(), 0.0);
}

// ---- the mesh, evened out ------------------------------------------------------------------------
struct Even {
  std::vector<Vec3> p, n;  // points and their normals
  std::vector<Tri> t;
  std::vector<char> given;  // a point of the mesh itself, not one put between
  std::vector<char> sharp;  // beside a sharp turn: what lies between such points is taken straight
  std::vector<char> crease;  // 1 on a long slight edge beside a flat face, which the fit takes straight; 2 put beside one
  std::vector<std::array<int, 3>> rounded;  // points put by a crease where the round form runs, and their two ends
  std::unordered_map<std::uint64_t, char> line;  // edges that stay patch borders: 1 a crease, 2 an open border
  std::vector<char> onLine;  // points of such edges
  std::vector<double> area;  // of the mesh round each point
  std::vector<double> size;  // how long the coarse triangles are to be there
  double spacing = 0;        // the usual length of a side of the mesh's triangles
  double across = 0;         // diagonal of the mesh's box
};
Even evenMesh(const Soup& s, const Progress& progress);
// Puts the points added beside a crease straight between their ends, looking as the face they lie on does. Done once
// the patches are laid.
void straighten(Even& e);
// Where a mesh runs through itself, as a scan does in a knot of hair, some of its triangles look against their own
// points. Those points, and a ring round them, are marked.
std::vector<char> crossedPoints(const Even& e);
// Sizes of the coarse triangles from how the form bends: from `least` to `most`, changing gradually. `follow`: 0 all
// alike, 0.4 as the form asks, 1 far smaller where it bends. Long edges are then split to suit.
// `finer`, where given: points round which they are to be smaller still.
void setSizes(Even& e, double least, double most, double follow, double scale, const std::vector<char>* finer = nullptr);
// About how many patches coarse() will make with these sizes.
double patchesWith(const Even& e);

// ---- the patches ---------------------------------------------------------------------------------
struct Spot {  // a place on a patch
  int f = -1;
  double u = 0, v = 0;
};
struct Patch {
  std::array<int, 4> v{};                      // corners; side i runs from corner i to i + 1
  std::array<int, 4> nb{-1, -1, -1, -1};       // the patch across each side
  std::array<int, 4> ns{-1, -1, -1, -1};       // and which side of it that is
  std::array<char, 4> line{0, 0, 0, 0};        // the side is a crease or an open border
};
struct Layout {
  std::vector<Patch> p;
  int corners = 0;
  std::vector<std::vector<std::pair<int, int>>> fan;  // round each corner: patches and their corner there, in turn
  std::vector<char> open, creased;                    // corners on an open border; on a line
  std::vector<Spot> at;                               // where every point of the even mesh lies
  std::vector<char> pin;                              // 0 free, 1 runs along a line, 2 stays where it is
};
Layout coarsen(const Even& e, const Progress& progress);
void relax(const Even& e, Layout& L, const Progress& progress);

// A corner's own coordinates in a patch: x along its side, y along the one before.
inline void toLocal(int c, double u, double v, double& x, double& y) {
  switch (c) {
    case 0: x = u, y = v; break;
    case 1: x = v, y = 1 - u; break;
    case 2: x = 1 - u, y = 1 - v; break;
    default: x = 1 - v, y = u;
  }
}
inline void fromLocal(int c, double x, double y, double& u, double& v) {
  switch (c) {
    case 0: u = x, v = y; break;
    case 1: u = 1 - y, v = x; break;
    case 2: u = 1 - x, v = 1 - y; break;
    default: u = y, v = 1 - x;
  }
}
inline int nearCorner(const Spot& s) { return s.u < .5 ? (s.v < .5 ? 0 : 3) : (s.v < .5 ? 1 : 2); }

// The patches round a corner laid flat, so that places in them can be averaged. Round an ordinary corner each patch
// takes a quarter turn; where three or five meet, angles are stretched to go round once.
class Chart {
 public:
  Chart(const Layout& L, int v) : L_(&L), v_(v), n_(int(L.fan[std::size_t(v)].size())) {
    const bool open = L.open[std::size_t(v)] != 0;
    rigid_ = (!open && n_ == 4) || (open && n_ <= 2);
    turn_ = open ? 2.0 / n_ : 4.0 / n_;
  }
  // The place of a spot in the chart; false when its patch does not touch the corner.
  bool to(const Spot& s, double& ox, double& oy) const {
    const auto& fan = L_->fan[std::size_t(v_)];
    for (int k = 0; k < n_; ++k) {
      if (fan[std::size_t(k)].first != s.f) continue;
      double x, y;
      toLocal(fan[std::size_t(k)].second, s.u, s.v, x, y);
      if (rigid_) {
        switch (k & 3) {
          case 0: ox = x, oy = y; break;
          case 1: ox = -y, oy = x; break;
          case 2: ox = -x, oy = -y; break;
          default: ox = y, oy = -x;
        }
      } else {
        const double turned = (std::atan2(y, x) + k * kPi / 2) * turn_, r = std::pow(x * x + y * y, turn_ / 2);
        ox = r * std::cos(turned), oy = r * std::sin(turned);
      }
      return true;
    }
    return false;
  }
  Spot back(double px, double py) const {
    const auto& fan = L_->fan[std::size_t(v_)];
    int k;
    double x, y;
    if (rigid_) {
      if (px > 0 && py >= 0) k = 0, x = px, y = py;
      else if (px <= 0 && py > 0) k = 1, x = py, y = -px;
      else if (px < 0) k = 2, x = -px, y = -py;
      else k = 3, x = -py, y = px;
      if (px == 0 && py == 0) k = 0, x = y = 0;
      if (k >= n_) {  // past an open border
        k = k == 3 ? 0 : n_ - 1;
        x = std::max(x, 0.0), y = 0;
        if (k == n_ - 1 && n_ > 1) y = x, x = 0;
      }
    } else {
      double turned = std::atan2(py, px) / turn_;
      const double full = n_ * kPi / 2;
      if (turned < 0) turned += L_->open[std::size_t(v_)] ? 0 : full;
      turned = std::clamp(turned, 0.0, full);
      k = std::min(n_ - 1, int(turned / (kPi / 2)));
      turned -= k * kPi / 2;
      const double r = std::pow(px * px + py * py, .5 / turn_);
      x = r * std::cos(turned), y = r * std::sin(turned);
    }
    x = std::clamp(x, 0.0, 1.0), y = std::clamp(y, 0.0, 1.0);
    Spot s;
    s.f = fan[std::size_t(k)].first;
    fromLocal(fan[std::size_t(k)].second, x, y, s.u, s.v);
    return s;
  }

 private:
  const Layout* L_;
  int v_, n_;
  bool rigid_ = false;
  double turn_ = 1;
};

// Twice the area of a triangle of three spots, in a chart that holds all three: below zero where the map turns over.
// `ok` is false where no one chart holds them.
double turnOf(const Layout& L, const Spot& a, const Spot& b, const Spot& c, bool& ok);

// ---- the surfaces --------------------------------------------------------------------------------
struct Nets {
  int cells = 0;            // along a patch side
  std::vector<int> each;    // patch by patch, where some have more (empty: all have `cells`)
  std::vector<std::size_t> start;  // then where each patch's control points begin
  std::vector<Vec3> c;      // (cells along a side + 3) squared control points for each patch, one after another
  std::vector<char> turned; // patches that turn back on themselves somewhere
  std::vector<Vec3> stray;  // places where, even after mending, the surfaces leave the mesh; the worst first
  int along(int patch) const { return each.empty() ? cells : each[std::size_t(patch)]; }
  const Vec3* of(int patch) const {
    const std::size_t n = std::size_t(cells) + 3;
    return c.data() + (start.empty() ? std::size_t(patch) * n * n : start[std::size_t(patch)]);
  }
};
// For the net that stays: how close it should be, and (where given) whether the net as first fitted is that one.
struct Last {
  double tolerance = 0;  // 0: no last look
  std::function<bool(const Nets&)> stays;
};
// A fit of part of the surfaces only, as a change to the net they have.
struct Part {
  const Layout* full = nullptr;  // the layout the part was taken from
  std::vector<int> index;        // its patches' places in the part; -1 for those outside
  std::vector<Vec3> base;        // the net as it is, on the part's patches, in its cells
  std::vector<char> held;        // control points that must stay where they are
};
// With `part`, `L` is the part's layout and `cells` its finer cells.
Nets solve(const Even& e, const Layout& L, int cells, double fair, const Progress& progress, const Last& last = {}, const Part* part = nullptr);
// A cubic on k cells as the very same cubic on twice as many: each of its 2k + 3 control points as a sum of the k + 3.
std::vector<std::vector<double>> halved(int k);
// A narrow ridge running slantwise over cells comes out as a staircase of ripples. Where the net that stays still
// ripples, or leaves the mesh, the cells are halved in those patches and fitted again; the rows along the patches
// outside are held, so nothing else moves. Kept only where it is better. Returns how many patches became finer.
int finer(const Even& e, const Layout& L, Nets& N, double fair, double tolerance, const Progress& progress);
// The cells of a patch, counted along u then v, where its surface folds. `faces`, where given, is the way the mesh
// faces over each cell (nought where that is not known). True where the fold is beyond doubt, by the surface alone.
bool foldedCells(const Nets& N, int patch, const Vec3* faces, std::vector<int>& cells);
// Points of the mesh round which the fitted surfaces ripple: their lean away from the mesh changes quickly from point
// to point where the mesh itself runs evenly. It happens where a narrow ridge crosses patches too large for it. Empty
// when there is no such place.
// With `creases`, not judged within three rings of the points put by a crease either. The points are marked with
// `rings` rings round them.
std::vector<char> ripples(const Even& e, const Layout& L, const Nets& N, bool creases = false, int rings = 3);
// The spot on the surfaces closest to `p`, looked for from `from` on; `away`, how far that is.
Spot closest(const Layout& L, const Nets& N, const Vec3& p, Spot from, double* away = nullptr);
// Places where the fitted surfaces have clearly left the mesh: over more than a few points they lean over 8 degrees from
// it or stand ten times the tolerance off. Not judged where the mesh runs through itself or is rough, or by an edge.
// Edges have their own look: a patch's side on an open border that strays a quarter of a mesh side from the mesh's,
// corners included.
struct Spoiled {
  std::size_t points = 0;
  std::vector<char> around;  // those points of the mesh and three rings round them; empty when none
  std::vector<Vec3> places;  // one point for each place, the worst first
  struct Hold {  // a place on an open side of a patch that has left the mesh's border, and where it belongs
    int f;
    double u, v;
    Vec3 to, n;
  };
  std::vector<Hold> edges;
};
Spoiled spoiled(const Even& e, const Layout& L, const Nets& N, double tolerance);
// The place on a patch, and the ways along it.
Vec3 onNet(const Nets& n, int patch, double u, double v, Vec3* du = nullptr, Vec3* dv = nullptr);

// ---- all of it -----------------------------------------------------------------------------------
Result surfaces(const Soup& s, const AutoOptions& how, double tolerance, const Progress& progress);

}  // namespace ak::reverse::wrap
