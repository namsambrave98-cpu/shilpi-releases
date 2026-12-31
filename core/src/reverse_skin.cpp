// The skin: bicubic B-spline patches over a four-sided layout.
//
// Across an ordinary border the patches share their control points the way one spline surface
// does, so position, slope and curvature all run through (C2) and there is nothing to match up
// afterwards. Along a fold or an open border the line itself is a spline that both sides end on.
// Where other than four patches meet, a last step moves the control points beside the borders by
// the least that makes the slopes agree there (G1), after Peters' "Patching Catmull-Clark meshes"
// (2000), solved for all of them at once.
//
// It starts coarse. Patches that miss the mesh by more than the tolerance get cells half the size,
// and only those: the finer part is added so that it dies away with slope and curvature before it
// reaches a patch that stays coarse. So detail costs memory only where there is detail, and there
// is no number of control points at which it has to stop.
#include "reverse_skin.hpp"

#include "reverse_spline.hpp"
#include <set>
namespace ak::reverse {

using std::size_t;

namespace {

inline std::array<float, 3> small(const Vec3& a) { return {float(a.x), float(a.y), float(a.z)}; }

using Mix = std::vector<std::pair<int, double>>;
Mix sum(const Mix& a, double x, const Mix& b, double y) {
  Mix m;
  for (auto [i, w] : a) m.push_back({i, w * x});
  for (auto [i, w] : b) m.push_back({i, w * y});
  std::sort(m.begin(), m.end());
  Mix out;
  for (auto [i, w] : m) {
    if (!out.empty() && out.back().first == i) out.back().second += w;
    else out.push_back({i, w});
  }
  return out;
}

}  // namespace

// ---- the net ---------------------------------------------------------------------------------------

SplineSkin::SplineSkin(const Quads& q) : v(q.v), corner_(q.corner) {
  std::unordered_map<std::uint64_t, int> at;
  at.reserve(q.f.size() * 3);
  f.resize(q.f.size());
  facesAt_.resize(v.size()), edgesAt_.resize(v.size());
  for (int i = 0; i < int(q.f.size()); ++i) {
    Face& p = f[size_t(i)];
    p.corner = q.f[size_t(i)];
    for (int k = 0; k < 4; ++k) {
      const int a = p.corner[size_t(k)], b = p.corner[size_t((k + 1) % 4)];
      auto [it, fresh] = at.try_emplace(edgeKey(a, b), int(e.size()));
      if (fresh) {
        Edge x;
        x.a = a, x.b = b;
        if (auto l = q.fold.find(edgeKey(a, b)); l != q.fold.end()) x.line = l->second, x.sharp = true;
        edgesAt_[size_t(a)].push_back(int(e.size())), edgesAt_[size_t(b)].push_back(int(e.size()));
        e.push_back(x);
      }
      Edge& x = e[size_t(it->second)];
      p.edge[size_t(k)] = it->second, p.forward[size_t(k)] = x.a == a;
      const int side = x.face[0] < 0 ? 0 : 1;
      if (side == 1 && x.face[1] >= 0) throw GeometryError("three patches meet along one border; mend the mesh first (MeshDoctor)");
      x.face[side] = i, x.side[side] = k;
      facesAt_[size_t(a)].push_back(i);
    }
  }
  for (auto& x : e)
    if (x.face[1] < 0) x.sharp = true;
}

Vec3 SplineSkin::eval(int face, double u, double w, Vec3* du, Vec3* dv) const {
  const Face& p = f[size_t(face)];
  const Basis a = basis(u, p.k), b = basis(w, p.k);
  Vec3 at, pu, pv;
  for (int j = 0; j < 4; ++j) {
    const Vec3* row = &p.c[size_t((b.first + j) * (p.k + 3) + a.first)];
    const Vec3 r = row[0] * a.v[0] + row[1] * a.v[1] + row[2] * a.v[2] + row[3] * a.v[3];
    at += r * b.v[j];
    if (du) {
      pu += (row[0] * a.d[0] + row[1] * a.d[1] + row[2] * a.d[2] + row[3] * a.d[3]) * b.v[j];
      pv += r * b.d[j];
    }
  }
  if (du) *du = pu, *dv = pv;
  return at;
}

// ---- a set of patches with cells of one size --------------------------------------------------------

// Control points are numbered once each: the corners, then the sides, then the insides. What may
// move are the unknowns `x`; every control point is a mix of a few of them.
struct SplineSkin::Stage {
  const SplineSkin& s;
  int k, n;                                 // cells and control points along a side
  std::vector<int> faces;                   // the patches in it
  std::vector<int> slot, eslot, vslot;      // of each patch, side and corner of the net; -1 = not in it
  std::vector<int> edges, corners;
  int points = 0, unknowns = 0;
  std::vector<int> start, col;              // control point -> unknowns
  std::vector<float> val;
  std::vector<char> held;                   // unknowns that must stay: they reach a patch outside

  Stage(const SplineSkin& skin, std::vector<int> which, int cells) : s(skin), k(cells), n(cells + 3), faces(std::move(which)) {
    slot.assign(s.f.size(), -1), eslot.assign(s.e.size(), -1), vslot.assign(s.v.size(), -1);
    for (int i = 0; i < int(faces.size()); ++i) {
      slot[size_t(faces[size_t(i)])] = i;
      for (int j = 0; j < 4; ++j) {
        int& a = eslot[size_t(s.f[size_t(faces[size_t(i)])].edge[size_t(j)])];
        if (a < 0) a = int(edges.size()), edges.push_back(s.f[size_t(faces[size_t(i)])].edge[size_t(j)]);
        int& b = vslot[size_t(s.f[size_t(faces[size_t(i)])].corner[size_t(j)])];
        if (b < 0) b = int(corners.size()), corners.push_back(s.f[size_t(faces[size_t(i)])].corner[size_t(j)]);
      }
    }
    const size_t all = corners.size() + edges.size() * size_t(n - 2) + faces.size() * size_t(n - 2) * size_t(n - 2);
    if (all > 700000000u) throw GeometryError("this needs more control points than can be numbered; use a larger tolerance or fewer patches");
    points = int(all);
  }
  int edgePoint(int es, int j) const {  // j = 0 .. n-1 along the side
    const Edge& x = s.e[size_t(edges[size_t(es)])];
    if (j == 0) return vslot[size_t(x.a)];
    if (j == n - 1) return vslot[size_t(x.b)];
    return int(corners.size()) + es * (n - 2) + j - 1;
  }
  int id(int fs, int i, int j) const {
    const Face& p = s.f[size_t(faces[size_t(fs)])];
    auto side = [&](int q, int t) { return edgePoint(eslot[size_t(p.edge[size_t(q)])], p.forward[size_t(q)] ? t : n - 1 - t); };
    if (j == 0) return side(0, i);
    if (i == n - 1) return side(1, j);
    if (j == n - 1) return side(2, n - 1 - i);
    if (i == 0) return side(3, n - 1 - j);
    return int(corners.size()) + int(edges.size()) * (n - 2) + fs * (n - 2) * (n - 2) + (j - 1) * (n - 2) + i - 1;
  }
  // the control point `deep` rows inside side q, t places along it from corner q
  int inner(int fs, int q, int t, int deep = 1) const {
    switch (q) {
      case 0: return id(fs, t, deep);
      case 1: return id(fs, n - 1 - deep, t);
      case 2: return id(fs, n - 1 - t, n - 1 - deep);
      default: return id(fs, deep, n - 1 - t);
    }
  }
  // beside an edge, t along the edge's own direction
  int beside(int es, int side, int t, int deep = 1) const {
    const Edge& x = s.e[size_t(edges[size_t(es)])];
    const int face = x.face[side], q = x.side[side];
    return inner(slot[size_t(face)], q, s.f[size_t(face)].forward[size_t(q)] ? t : n - 1 - t, deep);
  }
  bool whole(int es) const {  // both sides are in this set
    const Edge& x = s.e[size_t(edges[size_t(es)])];
    return x.face[1] >= 0 && slot[size_t(x.face[0])] >= 0 && slot[size_t(x.face[1])] >= 0;
  }
  bool mixed(int es) const {
    const Edge& x = s.e[size_t(edges[size_t(es)])];
    return x.face[1] >= 0 && (slot[size_t(x.face[0])] < 0 || slot[size_t(x.face[1])] < 0);
  }

  // A corner that a fold runs straight through: its line, and the row beside it, go on smoothly.
  bool through(int vert) const {
    if (s.corner_[size_t(vert)]) return false;
    int sharp = 0;
    for (int q : s.edgesAt_[size_t(vert)]) sharp += s.e[size_t(q)].sharp;
    return sharp == 2;
  }

  void bind() {
    std::vector<Mix> mix(corners.size() + edges.size() * size_t(n - 2));  // corners and sides; the insides follow
    std::vector<Mix> ring;                                                // the outer rows of the insides
    unknowns = 0;
    const int m = k - 1;  // unknowns between two corners
    std::vector<int> inside(faces.size()), onEdge(edges.size(), -1), onVert(corners.size(), -1);
    std::vector<std::array<int, 2>> beside_(edges.size(), {-1, -1});
    for (auto& q : inside) q = unknowns, unknowns += m * m;
    for (size_t i = 0; i < edges.size(); ++i) {
      onEdge[i] = unknowns, unknowns += m;
      const Edge& x = s.e[size_t(edges[i])];
      if (x.sharp)
        for (int j = 0; j < 2; ++j)
          if (x.face[j] >= 0 && slot[size_t(x.face[j])] >= 0) beside_[i][size_t(j)] = unknowns, unknowns += m;
    }
    for (auto& q : onVert) q = unknowns++;
    auto one = [](int i) { return Mix{{i, 1.0}}; };
    std::vector<char> thru(corners.size(), 0), folded(corners.size(), 0);
    for (size_t i = 0; i < corners.size(); ++i) {
      for (int q : s.edgesAt_[size_t(corners[i])]) folded[i] |= s.e[size_t(q)].sharp;
      thru[i] = folded[i] && through(corners[i]);
    }
    // the unknown j (1..k-1) of an edge, counted from its end `vert`
    auto fromEnd = [&](int base, int es, int vert, int j) { return base + (s.e[size_t(edges[size_t(es)])].a == vert ? j - 1 : k - 1 - j); };

    // ---- the control point nearest each corner of each patch
    std::vector<std::array<Mix, 4>> near(faces.size());
    std::unordered_map<std::uint64_t, int> rowAt;  // corner and patch side of a fold -> unknown of the row beside it
    auto faceUnknown = [&](int fs, int i, int j) { return inside[size_t(fs)] + (j - 1) * m + i - 1; };
    for (int fs = 0; fs < int(faces.size()); ++fs) {
      const Face& p = s.f[size_t(faces[size_t(fs)])];
      for (int q = 0; q < 4; ++q) {
        const int vert = p.corner[size_t(q)], vs = vslot[size_t(vert)];
        const int e1 = eslot[size_t(p.edge[size_t(q)])], e2 = eslot[size_t(p.edge[size_t((q + 3) % 4)])];
        const bool s1 = s.e[size_t(edges[size_t(e1)])].sharp, s2 = s.e[size_t(edges[size_t(e2)])].sharp;
        const int fi = q == 0 || q == 3 ? 1 : k - 1, fj = q < 2 ? 1 : k - 1;
        if (!folded[size_t(vs)]) {
          Mix a = sum(one(onVert[size_t(vs)]), 4 / 9., one(faceUnknown(fs, fi, fj)), 1 / 9.);
          a = sum(a, 1, one(fromEnd(onEdge[size_t(e1)], e1, vert, 1)), 2 / 9.);
          near[size_t(fs)][size_t(q)] = sum(a, 1, one(fromEnd(onEdge[size_t(e2)], e2, vert, 1)), 2 / 9.);
          continue;
        }
        if (thru[size_t(vs)] && s1 != s2) {
          // is the patch across the smooth side also beside the fold? then the row runs on
          const int smoothE = s1 ? e2 : e1, sharpE = s1 ? e1 : e2;
          const Edge& x = s.e[size_t(edges[size_t(smoothE)])];
          const int g = x.face[0] == faces[size_t(fs)] ? x.face[1] : x.face[0];
          int other = -1;
          if (g >= 0)
            for (int i = 0; i < 4; ++i)
              if (s.f[size_t(g)].corner[size_t(i)] == vert)
                for (int h : {s.f[size_t(g)].edge[size_t(i)], s.f[size_t(g)].edge[size_t((i + 3) % 4)]})
                  if (h != edges[size_t(smoothE)] && s.e[size_t(h)].sharp) other = h;
          if (other >= 0) {
            auto [it, fresh] = rowAt.try_emplace((std::uint64_t(vs) << 32) | std::uint32_t(smoothE), unknowns);
            if (fresh) ++unknowns;
            const Edge& y = s.e[size_t(edges[size_t(sharpE)])];
            const int side = y.face[0] == faces[size_t(fs)] && (y.face[1] != y.face[0] || y.side[0] == (s1 ? q : (q + 3) % 4)) ? 0 : 1;
            near[size_t(fs)][size_t(q)] = sum(one(it->second), 2 / 3., one(fromEnd(beside_[size_t(sharpE)][size_t(side)], sharpE, vert, 1)), 1 / 3.);
            continue;
          }
        }
        near[size_t(fs)][size_t(q)] = one(unknowns++);
      }
    }
    // ---- the row beside each side of each patch
    auto rowMix = [&](int fs, int q, int t) -> Mix {  // t = 1 .. n-2 from corner q
      if (t == 1) return near[size_t(fs)][size_t(q)];
      if (t == n - 2) return near[size_t(fs)][size_t((q + 1) % 4)];
      const Face& p = s.f[size_t(faces[size_t(fs)])];
      const int es = eslot[size_t(p.edge[size_t(q)])], j = p.forward[size_t(q)] ? t - 1 : k - (t - 1);
      const Edge& x = s.e[size_t(edges[size_t(es)])];
      if (x.sharp) return one(beside_[size_t(es)][size_t(x.face[0] == faces[size_t(fs)] && x.side[0] == q ? 0 : 1)] + j - 1);
      const int i = t - 1;
      const int fu = q == 0 ? faceUnknown(fs, i, 1) : q == 1 ? faceUnknown(fs, k - 1, i) : q == 2 ? faceUnknown(fs, k - i, k - 1) : faceUnknown(fs, 1, k - i);
      return sum(one(onEdge[size_t(es)] + j - 1), 2 / 3., one(fu), 1 / 3.);
    };
    // ---- the sides
    for (int es = 0; es < int(edges.size()); ++es) {
      const Edge& x = s.e[size_t(edges[size_t(es)])];
      for (int t = 1; t <= n - 2; ++t) {
        Mix& out = mix[size_t(edgePoint(es, t))];
        if (x.sharp) {
          if (t > 1 && t < n - 2) {
            out = one(onEdge[size_t(es)] + t - 2);
            continue;
          }
          const int vert = t == 1 ? x.a : x.b, vs = vslot[size_t(vert)];
          if (thru[size_t(vs)]) out = sum(one(onVert[size_t(vs)]), 2 / 3., one(fromEnd(onEdge[size_t(es)], es, vert, 1)), 1 / 3.);
          else out = one(unknowns++);
          continue;
        }
        Mix a;
        int c = 0;
        for (int j = 0; j < 2; ++j) {
          if (slot[size_t(x.face[j])] < 0) continue;
          const int q = x.side[j];
          a = sum(a, 1, rowMix(slot[size_t(x.face[j])], q, s.f[size_t(x.face[j])].forward[size_t(q)] ? t : n - 1 - t), 1);
          ++c;
        }
        out = sum(a, 1.0 / c, {}, 0);
      }
    }
    // ---- the corners
    for (int vs = 0; vs < int(corners.size()); ++vs) {
      Mix& out = mix[size_t(vs)];
      const int vert = corners[size_t(vs)];
      if (folded[size_t(vs)]) {
        out = one(onVert[size_t(vs)]);
        if (thru[size_t(vs)]) {
          out = sum(out, 4 / 6., {}, 0);
          for (int q : s.edgesAt_[size_t(vert)])
            if (s.e[size_t(q)].sharp) {
              if (eslot[size_t(q)] >= 0) out = sum(out, 1, one(fromEnd(onEdge[size_t(eslot[size_t(q)])], eslot[size_t(q)], vert, 1)), 1 / 6.);
              else out = sum(out, 1, one(onVert[size_t(vs)]), 1 / 6.);  // held anyway
            }
        }
        continue;
      }
      int c = 0;
      for (int g : s.facesAt_[size_t(vert)]) {
        if (slot[size_t(g)] < 0) continue;
        for (int q = 0; q < 4; ++q)
          if (s.f[size_t(g)].corner[size_t(q)] == vert) out = sum(out, 1, near[size_t(slot[size_t(g)])][size_t(q)], 1), ++c;
      }
      out = sum(out, 1.0 / std::max(c, 1), {}, 0);
    }
    // ---- everything in one list
    start.assign(1, 0), col.clear(), val.clear();
    start.reserve(size_t(points) + 1);
    auto put = [&](const Mix& a) {
      for (auto [i, w] : a)
        if (w != 0) col.push_back(i), val.push_back(float(w));
      start.push_back(int(col.size()));
    };
    for (auto& a : mix) put(a);
    for (int fs = 0; fs < int(faces.size()); ++fs)
      for (int j = 1; j <= n - 2; ++j)
        for (int i = 1; i <= n - 2; ++i) {
          if (i > 1 && i < n - 2 && j > 1 && j < n - 2) {
            col.push_back(faceUnknown(fs, i - 1, j - 1)), val.push_back(1), start.push_back(int(col.size()));
          } else if (j == 1) {
            put(rowMix(fs, 0, i));
          } else if (i == n - 2) {
            put(rowMix(fs, 1, j));
          } else if (j == n - 2) {
            put(rowMix(fs, 2, n - 1 - i));
          } else {
            put(rowMix(fs, 3, n - 1 - j));
          }
        }
    // ---- what would move a patch outside the set stays
    held.assign(size_t(unknowns), 0);
    auto hold = [&](int point) {
      for (int i = start[size_t(point)]; i < start[size_t(point) + 1]; ++i) held[size_t(col[size_t(i)])] = 1;
    };
    for (int es = 0; es < int(edges.size()); ++es)
      if (mixed(es))
        for (int t = 0; t < n; ++t) hold(edgePoint(es, t));
    for (int vs = 0; vs < int(corners.size()); ++vs)
      for (int g : s.facesAt_[size_t(corners[size_t(vs)])])
        if (slot[size_t(g)] < 0) hold(vs);
  }

