// Surfaces over an organic form, from start to end: the estimate, the layout, the skin, and how far
// it all lies from the mesh.
#include "reverse_skin.hpp"
#include "wrap.hpp"

#include "occt_util.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>

#include <chrono>
#include <future>
#include <mutex>
#include <sstream>
#include <thread>

namespace ak::reverse {

using std::size_t;

namespace {

std::string shortNumber(double v) {
  std::ostringstream o;
  o.precision(v >= 100 ? 4 : 3);
  o << v;
  return o.str();
}
std::string plain(size_t n) {  // 12,345
  std::string s = std::to_string(n);
  for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ",");
  return s;
}

// The last few layouts, with where each point of the mesh belongs on them. A network that comes
// back for its surfaces, perhaps with points moved, is known again by its faces.
struct Known {
  std::mutex lock;
  std::vector<std::shared_ptr<const Quads>> last;
};
Known& known() {
  static Known k;
  return k;
}
void remember(const Quads& q) {
  Known& k = known();
  std::lock_guard<std::mutex> g(k.lock);
  k.last.push_back(std::make_shared<const Quads>(q));
  if (k.last.size() > 4) k.last.erase(k.last.begin());
}
std::shared_ptr<const Quads> recall(const Mesh& net) {
  Known& k = known();
  std::lock_guard<std::mutex> g(k.lock);
  for (auto it = k.last.rbegin(); it != k.last.rend(); ++it) {
    const Quads& q = **it;
    if (q.f.size() != net.f.size() || q.v.size() != net.v.size()) continue;
    bool same = true;
    for (size_t i = 0; same && i < q.f.size(); ++i)
      for (int c = 0; c < 4; ++c) same &= q.f[i][size_t(c)] == net.f[i][c];
    if (same) return *it;
  }
  return nullptr;
}

Mesh netOf(const Quads& q) {
  Mesh m;
  m.v = q.v;
  for (auto& f : q.f) m.f.push_back({f[0], f[1], f[2], f[3]});
  return m;
}

// Folds shorter than this are roughness, not form.
double shortestFold(const Soup& s, double patches) {
  double area = 0;
  for (int f = 0; f < int(s.t.size()); ++f) area += triArea(s, f);
  return 2 * std::sqrt(area / std::max(patches, 1.0));
}

// One try: a layout and the skin on it, first in broad strokes, then finished.
struct Try {
  Quads q;
  std::unique_ptr<SplineSkin> skin;
  SkinOptions o;
  double folded = 0;                              // share of the patches that turn back on themselves
  double poor = 0;                                // how many patches did not sit well at first
  std::vector<std::pair<Vec3, double>> spots;     // where
};

// `side`: how large a patch is, about. What stands out from the form is seen and pulled in while the detail is
// worked in, and with a tolerance that is coarse for such patches that would be over too soon.
SkinOptions options(const FitOptions& how, double tolerance, double side) {
  SkinOptions o;
  o.asked = tolerance;
  o.tolerance = std::min(tolerance, 0.01 * side);
  o.cells = std::max(how.tangent ? 4 : 1, (how.control > 0 ? how.control : 7) - 3);
  o.most = how.maxControl > 0 ? std::max(o.cells, how.maxControl - 3) : 0;
  o.adaptive = how.adaptive;
  o.tangent = how.tangent;
  o.fairness = how.fairness;
  o.stray = std::clamp(how.outliers, 0.0, 50.0) / 100;
  o.memory = how.memory > 0 ? how.memory : 4e9;
  return o;
}

Try rough(const Skin& on, const Folds& folds, Quads q, const SkinOptions& o, const Progress& progress) {
  Try t;
  t.o = o;
  t.q = std::move(q);
  t.q.release(folds);
  t.skin = std::make_unique<SplineSkin>(t.q);
  t.skin->fit(on, folds.sharp(), t.q, o, progress);
  if (o.knots > 0 && t.skin->knots > o.knots) return t;
  t.o.knots = 0;
  const auto bad = t.skin->look(on, 0).folded;
  t.folded = double(bad.size()) / double(std::max<size_t>(t.q.f.size(), 1));
  for (int p : bad) t.spots.push_back(t.skin->spot(p));
  return t;
}

struct Made {
  Result r;
  double score = 1e300;   // how far from what was asked, about in percent of the form: 0 = all of it met
  bool full = false;       // the memory it may use was the end of it, or the mesh itself
};

// No control point may stand far off the mesh, unless the surface follows the mesh there all the same: over a
// strong bend, or cells larger than usual, that is where its control points belong, and to move them would spoil it.
// One that has swung away takes the surface with it. It is brought back to the nearest place, and what patches
// share is then made one again, so their borders stay together.
void rein(const Skin& on, SplineSkin& skin, double tolerance) {
  inParallel(skin.f.size(), [&](size_t from, size_t to) {
    for (size_t p = from; p < to; ++p) {
      auto& face = skin.f[p];
      const int n = face.k + 3;
      // how long one cell of this patch is, from the corners of the patch
      double side = 0;
      for (int k = 0; k < 4; ++k) side += (skin.v[size_t(face.corner[size_t(k)])] - skin.v[size_t(face.corner[size_t((k + 1) % 4)])]).length() / 4;
      const double most = std::max(10 * tolerance, std::min(0.5 * side / std::max(face.k, 1), 20 * tolerance));
      auto knot = [&](int j) { return double(std::clamp(j - 3, 0, face.k)) / face.k; };
      auto speaksFor = [&](int i) { return (knot(i + 1) + knot(i + 2) + knot(i + 3)) / 3; };  // where a point counts most
      auto sharp = [&](int i, int j) {
        auto side = [&](int k) { return skin.e[size_t(face.edge[size_t(k)])].sharp; };
        return (j == 0 && side(0)) || (i == n - 1 && side(1)) || (j == n - 1 && side(2)) || (i == 0 && side(3));
      };
      std::vector<std::pair<int, Vec3>> back;
      for (int i = 0; i < n * n; ++i) {
        Vec3 q, r;
        const double stands = on.tree->nearest(face.c[size_t(i)], 1e300, q);
        if (stands <= most) continue;
        // (a point that swings away takes the surface along by four ninths of its way or more; the points of a sharp edge
        // are held by those of the mesh along it, and to move one takes the edge off them)
        const double off = on.tree->nearest(skin.eval(int(p), speaksFor(i % n), speaksFor(i / n)), 1e300, r);
        if (off > (sharp(i % n, i / n) ? most : stands / 4)) back.push_back({i, q});
      }
      for (auto& [i, q] : back) face.c[size_t(i)] = q;
    }
  });
  // (how far is too far goes by the patch, so of a shared point the one patch may have brought it back and not the other)
  skin.stitch();
}

Made finished(const Skin& on, Try& t, const FitOptions& how, const Progress& progress) {
  SplineSkin& skin = *t.skin;
  const SkinOptions& o = t.o;
  const auto rep = skin.finer(on, o, progress);
  // (a tight tolerance says how close the surface must come, not how far a control point may stand off)
  rein(on, skin, std::max(o.asked > 0 ? o.asked : o.tolerance, niceTolerance(on.size) / 10));
  const double judged = std::max(o.asked, o.judged);
  Made out;
  Result& r = out.r;
  r.patches = int(skin.f.size());
  r.deviation = {rep.max, rep.mean, rep.rms, rep.within, rep.points};
  r.control = rep.finest + 3;
  std::vector<int> poor = rep.far;
  r.worstKink = skin.worstKink(&r.kinked, o.tangent ? &poor : nullptr);
  const auto seen = skin.look(on, judged);
  poor.insert(poor.end(), seen.folded.begin(), seen.folded.end());
  poor.insert(poor.end(), seen.off.begin(), seen.off.end());
  const std::vector<int> through = skin.crossing();
  const std::vector<int> bent = skin.buckled();
  poor.insert(poor.end(), through.begin(), through.end());
  poor.insert(poor.end(), bent.begin(), bent.end());
  std::sort(poor.begin(), poor.end());
  poor.erase(std::unique(poor.begin(), poor.end()), poor.end());
  for (int p : poor) t.spots.push_back(skin.spot(p));
  r.folded = int(seen.folded.size()), r.overshoot = seen.farthest, r.crossing = int(through.size());
  if (progress) progress("joining patches into surfaces");
  SplineSkin::Joined made;
  r.shape = skin.build(how.join, &made);
  r.solid = r.shape.ShapeType() == TopAbs_SOLID;
  r.faces = made.surfaces, r.controlPoints = made.control;
  const double missing = judged > o.asked ? 0 : std::max(0.0, 1 - o.stray - rep.within);
  out.score = 100 * (missing + std::max(0.0, seen.away - o.stray)) + 50.0 * r.folded / std::max(r.patches, 1) + 0.25 * std::min(r.folded, 8) + 0.15 * std::min(r.crossing, 20) + 0.15 * std::min(int(bent.size()), 20);
  // one place that is far off spoils the whole, however little of it there is
  if (o.asked > 0) out.score += 0.4 * std::clamp(std::log2(std::max({rep.max, rep.rimMax, seen.farthest}) / (4 * judged)), 0.0, 4.0);
  if (o.tangent) out.score += std::clamp(r.worstKink / 5 - 1, 0.0, 2.0);
  if (r.folded) r.notes.push_back(std::to_string(r.folded) + " of " + std::to_string(r.patches) + " patches fold over in tight spots; more patches usually help there");
  if (r.crossing) r.notes.push_back("the surface runs through itself on " + std::to_string(r.crossing) + " patches; more patches usually help there, unless the mesh does so too");
  out.full = rep.outOfMemory || (rep.meshLimit && seen.folded.empty() && through.empty() && r.worstKink < 5);
  if (rep.outOfMemory) r.notes.push_back("refining stopped at the memory it may use; a larger tolerance or fewer patches need less");
  if (missing > 0)
    r.notes.push_back(rep.meshLimit ? "some places are as close as the mesh's own triangles allow; a denser mesh would let the surface follow them closer"
                                    : "some places are farther than the tolerance from the surface; more patches or control points would bring them closer");
  return out;
}

// How well a layout does hangs a good deal on how its points happen to fall, and its first fit tells that
// in no time. So several are laid beside each other, with slightly other sizes, and the best one is taken.
struct Draw {
  Quads q;
  double size = 1, other = 0;
  double poor = 1e300;  // about how many patches do not sit well
};

// `vary`: there may be somewhat more patches than asked for. `ready` is kept from one call to the next.
// `like`: the sizes that did best before, tried first; what sits as well as that did will do.
Draw bestLayout(const Skin& on, const Folds& folds, double patches, double follow, const std::vector<std::vector<std::pair<Vec3, double>>>& tight, bool vary, std::shared_ptr<void>& ready,
                const SkinOptions& o, const Progress& progress, const Draw& like = {{}, 1, 0, 0}) {
  std::mutex voice;
  const Progress tell = [&](const std::string& what) {
    std::lock_guard<std::mutex> g(voice);
    if (progress) progress(what);
  };
  SkinOptions first = o;
  first.draft = true, first.knots = 0;
  // to choose, part of the points will do; the best one is then laid once more with all of them
  auto layout = [&](double size, double other, bool light) { return quadLayout(on, folds, {patches * size, std::clamp(follow + other, 0.0, 1.0), tight, &ready, light}, tell); };
  auto draw = [&](double size, double other) {
    Draw d;
    d.q = layout(size, other, true), d.size = size, d.other = other;
    Quads q = d.q;
    q.release(folds);
    SplineSkin skin(q);
    skin.fit(on, folds.sharp(), q, first, tell);
    d.poor = skin.bare + 0.1 * skin.knots;
    return d;
  };
  Draw best = draw(like.size, like.other);  // it makes what the others start from
  const std::pair<double, double> ways[] = {{1.06, 0.05}, {1, -0.05}, {1.12, 0}, {1.06, 0.1}, {1.18, -0.05}, {1, 0.1}, {1.12, 0.05}, {1.25, 0}, {1.18, 0.1}, {1.06, -0.1}, {1.25, 0.05}, {1.12, 0.15}};
  const size_t beside = size_t(std::clamp(int(std::thread::hardware_concurrency()), 2, 4)), all = std::size(ways);
  for (size_t at = 0; at < all && best.poor > std::max(at >= 8 ? 1.5 : 0.5, like.poor); at += beside) {
    const size_t end = std::min(at + beside, all);
    tell("trying " + std::to_string(end - at) + " other layouts, " + std::to_string(int(std::ceil(best.poor))) + " patches do not sit well yet");
    std::vector<std::future<Draw>> under;
    for (size_t i = at; i < end; ++i) under.push_back(std::async(std::launch::async, draw, vary ? ways[i].first : 1 + 0.02 * double(i % 3), ways[i].second));
    std::exception_ptr ended;
    for (auto& x : under) {
      try {
        if (Draw d = x.get(); d.poor < best.poor) best = std::move(d);
      } catch (...) {
        ended = std::current_exception();
      }
    }
    if (ended) std::rethrow_exception(ended);
  }
  if (!best.q.place.empty()) best.q = layout(best.size, best.other, false);
  tell(plain(best.q.f.size()) + " patches");
  return best;
}

void finish(Result& r) {
  if (r.faces <= 20000) {
    r.valid = BRepCheck_Analyzer(r.shape).IsValid();
  } else {
    r.valid = true;
    r.notes.push_back("too many surfaces for the full check of the solid: it was not run");
  }
}

}  // namespace

