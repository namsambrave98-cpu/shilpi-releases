#include "snaps.hpp"

#include <akriti/steel/model.hpp>

#include <akriti/snapgeom.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

namespace ak::app {

namespace {

// Does a ray hit any shaded triangle before distance `tMax`?
bool blocked(const render::SceneCache& cache, const render::Ray& ray, double tMax, double eps, ObjectId own = kNoObject) {
  for (auto& [id, e] : cache.entries()) {
    if (!e.ready || !(e.indexCount || e.taken) || (own != kNoObject && id == own)) continue;
    // slab test against the object's box
    double t0 = 0, t1 = tMax;
    const double o[3] = {ray.origin.x, ray.origin.y, ray.origin.z}, d[3] = {ray.dir.x, ray.dir.y, ray.dir.z};
    const double lo[3] = {e.box.min.x - eps, e.box.min.y - eps, e.box.min.z - eps};
    const double hi[3] = {e.box.max.x + eps, e.box.max.y + eps, e.box.max.z + eps};
    bool miss = false;
    for (int k = 0; k < 3 && !miss; ++k) {
      if (std::abs(d[k]) < 1e-15) {
        if (o[k] < lo[k] || o[k] > hi[k]) miss = true;
        continue;
      }
      double a = (lo[k] - o[k]) / d[k], b = (hi[k] - o[k]) / d[k];
      if (a > b) std::swap(a, b);
      t0 = std::max(t0, a);
      t1 = std::min(t1, b);
      if (t0 > t1) miss = true;
    }
    if (miss) continue;
    // Möller–Trumbore against each triangle, in the mesh's local frame.
    const auto whole = cache.mesh(e);
    const auto& m = *whole;
    Vec3 org = ray.origin - m.origin;
    auto P = [&](std::uint32_t i) {
      return Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]};
    };
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
      Vec3 a = P(m.indices[i]), b = P(m.indices[i + 1]), c = P(m.indices[i + 2]);
      Vec3 e1 = b - a, e2 = c - a, pv = ray.dir.cross(e2);
      double det = e1.dot(pv);
      if (std::abs(det) < 1e-18) continue;
      double inv = 1 / det;
      Vec3 tv = org - a;
      double u = tv.dot(pv) * inv;
      if (u < 0 || u > 1) continue;
      Vec3 qv = tv.cross(e1);
      double v = ray.dir.dot(qv) * inv;
      if (v < 0 || u + v > 1) continue;
      double t = e2.dot(qv) * inv;
      if (t > eps && t < tMax - eps) return true;
    }
  }
  return false;
}

// A big mesh is looked at in pieces: only those near the cursor on screen are worth a closer look.
struct Pieces {
  std::weak_ptr<const DisplayMesh> of;
  static constexpr std::size_t kSize = 512;
  std::vector<BBox> vertices, edgeMids, meshVertices, segments;  // of each kSize in turn; empty where there are few
};
const Pieces& piecesOf(const std::shared_ptr<const DisplayMesh>& m) {
  static std::map<const DisplayMesh*, Pieces> all;
  auto it = all.find(m.get());
  if (it != all.end() && it->second.of.lock() == m) return it->second;
  std::erase_if(all, [](auto& p) { return p.second.of.expired(); });
  Pieces p;
  p.of = m;
  auto points = [](const std::vector<Vec3>& v, std::vector<BBox>& out) {
    if (v.size() < 4 * Pieces::kSize) return;
    for (std::size_t i = 0; i < v.size(); ++i) {
      if (i % Pieces::kSize == 0) out.emplace_back();
      out.back().add(v[i]);
    }
  };
  points(m->vertices, p.vertices);
  points(m->edgeMidpoints, p.edgeMids);
  points(m->meshVertices, p.meshVertices);
  if (m->segmentEdge.size() >= 4 * Pieces::kSize)
    for (std::size_t i = 0; i < m->segmentEdge.size(); ++i) {
      if (i % Pieces::kSize == 0) p.segments.emplace_back();
      const float* q = &m->edgePoints[6 * i];
      p.segments.back().add(m->origin + Vec3{q[0], q[1], q[2]});
      p.segments.back().add(m->origin + Vec3{q[3], q[4], q[5]});
    }
  return all[m.get()] = std::move(p);
}

}  // namespace