  void gather(std::vector<Vec3>& c) const {
    c.assign(size_t(points), {});
    for (int fs = 0; fs < int(faces.size()); ++fs) {
      const Face& p = s.f[size_t(faces[size_t(fs)])];
      for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) c[size_t(id(fs, i, j))] = p.at(i, j);
    }
  }
};

// ---- samples ------------------------------------------------------------------------------------------

void SplineSkin::sort() {
  from_.assign(f.size() + 1, 0);
  for (auto& q : s_) ++from_[size_t(q.face) + 1];
  for (size_t i = 0; i < f.size(); ++i) from_[i + 1] += from_[i];
  std::vector<int> next(from_.begin(), from_.end() - 1);
  // in place, one ring of moves after another
  for (size_t p = 0; p < f.size(); ++p)
    while (next[p] < from_[p + 1]) {
      Sample& q = s_[size_t(next[p])];
      if (size_t(q.face) == p) {
        ++next[p];
        continue;
      }
      std::swap(q, s_[size_t(next[size_t(q.face)]++)]);
    }
}

// From a place on the skin to the one nearest the sample's point, over the borders where the
// patches run on, but not over folds.
void SplineSkin::walk(Sample& q, bool cross) const {
  if (q.rim == 4) return;  // a corner's own place
  if (q.rim >= 0) {
    // along the fold, on to its next stretch where it runs through a corner
    int face = q.face, k = q.rim, hops = 0;
    double t = k == 0 ? q.u : k == 1 ? q.v : k == 2 ? 1 - q.u : 1 - q.v;
    double was = 1e300;
    for (int it = 0; it < 12; ++it) {
      const UV p = onSide(k, t);
      Vec3 du, dv;
      const Vec3 r = q.to - eval(face, p.u, p.v, &du, &dv);
      const double now = r.length();
      if (now < was) was = now, q.face = face, q.rim = (signed char)k, q.u = float(p.u), q.v = float(p.v);
      else if (it && !hops) break;
      const Vec3 d = k == 0 ? du : k == 1 ? dv : k == 2 ? -du : -dv;
      const double g = d.dot(d);
      if (g <= 1e-30) break;
      const double step = std::clamp(r.dot(d) / g, -0.35, 0.35);
      double next = t + step;
      if (cross && hops < 4 && ((t < 1e-6 && next < 0) || (t > 1 - 1e-6 && next > 1))) {
        const Face& p0 = f[size_t(face)];
        const int here = p0.edge[size_t(k)], c = p0.corner[size_t(next < 0 ? k : (k + 1) % 4)];
        int on = -1;
        if (!corner_[size_t(c)])
          for (int x : edgesAt_[size_t(c)])
            if (x != here && e[size_t(x)].line >= 0 && e[size_t(x)].line == e[size_t(here)].line) on = x;
        if (on < 0) break;
        const Edge& x = e[size_t(on)];
        face = x.face[0], k = x.side[0];
        t = f[size_t(face)].corner[size_t(k)] == c ? 0.01 : 0.99;
        ++hops;
        continue;
      }
      next = std::clamp(next, 0.0, 1.0);
      if (next == t) break;
      t = next;
    }
    return;
  }
  int face = q.face;
  double u = q.u, w = q.v, was = 1e300;
  int hops = 0;
  for (int it = 0; it < 14; ++it) {
    Vec3 du, dv;
    const Vec3 r = q.to - eval(face, u, w, &du, &dv);
    const double now = r.length();
    if (now < was) was = now, q.face = face, q.u = float(u), q.v = float(w);
    else if (it > 3 && hops == 0) break;
    const double a = du.dot(du), b = du.dot(dv), c = dv.dot(dv), h = a * c - b * b;
    if (h <= 1e-9 * a * c || h <= 0) break;
    double su = (c * r.dot(du) - b * r.dot(dv)) / h, sv = (a * r.dot(dv) - b * r.dot(du)) / h;
    const double big = std::max(std::abs(su), std::abs(sv)), lim = 0.35;
    if (big > lim) su *= lim / big, sv *= lim / big;
    double nu = u + su, nv = w + sv;
    // the first side it would pass
    int k = -1;
    double when = 1;
    auto passes = [&](int side, double gone) {
      if (gone < when) when = gone, k = side;
    };
    if (nu < 0 && su < 0) passes(3, (0 - u) / su);
    if (nu > 1 && su > 0) passes(1, (1 - u) / su);
    if (nv < 0 && sv < 0) passes(0, (0 - w) / sv);
    if (nv > 1 && sv > 0) passes(2, (1 - w) / sv);
    if (k >= 0 && cross && hops < 8) {
      const Edge& x = e[size_t(f[size_t(face)].edge[size_t(k)])];
      if (!x.sharp) {
        const double cu = std::clamp(u + su * when, 0.0, 1.0), cv = std::clamp(w + sv * when, 0.0, 1.0);
        double t = k == 0 ? cu : k == 1 ? cv : k == 2 ? 1 - cu : 1 - cv;
        if (!f[size_t(face)].forward[size_t(k)]) t = 1 - t;
        const int s = x.face[0] == face && x.side[0] == k ? 1 : 0;
        const int g = x.face[s], l = x.side[s];
        const UV p = onSide(l, f[size_t(g)].forward[size_t(l)] ? t : 1 - t, 0.02);
        face = g, u = p.u, w = p.v, ++hops;
        continue;
      }
    }
    nu = std::clamp(nu, 0.0, 1.0), nv = std::clamp(nv, 0.0, 1.0);
    if (std::abs(nu - u) + std::abs(nv - w) < 1e-6) break;
    u = nu, w = nv;
  }
}

// A place on patch `other`, said in the measures of patch `face`, which it lies beside or one
// further on; no way leads over a fold. Two patches can meet along more than one side: it is said the way
// that brings it nearest to `to`.
bool SplineSkin::seenFrom(int face, int other, double& u, double& w, const UV& to) const {
  if (face < 0 || other < 0) return false;  // a point that has no place on any patch is seen from none
  if (face == other) return true;
  auto over = [&](int to, int k, double& a, double& b) {  // from the patch across side k of `to` into `to`
    const int x = f[size_t(to)].edge[size_t(k)];
    const Edge& q = e[size_t(x)];
    const int s = q.face[0] == to && q.side[0] == k ? 1 : 0;
    double t, in;
    switch (q.side[s]) {
      case 0: t = a, in = b; break;
      case 1: t = b, in = 1 - a; break;
      case 2: t = 1 - a, in = 1 - b; break;
      default: t = 1 - b, in = a;
    }
    if (f[size_t(to)].forward[size_t(k)] != f[size_t(q.face[s])].forward[size_t(q.side[s])]) t = 1 - t;
    const UV p = onSide(k, t, -in);
    a = p.u, b = p.v;
  };
  auto beside = [&](int to, int k) {
    const Edge& q = e[size_t(f[size_t(to)].edge[size_t(k)])];
    if (q.sharp) return -1;
    return q.face[0] == to && q.side[0] == k ? q.face[1] : q.face[0];
  };
  double least = 1e300;
  UV best{u, w};
  auto say = [&](double a, double b) {
    if (const double d = (a - to.u) * (a - to.u) + (b - to.v) * (b - to.v); d < least) least = d, best = {a, b};
  };
  int next[4];
  for (int k = 0; k < 4; ++k)
    if ((next[k] = beside(face, k)) == other) {
      double a = u, b = w;
      over(face, k, a, b), say(a, b);
    }
  if (least == 1e300)
    for (int k = 0; k < 4; ++k)
      for (int l = 0; l < 4 && next[k] >= 0; ++l)
        if (beside(next[k], l) == other) {
          double a = u, b = w;
          over(next[k], l, a, b), over(face, k, a, b), say(a, b);
        }
  u = best.u, w = best.v;
  return least < 1e300;
}

// The same for a point of the mesh, which on a fold has two places. A corner where folds meet belongs to more
// patches than that, and is found by the corner itself.
bool SplineSkin::sees(int face, const std::array<Quads::Spot, 2>& point, const UV& to, UV& at) const {
  int corner = -1;
  for (auto& s : point) {
    if (s.face < 0) continue;
    at = {s.u, s.v};
    if (seenFrom(face, s.face, at.u, at.v, to)) return true;
    const bool u0 = s.u < 1e-4f, u1 = s.u > 1 - 1e-4f, v0 = s.v < 1e-4f, v1 = s.v > 1 - 1e-4f;
    if ((u0 || u1) && (v0 || v1)) corner = f[size_t(s.face)].corner[v0 ? (u0 ? 0 : 1) : (u0 ? 3 : 2)];
  }
  if (corner < 0) return false;
  double least = 1e300;
  for (int g : facesAt_[size_t(corner)])
    for (int k = 0; k < 4; ++k) {
      if (f[size_t(g)].corner[size_t(k)] != corner) continue;
      UV p{double(k == 1 || k == 2), double(k > 1)};
      if (!seenFrom(face, g, p.u, p.v, to)) continue;
      if (const double d = (p.u - to.u) * (p.u - to.u) + (p.v - to.v) * (p.v - to.v); d < least) least = d, at = p;
    }
  return least < 1e300;
}

// A place beyond a patch's sides goes to the patch it is on.
void SplineSkin::settle(int& face, double& u, double& w) const {
  for (int hop = 0; hop < 6; ++hop) {
    const double out[4] = {-w, u - 1, w - 1, -u};
    int k = 0;
    for (int i = 1; i < 4; ++i)
      if (out[i] > out[k]) k = i;
    if (out[k] <= 0) return;
    const Edge& q = e[size_t(f[size_t(face)].edge[size_t(k)])];
    if (q.sharp) break;
    const double t = k == 0 ? u : k == 1 ? w : k == 2 ? 1 - u : 1 - w;
    const int s = q.face[0] == face && q.side[0] == k ? 1 : 0;
    const int g = q.face[s], l = q.side[s];
    const UV p = onSide(l, f[size_t(face)].forward[size_t(k)] != f[size_t(g)].forward[size_t(l)] ? 1 - t : t, out[k]);
    face = g, u = p.u, w = p.v;
  }
  u = std::clamp(u, 0.0, 1.0), w = std::clamp(w, 0.0, 1.0);
}