Repairs beforeSurfaces(const Mesh& m) {
  Repairs how;
  const Soup s = welded(m);
  BBox box;
  for (auto& p : s.v) box.add(p);
  const Edges e(s);
  // the open borders, and how long each is
  std::unordered_map<int, std::vector<int>> next;
  for (auto& [key, use] : e.at)
    if (use.size() == 1) next[int(key >> 32)].push_back(int(key & 0xffffffffu)), next[int(key & 0xffffffffu)].push_back(int(key >> 32));
  int largest = 0;
  bool open = false;
  std::unordered_map<int, char> seen;
  for (auto& [start, list] : next) {
    if (seen[start]) continue;
    std::vector<int> todo{start};
    double length = 0;
    int sides = 0;
    seen[start] = 1;
    while (!todo.empty()) {
      const int v = todo.back();
      todo.pop_back();
      for (int q : next[v]) {
        length += (s.v[size_t(q)] - s.v[size_t(v)]).length() / 2, ++sides;
        if (!seen[q]) seen[q] = 1, todo.push_back(q);
      }
    }
    if (length > box.diagonal() * 0.1) open = true;
    else largest = std::max(largest, sides / 2);
  }
  if (open) {
    how.holes = largest > 0;
    how.largestHole = largest;
  }
  return how;
}