std::optional<Vec3> hitObject(const render::SceneCache& cache, const render::Ray& ray, ObjectId id) {
  auto it = cache.entries().find(id);
  if (it == cache.entries().end() || !it->second.ready) return std::nullopt;
  const auto whole = cache.mesh(it->second);
  const auto& m = *whole;
  Vec3 org = ray.origin - m.origin;
  auto P = [&](std::uint32_t i) { return Vec3{m.positions[3 * i], m.positions[3 * i + 1], m.positions[3 * i + 2]}; };
  double best = 1e300;
  for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
    Vec3 a = P(m.indices[i]), b = P(m.indices[i + 1]), c = P(m.indices[i + 2]);
    Vec3 e1 = b - a, e2 = c - a, pv = ray.dir.cross(e2);
    double det = e1.dot(pv);
    if (std::abs(det) < 1e-18) continue;
    double inv = 1 / det;
    Vec3 tv = org - a;
    double u = tv.dot(pv) * inv;
    if (u < 0 || u > 1) continue;
    Vec3 qv = tv.cross(e1);
    double v = ray.dir.dot(qv) * inv;
    if (v < 0 || u + v > 1) continue;
    double t = e2.dot(qv) * inv;
    if (t > 0 && t < best) best = t;
  }
  if (best > 1e299) return std::nullopt;
  return ray.origin + ray.dir * best;
}

const std::vector<SnapName>& snapNames() {
  using S = SnapSettings;
  static const std::vector<SnapName> n = {
      {"End", "End", &S::end, "Ends of curves and corners of surfaces"},
      {"Near", "Near", &S::near, "The nearest point on a curve or edge"},
      {"Point", "Point", &S::point, "Point objects"},
      {"Mid", "Mid", &S::mid, "Middle of a curve or edge"},
      {"Cen", "Cen", &S::center, "Centre of a circle, an arc or a closed polyline"},
      {"Int", "Int", &S::intersection, "Where two curves or edges cross"},
      {"Perp", "Perp", &S::perpendicular, "Square to a curve from the last point"},
      {"Tan", "Tan", &S::tangent, "Touching a curve from the last point"},
      {"Quad", "Quad", &S::quadrant, "Highest, lowest, leftmost and rightmost points of a curve"},
      {"Knot", "Knot", &S::knot, "Knots of a curve"},
      {"Vertex", "Vertex", &S::vertex, "Mesh vertices"}};
  return n;
}