// Every point of the even mesh to the middle of its neighbours, over and over: the places spread
// evenly over the patches, and even a spike that one patch has to cover lies open on it, with no
// two points in one place. Points on folds stay where they are, seen from either side.
SplineSkin::Places SplineSkin::relax(const Quads& q, const Places& onFold) {
  const size_t n = q.place.size();
  std::vector<std::array<Quads::Spot, 2>> at = onFold;
  std::vector<std::vector<int>> near(n);
  for (auto& t : q.even)
    for (int i = 0; i < 3; ++i) {
      near[size_t(t[size_t(i)])].push_back(t[size_t((i + 1) % 3)]);
      near[size_t(t[size_t(i)])].push_back(t[size_t((i + 2) % 3)]);
    }
  const auto left = [&] {  // where the collapse of the triangles left them: in good order, but unevenly spread
    auto out = onFold;
    for (size_t i = 0; i < n; ++i)
      if (q.line[i] < 0) out[i][0] = q.spot[i];
    return out;
  }();
  inParallel(n, [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      if (q.line[i] >= 0) continue;
      Sample s{q.spot[i].face, q.spot[i].u, q.spot[i].v, 1, -1, -1, 1, q.place[i], {0, 0, 0}};
      walk(s, true);
      at[i][0] = {s.face, s.u, s.v};
    }
  });
  auto even = [&](std::vector<std::array<Quads::Spot, 2>>& spots, int passes) {
    std::vector<std::array<Quads::Spot, 2>> next = spots;
    for (int it = 0; it < passes; ++it) {
      inParallel(n, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
          if (q.line[i] >= 0) continue;
          const Quads::Spot& me = spots[i][0];
          double u = 0, w = 0;
          int c = 0;
          for (int j : near[i])
            if (UV a; sees(me.face, spots[size_t(j)], {me.u, me.v}, a)) u += a.u, w += a.v, ++c;
          if (!c) continue;
          int face = me.face;
          u = 0.3 * me.u + 0.7 * u / c, w = 0.3 * me.v + 0.7 * w / c;
          settle(face, u, w);
          next[i][0] = {face, float(u), float(w)};
        }
      });
      spots.swap(next);
    }
  };
  // how many triangles of each patch are turned over on it, or torn apart
  auto wrong = [&](const std::vector<std::array<Quads::Spot, 2>>& spots) {
    std::vector<int> count(f.size(), 0);
    for (auto& t : q.even) {
      if (q.line[size_t(t[0])] >= 0 || q.line[size_t(t[1])] >= 0 || q.line[size_t(t[2])] >= 0) continue;
      const Quads::Spot &a = spots[size_t(t[0])][0], &b = spots[size_t(t[1])][0], &c = spots[size_t(t[2])][0];
      if (a.face < 0) continue;
      double bu = b.u, bv = b.v, cu = c.u, cv = c.v;
      if (!seenFrom(a.face, b.face, bu, bv, {a.u, a.v}) || !seenFrom(a.face, c.face, cu, cv, {a.u, a.v}) || (bu - a.u) * (cv - a.v) - (bv - a.v) * (cu - a.u) <= 0) ++count[size_t(a.face)];
    }
    return count;
  };
  even(at, 6);
  // The nearest place on patches this coarse can be on another part of a tight form, and then the
  // form ties a knot there. Such a part goes back to where the collapse left it, and is evened out from there.
  auto best = at;
  int least = 1 << 30;
  for (int go = 0; go < 8; ++go) {
    const std::vector<int> bad = wrong(at);
    std::vector<char> part(f.size(), 0);
    int before = 0;
    for (size_t p = 0; p < f.size(); ++p)
      if (bad[p] > 3) {
        before += bad[p];
        for (int c : f[p].corner)
          for (int h : facesAt_[size_t(c)]) part[size_t(h)] = 1;
      }
    if (before < least) least = before, best = at;
    if (!before) break;
    for (int ring = 0; ring < go % 4 / 2; ++ring) {
      const std::vector<char> now = part;
      for (size_t p = 0; p < f.size(); ++p)
        if (now[p])
          for (int c : f[p].corner)
            for (int h : facesAt_[size_t(c)]) part[size_t(h)] = 1;
    }
    // each such part by itself
    std::vector<int> of(f.size(), -1), todo;
    int parts = 0;
    for (size_t p = 0; p < f.size(); ++p) {
      if (!part[p] || of[p] >= 0) continue;
      of[p] = parts, todo.assign(1, int(p));
      while (!todo.empty()) {
        const int x = todo.back();
        todo.pop_back();
        for (int c : f[size_t(x)].corner)
          for (int h : facesAt_[size_t(c)])
            if (part[size_t(h)] && of[size_t(h)] < 0) of[size_t(h)] = parts, todo.push_back(h);
      }
      ++parts;
    }
    auto partOf = [&](size_t i) { return q.line[i] >= 0 ? -1 : std::max(of[size_t(at[i][0].face)], of[size_t(q.spot[i].face)]); };
    auto other = at;
    for (size_t i = 0; i < n; ++i)
      if (partOf(i) >= 0) other[i] = left[i];
    even(other, 6 + 6 * (go % 5));
    const std::vector<int> then = wrong(other);
    std::vector<int> gain(size_t(parts), 0);
    for (size_t p = 0; p < f.size(); ++p)
      if (of[p] >= 0) gain[size_t(of[p])] += (bad[p] > 3 ? bad[p] : 0) - (then[p] > 3 ? then[p] : 0);
    std::vector<std::array<Quads::Spot, 2>> next = at;
    for (size_t i = 0; i < n; ++i)
      if (const int k = partOf(i); k >= 0 && gain[size_t(k)] > 0) next[i] = other[i];
    even(next, go % 2 * 2);
    at.swap(next);
    int now = 0;
    for (int k : wrong(at)) now += k > 3 ? k : 0;
    if (now < least) least = now, best = at;
  }
  knots = least == 1 << 30 ? 0 : least;
  return best;
}

// The corners of a triangle of the mesh as one of the patches it touches sees them: that patch, or -1.
int SplineSkin::seen(const Places& at, int tri, UV (&c)[3], int only) const {
  const Tri& t = even_[size_t(tri)];
  int turned = -1;
  UV there[3];
  for (int i = 0; i < 3; ++i)
    for (auto& a : at[size_t(t[size_t(i)])]) {
      const int face = only >= 0 ? only : a.face;
      if (face < 0) continue;
      const UV from = a.face == face ? UV{a.u, a.v} : UV{0.5, 0.5};
      bool all = true;
      for (int j = 0; j < 3 && all; ++j) {
        all = sees(face, at[size_t(t[size_t(j)])], from, c[j]);
      }
      if (only >= 0) return all ? face : -1;
      if (!all) continue;
      // one with all its corners on folds can be seen from both sides, and lies the right way up on one
      if ((c[1].u - c[0].u) * (c[2].v - c[0].v) - (c[1].v - c[0].v) * (c[2].u - c[0].u) > 0) return face;
      if (turned < 0) turned = face, std::copy(c, c + 3, there);
    }
  if (turned >= 0) std::copy(there, there + 3, c);
  return turned;
}

// How it lies there.
int SplineSkin::lies(const Places& at, int tri) const {
  UV c[3];
  if (seen(at, tri, c) < 0) return 0;
  const double l = (c[1].u - c[0].u) * (c[2].v - c[0].v) - (c[1].v - c[0].v) * (c[2].u - c[0].u);
  return l > 0.03 * double(ground_[size_t(tri)]) ? 1 : -1;
}

// Lets points go only as far as no triangle that lies well is turned over by it.
void SplineSkin::allow(const Places& was, Places& next) const {
  std::vector<char> stop(place_.size(), 0);
  for (int round = 0; round < 60; ++round) {
    std::atomic<bool> any{false};
    inParallel(even_.size(), [&](size_t from, size_t to) {
      for (size_t t = from; t < to; ++t) {
        if (lies(next, int(t)) >= 0 || lies(was, int(t)) < 0) continue;
        for (int v : even_[t])
          if (!still_[size_t(v)] && stop[size_t(v)] < 2) stop[size_t(v)] = 1, any = true;
      }
    });
    if (!any) return;
    inParallel(place_.size(), [&](size_t from, size_t to) {
      for (size_t v = from; v < to; ++v) {
        if (stop[v] != 1) continue;
        const Quads::Spot& a = was[v][0];
        Quads::Spot& b = next[v][0];
        double u = b.u, w = b.v;
        if (round < 3 && seenFrom(a.face, b.face, u, w, {a.u, a.v})) {
          int face = a.face;
          u = (a.u + u) / 2, w = (a.v + w) / 2;
          settle(face, u, w);
          b = {face, float(u), float(w)}, stop[v] = 0;
        } else {
          b = a, stop[v] = 2;
        }
      }
    });
  }
}

// Draws the points of turned over triangles, and those up to `rings` round them, towards the middle of
// their neighbours. The others stay: over a whole form that would drain some patches of their points.
void SplineSkin::mend(int passes, int rings) {
  std::vector<char> part(place_.size(), 0);
  std::vector<int> mine;
  for (int t = 0; t < int(even_.size()); ++t)
    if (lies(at_, t) < 0)
      for (int v : even_[size_t(t)])
        if (!part[size_t(v)]) part[size_t(v)] = 1, mine.push_back(v);
  for (size_t from = 0; rings > 0; --rings) {
    const size_t to = mine.size();
    for (; from < to; ++from)
      for (int k = nearFrom_[size_t(mine[from])]; k < nearFrom_[size_t(mine[from]) + 1]; ++k)
        if (const int v = near_[size_t(k)]; !part[size_t(v)]) part[size_t(v)] = 1, mine.push_back(v);
  }
  std::erase_if(mine, [&](int v) { return still_[size_t(v)] || at_[size_t(v)][0].face < 0; });
  for (int it = 0; it < passes; ++it) {
    Places next = at_;
    inParallel(mine.size(), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        const size_t p = size_t(mine[i]);
        const Quads::Spot& me = at_[p][0];
        double u = 0, w = 0, all = 0;
        for (int k = nearFrom_[p]; k < nearFrom_[p + 1]; ++k)
          if (UV a; sees(me.face, at_[size_t(near_[size_t(k)])], {me.u, me.v}, a)) {
            const double g = weight_[size_t(k)];
            u += a.u * g, w += a.v * g, all += g;
          }
        if (all <= 0) continue;
        int face = me.face;
        u = 0.25 * me.u + 0.75 * u / all, w = 0.25 * me.v + 0.75 * w / all;
        settle(face, u, w);
        next[p][0] = {face, float(u), float(w)};
      }
    });
    allow(at_, next);
    at_.swap(next);
  }
}

// The same all at once: every point is where its neighbours pull it to, over all the patches together.
// The patches are squares laid side by side, so from one to the next a place is only turned and moved.
void SplineSkin::level(int most, const Places& home, const std::vector<float>& trust, double reach) {
  const size_t n = place_.size();
  struct Way {
    float x = 0, y = 0;
    signed char turn = -1;  // quarter turns; -1 = not to be seen, 4 = drawn to a place that stays, at x, y
  };
  std::vector<Way> way(near_.size());
  auto turned = [](int k, double x, double y) { return k == 0 ? UV{x, y} : k == 1 ? UV{-y, x} : k == 2 ? UV{-x, -y} : UV{y, -x}; };
  auto between = [&](const Quads::Spot& me, const Quads::Spot& other) {
    Way w;
    const UV from{me.u, me.v};
    UV p{other.u, other.v};
    if (me.face < 0 || other.face < 0) return w;
    if (!seenFrom(me.face, other.face, p.u, p.v, from)) {
      // far round an odd corner from each other: both are drawn to that
      const auto &c = f[size_t(me.face)].corner, &d = f[size_t(other.face)].corner;
      for (int k = 0; k < 4; ++k)
        if (std::find(d.begin(), d.end(), c[size_t(k)]) != d.end()) w.x = float(k == 1 || k == 2), w.y = float(k > 1), w.turn = 4;
      return w;
    }
    // which turn it was shows from a second place close by
    double a = other.u + 1e-3, b = other.v;
    seenFrom(me.face, other.face, a, b, from);
    a -= p.u, b -= p.v;
    w.turn = (signed char)(a > 5e-4 ? 0 : b > 5e-4 ? 1 : a < -5e-4 ? 2 : 3);
    const UV t = turned(w.turn, other.u, other.v);
    w.x = float(p.u - t.u), w.y = float(p.v - t.v);
    return w;
  };
  std::vector<double> diag(n, 0);
  std::vector<UV> x(n, UV{0, 0}), r(n, UV{0, 0}), back(n, UV{0, 0}), z(n), p(n), q(n);
  inParallel(n, [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      if (still_[i] || at_[i][0].face < 0) continue;
      const Quads::Spot& me = at_[i][0];
      x[i] = {me.u, me.v};
      for (int k = nearFrom_[i]; k < nearFrom_[i + 1]; ++k) {
        const size_t j = size_t(near_[size_t(k)]);
        if (still_[j]) {
          if (UV a; sees(me.face, at_[j], {me.u, me.v}, a)) way[size_t(k)] = {float(a.u), float(a.v), 4};
        } else if (i < j) {
          way[size_t(k)] = between(me, at_[j][0]);
        } else if (Way w = between(at_[j][0], me); w.turn == 4) {
          way[size_t(k)] = between(me, at_[j][0]);
        } else if (w.turn >= 0) {
          // the same way back, so that both ends agree
          const int back = (4 - w.turn) % 4;
          const UV t = turned(back, w.x, w.y);
          way[size_t(k)] = {float(-t.u), float(-t.v), (signed char)back};
        }
        if (way[size_t(k)].turn >= 0) diag[i] += weight_[size_t(k)];
      }
      double a = home[i][0].u, b = home[i][0].v;
      if (diag[i] > 0 && reach > 0 && seenFrom(me.face, home[i][0].face, a, b, {me.u, me.v})) {
        // it is drawn back to where it was, over lengths greater than `reach`
        const double g = 2 * part_[i] * trust[i] / (reach * reach);
        diag[i] += g, back[i] = {g * a, g * b};
      }
    }
  });
  // what pulls at a point: `whole` with the ways themselves, else only with their turns
  auto pull = [&](const std::vector<UV>& in, std::vector<UV>& out, bool whole) {
    inParallel(n, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        out[i] = {0, 0};
        if (still_[i] || diag[i] <= 0) continue;
        double u = in[i].u * diag[i], w = in[i].v * diag[i];
        for (int k = nearFrom_[i]; k < nearFrom_[i + 1]; ++k) {
          const Way& t = way[size_t(k)];
          if (t.turn < 0) continue;
          const double g = weight_[size_t(k)];
          if (t.turn < 4) {
            const UV a = turned(t.turn, in[size_t(near_[size_t(k)])].u, in[size_t(near_[size_t(k)])].v);
            u -= g * a.u, w -= g * a.v;
          }
          if (whole) u -= g * t.x, w -= g * t.y;
        }
        if (whole) u -= back[i].u, w -= back[i].v;
        out[i] = {u, w};
      }
    });
  };
  pull(x, r, true);
  auto dot = [&](const std::vector<UV>& a, const std::vector<UV>& b) {
    constexpr size_t block = 1 << 14;  // added up block by block, so that it comes out the same on any computer
    std::vector<double> part(n / block + 1, 0);
    inParallel(n > 8 * block ? part.size() + 499 : part.size(), [&](size_t from, size_t to) {
      for (size_t k = from; k < std::min(to, part.size()); ++k)
        for (size_t i = k * block; i < std::min(n, (k + 1) * block); ++i) part[k] += a[i].u * b[i].u + a[i].v * b[i].v;
    });
    double t = 0;
    for (double x : part) t += x;
    return t;
  };
  for (size_t i = 0; i < n; ++i) {
    r[i] = {-r[i].u, -r[i].v};
    z[i] = diag[i] > 0 ? UV{r[i].u / diag[i], r[i].v / diag[i]} : UV{0, 0};
    p[i] = z[i];
  }
  double gamma = dot(r, z);
  const double first = gamma;
  for (int it = 0; it < most && gamma > 1e-8 * first && gamma > 0; ++it) {
    pull(p, q, false);
    const double h = dot(p, q);
    if (h <= 0) break;
    const double al = gamma / h;
    inParallel(n, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        if (diag[i] <= 0) continue;
        x[i].u += al * p[i].u, x[i].v += al * p[i].v, r[i].u -= al * q[i].u, r[i].v -= al * q[i].v;
        z[i] = {r[i].u / diag[i], r[i].v / diag[i]};
      }
    });
    const double next = dot(r, z), be = next / gamma;
    gamma = next;
    inParallel(n, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) p[i] = {z[i].u + be * p[i].u, z[i].v + be * p[i].v};
    });
  }
  for (size_t i = 0; i < n; ++i) {
    if (still_[i] || diag[i] <= 0) continue;
    int face = at_[i][0].face;
    double u = x[i].u, w = x[i].v;
    settle(face, u, w);
    at_[i][0] = {face, float(u), float(w)};
  }
}

