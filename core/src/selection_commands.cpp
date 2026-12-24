// Selection commands (SelCrv, SelSrf, SelLayer, SelDup, SelBoundary ...). Like Rhino,
// each adds what it finds to the current selection and says how many it added.
#include <akriti/commands.hpp>

#include "command_helpers.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepTools.hxx>
#include <TopoDS_Wire.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom_Plane.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>

namespace ak {

using namespace cmdutil;

namespace {

using Pred = std::function<bool(const Document&, const Object&)>;

int edgeCount(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) ++n;
  return n;
}

bool allEdgesLines(const TopoDS_Shape& s) {
  bool any = false;
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    any = true;
    if (BRepAdaptor_Curve(TopoDS::Edge(e.Current())).GetType() != GeomAbs_Line) return false;
  }
  return any;
}

bool isPlanar(const TopoDS_Shape& s) {
  BRepLib_FindSurface fs(s, 1e-6, true);
  return fs.Found();
}

// Edges that belong to only one face (seams count as shared).
int nakedEdges(const TopoDS_Shape& s) {
  TopTools_IndexedDataMapOfShapeListOfShape m;
  TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, m);
  int n = 0;
  for (int i = 1; i <= m.Extent(); ++i) {
    const TopoDS_Edge& e = TopoDS::Edge(m.FindKey(i));
    if (BRep_Tool::Degenerated(e)) continue;
    const auto& faces = m.FindFromIndex(i);
    if (faces.Extent() == 1 && !BRep_Tool::IsClosed(e, TopoDS::Face(faces.First()))) ++n;
  }
  return n;
}

int faceCount(const TopoDS_Shape& s) {
  int n = 0;
  for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++n;
  return n;
}

bool isTrimmedFace(const TopoDS_Face& f) {
  int wires = 0;
  for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
  if (wires > 1) return true;
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  Handle(Geom_Surface) s = BRep_Tool::Surface(f);
  if (!Handle(Geom_Plane)::DownCast(s).IsNull()) {
    // A plane has no edges of its own: it is untrimmed when what bounds it is a rectangle.
    std::vector<double> sides;
    for (BRepTools_WireExplorer e(BRepTools::OuterWire(f), f); e.More(); e.Next()) {
      BRepAdaptor_Curve c(e.Current());
      if (c.GetType() != GeomAbs_Line) return true;
      sides.push_back(std::abs(c.LastParameter() - c.FirstParameter()));
    }
    if (sides.size() != 4) return true;
    GProp_GProps area;
    BRepGProp::SurfaceProperties(f, area);
    return std::abs(area.Mass() - sides[0] * sides[1]) > 1e-6 * std::max(1.0, area.Mass());
  }
  double su0, su1, sv0, sv1;
  s->Bounds(su0, su1, sv0, sv1);
  auto close = [](double a, double b) { return std::isinf(b) || std::abs(a - b) < 1e-7 * std::max(1.0, std::abs(b)); };
  if (!(close(u0, su0) && close(u1, su1) && close(v0, sv0) && close(v1, sv1))) return true;
  // Natural bounds: trimmed only if the face is smaller than its full parameter rectangle.
  GProp_GProps a, b;
  BRepGProp::SurfaceProperties(f, a);
  TopoDS_Face full = BRepBuilderAPI_MakeFace(s, u0, u1, v0, v1, 1e-7).Face();
  BRepGProp::SurfaceProperties(full, b);
  return std::abs(a.Mass() - b.Mass()) > 1e-6 * std::max(1.0, b.Mass());
}

// Points that stand for an object's shape: vertices and samples along each edge.
std::vector<Vec3> samplePoints(const TopoDS_Shape& s) {
  std::vector<Vec3> out;
  for (TopExp_Explorer v(s, TopAbs_VERTEX); v.More(); v.Next())
    out.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(v.Current()))));
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& ed = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(ed)) continue;
    BRepAdaptor_Curve c(ed);
    for (int k = 1; k < 16; ++k)
      out.push_back(occ::toVec(c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * k / 16.0)));
  }
  return out;
}

std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
  return s;
}

