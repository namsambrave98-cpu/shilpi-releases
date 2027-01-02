// The scan made ready: one surface everywhere, small holes closed, no long sides, and a size for the coarse
// triangles at every point.
#include "wrap.hpp"

#include <queue>

namespace ak::reverse::wrap {
namespace {

// Faces on edges that three or more share are left out: the surface must be a single sheet.
void singleSheet(Soup& s) {
  const Edges e(s);
  std::vector<char> drop(s.t.size(), 0);
  for (auto& [key, use] : e.at)
    if (use.size() > 2)
      for (int f : use) drop[std::size_t(f)] = 1;
  std::size_t k = 0;
  for (std::size_t f = 0; f < s.t.size(); ++f)
    if (!drop[f]) s.t[k++] = s.t[f];
  s.t.resize(k);
}

// Points where separate fans of faces meet become one point for each fan.
void splitPinched(Soup& s) {
  const auto at = facesAt(s);
  const std::size_t points = s.v.size();
  std::vector<char> seen;
  std::vector<int> stack, fan;
  for (std::size_t v = 0; v < points; ++v) {
    const auto& faces = at[v];
    seen.assign(faces.size(), 0);
    int fans = 0;
    for (std::size_t first = 0; first < faces.size(); ++first) {
      if (seen[first]) continue;
      seen[first] = 1, stack.assign(1, int(first)), fan.clear();
      while (!stack.empty()) {
        const std::size_t x = std::size_t(stack.back());
        stack.pop_back(), fan.push_back(faces[x]);
        for (std::size_t y = 0; y < faces.size(); ++y) {
          if (seen[y]) continue;
          bool beside = false;
          for (int a : s.t[std::size_t(faces[x])])
            for (int b : s.t[std::size_t(faces[y])]) beside |= a == b && a != int(v);
          if (beside) seen[y] = 1, stack.push_back(int(y));
        }
      }
      if (fans++ == 0) continue;
      const int twin = int(s.v.size());
      s.v.push_back(s.v[v]);
      for (int f : fan)
        for (int& a : s.t[std::size_t(f)])
          if (a == int(v)) a = twin;
    }
  }
}

// Holes with a short way round are closed.
void closeSmallHoles(Soup& s, double longest) {
  std::vector<int> next(s.v.size(), -1);
  {
    const Edges e(s);
    for (auto& t : s.t)
      for (int k = 0; k < 3; ++k)
        if (const int a = t[std::size_t(k)], b = t[std::size_t((k + 1) % 3)]; e.of(a, b).size() == 1) next[std::size_t(b)] = a;
  }
  std::vector<char> seen(s.v.size(), 0);
  std::vector<int> loop;
  const std::size_t points = s.v.size();
  for (std::size_t from = 0; from < points; ++from) {
    if (next[from] < 0 || seen[from]) continue;
    loop.clear();
    int x = int(from);
    double length = 0;
    while (x >= 0 && !seen[std::size_t(x)]) {
      seen[std::size_t(x)] = 1, loop.push_back(x);
      const int to = next[std::size_t(x)];
      if (to >= 0) length += (s.v[std::size_t(x)] - s.v[std::size_t(to)]).length();
      x = to;
    }
    if (x != int(from) || length >= longest || loop.size() >= 60 || loop.size() < 3) continue;
    if (loop.size() == 3) {
      s.t.push_back({loop[0], loop[1], loop[2]});
      continue;
    }
    Vec3 middle{};
    for (int v : loop) middle += s.v[std::size_t(v)];
    const int c = int(s.v.size());
    s.v.push_back(middle / double(loop.size()));
    for (std::size_t i = 0; i < loop.size(); ++i) s.t.push_back({c, loop[i], loop[(i + 1) % loop.size()]});
  }
}

void dropUnused(Soup& s) {
  std::vector<int> id(s.v.size(), -1);
  std::vector<Vec3> kept;
  kept.reserve(s.v.size());
  for (auto& t : s.t)
    for (int& v : t) {
      if (id[std::size_t(v)] < 0) id[std::size_t(v)] = int(kept.size()), kept.push_back(s.v[std::size_t(v)]);
      v = id[std::size_t(v)];
    }
  s.v = std::move(kept);
}

double usualSide(const Soup& s) {
  std::vector<double> side;
  const std::size_t step = std::max<std::size_t>(s.t.size() / 40000, 1);
  for (std::size_t f = 0; f < s.t.size(); f += step)
    for (int k = 0; k < 3; ++k) side.push_back((s.v[std::size_t(s.t[f][std::size_t(k)])] - s.v[std::size_t(s.t[f][std::size_t((k + 1) % 3)])]).length());
  if (side.empty()) return 0;
  std::nth_element(side.begin(), side.begin() + std::ptrdiff_t(side.size() / 2), side.end());
  return side[side.size() / 2];
}

// Normals weighted by the angle at the point: they do not depend on how the round about is cut up.
void pointNormals(Even& e) {
  e.n.assign(e.p.size(), Vec3{});
  for (auto& t : e.t) {
    const Vec3 a = (e.p[std::size_t(t[1])] - e.p[std::size_t(t[0])]).cross(e.p[std::size_t(t[2])] - e.p[std::size_t(t[0])]).normalized();
    for (int k = 0; k < 3; ++k) {
      const std::size_t v = std::size_t(t[std::size_t(k)]);
      const Vec3 x = (e.p[std::size_t(t[std::size_t((k + 1) % 3)])] - e.p[v]).normalized(), y = (e.p[std::size_t(t[std::size_t((k + 2) % 3)])] - e.p[v]).normalized();
      e.n[v] += a * std::acos(std::clamp(x.dot(y), -1.0, 1.0));
    }
  }
  for (auto& n : e.n) n = n.normalized();
}

// Splits every side longer than most(a, b), until none is. A new point lies where the round form runs, unless the
// side is a line or lies by a sharp turn.
template <class Most>
void split(Even& e, Most most) {
  for (int round = 0; round < 12; ++round) {
    std::unordered_map<std::uint64_t, int> middle;
    const std::size_t points = e.p.size();
    auto side = [&](int a, int b) {
      if ((e.p[std::size_t(a)] - e.p[std::size_t(b)]).length() <= most(a, b)) return -1;
      const auto [it, fresh] = middle.try_emplace(edgeKey(a, b), int(e.p.size()));
      if (!fresh) return it->second;
      const std::size_t A = std::size_t(a), B = std::size_t(b);
      const Vec3 d = e.p[B] - e.p[A];
      const auto on = e.line.find(edgeKey(a, b));
      const char kind = on == e.line.end() ? 0 : on->second;
      Vec3 m = (e.p[A] + e.p[B]) * 0.5;
      if (!kind && !e.sharp[A] && !e.sharp[B] && e.n[A].dot(e.n[B]) > 0.5) {
        const Vec3 ta = d - e.n[A] * d.dot(e.n[A]), tb = d - e.n[B] * d.dot(e.n[B]);
        m += (ta - tb) * 0.125;
      }
      const int id = it->second;
      e.p.push_back(m);
      e.n.push_back((e.n[A] + e.n[B]).normalized());
      e.given.push_back(0), e.sharp.push_back(0), e.onLine.push_back(kind != 0);
      if (!e.crease.empty()) {  // 1 on a crease, 2 put on a side that has an end by one
        const bool by = e.crease[A] || e.crease[B];
        e.crease.push_back(e.crease[A] == 1 && e.crease[B] == 1 ? 1 : by ? 2 : 0);
        if (!kind && by) e.rounded.push_back({id, a, b});
      }
      if (!e.size.empty()) e.size.push_back(std::min(e.size[A], e.size[B]));
      if (kind) e.line.erase(edgeKey(a, b)), e.line[edgeKey(a, id)] = kind, e.line[edgeKey(id, b)] = kind;
      return id;
    };
    std::vector<Tri> out;
    out.reserve(e.t.size());
    for (const Tri t : e.t) {
      int m[3];
      for (int k = 0; k < 3; ++k) m[k] = side(t[std::size_t(k)], t[std::size_t((k + 1) % 3)]);
      const int cut = (m[0] >= 0) + (m[1] >= 0) + (m[2] >= 0);
      if (!cut) {
        out.push_back(t);
      } else if (cut == 3) {
        out.push_back({t[0], m[0], m[2]}), out.push_back({m[0], t[1], m[1]}), out.push_back({m[2], m[1], t[2]}), out.push_back({m[0], m[1], m[2]});
      } else if (cut == 1) {
        const std::size_t k = m[0] >= 0 ? 0 : m[1] >= 0 ? 1 : 2;
        const int a = t[k], b = t[(k + 1) % 3], c = t[(k + 2) % 3];
        out.push_back({a, m[k], c}), out.push_back({m[k], b, c});
      } else {
        const std::size_t k = m[0] < 0 ? 0 : m[1] < 0 ? 1 : 2;  // the side left whole: a to b
        const int a = t[k], b = t[(k + 1) % 3], c = t[(k + 2) % 3], mb = m[(k + 1) % 3], ma = m[(k + 2) % 3];
        out.push_back({mb, c, ma});
        if ((e.p[std::size_t(a)] - e.p[std::size_t(mb)]).length() < (e.p[std::size_t(b)] - e.p[std::size_t(ma)]).length())
          out.push_back({a, b, mb}), out.push_back({a, mb, ma});
        else
          out.push_back({a, b, ma}), out.push_back({b, mb, ma});
      }
    }
    e.t = std::move(out);
    work::check();
    if (e.p.size() == points) break;
  }
}

void pointAreas(Even& e) {
  e.area.assign(e.p.size(), 0);
  for (auto& t : e.t) {
    const double a = (e.p[std::size_t(t[1])] - e.p[std::size_t(t[0])]).cross(e.p[std::size_t(t[2])] - e.p[std::size_t(t[0])]).length() / 6;
    for (int v : t) e.area[std::size_t(v)] += a;
  }
}

}  // namespace

std::vector<char> crossedPoints(const Even& e) {
  std::vector<char> at(e.p.size(), 0);
  for (auto& t : e.t) {
    const Vec3 r = (e.p[std::size_t(t[1])] - e.p[std::size_t(t[0])]).cross(e.p[std::size_t(t[2])] - e.p[std::size_t(t[0])]);
    if (r.length() < 1e-6 * e.spacing * e.spacing) continue;  // a sliver looks any way
    bool against = false;
    for (int v : t) against = against || r.dot(e.n[std::size_t(v)]) < 0;
    if (against)
      for (int v : t) at[std::size_t(v)] = 1;
  }
  const std::vector<char> was = at;
  for (auto& t : e.t)
    if (was[std::size_t(t[0])] || was[std::size_t(t[1])] || was[std::size_t(t[2])])
      for (int v : t) at[std::size_t(v)] = 1;
  return at;
}

// Where the mesh runs through itself the normals worked out from its triangles point anywhere, and the fit, which goes
// by them, would take that for form. Those points take their normals from the sound ones round them.
void mendNormals(Even& e) {
  const std::vector<char> crossed = crossedPoints(e);
  std::vector<std::pair<int, int>> beside;  // a crossed point and a neighbour
  for (auto& t : e.t)
    for (std::size_t k = 0; k < 3; ++k) {
      const int a = t[k], b = t[(k + 1) % 3], c = t[(k + 2) % 3];
      if (crossed[std::size_t(a)]) beside.push_back({a, b}), beside.push_back({a, c});
    }
  std::sort(beside.begin(), beside.end());
  beside.erase(std::unique(beside.begin(), beside.end()), beside.end());
  std::vector<char> known(e.p.size(), 1);
  for (auto& [a, b] : beside) known[std::size_t(a)] = 0;
  std::vector<Vec3> sum(e.p.size());
  // from the edge of each such place inwards, then evened out
  for (int round = 0; round < 60; ++round) {
    const std::vector<char> was = known;
    for (auto& [a, b] : beside) sum[std::size_t(a)] = {};
    for (auto& [a, b] : beside)
      if (was[std::size_t(b)]) sum[std::size_t(a)] += e.n[std::size_t(b)];
    bool waiting = false;
    for (auto& [a, b] : beside) {
      if (sum[std::size_t(a)].length() > 0.5) e.n[std::size_t(a)] = sum[std::size_t(a)].normalized(), known[std::size_t(a)] = 1;
      waiting = waiting || !known[std::size_t(a)];
    }
    if (!waiting && round >= 8) break;
  }
}

// A sharp edge runs on. A few sharp points bunched in one place are the mesh being rough there (a deep little fold, a
// crumb of noise), and fitting their flat faces one by one puts a crumple in the surface.
void shortEdges(Even& e) {
  std::vector<int> of(e.p.size());
  std::iota(of.begin(), of.end(), 0);
  auto root = [&](int v) {
    while (of[std::size_t(v)] != v) v = of[std::size_t(v)] = of[std::size_t(of[std::size_t(v)])];
    return v;
  };
  for (auto& t : e.t)
    for (std::size_t k = 0; k < 3; ++k) {
      const int a = t[k], b = t[(k + 1) % 3];
      if (e.sharp[std::size_t(a)] && e.sharp[std::size_t(b)]) of[std::size_t(root(a))] = root(b);
    }
  std::vector<int> many(e.p.size(), 0);
  for (std::size_t v = 0; v < e.p.size(); ++v)
    if (e.sharp[v]) ++many[std::size_t(root(int(v)))];
  for (std::size_t v = 0; v < e.p.size(); ++v)
    if (e.sharp[v] && many[std::size_t(root(int(v)))] < 12) e.sharp[v] = 0;
}

// The most the mesh turns on the way out from the middle of side (a, b) over face f, square to the side, for `reach`.
double bendBeyond(const Even& e, const Edges& edges, const std::vector<Vec3>& facing, int a, int b, int f, double reach) {
  Vec3 x = (e.p[std::size_t(a)] + e.p[std::size_t(b)]) * .5;
  const Vec3 first = facing[std::size_t(f)];
  Vec3 way = first.cross((e.p[std::size_t(b)] - e.p[std::size_t(a)]).normalized());
  for (int v : e.t[std::size_t(f)])
    if (v != a && v != b && way.dot(e.p[std::size_t(v)] - x) < 0) way = way * -1.0;
  double gone = 0, most = 0;
  for (int step = 0; step < 40 && gone < reach; ++step) {
    const Vec3 n = facing[std::size_t(f)];
    Vec3 d = way - n * way.dot(n);
    if (d.length() < .1) break;
    d = d.normalized();
    // where the walk leaves this face
    double best = 1e300;
    int na = -1, nb = -1;
    const Tri& t = e.t[std::size_t(f)];
    for (std::size_t k = 0; k < 3; ++k) {
      const int p = t[k], q = t[(k + 1) % 3];
      if ((p == a && q == b) || (p == b && q == a)) continue;
      const Vec3 side = e.p[std::size_t(q)] - e.p[std::size_t(p)], m = n.cross(side);
      const double dm = d.dot(m);
      if (std::abs(dm) < 1e-12) continue;
      const double z = (e.p[std::size_t(p)] - x).dot(m) / dm;
      if (z < -1e-6 || z >= best) continue;
      const double w = (x + d * z - e.p[std::size_t(p)]).dot(side) / side.dot(side);
      if (w < -1e-4 || w > 1 + 1e-4) continue;
      best = z, na = p, nb = q;
    }
    if (na < 0) break;
    x = x + d * best, gone += best;
    if (gone >= reach) break;
    const auto use = edges.of(na, nb);
    if (use.size() != 2) break;
    f = use[0] == f ? use[1] : use[0], a = na, b = nb, way = d;
    most = std::max(most, std::acos(std::clamp(first.dot(facing[std::size_t(f)]), -1.0, 1.0)));
  }
  return most;
}

// Where a flat face meets a curved one at a slight angle (a plinth meeting the form on it) the mesh turns by only a
// few degrees, on one row of points, and a smooth surface laid over that is left with dents. Long lines of such sides,
// with one side of them flat, are found and their points marked as a crease: only the fit heeds that. The patches are
// laid as if it were not there, for a change in how they are laid moves other places about.
void flatEdges(Even& e) {
  Soup view;
  view.v = e.p, view.t = e.t;
  const Edges edges(view);
  std::vector<Vec3> facing(e.t.size());
  for (std::size_t f = 0; f < e.t.size(); ++f)
    facing[f] = (e.p[std::size_t(e.t[f][1])] - e.p[std::size_t(e.t[f][0])]).cross(e.p[std::size_t(e.t[f][2])] - e.p[std::size_t(e.t[f][0])]).normalized();
  struct Side {
    int a, b, f, g;
    double turn, length;
    char kind;  // 0 not on such a line, 1 may carry one on, 2 is one
  };
  std::vector<Side> side;
  for (auto& [key, use] : edges.at) {
    if (use.size() != 2) continue;
    const double turn = std::acos(std::clamp(facing[std::size_t(use[0])].dot(facing[std::size_t(use[1])]), -1.0, 1.0));
    if (turn <= .02 || turn > 1.2) continue;
    const int a = int(key >> 32), b = int(key & 0xffffffffu);
    side.push_back({a, b, use[0], use[1], turn, (e.p[std::size_t(a)] - e.p[std::size_t(b)]).length(), 0});
  }
  const double reach = 2 * e.spacing;
  pieces(side.size(), 1024, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      Side& s = side[i];
      const double l = bendBeyond(e, edges, facing, s.a, s.b, s.f, reach), r = bendBeyond(e, edges, facing, s.a, s.b, s.g, reach);
      // one side flat beside the turn, and no more bending on the other than the turn itself
      if (s.turn > 3 * kPi / 180 && std::min(l, r) < .1 * s.turn + .003 && std::max(l, r) < 1.4 * s.turn)
        s.kind = 2;
      else if (std::min(l, r) < .2 * s.turn + .01)
        s.kind = 1;
    }
  });
  side.erase(std::remove_if(side.begin(), side.end(), [](const Side& s) { return s.kind == 0; }), side.end());
  // sides that run straight on into each other (within 20 degrees) make one line
  std::unordered_map<int, std::vector<int>> at;
  for (std::size_t i = 0; i < side.size(); ++i) at[side[i].a].push_back(int(i)), at[side[i].b].push_back(int(i));
  std::vector<int> of(side.size());
  std::iota(of.begin(), of.end(), 0);
  auto root = [&](int i) {
    while (of[std::size_t(i)] != i) i = of[std::size_t(i)] = of[std::size_t(of[std::size_t(i)])];
    return i;
  };
  for (std::size_t v = 0; v < e.p.size(); ++v) {
    const auto found = at.find(int(v));
    if (found == at.end()) continue;
    const auto& list = found->second;
    auto away = [&](int s) { return (e.p[std::size_t(side[std::size_t(s)].a == int(v) ? side[std::size_t(s)].b : side[std::size_t(s)].a)] - e.p[v]).normalized(); };
    std::vector<std::tuple<double, int, int>> pairs;
    for (std::size_t i = 0; i < list.size(); ++i)
      for (std::size_t j = 0; j < i; ++j) {
        const double c = away(list[i]).dot(away(list[j]));
        if (c < -.94) pairs.emplace_back(c - .02 * ((side[std::size_t(list[i])].kind == 2) + (side[std::size_t(list[j])].kind == 2)), list[i], list[j]);
      }
    std::sort(pairs.begin(), pairs.end());
    std::vector<int> used;
    for (auto& [c, i, j] : pairs) {
      if (std::find(used.begin(), used.end(), i) != used.end() || std::find(used.begin(), used.end(), j) != used.end()) continue;
      used.push_back(i), used.push_back(j);
      of[std::size_t(root(i))] = root(j);
    }
  }
  // A line counts when it is long, most of it turns clearly and it has many sides; short ones are the form, not an edge.
  std::vector<double> all(side.size(), 0), clear(side.size(), 0);
  std::vector<int> many(side.size(), 0);
  for (std::size_t i = 0; i < side.size(); ++i) {
    const std::size_t r = std::size_t(root(int(i)));
    all[r] += side[i].length, ++many[r];
    if (side[i].kind == 2) clear[r] += side[i].length;
  }
  for (std::size_t i = 0; i < side.size(); ++i) {
    const std::size_t r = std::size_t(root(int(i)));
    if (clear[r] > .02 * e.across && clear[r] > .5 * all[r] && many[r] >= 50) e.crease[std::size_t(side[i].a)] = e.crease[std::size_t(side[i].b)] = 1;
  }
}