// Takes the mesh over from the layout, in the order it was left in there, and evens it out.
// `onFold`: the places of the points on folds, those of the even mesh first and then those of the mesh itself.
void SplineSkin::layOut(const Quads& q, const Places& onFold) {
  const Quads::Fine& m = q.fine;
  const bool fine = !m.p.empty();
  const Places broad = relax(q, {onFold.begin(), onFold.begin() + std::ptrdiff_t(q.place.size())});
  const size_t n = fine ? m.p.size() : q.place.size();
  place_ = fine ? m.p : q.place, even_ = fine ? m.t : q.even;
  at_ = fine ? Places(onFold.begin() + std::ptrdiff_t(q.place.size()), onFold.end()) : broad;
  still_.assign(n, 0);
  for (size_t i = 0; i < n; ++i) still_[i] = (fine ? m.line[i] : q.line[i]) >= 0;
  if (fine)  // each point where the triangle of the even mesh it lies in came to be
    inParallel(n, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        if (still_[i]) continue;
        const Tri& t = q.even[size_t(m.in[i])];
        // seen from the corner that sees the most of it, the right way up if there is a choice
        double best = -1;
        for (size_t a = 0; a < 3; ++a)
          for (auto& o : broad[size_t(t[a])]) {
            if (o.face < 0) continue;
            UV c[3];
            double u = 0, w = 0, all = 0;
            int got = 0;
            for (size_t j = 0; j < 3; ++j)
              if (sees(o.face, broad[size_t(t[j])], {o.u, o.v}, c[j])) ++got, u += c[j].u * m.at[i][j], w += c[j].v * m.at[i][j], all += m.at[i][j];
            const bool well = got == 3 && (c[1].u - c[0].u) * (c[2].v - c[0].v) - (c[1].v - c[0].v) * (c[2].u - c[0].u) > 0;
            const double score = got + (well ? 1 : 0) + 0.5 * m.at[i][a];
            if (all <= 0 || score <= best) continue;
            best = score;
            int face = o.face;
            u /= all, w /= all;
            settle(face, u, w);
            at_[i][0] = {face, float(u), float(w)};
          }
      }
    });
  Soup s;
  s.v = place_, s.t = even_;
  // each side weighed by the angles beside it: positive whatever the triangles are like
  std::vector<int> count(n + 1, 0), tris(n + 1, 0);
  for (auto& t : even_)
    for (int v : t) count[size_t(v) + 1] += 2, ++tris[size_t(v) + 1];
  for (size_t i = 0; i < n; ++i) count[i + 1] += count[i], tris[i + 1] += tris[i];
  nearFrom_ = count, near_.resize(size_t(count[n])), weight_.resize(near_.size());
  ground_.assign(even_.size(), 0);
  part_.assign(n, 0);
  double all = 0;
  for (int t = 0; t < int(even_.size()); ++t) {
    all += triArea(s, t);
    for (int i = 0; i < 3; ++i) {
      const int a = even_[size_t(t)][size_t(i)], b = even_[size_t(t)][size_t((i + 1) % 3)], c = even_[size_t(t)][size_t((i + 2) % 3)];
      const Vec3 x = place_[size_t(b)] - place_[size_t(a)], y = place_[size_t(c)] - place_[size_t(a)];
      // a side counts by the angle opposite to it, the same for both its ends
      auto held = [&](const Vec3& p0, const Vec3& p1) { return float(1 / std::tan(std::clamp(angleBetween(p0, p1), 4.0, 85.0) * kPi / 180)); };
      const Vec3 w = place_[size_t(c)] - place_[size_t(b)];
      near_[size_t(count[size_t(a)])] = b, weight_[size_t(count[size_t(a)]++)] = held(y, w);
      near_[size_t(count[size_t(a)])] = c, weight_[size_t(count[size_t(a)]++)] = held(x, -w);
    }
  }
  // the share of a patch each triangle would take if all were even, twice over
  for (int t = 0; t < int(even_.size()); ++t) {
    ground_[size_t(t)] = float(2 * triArea(s, t) * double(f.size()) / all);
    for (int v : even_[size_t(t)]) part_[size_t(v)] += ground_[size_t(t)] / 6;
  }
  auto turnedOver = [&] {
    int bad = 0;
    for (int t = 0; t < int(even_.size()); ++t) bad += lies(at_, t) < 0;
    return bad;
  };
  if (fine) {
    // what is finer than the even mesh may still lie in folds there; over lengths that small it is drawn smooth
    const Places home = at_;
    const std::vector<float> trust(n, 1);
    level(400, home, trust, 0.3);
  }
  // where some are still turned over, their neighbours are asked again and again
  knots = turnedOver();
  for (int go = 0; go < 8 && knots; ++go) mend(10, 1 + go), knots = turnedOver();
}

// The middle of a triangle of the mesh, on the patches.
// Across an odd corner that depends on which patch is asked; then there is none.
bool SplineSkin::middleOf(int tri, Sample& q) const {
  const Tri& t = even_[size_t(tri)];
  int was = -1;
  UV first{0, 0};
  for (int i = 0; i < 3; ++i) {
    // a point on a fold has two places, and only one is on the triangle's side
    const bool all = still_[size_t(t[0])] && still_[size_t(t[1])] && still_[size_t(t[2])];
    if (all ? i > 0 : still_[size_t(t[size_t(i)])] != 0) continue;
    UV c[3];
    int face = all ? -1 : at_[size_t(t[size_t(i)])][0].face;
    if (face == was && !all) continue;
    if ((!all && face < 0) || (face = seen(at_, tri, c, face)) < 0) return false;
    double x = (c[0].u + c[1].u + c[2].u) / 3, y = (c[0].v + c[1].v + c[2].v) / 3;
    settle(face, x, y);
    if (was < 0) {
      was = face, first = {x, y};
    } else if (!seenFrom(was, face, x, y, first) || std::abs(x - first.u) + std::abs(y - first.v) > 0.01) {
      return false;
    }
  }
  if (was < 0) return false;
  q.face = was, q.u = float(first.u), q.v = float(first.v);
  return true;
}

// The samples afresh: every `step`th point of the mesh, the middles of its triangles where there are few
// points, and what lies along the folds.
void SplineSkin::sample(size_t step, const std::vector<Sample>& rims) {
  s_.clear();
  std::vector<float> part(place_.size(), 0);
  Soup s;
  s.v = place_, s.t = even_;
  double all = 0;
  for (int t = 0; t < int(even_.size()); ++t) {
    const double a = triArea(s, t);
    all += a;
    for (int v : even_[size_t(t)]) part[size_t(v)] += float(a / 3);
  }
  const double mean = all / double(std::max<size_t>(place_.size(), 1));
  const std::vector<Vec3> normal = vertexNormals(s), bent = roundNormals(s);
  for (size_t i = 0; i < place_.size(); i += step)
    if (!still_[i] && at_[i][0].face >= 0) s_.push_back({at_[i][0].face, at_[i][0].u, at_[i][0].v, 1, -1, int(i), float(std::clamp(part[i] / mean, 0.05, 20.0)), place_[i], small(normal[i])});
  if (step == 1 && place_.size() < f.size() * 400) {
    middle_.resize(even_.size());
    for (int t = 0; t < int(even_.size()); ++t) {
      Sample q{0, 0, 0, 1, -1, -2 - t, float(std::clamp(triArea(s, t) / mean, 0.05, 20.0)), {}, small(triNormal(s, t))};
      const Tri& u = even_[size_t(t)];
      q.to = middle_[size_t(t)] = raised(place_, bent, u, {1 / 3.f, 1 / 3.f, 1 / 3.f}, (place_[size_t(u[0])] + place_[size_t(u[1])] + place_[size_t(u[2])]) / 3);
      if (middleOf(t, q)) s_.push_back(q);
    }
  }
  s_.insert(s_.end(), rims.begin(), rims.end());
  sort();
}

// Patches that turn back on themselves are kept smoother from here on, and those round them.
void SplineSkin::stiffen() {
  std::vector<char> bad(f.size(), 0);
  inParallel(f.size(), [&](size_t from, size_t to) {
    std::vector<Vec3> at;
    for (size_t p = from; p < to; ++p) {
      const int per = std::min(2 * f[p].k, 64);
      at.assign(size_t(per * per), {});
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) {
          Vec3 du, dv;
          eval(int(p), (i + 0.5) / per, (j + 0.5) / per, &du, &dv);
          at[size_t(j * per + i)] = du.cross(dv).normalized();
        }
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) {
          const Vec3& a = at[size_t(j * per + i)];
          if ((i + 1 < per && a.dot(at[size_t(j * per + i + 1)]) < -0.2) || (j + 1 < per && a.dot(at[size_t(j * per + per + i)]) < -0.2)) bad[p] = 1;
        }
    }
  });
  std::vector<float> more(f.size(), 0.6f);
  for (size_t p = 0; p < f.size(); ++p) {
    if (!bad[p]) continue;
    more[p] = 8;
    for (int c : f[p].corner)
      for (int h : facesAt_[size_t(c)]) more[size_t(h)] = std::max(more[size_t(h)], 3.f);
  }
  for (size_t p = 0; p < f.size(); ++p) stiff_[p] = std::clamp(stiff_[p] * more[p], 1.f, 1000.f);
}

void SplineSkin::findOdd() {
  odd_.assign(v.size(), 0);
  for (size_t c = 0; c < v.size(); ++c) {
    int sharp = 0;
    for (int x : edgesAt_[c]) sharp += e[size_t(x)].sharp;
    if (!sharp) {
      odd_[c] = facesAt_[c].size() != 4;
      continue;
    }
    const bool through = sharp == 2 && !corner_[c];
    for (int x : edgesAt_[c]) {
      if (e[size_t(x)].sharp) continue;
      // both patches at this side must have a fold on their other side
      for (int h : e[size_t(x)].face)
        for (int q = 0; q < 4; ++q)
          if (f[size_t(h)].corner[size_t(q)] == int(c))
            for (int y : {f[size_t(h)].edge[size_t(q)], f[size_t(h)].edge[size_t((q + 3) % 4)]})
              if (y != x && !e[size_t(y)].sharp) odd_[c] = 1;
      if (!through) odd_[c] = 1;
    }
  }
}

void SplineSkin::walkAll(bool cross) {
  const bool mesh = cross && !at_.empty();
  inParallel(s_.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i)
      if (!mesh || s_[i].id == -1) walk(s_[i], cross);
  });
  if (mesh) {
    // each point of the mesh to the place nearest to it, as far as the order of the points allows
    Places next = at_;
    inParallel(place_.size(), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        if (still_[i] || at_[i][0].face < 0) continue;
        Sample q{at_[i][0].face, at_[i][0].u, at_[i][0].v, 1, -1, int(i), 1, place_[i], {0, 0, 0}};
        walk(q, true);
        next[i][0] = {q.face, q.u, q.v};
      }
    });
    allow(at_, next);
    at_.swap(next);
    inParallel(s_.size(), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Sample& q = s_[i];
        if (q.id == -1) continue;
        q.w = 1;
        if (q.id >= 0) {
          const Quads::Spot& o = at_[size_t(q.id)][0];
          q.face = o.face, q.u = o.u, q.v = o.v, q.to = place_[size_t(q.id)];
        } else {
          q.to = middle_[size_t(-2 - q.id)];
          if (!middleOf(-2 - q.id, q)) q.w = 0;
        }
        // one that cannot get to where it belongs, for others in the way, must not pull there
        Vec3 du, dv;
        const Vec3 away = q.to - eval(q.face, q.u, q.v, &du, &dv);
        const double off = away.length();
        if (q.w <= 0 || off == 0) continue;
        if (off > doubt_) {
          Sample free = q;
          walk(free, true);
          const double there = (eval(free.face, free.u, free.v) - q.to).length();
          if (there < std::min(0.25 * off, doubt_)) q.w = 0;
          continue;
        }
        if (!slides_) continue;
        // nor along the skin, where it only would draw the lines on it out of shape
        const Vec3 up = du.cross(dv);
        const double l = up.dot(up), big = du.dot(du) * dv.dot(dv);
        if (l < 1e-3 * big || l <= 0) continue;
        q.to = q.to - away + up * (away.dot(up) / l);
      }
    });
  }
  if (cross) sort();
}

// ---- the fit ------------------------------------------------------------------------------------------

