#include <akriti/steel/numbering.hpp>

#include <akriti/parts/light.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>
#include <akriti/geometry.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace ak::steel {
namespace {

// A rigid turn and move: p' = x*p.x + y*p.y + z*p.z + t.
struct Turning {
  Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, t;
  Vec3 dir(const Vec3& d) const { return x * d.x + y * d.y + z * d.z; }
  Vec3 point(const Vec3& p) const { return dir(p) + t; }
};

struct Bore {                       // one stretch of a hole through material
  Vec3 a, b, slotDir;
  double diameter = 0, slot = 0;
};

// What a part looks like in its own axes.
struct Form {
  std::string key;                  // what must be the same before geometry is looked at
  bool plate = false, column = false;
  parts::Frame frame;               // its own axes in the model
  std::vector<Vec3> v;              // corner points of its surface
  std::vector<std::pair<int, int>> edges;
  std::vector<Bore> bores;
  std::vector<std::pair<Vec3, Vec3>> outline;  // plate: its outline's sides
  double volume = 0, area = 0;
  Vec3 centre, size;                // of its volume; of its box
  std::uint64_t signature = 0;
};

void mix(std::uint64_t& h, std::int64_t v) { h = (h ^ std::uint64_t(v)) * 1099511628211ull; }
void mixText(std::uint64_t& h, const std::string& s) {
  for (unsigned char c : s) mix(h, c);
  mix(h, 0xff);
}
std::int64_t coarse(double v) { return std::llround((v + 0.0731) * 2); }  // half a millimetre
std::array<std::int64_t, 3> coarse(const Vec3& p) { return {coarse(p.x), coarse(p.y), coarse(p.z)}; }

double toSegment(const Vec3& p, const Vec3& a, const Vec3& b) {
  const Vec3 d = b - a;
  const double l2 = d.dot(d);
  const double t = l2 > 0 ? std::clamp((p - a).dot(d) / l2, 0.0, 1.0) : 0;
  return (p - (a + d * t)).length();
}

// Where a line runs through the material: ray against every triangle of the closed surface.
void bore(const std::vector<Vec3>& v, const std::vector<std::array<int, 3>>& tris, const parts::Hole& h, std::vector<Bore>& out) {
  std::vector<double> at;
  for (const auto& t : tris) {
    const Vec3 a = v[std::size_t(t[0])], e1 = v[std::size_t(t[1])] - a, e2 = v[std::size_t(t[2])] - a;
    const Vec3 p = h.dir.cross(e2);
    const double det = e1.dot(p);
    if (std::fabs(det) < 1e-9) continue;
    const Vec3 s = h.at - a;
    const double u = s.dot(p) / det;
    if (u < -1e-9 || u > 1 + 1e-9) continue;
    const Vec3 q = s.cross(e1);
    const double w = h.dir.dot(q) / det;
    if (w < -1e-9 || u + w > 1 + 1e-9) continue;
    at.push_back(e2.dot(q) / det);
  }
  std::sort(at.begin(), at.end());
  at.erase(std::unique(at.begin(), at.end(), [](double a, double b) { return b - a < 1e-6; }), at.end());
  for (std::size_t i = 0; i + 1 < at.size(); i += 2) {
    const double lo = std::max(at[i], h.from), hi = std::min(at[i + 1], h.to);
    if (hi - lo < 1e-3) continue;
    out.push_back({h.at + h.dir * lo, h.at + h.dir * hi, h.slotDir, h.diameter, h.slotLength});
  }
}

std::optional<Form> formOf(const Entity& e, const NumberingSettings& set) {
  const PartData* p = e.as<PartData>();
  if (!p) return std::nullopt;
  const std::vector<Placed> placed = placedParts(e);
  if (placed.empty()) return std::nullopt;
  Form f;
  f.plate = p->form == PartData::PlateForm;
  f.column = p->type == "Column";
  f.frame = placed.front().frame;
  const auto section = sectionFor(p->profile);
  f.key = (section ? section->name : p->profile) + "|" + p->material + "|" + p->finish + "|" + (set.name ? p->name : "") +
          (f.plate ? "|plate" : "|member") + "|" + std::to_string(p->camber);

  std::vector<Vec3> raw;
  std::vector<std::array<int, 3>> tris;
  std::vector<std::pair<int, int>> sides;
  for (const Placed& one : placed) {
    parts::Part bare = one.part;
    bare.holes.clear();
    const Mesh m = parts::lightMesh(bare, 0);
    const int base = int(raw.size());
    for (const Vec3& q : m.v) raw.push_back(f.frame.localPoint(one.frame.point(q)));
    for (const auto& face : m.f) {
      const int n = face.d == face.c || face.d < 0 ? 3 : 4;
      const int idx[4] = {face.a + base, face.b + base, face.c + base, face.d + base};
      for (int i = 0; i < n; ++i) sides.push_back({idx[i], idx[(i + 1) % n]});
      tris.push_back({idx[0], idx[1], idx[2]});
      if (n == 4) tris.push_back({idx[0], idx[2], idx[3]});
    }
  }
  if (raw.empty() || tris.empty()) return std::nullopt;

  // One point for points that sit together (faces do not share theirs).
  std::map<std::array<std::int64_t, 3>, int> where;
  std::vector<int> as(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const std::array<std::int64_t, 3> k{std::llround(raw[i].x * 100), std::llround(raw[i].y * 100), std::llround(raw[i].z * 100)};
    auto [it, fresh] = where.try_emplace(k, int(f.v.size()));
    if (fresh) f.v.push_back(raw[i]);
    as[i] = it->second;
  }
  std::set<std::pair<int, int>> once;
  for (auto [a, b] : sides) {
    const int x = as[std::size_t(a)], y = as[std::size_t(b)];
    if (x != y) once.insert({std::min(x, y), std::max(x, y)});
  }
  f.edges.assign(once.begin(), once.end());

  Vec3 lo = f.v.front(), hi = f.v.front();
  for (const Vec3& q : f.v) {
    lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
    hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
  }
  f.size = hi - lo;
  const Vec3 mid = (lo + hi) * 0.5;
  Vec3 moment;
  for (const auto& t : tris) {
    const Vec3 a = raw[std::size_t(t[0])] - mid, b = raw[std::size_t(t[1])] - mid, c = raw[std::size_t(t[2])] - mid;
    const double six = a.dot(b.cross(c));
    f.volume += six / 6;
    moment += (a + b + c) * (six / 24);
    f.area += (b - a).cross(c - a).length() / 2;
  }
  f.centre = std::fabs(f.volume) > 1e-9 ? mid + moment * (1 / f.volume) : mid;

  if (set.holes)
    for (const Placed& one : placed)
      for (const parts::Hole& h : one.part.holes) {
        parts::Hole own = h;
        own.at = f.frame.localPoint(one.frame.point(h.at));
        own.dir = f.frame.localDirection(one.frame.direction(h.dir));
        own.slotDir = f.frame.localDirection(one.frame.direction(h.slotDir));
        bore(raw, tris, own, f.bores);
      }
  if (f.plate) {
    const auto& o = placed.front().part.outline;
    for (std::size_t i = 0; i < o.size(); ++i) f.outline.push_back({o[i], o[(i + 1) % o.size()]});
  }

  std::uint64_t h = 1469598103934665603ull;
  mixText(h, f.key);
  std::vector<std::array<std::int64_t, 3>> pts;
  for (const Vec3& q : f.v) pts.push_back(coarse(q));
  std::sort(pts.begin(), pts.end());
  for (const auto& q : pts)
    for (auto c : q) mix(h, c);
  std::vector<std::array<std::int64_t, 8>> bs;
  for (const Bore& b : f.bores) {
    auto a = coarse(b.a), c = coarse(b.b);
    if (c < a) std::swap(a, c);
    bs.push_back({a[0], a[1], a[2], c[0], c[1], c[2], coarse(b.diameter * 5), coarse(b.slot)});
  }
  std::sort(bs.begin(), bs.end());
  for (const auto& b : bs)
    for (auto c : b) mix(h, c);
  f.signature = h;
  return f;
}

// Every point of each surface lies on the other's edges.
bool surfaceMatches(const Form& a, const Form& b, const Turning& t, double tol) {
  std::vector<Vec3> moved;
  moved.reserve(a.v.size());
  for (const Vec3& q : a.v) moved.push_back(t.point(q));
  auto on = [tol](const Vec3& p, const std::vector<Vec3>& pts, const std::vector<std::pair<int, int>>& edges) {
    for (auto [i, k] : edges)
      if (toSegment(p, pts[std::size_t(i)], pts[std::size_t(k)]) <= tol) return true;
    return false;
  };
  for (const Vec3& q : moved)
    if (!on(q, b.v, b.edges)) return false;
  for (const Vec3& q : b.v)
    if (!on(q, moved, a.edges)) return false;
  return true;
}

bool boresMatch(const Form& a, const Form& b, const Turning& t, double tol) {
  if (a.bores.size() != b.bores.size()) return false;
  std::vector<bool> used(b.bores.size(), false);
  for (const Bore& h : a.bores) {
    const Vec3 p = t.point(h.a), q = t.point(h.b), s = t.dir(h.slotDir);
    bool found = false;
    for (std::size_t i = 0; i < b.bores.size() && !found; ++i) {
      const Bore& o = b.bores[i];
      if (used[i] || std::fabs(o.diameter - h.diameter) > 0.1 || std::fabs(o.slot - h.slot) > 0.1) continue;
      if (h.slot > 0 && std::fabs(s.dot(o.slotDir)) < 0.9999) continue;
      const bool ends = ((p - o.a).length() <= tol && (q - o.b).length() <= tol) || ((p - o.b).length() <= tol && (q - o.a).length() <= tol);
      if (ends) used[i] = found = true;
    }
    if (!found) return false;
  }
  return true;
}

// Ways to lay part a on part b.
std::vector<Turning> turns(const Form& a, const Form& b, const NumberingSettings& set) {
  std::vector<Turning> out;
  const double tol = set.tolerance;
  auto add = [&](Turning t) {
    t.t = b.centre - t.dir(a.centre);
    out.push_back(t);
  };
  if (!a.plate) {
    const bool keepWay = (a.column && set.columnOrientation) || (!a.column && set.beamOrientation);
    for (int way : {1, -1}) {
      if (way < 0 && keepWay) continue;
      for (int quarter = 0; quarter < 4; ++quarter) {
        const double c = quarter == 0 ? 1 : quarter == 2 ? -1 : 0, s = quarter == 1 ? 1 : quarter == 3 ? -1 : 0;
        Turning t;
        t.x = {double(way), 0, 0};
        t.y = {0, c, s};
        t.z = way > 0 ? Vec3{0, -s, c} : Vec3{0, s, -c};
        add(t);
      }
    }
    return out;
  }
  if (a.outline.empty()) return out;
  std::size_t longest = 0;
  auto length = [](const std::pair<Vec3, Vec3>& s) { return (s.second - s.first).length(); };
  for (std::size_t i = 1; i < a.outline.size(); ++i)
    if (length(a.outline[i]) > length(a.outline[longest]) + 1e-6) longest = i;
  const Vec3 from = a.outline[longest].second - a.outline[longest].first;
  for (const auto& side : b.outline) {
    if (std::fabs(length(side) - length(a.outline[longest])) > 2 * tol) continue;
    const Vec3 to = side.second - side.first;
    for (int face : {1, -1})        // -1: turned over
      for (int sense : {1, -1}) {
        const double turn = std::atan2(to.y * sense, to.x * sense) - std::atan2(from.y * face, from.x);
        const double c = std::cos(turn), s = std::sin(turn);
        Turning t;
        t.x = {c, s, 0};
        t.y = Vec3{-s, c, 0} * double(face);
        t.z = {0, 0, double(face)};
        add(t);
      }
  }
  return out;
}

bool closeEnough(const Form& a, const Form& b, double tol) {
  if (a.key != b.key || a.plate != b.plate) return false;
  if (std::fabs(a.volume - b.volume) > tol * std::max(a.area, b.area) * 0.5 + 1) return false;
  if (std::fabs(a.area - b.area) > 0.01 * std::max(a.area, b.area) + 100) return false;
  return a.plate || std::fabs(a.size.x - b.size.x) <= 2 * tol;
}

std::optional<Turning> sameShape(const Form& a, const Form& b, const NumberingSettings& set) {
  if (!closeEnough(a, b, set.tolerance)) return std::nullopt;
  for (const Turning& t : turns(a, b, set))
    if (boresMatch(a, b, t, set.tolerance) && surfaceMatches(a, b, t, set.tolerance)) return t;
  return std::nullopt;
}

// ---- assemblies --------------------------------------------------------------------------

struct Loose {                      // a part of an assembly other than the main one, in the main part's axes
  int partClass = -1;
  std::vector<Vec3> v;
  std::vector<std::pair<int, int>> edges;
};
struct Bolt {
  Vec3 at;
  double size = 0, length = 0;
};
struct Group {                      // an assembly, in the main part's axes
  std::string key;
  const Form* main = nullptr;
  int mainClass = -1;
  std::vector<Loose> loose;
  std::vector<Bolt> bolts;
  std::uint64_t signature = 0;
};

bool looseMatches(const Loose& a, const Loose& b, const Turning& t, double tol) {
  if (a.partClass != b.partClass) return false;
  Form x, y;
  x.v = a.v, x.edges = a.edges, y.v = b.v, y.edges = b.edges;
  return surfaceMatches(x, y, t, tol);
}

bool sameGroup(const Group& a, const Group& b, const NumberingSettings& set) {
  if (a.key != b.key || a.mainClass != b.mainClass || a.loose.size() != b.loose.size() || a.bolts.size() != b.bolts.size()) return false;
  const double tol = set.tolerance;
  if (!closeEnough(*a.main, *b.main, tol)) return false;
  for (const Turning& t : turns(*a.main, *b.main, set)) {
    if (!boresMatch(*a.main, *b.main, t, tol) || !surfaceMatches(*a.main, *b.main, t, tol)) continue;
    std::vector<bool> used(b.loose.size(), false);
    bool all = true;
    for (const Loose& p : a.loose) {
      bool found = false;
      for (std::size_t i = 0; i < b.loose.size() && !found; ++i)
        if (!used[i] && looseMatches(p, b.loose[i], t, tol)) used[i] = found = true;
      if (!found) {
        all = false;
        break;
      }
    }
    std::vector<bool> taken(b.bolts.size(), false);
    for (const Bolt& p : a.bolts) {
      if (!all) break;
      const Vec3 q = t.point(p.at);
      bool found = false;
      for (std::size_t i = 0; i < b.bolts.size() && !found; ++i)
        if (!taken[i] && b.bolts[i].size == p.size && std::fabs(b.bolts[i].length - p.length) < 0.5 && (b.bolts[i].at - q).length() <= tol)
          taken[i] = found = true;
      if (!found) all = false;
    }
    if (all) return true;
  }
  return false;
}

// ---- giving numbers ------------------------------------------------------------------------

std::string written(const Mark& m, const NumberingSettings& set) {
  return m.number > 0 ? m.prefix + set.separator + std::to_string(m.number) : "";
}
std::string seriesKey(const Series& s) { return s.prefix + "|" + std::to_string(s.start); }

// Whether a number was given in this series. One with no record of its series (an old file) passes.
bool inSeries(const Project& pr, const Mark& m, const Series& s, bool assembly) {
  if (m.prefix != s.prefix) return false;
  bool elsewhere = false;
  for (const NumberRecord& r : pr.numbers) {
    if (r.assembly != assembly || r.number != m.number) continue;
    if (r.series == seriesKey(s)) return true;
    elsewhere = elsewhere || r.series.rfind(s.prefix + "|", 0) == 0;
  }
  return !elsewhere;
}

struct Class {
  Series series;
  std::vector<ObjectId> members;    // in numbering order
  std::uint64_t signature = 0;      // of the first member
  std::set<std::uint64_t> signatures;
  int number = 0;
};

// Numbers for the classes of parts, or of assemblies.
void give(std::vector<Class>& classes, const std::map<ObjectId, Mark>& had, const std::map<ObjectId, std::uint64_t>& sig,
          const Project& pr, bool assembly) {
  std::map<std::string, std::set<int>> taken, used;
  for (const NumberRecord& r : pr.numbers)
    if (r.assembly == assembly) used[r.series].insert(r.number);
  auto claim = [&](Class& c, int n) {
    if (n <= 0 || taken[c.series.prefix].count(n)) return false;
    c.number = n;
    taken[c.series.prefix].insert(n);
    return true;
  };
  auto votes = [&](const Class& c, bool unchangedOnly) {
    std::map<int, int> count;
    for (ObjectId id : c.members) {
      const Mark& m = had.at(id);
      if (m.number > 0 && inSeries(pr, m, c.series, assembly) && (!unchangedOnly || m.signature == sig.at(id))) ++count[m.number];
    }
    std::vector<std::pair<int, int>> by;
    for (auto [n, k] : count) by.push_back({-k, n});
    std::sort(by.begin(), by.end());
    std::vector<int> out;
    for (auto [k, n] : by) out.push_back(n);
    return out;
  };
  // What has not changed keeps its number.
  for (Class& c : classes)
    for (int n : votes(c, true))
      if (claim(c, n)) break;
  // What looks like something numbered before takes that number.
  for (Class& c : classes) {
    if (c.number) continue;
    for (const NumberRecord& r : pr.numbers)
      if (r.assembly == assembly && r.series == seriesKey(c.series) && c.signatures.count(r.form) && claim(c, r.number)) break;
  }
  // A changed piece keeps its number if nothing else has it.
  for (Class& c : classes) {
    if (c.number) continue;
    for (int n : votes(c, false))
      if (claim(c, n)) break;
  }
  for (Class& c : classes) {
    if (c.number) continue;
    int n = std::max(1, c.series.start);
    while (taken[c.series.prefix].count(n) || (!pr.numbering.reuseOld && used[seriesKey(c.series)].count(n))) ++n;
    claim(c, n);
  }
}

struct Worked {
  NumberingSettings set;
  std::map<ObjectId, Form> forms;
  std::vector<Assembly> groups;
  std::vector<Group> shapes;                        // one for each assembly
  std::map<ObjectId, std::uint64_t> partSig, assemblySig;
  std::vector<Class> parts, assemblies;
};

Worked work(const Document& doc, bool classify) {
  Worked w;
  w.set = project(doc).numbering;
  std::vector<ObjectId> ids;
  for (ObjectId id : partIds(doc)) {
    auto f = formOf(*entityOf(doc, id), w.set);
    if (!f) continue;
    w.partSig[id] = f->signature;
    w.forms.emplace(id, std::move(*f));
    ids.push_back(id);
  }
  // Numbering order: by place, x then y then z.
  std::map<ObjectId, std::array<std::int64_t, 3>> place;
  for (ObjectId id : ids) {
    const Form& f = w.forms.at(id);
    place[id] = coarse(f.frame.point(f.centre));
  }
  auto byPlace = [&](ObjectId a, ObjectId b) { return std::tie(place.at(a), a) < std::tie(place.at(b), b); };
  std::sort(ids.begin(), ids.end(), byPlace);

  // Part classes.
  std::map<ObjectId, int> classOf;
  std::map<std::pair<std::string, std::uint64_t>, int> seen;   // series and signature
  std::map<std::string, std::vector<int>> buckets;              // series and key
  if (classify)
    for (ObjectId id : ids) {
      const Form& f = w.forms.at(id);
      const Series s = entityOf(doc, id)->as<PartData>()->partSeries;
      const std::string series = seriesKey(s);
      int c = -1;
      if (auto it = seen.find({series, f.signature}); it != seen.end()) c = it->second;
      else
        for (int i : buckets[series + "|" + f.key])
          if (sameShape(f, w.forms.at(w.parts[std::size_t(i)].members.front()), w.set)) {
            c = i;
            break;
          }
      if (c < 0) {
        c = int(w.parts.size());
        w.parts.push_back({s, {}, f.signature, {}, 0});
        buckets[series + "|" + f.key].push_back(c);
      }
      seen[{series, f.signature}] = c;
      w.parts[std::size_t(c)].members.push_back(id);
      w.parts[std::size_t(c)].signatures.insert(f.signature);
      classOf[id] = c;
    }

  // Assemblies.
  w.groups = assemblies(doc);
  std::erase_if(w.groups, [&](const Assembly& a) { return !w.forms.count(a.main); });
  std::sort(w.groups.begin(), w.groups.end(), [&](const Assembly& a, const Assembly& b) { return byPlace(a.main, b.main); });
  std::map<std::string, std::vector<std::pair<int, std::size_t>>> groupBuckets;  // class, first shape
  for (const Assembly& a : w.groups) {
    const Form& main = w.forms.at(a.main);
    const Series s = entityOf(doc, a.main)->as<PartData>()->assemblySeries;
    Group g;
    g.main = &main;
    g.mainClass = classify ? classOf.at(a.main) : -1;
    std::vector<std::array<std::int64_t, 4>> where;
    for (ObjectId id : a.parts) {
      if (id == a.main || !w.forms.count(id)) continue;
      const Form& f = w.forms.at(id);
      Loose l;
      l.partClass = classify ? classOf.at(id) : -1;
      for (const Vec3& q : f.v) l.v.push_back(main.frame.localPoint(f.frame.point(q)));
      l.edges = f.edges;
      const auto c = coarse(main.frame.localPoint(f.frame.point(f.centre)));
      where.push_back({std::int64_t(f.signature), c[0], c[1], c[2]});
      g.loose.push_back(std::move(l));
    }
    for (ObjectId b : a.bolts) {
      const Entity* e = entityOf(doc, b);
      const BoltData* bd = e->as<BoltData>();
      if (!w.set.bolts) break;
      for (const Vec3& q : e->boltAt) g.bolts.push_back({main.frame.localPoint(q), bd->size, e->boltLength});
    }
    // Welds are compared by kind and size, not by place: their parts already are.
    std::string welds;
    if (w.set.welds) {
      std::vector<std::string> each;
      for (ObjectId id : a.welds) {
        const WeldData& wd = *entityOf(doc, id)->as<WeldData>();
        if (!wd.above.type && !wd.below.type) continue;
        std::string s;
        for (const WeldSide& side : {wd.above, wd.below}) s += std::to_string(side.type) + "/" + std::to_string(std::llround(side.size * 10)) + " ";
        each.push_back(s + (wd.around ? "o" : ""));
      }
      std::sort(each.begin(), each.end());
      for (const std::string& s : each) welds += s + ";";
    }
    std::sort(where.begin(), where.end());
    std::uint64_t h = 1469598103934665603ull;
    if (w.set.welds) mixText(h, welds);
    mix(h, std::int64_t(main.signature));
    for (const auto& x : where)
      for (auto v : x) mix(h, v);
    mix(h, std::int64_t(g.bolts.size()));
    g.signature = h;
    g.key = seriesKey(s) + "|" + std::to_string(g.mainClass) + "|" + welds;
    for (ObjectId id : a.parts) w.assemblySig[id] = h;
    if (classify) {
      auto& bucket = groupBuckets[g.key];
      int c = -1;
      for (auto [cls, shape] : bucket)
        if (w.shapes[shape].signature == h || sameGroup(g, w.shapes[shape], w.set)) {
          c = cls;
          break;
        }
      if (c < 0) {
        c = int(w.assemblies.size());
        w.assemblies.push_back({s, {}, h, {}, 0});
        bucket.push_back({c, w.shapes.size()});
      }
      w.assemblies[std::size_t(c)].members.push_back(a.main);
      w.assemblies[std::size_t(c)].signatures.insert(h);
    }
    w.shapes.push_back(std::move(g));
  }
  return w;
}

void record(Project& pr, const Series& s, int number, std::uint64_t form, bool assembly) {
  for (NumberRecord& r : pr.numbers)
    if (r.assembly == assembly && r.series == seriesKey(s) && r.number == number) {
      r.form = form;
      return;
    }
  pr.numbers.push_back({seriesKey(s), number, form, assembly});
}

}  // namespace

