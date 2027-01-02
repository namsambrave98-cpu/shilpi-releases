#include <akriti/clash.hpp>

#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/parts/solid.hpp>
#include <akriti/units.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/model.hpp>
#include <akriti/work.hpp>

#include "in_parallel.hpp"
#include "occt_util.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ListOfShape.hxx>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>

namespace ak {
namespace {

constexpr double kShared = 1.0;  // mm3: less than this two steel pieces only touch

struct Piece {
  TopoDS_Shape shape;
  BBox box;
  const steel::Entity* steel = nullptr;
  bool checked = false;
  // For a piece that is one part: what it is and where, so that a pair met again is not worked again.
  std::uint64_t shapeKey = 0;  // 0: not one part
  parts::Frame frame;
};

// Two parts and how the second sits against the first, to a thousandth of a millimetre.
using Arrangement = std::array<std::int64_t, 14>;

Arrangement arrangement(const Piece& p, const Piece& q, double mm) {
  const auto fine = [](double v, double per) { return std::int64_t(std::llround(v * per)); };
  const Vec3 o = p.frame.localPoint(q.frame.origin);
  const Vec3 x = p.frame.localDirection(q.frame.x), y = p.frame.localDirection(q.frame.y), z = p.frame.localDirection(q.frame.z);
  Arrangement a{std::int64_t(p.shapeKey), std::int64_t(q.shapeKey)};
  std::size_t i = 2;
  for (double v : {o.x, o.y, o.z}) a[i++] = fine(v, 1e3 * mm);
  for (const Vec3& d : {x, y, z})
    for (double v : {d.x, d.y, d.z}) a[i++] = fine(v, 1e8);
  return a;
}

// Whether a bolt group goes through this part.
bool bolts(const steel::Entity* group, ObjectId part) {
  const steel::BoltData* b = group ? group->as<steel::BoltData>() : nullptr;
  return b && (b->boltTo == part || std::find(b->others.begin(), b->others.end(), part) != b->others.end());
}

// The volume two shapes share, up to `enough`.
double sharedVolume(const TopoDS_Shape& a, const TopoDS_Shape& b, double enough) {
  double total = 0;
  for (TopExp_Explorer i(a, TopAbs_SOLID); i.More(); i.Next())
    for (TopExp_Explorer j(b, TopAbs_SOLID); j.More(); j.Next()) {
      // Equal parts share one solid, and several threads read it: the boolean must leave it as it is.
      TopTools_ListOfShape one, other;
      one.Append(i.Current()), other.Append(j.Current());
      BRepAlgoAPI_Common both;
      both.SetArguments(one);
      both.SetTools(other);
      both.SetNonDestructive(Standard_True);
      both.SetUseOBB(Standard_True);
      both.Build();
      if (!both.IsDone()) return enough;  // unknown counts as a clash
      if (!TopExp_Explorer(both.Shape(), TopAbs_SOLID).More()) continue;
      GProp_GProps g;
      BRepGProp::VolumeProperties(both.Shape(), g);
      total += std::fabs(g.Mass());
      if (total >= enough) return total;
    }
  return total;
}

}  // namespace

Clashes clashes(const Document& doc, const std::vector<ObjectId>& a, const std::vector<ObjectId>& b, double clearance) {
  Clashes out;
  const double mm = unitToMm(doc.state().units);
  const double little = kShared / (mm * mm * mm);
  std::atomic<std::size_t> failed{0};
  work::Job* job = work::current();
  const auto stopped = [job] { return job && job->cancelled(); };

  std::map<ObjectId, Piece> pieces;
  std::vector<ObjectId> ids;
  for (const auto* set : {&a, &b})
    for (ObjectId id : *set)
      if (pieces.emplace(id, Piece{}).second) ids.push_back(id);
  std::vector<ObjectPtr> objects;
  std::vector<Piece*> made;
  for (ObjectId id : ids) {
    const ObjectPtr o = doc.get(id);
    if (!o) continue;
    const steel::Entity* e = o->steel.get();
    if (e && !e->as<steel::PartData>() && !e->as<steel::BoltData>()) continue;  // welds, marks, lines
    if (!e && o->kind() == GeomKind::Mesh) {
      ++out.meshes;
      continue;
    }
    objects.push_back(o), made.push_back(&pieces[id]);
  }
  // Exact steel solids are made from the numbers here, and their boxes with them.
  inParallel(objects.size(), [&](std::size_t i) {
    if (stopped()) return;
    const Object& o = *objects[i];
    Piece& p = *made[i];
    try {
      p.steel = o.steel.get();
      p.shape = p.steel ? steel::exactShape(*p.steel, o.shape) : o.shape.fresh();
      if (p.shape.IsNull()) {
        if (!o.shape.IsNull()) ++failed;
        return;
      }
      p.box = geom::boundingBox(p.shape);
      p.checked = p.box.valid();
      const double mm = units::mm(doc);
      if (p.steel && p.steel->as<steel::PartData>() && std::fabs(steel::shownScale(*p.steel, o.shape) * mm - 1) < 1e-6) {
        const auto made = steel::placedParts(*p.steel);
        if (made.size() == 1) {  // the frame in the model's unit, as the shape is
          p.shapeKey = parts::geometryKey(made[0].part), p.frame = made[0].frame;
          p.frame.origin = p.frame.origin / mm;
        }
      }
    } catch (const Standard_Failure&) {
      ++failed;
    }
  });
  work::check();

  // Pairs whose boxes come near enough, each once, found by sweeping along x.
  std::vector<std::pair<double, ObjectId>> along;
  for (ObjectId id : b)
    if (pieces[id].checked) along.emplace_back(pieces[id].box.min.x, id);
  std::sort(along.begin(), along.end());
  double widest = 0;
  for (auto& [x, id] : along) widest = std::max(widest, pieces[id].box.max.x - x);
  std::set<std::pair<ObjectId, ObjectId>> done;
  std::vector<std::pair<ObjectId, ObjectId>> pairs;
  for (ObjectId i : a) {
    const Piece& p = pieces[i];
    if (!p.checked) continue;
    const BBox& x = p.box;
    auto it = std::lower_bound(along.begin(), along.end(), std::make_pair(x.min.x - clearance - widest, ObjectId(0)));
    for (; it != along.end() && it->first <= x.max.x + clearance; ++it) {
      const ObjectId j = it->second;
      const Piece& q = pieces[j];
      const BBox& y = q.box;
      if (i == j || y.max.x + clearance < x.min.x) continue;
      if (x.min.y > y.max.y + clearance || y.min.y > x.max.y + clearance || x.min.z > y.max.z + clearance || y.min.z > x.max.z + clearance) continue;
      if (bolts(p.steel, j) || bolts(q.steel, i)) continue;
      if (done.insert(std::minmax(i, j)).second) pairs.emplace_back(i, j);
    }
    work::check();
  }
  std::sort(pairs.begin(), pairs.end());

  struct Found {
    bool clash = false, touch = false, failed = false;
    double apart = 0;
    Vec3 at;
  };
  // Framed steel repeats the same meeting of the same two parts over and over: each is worked once,
  // its place kept in the first part's own axes.
  std::vector<std::size_t> work_of(pairs.size()), first;
  std::map<Arrangement, std::size_t> seen;
  for (std::size_t k = 0; k < pairs.size(); ++k) {
    const Piece &p = pieces.at(pairs[k].first), &q = pieces.at(pairs[k].second);
    if (p.shapeKey && q.shapeKey) {
      const auto [it, fresh] = seen.emplace(arrangement(p, q, mm), first.size());
      work_of[k] = it->second;
      if (fresh) first.push_back(k);
    } else {
      work_of[k] = first.size();
      first.push_back(k);
    }
  }
  std::vector<Found> found(first.size());
  inParallel(first.size(), [&](std::size_t n) {
    if (stopped()) return;
    const Piece &p = pieces.at(pairs[first[n]].first), &q = pieces.at(pairs[first[n]].second);
    try {
      BRepExtrema_DistShapeShape d;
      d.SetFlag(Extrema_ExtFlag_MIN);
      d.LoadS1(p.shape);
      d.LoadS2(q.shape);
      if (!d.Perform() || d.NbSolution() < 1) {
        found[n].failed = true;
        return;
      }
      if (d.Value() > clearance + 1e-9) return;
      Found& f = found[n];
      if (p.steel && q.steel && clearance <= 0 && sharedVolume(p.shape, q.shape, little) < little) {
        f.touch = true;
        return;
      }
      f.clash = true, f.apart = d.Value();
      f.at = (occ::toVec(d.PointOnShape1(1)) + occ::toVec(d.PointOnShape2(1))) * 0.5;
      if (p.shapeKey && q.shapeKey) f.at = p.frame.localPoint(f.at);
    } catch (const Standard_Failure&) {
      found[n].failed = true;
    }
  });
  work::check();
  out.unchecked = failed;
  for (std::size_t k = 0; k < pairs.size(); ++k) {
    const Found& f = found[work_of[k]];
    out.touching += f.touch;
    out.unchecked += f.failed;
    if (!f.clash) continue;
    const Piece &p = pieces.at(pairs[k].first), &q = pieces.at(pairs[k].second);
    out.list.push_back({pairs[k].first, pairs[k].second, f.apart, p.shapeKey && q.shapeKey ? p.frame.point(f.at) : f.at});
  }
  return out;
}

}  // namespace ak