// Moves the patches of `g` to the samples by least squares. `whole`: the form itself is kept fair,
// else only what is added to it.
void SplineSkin::solve(Stage& g, double fair, int most, bool whole, const Progress& alive) {
  const int n = g.n, k = g.k;
  const size_t cells = size_t(n) * size_t(n), nf = g.faces.size();
  // the differences that are kept small: second ones along both ways, and the twist
  std::vector<std::array<double, 3>> second(static_cast<size_t>(n));
  for (int i = 1; i + 1 < n; ++i) {
    const double a = greville(i, k) - greville(i - 1, k), b = greville(i + 1, k) - greville(i, k);
    second[size_t(i)] = {1 / a, -1 / a - 1 / b, 1 / b};
  }
  // each patch's own share: samples near each other weigh less where there are many
  std::vector<std::pair<double, double>> share(nf);
  std::vector<int> every(nf, 1);  // of very many points in a cell, only so many count
  for (size_t i = 0; i < nf; ++i) {
    const int from = from_[size_t(g.faces[i])], to = from_[size_t(g.faces[i]) + 1];
    double inside = 0;
    int rim = 0;
    for (int q = from; q < to; ++q) (s_[size_t(q)].rim >= 0 ? rim : every[i]) += 1;
    every[i] = std::max(1, every[i] / (24 * k * k));
    for (int q = from; q < to; ++q)
      if (s_[size_t(q)].rim < 0 && q % every[i] == 0) inside += s_[size_t(q)].m;
    // cells finer than the mesh's own points have little to go by, and are held all the smoother
    int real = 0;
    for (int q = from; q < to; ++q) real += s_[size_t(q)].id >= 0 && s_[size_t(q)].w > 0;
    thin_[size_t(g.faces[i])] = whole ? 1.f : float(std::clamp(2.0 * k * k / std::max(real, 1), 1.0, 30.0));
    share[i] = {inside > 0 ? std::min(double(k) * k / inside, 40.0) : 0, std::min(rim ? 6.0 * k / rim : 0, 12.0)};
  }
  auto pull = [&](size_t i, int q) {
    const Sample& p = s_[size_t(q)];
    return p.rim >= 0 ? p.w * share[i].second : every[i] > 1 && q % every[i] ? 0 : p.w * p.m * share[i].first;
  };

  // y = (data + fairness) c for one patch, all in its own n x n points
  // Bending is weighed as it is on the form itself: on a long narrow patch, such as the wall of a
  // plate, the way across is held straight and the way along may follow the form.
  // A line on a fold or border is well known from its own points, and hardly held at all.
  auto fairOn = [&](const Vec3* c, Vec3* y, double sign, int face) {
    const double w = sign * fair * stiff_[size_t(face)] * thin_[size_t(face)], wide = wide_[size_t(face)];
    const Face& own = f[size_t(face)];
    auto sharp = [&](int side) { return e[size_t(own.edge[size_t(side)])].sharp; };
    const bool rim[4] = {sharp(0), sharp(1), sharp(2), sharp(3)};
    const double loose = sign * fair * 0.1;
    for (int j = 0; j < n; ++j) {
      const double wu = (j == 0 && rim[0]) || (j == n - 1 && rim[2]) ? loose : w / wide;
      for (int i = 1; i + 1 < n; ++i) {
        const auto& d = second[size_t(i)];
        const int a = j * n + i;
        const Vec3 r = (c[a - 1] * d[0] + c[a] * d[1] + c[a + 1] * d[2]) * wu;
        y[a - 1] += r * d[0], y[a] += r * d[1], y[a + 1] += r * d[2];
      }
    }
    for (int j = 1; j + 1 < n; ++j)
      for (int i = 0; i < n; ++i) {
        const auto& d = second[size_t(j)];
        const int a = j * n + i;
        const Vec3 r = (c[a - n] * d[0] + c[a] * d[1] + c[a + n] * d[2]) * ((i == 0 && rim[3]) || (i == n - 1 && rim[1]) ? loose : w * wide);
        y[a - n] += r * d[0], y[a] += r * d[1], y[a + n] += r * d[2];
      }
    for (int j = 0; j + 1 < n; ++j)
      for (int i = 0; i + 1 < n; ++i) {
        const int a = j * n + i;
        const double q = 2 * w / ((greville(i + 1, k) - greville(i, k)) * (greville(j + 1, k) - greville(j, k)));
        const Vec3 r = (c[a] - c[a + 1] - c[a + n] + c[a + n + 1]) * q;
        y[a] += r, y[a + 1] -= r, y[a + n] -= r, y[a + n + 1] += r;
      }
  };
  std::vector<Vec3> local(nf * cells);
  const size_t border = g.corners.size() + g.edges.size() * size_t(n - 2);
  // local values to the shared points
  auto collect = [&](std::vector<Vec3>& out) {
    std::fill(out.begin(), out.begin() + std::ptrdiff_t(border), Vec3{});
    inParallel(nf, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i)
        for (int b = 1; b + 1 < n; ++b)
          for (int a = 1; a + 1 < n; ++a) out[size_t(g.id(int(i), a, b))] = local[i * cells + size_t(b * n + a)];
    });
    for (size_t i = 0; i < nf; ++i)
      for (int t = 0; t + 1 < n; ++t) {
        out[size_t(g.id(int(i), t, 0))] += local[i * cells + size_t(t)];
        out[size_t(g.id(int(i), n - 1, t))] += local[i * cells + size_t(t * n + n - 1)];
        out[size_t(g.id(int(i), n - 1 - t, n - 1))] += local[i * cells + size_t((n - 1) * n + n - 1 - t)];
        out[size_t(g.id(int(i), 0, n - 1 - t))] += local[i * cells + size_t((n - 1 - t) * n)];
      }
  };
  // Where detail is worked in, a point that no sample speaks for stays where it is. Smoothing alone does not hold it:
  // it carries the slope of the change on into the empty cells, and the less of it there is, the farther.
  const double damp = whole ? 0 : 1e-3;
  auto apply = [&](const std::vector<Vec3>& c, std::vector<Vec3>& out) {
    inParallel(nf, [&](size_t from, size_t to) {
      std::vector<Vec3> mine(cells);
      for (size_t i = from; i < to; ++i) {
        for (int b = 0; b < n; ++b)
          for (int a = 0; a < n; ++a) mine[size_t(b * n + a)] = c[size_t(g.id(int(i), a, b))];
        Vec3* y = &local[i * cells];
        std::fill(y, y + cells, Vec3{});
        const int face = g.faces[i];
        for (int q = from_[size_t(face)]; q < from_[size_t(face) + 1]; ++q) {
          const Sample& p = s_[size_t(q)];
          const double w = pull(i, q);
          if (w <= 0) continue;
          const Basis bu = basis(p.u, k), bv = basis(p.v, k);
          Vec3 r;
          for (int b = 0; b < 4; ++b) {
            const Vec3* row = &mine[size_t((bv.first + b) * n + bu.first)];
            r += (row[0] * bu.v[0] + row[1] * bu.v[1] + row[2] * bu.v[2] + row[3] * bu.v[3]) * bv.v[b];
          }
          r = r * w;
          for (int b = 0; b < 4; ++b) {
            Vec3* row = y + (bv.first + b) * n + bu.first;
            const Vec3 z = r * bv.v[b];
            for (int a = 0; a < 4; ++a) row[a] += z * bu.v[a];
          }
        }
        fairOn(mine.data(), y, 1, face);
        for (size_t j = 0; j < cells; ++j) y[j] += mine[j] * damp;
      }
    });
    collect(out);
  };
  std::vector<Vec3> c, y(size_t(g.points)), base;
  g.gather(base);
  const size_t nu = size_t(g.unknowns);
  // unknowns to points and back
  std::vector<int> cstart(nu + 1, 0), crow(g.col.size());
  std::vector<float> cval(g.col.size());
  for (int q : g.col) ++cstart[size_t(q) + 1];
  for (size_t i = 0; i < nu; ++i) cstart[i + 1] += cstart[i];
  {
    std::vector<int> next(cstart.begin(), cstart.end() - 1);
    for (int i = 0; i < g.points; ++i)
      for (int q = g.start[size_t(i)]; q < g.start[size_t(i) + 1]; ++q) {
        const int at = next[size_t(g.col[size_t(q)])]++;
        crow[size_t(at)] = i, cval[size_t(at)] = g.val[size_t(q)];
      }
  }
  auto forward = [&](const std::vector<Vec3>& x, std::vector<Vec3>& out) {
    out.resize(size_t(g.points));
    inParallel(size_t(g.points), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Vec3 r;
        for (int q = g.start[i]; q < g.start[i + 1]; ++q) r += x[size_t(g.col[size_t(q)])] * double(g.val[size_t(q)]);
        out[i] = r;
      }
    });
  };
  auto back = [&](const std::vector<Vec3>& in, std::vector<Vec3>& out) {
    inParallel(nu, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Vec3 r;
        if (!g.held[i])
          for (int q = cstart[i]; q < cstart[i + 1]; ++q) r += in[size_t(crow[size_t(q)])] * double(cval[size_t(q)]);
        out[i] = r;
      }
    });
  };
  // the right side: what the samples still lie off the skin as it is
  std::vector<Vec3> diag(size_t(g.points));
  inParallel(nf, [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      Vec3* z = &local[i * cells];
      std::fill(z, z + cells, Vec3{});
      const int face = g.faces[i];
      if (whole) {
        fairOn(f[size_t(face)].c.data(), z, -1, face);
      }
      for (int q = from_[size_t(face)]; q < from_[size_t(face) + 1]; ++q) {
        const Sample& p = s_[size_t(q)];
        const double w = pull(i, q);
        if (w <= 0) continue;
        const Basis bu = basis(p.u, k), bv = basis(p.v, k);
        const Vec3 r = (p.to - eval(face, p.u, p.v)) * w;
        for (int b = 0; b < 4; ++b)
          for (int a = 0; a < 4; ++a) z[(bv.first + b) * n + bu.first + a] += r * (bu.v[a] * bv.v[b]);
      }
    }
  });
  std::vector<Vec3> rhs(size_t(g.points));
  collect(rhs);
  inParallel(nf, [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      Vec3* z = &local[i * cells];
      for (int j = 0; j < n; ++j)
        for (int a = 0; a < n; ++a) z[j * n + a] = {fair * stiff_[size_t(g.faces[i])] * thin_[size_t(g.faces[i])] * (6 * (wide_[size_t(g.faces[i])] + 1 / wide_[size_t(g.faces[i])]) + 2) + damp, 0, 0};
      const int face = g.faces[i];
      for (int q = from_[size_t(face)]; q < from_[size_t(face) + 1]; ++q) {
        const Sample& p = s_[size_t(q)];
        const double w = pull(i, q);
          if (w <= 0) continue;
        const Basis bu = basis(p.u, k), bv = basis(p.v, k);
        for (int b = 0; b < 4; ++b)
          for (int a = 0; a < 4; ++a) z[(bv.first + b) * n + bu.first + a].x += w * bu.v[a] * bu.v[a] * bv.v[b] * bv.v[b];
      }
    }
  });
  collect(diag);
  std::vector<double> pre(nu, 0);
  for (size_t i = 0; i < nu; ++i) {
    double d = 0;
    for (int q = cstart[i]; q < cstart[i + 1]; ++q) d += double(cval[size_t(q)]) * cval[size_t(q)] * diag[size_t(crow[size_t(q)])].x;
    pre[i] = d > 1e-12 ? 1 / d : 0;
  }
  // conjugate gradients, the three coordinates side by side
  std::vector<Vec3> x(nu), r(nu), z(nu), p(nu), ap(nu);
  back(rhs, r);
  auto dot3 = [&](const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    Vec3 t;
    for (size_t i = 0; i < nu; ++i) t += {a[i].x * b[i].x, a[i].y * b[i].y, a[i].z * b[i].z};
    return t;
  };
  for (size_t i = 0; i < nu; ++i) z[i] = r[i] * pre[i], p[i] = z[i];
  Vec3 gamma = dot3(r, z);
  const double first = gamma.x + gamma.y + gamma.z;
  for (int it = 0; it < most && first > 0; ++it) {
    if (gamma.x + gamma.y + gamma.z <= first * 1e-8) break;
    if (alive) alive({});
    forward(p, c), apply(c, y), back(y, ap);
    const Vec3 q = dot3(p, ap);
    const Vec3 al{q.x > 0 ? gamma.x / q.x : 0, q.y > 0 ? gamma.y / q.y : 0, q.z > 0 ? gamma.z / q.z : 0};
    for (size_t i = 0; i < nu; ++i) {
      x[i] += {p[i].x * al.x, p[i].y * al.y, p[i].z * al.z};
      r[i] -= {ap[i].x * al.x, ap[i].y * al.y, ap[i].z * al.z};
      z[i] = r[i] * pre[i];
    }
    const Vec3 next = dot3(r, z);
    const Vec3 be{gamma.x > 0 ? next.x / gamma.x : 0, gamma.y > 0 ? next.y / gamma.y : 0, gamma.z > 0 ? next.z / gamma.z : 0};
    gamma = next;
    for (size_t i = 0; i < nu; ++i) p[i] = z[i] + Vec3{p[i].x * be.x, p[i].y * be.y, p[i].z * be.z};
  }
  forward(x, c);
  inParallel(nf, [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      Face& q = f[size_t(g.faces[i])];
      for (int b = 0; b < n; ++b)
        for (int a = 0; a < n; ++a) {
          const size_t at = size_t(g.id(int(i), a, b));
          q.at(a, b) = base[at] + c[at];
        }
    }
  });
}

// ---- slopes that agree where other than four patches meet -------------------------------------------------

namespace {

// Along a side of k cells that leaves a corner of another number of patches, the two rows beside it
// must add up to twice the side's own points plus this mix of its steps (times the corner's factor).
// It fades out within `reach` cells.
struct Fade {
  int rows = 0;
  std::vector<double> w;  // rows x rows: [row][step]
};
Fade fade(int k, int reach) {
  Fade out;
  out.rows = std::min(reach + 3, k + 2);
  const int m = out.rows;
  // least squares on a fine set of places, with the first row exact
  std::vector<double> a(size_t(m * m), 0), b(size_t(m * m), 0);
  const int places = reach * 24;
  for (int i = 0; i <= places; ++i) {
    const double t = (i + 0.5) / (places + 1.0) * std::min(reach + 1, k);
    const Basis n = basis(t / k, k);
    const double l = t < reach ? (1 - t / reach) * (1 - t / reach) : 0;
    std::vector<double> row(size_t(m), 0), to(size_t(m), 0);
    for (int r = 0; r < 4; ++r)
      if (n.first + r < m) row[size_t(n.first + r)] = n.v[r];
    // the slope of the side, by its steps: sum of d_r c_r with the d_r adding up to nothing
    double run = 0;
    for (int r = 0; r < 3; ++r) {
      run -= n.d[r] / k;
      if (n.first + r < m) to[size_t(n.first + r)] = l * run / 3;
    }
    for (int p = 0; p < m; ++p) {
      if (row[size_t(p)] == 0) continue;
      for (int q = 0; q < m; ++q) a[size_t(p * m + q)] += row[size_t(p)] * row[size_t(q)], b[size_t(p * m + q)] += row[size_t(p)] * to[size_t(q)];
    }
  }
  // row 0: one step, exactly
  for (int q = 0; q < m; ++q) a[size_t(q)] = q == 0, b[size_t(q)] = q == 0;
  for (int p = 1; p < m; ++p) a[size_t(p * m + p)] += 1e-9;
  for (int c = 0; c < m; ++c) {
    int best = c;
    for (int p = c + 1; p < m; ++p)
      if (std::abs(a[size_t(p * m + c)]) > std::abs(a[size_t(best * m + c)])) best = p;
    if (best != c)
      for (int q = 0; q < m; ++q) std::swap(a[size_t(c * m + q)], a[size_t(best * m + q)]), std::swap(b[size_t(c * m + q)], b[size_t(best * m + q)]);
    const double d = a[size_t(c * m + c)];
    for (int p = 0; p < m; ++p) {
      if (p == c) continue;
      const double h = a[size_t(p * m + c)] / d;
      if (h == 0) continue;
      for (int q = 0; q < m; ++q) a[size_t(p * m + q)] -= h * a[size_t(c * m + q)], b[size_t(p * m + q)] -= h * b[size_t(c * m + q)];
    }
  }
  out.w.resize(size_t(m * m));
  for (int p = 0; p < m; ++p)
    for (int q = 0; q < m; ++q) out.w[size_t(p * m + q)] = b[size_t(p * m + q)] / a[size_t(p * m + p)];
  return out;
}

}  // namespace

// Between two folds the patches at a corner share the room there evenly: how much the sides beside side `edge`
// sum up to on it. That way they agree with each other and with the folds. Taken from the sides as they
// happen to run they would not, and then only sides all in one line would do.
double SplineSkin::fan(int corner, int edge) const {
  double sum = 0;
  int count = 0;
  Vec3 ends[2];
  for (int way = 0; way < 2; ++way) {
    int x = edge, face = e[size_t(edge)].face[way];
    for (int hop = 0; face >= 0 && hop < 64; ++hop) {
      const Face& p = f[size_t(face)];
      int k = 0;
      while (k < 4 && !(p.corner[size_t(k)] == corner && (p.edge[size_t(k)] == x || p.edge[size_t((k + 3) % 4)] == x))) ++k;
      if (k == 4) return 0;
      const Vec3 o = v[size_t(corner)], a = v[size_t(p.corner[size_t((k + 1) % 4)])] - o, b = v[size_t(p.corner[size_t((k + 3) % 4)])] - o;
      sum += angleBetween(a, b), ++count;
      const bool first = p.edge[size_t(k)] == x;
      x = first ? p.edge[size_t((k + 3) % 4)] : p.edge[size_t(k)];
      const Edge& y = e[size_t(x)];
      if (y.sharp) {
        // which way the fold leaves the corner
        Vec3 du, dv;
        eval(face, k == 1 || k == 2, k > 1, &du, &dv);
        const Vec3 along[4] = {du, dv, du * -1.0, dv * -1.0};  // away from the corner, along side k
        ends[way] = first ? along[(k + 1) % 4] : along[k];
        break;
      }
      face = y.face[0] == face ? y.face[1] : y.face[0];
    }
  }
  if (count < 2 || ends[0].length() <= 0 || ends[1].length() <= 0) return 0;
  const double between = angleBetween(ends[0], ends[1]), all = std::abs(sum - between) < std::abs(sum - (360 - between)) ? between : 360 - between;
  return std::clamp(2 * std::cos(all / count * kPi / 180), -1.9, 1.9);
}