NumberResult number(Document& doc, const std::vector<ObjectId>& only, bool preview) {
  Worked w = work(doc, true);
  Project pr = project(doc);
  std::map<ObjectId, Mark> hadPart, hadAssembly;
  for (auto& [id, f] : w.forms) {
    const PartData* p = entityOf(doc, id)->as<PartData>();
    hadPart[id] = p->partMark;
    hadAssembly[id] = p->assemblyMark;
  }
  give(w.parts, hadPart, w.partSig, pr, false);
  give(w.assemblies, hadAssembly, w.assemblySig, pr, true);

  std::map<ObjectId, Mark> part = hadPart, assembly = hadAssembly;
  for (const Class& c : w.parts)
    for (ObjectId id : c.members) part[id] = {c.series.prefix, c.number, w.partSig.at(id)};
  std::map<ObjectId, const Assembly*> groupOf;
  for (const Assembly& a : w.groups) groupOf[a.main] = &a;
  for (const Class& c : w.assemblies)
    for (ObjectId main : c.members)
      for (ObjectId id : groupOf.at(main)->parts) assembly[id] = {c.series.prefix, c.number, w.assemblySig.at(id)};

  const std::set<ObjectId> chosen(only.begin(), only.end());
  NumberResult out;
  std::set<std::string> partMarks, assemblyMarks;
  for (auto& [id, f] : w.forms) {
    const bool wanted = chosen.empty() || chosen.count(id);
    const Mark& p = wanted ? part[id] : hadPart[id];
    const Mark& a = wanted ? assembly[id] : hadAssembly[id];
    if (p.number) partMarks.insert(written(p, w.set));
    if (a.number) assemblyMarks.insert(written(a, w.set));
    if (p == hadPart[id] && a == hadAssembly[id]) continue;
    if (written(p, w.set) != written(hadPart[id], w.set)) out.changes.push_back({id, false, written(hadPart[id], w.set), written(p, w.set)});
    if (written(a, w.set) != written(hadAssembly[id], w.set)) out.changes.push_back({id, true, written(hadAssembly[id], w.set), written(a, w.set)});
    if (preview) continue;
    Entity e = *entityOf(doc, id);
    e.as<PartData>()->partMark = p;
    e.as<PartData>()->assemblyMark = a;
    update(doc, id, e);
  }
  out.partMarks = int(partMarks.size());
  out.assemblyMarks = int(assemblyMarks.size());
  if (!preview) {
    for (const Class& c : w.parts) record(pr, c.series, c.number, c.signature, false);
    for (const Class& c : w.assemblies) record(pr, c.series, c.number, c.signature, true);
    if (!(pr == project(doc))) setProject(doc, pr);
  }
  return out;
}

