// Named positions and snapshots: see positions.hpp. Commands NamedPosition and Snapshots.
#include <akriti/positions.hpp>

#include "xform.hpp"

#include <akriti/layers.hpp>
#include <akriti/mesh.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Mat.hxx>
#include <gp_Quaternion.hxx>

#include <algorithm>
#include <set>
#include <sstream>

namespace ak::positions {

namespace {
const std::string kKey = "position:";
std::string put(const std::vector<Vec3>& p) {
  std::ostringstream s;
  s.precision(17);
  for (auto& q : p) s << ' ' << q.x << ' ' << q.y << ' ' << q.z;
  return s.str();
}
}  // namespace

std::vector<Vec3> marks(const Object& o) {
  std::vector<Vec3> p;
  const std::size_t most = 24;
  if (o.block) {
    const auto& m = o.block->at;
    const Vec3 t{m[3], m[7], m[11]};
    p = {t, t + Vec3{m[0], m[4], m[8]}, t + Vec3{m[1], m[5], m[9]}, t + Vec3{m[2], m[6], m[10]}};
    return p;
  }
  if (auto m = mesh::of(o.shape)) {
    const std::size_t n = m->v.size(), step = std::max<std::size_t>(1, n / most);
    for (std::size_t i = 0; i < n && p.size() < most; i += step) p.push_back(m->v[i]);
    return p;
  }
  // Points inside edges and faces too: a ball has no corners worth the name.
  for (TopExp_Explorer x(o.shape, TopAbs_VERTEX); x.More() && p.size() < most / 2; x.Next()) p.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(x.Current()))));
  for (TopExp_Explorer x(o.shape, TopAbs_EDGE); x.More() && p.size() < most; x.Next()) {
    const TopoDS_Edge e = TopoDS::Edge(x.Current());
    if (BRep_Tool::Degenerated(e)) continue;
    BRepAdaptor_Curve c(e);
    for (double f : {0.31, 0.67}) p.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * f)));
  }
  for (TopExp_Explorer x(o.shape, TopAbs_FACE); x.More() && p.size() < most + 6; x.Next()) {
    BRepAdaptor_Surface s(TopoDS::Face(x.Current()));
    const double u0 = s.FirstUParameter(), u1 = s.LastUParameter(), v0 = s.FirstVParameter(), v1 = s.LastVParameter();
    if (std::abs(u0) > 1e50 || std::abs(u1) > 1e50 || std::abs(v0) > 1e50 || std::abs(v1) > 1e50) continue;
    p.push_back(occ::toVec(s.Value(u0 + (u1 - u0) * 0.37, v0 + (v1 - v0) * 0.41)));
  }
  return p;
}

std::optional<gp_Trsf> between(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
  if (a.empty() || a.size() != b.size()) return {};
  // The longest side and the point farthest off it give the two frames.
  std::size_t j = 0, k = 0;
  double far = 0, off = 0;
  for (std::size_t q = 0; q < a.size(); ++q)
    if ((a[q] - a[0]).length() > far) far = (a[q] - a[0]).length(), j = q;
  gp_Trsf t;
  if (far < 1e-9) {
    t.SetTranslation(occ::V(b[0] - a[0]));
  } else {
    const Vec3 x = (a[j] - a[0]) / far;
    for (std::size_t q = 0; q < a.size(); ++q)
      if (double d = (a[q] - a[0]).cross(x).length(); d > off) off = d, k = q;
    const Vec3 y = b[j] - b[0];
    if (std::abs(y.length() - far) > 1e-5 * (1 + far)) return {};
    if (off < 1e-7 * far) {
      // On one line: the shortest turn.
      gp_Trsf turn, there, back;
      turn.SetRotation(gp_Quaternion(occ::V(x), occ::V(y)));
      back.SetTranslation(occ::V(a[0] * -1.0)), there.SetTranslation(occ::V(b[0]));
      t = there * turn * back;
    } else {
      const Vec3 n = x.cross(a[k] - a[0]), m = y.cross(b[k] - b[0]);
      if (m.length() < 1e-9 * far) return {};
      gp_Trsf from, to;
      from.SetTransformation(gp_Ax3(occ::P(a[0]), occ::D(n), occ::D(x)));
      to.SetTransformation(gp_Ax3(occ::P(b[0]), occ::D(m), occ::D(y)));
      t = to.Inverted() * from;
    }
  }
  for (std::size_t q = 0; q < a.size(); ++q)
    if ((occ::toVec(occ::P(a[q]).Transformed(t)) - b[q]).length() > 1e-4 * (1 + far)) return {};
  return t;
}