namespace {

// The tolerance when none is given: by the size, but a dense scan is followed closer, down to about a
// twentieth of the usual length of its triangles' sides and never below a tenth of what the size alone says.
double autoTolerance(const Soup& s, double size) {
  const double bySize = niceTolerance(size);
  std::vector<double> sides;
  const size_t step = std::max<size_t>(1, s.t.size() / 20000);
  for (size_t t = 0; t < s.t.size(); t += step)
    for (int k = 0; k < 3; ++k) sides.push_back((s.v[size_t(s.t[t][size_t(k)])] - s.v[size_t(s.t[t][size_t((k + 1) % 3)])]).length());
  if (sides.empty()) return bySize;
  std::nth_element(sides.begin(), sides.begin() + std::ptrdiff_t(sides.size() / 2), sides.end());
  const double bySides = niceTolerance(sides[sides.size() / 2] * 150);  // a round figure near a twentieth of a side
  return std::clamp(bySides, bySize / 10, bySize);
}

// A dense scan has the form in its points, and can be followed far closer than the layout of its patches needs to be
// judged: down to about a two-hundredth of the usual length of its triangles' sides.
bool isScan(const Soup& s) { return s.t.size() > 50000; }
double closeTolerance(const Soup& s, double size) {
  const double usual = autoTolerance(s, size);
  return isScan(s) ? std::max(std::min(usual, usual / 10), niceTolerance(size) / 100) : usual;
}

Estimate estimateOn(const Skin& on, double tolerance, double foldAngle) {
  Estimate out;
  BBox box;
  for (auto& p : on.s.v) box.add(p);
  out.size = box.diagonal();
  out.triangles = on.s.t.size();
  const double usual = autoTolerance(on.s, out.size);
  out.tolerance = tolerance > 0 ? tolerance : closeTolerance(on.s, out.size);
  // a coarser tolerance asks for less detail, not for patches too large to lie well on the form
  out.patches = patchesFor(on, findFolds(on.s, foldAngle, shortestFold(on.s, 400)), std::min(out.tolerance, usual));
  out.control = 7;
  out.resolution = std::clamp(int(std::lround(std::sqrt(1.5 * double(on.s.t.size()) / out.patches))), 8, 32);
  return out;
}

}  // namespace