void clearNumbers(Document& doc, const std::vector<ObjectId>& only) {
  const std::vector<ObjectId> ids = only.empty() ? partIds(doc) : only;
  for (ObjectId id : ids) {
    const Entity* was = entityOf(doc, id);
    if (!was || !was->as<PartData>()) continue;
    Entity e = *was;
    e.as<PartData>()->partMark = {};
    e.as<PartData>()->assemblyMark = {};
    if (!(e == *was)) update(doc, id, e);
  }
  if (only.empty()) {
    Project pr = project(doc);
    if (!pr.numbers.empty()) pr.numbers.clear(), setProject(doc, pr);
  }
}

void changeNumber(Document& doc, ObjectId part, int n, bool assembly) {
  const Entity* e = entityOf(doc, part);
  if (!e || !e->as<PartData>()) throw std::runtime_error("Pick a part.");
  const Mark was = assembly ? e->as<PartData>()->assemblyMark : e->as<PartData>()->partMark;
  if (was.number == 0) throw std::runtime_error("Number the model first.");
  if (n < 1) throw std::runtime_error("A number starts at 1.");
  if (n == was.number) return;
  std::vector<ObjectId> same;
  for (ObjectId id : partIds(doc)) {
    const PartData* p = entityOf(doc, id)->as<PartData>();
    const Mark& m = assembly ? p->assemblyMark : p->partMark;
    if (m.prefix != was.prefix) continue;
    if (m.number == n) throw std::runtime_error(was.prefix + " " + std::to_string(n) + " is already in use.");
    if (m.number == was.number) same.push_back(id);
  }
  Project pr = project(doc);
  const PartData* first = e->as<PartData>();
  const Series s = assembly ? first->assemblySeries : first->partSeries;
  record(pr, s, n, was.signature, assembly);
  for (ObjectId id : same) {
    Entity x = *entityOf(doc, id);
    Mark& m = assembly ? x.as<PartData>()->assemblyMark : x.as<PartData>()->partMark;
    m.number = n;
    update(doc, id, x);
  }
  setProject(doc, pr);
}