void save(Document& doc, const std::string& name, const std::vector<ObjectId>& ids) {
  std::ostringstream s;
  for (auto id : ids.empty() ? doc.objectIds() : ids)
    if (auto o = doc.get(id)) {
      const auto p = marks(*o);
      if (!p.empty()) s << id << ' ' << p.size() << put(p) << '\n';
    }
  doc.setNote(kKey + name, s.str());
}

Restored restore(Document& doc, const std::string& name) {
  const auto it = doc.state().notes.find(kKey + name);
  if (it == doc.state().notes.end()) throw GeometryError("there is no position called " + name);
  Restored r;
  std::istringstream s(it->second);
  std::vector<std::pair<ObjectId, gp_Trsf>> todo;
  ObjectId id;
  std::size_t n;
  while (s >> id >> n) {
    if (n > 1000) break;
    std::vector<Vec3> want(n);
    for (auto& q : want) s >> q.x >> q.y >> q.z;
    if (!s) break;
    const auto o = doc.get(id);
    if (!o) {
      ++r.gone;
      continue;
    }
    const auto now = marks(*o);
    const auto t = between(now, want);
    if (!t) ++r.changed;
    else if (std::any_of(now.begin(), now.end(), [&, k = std::size_t(0)](const Vec3& p) mutable { return (p - want[k++]).length() > 1e-6; })) todo.push_back({id, *t});
  }
  CommandContext c(doc, Plane{}, {}, {});
  for (auto& [i, t] : todo) xf::place(c, i, xf::Map::of(t)), ++r.moved;
  return r;
}

bool forget(Document& doc, const std::string& name) {
  if (!doc.state().notes.count(kKey + name)) return false;
  doc.removeNote(kKey + name);
  return true;
}

std::vector<std::string> names(const Document& doc) {
  std::vector<std::string> out;
  for (auto& [k, v] : doc.state().notes)
    if (k.rfind(kKey, 0) == 0 && k.find("snap:") == std::string::npos) out.push_back(k.substr(kKey.size()));
  return out;
}

}  // namespace ak::positions

