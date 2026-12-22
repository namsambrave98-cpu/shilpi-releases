// Commands for the modelling set: curves (Helix, Spiral, Catenary, conics, blends,
// Divide ...), transforms (Orient, Orient3Pt, Rotate3D, Scale2D, ScaleNU, Align,
// ArrayCrv) and solids (Ellipsoid, Pyramid, CreateSolid, BooleanSplit, MoveFace,
// BlendEdge ...). The geometry lives in modelling.cpp.
#include <akriti/commands.hpp>
#include <akriti/modelling.hpp>
#include <akriti/surfaces.hpp>

#include "command_helpers.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRep_Builder.hxx>
#include <map>
#include <TopoDS_Compound.hxx>

namespace ak {

using namespace cmdutil;

namespace {

NamedShape freshShape(const TopoDS_Shape& s, const char* tag) { return {s, nameFresh(s, nextTag(tag))}; }

bool isSurfaceLike(const Object& o) { return hasFaces(o); }

drafting::PointMap matrixMap(const Vec3& c, const double m[3][3]) {
  double mm[3][3];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) mm[i][j] = m[i][j];
  return [c, mm](const Vec3& p) {
    Vec3 d = p - c;
    return c + Vec3{mm[0][0] * d.x + mm[0][1] * d.y + mm[0][2] * d.z, mm[1][0] * d.x + mm[1][1] * d.y + mm[1][2] * d.z,
                    mm[2][0] * d.x + mm[2][1] * d.y + mm[2][2] * d.z};
  };
}

void scaleOnPlane(CommandContext& c, const std::vector<ObjectId>& ids, const Plane& pl, const Vec3& origin, double fx,
                  double fy, double fz) {
  double m[3][3];
  mdl::planeScaleMatrix(pl, fx, fy, fz, m);
  for (auto id : ids) {
    NamedShape ns = named(c.doc(), id);
    NamedShape res{mdl::affine(ns.shape, origin, m), ns.names};
    c.created.push_back(applyTransform(c, id, res, matrixMap(origin, m)));
  }
}

void transformAll(CommandContext& c, const std::vector<ObjectId>& ids, const gp_Trsf& t, const char* copyTag = nullptr) {
  for (auto id : ids) c.created.push_back(applyTransform(c, id, geom::transform(named(c.doc(), id), t), trsfMap(t), copyTag));
}

InputSpec curveIn(const std::string& prompt, bool repeat = false) {
  InputSpec s = objs(prompt, isCurve, 1, repeat);
  s.acceptEdges = true;
  return s;
}

}  // namespace

