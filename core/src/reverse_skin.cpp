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
// further on; no way leads over a fold.
bool SplineSkin::seenFrom(int face, int other, double& u, double& w) const {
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
  for (int k = 0; k < 4; ++k)
    if (beside(face, k) == other) {
      over(face, k, u, w);
      return true;
    }
  for (int k = 0; k < 4; ++k) {
    const int g = beside(face, k);
    if (g < 0) continue;
    for (int l = 0; l < 4; ++l)
      if (beside(g, l) == other) {
        over(g, l, u, w), over(face, k, u, w);
        return true;
      }
  }
  return false;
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
std::vector<std::array<Quads::Spot, 2>> SplineSkin::relax(const Quads& q, const std::vector<std::array<Quads::Spot, 2>>& onFold) {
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
      Sample s{q.spot[i].face, q.spot[i].u, q.spot[i].v, 1, -1, q.place[i], {0, 0, 0}};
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
            for (auto& s : spots[size_t(j)]) {
              if (s.face < 0) continue;
              double a = s.u, b = s.v;
              if (!seenFrom(me.face, s.face, a, b)) continue;
              u += a, w += b, ++c;
              break;
            }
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
      double bu = b.u, bv = b.v, cu = c.u, cv = c.v;
      if (!seenFrom(a.face, b.face, bu, bv) || !seenFrom(a.face, c.face, cu, cv) || (bu - a.u) * (cv - a.v) - (bv - a.v) * (cu - a.u) <= 0) ++count[size_t(a.face)];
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

// Points that got stuck on the wrong side of a fold's end, or in a dip, look for the nearest place
// afresh, over all patches that face their way.
void SplineSkin::reseat(double beyond) {
  std::vector<int> lost;
  for (int i = 0; i < int(s_.size()); ++i)
    if (s_[size_t(i)].rim < 0 && (eval(s_[size_t(i)].face, s_[size_t(i)].u, s_[size_t(i)].v) - s_[size_t(i)].to).length() > beyond) lost.push_back(i);
  if (lost.empty()) return;
  constexpr int per = 5;
  Soup grid;
  grid.v.resize(f.size() * per * per);
  inParallel(f.size(), [&](size_t from, size_t to) {
    for (size_t p = from; p < to; ++p)
      for (int j = 0; j < per; ++j)
        for (int i = 0; i < per; ++i) grid.v[p * per * per + size_t(j * per + i)] = eval(int(p), i / double(per - 1), j / double(per - 1));
  });
  for (size_t p = 0; p < f.size(); ++p)
    for (int j = 0; j + 1 < per; ++j)
      for (int i = 0; i + 1 < per; ++i) {
        const int a = int(p) * per * per + j * per + i;
        grid.t.push_back({a, a + 1, a + per + 1}), grid.t.push_back({a, a + per + 1, a + per});
      }
  const Skin all(grid);
  inParallel(lost.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      Sample& q = s_[size_t(lost[i])];
      int t = -1;
      all.nearest(q.to, {}, &t);
      if (t < 0) continue;
      const int cell = t / 2, p = cell / ((per - 1) * (per - 1)), in = cell % ((per - 1) * (per - 1));
      Sample other = q;
      other.face = p, other.u = float((in % (per - 1) + 0.5) / (per - 1)), other.v = float((in / (per - 1) + 0.5) / (per - 1));
      walk(other, true);
      if ((eval(other.face, other.u, other.v) - q.to).length() < 0.8 * (eval(q.face, q.u, q.v) - q.to).length()) q = other;
    }
  });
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
  inParallel(s_.size(), [&](size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
      Sample& q = s_[i];
      walk(q, cross);
      if (q.rim >= 0) continue;
      // a point that ended up on a patch facing the other way is not that patch's to follow
      Vec3 du, dv;
      eval(q.face, q.u, q.v, &du, &dv);
      const Vec3 n = du.cross(dv);
      q.w = n.dot({q.facing[0], q.facing[1], q.facing[2]}) >= -0.1 * n.length() ? 1.f : 0.f;
    }
  });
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
    int inside = 0, rim = 0;
    for (int q = from; q < to; ++q) (s_[size_t(q)].rim >= 0 ? rim : inside) += 1;
    every[i] = std::max(1, inside / (24 * k * k));
    if (every[i] > 1) {
      inside = 0;
      for (int q = from; q < to; ++q) inside += s_[size_t(q)].rim < 0 && q % every[i] == 0;
    }
    share[i] = {std::min(inside ? double(k) * k / inside : 0, 4.0), std::min(rim ? 6.0 * k / rim : 0, 12.0)};
  }
  auto pull = [&](size_t i, int q) {
    const Sample& p = s_[size_t(q)];
    return p.rim >= 0 ? p.w * share[i].second : every[i] > 1 && q % every[i] ? 0 : p.w * share[i].first;
  };

  // y = (data + fairness) c for one patch, all in its own n x n points
  // Bending is weighed as it is on the form itself: on a long narrow patch, such as the wall of a
  // plate, the way across is held straight and the way along may follow the form.
  // A line on a fold or border is well known from its own points, and hardly held at all.
  auto fairOn = [&](const Vec3* c, Vec3* y, double sign, int face) {
    const double w = sign * fair * stiff_[size_t(face)], wide = wide_[size_t(face)];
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
        for (int a = 0; a < n; ++a) z[j * n + a] = {fair * stiff_[size_t(g.faces[i])] * (6 * (wide_[size_t(g.faces[i])] + 1 / wide_[size_t(g.faces[i])]) + 2), 0, 0};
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
      bool folds = false;
      for (int q : edgesAt_[size_t(vert)]) folds |= e[size_t(q)].sharp;
      if (!folds) {
        const int m = int(facesAt_[size_t(vert)].size());
        factor[end] = m == 4 ? 0 : 2 * std::cos(2 * kPi / m);
        if (m == 3) factor[end] = -1;
      } else {
        // beside a fold: whatever the sides there say
        const int t0 = end ? n - 1 : 0, t1 = end ? n - 2 : 1;
        const Vec3 o = c[size_t(g.edgePoint(es, t0))], d = c[size_t(g.edgePoint(es, t1))] - o;
        const Vec3 a = c[size_t(g.beside(es, 0, t0))] + c[size_t(g.beside(es, 1, t0))] - o * 2;
        const double l = d.dot(d);
        factor[end] = l > 0 ? std::clamp(a.dot(d) / l, -1.9, 1.9) : 0;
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
      for (size_t i = 0; i < rows; ++i) q[i] += p[i] * 1e-9;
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
    for (size_t i = 0; i < c.size(); ++i) c[i] += move[i];
  }
  for (int fs = 0; fs < int(g.faces.size()); ++fs)
    for (int b = 0; b < n; ++b)
      for (int a = 0; a < n; ++a) f[size_t(g.faces[size_t(fs)])].at(a, b) = c[size_t(g.id(fs, a, b))];
}

