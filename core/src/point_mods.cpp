// The one-time helps for a point (Between, From, Along, OnCrv ...) and the point filters
// (.x, .yz ...). They work on typed and clicked points alike, so they live in the session.
#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/snapgeom.hpp>
#include <akriti/units.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_CompCurve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cctype>
#include <cmath>

namespace ak {

namespace {

std::string lowered(std::string s) {
  while (!s.empty() && (s[0] == '_' || s[0] == '-')) s.erase(s.begin());
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

using K = PointMod::Kind;

struct Named {
  const char* name;
  K kind;
  bool persistent;
};
const Named kMods[] = {
    {"between", K::Between, false},     {"from", K::From, false},           {"along", K::Along, false},
    {"alongparallel", K::AlongParallel, false}, {"alongp", K::AlongParallel, false},
    {"perpfrom", K::PerpFrom, false},   {"perpendicularfrom", K::PerpFrom, false},
    {"tanfrom", K::TanFrom, false},     {"tangentfrom", K::TanFrom, false},
    {"oncrv", K::OnCurve, false},       {"oncurve", K::OnCurve, false},     {"poncrv", K::OnCurve, true},
    {"onsrf", K::OnSurface, false},     {"onsurface", K::OnSurface, false}, {"ponsrf", K::OnSurface, true},
    {"onpsrf", K::OnSurface, false},    {"onpolysrf", K::OnSurface, false}, {"onpolysurface", K::OnSurface, false},
    {"ponpsrf", K::OnSurface, true},    {"onmesh", K::OnMesh, false},       {"ponmesh", K::OnMesh, true},
    {"percent", K::Percent, false},     {"percentage", K::Percent, false},  {"nosnap", K::NoSnap, false},
};

Vec3 nearestOf(const std::vector<Vec3>& v, const Vec3& p) {
  Vec3 best = p;
  double d = 1e300;
  for (const Vec3& q : v)
    if (const double k = (q - p).length(); k < d) d = k, best = q;
  return best;
}

// Places every `percent` of the way along a curve (one place from 50 up).
std::vector<Vec3> percentMarks(const TopoDS_Shape& s, double percent) {
  std::vector<Vec3> out;
  if (percent <= 0 || percent > 100) return out;
  auto walk = [&](auto& curve) {
    const double total = GCPnts_AbscissaPoint::Length(curve);
    for (double k = percent; k <= 100 + 1e-9 && out.size() < 1000; k += percent) {
      GCPnts_AbscissaPoint at(curve, total * std::min(k, 100.0) / 100.0, curve.FirstParameter());
      if (at.IsDone()) {
        const gp_Pnt p = curve.Value(at.Parameter());
        out.push_back({p.X(), p.Y(), p.Z()});
      }
      if (percent >= 50) break;
    }
  };
  if (s.ShapeType() == TopAbs_WIRE) {
    BRepAdaptor_CompCurve c(TopoDS::Wire(s));
    walk(c);
  } else {
    TopExp_Explorer x(s, TopAbs_EDGE);
    if (!x.More()) return out;
    BRepAdaptor_Curve c(TopoDS::Edge(x.Current()));
    walk(c);
  }
  return out;
}

}  // namespace

bool CommandSession::startPointMod(const std::string& word) {
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Point) return false;
  const std::string w = lowered(word);
  for (const Named& m : kMods)
    if (w == m.name) {
      mod_ = {};
      mod_.kind = m.kind, mod_.persistent = m.persistent;
      mod_.ready = m.kind == K::NoSnap;
      return true;
    }
  return false;
}

bool CommandSession::pointModWantsObject() const {
  if (mod_.ready || !mod_.shape.IsNull()) return false;
  if (mod_.kind == K::Percent) return mod_.percent.has_value();
  return mod_.kind == K::PerpFrom || mod_.kind == K::TanFrom || mod_.kind == K::OnCurve || mod_.kind == K::OnSurface || mod_.kind == K::OnMesh;
}

void CommandSession::pointModObject(ObjectId id, const std::optional<Vec3>& at) {
  if (!pointModWantsObject()) return;
  const auto o = doc_.get(refObject(id));
  TopoDS_Shape s;
  if (o) try {
      s = shapeOfRef(doc_, id);
    } catch (const std::exception&) {
    }
  const bool curve = !s.IsNull() && !TopExp_Explorer(s, TopAbs_FACE).More() && TopExp_Explorer(s, TopAbs_EDGE).More();
  const bool wantsCurve = mod_.kind == K::PerpFrom || mod_.kind == K::TanFrom || mod_.kind == K::OnCurve || mod_.kind == K::Percent;
  const bool fits = !s.IsNull() && (wantsCurve ? curve
                                    : mod_.kind == K::OnMesh ? o->kind() == GeomKind::Mesh
                                                             : o->kind() != GeomKind::Mesh && TopExp_Explorer(s, TopAbs_FACE).More());
  if (!fits) {
    say(wantsCurve ? "Pick a curve or an edge" : mod_.kind == K::OnMesh ? "Pick a mesh" : "Pick a surface or a face");
    return;
  }
  mod_.shape = s;
  switch (mod_.kind) {
    case K::OnCurve:
    case K::OnSurface:
    case K::OnMesh: mod_.ready = true; break;
    case K::Percent:
      mod_.marks = percentMarks(s, *mod_.percent);
      if (mod_.marks.empty()) say("Percent takes a number from 1 to 100"), mod_ = {};
      else mod_.ready = true;
      break;
    default:
      if (at) takePointModPoint(*at);
      break;
  }
}

Vec3 CommandSession::pointModHeld(const Vec3& p) const {
  if (!mod_.ready) return p;
  switch (mod_.kind) {
    case K::Along:
    case K::AlongParallel:
    case K::PerpFrom:
    case K::TanFrom: return mod_.lineAt + mod_.lineDir * (p - mod_.lineAt).dot(mod_.lineDir);
    case K::OnCurve:
    case K::OnSurface:
    case K::OnMesh: return geom::closestPoint(mod_.shape, p);
    case K::Percent: return nearestOf(mod_.marks, p);
    default: return p;
  }
}

// A point given while a help is still collecting. True: it was the help's, not the command's.
bool CommandSession::takePointModPoint(const Vec3& p) {
  if (mod_.kind == K::None || mod_.ready) return false;
  if (pointModWantsObject() || (mod_.kind == K::Percent && !mod_.percent)) return true;  // neither takes a point yet
  mod_.points.push_back(p);
  const auto& v = mod_.points;
  auto line = [&](const Vec3& at, const Vec3& dir) {
    if (dir.length() < 1e-9) {
      say("Those two points are the same");
      mod_ = {};
      return;
    }
    mod_.lineAt = at, mod_.lineDir = dir.normalized(), mod_.ready = true;
  };
  switch (mod_.kind) {
    case K::Between:
      if (v.size() == 2) {
        const Vec3 mid = (v[0] + v[1]) * 0.5;
        mod_ = {};
        feedPoint(mid);
      }
      break;
    case K::From:
      lastPoint_ = p;  // ortho, distances, angles and r... count from here
      mod_.ready = true;
      break;
    case K::Along:
      if (v.size() == 2) line(v[0], v[1] - v[0]);
      break;
    case K::AlongParallel:
      if (v.size() == 3) line(v[2], v[1] - v[0]);
      break;
    case K::PerpFrom:
    case K::TanFrom: {
      const Vec3 at = geom::closestPoint(mod_.shape, p);
      const auto t = snapgeom::tangentsAt(mod_.shape, at, 1e-2);
      if (t.empty()) {
        say("The curve has no direction there");
        mod_ = {};
        break;
      }
      Vec3 dir = t.front();
      if (mod_.kind == K::PerpFrom) {
        dir = cplane.normal().cross(t.front());
        if (dir.length() < 1e-9) dir = cplane.xAxis.cross(t.front());
      }
      line(at, dir);
      break;
    }
    default: break;
  }
  return true;
}

void CommandSession::endPointHelps() {
  if (!mod_.persistent) mod_ = {};
}

// Point filters. True: `p` is now the whole point; false: it gave some coordinates only.
bool CommandSession::takeFilterPoint(Vec3& p) {
  if (!filterNext_ && !filterHave_) return true;
  const Plane f = filterWorld_ ? Plane::worldXY() : cplane;
  const Vec3 d = p - f.origin;
  Vec3 c{d.dot(f.xAxis), d.dot(f.yAxis), d.dot(f.normal())};
  if (filterNext_) {
    if (filterNext_ & 1) filtered_.x = c.x;
    if (filterNext_ & 2) filtered_.y = c.y;
    if (filterNext_ & 4) filtered_.z = c.z;
    filterHave_ |= filterNext_;
    filterNext_ = 0;
    if (filterHave_ != 7) return false;
  }
  if (filterHave_ & 1) c.x = filtered_.x;
  if (filterHave_ & 2) c.y = filtered_.y;
  if (filterHave_ & 4) c.z = filtered_.z;
  p = f.origin + f.xAxis * c.x + f.yAxis * c.y + f.normal() * c.z;
  filterHave_ = 0;
  return true;
}

std::string CommandSession::filterNeeds() const {
  const int need = filterNext_ ? filterNext_ : filterHave_ ? 7 & ~filterHave_ : 0;
  std::string s;
  if (need & 1) s += "X";
  if (need & 2) s += "Y";
  if (need & 4) s += "Z";
  return s;
}

// A typed word that is a help, a filter, or what a help in progress is waiting for.
bool CommandSession::pointModToken(const std::string& tok) {
  auto* in = currentInput();
  if (!in || tok.empty()) return false;
  // .x .y .z .xy .xz .yz and their world forms
  if (tok[0] == '.' && tok.size() >= 2 && std::isalpha((unsigned char)tok[1])) {
    std::string s = lowered(tok.substr(1));
    const bool world = !s.empty() && s[0] == 'w';
    if (world) s.erase(s.begin());
    int mask = 0;
    for (char c : s) {
      const int bit = c == 'x' ? 1 : c == 'y' ? 2 : c == 'z' ? 4 : 0;
      if (!bit || (mask & bit)) return false;
      mask |= bit;
    }
    if (!mask || mask == 7) return false;
    filterNext_ = mask & ~filterHave_, filterWorld_ = world;
    return true;
  }
  const LengthUnit units = doc_.state().units;
  if (mod_.kind == K::Percent && !mod_.percent) {
    double v;
    if (!parseLengthText(tok, units, v)) return false;
    mod_.percent = v;
    return true;
  }
  if (pointModWantsObject() && tok[0] == '#') {
    pointModObject(ObjectId(std::strtoull(tok.c_str() + 1, nullptr, 10)), std::nullopt);
    return true;
  }
  // A distance typed while riding a line: that far from where the line starts.
  if (mod_.ready && (mod_.kind == K::Along || mod_.kind == K::AlongParallel || mod_.kind == K::PerpFrom || mod_.kind == K::TanFrom)) {
    double d;
    if (parseLengthText(tok, units, d)) {
      feedPoint(mod_.lineAt + mod_.lineDir * d);
      return true;
    }
  }
  // An option at the prompt comes before a help of the same name.
  const std::string w = lowered(tok);
  for (const auto& o : in->options)
    if (lowered(o.name) == w) return false;
  return startPointMod(tok);
}

}  // namespace ak