double defaultTolerance(const Mesh& m) {
  const Soup s = welded(m);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  BBox box;
  for (auto& p : s.v) box.add(p);
  return closeTolerance(s, box.diagonal());
}

Estimate estimate(const Mesh& m, double tolerance, double foldAngle) {
  const Soup s = welded(m);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  return estimateOn(Skin(s), tolerance, foldAngle);
}

double memoryFor(size_t triangles, double patches, int control) {
  const double side = std::max(control, 4);
  return 3e7 + double(triangles) * 420 + patches * side * side * 330;
}

Mesh layout(const Mesh& m, const LayoutOptions& how, const Progress& progress) {
  const Soup s = welded(m);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  const Skin on(s);
  double patches = how.patches, tolerance = how.tolerance;
  if (patches <= 0) {
    if (progress) progress("estimating");
    const Estimate e = estimateOn(on, how.tolerance, how.foldAngle);
    patches = e.patches, tolerance = e.tolerance;
  }
  FitOptions fit;
  fit.tolerance = tolerance > 0 ? tolerance : autoTolerance(on.s, on.size);
  std::shared_ptr<void> ready;
  const Quads q = bestLayout(on, findFolds(s, how.foldAngle, shortestFold(s, patches)), patches, how.follow, {}, how.patches <= 0, ready, options(fit, fit.tolerance, std::sqrt(on.area / patches)), progress).q;
  remember(q);
  return netOf(q);
}