void straighten(Even& e) {
  // in the order they were made, so that a point between two such lies between where they have moved to
  for (const auto& [id, a, b] : e.rounded) {
    const std::size_t A = std::size_t(a), B = std::size_t(b), P = std::size_t(id);
    e.p[P] = (e.p[A] + e.p[B]) * .5;
    // a point on a crease looks half way between its two faces: a point beside it takes after its other end
    const bool one = e.crease[A] == 1, two = e.crease[B] == 1;
    if (one != two) e.n[P] = e.n[one ? B : A];
  }
}

Even evenMesh(const Soup& in, const Progress& progress) {
  Soup s = in;
  singleSheet(s);
  {  // faces that look the other way from their neighbours are turned
    bool turned = false;
    const Edges e(s);
    for (auto& [key, use] : e.at) {
      if (use.size() != 2) continue;
      const int a = int(key >> 32), b = int(key & 0xffffffffu);
      auto runs = [&](int f) {
        const Tri& t = s.t[std::size_t(f)];
        for (int k = 0; k < 3; ++k)
          if (t[std::size_t(k)] == a && t[std::size_t((k + 1) % 3)] == b) return true;
        return false;
      };
      if (runs(use[0]) == runs(use[1])) {
        turned = true;
        break;
      }
    }
    if (turned) {
      Repairs only;
      only.holes = only.pinched = only.degenerate = only.spikes = only.crossing = only.smallShells = false;
      s = welded(repair(asMesh(s), only));
      singleSheet(s);
    }
  }
  if (progress) progress("");
  Even e;
  BBox box;
  for (auto& p : s.v) box.add(p);
  e.across = box.diagonal();
  splitPinched(s);
  closeSmallHoles(s, std::min(20 * usualSide(s), e.across * 0.02));
  dropUnused(s);
  if (s.t.size() < 4) throw GeometryError("the mesh has too few faces");
  e.spacing = usualSide(s);
  e.p = std::move(s.v), e.t = std::move(s.t);
  pointNormals(e);
  mendNormals(e);
  e.sharp.assign(e.p.size(), 0);
  for (auto& t : e.t) {
    const Vec3 r = (e.p[std::size_t(t[1])] - e.p[std::size_t(t[0])]).cross(e.p[std::size_t(t[2])] - e.p[std::size_t(t[0])]);
    if (r.length() < 1e-9 * e.spacing * e.spacing) continue;
    const Vec3 a = r.normalized();
    for (int v : t)
      if (a.dot(e.n[std::size_t(v)]) < .78) e.sharp[std::size_t(v)] = 1;
  }
  shortEdges(e);
  e.given.assign(e.p.size(), 1);
  e.onLine.assign(e.p.size(), 0);
  {
    Soup view;
    view.v = e.p, view.t = e.t;
    const Edges edges(view);
    for (auto& [key, use] : edges.at)
      if (use.size() == 1) e.line[key] = 2, e.onLine[std::size_t(key >> 32)] = e.onLine[std::size_t(key & 0xffffffffu)] = 1;
  }
  e.crease.assign(e.p.size(), 0);
  flatEdges(e);
  // No side much longer than the usual one, so that there are points everywhere to steer by; on a mesh of a few
  // large triangles, as short as suits the size of it.
  const double longest = std::min(2.25 * e.spacing, e.across * 0.006);
  split(e, [&](int, int) { return longest; });
  pointAreas(e);
  return e;
}