namespace ak {

using namespace cmdutil;
using Opt = OptionSpec;

namespace {
std::string listed(const std::vector<std::string>& v) {
  std::string s;
  for (auto& n : v) s += (s.empty() ? "" : ", ") + n;
  return s;
}
}  // namespace

void registerPositionCommands(CommandRegistry& r) {
  using Next = std::optional<InputSpec>;
  auto flow = [&](CommandDef d, std::function<Next(const Answers&)> next) {
    d.next = std::move(next);
    add(r, d);
  };
  const std::vector<std::string> acts{"Save", "Restore", "Delete", "List"};
  flow({"NamedPosition", {}, "Remember where objects are under a name, and put them back there", "Transform", Persona::All, {choice("What to do", acts, "Save"), text("Name"), objs("Objects to remember")},
        [](CommandContext& c) {
          const Answers a = c.a();
          const std::string what = a.text("what"), name = a.has("name") ? a.text("name") : "";
          if (what == "List") {
            const auto n = positions::names(c.doc());
            c.resultMessage = n.empty() ? "No positions are kept" : "Positions: " + listed(n);
          } else if (what == "Save") {
            std::vector<ObjectId> ids;
            for (auto id : a.objects("objects")) ids.push_back(refObject(id));
            positions::save(c.doc(), name, ids);
            c.resultMessage = "Kept the place of " + std::to_string(ids.size()) + (ids.size() == 1 ? " object as " : " objects as ") + name;
          } else if (what == "Delete") {
            if (!positions::forget(c.doc(), name)) throw GeometryError("there is no position called " + name);
          } else {
            const auto n = positions::restore(c.doc(), name);
            c.resultMessage = std::to_string(n.moved) + (n.moved == 1 ? " object moved" : " objects moved") + (n.changed ? ", " + std::to_string(n.changed) + " left alone because the shape has changed" : "") + (n.gone ? ", " + std::to_string(n.gone) + " no longer there" : "");
          }
        }},
       [acts](const Answers& a) -> Next {
         if (!a.has("what")) return xf::keyed(choice("Named position", acts, "Save"), "what");
         const std::string w = a.text("what");
         if (w == "List") return std::nullopt;
         if (!a.has("name")) return xf::keyed(text("Name"), "name");
         if (w == "Save" && !a.has("objects")) return xf::keyed(objs("Objects to remember"), "objects");
         return std::nullopt;
       });
  // A snapshot: places, what is hidden or locked, the layers, colours and materials, together.
  add(r, {"Snapshots", {}, "Remember places, hidden objects, layers, colours and materials together under a name, and bring them back", "General", Persona::All,
          {choice("What to do", acts, "Save"), text("Name", "Snapshot 1")}, [](CommandContext& c) {
            const std::string what = c.text(0), name = c.text(1), key = "snapshot:" + name;
            auto& d = c.doc();
            if (what == "List") {
              std::vector<std::string> n;
              for (auto& [k, v] : d.state().notes)
                if (k.rfind("snapshot:", 0) == 0) n.push_back(k.substr(9));
              c.resultMessage = n.empty() ? "There are no snapshots" : "Snapshots: " + listed(n);
              return;
            }
            const std::string hidden = "snap:" + name;
            if (what == "Save") {
              positions::save(d, hidden, {});
              layers::saveState(d, "Snapshot " + name);
              std::ostringstream s;
              for (auto& [id, o] : d.state().objects) s << id << '\t' << int(o->hidden) << '\t' << int(o->locked) << '\t' << o->layer << '\t' << (o->color ? o->color->toHex() : "-") << '\t' << (o->material.empty() ? "-" : o->material) << '\n';
              d.setNote(key, s.str());
              c.resultMessage = "Kept the snapshot " + name;
              return;
            }
            const auto it = d.state().notes.find(key);
            if (it == d.state().notes.end()) throw GeometryError("there is no snapshot called " + name);
            const std::string kept = it->second;
            if (what == "Delete") {
              d.removeNote(key), positions::forget(d, hidden);
              d.editState("Delete snapshot", [&](Document::State& st) { std::erase_if(st.layerStates, [&](auto& l) { return l.name == "Snapshot " + name; }); });
              return;
            }
            const auto moved = positions::restore(d, hidden);
            std::istringstream s(kept);
            for (std::string l; std::getline(s, l);) {
              std::vector<std::string> f;
              std::istringstream q(l);
              for (std::string t; std::getline(q, t, '\t');) f.push_back(t);
              if (f.size() != 6) continue;
              const auto o = d.get(ObjectId(std::strtoull(f[0].c_str(), nullptr, 10)));
              if (!o) continue;
              Object n = *o;
              n.hidden = std::uint8_t(std::atoi(f[1].c_str())), n.locked = std::uint8_t(std::atoi(f[2].c_str()));
              if (const LayerId lay = LayerId(std::strtoul(f[3].c_str(), nullptr, 10)); d.layer(lay)) n.layer = lay;
              if (f[4] == "-") n.color.reset();
              else n.color = Color::fromHex(f[4]);
              n.material = f[5] == "-" ? "" : f[5];
              if (n.hidden != o->hidden || n.locked != o->locked || n.layer != o->layer || n.color != o->color || n.material != o->material) d.replace(o->id, n);
            }
            layers::restoreState(d, "Snapshot " + name);
            c.resultMessage = "Back to " + name + (moved.changed ? "; " + std::to_string(moved.changed) + " objects have another shape now and stayed where they are" : "");
          }});

  // ---- guides: endless lines to snap to, kept in the file (note "guides": a point and a direction each)
  add(r, {"AddGuide", {}, "Endless guide lines that the cursor snaps to", "General", Persona::All, {pt("Point on the guide"), pt("Another point on the guide")}, [](CommandContext& c) {
            const Vec3 a = c.point(0), d = c.point(1) - a;
            if (d.length() < 1e-9) throw GeometryError("give two different points");
            const Vec3 u = d.normalized();
            std::ostringstream s;
            s.precision(17);
            const auto it = c.doc().state().notes.find("guides");
            if (it != c.doc().state().notes.end()) s << it->second;
            s << a.x << ' ' << a.y << ' ' << a.z << ' ' << u.x << ' ' << u.y << ' ' << u.z << '\n';
            c.doc().setNote("guides", s.str());
          }});
  flow({"RemoveGuide", {}, "Take away guide lines", "General", Persona::All, {pt("Point near the guide")}, [](CommandContext& c) {
          const auto it = c.doc().state().notes.find("guides");
          if (it == c.doc().state().notes.end()) throw GeometryError("there are no guides");
          if (c.a().opt("Which") == "All") return c.doc().removeNote("guides");
          const Vec3 p = c.a().point("near");
          std::istringstream s(it->second);
          std::vector<std::string> lines;
          std::size_t best = 0;
          double least = 1e300;
          for (std::string l; std::getline(s, l);) {
            std::istringstream q(l);
            Vec3 a, d;
            if (!(q >> a.x >> a.y >> a.z >> d.x >> d.y >> d.z)) continue;
            if (double k = (p - a).cross(d).length(); k < least) least = k, best = lines.size();
            lines.push_back(l);
          }
          std::string kept;
          for (std::size_t i = 0; i < lines.size(); ++i)
            if (i != best) kept += lines[i] + "\n";
          kept.empty() ? c.doc().removeNote("guides") : c.doc().setNote("guides", kept);
        }},
       [](const Answers& a) -> Next {
         if (a.opt("Which") == "All" || a.has("near")) return std::nullopt;
         InputSpec s = xf::keyed(pt("Point near the guide"), "near");
         s.options = {Opt::list("Which", {"One", "All"}, "One")};
         return s;
       });
  add(r, {"Select", {}, "Pick objects and leave them selected, for scripts", "Select", Persona::All, {objs("Objects to select")}, [](CommandContext& c) {
            c.doc().selectOnly(c.objects(0));
          }});
  add(r, {"EarthAnchorPoint", {}, "Where on Earth a point of the model is", "Files", Persona::All,
          {pt("Point of the model", "0,0,0"), num("Latitude in degrees, north is more than 0", "0"), num("Longitude in degrees, east is more than 0", "0"), num("Height above sea level in metres", "0"), num("Degrees from the model's Y to north, clockwise", "0")}, [](CommandContext& c) {
            const Vec3 p = c.point(0);
            const double la = c.number(1), lo = c.number(2);
            if (std::abs(la) > 90 || std::abs(lo) > 180) throw GeometryError("latitude goes from -90 to 90, longitude from -180 to 180");
            std::ostringstream s;
            s.precision(12);
            s << p.x << ' ' << p.y << ' ' << p.z << ' ' << la << ' ' << lo << ' ' << c.number(3) << ' ' << c.number(4);
            c.doc().setNote("earth", s.str());
            c.resultMessage = "The point " + fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z) + " is at " + fmt(std::abs(la), 6) + (la < 0 ? " south, " : " north, ") + fmt(std::abs(lo), 6) + (lo < 0 ? " west" : " east");
          }});
}

}  // namespace ak