Grid grid(const Mesh& m, const Mesh& network_, int resolution, const Progress& progress) {
  if (network_.f.empty()) throw GeometryError("there is no patch network to lay a grid on");
  for (auto& f : network_.f)
    if (!f.quad()) throw GeometryError("every patch of the network must have four sides");
  const Soup s = welded(m);
  const Skin on(s);
  if (on.s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  Grid out;
  const int asked = resolution > 0 ? std::max(resolution, 2) : estimate(m).resolution;
  // no more cells than can be shown and turned about
  const int r = std::max(2, std::min(asked, int(std::sqrt(600000.0 / double(network_.f.size())))));
  out.resolution = r;
  if (progress) progress("laying a grid of " + std::to_string(r) + " x " + std::to_string(r) + " on " + std::to_string(network_.f.size()) + " patches");
  const std::size_t each = size_t((r + 1) * (r + 1)), faces = network_.f.size();
  out.mesh.v.resize(faces * each);
  out.mesh.f.resize(faces * size_t(r * r));
  out.mesh.faceColor.assign(out.mesh.f.size(), Color{120, 170, 215});
  std::vector<char> bad(out.mesh.f.size(), 0);
  inParallel(faces, [&](std::size_t from, std::size_t to) {
    for (std::size_t f = from; f < to; ++f) {
      const auto& q = network_.f[f];
      const Vec3 c[4] = {network_.v[size_t(q.a)], network_.v[size_t(q.b)], network_.v[size_t(q.c)], network_.v[size_t(q.d)]};
      const Vec3 like = (c[2] - c[0]).cross(c[3] - c[1]).normalized();
      std::vector<int> face(each, -1);
      for (int j = 0; j <= r; ++j)
        for (int i = 0; i <= r; ++i) {
          const double u = i / double(r), v = j / double(r);
          const Vec3 p = c[0] * ((1 - u) * (1 - v)) + c[1] * (u * (1 - v)) + c[2] * (u * v) + c[3] * ((1 - u) * v);
          const std::size_t at = size_t(j * (r + 1) + i);
          out.mesh.v[f * each + at] = on.nearest(p, like, &face[at]);
        }
      for (int j = 0; j < r; ++j)
        for (int i = 0; i < r; ++i) {
          const int a = int(f * each) + j * (r + 1) + i;
          const std::size_t cell = f * size_t(r * r) + size_t(j * r + i);
          out.mesh.f[cell] = {a, a + 1, a + r + 2, a + r + 1};
          const Vec3 n = (out.mesh.v[size_t(a + r + 2)] - out.mesh.v[size_t(a)]).cross(out.mesh.v[size_t(a + r + 1)] - out.mesh.v[size_t(a + 1)]);
          const int tri = face[size_t(j * (r + 1) + i)];
          bad[cell] = tri >= 0 && n.dot(on.n[size_t(tri)]) <= 0;
        }
    }
  });
  for (std::size_t i = 0; i < bad.size(); ++i)
    if (bad[i]) ++out.tangled, out.mesh.faceColor[i] = Color{220, 50, 40};
  return out;
}

std::string Deviation::describe(double tolerance) const {
  std::ostringstream o;
  char share[16];
  std::snprintf(share, sizeof share, "%.2f", std::floor(within * 1e4) / 100);  // 100 only when it is all of them
  o << "largest " << shortNumber(max) << " mm, average " << shortNumber(mean) << " mm, " << share << "% of " << plain(points) << " points within " << shortNumber(tolerance) << " mm";
  return o.str();
}

std::string Result::summary(double tolerance) const {
  std::ostringstream o;
  o << (solid ? "solid" : "open surface") << " of " << plain(size_t(faces)) << (faces == 1 ? " surface" : " surfaces") << (valid ? "" : " (the checker finds faults)");
  if (planes + cylinders + cones + spheres + tori + freeform > 0)
    o << ": " << planes << " planes, " << cylinders << " cylinders, " << cones << " cones, " << spheres << " spheres, " << tori << " tori, " << freeform << " freeform";
  if (patches > 0) o << ", joined from " << plain(size_t(patches)) << " patches, " << plain(controlPoints) << " control points";
  o << "\n  from the mesh: " << deviation.describe(tolerance);
  o.setf(std::ios::fixed);
  if (overshoot > 0) o << "\n  farthest the surface stands off the mesh: " << shortNumber(overshoot) << " mm";
  if (patches > 0) {
    o.precision(2);
    o << "\n  borders without a kink (under 1 degree): " << (1 - kinked) * 100 << "%";
  }
  for (auto& n : notes) o << "\n  note: " << n;
  return o.str();
}

void measure(const Mesh& given, Result& r, double tolerance) {
  double over = 0;
  const Deviation d = deviation(given, r.shape, tolerance, nullptr, &over);
  if (d.points) r.deviation = d, r.overshoot = over;
}

std::vector<Band> deviationBands(const Mesh& m, const std::vector<double>& at, double tolerance) {
  const Color colors[6] = {{60, 90, 200}, {60, 170, 200}, {90, 185, 90}, {235, 205, 60}, {235, 130, 40}, {215, 40, 40}};
  const char* names[6] = {"Within a quarter", "Within half", "Within three quarters", "Near the limit", "Over", "Over twice"};
  std::vector<int> of[6];
  for (int f = 0; f < int(m.f.size()); ++f) {
    double worst = 0;
    for (int i = 0; i < m.f[size_t(f)].size(); ++i)
      if (const std::size_t v = size_t(m.f[size_t(f)][i]); v < at.size()) worst = std::max(worst, at[v] / tolerance);
    of[worst <= 0.25 ? 0 : worst <= 0.5 ? 1 : worst <= 0.75 ? 2 : worst <= 1 ? 3 : worst <= 2 ? 4 : 5].push_back(f);
  }
  std::vector<Band> out;
  for (int k = 0; k < 6; ++k)
    if (!of[k].empty()) out.push_back({mesh::compact(mesh::withFaces(m, of[k])), colors[k], names[k]});
  return out;
}

Deviation deviation(const Mesh& m, const TopoDS_Shape& shape, double tolerance, std::vector<double>* at, double* overshoot) {
  Deviation d;
  if (shape.IsNull()) return d;
  // the surfaces as fine triangles: a whole spline surface by its own cells, anything else by the kernel's mesher
  Soup s;
  std::vector<TopoDS_Face> rest, whole;
  for (TopExp_Explorer x(shape, TopAbs_FACE); x.More(); x.Next()) {
    const TopoDS_Face f = TopoDS::Face(x.Current());
    const auto spline = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f));
    bool all = false;
    if (!spline.IsNull()) {
      double u0, u1, v0, v1, a0, a1, b0, b1;
      BRepTools::UVBounds(f, u0, u1, v0, v1);
      spline->Bounds(a0, a1, b0, b1);
      const double near = 1e-6 * std::max(a1 - a0, b1 - b0);
      all = std::abs(u0 - a0) < near && std::abs(u1 - a1) < near && std::abs(v0 - b0) < near && std::abs(v1 - b1) < near && BRepTools::OuterWire(f).NbChildren() >= 4;
      // cut out of a larger one, it has holes or more wires
      int wires = 0;
      for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
      all &= wires == 1 && BRepTools::IsReallyClosed(TopoDS::Edge(TopExp_Explorer(f, TopAbs_EDGE).Current()), f) == Standard_False;
    }
    (all ? whole : rest).push_back(f);
  }
  for (auto& f : whole) {
    const auto spline = Handle(Geom_BSplineSurface)::DownCast(BRep_Tool::Surface(f));
    std::vector<double> us, vs;
    auto places = [](int cells, auto knot, std::vector<double>& out) {
      const int each = cells > 200 ? 2 : 4;
      for (int i = 1; i <= cells; ++i)
        for (int j = 0; j < each; ++j) out.push_back(knot(i) + (knot(i + 1) - knot(i)) * j / each);
      out.push_back(knot(cells + 1));
    };
    places(spline->NbUKnots() - 1, [&](int i) { return spline->UKnot(i); }, us);
    places(spline->NbVKnots() - 1, [&](int i) { return spline->VKnot(i); }, vs);
    const int base = int(s.v.size()), n = int(us.size()), k = int(vs.size());
    s.v.resize(s.v.size() + size_t(n) * size_t(k));
    inParallel(size_t(k) + 499, [&](size_t from, size_t to) {
      const GeomAdaptor_Surface g(spline);
      for (size_t j = from; j < std::min(to, size_t(k)); ++j)
        for (int i = 0; i < n; ++i) s.v[size_t(base) + j * size_t(n) + size_t(i)] = occ::toVec(g.Value(us[size_t(i)], vs[j]));
    });
    for (int j = 0; j + 1 < k; ++j)
      for (int i = 0; i + 1 < n; ++i) {
        const int q = base + j * n + i;
        s.t.push_back({q, q + 1, q + n + 1}), s.t.push_back({q, q + n + 1, q + n});
      }
  }
  for (auto& f : rest) {
    BRepMesh_IncrementalMesh(f, std::max(tolerance / 20, 1e-4), Standard_False, 0.15, Standard_True);
    TopLoc_Location loc;
    const auto tri = BRep_Tool::Triangulation(f, loc);
    if (tri.IsNull()) continue;
    const int base = int(s.v.size());
    for (int i = 1; i <= tri->NbNodes(); ++i) s.v.push_back(occ::toVec(tri->Node(i).Transformed(loc.Transformation())));
    for (int i = 1; i <= tri->NbTriangles(); ++i) {
      int a, b, c;
      tri->Triangle(i).Get(a, b, c);
      s.t.push_back({base + a - 1, base + b - 1, base + c - 1});
    }
  }
  if (s.t.empty()) return d;
  const meshtree::Tree tree(s);
  std::vector<double> dist(m.v.size(), 0);
  inParallel(m.v.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      Vec3 q;
      dist[i] = tree.nearest(m.v[i], 1e300, q);
    }
  });
  size_t in = 0;
  for (double v : dist) d.max = std::max(d.max, v), d.mean += v, d.rms += v * v, in += v <= tolerance;
  d.points = dist.size();
  if (d.points) d.mean /= double(d.points), d.rms = std::sqrt(d.rms / double(d.points)), d.within = double(in) / double(d.points);
  if (at) *at = dist;
  if (overshoot) {
    const Soup o = welded(m);
    const meshtree::Tree back(o);
    std::vector<double> far(s.v.size(), 0);
    inParallel(s.v.size(), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Vec3 q;
        far[i] = back.nearest(s.v[i], 1e300, q);
      }
    });
    *overshoot = far.empty() ? 0 : *std::max_element(far.begin(), far.end());
  }
  return d;
}