// Rhino-style name pattern: * any run, ? one character; case does not matter.
bool wildMatch(const std::string& pattern, const std::string& text) {
  std::string re;
  for (char ch : pattern) {
    if (ch == '*') re += ".*";
    else if (ch == '?') re += '.';
    else if (std::string("\\^$.|+()[]{}").find(ch) != std::string::npos) re += std::string("\\") + ch;
    else re += ch;
  }
  return std::regex_match(lowerStr(text), std::regex(lowerStr(re)));
}

// Add every visible object that passes `pred` to the selection.
void selectWhere(CommandContext& c, const Pred& pred) {
  int n = 0;
  for (auto id : c.doc().objectIds()) {
    auto o = c.doc().get(id);
    if (!o || !c.doc().isSelectable(*o)) continue;
    if (c.doc().selection().count(id)) continue;
    if (!pred(c.doc(), *o)) continue;
    c.doc().select(id);
    ++n;
  }
  c.resultMessage = std::to_string(n) + (n == 1 ? " object" : " objects") + " added to the selection";
}

void addSel(CommandRegistry& r, const char* name, const char* help, Pred pred) {
  add(r, {name, {}, help, "Select", Persona::All, {}, [pred](CommandContext& c) { selectWhere(c, pred); }, false});
}

bool isAnno(const Object& o, std::initializer_list<const char*> kinds) {
  if (!o.annotation) return false;
  for (auto* k : kinds)
    if (o.annotation->kind == k) return true;
  return false;
}

bool plainCurve(const Object& o) {
  return !o.annotation && !(o.drafting && !o.drafting->hatch.empty()) && o.kind() == GeomKind::Curve;
}

// A fingerprint for spotting duplicates: kind, rounded box and size measures.
std::string fingerprint(const Object& o) {
  auto r = [](double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.5g", std::abs(v) < 1e-9 ? 0.0 : v);
    return std::string(b);
  };
  BBox b = geom::boundingBox(o.shape, true);
  std::string f = std::to_string(int(o.kind())) + "|" + r(b.min.x) + "," + r(b.min.y) + "," + r(b.min.z) + "|" +
                  r(b.max.x) + "," + r(b.max.y) + "," + r(b.max.z);
  switch (o.kind()) {
    case GeomKind::Curve: f += "|" + r(geom::length(o.shape)); break;
    case GeomKind::Surface:
    case GeomKind::PolySurface: f += "|" + r(geom::area(o.shape)); break;
    case GeomKind::Solid: f += "|" + r(geom::volume(o.shape)) + "|" + r(geom::area(o.shape)); break;
    default: break;
  }
  if (o.annotation) f += "|" + o.annotation->kind + "|" + o.annotation->text;
  return f;
}

}  // namespace