void registerModellingCommands(CommandRegistry& r) {
  // ---------------------------------------------------------------- curves
  add(r, {"Points", {}, "Place several point objects, one per click", "Curves", Persona::All, {pts("Location of point", 1)},
          [](CommandContext& c) {
            for (auto& p : c.points(0)) c.addResult(geom::point(p));
          }});
  add(r, {"Lines", {}, "Separate straight lines: each click pair after the first continues from the last end",
          "Curves", Persona::All, {pts("Next point", 2)},
          [](CommandContext& c) {
            auto p = c.points(0);
            for (std::size_t i = 1; i < p.size(); ++i) c.addResult(geom::line(p[i - 1], p[i]));
          }});
  add(r, {"Helix", {}, "Helix around an axis, by radius and number of turns", "Curves", Persona::All,
          {pt("Start of axis"), pt("End of axis"), num("Radius", "10"), num("Turns", "10"),
           choice("Twist", {"Right", "Left"}, "Right")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::helix(c.point(0), c.point(1), c.number(2), c.number(3), c.text(4) == "Left",
                                              c.cplane().xAxis),
                                   "helix"));
          }});
  add(r, {"Spiral", {}, "Spiral from one radius to another along an axis; a zero-length axis makes a flat spiral",
          "Curves", Persona::All,
          {pt("Start of axis"), pt("End of axis (same point for a flat spiral)"), num("First radius", "10"),
           num("Second radius", "20"), num("Turns", "5")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::spiral(c.point(0), c.point(1), c.number(2), c.number(3), c.number(4),
                                               c.cplane().normal(), c.cplane().xAxis),
                                   "spiral"));
          }});
  add(r, {"Catenary", {}, "Hanging chain between two points, by how far it sags", "Curves", Persona::All,
          {pt("Start of catenary"), pt("End of catenary"), num("Sag below the lower end", "10")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::catenary(c.point(0), c.point(1), c.number(2), c.cplane().normal()), "catenary"));
          }});
  add(r, {"Parabola", {}, "Parabola by vertex, focus and how far it runs out", "Curves", Persona::All,
          {pt("Vertex"), pt("Focus"), pt("End of parabola")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::parabola(c.point(0), c.point(1), c.point(2), c.cplane().normal()), "parabola"));
          }});
  add(r, {"Hyperbola", {}, "One branch of a hyperbola by centre, vertex and an end point", "Curves", Persona::All,
          {pt("Centre"), pt("Vertex"), pt("End of hyperbola")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::hyperbola(c.point(0), c.point(1), c.point(2), c.cplane().normal()), "hyperbola"));
          }});
  add(r, {"Conic", {}, "Conic from start to end, tangent to lines through an apex; rho 0.5 is a parabola", "Curves",
          Persona::All, {pt("Start of conic"), pt("Apex (where the end tangents meet)"), pt("End of conic"), num("Rho", "0.5")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::conic(c.point(0), c.point(1), c.point(2), c.number(3)), "conic"));
          }});
  add(r, {"ArcBlend", {}, "Two arcs that join the nearest ends of two curves, tangent to both", "Curves", Persona::All,
          {curveIn("First curve (near the end to join)"), curveIn("Second curve")},
          [](CommandContext& c) { c.addResult(freshShape(mdl::arcBlend(c.shapes(0)[0], c.shapes(1)[0]), "arcblend")); }});
  add(r, {"BlendCrv", {}, "Curve that joins the nearest ends of two curves smoothly", "Curves", Persona::All,
          {curveIn("First curve (near the end to join)"), curveIn("Second curve"),
           choice("Continuity", {"Curvature", "Tangency"}, "Curvature"), num("Bulge", "1")},
          [](CommandContext& c) {
            c.addResult(freshShape(
                mdl::blendCrv(c.shapes(0)[0], c.shapes(1)[0], c.text(2) == "Curvature", c.number(3)), "blendcrv"));
          }});
  add(r, {"CloseCrv", {}, "Close open curves with a straight segment, or by moving the end to the start", "Curves",
          Persona::All, {objs("Open curves to close", isCurve), choice("Method", {"Line", "MoveEnd"}, "Line")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              c.doc().replaceShape(id, mdl::closeCrv(o->shape, c.text(1) == "MoveEnd"), {});
              c.created.push_back(id);
            }
          }});
  add(r, {"Divide", {}, "Mark points that split curves into equal lengths, by number of segments or by length",
          "Curves", Persona::All,
          {objs("Curves to divide", isCurve), choice("Divide by", {"Number", "Length"}, "Number"),
           num("Number of segments or length", "10")},
          [](CommandContext& c) {
            for (auto& s : c.shapes(0)) {
              auto p = c.text(1) == "Length" ? mdl::divideLength(s, c.number(2)) : mdl::divideCount(s, c.integer(2));
              for (auto& q : p) c.addResult(geom::point(q));
            }
          }});
  add(r, {"FitCrv", {}, "Rebuild curves as one smooth curve of a set degree within a tolerance", "Curves", Persona::All,
          {objs("Curves to fit", isCurve), num("Degree", "3"), num("Tolerance", "0.01"),
           choice("Delete input", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            for (auto id : c.objects(0)) {
              int poles = 0;
              auto res = mdl::fitCrv(c.doc().get(id)->shape, c.integer(1), c.number(2), &poles);
              if (c.text(3) == "Yes") {
                c.doc().replaceShape(id, res, {});
                c.created.push_back(id);
              } else {
                c.addResult(freshShape(res, "fitcrv"));
              }
              c.print("Fitted with " + std::to_string(poles) + " control points");
            }
          }});
  add(r, {"OffsetCrvOnSrf", {}, "Offset a curve that lies on a surface, across the surface", "Curves", Persona::All,
          {curveIn("Curve on the surface"), objs("Surface", isSurfaceLike, 1, false), num("Distance (negative: other side)", "5")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::offsetCrvOnSrf(c.shapes(0)[0], c.shapes(1)[0], c.number(2)), "offsetonsrf"));
          }});
  add(r, {"Dir", {}, "Show which way curves run and which way surfaces face, and flip them", "Analyze", Persona::All,
          {objs("Curves or surfaces"), choice("Flip", {"Yes", "No"}, "No")},
          [](CommandContext& c) {
            bool flip = c.text(1) == "Yes";
            for (auto id : c.objects(0)) {
              auto o = c.doc().get(id);
              if (o->kind() == GeomKind::Curve) {
                TopoDS_Shape s = flip ? mdl::reverseCurve(o->shape) : o->shape;
                Vec3 a, b, ta, tb;
                mdl::curveEnds(s, a, b, ta, tb);
                if (flip) {
                  c.doc().replaceShape(id, s, {});
                  c.created.push_back(id);
                }
                c.print("#" + std::to_string(id) + " runs from " + fmt(a.x) + "," + fmt(a.y) + "," + fmt(a.z) + " to " +
                        fmt(b.x) + "," + fmt(b.y) + "," + fmt(b.z) + (flip ? " (flipped)" : ""));
              } else if (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface) {
                if (flip) {
                  c.doc().replaceShape(id, o->shape.Reversed(), o->names);
                  c.created.push_back(id);
                  c.print("#" + std::to_string(id) + ": surface normals flipped");
                } else {
                  c.print("#" + std::to_string(id) + ": use Flip Yes to turn its normals round");
                }
              } else if (o->kind() == GeomKind::Solid) {
                c.print("#" + std::to_string(id) + " is closed: its normals always point outwards");
              }
            }
          }});
  add(r, {"MatchCrvDir", {}, "Make curves run the same way as a reference curve", "Curves", Persona::All,
          {objs("Curves to change", isCurve), obj1("Reference curve", isCurve)},
          [](CommandContext& c) {
            auto ref = c.doc().get(c.object(1))->shape;
            int n = 0;
            for (auto id : c.objects(0)) {
              if (id == c.object(1)) continue;
              auto o = c.doc().get(id);
              if (!mdl::sameDirection(o->shape, ref)) {
                c.doc().replaceShape(id, mdl::reverseCurve(o->shape), {});
                c.created.push_back(id);
                ++n;
              }
            }
            c.print(std::to_string(n) + " curve" + (n == 1 ? "" : "s") + " reversed");
          }});

  // ---------------------------------------------------------------- transforms
  add(r, {"Rotate3D", {}, "Rotate objects about an axis given by two points", "Transform", Persona::All,
          {objs("Objects to rotate"), pt("Start of rotation axis"), pt("End of rotation axis"), num("Angle in degrees", "90"),
           choice("Copy", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            Vec3 a = c.point(1), b = c.point(2);
            if ((b - a).length() < 1e-12) throw GeometryError("the axis needs two different points");
            gp_Trsf t;
            t.SetRotation(gp_Ax1(occ::P(a), occ::D((b - a).normalized())), c.number(3) * kPi / 180.0);
            transformAll(c, c.objects(0), t, c.text(4) == "Yes" ? "rotate3d" : nullptr);
          }});
  add(r, {"Scale2D", {}, "Scale objects in the construction plane's x and y, not in its height", "Transform",
          Persona::All, {objs("Objects to scale"), pt("Origin point"), num("Scale factor", "2")},
          [](CommandContext& c) {
            double f = c.number(2);
            scaleOnPlane(c, c.objects(0), c.cplane(), c.point(1), f, f, 1);
          }});
  add(r, {"ScaleNU", {}, "Scale objects by different factors along the construction plane's x, y and z", "Transform",
          Persona::All,
          {objs("Objects to scale"), pt("Origin point"), num("X scale factor", "1"), num("Y scale factor", "1"),
           num("Z scale factor", "1")},
          [](CommandContext& c) {
            scaleOnPlane(c, c.objects(0), c.cplane(), c.point(1), c.number(2), c.number(3), c.number(4));
          }});
  add(r, {"Orient", {}, "Move and turn objects so a reference line lands on a target line", "Transform", Persona::All,
          {objs("Objects to orient"), pt("First reference point"), pt("Second reference point"), pt("First target point"),
           pt("Second target point"), choice("Scale", {"No", "Yes"}, "No"), choice("Copy", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            gp_Trsf t = mdl::orient2(c.point(1), c.point(2), c.point(3), c.point(4), c.text(5) == "Yes");
            transformAll(c, c.objects(0), t, c.text(6) == "Yes" ? "orient" : nullptr);
          }});
  add(r, {"Orient3Pt", {}, "Move and turn objects from three reference points to three target points", "Transform",
          Persona::All,
          {objs("Objects to orient"), pt("First reference point"), pt("Second reference point"), pt("Third reference point"),
           pt("First target point"), pt("Second target point"), pt("Third target point"),
           choice("Copy", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            gp_Trsf t = mdl::orient3(c.point(1), c.point(2), c.point(3), c.point(4), c.point(5), c.point(6));
            transformAll(c, c.objects(0), t, c.text(7) == "Yes" ? "orient3" : nullptr);
          }});
  add(r, {"Align", {}, "Line objects up on one side or centre, in the construction plane", "Transform", Persona::All,
          {objs("Objects to align", notEmpty, 2),
           choice("Align", {"Left", "HCenter", "Right", "Top", "VCenter", "Bottom", "Center"}, "Left")},
          [](CommandContext& c) {
            const Plane& cp = c.cplane();
            gp_Trsf toLocal;
            toLocal.SetTransformation(occ::Ax3(cp));
            auto ids = c.objects(0);
            std::vector<BBox> boxes;
            BBox all;
            for (auto id : ids) {
              BBox b = geom::boundingBox(c.doc().get(id)->shape.Moved(TopLoc_Location(toLocal)), true);
              boxes.push_back(b);
              all.add(b);
            }
            std::string m = c.text(1);
            for (std::size_t i = 0; i < ids.size(); ++i) {
              const BBox& b = boxes[i];
              double dx = 0, dy = 0;
              if (m == "Left") dx = all.min.x - b.min.x;
              else if (m == "Right") dx = all.max.x - b.max.x;
              else if (m == "HCenter") dx = all.center().x - b.center().x;
              else if (m == "Bottom") dy = all.min.y - b.min.y;
              else if (m == "Top") dy = all.max.y - b.max.y;
              else if (m == "VCenter") dy = all.center().y - b.center().y;
              else dx = all.center().x - b.center().x, dy = all.center().y - b.center().y;
              Vec3 d = cp.xAxis * dx + cp.yAxis * dy;
              if (d.length() < 1e-12) continue;
              c.created.push_back(applyTransform(c, ids[i], geom::move(named(c.doc(), ids[i]), d), trsfMap(translation(d))));
            }
          }});
  add(r, {"ArrayCrv", {}, "Copies spaced evenly along a curve, turning with it", "Transform", Persona::All,
          {objs("Objects to array"), curveIn("Path curve"), num("Number of items", "5"),
           choice("Orientation", {"Freeform", "Roadlike", "NoRotation"}, "Freeform")},
          [](CommandContext& c) {
            std::string m = c.text(3);
            auto mode = m == "Roadlike" ? mdl::FrameMode::Roadlike
                        : m == "NoRotation" ? mdl::FrameMode::NoRotation
                                            : mdl::FrameMode::Freeform;
            auto frames = mdl::curveFrames(c.shapes(1)[0], c.integer(2), mode, c.cplane().normal());
            for (auto id : c.objects(0))
              for (std::size_t i = 1; i < frames.size(); ++i)
                c.created.push_back(applyTransform(c, id, geom::transform(named(c.doc(), id), frames[i]),
                                                   trsfMap(frames[i]), "arraycrv"));
          }});
  add(r, {"Angle", {}, "Measure the angle between two lines given by points", "Analyze", Persona::All,
          {pt("Start of first line"), pt("End of first line"), pt("Start of second line"), pt("End of second line")},
          [](CommandContext& c) {
            Vec3 a = c.point(1) - c.point(0), b = c.point(3) - c.point(2);
            if (a.length() < 1e-12 || b.length() < 1e-12) throw GeometryError("each line needs two different points");
            double ang = std::atan2(a.cross(b).length(), a.dot(b)) * 180.0 / kPi;
            c.resultMessage = "Angle = " + fmt(ang, 4) + " degrees (" + fmt(180 - ang, 4) + " the other way)";
            c.print(c.resultMessage);
          },
          false});

  // ---------------------------------------------------------------- solids
  add(r, {"Ellipsoid", {}, "Ellipsoid by centre and three radii along the construction plane axes", "Solids",
          Persona::Model, {pt("Centre"), num("Radius along x", "20"), num("Radius along y", "10"), num("Radius along z", "5")},
          [](CommandContext& c) {
            c.addResult(freshShape(mdl::ellipsoid(planeAt(c.cplane(), c.point(0)), c.number(1), c.number(2), c.number(3)),
                                   "ellipsoid"));
          }});
  add(r, {"Pyramid", {}, "Pyramid on a regular polygon base", "Solids", Persona::Model,
          {pt("Centre of base"), num("Radius of base corners", "10"), num("Number of sides", "4"), num("Height", "15")},
          [](CommandContext& c) {
            c.addResult(freshShape(
                mdl::pyramid(planeAt(c.cplane(), c.point(0)), c.number(1), c.integer(2), c.number(3)), "pyramid"));
          }});
  add(r, {"CreateSolid", {}, "Make closed solids from surfaces that meet or cross and enclose a space", "Solids",
          Persona::Model, {objs("Surfaces and polysurfaces", isSurfaceLike), choice("Delete input", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> in;
            for (auto id : c.objects(0)) in.push_back(c.doc().get(id)->shape);
            auto solids = mdl::createSolid(in);
            for (auto& s : solids) c.addResult(freshShape(s, "createsolid"));
            if (c.text(1) == "Yes")
              for (auto id : c.objects(0)) c.doc().remove(id);
            c.print(std::to_string(solids.size()) + " solid" + (solids.size() == 1 ? "" : "s") + " made");
          }});
  add(r, {"Boolean2Objects", {}, "Boolean of two objects, choosing which result to keep", "Solids", Persona::Model,
          {obj1("First object", hasFaces), obj1("Second object", hasFaces),
           choice("Result", {"Union", "FirstMinusSecond", "SecondMinusFirst", "Intersection"}, "Union")},
          [](CommandContext& c) {
            NamedShape a = named(c.doc(), c.object(0)), b = named(c.doc(), c.object(1));
            std::string m = c.text(2);
            NamedShape res = m == "Union"              ? geom::booleanUnion({a, b})
                             : m == "FirstMinusSecond" ? geom::booleanDifference(a, {b})
                             : m == "SecondMinusFirst" ? geom::booleanDifference(b, {a})
                                                       : geom::booleanIntersection(a, b);
            c.addResult(res);
            c.doc().remove(c.object(0));
            c.doc().remove(c.object(1));
          }});
  add(r, {"BooleanSplit", {}, "Split solids into the parts inside and outside other objects", "Solids", Persona::Model,
          {objs("Solids to split", hasFaces), objs("Cutting objects", hasFaces), choice("Delete cutting objects", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> tools;
            for (auto id : c.objects(1)) tools.push_back(c.doc().get(id)->shape);
            for (auto id : c.objects(0)) {
              auto pieces = mdl::booleanSplit(c.doc().get(id)->shape, tools);
              std::vector<TopoDS_Shape> keep;
              for (auto& p : pieces) keep.push_back(p);
              auto src = c.doc().get(id);
              for (std::size_t i = 0; i < keep.size(); ++i) {
                Object o = *src;
                o.shape = keep[i];
                o.names = nameFresh(keep[i], nextTag("bsplit"));
                if (i == 0) {
                  c.doc().replace(id, o);
                  c.created.push_back(id);
                } else {
                  o.id = kNoObject;
                  c.created.push_back(c.doc().add(o));
                }
              }
            }
            if (c.text(2) == "Yes")
              for (auto id : c.objects(1)) c.doc().remove(id);
          }});
  add(r, {"CurveBoolean", {}, "Outline the regions of crossing flat curves that contain the picked points", "Curves",
          Persona::All,
          {objs("Curves", isCurve), pts("Point inside each region to keep", 1),
           choice("Combine regions", {"No", "Yes"}, "No"), choice("Delete input", {"No", "Yes"}, "No")},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> curves;
            for (auto id : c.objects(0)) curves.push_back(c.doc().get(id)->shape);
            auto out = mdl::curveBoolean(curves, c.points(1), c.text(2) == "Yes", c.cplane());
            for (auto& w : out) c.addResult(freshShape(w, "crvbool"));
            if (c.text(3) == "Yes")
              for (auto id : c.objects(0)) c.doc().remove(id);
          }});
  {
    InputSpec face = objs("Face to move", notEmpty, 1, false);
    face.acceptFaces = true;
    add(r, {"MoveFace", {}, "Move a face of a solid along its normal; the faces around it follow", "Solids",
            Persona::Model, {face, num("Distance (negative: inwards)", "5")},
            [](CommandContext& c) {
              ObjectId ref = c.object(0);
              if (!isFaceRef(ref)) throw GeometryError("pick a face (click it, or type #object.fN)");
              ObjectId id = refObject(ref);
              Object o = *c.doc().get(id);
              o.shape = mdl::moveFace(o.shape, shapeOfRef(c.doc(), ref), c.number(1));
              o.names = nameFresh(o.shape, nextTag("moveface"));
              c.doc().replace(id, o);
              c.created.push_back(id);
            }});
    InputSpec edges = objs("Edges to blend", notEmpty, 1, true);
    edges.acceptEdges = true;
    add(r, {"BlendEdge", {}, "Round edges with a curvature-continuous blend (smoother than FilletEdge)", "Solids",
            Persona::Model, {edges, num("Radius", "2")},
            [](CommandContext& c) {
              std::map<ObjectId, std::vector<TopoDS_Shape>> byObject;
              for (auto ref : c.objects(0)) {
                if (!isEdgeRef(ref)) throw GeometryError("pick edges (click them, or type #object.eN)");
                byObject[refObject(ref)].push_back(shapeOfRef(c.doc(), ref));
              }
              for (auto& [id, es] : byObject) {
                Object o = *c.doc().get(id);
                int smooth = 0, total = 0;
                o.shape = mdl::blendEdge(o.shape, es, c.number(1), &smooth, &total);
                o.names = nameFresh(o.shape, nextTag("blendedge"));
                c.doc().replace(id, o);
                c.created.push_back(id);
                if (smooth < total)
                  c.print(std::to_string(total - smooth) + " of " + std::to_string(total) +
                          " blends stayed round: they meet other blends or curved end faces");
              }
            }});
  }
}

}  // namespace ak