Result fit(const Mesh& m, const Mesh& network, const FitOptions& how, const Progress& progress) {
  if (how.tolerance < 0) throw GeometryError("the tolerance must be more than zero");
  if (network.f.empty()) throw GeometryError("there is no patch network to fit surfaces on");
  const Soup s = welded(m);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  const Skin on(s);
  const Folds folds = findFolds(s, how.foldAngle, shortestFold(s, double(network.f.size())));
  Quads q;
  if (const auto k = recall(network)) {
    q = *k;
    q.v = network.v;  // points may have been moved by hand
    // its folds were found with the angle it was laid with; another angle now means other lines
    if (int most = -1; true) {
      for (int l : q.line) most = std::max(most, l);
      if (most >= folds.lines()) q = quadsFrom(on, folds, network, progress);
    }
  } else {
    q = quadsFrom(on, folds, network, progress);
  }
  const SkinOptions o = options(how, how.tolerance > 0 ? how.tolerance : autoTolerance(on.s, on.size), std::sqrt(on.area / double(std::max<size_t>(q.f.size(), 1))));
  Try t = rough(on, folds, std::move(q), o, progress);
  Made r = finished(on, t, how, progress);
  if (progress) progress("checking the result");
  finish(r.r);
  return std::move(r.r);
}

bool takesScanEngine(const Mesh& m, const AutoOptions& how) {
  return how.engine == AutoOptions::Engine::New || (how.engine == AutoOptions::Engine::Auto && isScan(welded(m)));
}