SnapResult snap(const Document& doc, const render::SceneCache& cache, const render::Camera& cam, double px, double py,
                double w, double h, const SnapSettings& s) {
  SnapResult r;
  Plane cp = cam.cplane();
  render::Ray ray = cam.rayAt(px, py, w, h);
  Vec3 onPlane;
  if (!render::intersect(ray, cp, onPlane)) onPlane = cam.target;
  r.point = onPlane;
  if (!s.osnap) return r;
  const render::Projector look(cam, w, h);

  // Candidates within reach of the cursor; the nearest one that is not hidden wins.
  struct Cand {
    double d2;
    Vec3 p;
    const char* kind;
    double sx, sy;
    int rank;  // 0 exact points, 1 a centre found from its curve, 2 Near
    ObjectId id;
  };
  ObjectId now = kNoObject;  // whose points are being looked at
  std::vector<Cand> cands;
  const double reach = s.radiusPx * s.radiusPx;
  auto consider = [&](const Vec3& p, const char* kind, int rank = 0) {
    double sx, sy;
    if (!look.project(p, sx, sy)) return;
    double d = (sx - px) * (sx - px) + (sy - py) * (sy - py);
    if (d < reach) cands.push_back({d, p, kind, sx, sy, rank, now});
  };
  // A point elsewhere that the curve under the cursor stands for (its centre, its middle).
  auto stands = [&](const Vec3& p, const char* kind, double d2) {
    double sx, sy;
    if (look.project(p, sx, sy)) cands.push_back({d2, p, kind, sx, sy, 1, now});
  };

  struct NearEdge {
    ObjectId id;
    int edge;
    TopoDS_Shape shape;
    Vec3 at;    // on the display polyline, under the cursor
    double d2;
    std::vector<std::pair<Vec3, Vec3>> pieces;  // the polyline's segments in reach (apparent intersections)
  };
  std::vector<NearEdge> edges;
  const bool wantEdges = s.near || s.intersection || s.perpendicular || s.tangent || s.quadrant || s.knot || s.center || s.mid;
  const bool onlyMid = s.mid && !(s.end || s.near || s.point || s.center || s.intersection || s.perpendicular || s.tangent ||
                                  s.quadrant || s.knot || s.vertex);
  // Is a box within `pad` pixels of the cursor? One that reaches behind the eye may be.
  auto close = [&](const BBox& b, double pad) {
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (int k = 0; k < 8; ++k) {
      double sx, sy;
      if (!look.project({k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z}, sx, sy)) return true;
      lo[0] = std::min(lo[0], sx), lo[1] = std::min(lo[1], sy), hi[0] = std::max(hi[0], sx), hi[1] = std::max(hi[1], sy);
    }
    return px >= lo[0] - pad && px <= hi[0] + pad && py >= lo[1] - pad && py <= hi[1] + pad;
  };
  auto eachPoint = [&](const std::vector<Vec3>& v, const std::vector<BBox>& boxes, const char* kind) {
    if (boxes.empty()) {
      for (auto& p : v) consider(p, kind);
      return;
    }
    for (std::size_t b = 0; b < boxes.size(); ++b)
      if (close(boxes[b], s.radiusPx))
        for (std::size_t i = b * Pieces::kSize, n = std::min(v.size(), i + Pieces::kSize); i < n; ++i) consider(v[i], kind);
  };
  for (auto& [id, e] : cache.entries()) {
    auto o = doc.get(id);
    if (!o || !doc.isVisible(*o) || !e.ready || (s.skip && s.skip->count(id)) || (!s.locked && doc.isLocked(*o)) || (!s.meshes && o->kind() == GeomKind::Mesh) || (!s.subd && o->subd)) continue;
    if ((s.only && !s.only->count(id)) || (s.wanted && !s.wanted(*o))) continue;
    now = id;
    // Skip objects whose box is far from the cursor on screen.
    if (const BBox& b = e.box; b.valid()) {
      double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
      bool all = true;
      for (int k = 0; k < 8 && all; ++k) {
        double sx, sy;
        all = look.project({k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z}, sx, sy);
        lo[0] = std::min(lo[0], sx), lo[1] = std::min(lo[1], sy), hi[0] = std::max(hi[0], sx), hi[1] = std::max(hi[1], sy);
      }
      // (A centre can lie outside an arc's box, so keep a wide margin when Cen is on.)
      double pad = s.radiusPx + (s.center ? std::max(hi[0] - lo[0], hi[1] - lo[1]) : 0);
      if (all && (px < lo[0] - pad || px > hi[0] + pad || py < lo[1] - pad || py > hi[1] + pad)) continue;
    }
    const auto lines = cache.lines(e);
    const auto& m = *lines;
    const Pieces& pieces = piecesOf(lines);
    // A steel piece's reference points (what it was placed by) come before the corners of its
    // shape, and are snapped to although they lie inside it.
    if (s.references && o->steel && (s.end || s.point))
      if (const auto* part = o->steel->as<steel::PartData>())
        for (const Vec3& v : part->points) consider(v / units::mm(doc), "Reference", -1);  // mm, in the file's unit
    if (o->annotation) {  // the points it was made from, not the corners of its letters
      if (s.end || s.point)
        for (auto& v : o->annotation->points) consider(v, "Point");
    } else if (s.end || (s.point && e.pointCount))
      eachPoint(m.vertices, pieces.vertices, e.pointCount ? "Point" : "End");
    if (s.vertex)
      eachPoint(m.meshVertices, pieces.meshVertices, "Vertex");
    if (s.mid)
      eachPoint(m.edgeMidpoints, pieces.edgeMids, "Mid");
    if (s.center)
      for (auto& v : m.arcCenters) consider(v, "Cen");
    if (!wantEdges || e.pointCount) continue;
    // Edges passing under the cursor, from their display polylines.
    std::size_t seg = 0;
    while (seg < m.segmentEdge.size()) {
      if (!pieces.segments.empty() && seg % Pieces::kSize == 0 && !close(pieces.segments[seg / Pieces::kSize], s.radiusPx)) {
        seg += Pieces::kSize;
        continue;
      }
      const int ei = int(m.segmentEdge[seg]);
      double best = reach;
      Vec3 at;
      std::vector<std::pair<Vec3, Vec3>> reached;
      const std::size_t stop = pieces.segments.empty() ? m.segmentEdge.size() : std::min(m.segmentEdge.size(), (seg / Pieces::kSize + 1) * Pieces::kSize);
      for (; seg < stop && int(m.segmentEdge[seg]) == ei; ++seg) {
        const float* q = &m.edgePoints[6 * seg];
        Vec3 a = m.origin + Vec3{q[0], q[1], q[2]}, b = m.origin + Vec3{q[3], q[4], q[5]};
        double ax, ay, bx, by;
        if (!look.project(a, ax, ay) || !look.project(b, bx, by)) continue;
        double dx = bx - ax, dy = by - ay, L = dx * dx + dy * dy;
        double t = L > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / L, 0.0, 1.0) : 0.0;
        double d = (ax + dx * t - px) * (ax + dx * t - px) + (ay + dy * t - py) * (ay + dy * t - py);
        if (d < best) best = d, at = a + (b - a) * t;
        if (s.apparent && d < reach) reached.emplace_back(a, b);
      }
      if (best >= reach || ei == 0) continue;   // 0: an isocurve, which is not an edge
      if (!edges.empty() && edges.back().id == id && edges.back().edge == ei) {  // the same edge, from the piece before
        if (best < edges.back().d2) edges.back().at = at, edges.back().d2 = best;
        edges.back().pieces.insert(edges.back().pieces.end(), reached.begin(), reached.end());
      } else {
        edges.push_back({id, ei, {}, at, best, std::move(reached)});
      }
    }
  }

  if (s.point && s.extra)
    for (auto& [id, v] : *s.extra) {
      if ((s.skip && s.skip->count(id)) || (s.only && !s.only->count(id))) continue;
      now = id;
      consider(v, "Point");
    }

  if (!edges.empty()) {
    std::stable_sort(edges.begin(), edges.end(), [](auto& a, auto& b) { return a.d2 < b.d2; });
    if (edges.size() > 10) edges.resize(10);
    for (auto& e : edges)
      if (auto o = doc.get(e.id)) e.shape = snapgeom::edgeOf(o->shape, e.edge);
    std::erase_if(edges, [](auto& e) { return e.shape.IsNull(); });
    for (std::size_t i = 0; i < edges.size(); ++i) {
      const auto& e = edges[i];
      now = e.id;
      if (s.near)
        if (auto p = snapgeom::nearest(e.shape, e.at)) consider(*p, "Near", 2);
      if (s.perpendicular && s.from)
        for (auto& p : snapgeom::perpendicular(e.shape, *s.from)) consider(p, "Perp");
      if (s.tangent && s.from)
        for (auto& p : snapgeom::tangent(e.shape, *s.from, cp)) consider(p, "Tan");
      if (s.quadrant)
        for (auto& p : snapgeom::quadrants(e.shape, cp)) consider(p, "Quad");
      if (s.knot)
        for (auto& p : snapgeom::knots(e.shape)) consider(p, "Knot");
      if (s.center) {
        if (auto p = snapgeom::centre(e.shape)) stands(*p, "Cen", e.d2);
        else if (auto o = doc.get(e.id); o && o->kind() == GeomKind::Curve)
          if (auto q = snapgeom::polylineCentre(o->shape)) stands(*q, "Cen", e.d2);
      }
      if (onlyMid)
        if (auto p = snapgeom::middle(e.shape)) stands(*p, "Mid", e.d2);
      if (s.intersection)
        for (std::size_t k = i + 1; k < edges.size(); ++k) {
          if (auto p = snapgeom::intersection(e.shape, edges[k].shape, (e.at + edges[k].at) * 0.5)) consider(*p, "Int");
          if (!s.apparent) continue;
          // Where they cross on screen: the point on this edge under that place.
          for (auto& [a, b] : e.pieces)
            for (auto& [c, d] : edges[k].pieces) {
              double ax, ay, bx, by, cx, cy, dx, dy;
              if (!look.project(a, ax, ay) || !look.project(b, bx, by) || !look.project(c, cx, cy) || !look.project(d, dx, dy)) continue;
              const double den = (bx - ax) * (dy - cy) - (by - ay) * (dx - cx);
              if (std::abs(den) < 1e-9) continue;
              const double t = ((cx - ax) * (dy - cy) - (cy - ay) * (dx - cx)) / den;
              const double u = ((cx - ax) * (by - ay) - (cy - ay) * (bx - ax)) / den;
              if (t >= 0 && t <= 1 && u >= 0 && u <= 1) consider(a + (b - a) * t, "Int");
            }
        }
    }
  }

  // Exact points first; a point found from its curve next; Near only when nothing else is in reach.
  // Where an end and a crossing are the same place, the end names it.
  std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
    if (a.rank != b.rank) return a.rank < b.rank;
    if (std::abs(a.d2 - b.d2) > 1e-6) return a.d2 < b.d2;
    return std::string(a.kind) == "End" && std::string(b.kind) != "End";
  });
  double sceneSize = 0;
  for (auto& [id, e] : cache.entries())
    if (e.ready) sceneSize = std::max(sceneSize, e.box.diagonal());
  int tested = 0;
  // Points one above another are the same place on the screen (the corners of a box seen from
  // the top): the one nearest the construction plane is taken, so drawing stays on it.
  const Vec3 up = cp.normal(), floor = s.level ? *s.level : cp.origin;
  auto height = [&](const Cand& c) { return std::abs((c.p - floor).dot(up)); };
  auto lowest = [&](const Cand& first) {
    const Cand* best = &first;
    for (const Cand& c : cands)
      if (c.rank == first.rank && std::abs(c.sx - first.sx) < 0.5 && std::abs(c.sy - first.sy) < 0.5 && height(c) < height(*best) - 1e-9 * std::max(1.0, sceneSize)) best = &c;
    return *best;
  };
  for (auto& seen : cands) {
    if (s.hideBehind && seen.rank != 1 && tested < 12) {
      ++tested;
      render::Ray rr = cam.rayAt(seen.sx, seen.sy, w, h);
      double tp = (seen.p - rr.origin).dot(rr.dir);
      double eps = 1e-4 * std::max(1.0, sceneSize);
      // A reference point lies inside its own piece: only something else can hide it.
      if (tp > eps && blocked(cache, rr, tp, eps, seen.rank == -1 ? seen.id : kNoObject)) continue;
    }
    const Cand c = lowest(seen);
    r.point = c.p;
    r.kind = c.kind;
    r.object = c.id;
    r.snapped = true;
    if (s.project) {
      Vec3 n = cp.normal(), o = s.level ? *s.level : cp.origin;
      r.from3d = c.p;
      r.point = c.p - n * (c.p - o).dot(n);
      r.kind = std::string("Projected ") + c.kind;
    }
    break;
  }
  return r;
}

}  // namespace ak::app