void SplineSkin::smooth(int k) {
  std::vector<int> which;
  for (int i = 0; i < int(f.size()); ++i)
    if (f[size_t(i)].k == k) which.push_back(i);
  if (which.empty()) return;
  Stage g(*this, std::move(which), k);
  std::vector<Vec3> c;
  g.gather(c);
  const int n = g.n;
  const Fade fd = fade(k, std::max(1, k / 2));
  std::vector<double> moves(size_t(g.points), 1);
  for (int es = 0; es < int(g.edges.size()); ++es) {
    if (g.mixed(es)) {
      const Edge& x = e[size_t(g.edges[size_t(es)])];
      const int in = g.slot[size_t(x.face[0])] >= 0 ? 0 : 1;
      for (int t = 0; t < n; ++t) {
        moves[size_t(g.edgePoint(es, t))] = 0;
        if (!x.sharp) moves[size_t(g.beside(es, in, t))] = 0;
      }
    } else if (e[size_t(g.edges[size_t(es)])].sharp) {
      for (int t = 0; t < n; ++t) moves[size_t(g.edgePoint(es, t))] = 0;  // folds and borders stay as fitted
    }
  }
  for (int vs = 0; vs < int(g.corners.size()); ++vs)
    for (int q : facesAt_[size_t(g.corners[size_t(vs)])])
      if (g.slot[size_t(q)] < 0) moves[size_t(vs)] = 0;
  // the conditions, one row each: sum of w * point = 0
  std::vector<int> start{0}, col;
  std::vector<double> val;
  for (int es = 0; es < int(g.edges.size()); ++es) {
    const Edge& x = e[size_t(g.edges[size_t(es)])];
    if (x.sharp || !g.whole(es)) continue;
    double factor[2] = {0, 0};
    for (int end = 0; end < 2; ++end) {
      const int vert = end ? x.b : x.a;
      if (!odd_[size_t(vert)]) continue;
      int folds = 0;
      for (int q : edgesAt_[size_t(vert)]) folds += e[size_t(q)].sharp;
      // Where a single fold runs out the form is smooth all round. The patches go all the way round there too,
      // and what their sides happen to say would hardly ever close: only sides all in one line would.
      if (folds < 2) {
        const int m = int(facesAt_[size_t(vert)].size());
        factor[end] = m == 4 ? (folds ? 1e-9 : 0) : 2 * std::cos(2 * kPi / m);  // not 0: across a fold nothing else sees to it
        if (m == 3) factor[end] = -1;
      } else {
        factor[end] = fan(vert, g.edges[size_t(es)]);
        if (std::abs(factor[end]) < 1e-3) factor[end] = 0;
      }
    }
    for (int t = 0; t < n; ++t) {
      // away from such corners the patches agree already
      if (!((factor[0] != 0 && t < fd.rows) || (factor[1] != 0 && n - 1 - t < fd.rows))) continue;
      std::map<int, double> row;
      row[g.beside(es, 0, t)] += 1, row[g.beside(es, 1, t)] += 1, row[g.edgePoint(es, t)] -= 2;
      for (int end = 0; end < 2; ++end) {
        if (factor[end] == 0) continue;
        const int r = end ? n - 1 - t : t;
        if (r >= fd.rows) continue;
        for (int q = 0; q < fd.rows && q + 1 < n; ++q) {
          const double w = fd.w[size_t(r * fd.rows + q)] * factor[end];
          if (w == 0) continue;
          row[g.edgePoint(es, end ? n - 2 - q : q + 1)] -= w;
          row[g.edgePoint(es, end ? n - 1 - q : q)] += w;
        }
      }
      for (auto [i, w] : row)
        if (std::abs(w) > 1e-12) col.push_back(i), val.push_back(w);
      start.push_back(int(col.size()));
    }
  }
  const size_t rows = start.size() - 1;
  if (!rows) return;
  std::vector<int> cstart(size_t(g.points) + 1, 0), crow(col.size());
  std::vector<double> cval(col.size());
  for (int q : col) ++cstart[size_t(q) + 1];
  for (int i = 0; i < g.points; ++i) cstart[size_t(i) + 1] += cstart[size_t(i)];
  {
    std::vector<int> next(cstart.begin(), cstart.end() - 1);
    for (size_t i = 0; i < rows; ++i)
      for (int q = start[i]; q < start[i + 1]; ++q) {
        const int at = next[size_t(col[size_t(q)])]++;
        crow[size_t(at)] = int(i), cval[size_t(at)] = val[size_t(q)];
      }
  }
  // where the conditions beside a fold all but contradict each other, a hair's breadth of kink is better than a wild move
  constexpr double soft = 1e-3;
  std::vector<Vec3> r(rows), z(rows), p(rows), q(rows), move(size_t(g.points));
  std::vector<double> pre(rows);
  auto times = [&](const std::vector<Vec3>& in, std::vector<Vec3>& out) {
    inParallel(rows, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Vec3 a;
        for (int j = start[i]; j < start[i + 1]; ++j) a += in[size_t(col[size_t(j)])] * val[size_t(j)];
        out[i] = a;
      }
    });
  };
  auto spread = [&](const std::vector<Vec3>& in, std::vector<Vec3>& out) {
    inParallel(size_t(g.points), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Vec3 a;
        for (int j = cstart[i]; j < cstart[i + 1]; ++j) a += in[size_t(crow[size_t(j)])] * cval[size_t(j)];
        out[i] = a * moves[i];
      }
    });
  };
  for (size_t i = 0; i < rows; ++i) {
    double d = 0;
    for (int j = start[i]; j < start[i + 1]; ++j) d += val[size_t(j)] * val[size_t(j)] * moves[size_t(col[size_t(j)])];
    pre[i] = d > 1e-9 ? 1 / d : 0;
  }
  // Where the slopes can't agree without it, a point would be thrown far out: none moves by more than a cell, as
  // the corners of its patches measure one. A kink there does less harm.
  std::vector<double> most(size_t(g.points), 1e300);
  for (int fs = 0; fs < int(g.faces.size()); ++fs) {
    const auto& own = f[size_t(g.faces[size_t(fs)])].corner;
    double side = 0;
    for (int j = 0; j < 4; ++j) side += (v[size_t(own[size_t(j)])] - v[size_t(own[size_t((j + 1) % 4)])]).length() / 4;
    for (int b = 0; b < n; ++b)
      for (int a = 0; a < n; ++a) {
        double& m = most[size_t(g.id(fs, a, b))];
        m = std::min(m, side / k);
      }
  }
  const std::vector<Vec3> start_ = c;
  for (int round = 0; round < 2; ++round) {
    times(c, r);
    for (size_t i = 0; i < rows; ++i) r[i] = pre[i] > 0 ? -r[i] : Vec3{};
    std::vector<Vec3> l(rows);
    auto dot3 = [&](const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
      Vec3 t;
      for (size_t i = 0; i < rows; ++i) t += {a[i].x * b[i].x, a[i].y * b[i].y, a[i].z * b[i].z};
      return t;
    };
    for (size_t i = 0; i < rows; ++i) z[i] = r[i] * pre[i], p[i] = z[i];
    Vec3 gamma = dot3(r, z);
    const double first = gamma.x + gamma.y + gamma.z;
    for (int it = 0; it < 400 && first > 0; ++it) {
      if (gamma.x + gamma.y + gamma.z <= first * 1e-18) break;
      spread(p, move), times(move, q);
      for (size_t i = 0; i < rows; ++i) q[i] += p[i] * soft;
      const Vec3 h = dot3(p, q);
      const Vec3 al{h.x > 0 ? gamma.x / h.x : 0, h.y > 0 ? gamma.y / h.y : 0, h.z > 0 ? gamma.z / h.z : 0};
      for (size_t i = 0; i < rows; ++i) {
        l[i] += {p[i].x * al.x, p[i].y * al.y, p[i].z * al.z};
        r[i] -= {q[i].x * al.x, q[i].y * al.y, q[i].z * al.z};
        z[i] = r[i] * pre[i];
      }
      const Vec3 next = dot3(r, z);
      const Vec3 be{gamma.x > 0 ? next.x / gamma.x : 0, gamma.y > 0 ? next.y / gamma.y : 0, gamma.z > 0 ? next.z / gamma.z : 0};
      gamma = next;
      for (size_t i = 0; i < rows; ++i) p[i] = z[i] + Vec3{p[i].x * be.x, p[i].y * be.y, p[i].z * be.z};
    }
    spread(l, move);
    for (size_t i = 0; i < c.size(); ++i) {
      c[i] += move[i];
      const Vec3 all = c[i] - start_[i];
      if (const double l2 = all.length(); l2 > most[i]) c[i] = start_[i] + all * (most[i] / l2);
    }
  }
  for (int fs = 0; fs < int(g.faces.size()); ++fs)
    for (int b = 0; b < n; ++b)
      for (int a = 0; a < n; ++a) f[size_t(g.faces[size_t(fs)])].at(a, b) = c[size_t(g.id(fs, a, b))];
}

SplineSkin::Report SplineSkin::fit(const Skin& on, const Folds& folds, const Quads& q, const SkinOptions& how, const Progress& progress) {
  const int k0 = std::max(2, how.cells);
  for (auto& x : e) x.sharp = x.sharp || !how.tangent;
  findOdd();
  thin_.assign(f.size(), 1), stiff_.assign(f.size(), 1), wide_.assign(f.size(), 1);
  for (size_t p = 0; p < f.size(); ++p) {
    const auto& c = f[p].corner;
    auto len = [&](int a, int b) { return (v[size_t(c[size_t(a)])] - v[size_t(c[size_t(b)])]).length(); };
    const double along = len(0, 1) + len(2, 3), across = len(1, 2) + len(3, 0);
    wide_[p] = float(std::clamp(along * along / std::max(across * across, 1e-300), 1 / 100., 100.));
  }
  // ---- flat patches between the corners, to find the first places on
  for (auto& p : f) {
    p.k = k0, p.c.resize(size_t((k0 + 3) * (k0 + 3)));
    for (int j = 0; j < k0 + 3; ++j)
      for (int i = 0; i < k0 + 3; ++i) {
        const double a = greville(i, k0) / k0, b = greville(j, k0) / k0;
        p.at(i, j) = v[size_t(p.corner[0])] * ((1 - a) * (1 - b)) + v[size_t(p.corner[1])] * (a * (1 - b)) + v[size_t(p.corner[2])] * (a * b) + v[size_t(p.corner[3])] * ((1 - a) * b);
      }
  }
  // ---- points along the folds and borders, on the side of the patch that ends there
  std::vector<Sample> rims;
  // points on folds have their places on both sides of it
  std::vector<Vec3> points = q.place;
  std::vector<int> onLine = q.line;
  points.insert(points.end(), q.fine.p.begin(), q.fine.p.end()), onLine.insert(onLine.end(), q.fine.line.begin(), q.fine.line.end());
  Places foldSpot(points.size());
  {
    std::vector<std::vector<int>> of(size_t(folds.lines()));
    for (int i = 0; i < int(e.size()); ++i)
      if (e[size_t(i)].line >= 0) of[size_t(e[size_t(i)].line)].push_back(i);
    std::vector<std::vector<int>> lie(size_t(folds.lines()));
    for (int i = 0; i < int(points.size()); ++i)
      if (onLine[size_t(i)] >= 0) lie[size_t(onLine[size_t(i)])].push_back(i);
    size_t at = 0;
    while (at < folds.piece.size()) {
      const int line = folds.piece[at].line;
      std::vector<int> run{folds.piece[at].a};
      while (at < folds.piece.size() && folds.piece[at].line == line) run.push_back(folds.piece[at].b), ++at;
      std::vector<double> far(run.size(), 0);
      for (size_t i = 1; i < run.size(); ++i) far[i] = far[i - 1] + (on.s.v[size_t(run[i])] - on.s.v[size_t(run[i - 1])]).length();
      const double all = far.back();
      const bool ring = run.front() == run.back();
      auto place = [&](const Vec3& p) {  // how far along the line a point lies
        double best = 1e300, s = 0;
        for (size_t i = 1; i < run.size(); ++i) {
          const Vec3 a = on.s.v[size_t(run[i - 1])], d = on.s.v[size_t(run[i])] - a;
          const double l = d.dot(d), t = l > 0 ? std::clamp((p - a).dot(d) / l, 0.0, 1.0) : 0;
          const double w = (a + d * t - p).length();
          if (w < best) best = w, s = far[i - 1] + (far[i] - far[i - 1]) * t;
        }
        return s;
      };
      auto point = [&](double s) {
        if (ring) s = s - all * std::floor(s / all);
        size_t i = size_t(std::upper_bound(far.begin(), far.end(), s) - far.begin());
        i = std::clamp<size_t>(i, 1, far.size() - 1);
        const double l = far[i] - far[i - 1], t = l > 0 ? std::clamp((s - far[i - 1]) / l, 0.0, 1.0) : 0;
        return on.s.v[size_t(run[i - 1])] * (1 - t) + on.s.v[size_t(run[i])] * t;
      };
      std::vector<double> lieAt;
      for (int i : lie[size_t(line)]) lieAt.push_back(place(points[size_t(i)]));
      for (int i : of[size_t(line)]) {
        const Edge& x = e[size_t(i)];
        double a = place(v[size_t(x.a)]), b = place(v[size_t(x.b)]);
        if (ring) {
          if (b - a > all / 2) a += all;
          else if (a - b > all / 2) b += all;
        }
        // every point of the line on this stretch, and some between them
        const double lo = std::min(a, b), hi = std::max(a, b);
        for (size_t j = 0; j < lieAt.size(); ++j)
          for (double y : {lieAt[j], lieAt[j] + all}) {
            if ((y > lieAt[j] && !ring) || y < lo - 1e-9 * all || y > hi + 1e-9 * all || hi <= lo) continue;
            const double t = std::clamp((y - a) / (b - a), 0.0, 1.0);
            for (int h = 0; h < 2; ++h)
              if (x.face[h] >= 0) {
                const UV p = onSide(x.side[h], f[size_t(x.face[h])].forward[size_t(x.side[h])] ? t : 1 - t);
                foldSpot[size_t(lie[size_t(line)][j])][size_t(h)] = {x.face[h], float(p.u), float(p.v)};
              }
          }
        std::vector<double> s;
        const int least = std::max(12, 4 * k0);
        for (int j = 0; j <= least; ++j) s.push_back(lo + (hi - lo) * j / least);
        for (double w : far)
          for (double y : {w, w + all})
            if ((y == w || ring) && y > lo && y < hi) s.push_back(y);
        for (double y : s) {
          double t = hi > lo ? (y - a) / (b - a) : 0;
          const int k = x.side[0];
          const UV p = onSide(k, f[size_t(x.face[0])].forward[size_t(k)] ? t : 1 - t);
          rims.push_back({x.face[0], float(p.u), float(p.v), 1, (signed char)k, -1, 1, point(y), {0, 0, 0}});
        }
      }
    }
  }
  // Where folds meet or end, the corner of the patches has its own place. The points of a fold slide along
  // it, and could not keep the corner from running on past them.
  for (size_t c = 0; c < v.size(); ++c) {
    if (!corner_[c]) continue;
    int face = -1, k = 0;
    for (int x : edgesAt_[c])
      if (e[size_t(x)].line >= 0) face = e[size_t(x)].face[0];
    if (face < 0) continue;
    while (k < 3 && f[size_t(face)].corner[size_t(k)] != int(c)) ++k;
    rims.push_back({face, k == 1 || k == 2 ? 1.f : 0.f, k >= 2 ? 1.f : 0.f, 30, 4, -1, 1, v[c], {0, 0, 0}});
  }
  std::vector<int> all(f.size());
  std::iota(all.begin(), all.end(), 0);
  const int passes = 5;
  {
    Stage g(*this, all, k0);
    g.bind();
    // ---- where the points of the even mesh lie on the patches
    if (progress) progress("spreading the form over " + std::to_string(f.size()) + " patches");
    layOut(q, foldSpot);
    doubt_ = 4 * how.tolerance;
    if (how.knots > 0 && knots > how.knots) return {};
    Vec3 centre;
    for (auto& p : v) centre += p / double(v.size());
    for (auto& p : f) p.c.assign(p.c.size(), centre);  // all in one place, which is as smooth as can be
    // a few dozen points a cell are plenty for the broad strokes; the rest come in at the end
    const size_t every = std::max<size_t>(1, place_.size() / (f.size() * size_t(k0 * k0) * 24));
    sample(every, rims);
    if (progress) progress("smoothing " + std::to_string(f.size()) + " patches");
    // (the broad strokes are never smoothed less than usual: a patch with no point of the mesh on it would fly off)
    const double broad = how.broad > 0 ? how.broad : how.fairness;
    solve(g, 0.05 * broad, 120, true, progress);
    // Where a patch stands far off the form now, the patches run slantwise over a rim or a strip of one has
    // nothing on it. That hardly mends later, and so tells a poor layout early.
    std::vector<char> off(f.size(), 0);
    inParallel(f.size() + 499, [&](size_t from, size_t to) {
      for (size_t p = from; p < std::min(to, f.size()); ++p) {
        const int i = int(p);
        const double wide = std::sqrt((eval(i, 0.5, 0) - eval(i, 0.5, 1)).length() * (eval(i, 0, 0.5) - eval(i, 1, 0.5)).length());
        for (int j = 0; j < 64 && !off[p]; ++j) {
          Vec3 du, dv;
          const Vec3 at = eval(i, (j % 8 + 0.5) / 8, (j / 8 + 0.5) / 8, &du, &dv);
          off[p] = (on.nearest(at, du.cross(dv)) - at).length() > 0.3 * wide;
        }
      }
    });
    bare = int(std::count(off.begin(), off.end(), 1));
    if (how.draft) return {};
    const double fair[] = {0.02, 0.01, 0.005, 0.003, 0.002};
    for (int it = 0; it < passes; ++it) {
      if (progress) progress("fitting " + std::to_string(f.size()) + " patches, pass " + std::to_string(it + 1) + " of " + std::to_string(passes));
      if (it) walkAll(true);
      if (it) stiffen();
      solve(g, fair[it] * broad, 50, true, progress);
      if (it >= passes - 2 && how.tangent) smooth(k0);
    }
    slides_ = true;
    if (every > 1) {
      sample(1, rims);
      walkAll(true);
    }
  }
  return finer(on, how, progress, false);
}

