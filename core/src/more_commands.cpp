// Commands from the end of Rhino's list: files (STEP and IGES facts, damaged Rhino files, linked
// files), moving with a falloff, meshes laid over surfaces, and small helpers.
#include "command_helpers.hpp"
#include "xform.hpp"

#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layers.hpp>
#include <akriti/materials.hpp>
#include <akriti/mesh.hpp>
#include <akriti/procedural.hpp>
#include <akriti/sections.hpp>
#include <akriti/surfaces.hpp>

#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <Geom_Surface.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pln.hxx>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace ak {
namespace {
using namespace cmdutil;
using Opt = OptionSpec;
namespace fs = std::filesystem;

std::string fileText(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw GeometryError("could not read " + path);
  std::stringstream s;
  s << in.rdbuf();
  return s.str();
}
std::string counted(std::size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }
std::string figure(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.6g", v);
  return b;
}

// ---- STEP files as text: #12=NAME(...);
struct StepFile {
  std::map<int, std::pair<std::string, std::string>> at;   // name, and what stands in the brackets
  explicit StepFile(const std::string& path) {
    const std::string t = fileText(path);
    if (t.find("ISO-10303-21") == std::string::npos) throw GeometryError("that is not a STEP file");
    for (std::size_t i = t.find("DATA;"); i != std::string::npos && i < t.size();) {
      const std::size_t a = t.find('#', i);
      if (a == std::string::npos) break;
      // To the semicolon that ends it, not one inside a text.
      std::size_t e = a;
      for (bool quoted = false; e < t.size() && (quoted || t[e] != ';'); ++e)
        if (t[e] == '\'') quoted = !quoted;
      const std::size_t q = t.find('=', a);
      if (q != std::string::npos && q < e) {
        std::string body;
        for (std::size_t k = q + 1; k < e; ++k)
          if (!std::isspace((unsigned char)t[k]) || (k && t[k] == ' ')) body += t[k];
        body.erase(0, body.find_first_not_of(' '));
        const std::size_t p = body.find('(');
        if (p != std::string::npos) {
          std::string name = body.substr(0, p);
          while (!name.empty() && name.back() == ' ') name.pop_back();
          at[std::atoi(t.c_str() + a + 1)] = {name, body.substr(p)};
        }
      }
      i = e + 1;
    }
  }
  static std::vector<int> refs(const std::string& s) {
    std::vector<int> r;
    for (std::size_t i = s.find('#'); i != std::string::npos; i = s.find('#', i + 1)) r.push_back(std::atoi(s.c_str() + i + 1));
    return r;
  }
  static std::string word(const std::string& s, int n = 0) {   // the n-th text in quotes
    std::size_t i = 0;
    for (int k = 0;; ++k) {
      const std::size_t a = s.find('\'', i);
      if (a == std::string::npos) return "";
      const std::size_t b = s.find('\'', a + 1);
      if (b == std::string::npos) return "";
      if (k == n) return s.substr(a + 1, b - a - 1);
      i = b + 1;
    }
  }
};

void stepTree(CommandContext& c) {
  const StepFile f(c.text(0));
  // Part definitions lead to products by way of their versions.
  auto productOf = [&](int def) -> std::string {
    std::set<int> seen;
    std::vector<int> todo{def};
    while (!todo.empty()) {
      const int k = todo.back();
      todo.pop_back();
      if (!seen.insert(k).second) continue;
      auto it = f.at.find(k);
      if (it == f.at.end()) continue;
      if (it->second.first == "PRODUCT") {
        const std::string n = StepFile::word(it->second.second, 1);
        return n.empty() ? StepFile::word(it->second.second) : n;
      }
      if (it->second.first.rfind("PRODUCT_DEFINITION", 0) == 0)
        for (int r : StepFile::refs(it->second.second)) todo.push_back(r);
    }
    return "?";
  };
  std::map<int, std::vector<std::pair<int, std::string>>> below;
  std::set<int> inside, defs;
  for (auto& [k, e] : f.at) {
    if (e.first == "PRODUCT_DEFINITION") defs.insert(k);
    if (e.first != "NEXT_ASSEMBLY_USAGE_OCCURRENCE") continue;
    const auto r = StepFile::refs(e.second);
    if (r.size() < 2) continue;
    below[r[0]].push_back({r[1], StepFile::word(e.second, 1)});
    inside.insert(r[1]);
  }
  int lines = 0;
  std::function<void(int, int)> show = [&](int def, int depth) {
    if (++lines > 500 || depth > 40) return;
    std::map<int, int> times;
    for (auto& [k, name] : below[def]) ++times[k];
    for (auto& [k, n] : times) {
      c.print(std::string(std::size_t(2 * depth), ' ') + productOf(k) + (n > 1 ? "  x " + std::to_string(n) : ""));
      show(k, depth + 1);
    }
  };
  std::size_t parts = 0;
  for (int d : defs) {
    ++parts;
    if (inside.count(d)) continue;
    c.print(productOf(d));
    show(d, 1);
  }
  c.resultMessage = parts ? counted(parts, "part") + (below.empty() ? ", no assembly" : " in " + counted(below.size(), "assembly level")) + (lines > 500 ? "; only the first 500 lines are shown" : "") : "No parts are named in that file";
}

void stepUnits(CommandContext& c) {
  const StepFile f(c.text(0));
  std::string unit, tol;
  for (auto& [k, e] : f.at) {
    const std::string all = e.first + e.second;
    if (all.find("LENGTH_UNIT") != std::string::npos && unit.empty()) {
      if (const auto p = all.find("CONVERSION_BASED_UNIT"); p != std::string::npos) unit = StepFile::word(all.substr(p));
      else if (all.find("SI_UNIT") != std::string::npos)
        unit = all.find(".MILLI.") != std::string::npos ? "millimetres" : all.find(".CENTI.") != std::string::npos ? "centimetres" : all.find(".MICRO.") != std::string::npos ? "micrometres" : "metres";
    }
    if (all.find("UNCERTAINTY_MEASURE_WITH_UNIT") != std::string::npos && tol.empty())
      if (const auto p = all.find("LENGTH_MEASURE("); p != std::string::npos) tol = figure(std::strtod(all.c_str() + p + 15, nullptr));
  }
  c.resultMessage = "Units: " + (unit.empty() ? "not given" : unit) + ". Tolerance: " + (tol.empty() ? "not given" : tol + (unit.empty() ? "" : " in those units"));
}

// ---- IGES files: 80 letters to a line, the part of the file in the 73rd
const std::map<int, std::string>& igesNames() {
  static const std::map<int, std::string> n = {{100, "arcs"}, {102, "joined curves"}, {104, "conics"}, {106, "point rows"}, {108, "planes"}, {110, "lines"}, {112, "spline curves"},
      {114, "spline surfaces"}, {116, "points"}, {118, "ruled surfaces"}, {120, "surfaces of revolution"}, {122, "extruded surfaces"}, {123, "directions"}, {124, "placements"}, {126, "NURBS curves"},
      {128, "NURBS surfaces"}, {130, "offset curves"}, {140, "offset surfaces"}, {141, "borders"}, {142, "curves on surfaces"}, {143, "bounded surfaces"}, {144, "trimmed surfaces"},
      {186, "solids"}, {190, "plane surfaces"}, {192, "cylinders"}, {194, "cones"}, {196, "spheres"}, {198, "tori"}, {212, "notes"}, {214, "leaders"}, {216, "dimensions"},
      {308, "part definitions"}, {314, "colours"}, {402, "groups"}, {404, "drawings"}, {406, "properties"}, {408, "uses of parts"}, {410, "views"}, {502, "vertex lists"}, {504, "edge lists"},
      {508, "loops"}, {510, "faces"}, {514, "shells"}};
  return n;
}
void igesStudy(CommandContext& c) {
  std::ifstream in(c.text(0), std::ios::binary);
  if (!in) throw GeometryError("could not read " + c.text(0));
  std::map<int, int> kinds, levels;
  int hidden = 0, total = 0, line = 0;
  for (std::string l; std::getline(in, l);) {
    if (l.size() < 73 || l[72] != 'D') continue;
    if (line++ % 2) continue;      // each entry has two lines
    ++total;
    auto field = [&](int k) { return std::atoi(l.substr(std::size_t(8 * k), 8).c_str()); };
    ++kinds[field(0)], ++levels[field(4)];
    std::string status = l.substr(64, 8);
    std::replace(status.begin(), status.end(), ' ', '0');
    hidden += status.substr(0, 2) == "01";
  }
  if (!total) throw GeometryError("that is not an IGES file");
  for (auto& [k, n] : kinds) {
    auto it = igesNames().find(k);
    c.print("  " + std::to_string(n) + "  " + (it == igesNames().end() ? "of kind" : it->second) + " (" + std::to_string(k) + ")");
  }
  std::string where;
  for (auto& [k, n] : levels) where += (where.empty() ? "" : ", ") + std::to_string(k) + " (" + std::to_string(n) + ")";
  c.print("Levels: " + where);
  c.resultMessage = counted(std::size_t(total), "entry").replace(std::to_string(total).size() + 1, total == 1 ? 5 : 6, total == 1 ? "entry" : "entries") + ", " + std::to_string(hidden) + " hidden";
}

// ---- moving with a falloff
double fall(double distance, double radius) {
  if (radius <= 0 || distance >= radius) return 0;
  const double t = distance / radius;
  return 1 - t * t * (3 - 2 * t);
}

// ---- extrusions
// Two flat ends alike and square sides between them that all run one way.
bool isExtrusion(const Object& o) {
  if (o.subd || (o.kind() != GeomKind::Solid && o.kind() != GeomKind::Surface && o.kind() != GeomKind::PolySurface)) return false;
  std::vector<TopoDS_Face> faces;
  for (TopExp_Explorer f(o.shape, TopAbs_FACE); f.More(); f.Next()) faces.push_back(TopoDS::Face(f.Current()));
  if (faces.empty() || faces.size() > 200) return false;
  auto along = [](const TopoDS_Face& f, const gp_Dir& d) {
    BRepAdaptor_Surface a(f);
    switch (a.GetType()) {
      case GeomAbs_Plane: return a.Plane().Axis().Direction().IsNormal(d, 1e-6);
      case GeomAbs_Cylinder: return a.Cylinder().Axis().Direction().IsParallel(d, 1e-6);
      case GeomAbs_SurfaceOfExtrusion: return a.Direction().IsParallel(d, 1e-6);
      default: return false;
    }
  };
  std::vector<gp_Dir> ways;
  for (auto& f : faces) {
    BRepAdaptor_Surface a(f);
    if (a.GetType() == GeomAbs_Cylinder) ways.push_back(a.Cylinder().Axis().Direction());
    else if (a.GetType() == GeomAbs_SurfaceOfExtrusion) ways.push_back(a.Direction());
    else if (a.GetType() == GeomAbs_Plane && o.kind() == GeomKind::Solid) ways.push_back(a.Plane().Axis().Direction());
    if (ways.size() > 12) break;
  }
  if (faces.size() == 1) {
    const auto t = BRepAdaptor_Surface(faces[0]).GetType();
    return t == GeomAbs_Cylinder || t == GeomAbs_SurfaceOfExtrusion;
  }
  for (auto& d : ways) {
    int ends = 0;
    bool all = true;
    for (auto& f : faces) {
      BRepAdaptor_Surface a(f);
      if (a.GetType() == GeomAbs_Plane && a.Plane().Axis().Direction().IsParallel(d, 1e-6)) ++ends;
      else all = all && along(f, d);
    }
    if (all && ends == (o.kind() == GeomKind::Solid ? 2 : 0)) return true;
  }
  return false;
}

TopoDS_Face oneFace(const TopoDS_Shape& s) {
  TopExp_Explorer f(s, TopAbs_FACE);
  if (!f.More() || BRep_Tool::Surface(TopoDS::Face(f.Current())).IsNull()) throw GeometryError("pick a surface");
  return TopoDS::Face(f.Current());
}

// ---- isocurves
struct IsoOn {
  bool alongU = false;       // it runs in U
  double off = 1e300;        // how far the curve lies from an isocurve, in the surface's own measure
};
IsoOn isoOf(const TopoDS_Shape& face, const TopoDS_Shape& curve) {
  TopExp_Explorer ex(curve, TopAbs_EDGE);
  if (!ex.More()) throw GeometryError("pick a surface and a curve");
  const TopoDS_Face f = oneFace(face);
  ShapeAnalysis_Surface s(BRep_Tool::Surface(f));
  double u0, u1, v0, v1;
  BRepTools::UVBounds(f, u0, u1, v0, v1);
  double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
  for (; ex.More(); ex.Next()) {
    BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
    for (int i = 1; i < 12; ++i) {
      const gp_Pnt p = c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / 12.0);
      const gp_Pnt2d q = s.ValueOfUV(p, 1e-6);
      if (s.Value(q).Distance(p) > 0.01) throw GeometryError("that curve does not lie on the surface");
      const double k[2] = {(q.X() - u0) / (u1 - u0), (q.Y() - v0) / (v1 - v0)};
      for (int j = 0; j < 2; ++j) lo[j] = std::min(lo[j], k[j]), hi[j] = std::max(hi[j], k[j]);
    }
  }
  const double du = hi[0] - lo[0], dv = hi[1] - lo[1];
  return {du > dv, std::min(du, dv)};
}