void registerSelectionCommands(CommandRegistry& r) {
  addSel(r, "SelCrv", "Select all curves", [](const Document&, const Object& o) { return plainCurve(o); });
  addSel(r, "SelPt", "Select all point objects", [](const Document&, const Object& o) { return !o.annotation && o.kind() == GeomKind::Point; });
  addSel(r, "SelSrf", "Select all single surfaces",
         [](const Document&, const Object& o) { return !o.annotation && o.kind() == GeomKind::Surface; });
  addSel(r, "SelPolysrf", "Select all polysurfaces, open or closed", [](const Document&, const Object& o) {
    return !o.annotation && (o.kind() == GeomKind::PolySurface || (o.kind() == GeomKind::Solid && faceCount(o.shape) > 1));
  });
  addSel(r, "SelClosedPolysrf", "Select all closed polysurfaces (solids)",
         [](const Document&, const Object& o) { return !o.annotation && o.kind() == GeomKind::Solid; });
  addSel(r, "SelOpenPolysrf", "Select all open polysurfaces", [](const Document&, const Object& o) {
    return !o.annotation && o.kind() == GeomKind::PolySurface && nakedEdges(o.shape) > 0;
  });
  addSel(r, "SelClosedSrf", "Select all single surfaces that close on themselves (sphere, torus ...)",
         [](const Document&, const Object& o) {
           return !o.annotation && (o.kind() == GeomKind::Surface || o.kind() == GeomKind::Solid) && faceCount(o.shape) == 1 && nakedEdges(o.shape) == 0;
         });
  addSel(r, "SelOpenSrf", "Select all single surfaces with open edges", [](const Document&, const Object& o) {
    return !o.annotation && o.kind() == GeomKind::Surface && nakedEdges(o.shape) > 0;
  });
  addSel(r, "SelPlanarSrf", "Select all flat single surfaces", [](const Document&, const Object& o) {
    return !o.annotation && o.kind() == GeomKind::Surface && isPlanar(o.shape);
  });
  addSel(r, "SelTrimmedSrf", "Select all trimmed single surfaces", [](const Document&, const Object& o) {
    if (o.annotation || o.kind() != GeomKind::Surface) return false;
    TopExp_Explorer f(o.shape, TopAbs_FACE);
    return f.More() && isTrimmedFace(TopoDS::Face(f.Current()));
  });
  addSel(r, "SelUntrimmedSrf", "Select all untrimmed single surfaces", [](const Document&, const Object& o) {
    if (o.annotation || o.kind() != GeomKind::Surface) return false;
    TopExp_Explorer f(o.shape, TopAbs_FACE);
    return f.More() && !isTrimmedFace(TopoDS::Face(f.Current()));
  });
  addSel(r, "SelClosedCrv", "Select all closed curves",
         [](const Document&, const Object& o) { return plainCurve(o) && drafting::isClosed(o.shape); });
  addSel(r, "SelOpenCrv", "Select all open curves",
         [](const Document&, const Object& o) { return plainCurve(o) && !drafting::isClosed(o.shape); });
  addSel(r, "SelPlanarCrv", "Select all flat curves",
         [](const Document&, const Object& o) { return plainCurve(o) && (edgeCount(o.shape) > 0 && (allEdgesLines(o.shape) && edgeCount(o.shape) == 1 ? true : isPlanar(o.shape))); });
  addSel(r, "SelLine", "Select all single straight lines",
         [](const Document&, const Object& o) { return plainCurve(o) && edgeCount(o.shape) == 1 && allEdgesLines(o.shape); });
  addSel(r, "SelPolyline", "Select all polylines (two or more straight segments)",
         [](const Document&, const Object& o) { return plainCurve(o) && edgeCount(o.shape) > 1 && allEdgesLines(o.shape); });
  addSel(r, "SelText", "Select all text", [](const Document&, const Object& o) { return isAnno(o, {"Text"}); });
  addSel(r, "SelDim", "Select all dimensions", [](const Document&, const Object& o) {
    return isAnno(o, {"Linear", "Aligned", "Rotated", "Radius", "Diameter", "Angle", "Ordinate", "Area", "Volume", "CurveLength", "CentreMark", "ArcLength", "Jogged"});
  });
  addSel(r, "SelDimLinear", "Select all linear and aligned dimensions",
         [](const Document&, const Object& o) { return isAnno(o, {"Linear", "Aligned", "Rotated"}); });
  addSel(r, "SelDimRadial", "Select all radius and diameter dimensions",
         [](const Document&, const Object& o) { return isAnno(o, {"Radius", "Diameter", "Jogged"}); });
  addSel(r, "SelDimAngular", "Select all angle dimensions", [](const Document&, const Object& o) { return isAnno(o, {"Angle"}); });
  addSel(r, "SelLeader", "Select all leaders", [](const Document&, const Object& o) { return isAnno(o, {"Leader"}); });
  addSel(r, "SelHatch", "Select all hatches",
         [](const Document&, const Object& o) { return o.drafting && !o.drafting->hatch.empty(); });
  addSel(r, "SelAnnotation", "Select all text, dimensions, leaders and hatches",
         [](const Document&, const Object& o) { return bool(o.annotation) || (o.drafting && !o.drafting->hatch.empty()); });
  addSel(r, "SelVisible", "Select every visible object", [](const Document&, const Object&) { return true; });
  // SelDup and SelDupAll need the whole document at once.
  auto dupRun = [](CommandContext& c, bool all) {
    std::map<std::string, std::vector<ObjectId>> groups;
    for (auto id : c.doc().objectIds()) {
      auto o = c.doc().get(id);
      if (!o || !c.doc().isSelectable(*o)) continue;
      groups[fingerprint(*o)].push_back(id);
    }
    int n = 0;
    for (auto& [k, ids] : groups) {
      if (ids.size() < 2) continue;
      for (std::size_t i = all ? 0 : 1; i < ids.size(); ++i)
        if (!c.doc().selection().count(ids[i])) c.doc().select(ids[i]), ++n;
    }
    c.resultMessage = std::to_string(n) + (n == 1 ? " duplicate" : " duplicates") + " added to the selection";
  };
  r.add({"SelDup", {}, "Select copies that sit exactly on another object (the first of each stays unselected)",
         "Select", Persona::All, {}, [dupRun](CommandContext& c) { dupRun(c, false); }, false});
  r.add({"SelDupAll", {}, "Select every object that has an exact copy, including the first", "Select", Persona::All,
         {}, [dupRun](CommandContext& c) { dupRun(c, true); }, false});

  // ---------------------------------------------------------------- groups
  auto setGroups = [](CommandContext& c, ObjectId id, std::vector<std::string> g) {
    Object o = *c.doc().get(id);
    o.groups = std::move(g);
    c.doc().replace(id, o);
    c.created.push_back(id);
  };
  auto membersOf = [](const Document& d, const std::string& g) {
    std::vector<ObjectId> out;
    for (auto id : d.objectIds())
      if (auto o = d.get(id); o && std::find(o->groups.begin(), o->groups.end(), g) != o->groups.end()) out.push_back(id);
    return out;
  };
  add(r, {"Group", {}, "Group objects so they are picked together", "Select", Persona::All,
          {objs("Objects to group", notEmpty, 2), text("Group name (Enter for automatic)", "Automatic")},
          [setGroups, membersOf](CommandContext& c) {
            std::string name = c.text(1);
            if (name.empty() || name == "Automatic") {
              for (int k = 1;; ++k) {
                char b[32];
                std::snprintf(b, sizeof b, "Group%02d", k);
                if (membersOf(c.doc(), b).empty()) {
                  name = b;
                  break;
                }
              }
            } else if (!membersOf(c.doc(), name).empty()) {
              throw GeometryError("there is already a group called " + name + "; use AddToGroup");
            }
            for (auto id : c.objects(0)) {
              auto g = c.doc().get(id)->groups;
              g.push_back(name);
              setGroups(c, id, g);
            }
            c.resultMessage = std::to_string(c.objects(0).size()) + " objects grouped as " + name;
          }});
  add(r, {"Ungroup", {}, "Break the outermost group of the picked objects", "Select", Persona::All,
          {objs("Grouped objects")},
          [setGroups, membersOf](CommandContext& c) {
            std::set<std::string> gone;
            for (auto id : c.objects(0))
              if (auto o = c.doc().get(id); o && !o->groups.empty()) gone.insert(o->groups.back());
            for (auto& g : gone)
              for (auto id : membersOf(c.doc(), g)) {
                auto gs = c.doc().get(id)->groups;
                gs.erase(std::remove(gs.begin(), gs.end(), g), gs.end());
                setGroups(c, id, gs);
              }
            c.resultMessage = std::to_string(gone.size()) + (gone.size() == 1 ? " group" : " groups") + " removed";
          }});
  add(r, {"UngroupAll", {}, "Remove the picked objects from every group they are in", "Select", Persona::All,
          {objs("Objects")},
          [setGroups](CommandContext& c) {
            for (auto id : c.objects(0))
              if (!c.doc().get(id)->groups.empty()) setGroups(c, id, {});
          }});
  add(r, {"AddToGroup", {}, "Add objects to the group of another object", "Select", Persona::All,
          {objs("Objects to add"), obj1("An object in the group")},
          [setGroups](CommandContext& c) {
            auto target = c.doc().get(c.object(1));
            if (target->groups.empty()) throw GeometryError("that object is not in a group");
            std::string g = target->groups.back();
            for (auto id : c.objects(0)) {
              auto gs = c.doc().get(id)->groups;
              if (std::find(gs.begin(), gs.end(), g) == gs.end()) gs.push_back(g);
              setGroups(c, id, gs);
            }
          }});
  add(r, {"RemoveFromGroup", {}, "Take objects out of their outermost group, leaving the rest of it", "Select",
          Persona::All, {objs("Objects to take out")},
          [setGroups](CommandContext& c) {
            for (auto id : c.objects(0)) {
              auto gs = c.doc().get(id)->groups;
              if (gs.empty()) continue;
              gs.pop_back();
              setGroups(c, id, gs);
            }
          }});
  add(r, {"SetGroupName", {}, "Rename the outermost group of an object", "Select", Persona::All,
          {obj1("An object in the group"), text("New group name")},
          [setGroups, membersOf](CommandContext& c) {
            auto o = c.doc().get(c.object(0));
            if (o->groups.empty()) throw GeometryError("that object is not in a group");
            std::string old = o->groups.back(), nu = c.text(1);
            if (nu.empty()) throw GeometryError("type a name");
            for (auto id : membersOf(c.doc(), old)) {
              auto gs = c.doc().get(id)->groups;
              for (auto& g : gs)
                if (g == old) g = nu;
              setGroups(c, id, gs);
            }
          }});
  add(r, {"SelGroup", {}, "Select the objects in a group, by name (wildcards * and ?)", "Select", Persona::All,
          {text("Group name")},
          [](CommandContext& c) {
            std::string pat = c.text(0);
            selectWhere(c, [pat](const Document&, const Object& o) {
              for (auto& g : o.groups)
                if (wildMatch(pat, g)) return true;
              return false;
            });
          },
          false});

  add(r, {"SelLast", {}, "Select what the last command made", "Select", Persona::All, {},
          [](CommandContext& c) {
            std::set<ObjectId> last(c.doc().lastCreated().begin(), c.doc().lastCreated().end());
            selectWhere(c, [last](const Document&, const Object& o) { return last.count(o.id) > 0; });
          },
          false});
  add(r, {"SelPrev", {}, "Select again what was selected before the last change of selection", "Select", Persona::All,
          {},
          [](CommandContext& c) {
            std::set<ObjectId> prev = c.doc().previousSelection();
            selectWhere(c, [prev](const Document&, const Object& o) { return prev.count(o.id) > 0; });
          },
          false});
  add(r, {"Invert", {"SelInvert"}, "Select everything visible that is not selected, and deselect the rest", "Select",
          Persona::All, {},
          [](CommandContext& c) {
            std::vector<ObjectId> flip;
            for (auto id : c.doc().objectIds())
              if (auto o = c.doc().get(id); o && c.doc().isSelectable(*o) && !c.doc().selection().count(id)) flip.push_back(id);
            c.doc().selectOnly(flip);
            c.resultMessage = std::to_string(flip.size()) + (flip.size() == 1 ? " object" : " objects") + " selected";
          },
          false});
  add(r, {"SelLayer", {}, "Select every object on a layer", "Select", Persona::All, {text("Layer name")},
          [](CommandContext& c) {
            auto* l = c.doc().layerByName(c.text(0));
            if (!l) throw GeometryError("there is no layer called " + c.text(0));
            LayerId lid = l->id;
            selectWhere(c, [lid](const Document&, const Object& o) { return o.layer == lid; });
          },
          false});
  add(r, {"SelName", {}, "Select objects by name; * and ? work as wildcards", "Select", Persona::All,
          {text("Object name (wildcards * and ?)")},
          [](CommandContext& c) {
            std::string pat = c.text(0);
            selectWhere(c, [pat](const Document&, const Object& o) { return !o.name.empty() && wildMatch(pat, o.name); });
          },
          false});
  add(r, {"SelColor", {}, "Select objects shown in a colour (#rrggbb)", "Select", Persona::All, {text("Colour as #rrggbb")},
          [](CommandContext& c) {
            Color want = Color::fromHex(c.text(0), Color{1, 2, 3, 4});
            if (want == Color{1, 2, 3, 4}) throw GeometryError("type a colour like #ff0000");
            selectWhere(c, [want](const Document& d, const Object& o) {
              Color dc = d.displayColor(o);
              return dc.r == want.r && dc.g == want.g && dc.b == want.b;
            });
          },
          false});
  add(r, {"SelKey", {}, "Select objects that have a user text key", "Select", Persona::All, {text("Key")},
          [](CommandContext& c) {
            std::string k = c.text(0);
            selectWhere(c, [k](const Document&, const Object& o) { return o.userText.count(k) > 0; });
          },
          false});
  add(r, {"SelKeyValue", {}, "Select objects whose user text key has a value (wildcards allowed)", "Select",
          Persona::All, {text("Key"), text("Value (wildcards * and ?)")},
          [](CommandContext& c) {
            std::string k = c.text(0), v = c.text(1);
            selectWhere(c, [k, v](const Document&, const Object& o) {
              auto it = o.userText.find(k);
              return it != o.userText.end() && wildMatch(v, it->second);
            });
          },
          false});
  add(r, {"SelID", {}, "Select an object by its number", "Select", Persona::All, {num("Object number")},
          [](CommandContext& c) {
            ObjectId want = ObjectId(c.integer(0));
            if (!c.doc().get(want)) throw GeometryError("there is no object " + std::to_string(want));
            selectWhere(c, [want](const Document&, const Object& o) { return o.id == want; });
          },
          false});
  add(r, {"SelShortCrv", {}, "Select curves shorter than a length", "Select", Persona::All, {num("Shorter than", "1")},
          [](CommandContext& c) {
            double L = c.number(0);
            selectWhere(c, [L](const Document&, const Object& o) { return plainCurve(o) && geom::length(o.shape) < L; });
          },
          false});
  add(r, {"SelSmall", {}, "Select objects whose bounding box is smaller than a size", "Select", Persona::All,
          {num("Bounding box diagonal smaller than", "1")},
          [](CommandContext& c) {
            double s = c.number(0);
            selectWhere(c, [s](const Document&, const Object& o) {
              return !o.annotation && geom::boundingBox(o.shape, true).diagonal() < s;
            });
          },
          false});
  add(r, {"SelBox", {}, "Select objects lying wholly inside a box given by two opposite corners", "Select",
          Persona::All, {pt("First corner of box"), pt("Opposite corner")},
          [](CommandContext& c) {
            BBox box;
            box.add(c.point(0));
            box.add(c.point(1));
            // Two clicks in one view give a flat box; it then reaches all the way through, as a window does.
            for (double Vec3::*k : {&Vec3::x, &Vec3::y, &Vec3::z})
              if (box.max.*k - box.min.*k < 1e-9) box.min.*k = -1e12, box.max.*k = 1e12;
            selectWhere(c, [box](const Document&, const Object& o) {
              BBox b = geom::boundingBox(o.shape, true);
              return b.valid() && b.min.x >= box.min.x - 1e-9 && b.min.y >= box.min.y - 1e-9 &&
                     b.min.z >= box.min.z - 1e-9 && b.max.x <= box.max.x + 1e-9 && b.max.y <= box.max.y + 1e-9 &&
                     b.max.z <= box.max.z + 1e-9;
            });
          },
          false});
  add(r, {"SelVolumeSphere", {}, "Select objects lying wholly inside a sphere", "Select", Persona::All,
          {pt("Centre of sphere"), num("Radius")},
          [](CommandContext& c) {
            Vec3 ctr = c.point(0);
            double rad = c.number(1);
            selectWhere(c, [ctr, rad](const Document&, const Object& o) {
              auto pts = samplePoints(o.shape);
              if (pts.empty()) return false;
              for (auto& p : pts)
                if ((p - ctr).length() > rad + 1e-9) return false;
              return true;
            });
          },
          false});
  add(r, {"SelVolumeObject", {}, "Select objects lying wholly inside closed solids", "Select", Persona::All,
          {objs("Closed solids", isSolid)},
          [](CommandContext& c) {
            std::vector<TopoDS_Shape> vols;
            auto ids = c.objects(0);
            for (auto id : ids) vols.push_back(c.doc().get(id)->shape);
            selectWhere(c, [vols, ids](const Document&, const Object& o) {
              if (std::find(ids.begin(), ids.end(), o.id) != ids.end()) return false;
              auto pts = samplePoints(o.shape);
              if (pts.empty()) return false;
              for (auto& v : vols) {
                bool all = true;
                for (auto& p : pts) {
                  BRepClass3d_SolidClassifier sc(v, occ::P(p), 1e-6);
                  if (sc.State() == TopAbs_OUT) {
                    all = false;
                    break;
                  }
                }
                if (all) return true;
              }
              return false;
            });
          },
          false});
  add(r, {"SelBoundary", {}, "Select objects inside a closed flat curve, seen along the curve's plane normal",
          "Select", Persona::All,
          {obj1("Closed boundary curve", isClosedCurveObj), choice("Mode", {"Window", "Crossing"}, "Window")},
          [](CommandContext& c) {
            auto bo = c.doc().get(c.object(0));
            BRepLib_FindSurface fs(bo->shape, 1e-6, true);
            if (!fs.Found()) throw GeometryError("the boundary curve must be flat");
            gp_Pln pln = Handle(Geom_Plane)::DownCast(fs.Surface())->Pln();
            TopoDS_Shape fill = geom::planarSurface({bo->shape}).shape;
            TopExp_Explorer fe(fill, TopAbs_FACE);
            if (!fe.More()) throw GeometryError("could not make a region from that curve");
            TopoDS_Face region = TopoDS::Face(fe.Current());
            bool crossing = c.text(1) == "Crossing";
            ObjectId bid = bo->id;
            selectWhere(c, [region, pln, crossing, bid](const Document&, const Object& o) {
              if (o.id == bid) return false;
              auto pts = samplePoints(o.shape);
              if (pts.empty()) return false;
              int in = 0;
              gp_Dir n = pln.Axis().Direction();
              for (auto& p : pts) {
                gp_Pnt q = occ::P(p);
                double h = gp_Vec(pln.Location(), q).Dot(gp_Vec(n));
                q.Translate(gp_Vec(n) * -h);
                BRepClass_FaceClassifier fc(region, q, 1e-6);
                if (fc.State() != TopAbs_OUT) ++in;
              }
              return crossing ? in > 0 : in == int(pts.size());
            });
          },
          false});
  add(r, {"SelChain", {}, "Select curves that join end to end with a picked curve", "Select", Persona::All,
          {obj1("Curve in the chain", isCurve)},
          [](CommandContext& c) {
            auto& d = c.doc();
            double tol = std::max(1e-6, d.state().absoluteTolerance);
            std::map<ObjectId, std::vector<Vec3>> ends;
            for (auto id : d.objectIds()) {
              auto o = d.get(id);
              if (!o || !d.isSelectable(*o) || !plainCurve(*o)) continue;
              std::vector<Vec3> e;
              TopTools_IndexedDataMapOfShapeListOfShape vm;
              TopExp::MapShapesAndAncestors(o->shape, TopAbs_VERTEX, TopAbs_EDGE, vm);
              for (int i = 1; i <= vm.Extent(); ++i)
                if (vm.FindFromIndex(i).Extent() == 1) e.push_back(occ::toVec(BRep_Tool::Pnt(TopoDS::Vertex(vm.FindKey(i)))));
              ends[id] = e;
            }
            std::set<ObjectId> chain{c.object(0)};
            std::vector<ObjectId> todo{c.object(0)};
            while (!todo.empty()) {
              ObjectId a = todo.back();
              todo.pop_back();
              for (auto& [b, eb] : ends) {
                if (chain.count(b)) continue;
                bool touch = false;
                for (auto& p : ends[a])
                  for (auto& q : eb)
                    if ((p - q).length() <= tol) touch = true;
                if (touch) chain.insert(b), todo.push_back(b);
              }
            }
            selectWhere(c, [chain](const Document&, const Object& o) { return chain.count(o.id) > 0; });
          },
          false});
}

}  // namespace ak