// Finer cells where the mesh is still too far; without `go` it only says how things stand.
// Where no point of the mesh came to lie on a cell of a patch nothing would hold the surface there. It
// gets one: the place on the mesh's own triangle that covers the middle of the cell.
void SplineSkin::fill(const Skin& on) {
  std::erase_if(s_, [](const Sample& q) { return q.rim == kFilled; });
  sort();
  std::vector<std::vector<int>> bare(f.size());  // of each patch the number of its sample for the cell, -1 = needs none
  std::vector<std::vector<Sample>> more(f.size());
  inParallel(f.size(), [&](size_t from, size_t to) {
    for (size_t p = from; p < to; ++p) {
      const int k = f[p].k;
      bare[p].assign(size_t(k) * size_t(k), 0);
      for (int i = from_[p]; i < from_[p + 1]; ++i)
        if (const Sample& q = s_[size_t(i)]; q.w > 0) bare[p][size_t(std::min(int(q.v * float(k)), k - 1) * k + std::min(int(q.u * float(k)), k - 1))] = -1;
      if (std::find(bare[p].begin(), bare[p].end(), 0) == bare[p].end()) bare[p].clear();
    }
  });
  for (int t = 0; t < int(even_.size()); ++t) {
    const Tri& u = even_[size_t(t)];
    int seen[6], n = 0;
    for (int i : u)
      for (auto& s : at_[size_t(i)])
        if (s.face >= 0 && !bare[size_t(s.face)].empty() && std::find(seen, seen + n, s.face) == seen + n) seen[n++] = s.face;
    for (int z = 0; z < n; ++z) {
      const int p = seen[z], k = f[size_t(p)].k;
      UV c[3];
      if (this->seen(at_, t, c, p) < 0) continue;
      const double x[3] = {c[0].u, c[1].u, c[2].u}, y[3] = {c[0].v, c[1].v, c[2].v};
      const double whole = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
      if (whole <= 0) continue;
      const int a0 = std::max(0, int(std::ceil(std::min({x[0], x[1], x[2]}) * k - 0.5))), a1 = std::min(k - 1, int(std::floor(std::max({x[0], x[1], x[2]}) * k - 0.5)));
      const int b0 = std::max(0, int(std::ceil(std::min({y[0], y[1], y[2]}) * k - 0.5))), b1 = std::min(k - 1, int(std::floor(std::max({y[0], y[1], y[2]}) * k - 0.5)));
      for (int b = b0; b <= b1; ++b)
        for (int a = a0; a <= a1; ++a) {
          int& has = bare[size_t(p)][size_t(b * k + a)];
          if (has) continue;
          const double cu = (a + 0.5) / k, cv = (b + 0.5) / k;
          const double w1 = ((cu - x[0]) * (y[2] - y[0]) - (cv - y[0]) * (x[2] - x[0])) / whole, w2 = ((x[1] - x[0]) * (cv - y[0]) - (y[1] - y[0]) * (cu - x[0])) / whole, w0 = 1 - w1 - w2;
          if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
          has = 1;
          more[size_t(p)].push_back({p, float(cu), float(cv), 0.5f, kFilled, -1, 1, place_[size_t(u[0])] * w0 + place_[size_t(u[1])] * w1 + place_[size_t(u[2])] * w2, {0, 0, 0}});
        }
    }
  }
  // A patch that none of the mesh's points or triangles fell on has nothing to hold it, and its control points
  // can swing far off. It is held flat between its corners.
  for (size_t p = 0; p < f.size(); ++p) {
    if (from_[p + 1] > from_[p] || !more[p].empty()) continue;
    const auto& c = f[p].corner;
    const Vec3 a = v[size_t(c[0])], b = v[size_t(c[1])], d = v[size_t(c[2])], e_ = v[size_t(c[3])];
    const int k = f[p].k;
    for (int j = 0; j < k; ++j)
      for (int i = 0; i < k; ++i) {
        const double u = (i + 0.5) / k, w = (j + 0.5) / k;
        more[p].push_back({int(p), float(u), float(w), 0.5f, kFilled, -1, 1, (a * (1 - u) + b * u) * (1 - w) + (e_ * (1 - u) + d * u) * w, {0, 0, 0}});
      }
  }
  // the nearest place on the mesh does as well when it is close to that, and leaves the lines on the skin as they are
  inParallel(f.size(), [&](size_t from, size_t to) {
    for (size_t p = from; p < to; ++p)
      for (Sample& q : more[p]) {
        Vec3 du, dv;
        int t = -1;
        const Vec3 at = eval(int(p), q.u, q.v, &du, &dv), flat = on.nearest(at, du.cross(dv), &t), near = on.raised(t, flat);
        const double off = (at - q.to).length();
        if ((near - q.to).length() < 0.25 * std::min(du.length(), dv.length()) || (off > doubt_ && (at - near).length() < std::min(0.25 * off, doubt_))) q.to = near;
      }
  });
  for (auto& m : more) s_.insert(s_.end(), m.begin(), m.end());
  sort();
}

SplineSkin::Report SplineSkin::finer(const Skin& on, const SkinOptions& how, const Progress& progress, bool go) {
  const double tol = how.tolerance, asked = std::max(how.asked, tol);
  const int k0 = std::max(2, how.cells);
  Report r;
  std::vector<float> off(s_.size());
  auto check = [&] {
    walkAll(true);
    fill(on);
    off.resize(s_.size());
    inParallel(s_.size(), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) off[i] = float((eval(s_[i].face, s_[i].u, s_[i].v) - s_[i].to).length());
    });
    r.max = r.mean = r.rms = r.rimMax = 0, r.points = 0;
    size_t in = 0, rin = 0, rn = 0;
    for (size_t i = 0; i < s_.size(); ++i) {
      if (s_[i].rim >= 0) {
        r.rimMax = std::max(r.rimMax, double(off[i])), rin += off[i] <= asked, ++rn;
        continue;
      }
      if (s_[i].rim == kFilled || s_[i].w <= 0) continue;
      r.max = std::max(r.max, double(off[i])), r.mean += off[i], r.rms += double(off[i]) * off[i], in += off[i] <= asked, ++r.points;
    }
    if (r.points) r.mean /= double(r.points), r.rms = std::sqrt(r.rms / double(r.points)), r.within = double(in) / double(r.points);
    r.rimWithin = rn ? double(rin) / double(rn) : 1;
  };
  // Finer cells are of use where the cells that miss hold several points of the mesh each.
  auto dense = [&](size_t p, int k) {
    std::unordered_map<int, int> bad;
    auto cell = [&](const Sample& q) { return std::min(int(q.v * float(k)), k - 1) * k + std::min(int(q.u * float(k)), k - 1); };
    for (int i = from_[p]; i < from_[p + 1]; ++i)
      if (off[size_t(i)] > tol) bad[cell(s_[size_t(i)])] = 0;
    int in = 0;
    for (int i = from_[p]; i < from_[p + 1]; ++i)
      if (const auto it = bad.find(cell(s_[size_t(i)])); it != bad.end()) ++it->second, ++in;
    return in >= 1.5 * double(bad.size());
  };
  check();
  if (go)
    for (auto& x : stiff_) x = std::min(x, 8.f);  // it kept the broad strokes from folding; the detail has its own mind
  std::vector<float> before(f.size(), 1e30f);  // how far each patch missed when its cells were twice the size
  for (int round = 0; go && how.adaptive && round < 40; ++round) {
    // patches that miss; what is wrong close to a side can only be put right with the patch beyond
    // it, and those round a corner where the slopes are matched go together
    std::vector<char> mark(f.size(), 0);
    bool any = false, tooFine = false;
    // nor are cells made so small that most of them would hold no point of the mesh: nothing ties those
    auto may = [&](int p) {
      const int k = 2 * f[size_t(p)].k;
      return (how.most == 0 || k <= how.most) && (k <= 2 * k0 || double(k) * k <= 8.0 * double(from_[size_t(p) + 1] - from_[size_t(p)]));
    };
    auto want = [&](int p) {
      if (!mark[size_t(p)] && may(p)) mark[size_t(p)] = 1, any = true;
    };
    for (size_t p = 0; p < f.size(); ++p) {
      const int k = f[p].k;
      int bad = 0, rimBad = 0, rims = 0;
      const int many = from_[p + 1] - from_[p];
      const double reach = 2.5 / (2 * k);
      std::array<int, 4> near{};
      double worst = 0;
      for (int i = from_[p]; i < from_[p + 1]; ++i) {
        const Sample& q = s_[size_t(i)];
        rims += q.rim >= 0;
        if (off[size_t(i)] <= tol) continue;
        (q.rim >= 0 ? rimBad : bad) += 1, worst = std::max(worst, double(off[size_t(i)]));
        const bool at[4] = {q.v < reach, q.u > 1 - reach, q.v > 1 - reach, q.u < reach};
        for (int j = 0; j < 4; ++j) near[size_t(j)] += at[j] && q.rim != j;
      }
      if (!rimBad && bad <= std::max(0.0, how.stray * many) && worst <= 4 * tol) continue;
      // first the patches beyond a side that are still coarser
      bool waits = false;
      for (int j = 0; j < 4; ++j) {
        const Edge& x = e[size_t(f[p].edge[size_t(j)])];
        if (near[size_t(j)] <= (rimBad ? 0 : int(0.1 * bad)) || x.sharp) continue;
        const int h = x.face[0] == int(p) ? x.face[1] : x.face[0];
        if (f[size_t(h)].k < k && may(h)) want(h), waits = true;
      }
      if (waits) continue;
      // finer than the mesh's own points there is nothing to follow
      if (rimBad ? k > 4 * k0 && rims < 2 * k : !dense(p, k)) {
        tooFine = true;
        continue;
      }
      // where finer cells bring little there is something no surface will follow
      if (k >= 4 * k0 && worst > 0.7 * double(before[p])) continue;
      before[p] = float(worst);
      want(int(p));
      for (int j = 0; j < 4; ++j) {
        const Edge& x = e[size_t(f[p].edge[size_t(j)])];
        if (x.face[1] < 0 || (x.sharp ? !rimBad : near[size_t(j)] <= (rimBad ? 0 : int(0.1 * bad)))) continue;
        for (int h : x.face)
          if (f[size_t(h)].k <= k) want(h);
      }
    }
    if (tooFine) r.meshLimit = true;
    if (!any) break;
    for (bool more = true; more;) {
      more = false;
      for (size_t c = 0; c < v.size(); ++c) {
        if (!odd_[c]) continue;
        int fine = 0;  // the cells they will have
        for (int p : facesAt_[c]) fine = std::max(fine, f[size_t(p)].k * (mark[size_t(p)] ? 2 : 1));
        for (int p : facesAt_[c])
          if (!mark[size_t(p)] && f[size_t(p)].k < fine && may(p)) mark[size_t(p)] = 1, more = true;
      }
    }
    // the coarsest of them now, with their neighbours that have cells of the new size already
    int k = 1 << 30;
    for (size_t p = 0; p < f.size(); ++p)
      if (mark[p]) k = std::min(k, f[p].k);
    std::vector<int> which;
    for (int p = 0; p < int(f.size()); ++p)
      if (mark[size_t(p)] && f[size_t(p)].k == k) which.push_back(p);
    std::vector<int> together = which;
    {
      std::vector<char> in(f.size(), 0);
      for (int p : which) in[size_t(p)] = 1;
      for (int p : which)
        for (int c : f[size_t(p)].corner)
          for (int h : facesAt_[size_t(c)])
            if (!in[size_t(h)] && f[size_t(h)].k == 2 * k) in[size_t(h)] = 1, together.push_back(h);
      std::sort(together.begin(), together.end());
    }
    {
      // what the finer cells take: the control points several times over, and the rows that tie them
      double now = 0;
      for (auto& p : f) now += double(p.c.size()) * sizeof(Vec3);
      const double each = double(2 * k + 3) * (2 * k + 3) * 400, room = how.memory - now - double(s_.size()) * (sizeof(Sample) + 8);
      if (each * double(together.size()) > room) {
        r.outOfMemory = true;
        break;
      }
    }
    if (progress) progress("finer cells on " + std::to_string(which.size()) + " of " + std::to_string(f.size()) + " patches (" + std::to_string(2 * k + 3) + " control points a side)");
    const Refine rf = refine(k);
    inParallel(which.size(), [&](size_t from, size_t to) {
      for (size_t i = from; i < to; ++i) {
        Face& p = f[size_t(which[i])];
        const int a = k + 3, b = 2 * k + 3;
        std::vector<Vec3> half(size_t(a * b)), full(size_t(b * b));
        for (int y = 0; y < a; ++y)
          for (int x = 0; x < b; ++x)
            for (int t = 0; t < 4; ++t) half[size_t(y * b + x)] += p.c[size_t(y * a + rf.first[size_t(x)] + t)] * rf.w[size_t(x)][size_t(t)];
        for (int y = 0; y < b; ++y)
          for (int x = 0; x < b; ++x)
            for (int t = 0; t < 4; ++t) full[size_t(y * b + x)] += half[size_t((rf.first[size_t(y)] + t) * b + x)] * rf.w[size_t(y)][size_t(t)];
        p.k = 2 * k, p.c = std::move(full);
      }
    });
    r.refined += int(which.size());
    Stage g(*this, together, 2 * k);
    g.bind();
    std::vector<std::vector<Vec3>> was;
    for (int p : together) was.push_back(f[size_t(p)].c);
    const std::vector<Sample> placed = s_;
    const std::vector<int> placedFrom = from_;
    const Places before_ = at_;
    const std::vector<char> already = turned(on, together);
    // detail must not turn a patch back on itself: where it does, the patch is held stiffer and the
    // step is taken again, and if nothing helps not at all
    for (int go = 0;; ++go) {
      for (int it = 0; it < 2; ++it) {
        if (it) walkAll(true);
        solve(g, 0.004 * how.fairness, 40, false, progress);
        if (how.tangent) smooth(2 * k);
      }
      const std::vector<char> now = turned(on, together);
      bool worse = false;
      for (size_t i = 0; i < together.size(); ++i) {
        if (!now[i] || already[i]) continue;
        worse = true;
        stiff_[size_t(together[i])] *= 20;
        for (int c : f[size_t(together[i])].corner)
          for (int h : facesAt_[size_t(c)]) stiff_[size_t(h)] *= 3;
      }
      if (!worse) break;
      for (size_t i = 0; i < together.size(); ++i) f[size_t(together[i])].c = was[i];
      s_ = placed, from_ = placedFrom, at_ = before_;
      if (go == 3) break;
    }
    check();
  }
  if (go && heal(on, how, progress)) check();
  for (auto& p : f) r.finest = std::max(r.finest, p.k), r.control += p.c.size();
  for (size_t p = 0; p < f.size(); ++p)
    if (std::any_of(off.begin() + from_[p], off.begin() + from_[p + 1], [&](float d) { return d > 4 * asked; })) r.far.push_back(int(p));
  return r;
}