SplineSkin::Report SplineSkin::fit(const Skin& on, const Folds& folds, const Quads& q, const SkinOptions& how, const Progress& progress) {
  const double tol = how.tolerance;
  const int k0 = std::max(2, how.cells);
  for (auto& x : e) x.sharp = x.sharp || !how.tangent;
  findOdd();
  stiff_.assign(f.size(), 1), wide_.assign(f.size(), 1);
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
  std::vector<std::array<Quads::Spot, 2>> foldSpot(q.place.size());
  {
    std::vector<std::vector<int>> of(size_t(folds.lines()));
    for (int i = 0; i < int(e.size()); ++i)
      if (e[size_t(i)].line >= 0) of[size_t(e[size_t(i)].line)].push_back(i);
    std::vector<std::vector<int>> lie(size_t(folds.lines()));
    for (int i = 0; i < int(q.place.size()); ++i)
      if (q.line[size_t(i)] >= 0) lie[size_t(q.line[size_t(i)])].push_back(i);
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
      for (int i : lie[size_t(line)]) lieAt.push_back(place(q.place[size_t(i)]));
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
          rims.push_back({x.face[0], float(p.u), float(p.v), 1, (signed char)k, point(y), {0, 0, 0}});
        }
      }
    }
  }
  std::vector<int> all(f.size());
  std::iota(all.begin(), all.end(), 0);
  const int passes = 5;
  {
    Stage g(*this, all, k0);
    g.bind();
    // ---- where the points of the even mesh lie on the patches
    if (progress) progress("spreading the form over " + std::to_string(f.size()) + " patches");
    const auto spot = relax(q, foldSpot);
    if (how.knots > 0 && knots > how.knots) return {};
    Vec3 centre;
    for (auto& p : v) centre += p / double(v.size());
    for (auto& p : f) p.c.assign(p.c.size(), centre);  // all in one place, which is as smooth as can be
    Soup even;
    even.v = q.place, even.t = q.even;
    // a place in a triangle of the even mesh, on the patches
    auto within = [&](int t, double b0, double b1, double b2) {
      const Tri& u = even.t[size_t(t)];
      const double b[3] = {b0, b1, b2};
      Quads::Spot out;
      double best = -1;
      for (int i = 0; i < 3; ++i)
        for (auto& s : spot[size_t(u[size_t(i)])]) {
          if (s.face < 0) continue;
          double x = 0, y = 0;
          bool all = true;
          for (int j = 0; j < 3 && all; ++j) {
            bool got = false;
            for (auto& o : spot[size_t(u[size_t(j)])]) {
              if (o.face < 0) continue;
              double a = o.u, c = o.v;
              if (!seenFrom(s.face, o.face, a, c)) continue;
              x += a * b[j], y += c * b[j], got = true;
              break;
            }
            all = got;
          }
          const double good = b[i] + (all ? 10 : 0) + (q.line[size_t(u[size_t(i)])] < 0 ? 5 : 0);
          if (good <= best) continue;
          best = good;
          int face = s.face;
          if (!all) x = s.u, y = s.v;
          settle(face, x, y);
          out = {face, float(x), float(y)};
        }
      return out;
    };
    s_.clear();
    for (int t = 0; t < int(even.t.size()); ++t) {
      const Tri& u = even.t[size_t(t)];
      const Vec3 n = triNormal(even, t);
      for (int i = 0; i < 4; ++i) {  // the middle, and beside each corner
        const double b[3] = {i == 0 ? 0.7 : i == 3 ? 1 / 3. : 0.15, i == 1 ? 0.7 : i == 3 ? 1 / 3. : 0.15, i == 2 ? 0.7 : i == 3 ? 1 / 3. : 0.15};
        const Quads::Spot z = within(t, b[0], b[1], b[2]);
        if (z.face >= 0) s_.push_back({z.face, z.u, z.v, 1, -1, even.v[size_t(u[0])] * b[0] + even.v[size_t(u[1])] * b[1] + even.v[size_t(u[2])] * b[2], small(n)});
      }
    }
    s_.insert(s_.end(), rims.begin(), rims.end());
    sort();
    if (progress) progress("smoothing " + std::to_string(f.size()) + " patches");
    solve(g, 0.05 * how.fairness, 120, true, progress);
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
    // ---- then every point of the mesh
    if (progress) progress("placing " + std::to_string(on.s.v.size()) + " points on the patches");
    const Skin near(even);
    std::vector<char> lies(on.s.v.size(), 0);
    for (auto& x : folds.piece) lies[size_t(x.a)] = lies[size_t(x.b)] = 1;
    // large triangles get points of their own inside
    double area = 0;
    for (int i = 0; i < int(on.s.t.size()); ++i) area += triArea(on.s, i);
    const double cell = std::sqrt(area / double(std::max<size_t>(f.size(), 1))) / k0;
    std::vector<Vec3> to, facing;
    const std::vector<Vec3> normal = vertexNormals(on.s);
    for (size_t i = 0; i < on.s.v.size(); ++i)
      if (!lies[i]) to.push_back(on.s.v[i]), facing.push_back(normal[i]);
    for (int i = 0; i < int(on.s.t.size()); ++i) {
      const Tri& t = on.s.t[size_t(i)];
      const Vec3 &a = on.s.v[size_t(t[0])], &b = on.s.v[size_t(t[1])], &c = on.s.v[size_t(t[2])];
      const double longest = std::max({(a - b).length(), (b - c).length(), (c - a).length()});
      const int m = std::min(200, int(longest / (cell * 0.6)));
      if (m < 1) {
        if (on.s.t.size() < f.size() * size_t(k0 * k0) * 4) to.push_back((a + b + c) / 3), facing.push_back(on.n[size_t(i)]);
        continue;
      }
      for (int j = 0; j <= m; ++j)
        for (int l = 0; l <= m - j; ++l) {
          const double y = (j + 1 / 3.) / (m + 1), z = (l + 1 / 3.) / (m + 1);
          to.push_back(a * (1 - y - z) + b * y + c * z), facing.push_back(on.n[size_t(i)]);
        }
    }
    // a few dozen points a cell are plenty for the broad strokes; the rest come in at the end
    const size_t every = std::max<size_t>(1, to.size() / (f.size() * size_t(k0 * k0) * 24));
    auto seat = [&](size_t step) {
      s_.assign((to.size() + step - 1) / step, {});
      inParallel(s_.size(), [&](size_t from, size_t until) {
        for (size_t j = from; j < until; ++j) {
          const size_t i = j * step;
          int t = -1;
          const Vec3 h = near.nearest(to[i], facing[i], &t);
          t = std::max(t, 0);
          const Vec3 a = even.v[size_t(even.t[size_t(t)][0])], e1 = even.v[size_t(even.t[size_t(t)][1])] - a, e2 = even.v[size_t(even.t[size_t(t)][2])] - a, r = h - a;
          const double g11 = e1.dot(e1), g12 = e1.dot(e2), g22 = e2.dot(e2), det = g11 * g22 - g12 * g12;
          const double y = det > 0 ? std::clamp((g22 * r.dot(e1) - g12 * r.dot(e2)) / det, 0.0, 1.0) : 1 / 3., z = det > 0 ? std::clamp((g11 * r.dot(e2) - g12 * r.dot(e1)) / det, 0.0, 1.0 - y) : 1 / 3.;
          const Quads::Spot p = within(t, 1 - y - z, y, z);
          s_[j] = {std::max(p.face, 0), p.u, p.v, p.face < 0 ? 0.f : 1.f, -1, to[i], small(facing[i])};
        }
      });
      s_.insert(s_.end(), rims.begin(), rims.end());
      sort();
    };
    seat(every);
    const double fair[] = {0.02, 0.01, 0.005, 0.003, 0.002};
    for (int it = 0; it < passes; ++it) {
      if (progress) progress("fitting " + std::to_string(f.size()) + " patches, pass " + std::to_string(it + 1) + " of " + std::to_string(passes));
      if (it) walkAll(true);
      if (it == 2 || it == passes - 1) reseat(std::max(4 * tol, 0.1 * cell));
      if (it) stiffen();
      solve(g, fair[it] * how.fairness, 50, true, progress);
      if (it >= passes - 2 && how.tangent) smooth(k0);
    }
    if (every > 1) {
      if (progress) progress("placing all the points");
      seat(1);
      for (int it = 0; it < 3; ++it) walkAll(true);
      reseat(std::max(4 * tol, 0.1 * cell));
    }
  }
  return finer(on, how, progress, false);
}