Result autoSurface(const Mesh& m, const AutoOptions& how, const Progress& progress) {
  FitOptions fo = how.fit;
  const LayoutOptions& lay = how.layout;
  const auto start = std::chrono::steady_clock::now();
  if (progress) progress("estimating");
  const Soup s = welded(m);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  if (how.engine == AutoOptions::Engine::New || (how.engine == AutoOptions::Engine::Auto && isScan(s))) {
    BBox box;
    for (auto& p : s.v) box.add(p);
    return wrap::surfaces(s, how, fo.tolerance > 0 ? fo.tolerance : closeTolerance(s, box.diagonal()), progress);
  }
  const Skin on(s);
  const Estimate e = estimateOn(on, fo.tolerance, lay.foldAngle);
  fo.tolerance = e.tolerance;
  // On a scan followed closely the patches are still judged by the usual tolerance for its size (by the close one
  // every patch looks poor, and layout after layout is tried to no end), and smoothing counts for far less.
  const double judged = isScan(s) ? std::max(e.tolerance, autoTolerance(s, on.size)) : e.tolerance;
  const double usualFairness = fo.fairness;
  if (e.tolerance < judged) fo.fairness /= 6;
  double patches = lay.patches > 0 ? lay.patches : e.patches;
  if (how.maxPatches > 0) patches = std::min<double>(patches, how.maxPatches);
  if (progress) progress("tolerance " + shortNumber(e.tolerance) + " mm, starting with about " + plain(size_t(patches)) + " patches");
  // As few patches as will do. A layout is judged in broad strokes first. Where patches fold over,
  // there is not enough room for them, and the next one has smaller patches there and nowhere else.
  SkinOptions o = options(fo, e.tolerance, std::sqrt(on.area / std::max(patches, 1.0)));
  o.judged = judged, o.broad = usualFairness;
  std::vector<std::vector<std::pair<Vec3, double>>> tight;
  auto room = [&](double n) {
    if (how.maxPatches > 0 && n > how.maxPatches) return false;
    return n < double(s.t.size()) / 4 && memoryFor(s.t.size(), n, o.cells + 3) < o.memory;
  };
  const Folds folds = findFolds(s, lay.foldAngle, shortestFold(s, patches));
  std::shared_ptr<void> ready;
  Draw like{{}, 1, 0, 0};
  auto lay_ = [&](const Progress& progress) {
    Draw best = bestLayout(on, folds, patches, lay.follow, tight, how.maxPatches <= 0, ready, o, progress, like);
    like = {{}, best.size, best.other, best.poor};
    Try t = rough(on, folds, std::move(best.q), o, progress);
    t.poor = best.poor;
    return t;
  };
  Try pick = lay_(progress);
  const double first = double(pick.q.f.size());
  auto price = [&](const Try& t) { return 50 * t.folded * double(t.q.f.size()) / first + 1.5 * std::log2(std::max(double(t.q.f.size()) / first, 1.0)); };
  double cost = price(pick);
  std::vector<std::pair<Vec3, double>> spots = pick.spots;
  // A few among very many are smoothed out at the end: a new layout would only spoil others in their place.
  for (int tries = 1, idle = 0; tries < 6 && idle < 2 && double(spots.size()) > 0.005 * double(pick.q.f.size()); ++tries) {
    if (!room(double(pick.q.f.size()) + 4.0 * double(spots.size()))) break;
    if (progress) progress(std::to_string(spots.size()) + " patches fold over: smaller ones there");
    tight.push_back(spots);
    Try next = lay_(progress);
    if (next.q.f.size() > 5 * pick.q.f.size() / 2) break;
    spots = next.spots;
    if (const double c = price(next); c < cost) cost = c, pick = std::move(next), idle = 0;
    else ++idle;
  }
  Made best = finished(on, pick, fo, progress);
  // What is still wrong when all is done has another go or two, for as long as that is worth: not
  // much more time than the work has taken as it is.
  const auto taken = std::chrono::steady_clock::now() - start;
  const auto end = start + std::max<std::chrono::steady_clock::duration>(3 * taken, std::chrono::seconds(20));
  const double asked = patches, few = std::max(best.r.faces, 1), dearer = 1.5;  // to have twice the surfaces
  struct Settled {};
  const Progress tell = [&](const std::string& what) {
    if (how.enough && how.enough()) throw Settled{};
    if (progress) progress(what.empty() ? what : kBettering + what);  // an empty word only asks whether to go on
  };
  try {
    for (int go = 0, idle = 0; go < 6 && idle < 2 && !best.full && best.score > (pick.spots.empty() ? 2 : 0.3) && std::chrono::steady_clock::now() < end; ++go) {
      // Mending just the bad places has been tried: what is laid round them must fit in with the rest, and
      // comes out worse than a fresh layout does. Patches a little smaller all over cost few surfaces.
      // few surfaces count too, and once more of them would cost more than all that is still wrong, that's it
      if (dearer * std::log2(std::pow(1.3, go + 1)) > best.score) break;
      patches = asked * std::pow(1.3, go + 1);
      ready.reset(), like = {{}, 1, 0, 0};
      if (!room(double(pick.q.f.size()) * 1.3)) break;
      tell(pick.spots.empty() ? "not close enough yet, another go with smaller patches" : std::to_string(pick.spots.size()) + " patches are not right yet, another go with smaller ones");
      Try next = lay_(tell);
      ++idle;
      if (next.poor > 2 * pick.poor + 4) continue;  // no better will come of it
      Made now = finished(on, next, fo, tell);
      now.score += dearer * std::max(0.0, std::log2(double(now.r.faces) / few));
      if (now.score + 0.02 < best.score) idle = 0, best = std::move(now), pick = std::move(next);
    }
  } catch (const Settled&) {
  }
  // Following closely can leave a patch or two running through itself where the form is tight. On a mesh small
  // enough for it to be quick, the same layout is fitted once more, calmer, and kept if nothing of the sort is left.
  if (fo.fairness < 1 && (best.r.folded || best.r.crossing) && s.t.size() < 100000 && !(how.enough && how.enough())) {
    FitOptions calm = fo;
    calm.fairness = 1;
    SkinOptions co = options(calm, e.tolerance, std::sqrt(on.area / std::max(asked, 1.0)));
    co.judged = judged;
    Try again = rough(on, folds, pick.q, co, progress);
    again.poor = pick.poor;
    Made now = finished(on, again, calm, progress);
    if (now.r.folded + now.r.crossing < best.r.folded + best.r.crossing && now.r.deviation.within >= std::min(best.r.deviation.within, 0.98)) best = std::move(now);
  }
  if (how.maxPatches > 0 && patches >= how.maxPatches && best.score > 2) best.r.notes.push_back("stopped at the most patches allowed; raise it (0 = no limit) to go closer");
  if (progress) progress("checking the result");
  finish(best.r);
  return std::move(best.r);
}

}  // namespace ak::reverse