std::map<ObjectId, Marks> marks(const Document& doc) {
  const Worked w = work(doc, false);
  const Project pr = project(doc);
  std::map<ObjectId, Series> heads;   // an assembly is numbered in its main part's series
  for (const Assembly& a : w.groups)
    for (ObjectId id : a.parts) heads[id] = entityOf(doc, a.main)->as<PartData>()->assemblySeries;
  std::map<ObjectId, Marks> out;
  for (auto& [id, f] : w.forms) {
    const PartData* p = entityOf(doc, id)->as<PartData>();
    Marks m;
    m.part = written(p->partMark, w.set);
    m.assembly = written(p->assemblyMark, w.set);
    m.partCurrent = p->partMark.number > 0 && p->partMark.signature == w.partSig.at(id) && inSeries(pr, p->partMark, p->partSeries, false);
    const auto a = w.assemblySig.find(id);
    m.assemblyCurrent = p->assemblyMark.number > 0 && a != w.assemblySig.end() && p->assemblyMark.signature == a->second &&
                        inSeries(pr, p->assemblyMark, heads.at(id), true);
    out[id] = std::move(m);
  }
  return out;
}

bool numbered(const Document& doc) {
  for (auto& [id, m] : marks(doc))
    if (!m.partCurrent || !m.assemblyCurrent) return false;
  return true;
}

}  // namespace ak::steel