// Finer cells where the mesh is still too far; without `go` it only says how things stand.
// A point of the mesh finds its place by walking over the patches, and may get stuck where it set out
// wrong. What still lies far off is given the nearest place of all that faces its way.
void SplineSkin::seatStray(double far) {
  std::vector<int> stray;
  for (int i = 0; i < int(s_.size()); ++i)
    if (const Sample& q = s_[size_t(i)]; q.rim == -1 && (eval(q.face, q.u, q.v) - q.to).length() > far) stray.push_back(i);
  if (stray.empty()) return;
  Soup all;
  std::vector<int> base(f.size() + 1, 0), per(f.size());
  for (size_t p = 0; p < f.size(); ++p) per[p] = std::min(2 * f[p].k, 48), base[p + 1] = base[p] + (per[p] + 1) * (per[p] + 1);
  all.v.resize(size_t(base.back()));
  inParallel(f.size() + 499, [&](size_t from, size_t to) {
    for (size_t p = from; p < std::min(to, f.size()); ++p)
      for (int b = 0, n = per[p]; b <= n; ++b)
        for (int a = 0; a <= n; ++a) all.v[size_t(base[p] + b * (n + 1) + a)] = eval(int(p), a / double(n), b / double(n));
  });
  std::vector<std::array<int, 3>> cell;
  for (int p = 0; p < int(f.size()); ++p)
    for (int b = 0, n = per[size_t(p)]; b < n; ++b)
      for (int a = 0; a < n; ++a) {
        const int q = base[size_t(p)] + b * (n + 1) + a;
        all.t.push_back({q, q + 1, q + n + 2}), all.t.push_back({q, q + n + 2, q + n + 1});
        cell.push_back({p, a, b});
      }
  const Skin near(all);
  inParallel(stray.size() + 199, [&](size_t from, size_t to) {
    for (size_t i = from; i < std::min(to, stray.size()); ++i) {
      Sample& q = s_[size_t(stray[i])];
      const Vec3 facing{q.facing[0], q.facing[1], q.facing[2]};
      int t = -1;
      const Vec3 at = near.nearest(q.to, facing, &t);
      if (t < 0 || near.n[size_t(t)].dot(facing) <= 0) continue;
      const double now = q.w <= 0 ? 1e300 : (eval(q.face, q.u, q.v) - q.to).length();
      if ((at - q.to).length() > 0.7 * now) continue;
      const auto& [p, a, b] = cell[size_t(t / 2)];
      Sample go = q;
      go.face = p, go.u = float((a + 0.5) / per[size_t(p)]), go.v = float((b + 0.5) / per[size_t(p)]), go.w = 1;
      walk(go, true);
      if ((eval(go.face, go.u, go.v) - go.to).length() < now) q = go;
    }
  });
  sort();
}