// ---- linked files as a session of several
constexpr const char* kSession = "Worksession";   // user text on the uses of attached files

}  // namespace

std::vector<Vec3>& matchPairs() {
  static std::vector<Vec3> p;
  return p;
}

void registerMoreCommands(CommandRegistry& r) {
  auto add = [](CommandRegistry& reg, CommandDef d) { reg.add(std::move(d)); };
  const InputSpec file = text("File");

  // ---- how finely curved surfaces are drawn
  auto worded = [](const std::string& quality, const Answers& a) {
    if (quality != "Custom") return quality;
    char b[80];
    std::snprintf(b, sizeof b, "Custom %g %g", std::clamp(a.num("Angle", 15), 1.0, 90.0), std::max(0.0, a.num("Distance", 0)));
    return std::string(b);
  };
  const std::vector<OptionSpec> own{OptionSpec::number("Angle", "15").as("Custom: largest turn between triangles, degrees"),
                                    OptionSpec::number("Distance", "0").as("Custom: farthest from the surface (0 = by size)")};
  {
    InputSpec how = choice("Display quality", {"Jagged", "Normal", "Smooth", "Custom"}, "Normal");
    how.options = own;
    add(r, {"DisplayQuality", {}, "How finely curved surfaces are drawn in this file: Jagged (faster), Normal, Smooth (slower) or Custom with Angle and Distance",
            "View", Persona::All, {how}, [worded](CommandContext& c) {
              const std::string quality = worded(c.text(0), c.a());
              c.doc().setNote("displayquality", quality);
              c.resultMessage = "Curved surfaces in this file are drawn " + quality;
            }});
  }
  {
    InputSpec how = choice("Display quality", {"File", "Jagged", "Normal", "Smooth", "Custom"}, "File");
    how.options = own;
    add(r, {"ObjectDisplayQuality", {"ApplyMeshSettings"}, "How finely the picked surfaces are drawn; File follows the file's DisplayQuality", "View", Persona::All,
            {objs("Surfaces, polysurfaces or solids", hasFaces), how}, [worded](CommandContext& c) {
              const std::string quality = c.text(1) == "File" ? std::string() : worded(c.text(1), c.a());
              for (auto id : c.objects(0)) {
                Object o = *c.doc().get(refObject(id));
                if (o.displayQuality == quality) continue;
                o.displayQuality = quality;
                c.doc().replace(o.id, o);
              }
              c.resultMessage = quality.empty() ? "They follow the file's display quality again" : "They are drawn " + quality;
            }});
  }

  // ---- files
  add(r, {"STEPTree", {}, "List the parts and assemblies in a STEP file", "Files", Persona::All, {file}, stepTree, false});
  add(r, {"StepUnitsAndTolerance", {}, "Tell the units and the tolerance a STEP file is written in", "Files", Persona::All, {file}, stepUnits, false});
  add(r, {"IGESStudy", {}, "Tell what an IGES file holds: kinds, levels and hidden entries", "Files", Persona::All, {file}, igesStudy, false});
  auto igesOptions = [](CommandContext& c, bool hidden, bool levels) {
    c.doc().setNote("iges.hidden", hidden ? "Yes" : "No"), c.doc().setNote("iges.levels", levels ? "Yes" : "No");
    c.resultMessage = std::string("IGES files are opened ") + (hidden ? "with" : "without") + " their hidden entries" + (levels ? ", each level on a layer of its own" : ", all on one layer");
  };
  add(r, {"IgesImportOptions", {}, "How IGES files are opened", "Files", Persona::All, {choice("Hidden entries too", {"Yes", "No"}, "Yes"), choice("A layer for each level", {"No", "Yes"}, "No")},
          [igesOptions](CommandContext& c) { igesOptions(c, c.text(0) == "Yes", c.text(1) == "Yes"); }});
  auto noteOn = [](CommandContext& c, const char* k) { auto& n = c.doc().state().notes; auto it = n.find(k); return it != n.end() && it->second == "Yes"; };
  add(r, {"ReadEveryIGESEntity", {}, "Open hidden entries of IGES files too, or not", "Files", Persona::All, {choice("Hidden entries too", {"Yes", "No"}, "Yes")},
          [=](CommandContext& c) { igesOptions(c, c.text(0) == "Yes", noteOn(c, "iges.levels")); }});
  add(r, {"SetIgesLayerLevelMap", {}, "Give each level of an IGES file a layer of its own, or not", "Files", Persona::All, {choice("A layer for each level", {"Yes", "No"}, "Yes")},
          [=](CommandContext& c) { igesOptions(c, !c.doc().state().notes.count("iges.hidden") || noteOn(c, "iges.hidden"), c.text(0) == "Yes"); }});
  add(r, {"Rescue3dmFile", {}, "Bring in what can still be read of a damaged Rhino file", "Files", Persona::All, {file}, [](CommandContext& c) {
            const auto rep = io::rescue3dm(c.doc(), c.text(0));
            for (auto& w : rep.warnings) c.print(w);
            c.resultMessage = rep.objects ? rep.summary() : "Nothing in that file could be read";
          }});
  add(r, {"ImportAnnotationStyles", {}, "Bring annotation styles in from another file", "Drafting", Persona::All, {file}, [](CommandContext& c) {
            Document d;
            if (fs::path(c.text(0)).extension() == ".akr") io::loadAkr(d, c.text(0));
            else io::importFile(d, c.text(0));
            std::size_t n = 0;
            for (auto s : annotation::styles(d)) {
              if (const auto* own = annotation::find(c.doc(), s.name)) {
                if (*own == s) continue;
                s.name = annotation::freeName(c.doc(), s.name);
              } else if (s.set.empty() && s.name == "Default") {
                continue;
              }
              annotation::put(c.doc(), s), ++n;
            }
            c.resultMessage = n ? counted(n, "style") + " brought in" : "That file has no other styles";
          }});
  add(r, {"ReadViewportsFromFile", {}, "Bring saved views in from another file", "View", Persona::All, {file}, [](CommandContext& c) {
            Document d;
            if (fs::path(c.text(0)).extension() == ".akr") io::loadAkr(d, c.text(0));
            else io::importFile(d, c.text(0));
            std::size_t n = 0;
            for (auto& [k, v] : d.state().notes)
              if (k.rfind("view:", 0) == 0) {
                std::string name = k;
                for (int i = 2; c.doc().state().notes.count(name) && c.doc().state().notes.at(name) != v; ++i) name = k + " (" + std::to_string(i) + ")";
                c.doc().setNote(name, v), ++n;
              }
            c.resultMessage = n ? counted(n, "view") + " brought in; NamedView lists them" : "That file has no saved views";
          }});

  // ---- drawings of sections
  add(r, {"ExportClippingDrawings", {}, "Export the drawings of clipping planes to a file", "Files", Persona::All, {file}, [](CommandContext& c) {
            Document d;
            d.editState("Copy", [&](Document::State& s) { s = c.doc().state(); });
            std::size_t n = 0;
            for (auto id : d.objectIds())
              if (d.get(id)->userText.count("ClippingDrawing")) ++n;
              else d.remove(id);
            if (!n) throw GeometryError("there are no clipping drawings; ClippingDrawings makes them");
            io::ExportOptions all;
            all.visibleOnly = false;
            io::exportFile(d, c.text(0), all);
            c.resultMessage = "Exported " + counted(n, "object");
          }, false});
  add(r, {"ExportClippingSectionInfo", {}, "Save what clipping planes cut as a table: object, layer, area and outline length", "Files", Persona::All, {file}, [](CommandContext& c) {
            std::string path = c.text(0);
            if (fs::path(path).extension().empty()) path += ".csv";
            std::ostringstream out;
            out << "Clipping plane,Object,Name,Layer,Area mm2,Outline mm\n";
            auto cell = [](std::string s) {
              if (s.find_first_of(",\"\n") == std::string::npos) return s;
              std::string q = "\"";
              for (char k : s) q += k == '"' ? std::string("\"\"") : std::string(1, k);
              return q + "\"";
            };
            std::size_t n = 0, planes = 0;
            for (auto id : c.doc().objectIds()) {
              const auto p = c.doc().get(id);
              if (!clip::isClippingPlane(*p)) continue;
              ++planes;
              const auto pl = clip::planeOf(*p);
              const Plane frame = sections::frameOf(pl);
              for (auto& o : blocks::flat(c.doc(), {}, true)) {
                if (clip::isClippingPlane(*o) || !clip::cuts(pl, *o) || (o->kind() != GeomKind::Solid && o->kind() != GeomKind::PolySurface && o->kind() != GeomKind::Surface)) continue;
                TopoDS_Shape region, outline;
                try {
                  sections::cut(o->shape, frame, false, region, outline);
                } catch (const std::exception&) {
                  continue;
                }
                if (outline.IsNull() && region.IsNull()) continue;
                double len = 0;
                TopTools_IndexedMapOfShape edges;
                TopExp::MapShapes(outline.IsNull() ? region : outline, TopAbs_EDGE, edges);
                for (int k = 1; k <= edges.Extent(); ++k) len += GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(TopoDS::Edge(edges(k))));
                const auto* l = c.doc().layer(o->layer);
                out << cell(p->name.empty() ? "#" + std::to_string(id) : p->name) << ",#" << o->id << ',' << cell(o->name) << ',' << cell(l ? l->name : "") << ','
                    << figure(region.IsNull() ? 0 : geom::area(region)) << ',' << figure(len) << '\n';
                ++n;
              }
            }
            if (!planes) throw GeometryError("there is no clipping plane");
            std::ofstream f(path, std::ios::binary);
            f << out.str();
            if (!f) throw GeometryError("could not write " + path);
            c.resultMessage = counted(n, "cut object") + " in " + fs::path(path).filename().string();
          }, false});

  // ---- blocks kept in other files
  auto linked = [](const Document& d) {
    std::vector<BlockPtr> out;
    for (auto& b : d.state().blocks)
      if (!b->file.empty()) out.push_back(b);
    return out;
  };
  add(r, {"CopyLinkedBlockDefinition", {}, "Make a block of the document's own from one linked to a file", "Blocks", Persona::All, {text("Linked block"), text("New name", " ")}, [](CommandContext& c) {
            const auto b = blocks::find(c.doc(), c.text(0));
            if (!b) throw GeometryError("no block called " + c.text(0));
            if (b->file.empty()) throw GeometryError(b->name + " is not linked to a file");
            std::string name = c.text(1);
            while (!name.empty() && name.back() == ' ') name.pop_back();
            if (name.empty()) name = blocks::freeName(c.doc(), b->name);
            if (blocks::find(c.doc(), name)) throw GeometryError("there is a block called " + name + " already");
            std::vector<Object> objs;
            for (auto& o : b->objects) objs.push_back(*o);
            blocks::defineAt(c.doc(), name, objs, blocks::onto(Plane::worldXY()), b->description, b->url);
            c.resultMessage = name + " is a copy that no longer follows the file";
          }});
  add(r, {"ExportLinkedBlocks", {}, "Save every linked block as a file in a folder", "Files", Persona::All, {text("Folder")}, [linked](CommandContext& c) {
            const auto all = linked(c.doc());
            if (all.empty()) throw GeometryError("no block is linked to a file");
            fs::create_directories(c.text(0));
            for (auto& b : all) {
              Document d;
              d.editState("Copy", [&](Document::State& s) {
                s.layers = c.doc().state().layers, s.units = c.doc().state().units, s.materials = c.doc().state().materials, s.pictures = c.doc().state().pictures, s.pictureFiles = c.doc().state().pictureFiles, s.blocks = c.doc().state().blocks;
              });
              for (auto o : b->objects) {
                Object q = *o;
                q.id = kNoObject;
                d.add(std::move(q));
              }
              std::string name = fs::path(b->file).stem().string();
              io::saveAkr(d, (fs::path(c.text(0)) / (name + ".akr")).string());
            }
            c.resultMessage = counted(all.size(), "block") + " saved";
          }, false});
  add(r, {"PurgeRefObjects", {}, "Take out blocks linked to files that nothing uses", "Blocks", Persona::All, {}, [linked](CommandContext& c) {
            std::size_t n = 0;
            for (auto& b : linked(c.doc()))
              if (blocks::uses(c.doc(), b->id).empty() && !blocks::nestedUses(c.doc(), b->id)) blocks::remove(c.doc(), b->id), ++n;
            c.resultMessage = n ? counted(n, "linked block") + " taken out" : "Every linked block is in use";
          }});
  add(r, {"RescueBlockOrphans", {}, "Put blocks that nothing uses into the model, side by side", "Blocks", Persona::All, {}, [](CommandContext& c) {
            double x = 0;
            BBox all;
            for (auto id : c.doc().objectIds()) all.add(xf::boxOf(c.doc(), id));
            if (all.valid()) x = all.max.x + 100;
            for (auto& b : std::vector<BlockPtr>(c.doc().state().blocks)) {
              if (!blocks::uses(c.doc(), b->id).empty() || blocks::nestedUses(c.doc(), b->id)) continue;
              const ObjectId id = c.doc().add(blocks::use(c.doc(), b->id, blocks::onto(Plane::worldXY())));
              const BBox q = xf::boxOf(c.doc(), id);
              if (q.valid()) xf::place(c, id, xf::Map::move({x - q.min.x, 0, 0})), x += q.max.x - q.min.x + 100;
              c.created.push_back(id);
            }
            c.resultMessage = c.created.empty() ? "Every block is in use" : counted(c.created.size(), "block") + " put into the model";
          }});
  {
    CommandDef d;
    d.name = "Worksession", d.group = "Files", d.help = "Show other files behind this one, locked: attach, detach, read again, list";
    d.inputs = {choice("Worksession", {"Attach", "Detach", "Refresh", "List"}, "Attach"), text("File")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      if (!a.has("do")) {
        auto s = choice("Worksession", {"Attach", "Detach", "Refresh", "List"}, "Attach");
        s.key = "do";
        return s;
      }
      const std::string w = a.text("do");
      if ((w == "Attach" || w == "Detach") && !a.has("file")) {
        auto s = text(w == "Attach" ? "File to show" : "File to take away");
        s.key = "file";
        return s;
      }
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      const std::string w = a.text("do");
      std::vector<std::pair<ObjectId, BlockPtr>> on;
      for (auto id : c.doc().objectIds())
        if (auto o = c.doc().get(id); o->block && o->userText.count(kSession)) on.push_back({id, blocks::find(c.doc(), o->block->block)});
      if (w == "List") {
        for (auto& [id, b] : on) c.print("  " + b->file);
        c.resultMessage = on.empty() ? "No other file is attached" : counted(on.size(), "file") + " attached";
      } else if (w == "Refresh") {
        for (auto& [id, b] : on) blocks::update(c.doc(), b->id);
        c.resultMessage = on.empty() ? "No other file is attached" : counted(on.size(), "file") + " read again";
      } else if (w == "Detach") {
        const std::string want = fs::path(a.text("file")).filename().string();
        for (auto& [id, b] : on)
          if (b->file == a.text("file") || fs::path(b->file).filename().string() == want) {
            blocks::remove(c.doc(), b->id);
            c.resultMessage = want + " is no longer attached";
            return;
          }
        throw GeometryError(want + " is not attached");
      } else {
        const std::string path = a.text("file");
        for (auto& [id, b] : on)
          if (b->file == path) throw GeometryError("that file is attached already");
        const int id = blocks::fromFile(c.doc(), path, blocks::freeName(c.doc(), "Session " + fs::path(path).stem().string()), true);
        Object u = blocks::use(c.doc(), id, blocks::onto(Plane::worldXY()));
        u.userText[kSession] = "attached";
        u.locked = true;
        c.doc().add(std::move(u));
        c.resultMessage = fs::path(path).filename().string() + " is shown behind this file. It is locked, can be snapped to, and Worksession Refresh reads it again.";
      }
    };
    add(r, d);
  }

  {
    CommandDef d;
    d.name = "LimitReferenceModel", d.group = "Files", d.help = "Show only the part of attached files and linked blocks that lies in a box, to keep big ones light";
    d.inputs = {choice("Show", {"Box", "All"}, "Box"), pt("First corner of the box"), pt("Opposite corner")};
    d.next = [](const Answers& a) -> std::optional<InputSpec> {
      auto keyed = [](InputSpec s, const char* k) { s.key = k; return s; };
      if (!a.has("what")) return keyed(choice("Show", {"Box", "All"}, "Box"), "what");
      if (a.text("what") == "All") return std::nullopt;
      if (!a.has("from")) return keyed(pt("First corner of the box"), "from");
      if (!a.has("to")) return keyed(pt("Opposite corner"), "to");
      if (!a.has("height")) return keyed(num("Height, or 0 for all heights", "0"), "height");
      return std::nullopt;
    };
    d.run = [](CommandContext& c) {
      const Answers a = c.a();
      std::optional<BBox> box;
      if (a.text("what") == "Box") {
        const Vec3 up = a.cplane.normal(), p = a.point("from");
        const double h = a.number("height"), far = 1e9;
        BBox b;
        for (double k : {std::abs(h) < 1e-9 ? -far : std::min(0.0, h), std::abs(h) < 1e-9 ? far : std::max(0.0, h)}) b.add(p + up * k), b.add(a.point("to") + up * k);
        box = b;
      }
      std::vector<ObjectId> of;
      for (auto id : c.doc().objectIds())
        if (auto o = c.doc().get(id); o->block)
          if (auto b = blocks::find(c.doc(), o->block->block); b && !b->file.empty()) of.push_back(id);
      if (of.empty()) throw GeometryError("there is no attached file or linked block; Worksession attaches one");
      std::size_t n = 0;
      for (auto id : of) {
        try {
          blocks::limit(c.doc(), id, box), ++n;
        } catch (const GeometryError& e) {
          c.print(std::string("One is shown as it was: ") + e.what());
        }
      }
      c.resultMessage = box ? counted(n, "file") + " shown only inside the box; LimitReferenceModel All shows everything again" : counted(n, "file") + " shown whole";
    };
    add(r, d);
  }

  // ---- moving with a falloff
  {
    CommandDef d;
    d.name = "SoftTransform", d.group = "Transform", d.help = "Move, turn or scale objects with a falloff: those near the point change most";
    auto stage = [](const Answers& a) -> std::optional<InputSpec> {
      auto keyed = [](InputSpec s, const char* k) { s.key = k; return s; };
      if (!a.has("obj")) return keyed(objs("Objects"), "obj");
      if (!a.has("way")) return keyed(choice("What to do", {"Move", "Rotate", "Scale"}, "Move"), "way");
      if (!a.has("base")) return keyed(pt("Point the change falls off from"), "base");
      if (!a.has("radius")) return keyed(num("Radius of influence", "100"), "radius");
      const std::string w = a.text("way");
      if (!a.has("to")) {
        if (w == "Move") return keyed(pt("Point to move to"), "to");
        // Two clicks about the base point give the angle or the factor.
        InputSpec s = w == "Rotate" ? num("Angle", "45") : num("Scale factor", "2");
        s.measure = w == "Rotate" ? InputSpec::Measure::Angle : InputSpec::Measure::Ratio;
        s.from = a.point("base");
        return keyed(s, "to");
      }
      return std::nullopt;
    };
    d.inputs = {objs("Objects"), choice("What to do", {"Move", "Rotate", "Scale"}, "Move"), pt("Point the change falls off from"), num("Radius of influence", "100"), pt("Point to move to")};
    d.next = stage;
    auto mapFor = [](const Answers& a, ObjectId id) {
      const Vec3 base = a.point("base"), at = xf::boxOf(a.doc, id).center();
      const double w = fall((at - base).length(), a.number("radius"));
      const std::string way = a.text("way");
      if (way == "Move") return xf::Map::move((a.point("to") - base) * w);
      if (way == "Rotate") return xf::Map::rotate(base, a.cplane.normal(), a.number("to") * w);
      const double f = 1 + (a.number("to") - 1) * w;
      if (f <= 0) throw GeometryError("the scale factor must be more than zero");
      return xf::Map::scale(Plane::worldXY(), at, f, f, f);
    };
    d.run = [mapFor](CommandContext& c) {
      const Answers a = c.a();
      for (auto id : a.objects("obj")) c.created.push_back(xf::place(c, id, mapFor(a, id)));
    };
    d.preview = [mapFor](CommandContext& c, CommandPreview& out) {
      const Answers a = c.a();
      if (!a.has("to")) return;
      for (auto id : a.objects("obj")) xf::show(c, out, {id}, {{mapFor(a, id)}});
    };
    add(r, d);
  }

  {
    // Six pairs. The window that asked turns its camera (it knows what the places are on the screen).
    CommandDef d;
    d.name = "PerspectiveMatch", d.group = "View", d.help = "Turn the camera so the model lies on the picture behind the view: six points of the model, each with its place in the picture";
    for (int i = 0; i < 6; ++i) d.inputs.push_back(pt("Point " + std::to_string(i + 1) + " on the model")), d.inputs.push_back(pt("Where point " + std::to_string(i + 1) + " is in the picture"));
    for (std::size_t i = 0; i < d.inputs.size(); ++i) d.inputs[i].key = (i % 2 ? "q" : "p") + std::to_string(i / 2);
    d.run = [](CommandContext& c) {
      matchPairs().clear();
      for (std::size_t i = 0; i < 12; ++i) matchPairs().push_back(c.point(i));
    };
    d.modifiesDocument = false;
    add(r, d);
  }

  // ---- extrusions are ordinary solids and surfaces here
  add(r, {"SelExtrusion", {}, "Select objects that are extrusions: one outline pushed along a line", "Select", Persona::All, {}, [](CommandContext& c) {
            std::vector<ObjectId> ids(c.doc().selection().begin(), c.doc().selection().end());
            std::size_t n = 0;
            for (auto id : c.doc().objectIds())
              if (auto o = c.doc().get(id); c.doc().isSelectable(*o) && isExtrusion(*o)) ids.push_back(id), ++n;
            c.doc().selectOnly(ids);
            c.resultMessage = counted(n, "object") + " added to the selection";
          }, false});
  add(r, {"ConvertExtrusion", {}, "Turn extrusions into polysurfaces", "Surfaces", Persona::All, {objs("Extrusions")}, [](CommandContext& c) {
            c.resultMessage = "Extrusions are ordinary surfaces and solids in " AK_APP_NAME ", so there is nothing to convert";
          }, false});
  add(r, {"UseExtrusions", {}, "Which kind of object extruding makes", "Files", Persona::All, {}, [](CommandContext& c) {
            c.resultMessage = "Extruding always makes ordinary surfaces and solids in " AK_APP_NAME "; every command works on them";
          }, false});
  add(r, {"CreaseSplitting", {}, "Split surfaces where they fold as soon as they are made, or not", "Surfaces", Persona::All, {choice("Split at folds", {"Yes", "No"}, "Yes")}, [](CommandContext& c) {
            c.doc().setNote("crease.splitting", c.text(0));
            c.resultMessage = c.text(0) == "Yes" ? "New surfaces are split where they fold" : "New surfaces keep their folds; DivideAlongCreases splits them";
          }});

  // ---- surfaces
  {
    InputSpec s = objs("Surface", [](const Object& o) { return o.kind() == GeomKind::Surface; }, 1, false);
    InputSpec k = objs("Isocurve on it", isCurve, 1, false);
    CommandDef d{"MoveExtractedIsocurve", {}, "Slide a curve taken from a surface to another place on it", "Surfaces", Persona::All, {s, k, pt("New place on the surface")}, nullptr};
    auto moved = [](CommandContext& c) {
      const TopoDS_Shape f = c.shapes(0)[0];
      const IsoOn on = isoOf(f, c.shapes(1)[0]);
      if (on.off > 0.02) throw GeometryError("that curve is not an isocurve of the surface; ExtractIsocurve takes one");
      const auto all = srf::extractIsocurve(f, c.point(2), on.alongU ? "U" : "V");
      return all[0];
    };
    d.run = [moved](CommandContext& c) {
      Object o = *c.doc().get(c.object(1));
      o.shape = moved(c), o.names = nameFresh(o.shape, nextTag("iso")), o.history.reset();
      c.doc().replace(o.id, o), c.created.push_back(o.id);
    };
    d.preview = [moved](CommandContext& c, CommandPreview& out) { if (c.has(2)) out.shapes.push_back(moved(c)); };
    add(r, d);
  }
  add(r, {"SplitRefitSurface", {"SplitRefitSrf"}, "Split a surface with curves and rebuild the parts so the cuts are their own edges", "Surfaces", Persona::All,
          {objs("Surface", [](const Object& o) { return o.kind() == GeomKind::Surface; }, 1, false), objs("Cutting curves", isCurve)}, [](CommandContext& c) {
            const Object was = *c.doc().get(c.object(0));
            const auto parts = srf::splitSurface(was.shape, c.shapes(1), c.cplane().normal());
            if (parts.size() < 2) throw GeometryError("the curves do not cut the surface apart");
            // Edges on the old border stay as they are.
            auto onBorder = [&](const TopoDS_Shape& e) {
              BRepAdaptor_Curve k(TopoDS::Edge(e));
              const gp_Pnt m = k.Value((k.FirstParameter() + k.LastParameter()) / 2);
              const TopoDS_Shape v = geom::point({m.X(), m.Y(), m.Z()}).shape;
              for (TopExp_Explorer b(was.shape, TopAbs_EDGE); b.More(); b.Next())
                if (geom::distance(b.Current(), v) < 1e-3) return true;
              return false;
            };
            double worst = 0;
            std::size_t kept = 0;
            for (auto p : parts) {
              for (int turn = 0; turn < 4; ++turn) {
                TopoDS_Shape cut;
                for (TopExp_Explorer e(p, TopAbs_EDGE); e.More() && cut.IsNull(); e.Next()) {
                  if (onBorder(e.Current())) continue;
                  // Already an edge of its surface?
                  bool own = false;
                  try {
                    own = isoOf(p, e.Current()).off < 1e-4;
                  } catch (const std::exception&) {
                  }
                  if (!own) cut = e.Current();
                }
                if (cut.IsNull()) break;
                double dev = 0;
                try {
                  p = srf::refitTrim(p, cut, dev);
                } catch (const std::exception&) {
                  ++kept;
                  break;
                }
                worst = std::max(worst, dev);
              }
              Object o = was;
              o.id = kNoObject, o.shape = p, o.names = nameFresh(p, nextTag("split")), o.history.reset();
              c.created.push_back(c.doc().add(std::move(o)));
            }
            c.doc().remove(was.id);
            c.resultMessage = counted(parts.size(), "part") + ", at most " + figure(worst) + " " + unitName(c.doc().state().units) + " from the cuts" + (kept ? "; " + counted(kept, "part") + " stayed trimmed" : "");
          }});

  // ---- meshes over surfaces
  auto isMesh = [](const Object& o) { return o.kind() == GeomKind::Mesh || o.kind() == GeomKind::Point; };
  auto oneSurface = [](const Object& o) { return o.kind() == GeomKind::Surface; };
  {
    CommandDef d{"ApplyMeshUVN", {}, "Lay meshes and points over a surface: their width and depth go along it, their height stands on it", "Mesh", Persona::All,
                 {objs("Meshes and points", isMesh), objs("Surface", oneSurface, 1, false), num("Height times", "1"), choice("Other side", {"No", "Yes"}, "No")}, nullptr};
    auto laid = [](CommandContext& c) {
      BBox b;
      for (auto id : c.objects(0)) b.add(xf::boxOf(c.doc(), id));
      const TopoDS_Face f = oneFace(c.shapes(1)[0]);
      const Handle(Geom_Surface) s = BRep_Tool::Surface(f);
      double u0, u1, v0, v1;
      BRepTools::UVBounds(f, u0, u1, v0, v1);
      const double w = std::max(1e-9, b.max.x - b.min.x), h = std::max(1e-9, b.max.y - b.min.y), k = (c.has(2) ? c.number(2) : 1) * (c.has(3) && c.text(3) == "Yes" ? -1 : 1) * (f.Orientation() == TopAbs_REVERSED ? -1 : 1);
      auto to = [=](const Vec3& p) {
        gp_Pnt q;
        gp_Vec a, e;
        s->D1(u0 + (u1 - u0) * (p.x - b.min.x) / w, v0 + (v1 - v0) * (p.y - b.min.y) / h, q, a, e);
        gp_Vec n = a.Crossed(e);
        if (n.Magnitude() > 1e-12) n.Normalize();
        return Vec3{q.X(), q.Y(), q.Z()} + Vec3{n.X(), n.Y(), n.Z()} * ((p.z - b.min.z) * k);
      };
      std::vector<TopoDS_Shape> out;
      for (auto id : c.objects(0)) {
        const auto o = c.doc().get(id);
        if (auto m = mesh::of(o->shape)) {
          Mesh q = *m;
          for (auto& p : q.v) p = to(p);
          q.n.clear();
          out.push_back(mesh::toShape(std::move(q)));
        } else {
          out.push_back(geom::point(to(xf::boxOf(c.doc(), id).center())).shape);
        }
      }
      return out;
    };
    d.run = [laid](CommandContext& c) {
      const auto all = laid(c);
      for (std::size_t i = 0; i < all.size(); ++i) {
        Object o = *c.doc().get(c.objects(0)[i]);
        o.id = kNoObject, o.shape = all[i], o.names = nameFresh(o.shape, nextTag("uvn")), o.history.reset();
        c.created.push_back(c.doc().add(std::move(o)));
      }
    };
    d.preview = [laid](CommandContext& c, CommandPreview& out) { if (c.has(1)) out.shapes = laid(c); };
    add(r, d);
  }
  add(r, {"SetMeshSurfaceParameters", {}, "Give a mesh the texture coordinates of the surface it lies on", "Mesh", Persona::All, {objs("Meshes", [](const Object& o) { return o.kind() == GeomKind::Mesh; }), objs("Surface", oneSurface, 1, false)},
          [](CommandContext& c) {
            const TopoDS_Face f = oneFace(c.shapes(1)[0]);
            ShapeAnalysis_Surface s(BRep_Tool::Surface(f));
            double u0, u1, v0, v1, far = 0;
            BRepTools::UVBounds(f, u0, u1, v0, v1);
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(id);
              Mesh m = *mesh::of(o.shape);
              m.uv.clear();
              for (auto& p : m.v) {
                const gp_Pnt q(p.x, p.y, p.z);
                const gp_Pnt2d t = s.ValueOfUV(q, 1e-6);
                far = std::max(far, s.Value(t).Distance(q));
                m.uv.push_back({std::clamp((t.X() - u0) / (u1 - u0), 0.0, 1.0), std::clamp((t.Y() - v0) / (v1 - v0), 0.0, 1.0)});
              }
              o.shape = mesh::toShape(std::move(m));
              c.doc().replace(id, o), c.created.push_back(id);
            }
            c.resultMessage = "Set. The furthest corner lies " + figure(far) + " " + unitName(c.doc().state().units) + " from the surface";
          }});

  // ---- textures
  auto keep = [](Document& d, const std::string& want, int w, int h, const std::vector<std::uint8_t>& rgb) {
    std::string png;
    stbi_write_png_to_func([](void* to, void* data, int n) { static_cast<std::string*>(to)->append(static_cast<char*>(data), std::size_t(n)); }, &png, w, h, 3, rgb.data(), 3 * w);
    std::string name = want + ".png";
    for (int i = 2; d.state().pictures.count(name); ++i) name = want + " (" + std::to_string(i) + ").png";
    d.editMaterials("Add picture", [&](Document::State& st) { st.pictures[name] = std::make_shared<const std::string>(std::move(png)); });
    return name;
  };
  auto putMaterial = [](Document& d, const std::string& id, const std::function<void(RenderMaterial&)>& f) {
    d.editMaterials("Texture", [&](Document::State& st) {
      for (auto& m : st.materials)
        if (m->id == id) {
          auto n = std::make_shared<RenderMaterial>(*m);
          f(*n);
          m = n;
        }
    });
  };
  add(r, {"AssignBlankTexture", {}, "Give objects a new empty picture as texture, to paint on in another program", "Render", Persona::All, {objs("Objects"), num("Pixels across", "1024"), text("Name", "Blank")}, [=](CommandContext& c) {
            const int n = std::clamp(int(c.number(1)), 16, 8192);
            const std::string pic = keep(c.doc(), c.text(2), n, n, std::vector<std::uint8_t>(std::size_t(3) * std::size_t(n) * std::size_t(n), 255));
            RenderMaterial m = newMaterial("Picture");
            m.name = c.text(2);
            auto& t = m.tex[std::size_t(TexSlot::Color)];
            t.pattern = TexturePattern::Image, t.image = pic, t.projection = TexProjection::Channel, t.realSize = false;
            assignMaterial(c.doc(), c.objects(0), addMaterial(c.doc(), m));
            c.resultMessage = "The empty picture " + pic + " is kept in the file; ExportBitmaps saves it to paint on, and RefreshAllTextures reads it again";
          }});
  add(r, {"Bake", {}, "Turn the colour patterns of objects into pictures, for programs that only know pictures", "Render", Persona::All, {objs("Objects"), choice("Pixels across", {"512", "1024", "2048", "4096"}, "1024")}, [=](CommandContext& c) {
            std::set<std::string> done;
            const int px = std::atoi(c.text(1).c_str());
            for (auto id : c.objects(0)) {
              const auto m = materialOf(c.doc(), *c.doc().get(refObject(id)));
              if (!m || done.count(m->id)) continue;
              const auto& t = m->tex[std::size_t(TexSlot::Color)];
              if (!t.used() || t.pattern == TexturePattern::Image) continue;
              const PatternImage p = makePattern(t, px);
              double w = 0, h = 0;
              repeatSize(t, p.width, p.height, w, h);   // mm
              auto rgb = colourPattern(t, p);
              rgb.resize(std::size_t(3) * std::size_t(p.width) * std::size_t(p.height));
              const std::string pic = keep(c.doc(), m->name + " picture", p.width, p.height, rgb);
              putMaterial(c.doc(), m->id, [&](RenderMaterial& q) {
                auto& x = q.tex[std::size_t(TexSlot::Color)];
                x.pattern = TexturePattern::Image, x.image = pic, x.width = w, x.height = h, x.joint = 0;
              });
              done.insert(m->id);
            }
            if (done.empty()) throw GeometryError("those objects show no colour pattern");
            c.resultMessage = counted(done.size(), "pattern") + " turned into pictures";
          }});
}

}  // namespace ak
