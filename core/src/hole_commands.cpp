// Hole commands: RoundHole, MakeHole, PlaceHole, RevolvedHole, MoveHole, CopyHole,
// RotateHole, MirrorHole, ArrayHole, ArrayHolePolar and UntrimHoles. The geometry is in
// holes.cpp.
#include <akriti/commands.hpp>
#include <akriti/modelling.hpp>

#include "command_helpers.hpp"

#include <BRepTools.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <BRepGProp.hxx>
#include <BRepLib_FindSurface.hxx>
#include <Geom_Plane.hxx>

#include <cmath>

namespace ak {

using namespace cmdutil;

namespace {

NamedShape fresh(const TopoDS_Shape& s, const char* tag) { return {s, nameFresh(s, nextTag(tag))}; }

TopoDS_Shape moved(const TopoDS_Shape& s, const gp_Trsf& t) { return BRepBuilderAPI_Transform(s, t, true).Shape(); }

InputSpec onSurface(const std::string& prompt, int objectInput) {
  InputSpec s = pt(prompt);
  s.onObject = objectInput;
  return s;
}

InputSpec rimEdge() {
  InputSpec s = obj1("Edge round the rim of the hole", isCurve);
  s.acceptEdges = true;
  return s;
}

// The object and its hole from a picked rim edge.
struct Picked {
  ObjectId id;
  mdl::HoleParts parts;
};
Picked pickHole(CommandContext& c, int input) {
  ObjectId ref = c.object(input);
  if (!isEdgeRef(ref)) throw GeometryError("click an edge round the rim of the hole (or type #object.eN)");
  Picked p;
  p.id = refObject(ref);
  p.parts = mdl::takeHole(c.doc().get(p.id)->shape, shapeOfRef(c.doc(), ref));
  return p;
}

double volumeOf(const TopoDS_Shape& s) {
  GProp_GProps g;
  BRepGProp::VolumeProperties(s, g);
  return std::abs(g.Mass());
}

// Cut a moved hole, refusing when it lands off the object (nothing would be cut).
// Whether a cut took anything away: less volume, or for a surface less of it.
bool cutSomething(const TopoDS_Shape& before, const TopoDS_Shape& after) {
  auto differ = [](double a, double b) { return std::abs(a - b) > std::max(std::abs(a), 1.0) * 1e-9; };
  GProp_GProps a, b;
  BRepGProp::SurfaceProperties(before, a);
  BRepGProp::SurfaceProperties(after, b);
  return differ(a.Mass(), b.Mass()) || differ(volumeOf(before), volumeOf(after));
}

TopoDS_Shape cutOrRefuse(const TopoDS_Shape& body, const TopoDS_Shape& hole) {
  TopoDS_Shape r = mdl::cutHole(body, hole);
  if (!cutSomething(body, r)) throw GeometryError("the hole would land off the object; nothing was changed");
  return r;
}

void finish(CommandContext& c, ObjectId id, const TopoDS_Shape& s, const char* tag) {
  replaceGeometry(c, id, fresh(s, tag));
  c.created.push_back(id);
}

Vec3 centreOf(const TopoDS_Shape& s) {
  Bnd_Box b;
  BRepBndLib::Add(s, b);
  double x0, y0, z0, x1, y1, z1;
  b.Get(x0, y0, z0, x1, y1, z1);
  return {(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2};
}

// The hole's axis, pointed so that positive angles turn anticlockwise seen from the
// construction plane (as Rotate does).
Vec3 turnAxis(CommandContext& c, const Vec3& holeDir) {
  return holeDir.dot(c.cplane().normal()) < 0 ? holeDir * -1.0 : holeDir;
}

}  // namespace

void registerHoleCommands(CommandRegistry& r) {
  // What a hole command would leave is shown while it asks.
  auto shown = [&r](CommandDef d, std::function<std::pair<ObjectId, TopoDS_Shape>(CommandContext&)> make) {
    d.run = [make](CommandContext& c) {
      auto [id, s] = make(c);
      finish(c, id, s, "hole");
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c).second); };
    add(r, std::move(d));
  };
  {
    InputSpec radius = num("Radius", "5");
    radius.options = {OptionSpec::toggle("Diameter", false, false), OptionSpec::number("DrillPointAngle", "180"),
                      OptionSpec::list("Direction", {"Normal", "CPlane", "Points"}, "Normal")};
    InputSpec more = pts("More centres for the same hole (Enter: done)", 0);
    CommandDef d{"RoundHole", {}, "Drill round holes into a surface, polysurface or solid (Diameter, DrillPointAngle, Direction=Normal, CPlane or two Points)", "Solid tools",
                 Persona::Model, {obj1("Object to drill", hasFaces), onSurface("Centre of the hole, on the surface", 0), radius,
                                  num("Depth (0 goes right through)", "0"), more}, {}};
    // The two points of Direction=Points are asked for last, so the answers before them keep their places.
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (std::size_t i = 0; i < in.size(); ++i)
        if (const std::string key = std::to_string(i); !a.has(key)) {
          InputSpec s = in[i];
          s.key = key;
          return s;
        }
      if (a.opt("Direction") == "Points") {
        for (const auto& [prompt, key] : {std::pair{"Start of the drilling direction", "from"}, std::pair{"End of the drilling direction", "to"}})
          if (!a.has(key)) {
            InputSpec s = pt(prompt);
            s.key = key, s.options = in[2].options;
            return s;
          }
      }
      return std::nullopt;
    };
    shown(std::move(d), [](CommandContext& c) {
      const ObjectId id = c.object(0);
      const double size = c.number(2), r = c.a().on("Diameter") ? size / 2 : size;
      const double angle = c.a().num("DrillPointAngle", 180);
      std::vector<Vec3> at{c.point(1)};
      if (c.has(4))
        for (auto& p : c.points(4)) at.push_back(p);
      TopoDS_Shape s = c.doc().get(id)->shape;
      for (auto& p : at) {
        const TopoDS_Shape before = s;
        Vec3 down = -c.cplane().normal();
        if (c.a().opt("Direction") == "Points") {
          down = c.a().point("to") - c.a().point("from");
          if (down.length() < 1e-9) throw GeometryError("the direction needs two different points");
          down = down.normalized();
        }
        s = mdl::drillCylinder(s, p, r, c.number(3), nullptr, nullptr, angle, c.a().opt("Direction") != "Normal" && !c.a().opt("Direction").empty() ? &down : nullptr);
        if (!cutSomething(before, s) && at.size() == 1) throw GeometryError("the hole would land off the object; nothing was changed");
      }
      return std::pair{id, s};
    });
  }
  {
    InputSpec depth = num("Depth (0 goes right through)", "0");
    depth.options = {OptionSpec::toggle("BothSides", false, false), OptionSpec::toggle("DeleteInput", false, false),
                     OptionSpec::list("Direction", {"Curve", "CPlane", "Points"}, "Curve")};
    CommandDef d{"MakeHole", {}, "Cut flat closed curves into a surface, polysurface or solid as holes (BothSides, DeleteInput, "
                 "Direction=Curve, CPlane or two Points)",
                 "Solid tools", Persona::Model,
                 {objs("Closed curves for the holes", isClosedCurveObj), obj1("Object to cut", hasFaces), depth}, {}};
    auto make = [](CommandContext& c) {
      const ObjectId target = c.object(1);
      auto body = c.doc().get(target)->shape;
      std::vector<TopoDS_Shape> curves;
      for (auto id : c.objects(0)) curves.push_back(shapeOfRef(c.doc(), id));
      // Square to the curves' plane, towards the object.
      GProp_GProps g;
      BRepGProp::LinearProperties(curves[0], g);
      const Vec3 cc = occ::toVec(g.CentreOfMass());
      Vec3 n = c.cplane().normal();
      BRepLib_FindSurface fs(curves[0], 1e-4, true);
      if (fs.Found() && c.a().opt("Direction") != "CPlane")   // CPlane: straight along it, however the curve leans
        if (auto pl = Handle(Geom_Plane)::DownCast(fs.Surface())) n = occ::toVec(pl->Axis().Direction());
      if ((centreOf(body) - cc).dot(n) < 0) n = n * -1.0;
      if (c.a().opt("Direction") == "Points") {   // the way the two points go, as given
        n = c.a().point("to") - c.a().point("from");
        if (n.length() < 1e-9) throw GeometryError("the direction needs two different points");
        n = n.normalized();
      }
      const double depth = c.number(2);
      const bool both = c.a().on("BothSides") && depth > 0;
      // The depth is counted from the curve: one that stops short of the object makes no hole.
      for (auto& curve : curves) {
        const TopoDS_Shape before = body;
        body = mdl::cutHoleFromCurves(body, {curve}, n, depth, depth <= 0);
        if (both) body = mdl::cutHoleFromCurves(body, {curve}, n * -1.0, depth, false);
        if (!cutSomething(before, body))
          throw GeometryError("a hole that deep does not reach the object from its curve; nothing was changed");
      }
      return std::pair{target, body};
    };
    d.run = [make](CommandContext& c) {
      auto [id, s] = make(c);
      finish(c, id, s, "hole");
      if (c.a().on("DeleteInput"))
        for (auto curve : c.objects(0))
          if (!isSubRef(curve) && c.doc().get(curve)) c.doc().remove(curve);
    };
    d.preview = [make](CommandContext& c, CommandPreview& out) { out.shapes.push_back(make(c).second); };
    // The two points of Direction=Points are asked for last, so the answers before them keep their places.
    d.next = [in = d.inputs](const Answers& a) -> std::optional<InputSpec> {
      for (std::size_t i = 0; i < in.size(); ++i)
        if (const std::string key = std::to_string(i); !a.has(key)) {
          InputSpec s = in[i];
          s.key = key;
          return s;
        }
      if (a.opt("Direction") == "Points") {
        for (const auto& [prompt, key] : {std::pair{"Start of the direction", "from"}, std::pair{"End of the direction", "to"}})
          if (!a.has(key)) {
            InputSpec s = pt(prompt);
            s.key = key, s.options = in.back().options;
            return s;
          }
      }
      return std::nullopt;
    };
    add(r, std::move(d));
  }
  InputSpec turned = num("Turn (degrees)", "0");
  turned.options = {OptionSpec::toggle("Flip", false, false)};
  add(r, {"PlaceHole", {}, "Place a closed curve on a surface as a hole, by its base point (Flip mirrors it)", "Solid tools",
          Persona::Model,
          {obj1("Closed curve for the hole", isClosedCurveObj), pt("Base point on the curve"),
           obj1("Object to cut", hasFaces), onSurface("Where the base point goes, on the surface", 2),
           num("Depth (0 goes right through)", "0"), turned},
          [](CommandContext& c) {
            ObjectId target = c.object(2);
            TopoDS_Shape curve = shapeOfRef(c.doc(), c.object(0));
            if (c.a().on("Flip")) {   // mirrored about the line through the base point along the construction plane x axis
              gp_Trsf mirror;
              mirror.SetMirror(gp_Ax2(occ::P(c.point(1)), occ::D(c.cplane().yAxis)));
              curve = BRepBuilderAPI_Transform(curve, mirror, true).Shape();
            }
            auto s = mdl::placeHole(c.doc().get(target)->shape, curve, c.point(1), c.point(3),
                                    c.number(4), c.number(5) * kPi / 180, c.cplane().normal());
            finish(c, target, s, "hole");
          }});
  add(r, {"RevolvedHole", {}, "Revolve a profile round its axis and sink it into a surface as a hole", "Solid tools",
          Persona::Model,
          {obj1("Profile curve (half the hole's section)", isCurve), pt("Axis start (it goes on the surface)"),
           pt("Axis end (into the object)"), obj1("Object to cut", hasFaces), onSurface("Where the hole goes, on the surface", 3)},
          [](CommandContext& c) {
            ObjectId target = c.object(3);
            auto s = mdl::revolvedHole(c.doc().get(target)->shape, shapeOfRef(c.doc(), c.object(0)), c.point(1),
                                       c.point(2), c.point(4));
            finish(c, target, s, "hole");
          }});
  add(r, {"MoveHole", {}, "Move a hole: it closes where it was and opens where you put it", "Solid tools",
          Persona::Model, {rimEdge(), pt("Point to move from"), onSurface("Point to move to", 0)},
          [](CommandContext& c) {
            auto p = pickHole(c, 0);
            gp_Trsf t;
            t.SetTranslation(occ::V(c.point(2) - c.point(1)));
            finish(c, p.id, cutOrRefuse(p.parts.filled, moved(p.parts.hole, t)), "hole");
          }});
  add(r, {"CopyHole", {}, "Copy a hole to other places", "Solid tools", Persona::Model,
          {rimEdge(), pt("Point to copy from"), pts("Points to copy to", 1)},
          [](CommandContext& c) {
            auto p = pickHole(c, 0);
            TopoDS_Shape s = c.doc().get(p.id)->shape;
            for (auto& to : c.points(2)) {
              gp_Trsf t;
              t.SetTranslation(occ::V(to - c.point(1)));
              s = mdl::cutHole(s, moved(p.parts.hole, t));
            }
            finish(c, p.id, s, "hole");
          }});
  add(r, {"RotateHole", {}, "Turn a hole round a centre point, about its own direction", "Solid tools", Persona::Model,
          {rimEdge(), pt("Centre of rotation"), num("Angle (degrees)", "90")},
          [](CommandContext& c) {
            auto p = pickHole(c, 0);
            gp_Trsf t;
            t.SetRotation(gp_Ax1(occ::P(c.point(1)), occ::D(turnAxis(c, p.parts.direction))), c.number(2) * kPi / 180);
            finish(c, p.id, cutOrRefuse(p.parts.filled, moved(p.parts.hole, t)), "hole");
          }});
  add(r, {"MirrorHole", {}, "Add a mirror image of a hole across a line", "Solid tools", Persona::Model,
          {rimEdge(), pt("Start of the mirror line"), pt("End of the mirror line")},
          [](CommandContext& c) {
            auto p = pickHole(c, 0);
            Vec3 a = c.point(1), b = c.point(2);
            Vec3 along = b - a;
            if (along.length() < 1e-9) throw GeometryError("the mirror line needs two different points");
            // The mirror plane holds the line and the hole's direction.
            Vec3 n = along.cross(p.parts.direction);
            if (n.length() < 1e-9) throw GeometryError("the mirror line runs along the hole");
            gp_Trsf t;
            t.SetMirror(gp_Ax2(occ::P(a), occ::D(n.normalized())));
            finish(c, p.id, cutOrRefuse(c.doc().get(p.id)->shape, moved(p.parts.hole, t)), "hole");
          }});
  InputSpec grid = rimEdge();
  grid.options = {OptionSpec::number("Angle", "0", false),     // turns the rows and columns about the hole's axis
                  OptionSpec::number("GridAngle", "90", false)};   // between the two directions: 90 is square
  add(r, {"ArrayHole", {}, "Copy a hole in rows and columns (Angle turns them, GridAngle slants them)", "Solid tools", Persona::Model,
          {grid, num("Number in the first direction", "3"), num("Number in the second direction", "1"),
           num("Spacing in the first direction", "20"), num("Spacing in the second direction", "20")},
          [](CommandContext& c) {
            auto p = pickHole(c, 0);
            int na = std::max(1, c.integer(1)), nb = std::max(1, c.integer(2));
            if (na * nb > 2500) throw GeometryError("that is too many holes (more than 2500)");
            // The construction plane's X and Y, laid into the face the hole is in.
            Vec3 d = p.parts.direction;
            Vec3 xa = c.cplane().xAxis - d * c.cplane().xAxis.dot(d);
            if (xa.length() < 1e-6) xa = c.cplane().yAxis - d * c.cplane().yAxis.dot(d);
            xa = xa.normalized();
            Vec3 ya = d.cross(xa).normalized();
            if (ya.dot(c.cplane().yAxis) < 0) ya = ya * -1.0;
            if (const double turn = c.a().num("Angle", 0) * kPi / 180; turn != 0) {
              const Vec3 x = xa;
              xa = x * std::cos(turn) + ya * std::sin(turn);
              ya = ya * std::cos(turn) - x * std::sin(turn);
            }
            if (const double slant = c.a().num("GridAngle", 90) * kPi / 180; std::abs(slant - kPi / 2) > 1e-9) {
              if (std::abs(std::sin(slant)) < 0.02) throw GeometryError("the two directions of the grid are too nearly the same");
              ya = xa * std::cos(slant) + ya * std::sin(slant);
            }
            TopoDS_Shape s = c.doc().get(p.id)->shape;
            int off = 0;
            for (int i = 0; i < na; ++i)
              for (int j = 0; j < nb; ++j) {
                if (i == 0 && j == 0) continue;
                gp_Trsf t;
                t.SetTranslation(occ::V(xa * (i * c.number(3)) + ya * (j * c.number(4))));
                const TopoDS_Shape before = s;
                s = mdl::cutHole(s, moved(p.parts.hole, t));
                off += !cutSomething(before, s);
              }
            if (off) c.print(std::to_string(off) + (off == 1 ? " hole falls" : " holes fall") + " off the part and cut nothing");
            finish(c, p.id, s, "hole");
          }});
  add(r, {"ArrayHolePolar", {}, "Copy a hole round a centre point", "Solid tools", Persona::Model,
          {rimEdge(), pt("Centre"), num("Number of holes", "6"), num("Angle to fill (degrees)", "360")},
          [](CommandContext& c) {
            auto p = pickHole(c, 0);
            int n = std::max(2, c.integer(2));
            if (n > 2500) throw GeometryError("that is too many holes (more than 2500)");
            double fill = c.number(3);
            double step = (std::abs(std::abs(fill) - 360) < 1e-9 ? fill / n : fill / (n - 1)) * kPi / 180;
            TopoDS_Shape s = c.doc().get(p.id)->shape;
            int off = 0;
            for (int i = 1; i < n; ++i) {
              gp_Trsf t;
              t.SetRotation(gp_Ax1(occ::P(c.point(1)), occ::D(turnAxis(c, p.parts.direction))), step * i);
              const TopoDS_Shape before = s;
              s = mdl::cutHole(s, moved(p.parts.hole, t));
              off += !cutSomething(before, s);
            }
            if (off) c.print(std::to_string(off) + (off == 1 ? " hole falls" : " holes fall") + " off the part and cut nothing");
            finish(c, p.id, s, "hole");
          }});
  InputSpec holed = objs("Surfaces or open polysurfaces (or a hole's edge, for that hole only)", [](const Object& o) {
    // a picked edge is looked at as a curve of no object
    return o.kind() == GeomKind::Surface || o.kind() == GeomKind::PolySurface || (o.id == kNoObject && o.kind() == GeomKind::Curve);
  });
  holed.acceptEdges = true;
  holed.options = {OptionSpec::toggle("KeepTrimObjects", false, false), OptionSpec::number("MaximumEdgeLength", "0", false)};
  add(r, {"UntrimHoles", {}, "Remove the holes from surfaces (their inner trim boundaries); KeepTrimObjects, MaximumEdgeLength (0: any)", "Surfaces", Persona::Model,
          {holed},
          [](CommandContext& c) {
            const bool keep = c.a().opt("KeepTrimObjects") == "Yes";
            std::map<ObjectId, std::vector<TopoDS_Shape>> picked;   // hole edges, per object
            std::set<ObjectId> whole;
            for (auto id : c.objects(0))
              if (isSubRef(id)) picked[refObject(id)].push_back(shapeOfRef(c.doc(), id));
              else whole.insert(id), picked[id];
            // With a longest length, a whole surface means "every hole that small": picked one by one.
            if (const double most = c.a().num("MaximumEdgeLength", 0); most > 0) {
              int small = 0;
              for (auto id : whole) {
                for (TopExp_Explorer f(c.doc().get(id)->shape, TopAbs_FACE); f.More(); f.Next()) {
                  const TopoDS_Face face = TopoDS::Face(f.Current());
                  const TopoDS_Wire outer = BRepTools::OuterWire(face);
                  for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next())
                    if (!w.Current().IsSame(outer) && geom::length(w.Current()) <= most)
                      if (TopExp_Explorer k(w.Current(), TopAbs_EDGE); k.More()) picked[id].push_back(k.Current()), ++small;
                }
                if (picked[id].empty()) picked.erase(id);
              }
              whole.clear();
              if (picked.empty() && !small) throw GeometryError("no hole is that small; nothing was changed");
            }
            for (auto& [id, edges] : picked) {
              const TopoDS_Shape s = c.doc().get(id)->shape;
              std::vector<TopoDS_Shape> loops;
              if (!whole.count(id)) {
                // Only the holes whose edges were picked; a surface's outer boundary is left alone.
                TopoDS_Shape now = s;
                for (auto& e : edges) {
                  bool outer = false, inner = false;
                  for (TopExp_Explorer f(now, TopAbs_FACE); f.More(); f.Next()) {
                    const TopoDS_Face face = TopoDS::Face(f.Current());
                    const TopoDS_Wire rim = BRepTools::OuterWire(face);
                    for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next())
                      for (TopExp_Explorer k(w.Current(), TopAbs_EDGE); k.More(); k.Next())
                        if (k.Current().IsSame(e)) (w.Current().IsSame(rim) ? outer : inner) = true;
                  }
                  if (outer && !inner) throw GeometryError("that edge is the outer boundary, not a hole");
                  if (!inner) continue;   // that hole went with an edge picked before
                  auto [next, loop] = srf::untrimLoop(now, e);
                  if (loop.IsNull()) continue;
                  now = next;
                  loops.push_back(loop);
                }
                finish(c, id, now, "untrim");
                if (keep)
                  for (auto& w : loops) c.addResult({w, {}});
                continue;
              }
              if (keep)
                for (TopExp_Explorer f(s, TopAbs_FACE); f.More(); f.Next()) {
                  const TopoDS_Face face = TopoDS::Face(f.Current());
                  const TopoDS_Wire outer = BRepTools::OuterWire(face);
                  for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next())
                    if (!w.Current().IsSame(outer)) loops.push_back(w.Current());
                }
              finish(c, id, mdl::untrimHoles(s), "untrim");
              for (auto& w : loops) c.addResult({w, {}});
            }
          }});
}

}  // namespace ak