// Where no point of the mesh came to lie on a cell of a patch nothing would hold the surface there. It
// gets one: the place of the mesh nearest to the surface as it is, on the same side of the form.
void SplineSkin::fill(const Skin& on) {
  std::erase_if(s_, [](const Sample& q) { return q.rim == kFilled; });
  sort();
  std::vector<std::vector<Sample>> more(f.size());
  inParallel(f.size() + 499, [&](size_t from, size_t to) {
    std::vector<char> has;
    for (size_t p = from; p < std::min(to, f.size()); ++p) {
      const int k = f[p].k;
      has.assign(size_t(k) * size_t(k), 0);
      for (int i = from_[p]; i < from_[p + 1]; ++i)
        if (const Sample& q = s_[size_t(i)]; q.w > 0) has[size_t(std::min(int(q.v * float(k)), k - 1) * k + std::min(int(q.u * float(k)), k - 1))] = 1;
      for (int b = 0; b < k; ++b)
        for (int a = 0; a < k; ++a) {
          if (has[size_t(b * k + a)]) continue;
          Vec3 du, dv;
          Sample q;
          q.face = int(p), q.u = float((a + 0.5) / k), q.v = float((b + 0.5) / k), q.rim = kFilled, q.w = 0.5f;
          const Vec3 at = eval(int(p), q.u, q.v, &du, &dv), up = du.cross(dv).normalized();
          q.to = on.nearest(at, up);
          q.facing[0] = float(up.x), q.facing[1] = float(up.y), q.facing[2] = float(up.z);
          more[p].push_back(q);
        }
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
    seatStray(4 * tol);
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
      if (s_[i].rim == kFilled) continue;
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
    return in >= 4 * int(bad.size());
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
    auto may = [&](int p) { return how.most == 0 || 2 * f[size_t(p)].k <= how.most; };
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
      s_ = placed, from_ = placedFrom;
      if (go == 3) break;
    }
    check();
  }
  for (auto& p : f) r.finest = std::max(r.finest, p.k), r.control += p.c.size();
  for (size_t p = 0; p < f.size(); ++p)
    if (std::any_of(off.begin() + from_[p], off.begin() + from_[p + 1], [&](float d) { return d > 4 * asked; })) r.far.push_back(int(p));
  return r;
}

// ---- checks -------------------------------------------------------------------------------------------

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