// Patches that still turn back on themselves or run through each other are held stiffer, with those
// round them, as long as that helps: a little farther from the mesh is better than a surface that can't be cut.
bool SplineSkin::heal(const Skin& on, const SkinOptions& how, const Progress& progress) {
  std::vector<int> all(f.size());
  std::iota(all.begin(), all.end(), 0);
  auto wrong = [&] {
    std::vector<char> bad = turned(on, all);
    for (int p : crossing()) bad[size_t(p)] = 1;
    for (int p : buckled()) bad[size_t(p)] = 1;
    return bad;
  };
  auto price = [&](const std::vector<char>& bad) {  // to lose the form on a patch is half as bad
    std::vector<char> lost(f.size(), 0);
    inParallel(f.size() + 499, [&](size_t from, size_t to) {
      for (size_t p = from; p < std::min(to, f.size()); ++p)
        for (int i = from_[p]; i < from_[p + 1] && !lost[p]; ++i) {
          const Sample& q = s_[size_t(i)];
          lost[p] = q.w > 0 && q.rim != kFilled && (eval(q.face, q.u, q.v) - q.to).length() > 3 * how.tolerance;
        }
    });
    return double(std::count(bad.begin(), bad.end(), 1)) + 2 * double(std::count(lost.begin(), lost.end(), 1));
  };
  std::vector<char> bad = wrong();
  int many = int(std::count(bad.begin(), bad.end(), 1));
  double cost = price(bad);
  bool changed = false;
  for (int go = 0, idle = 0; many && go < 8 && idle < 3; ++go) {
    if (progress) progress("smoothing " + std::to_string(many) + " patches that fold or cross");
    std::vector<char> in = bad;
    const std::vector<float> stiffWas = stiff_;  // a repair that is not taken must leave no stiffness behind
    for (size_t p = 0; p < f.size(); ++p) stiff_[p] = std::min(stiff_[p], 1e5f);
    for (size_t p = 0; p < f.size(); ++p)
      if (bad[p]) {
        stiff_[p] *= 8;
        for (int c : f[p].corner)
          for (int h : facesAt_[size_t(c)])
            if (!bad[size_t(h)]) in[size_t(h)] = 1, stiff_[size_t(h)] *= 2;
      }
    std::set<int> sizes;
    for (size_t p = 0; p < f.size(); ++p)
      if (in[p]) sizes.insert(f[p].k);
    std::vector<std::vector<Vec3>> was(f.size());
    for (size_t p = 0; p < f.size(); ++p)
      if (sizes.count(f[p].k)) was[p] = f[p].c;
    const std::vector<Sample> placed = s_;
    const std::vector<int> placedFrom = from_;
    const Places before = at_;
    for (int k : sizes) {
      std::vector<int> some;
      for (int p : all)
        if (in[size_t(p)] && f[size_t(p)].k == k) some.push_back(p);
      Stage g(*this, some, k);
      g.bind();
      for (int it = 0; it < 3; ++it) {
        if (it) walkAll(true);
        solve(g, 0.004 * (how.broad > 0 ? how.broad : how.fairness), 100, true, progress);
        if (how.tangent) smooth(k);
      }
    }
    std::vector<char> now = wrong();
    const int left = int(std::count(now.begin(), now.end(), 1));
    walkAll(true);
    const double c = price(now);
    if (c < cost) {
      cost = c, many = left, bad = std::move(now), idle = 0, changed = true;
    } else {
      for (size_t p = 0; p < f.size(); ++p)
        if (!was[p].empty()) f[p].c = std::move(was[p]);
      s_ = placed, from_ = placedFrom, at_ = before;
      stiff_ = stiffWas;
      ++idle;
    }
  }
  if (changed && how.tangent) {
    std::set<int> sizes;
    for (auto& p : f) sizes.insert(p.k);
    std::vector<std::vector<Vec3>> was(f.size());
    for (size_t p = 0; p < f.size(); ++p) was[p] = f[p].c;
    for (int k : sizes) smooth(k);
    if (price(wrong()) > cost)
      for (size_t p = 0; p < f.size(); ++p) f[p].c = std::move(was[p]);
  }
  return changed;
}

// ---- checks -------------------------------------------------------------------------------------------

// A corner and a side are said by the patch with the fewest cells; the others there take it over, in their own cells.
void SplineSkin::stitch() {
  auto corner = [](Face& p, int i) -> Vec3& {
    const int n = p.k + 3;
    return p.at(i == 1 || i == 2 ? n - 1 : 0, i >= 2 ? n - 1 : 0);
  };
  for (size_t c = 0; c < v.size(); ++c) {
    int from = -1, which = 0;
    for (int p : facesAt_[c])
      for (int i = 0; i < 4; ++i)
        if (f[size_t(p)].corner[size_t(i)] == int(c) && (from < 0 || f[size_t(p)].k < f[size_t(from)].k)) from = p, which = i;
    if (from < 0) continue;
    const Vec3 at = corner(f[size_t(from)], which);
    for (int p : facesAt_[c])
      for (int i = 0; i < 4; ++i)
        if (f[size_t(p)].corner[size_t(i)] == int(c)) corner(f[size_t(p)], i) = at;
  }
  auto side = [](Face& p, int s, int t) -> Vec3& {  // t along the side's own direction
    const int n = p.k + 3, w = p.forward[size_t(s)] ? t : n - 1 - t;
    return s == 0 ? p.at(w, 0) : s == 1 ? p.at(n - 1, w) : s == 2 ? p.at(n - 1 - w, n - 1) : p.at(0, n - 1 - w);
  };
  for (const Edge& q : e) {
    if (q.face[1] < 0) continue;
    const int a = f[size_t(q.face[1])].k < f[size_t(q.face[0])].k ? 1 : 0;
    Face &from = f[size_t(q.face[a])], &to = f[size_t(q.face[1 - a])];
    std::vector<Vec3> row;
    for (int t = 0; t < from.k + 3; ++t) row.push_back(side(from, q.side[a], t));
    for (int k = from.k; k < to.k; k *= 2) {
      const Refine rf = refine(k);
      std::vector<Vec3> fine(size_t(2 * k + 3));
      for (int i = 0; i < 2 * k + 3; ++i)
        for (int t = 0; t < 4; ++t) fine[size_t(i)] += row[size_t(rf.first[size_t(i)] + t)] * rf.w[size_t(i)][size_t(t)];
      row.swap(fine);
    }
    if (int(row.size()) != to.k + 3) continue;
    for (int t = 0; t < to.k + 3; ++t) side(to, q.side[1 - a], t) = row[size_t(t)];
  }
}

std::pair<Vec3, double> SplineSkin::spot(int face) const {
  const Vec3 mid = eval(face, 0.5, 0.5);
  double far = 0;
  for (int c : f[size_t(face)].corner) far = std::max(far, (v[size_t(c)] - mid).length());
  return {mid, far};
}

// Which of these patches turn back on themselves somewhere: 1 for each that does.
std::vector<char> SplineSkin::turned(const Skin& on, const std::vector<int>& which) const {
  std::vector<char> out(which.size(), 0);
  inParallel(which.size() + 499, [&](size_t from, size_t to) {
    for (size_t i = from; i < std::min(to, which.size()); ++i) {
      const int p = which[i], per = std::min(2 * f[size_t(p)].k, 48);
      double all = 0, wrong = 0;
      for (int b = 0; b < per; ++b)
        for (int a = 0; a < per; ++a) {
          Vec3 du, dv;
          const Vec3 at = eval(p, (a + 0.5) / per, (b + 0.5) / per, &du, &dv), up = du.cross(dv);
          const double l = up.length();
          int t = -1;
          on.nearest(at, up, &t);
          all += l;
          if (t < 0 || on.n[size_t(t)].dot(up) < -0.3 * l) wrong += l;
        }
      out[i] = wrong > 0.003 * all;
    }
  });
  return out;
}

SplineSkin::Look SplineSkin::look(const Skin& on, double limit) const {
  std::vector<double> far(f.size(), 0), all(f.size(), 0), out(f.size(), 0), wrong(f.size(), 0);
  inParallel(f.size() + 499, [&](size_t from, size_t to) {
    for (size_t p = from; p < std::min(to, f.size()); ++p) {
      const int per = std::min(2 * f[p].k, 64);
      const double wide = (eval(int(p), 0.5, 0) - eval(int(p), 0.5, 1)).length() + (eval(int(p), 0, 0.5) - eval(int(p), 1, 0.5)).length();
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) {
          Vec3 du, dv, q;
          const Vec3 at = eval(int(p), (i + 0.5) / per, (j + 0.5) / per, &du, &dv), up = du.cross(dv);
          const double a = up.length(), d = on.tree->nearest(at, 1e300, q);
          far[p] = std::max(far[p], d), all[p] += a, out[p] += d > 1.5 * limit ? a : 0;
          int t = -1;
          const double w = (on.nearest(at, up, &t) - at).length();
          if (t < 0 || on.n[size_t(t)].dot(up) < -0.3 * a || (limit > 0 && w > std::max(3 * limit, 0.03 * wide))) wrong[p] += a;
        }
      const double cells = double(per) * per;
      all[p] /= cells, out[p] /= cells, wrong[p] /= cells;
    }
  });
  Look r;
  double area = 0;
  for (size_t p = 0; p < f.size(); ++p) {
    r.farthest = std::max(r.farthest, far[p]), r.away += out[p], area += all[p];
    if (wrong[p] > 0.005 * all[p]) r.folded.push_back(int(p));
    else if (limit > 0 && far[p] > 4 * limit) r.off.push_back(int(p));
  }
  r.away /= std::max(area, 1e-300);
  return r;
}

std::vector<int> SplineSkin::buckled() const {
  std::vector<char> bad(f.size(), 0);
  inParallel(f.size() + 499, [&](size_t from, size_t to) {
    std::vector<Vec3> n;
    // a part of a patch, looked at in `per` x `per` places
    auto turns = [&](int p, double u, double v, double wide, int per) {
      n.assign(size_t(per), {});
      for (int j = 0; j < per; ++j) {
        Vec3 last;
        for (int i = 0; i < per; ++i) {
          Vec3 du, dv;
          eval(p, u + wide * (i + 0.5) / per, v + wide * (j + 0.5) / per, &du, &dv);
          const Vec3 now = du.cross(dv);
          if ((i && now.dot(last) < 0) || (j && now.dot(n[size_t(i)]) < 0)) return true;
          last = n[size_t(i)] = now;
        }
      }
      return false;
    };
    for (size_t p = from; p < std::min(to, f.size()); ++p) {
      const int k = f[p].k;
      const double wide = std::min(1.0, 2.0 / k);
      bad[p] = turns(int(p), 0, 0, 1, k * (k > 48 ? 2 : 4));
      // it happens most at the corners, and in very little room there
      for (int c = 0; c < 4 && !bad[p]; ++c) bad[p] = turns(int(p), c == 1 || c == 2 ? 1 - wide : 0, c >= 2 ? 1 - wide : 0, wide, 40);
    }
  });
  std::vector<int> out;
  for (size_t p = 0; p < bad.size(); ++p)
    if (bad[p]) out.push_back(int(p));
  return out;
}

std::vector<int> SplineSkin::crossing() const {
  // as triangles, the points on borders shared
  const int per = f.size() > 8000 ? 8 : 16;
  Soup s;
  const int inner = int(v.size() + e.size() * size_t(per - 1)), own = (per - 1) * (per - 1);
  s.v.resize(size_t(inner) + f.size() * size_t(own));
  s.t.resize(f.size() * size_t(2 * per * per));
  auto id = [&](size_t p, int i, int j) {
    const bool u0 = i == 0, u1 = i == per, v0 = j == 0, v1 = j == per;
    if ((u0 || u1) && (v0 || v1)) return f[p].corner[v0 ? (u0 ? 0 : 1) : (u0 ? 3 : 2)];
    if (!(u0 || u1 || v0 || v1)) return inner + int(p) * own + (j - 1) * (per - 1) + i - 1;
    const int k = v0 ? 0 : u1 ? 1 : v1 ? 2 : 3, t = k == 0 ? i : k == 1 ? j : k == 2 ? per - i : per - j;
    return int(v.size()) + f[p].edge[size_t(k)] * (per - 1) + (f[p].forward[size_t(k)] ? t : per - t) - 1;
  };
  for (size_t p = 0; p < f.size(); ++p)
    for (int j = 0; j <= per; ++j)
      for (int i = 0; i <= per; ++i) {
        s.v[size_t(id(p, i, j))] = eval(int(p), double(i) / per, double(j) / per);
        if (i == per || j == per) continue;
        const size_t t = p * size_t(2 * per * per) + size_t(2 * (j * per + i));
        s.t[t] = {id(p, i, j), id(p, i + 1, j), id(p, i + 1, j + 1)}, s.t[t + 1] = {id(p, i, j), id(p, i + 1, j + 1), id(p, i, j + 1)};
      }
  const std::vector<char> bad = crossingFaces(s);
  std::vector<int> out;
  for (size_t t = 0; t < bad.size(); ++t)
    if (const int p = int(t / size_t(2 * per * per)); bad[t] && (out.empty() || out.back() != p)) out.push_back(p);
  return out;
}

double SplineSkin::worstKink(double* share, std::vector<int>* where) const {
  std::vector<double> worst(e.size(), -1);
  inParallel(e.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      const Edge& x = e[i];
      if (x.sharp) continue;
      for (double t : {0.01, 0.03, 0.08, 0.15, 0.3, 0.5, 0.7, 0.85, 0.92, 0.97, 0.99}) {
        Vec3 n[2];
        for (int s = 0; s < 2; ++s) {
          const UV p = onSide(x.side[s], f[size_t(x.face[s])].forward[size_t(x.side[s])] ? t : 1 - t);
          Vec3 du, dv;
          eval(x.face[s], p.u, p.v, &du, &dv);
          n[s] = du.cross(dv);
        }
        worst[i] = std::max(worst[i], angleBetween(n[0], n[1]));
      }
    }
  });
  double most = 0;
  size_t over = 0, all = 0;
  for (double w : worst)
    if (w >= 0) most = std::max(most, w), over += w > 1, ++all;
  if (where)
    for (size_t i = 0; i < e.size(); ++i)
      if (worst[i] > 5) where->push_back(e[i].face[0]);
  if (share) *share = all ? double(over) / double(all) : 0;
  return most;
}

}  // namespace ak::reverse