void setSizes(Even& e, double least, double most, double follow, double scale, const std::vector<char>* finer) {
  const std::size_t n = e.p.size();
  // the neighbours of each point, both ways round
  std::vector<std::size_t> from(n + 1, 0);
  for (auto& t : e.t)
    for (int v : t) from[std::size_t(v) + 1] += 2;
  for (std::size_t i = 0; i < n; ++i) from[i + 1] += from[i];
  std::vector<int> to(from[n]);
  {
    std::vector<std::size_t> at(from.begin(), from.end() - 1);
    for (auto& t : e.t)
      for (int k = 0; k < 3; ++k) {
        const int a = t[std::size_t(k)], b = t[std::size_t((k + 1) % 3)];
        to[at[std::size_t(a)]++] = b, to[at[std::size_t(b)]++] = a;
      }
  }
  // how strongly the form bends at each point
  std::vector<double> bend(n, 0), next(n);
  pieces(n, 20000, [&](std::size_t lo, std::size_t hi) {
    for (std::size_t i = lo; i < hi; ++i) {
      if (e.onLine[i]) continue;
      for (std::size_t q = from[i]; q < from[i + 1]; ++q) {
        const std::size_t j = std::size_t(to[q]);
        if (e.onLine[j]) continue;
        const Vec3 d = e.p[j] - e.p[i];
        const double l = d.length();
        if (l < 1e-6 * e.spacing) continue;
        double x = std::abs((e.n[j] - e.n[i]).dot(d)) / (l * l);
        if (l < 0.4 * e.spacing) x *= l / (0.4 * e.spacing);
        bend[i] = std::max(bend[i], x);
      }
    }
  });
  // Averaged over and over, a narrow rim that bends hard disappears into the flat beside it and gets patches far too
  // large for it. So how it was after a few rounds is kept, and most of that still counts.
  std::vector<double> early;
  for (int round = 0; round < 12; ++round) {
    pieces(n, 20000, [&](std::size_t lo, std::size_t hi) {
      for (std::size_t i = lo; i < hi; ++i) {
        double sum = bend[i], count = 1;
        for (std::size_t q = from[i]; q < from[i + 1]; ++q) sum += bend[std::size_t(to[q])], ++count;
        next[i] = sum / count;
      }
    });
    bend.swap(next);
    if (round == 2) early = bend;
    work::check();
  }
  // not where the mesh runs through itself: its bends there are no form, and small patches there only fold
  std::vector<char> crossed = crossedPoints(e);
  for (int ring = 0; ring < 6; ++ring) {
    const std::vector<char> was = crossed;
    for (std::size_t i = 0; i < n; ++i)
      for (std::size_t q = from[i]; q < from[i + 1] && !crossed[i]; ++q) crossed[i] = was[std::size_t(to[q])];
  }
  for (std::size_t i = 0; i < n; ++i)
    if (!crossed[i]) bend[i] = std::max(bend[i], 0.75 * early[i]);
  const double usual = std::sqrt(least * most), power = std::max(follow, 0.0) / 0.4;
  e.size.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    const double asked = std::clamp(2.3 / std::max(bend[i], 1e-12), least, most);
    e.size[i] = 2 * scale * std::clamp(usual * std::pow(asked / usual, power), least, most);
    if (finer && i < finer->size() && (*finer)[i]) e.size[i] *= 0.65;
  }
  // sizes change gradually
  {
    using Q = std::pair<double, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
    for (std::size_t i = 0; i < n; ++i) q.push({e.size[i], int(i)});
    while (!q.empty()) {
      const auto [d, i] = q.top();
      q.pop();
      if (d > e.size[std::size_t(i)]) continue;
      for (std::size_t k = from[std::size_t(i)]; k < from[std::size_t(i) + 1]; ++k) {
        const std::size_t j = std::size_t(to[k]);
        const double x = d + 0.5 * (e.p[std::size_t(i)] - e.p[j]).length();
        if (x < e.size[j]) e.size[j] = x, q.push({x, int(j)});
      }
    }
  }
  work::check();
  split(e, [&](int a, int b) { return std::max(0.15 * e.spacing, 0.14 * std::min(e.size[std::size_t(a)], e.size[std::size_t(b)])); });
  pointAreas(e);
}

double patchesWith(const Even& e) {
  // a patch is about a third of the size asked for on each side (measured)
  double n = 0;
  for (std::size_t i = 0; i < e.p.size(); ++i) n += e.area[i] / std::max(e.size[i] * e.size[i], 1e-300);
  return n * 7.5;
}

}  // namespace ak::reverse::wrap
