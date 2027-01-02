#include "steel/json.hpp"
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/model.hpp>
#include <akriti/work.hpp>
#include "note_json.hpp"
#include "plot_json.hpp"
#include "texture_json.hpp"

#include "occt_util.hpp"
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <filesystem>
#include <akriti/units.hpp>
#include <akriti/onefile.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/blocks.hpp>
#include <akriti/annotation.hpp>
#include <akriti/geometry.hpp>
#include <akriti/drafting.hpp>
#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/io.hpp>
#include <akriti/mesh.hpp>
#include <akriti/subd.hpp>
#include "mesh_io.hpp"
#include <akriti/layouts.hpp>

#include "in_parallel.hpp"
#include "squeeze.hpp"
#include <akriti/sheets.hpp>
#include <akriti/tessellate.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <IGESControl_Controller.hxx>
#include <IGESControl_Reader.hxx>
#include <IGESData_IGESEntity.hxx>
#include <Interface_Static.hxx>
#include <IGESControl_Writer.hxx>
#include <Interface_Static.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <StepBasic_Product.hxx>
#include <StepBasic_ProductDefinition.hxx>
#include <StepBasic_ProductDefinitionFormation.hxx>
#include <StepData_StepModel.hxx>
#include <StepRepr_CharacterizedDefinition.hxx>
#include <StepRepr_PropertyDefinition.hxx>
#include <StepRepr_Representation.hxx>
#include <StepRepr_RepresentationItem.hxx>
#include <StepShape_ShapeDefinitionRepresentation.hxx>
#include <StepVisual_ColourRgb.hxx>
#include <StepVisual_FillAreaStyle.hxx>
#include <StepVisual_FillAreaStyleColour.hxx>
#include <StepVisual_PresentationStyleAssignment.hxx>
#include <StepVisual_StyledItem.hxx>
#include <StepVisual_SurfaceSideStyle.hxx>
#include <StepVisual_SurfaceStyleFillArea.hxx>
#include <StepVisual_SurfaceStyleUsage.hxx>
#include <Transfer_TransientProcess.hxx>
#include <TransferBRep.hxx>
#include <XSControl_TransferReader.hxx>
#include <XSControl_WorkSession.hxx>
#include <StlAPI_Writer.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ak::io {

using json = nlohmann::json;

namespace {

std::string extOf(const std::string& path) {
  auto dot = path.find_last_of('.');
  if (dot == std::string::npos) return "";
  std::string e = path.substr(dot + 1);
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return e;
}

std::string readAll(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) throw std::runtime_error("cannot open " + path);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void writeAll(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary);
  if (!f) throw std::runtime_error("cannot write " + path);
  f << text;
  if (!f) throw std::runtime_error("writing " + path + " failed");
}

TopoDS_Shape compoundOf(const std::vector<ObjectPtr>& objs) {
  TopoDS_Compound c;
  BRep_Builder b;
  b.MakeCompound(c);
  for (auto& o : objs)
    if (!o->shape.IsNull()) b.Add(c, o->shape);
  return c;
}

std::string shapeToText(const TopoDS_Shape& s) {
  std::ostringstream os;
  BRepTools::Write(s, os);
  return os.str();
}

TopoDS_Shape shapeFromText(const std::string& t) {
  TopoDS_Shape s;
  std::istringstream is(t);
  BRep_Builder b;
  BRepTools::Read(s, is, b);
  return s;
}

// Split a top-level compound into its children so each becomes one object.
std::vector<TopoDS_Shape> children(const TopoDS_Shape& s) {
  std::vector<TopoDS_Shape> out;
  if (s.IsNull()) return out;
  if (s.ShapeType() == TopAbs_COMPOUND) {
    for (TopoDS_Iterator it(s); it.More(); it.Next()) {
      auto sub = children(it.Value());
      out.insert(out.end(), sub.begin(), sub.end());
    }
  } else {
    out.push_back(s);
  }
  return out;
}

ImportReport addShapes(Document& doc, const TopoDS_Shape& root, const std::string& layerName, const std::string& tag) {
  ImportReport rep;
  Transaction tx(doc, "Import");
  LayerId lid = doc.addLayer(layerName);
  rep.layers = 1;
  for (auto& s : children(root)) {
    Object o;
    o.shape = s;
    o.names = nameFresh(s, nextTag(tag));
    o.layer = lid;
    doc.add(std::move(o));
    rep.objects++;
  }
  return rep;
}

}  // namespace

std::string ImportReport::summary() const {
  std::ostringstream os;
  os << objects << " object" << (objects == 1 ? "" : "s") << " on " << layers << " layer" << (layers == 1 ? "" : "s");
  if (skipped) os << ", " << skipped << " skipped";
  return os.str();
}

std::vector<ObjectPtr> exportObjects(const Document& doc, const ExportOptions& opt) {
  std::vector<ObjectPtr> out;
  for (auto& [id, o] : doc.state().objects) {
    if (opt.selectedOnly && !doc.selection().count(id)) continue;
    // The model only: what sits on layout pages prints with them (and .3dm writes it itself).
    if (o->space != 0 || o->detail) continue;
    if (opt.visibleOnly && !doc.isVisible(*o, {})) continue;
    if (o->block && !opt.keepBlocks) {   // files without blocks get what the block shows
      for (auto& m : blocks::drawn(doc, *o))
        if (!opt.visibleOnly || doc.isVisible(*m, {})) out.push_back(m);
      continue;
    }
    if (o->subd && o->subd->cage.flat) {  // the flat look is a display only: files get the smooth form
      auto smooth = std::make_shared<Object>(*o);
      smooth->shape = subd::smoothShape(*o);
      out.push_back(smooth);
      continue;
    }
    out.push_back(o);
  }
  return out;
}

namespace {
DrawingReader drawingReader;
}
void setDrawingReader(DrawingReader reader) { drawingReader = std::move(reader); }

ImportReport importDrawing(Document& doc, const draft::MemDb& db) {
  ImportReport r;
  const double mm = onefile::mmPerUnit(db);
  auto colour = [](int index, const std::optional<std::uint32_t>& rgb) {
    const std::uint32_t c = rgb ? *rgb : draft::indexColor(index);
    if (!rgb && (index == 7 || index <= 0 || index > 255)) return Color{0, 0, 0};
    return Color{std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c)};
  };
  Transaction tx(doc, "Import drawing");
  std::map<std::string, LayerId> layers;
  int skipped = 0;
  for (draft::Id id : db.orderOf("")) {
    const draft::Entity* e = db.get(id);
    if (!e) continue;
    const TopoDS_Shape shape = onefile::shapeOf(*e, db.tables(), mm);
    if (shape.IsNull()) {
      ++skipped;
      continue;
    }
    auto it = layers.find(e->props.layer);
    if (it == layers.end()) {
      const Layer* have = doc.layerByName(e->props.layer);
      LayerId made = have ? have->id : 0;
      if (!have) {
        const draft::LayerDef* d = nullptr;
        for (auto& l : db.tables().layers)
          if (draft::lower(l.name) == draft::lower(e->props.layer)) d = &l;
        made = doc.addLayer(e->props.layer, d ? colour(d->color, d->trueColor) : Color{0, 0, 0});
        if (d) {
          Layer l = *doc.layer(made);
          l.visible = d->on && !d->frozen, l.locked = d->locked;
          doc.setLayer(l);
        }
        ++r.layers;
      }
      it = layers.emplace(e->props.layer, made).first;
    }
    Object o;
    o.shape = shape;
    o.layer = it->second;
    if (e->props.trueColor || (e->props.color > 0 && e->props.color < 256)) o.color = colour(e->props.color, e->props.trueColor);
    doc.add(o);
    ++r.objects;
  }
  r.skipped = skipped;
  return r;
}

std::vector<std::string> importExtensions() {
  std::vector<std::string> v{"ish", "akr", "skp", "step", "stp", "iges", "igs", "stl", "obj", "ply", "akd"};
  if (drawingReader) v.push_back("dxf"), v.push_back("dwg");
  if (has3dmSupport()) v.push_back("3dm");
  return v;
}

std::vector<std::string> exportExtensions() {
  std::vector<std::string> v{"ish", "akr", "step", "stp", "iges", "igs", "stl", "obj", "ply", "dxf", "svg", "pdf", "ifc"};
  if (has3dmSupport()) v.push_back("3dm");
  return v;
}

ImportReport importFile(Document& doc, const std::string& path, const SkpOptions& skp) {
  std::string e = extOf(path);
  if (e == "akr" || e == "ish") {
    loadAkr(doc, path);
    ImportReport r;
    r.objects = int(doc.objectCount());
    r.layers = int(doc.state().layers.size());
    return r;
  }
  // These come in as millimetres; a file in another unit takes them at their real size.
  const std::vector<ObjectId> before = doc.objectIds();
  std::vector<int> blocksBefore;
  for (auto& b : doc.state().blocks) blocksBefore.push_back(b->id);
  const LengthUnit units = doc.state().units;
  Transaction tx(doc, "Import");
  ImportReport r;
  if (e == "step" || e == "stp") r = importStep(doc, path);
  else if (e == "skp") r = importSkp(doc, path, skp);
  else if (e == "iges" || e == "igs") r = importIges(doc, path);
  else if (e == "3dm") r = import3dm(doc, path);
  else if (e == "stl" || e == "obj" || e == "ply") r = meshio::importFile(doc, path, e);
  else if (e == "dxf" || e == "dwg" || e == "akd") {
    draft::MemDb db;
    std::string why;
    if (e == "akd") {
      std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
      std::ostringstream text;
      text << in.rdbuf();
      if (!in || !draft::readDrawing(text.str(), db, why)) throw std::runtime_error(why.empty() ? "could not read " + path : why);
    } else if (!drawingReader) {
      throw std::runtime_error("this copy of " AK_APP_NAME " cannot read ." + e + " files: the converter is missing");
    } else if (!drawingReader(path, db, why)) {
      throw std::runtime_error(why.empty() ? "could not read " + path : why);
    }
    r = importDrawing(doc, db);
  }
  else throw std::runtime_error("unknown file type: ." + e);
  units::scaleNew(doc, before, blocksBefore, 1 / unitToMm(units));
  return r;
}

void exportFile(const Document& doc, const std::string& path, const ExportOptions& opt) {
  std::string e = extOf(path);
  if (e == "akr" || e == "ish") return saveAkr(doc, path);
  // With a layout open an SVG is that page, on paper; else the model from above.
  if (e == "svg" && doc.view().layout && !opt.selectedOnly) {
    layouts::exportPages(doc, {layouts::draw(doc, doc.view().layout)}, path);
    return;
  }
  // Other formats are written in mm. Layout pages already carry their own scales.
  if (doc.state().units != LengthUnit::Millimetre && e != "pdf") {
    Document mm;
    units::copyInMm(doc, mm);
    mm.selectOnly({doc.selection().begin(), doc.selection().end()});
    return exportFile(mm, path, opt);
  }
  if (e == "step" || e == "stp") return exportStep(doc, path, opt);
  if (e == "iges" || e == "igs") return exportIges(doc, path, opt);
  if (e == "stl" || e == "obj" || e == "ply") return meshio::exportFile(doc, path, e, opt);
  if (e == "3dm") {
    // .3dm keeps hidden objects and layers that are off, marked as such, like Rhino's own files.
    ExportOptions all = opt;
    all.visibleOnly = false;
    all.keepBlocks = true;
    return export3dm(doc, path, all);
  }
  if (e == "dxf") return exportDxf(doc, path, opt);
  if (e == "svg") return exportSvg(doc, path, opt);
  if (e == "ifc") {
    std::vector<ObjectId> ids;
    if (opt.selectedOnly) ids.assign(doc.selection().begin(), doc.selection().end());
    bim::exportIfc(doc, path, ids);
    return;
  }
  if (e == "pdf") {
    // Every page there is: the layouts, then the drawing sheets. With neither, the Top view.
    const auto all = sheets::load(doc);
    if (doc.state().layouts.empty()) return all.empty() ? sheets::exportPdfQuick(doc, path) : sheets::exportPdf(doc, all, path);
    std::vector<layouts::Page> pages;
    for (auto& l : doc.state().layouts) pages.push_back(layouts::draw(doc, l.id));
    for (auto& p : sheets::pages(doc, all)) pages.push_back(std::move(p));
    layouts::savePdf(doc, pages, path);
    return;
  }
  throw std::runtime_error("unknown file type: ." + e);
}

namespace {
json gridJson(const CageGrid& g) { return {g.nx, g.ny, g.nz, g.px, g.py, g.pz}; }
std::optional<CageGrid> gridFrom(const json& j) {
  const auto v = j.get<std::vector<int>>();
  if (v.size() != 6) return {};
  CageGrid g{v[0], v[1], v[2], v[3], v[4], v[5]};
  for (int n : {g.nx, g.ny, g.nz})
    if (n < 2 || n > 100) return {};
  for (auto [p, n] : {std::pair{g.px, g.nx}, {g.py, g.ny}, {g.pz, g.nz}})
    if (p < 1 || p >= n) return {};
  return g;
}
// Whether the object's shape goes into the file as OpenCASCADE's own text. A use of a block keeps only where
// it stands: its shape comes from the definition. Steel keeps only its numbers.
bool keptAsText(const Object& o) { return !o.block && !o.subd && !o.steel && !mesh::of(o.shape); }

// Writing shapes is most of a save, and between two saves almost all of them are untouched. An object never
// changes once it is in a document, so its shape's text is kept, packed to about a fifth, and used again:
// only what changed is written anew.
class ShapeTexts {
 public:
  std::string of(const ObjectPtr& o) {
    if (o->shape.flat()) return shapeToText(o->shape.fresh());  // kept as numbers, which are less than the text
    std::string packed;
    std::size_t size = 0;
    {
      const std::lock_guard<std::mutex> lock(lock_);
      if (const auto it = kept_.find(o.get()); it != kept_.end() && it->second.of.lock() == o) packed = it->second.packed, size = it->second.size;
    }
    if (size)
      if (std::string text = unsqueeze(packed, size); !text.empty()) return text;
    std::string text = shapeToText(o->shape);
    if (std::string small = squeeze(text); !small.empty()) {
      const std::lock_guard<std::mutex> lock(lock_);
      kept_[o.get()] = {o, std::move(small), text.size()};
    }
    return text;
  }
  void tidy() {  // forgets the objects that are no more
    const std::lock_guard<std::mutex> lock(lock_);
    std::erase_if(kept_, [](const auto& kv) { return kv.second.of.expired(); });
  }

 private:
  struct Kept {
    std::weak_ptr<const Object> of;
    std::string packed;
    std::size_t size = 0;
  };
  std::mutex lock_;
  std::unordered_map<const Object*, Kept> kept_;
};
ShapeTexts& shapeTexts() {
  static ShapeTexts texts;
  return texts;
}

// `brep`: the shape's text, where it was already written.
json objectJson(const ObjectPtr& o, std::string* brep = nullptr) {
  json jo;
  jo["id"] = o->id;
  jo["name"] = o->name;
  jo["layer"] = o->layer;
  if (o->color) jo["color"] = o->color->toHex();
  if (!o->userText.empty()) jo["userText"] = o->userText;
  if (!o->groups.empty()) jo["groups"] = o->groups;
  if (o->hidden) jo["hidden"] = o->hidden;
  if (o->locked) jo["locked"] = o->locked;
  if (o->history) {
    const auto& h = *o->history;
    json vals = json::array();
    for (auto& v : h.values) vals.push_back({{"k", int(v.kind)}, {"n", v.nums}, {"i", v.ids}, {"t", v.text}});
    const auto& p = h.cplane;
    jo["history"] = {{"command", h.command}, {"group", std::to_string(h.group)}, {"index", h.index}, {"count", h.count},
                     {"cplane", {p.origin.x, p.origin.y, p.origin.z, p.xAxis.x, p.xAxis.y, p.xAxis.z, p.yAxis.x, p.yAxis.y, p.yAxis.z}},
                     {"values", vals}};
  }
  plotjson::writeObject(jo, *o);
  if (o->isocurves > 0) jo["isocurves"] = o->isocurves;
  if (!o->displayQuality.empty()) jo["displayQuality"] = o->displayQuality;
  if (!o->castsShadows) jo["castsShadows"] = false;
  if (!o->receivesShadows) jo["receivesShadows"] = false;
  jo["faceNames"] = o->names.faces;
  texjson::writeObject(jo, *o);
  if (o->drafting)
    jo["drafting"] = {{"linetype", o->drafting->linetype}, {"lineweight", o->drafting->lineweight},
                      {"hatch", o->drafting->hatch}};
  if (o->drafting) notejson::writeDrafting(jo["drafting"], *o->drafting);
  if (o->bim)
    jo["bim"] = {{"ifcClass", o->bim->ifcClass}, {"globalId", o->bim->globalId}, {"level", o->bim->level},
                 {"material", o->bim->material}, {"properties", o->bim->properties}};
  if (o->parametric) jo["parametric"] = {{"nodeId", o->parametric->nodeId}};
  if (o->steel) { steel::writeObject(jo, *o); return jo; }  // its shape is made from the numbers
  if (o->annotation) {
    jo["annotation"] = notejson::annotation(*o->annotation);
  }
  if (o->block) {
    jo["block"] = {{"id", o->block->block}, {"at", o->block->at}};
    return jo;
  }
  if (o->subd) {
    // The smooth surface is worked out again from the cage.
    const SubD& s = o->subd->cage;
    std::vector<std::pair<int, int>> hard;
    json soft = json::array();
    for (auto& [k, h] : s.crease)
      if (h >= kSharp) hard.push_back(k);
      else soft.push_back({k.first, k.second, h});
    json js = {{"faces", s.f}, {"creases", hard}, {"corners", s.corner}, {"flat", s.flat}};
    if (!soft.empty()) js["softCreases"] = soft;
    for (auto& p : s.v) js["points"].push_back({p.x, p.y, p.z});
    if (s.around) js["turns"] = s.turns, js["around"] = {s.around->origin.x, s.around->origin.y, s.around->origin.z, s.around->xAxis.x, s.around->xAxis.y, s.around->xAxis.z, s.around->yAxis.x, s.around->yAxis.y, s.around->yAxis.z};
    if (s.mirror) js["mirror"] = {s.mirror->origin.x, s.mirror->origin.y, s.mirror->origin.z, s.mirror->xAxis.x, s.mirror->xAxis.y, s.mirror->xAxis.z, s.mirror->yAxis.x, s.mirror->yAxis.y, s.mirror->yAxis.z};
    jo["subd"] = std::move(js);
  }
  if (o->subd) {
  } else if (auto m = mesh::of(o->shape)) jo["mesh"] = meshio::toJson(*m);
  else jo["brep"] = brep ? std::move(*brep) : shapeToText(o->shape);
  if (o->light) {
    const auto& l = *o->light;
    jo["light"] = {{"kind", int(l.kind)}, {"on", l.on}, {"color", l.color.toHex()}, {"power", l.power}, {"reach", l.reach}, {"hardness", l.hardness}, {"shadow", l.shadow}};
  }
  if (o->cage) jo["cage"] = gridJson(*o->cage);
  if (o->captive) {
    const auto& k = *o->captive;
    json jc = {{"control", k.control}, {"rest", shapeToText(k.rest)}, {"local", k.local}, {"falloff", k.falloff}};
    if (auto m = mesh::of(k.shape)) jc["mesh"] = meshio::toJson(*m);
    else jc["brep"] = shapeToText(k.shape);
    if (k.grid) jc["grid"] = gridJson(*k.grid);
    jo["captive"] = std::move(jc);
  }
  return jo;
}

// `shape`: what jo["brep"] says, where it was already read.
Object objectFrom(const Document& doc, const json& jo, const Shape* shape = nullptr) {
  Object o;
  o.id = jo.value("id", ObjectId(0));
  o.name = jo.value("name", "");
  o.layer = jo.value("layer", 0u);
  if (jo.contains("color")) o.color = Color::fromHex(jo["color"].get<std::string>());
  if (jo.contains("userText")) o.userText = jo["userText"].get<std::map<std::string, std::string>>();
  if (jo.contains("groups")) o.groups = jo["groups"].get<std::vector<std::string>>();
  o.hidden = jo.value("hidden", std::uint8_t(0));
  o.locked = jo.value("locked", std::uint8_t(0));
  if (jo.contains("history")) {
    const auto& jh = jo["history"];
    HistoryRecord h;
    h.command = jh.value("command", "");
    h.group = std::stoull(jh.value("group", std::string("0")));
    h.index = jh.value("index", 0);
    h.count = jh.value("count", 0);
    auto c = jh.value("cplane", std::vector<double>{});
    if (c.size() == 9) h.cplane = Plane{{c[0], c[1], c[2]}, {c[3], c[4], c[5]}, {c[6], c[7], c[8]}};
    for (auto& jv : jh.value("values", json::array())) {
      HistoryValue v;
      v.kind = HistoryValue::Kind(jv.value("k", 0));
      v.nums = jv.value("n", std::vector<double>{});
      v.ids = jv.value("i", std::vector<ObjectId>{});
      v.text = jv.value("t", "");
      h.values.push_back(v);
    }
    if (!h.command.empty() && h.group) o.history = h;
  }
  plotjson::readObject(jo, o);
  o.isocurves = std::clamp(jo.value("isocurves", 0), 0, 50);
  o.displayQuality = jo.value("displayQuality", "");
  o.castsShadows = jo.value("castsShadows", true);
  o.receivesShadows = jo.value("receivesShadows", true);
  o.names.faces = jo.value("faceNames", std::vector<std::string>{});
  texjson::readObject(jo, o);
  if (jo.contains("drafting")) {
    DraftingComponent d;
    d.linetype = jo["drafting"].value("linetype", "ByLayer");
    d.lineweight = jo["drafting"].value("lineweight", -1.0);
    d.hatch = jo["drafting"].value("hatch", "");
    notejson::readDrafting(jo["drafting"], d);
    o.drafting = d;
  }
  if (jo.contains("bim")) {
    BimComponent b;
    auto& jb = jo["bim"];
    b.ifcClass = jb.value("ifcClass", "IfcBuildingElementProxy");
    b.globalId = jb.value("globalId", "");
    b.level = jb.value("level", "");
    b.material = jb.value("material", "");
    if (jb.contains("properties")) b.properties = jb["properties"].get<std::map<std::string, std::string>>();
    o.bim = b;
  }
  if (jo.contains("parametric")) o.parametric = ParametricComponent{jo["parametric"].value("nodeId", std::uint64_t(0))};
  if (jo.contains("steel")) { steel::readObject(jo, o); return o; }  // follow() makes the shape
  if (jo.contains("block")) {
    BlockRef r;
    r.block = jo["block"].value("id", 0);
    r.at = jo["block"]["at"].get<std::array<double, 12>>();
    o.block = r;   // its shape comes from the definition, once every block has been read
    return o;
  }
  if (!jo.contains("subd")) o.shape = jo.contains("mesh") ? Shape(mesh::toShape(meshio::fromJson(jo["mesh"]))) : shape ? *shape : Shape(shapeFromText(jo.value("brep", "")));
  if (jo.contains("annotation")) {
    Annotation a = notejson::annotation(jo["annotation"]);
    a.measureScale = jo.value("measureScale", 1.0);
    if (o.space != 0) a.styled["OnPage"] = "Yes";
    annotation::resolve(doc, a);
    o.shape = drafting::build(a);  // also fills in the shown text and its placement
    o.annotation = a;
  }
  if (jo.contains("subd")) {
    const auto& js = jo["subd"];
    SubD s;
    for (auto& p : js.at("points")) s.v.push_back({p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
    s.f = js.at("faces").get<std::vector<std::vector<int>>>();
    for (auto& k : js.value("creases", std::vector<std::pair<int, int>>{})) s.crease[k] = kSharp;
    for (auto& q : js.value("softCreases", json::array())) s.crease[{q.at(0).get<int>(), q.at(1).get<int>()}] = std::clamp(q.at(2).get<double>(), 0.0, kSoftest);
    s.corner = js.value("corners", std::set<int>{}), s.flat = js.value("flat", false);
    if (auto m = js.value("around", std::vector<double>{}); m.size() == 9 && js.value("turns", 0) > 1 && js.value("turns", 0) <= 1000) s.around = Plane{{m[0], m[1], m[2]}, {m[3], m[4], m[5]}, {m[6], m[7], m[8]}}, s.turns = js.value("turns", 0);
    if (auto m = js.value("mirror", std::vector<double>{}); m.size() == 9) s.mirror = Plane{{m[0], m[1], m[2]}, {m[3], m[4], m[5]}, {m[6], m[7], m[8]}};
    o.subd = subd::form(std::move(s));
    o.shape = o.subd->shape;
  }
  if (jo.contains("light")) {
    const auto& k = jo["light"];
    LightSource l;
    l.kind = LightSource::Kind(std::clamp(k.value("kind", 0), 0, 4)), l.on = k.value("on", true), l.color = Color::fromHex(k.value("color", std::string("#ffffff")));
    l.power = k.value("power", 100.0), l.reach = k.value("reach", 2000.0), l.hardness = k.value("hardness", 50.0), l.shadow = k.value("shadow", 100.0);
    o.light = l;
  }
  if (jo.contains("cage")) o.cage = gridFrom(jo["cage"]);
  if (jo.contains("captive")) {
    const auto& jc = jo["captive"];
    auto k = std::make_shared<CaptiveLink>();
    k->control = jc.value("control", ObjectId(0));
    k->rest = shapeFromText(jc.value("rest", ""));
    k->shape = jc.contains("mesh") ? mesh::toShape(meshio::fromJson(jc["mesh"])) : shapeFromText(jc.value("brep", ""));
    k->local = jc.value("local", false), k->falloff = jc.value("falloff", 0.0);
    if (jc.contains("grid")) k->grid = gridFrom(jc["grid"]);
    k->made = o.shape;
    if (k->control && !k->rest.IsNull() && !k->shape.IsNull()) o.captive = k;
  }
  return o;
}
}  // namespace

// ---- native ----------------------------------------------------------------------------

namespace {
const char* const kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string toB64(const std::string& s) {
  std::string out;
  out.reserve((s.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < s.size(); i += 3) {
    const std::size_t n = std::min<std::size_t>(3, s.size() - i);
    std::uint32_t v = 0;
    for (std::size_t k = 0; k < 3; ++k) v = v << 8 | (k < n ? static_cast<unsigned char>(s[i + k]) : 0);
    for (std::size_t k = 0; k < 4; ++k) out += k <= n ? kB64[v >> (18 - 6 * k) & 63] : '=';
  }
  return out;
}
std::string fromB64(const std::string& s) {
  std::string out;
  out.reserve(s.size() / 4 * 3);
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    const char* at = c ? std::strchr(kB64, c) : nullptr;
    if (!at) continue;
    v = v << 6 | static_cast<std::uint32_t>(at - kB64), bits += 6;
    if (bits >= 8) bits -= 8, out += static_cast<char>(v >> bits & 255);
  }
  return out;
}
}  // namespace

namespace {
// Goes up when shapes are to be meshed anew for drawing: the triangles in an older file are then left out.
// 2: free-form shapes of very many faces have finer ones.
constexpr int kDrawing = 3;

json akrJson(const Document& doc, const std::map<std::string, std::string>& extras) {
  const auto& st = doc.state();
  json j;
  j["format"] = "akriti";
  j["version"] = 1;
  j["drawing"] = kDrawing;
  j["units"] = unitName(st.units);
  j["absoluteTolerance"] = st.absoluteTolerance;
  j["currentLayer"] = st.currentLayer;
  j["notes"] = st.notes;
  for (auto& l : st.layers) j["layers"].push_back(plotjson::layer(l));
  plotjson::writeState(j, st);
  texjson::writeState(j, st);
  // Writing the shapes is most of the work, and each is by itself: they are written on several threads.
  std::vector<const ObjectPtr*> all;
  for (auto& b : st.blocks)
    for (auto& m : b->objects) all.push_back(&m);
  for (auto& [id, o] : st.objects) all.push_back(&o);
  std::vector<std::string> texts(all.size());
  shapeTexts().tidy();
  inParallel(all.size(), [&](std::size_t i) {
    if (keptAsText(**all[i])) texts[i] = shapeTexts().of(*all[i]);
  });
  std::size_t next = 0;
  for (auto& b : st.blocks) {
    json jb = {{"id", b->id}, {"name", b->name}, {"description", b->description}, {"url", b->url}, {"file", b->file}, {"reference", b->reference}, {"objects", json::array()}};
    for (auto& m : b->objects) jb["objects"].push_back(objectJson(m, &texts[next++]));
    j["blocks"].push_back(std::move(jb));
  }
  if (st.blockEdit)
    j["blockEdit"] = {{"block", st.blockEdit->block}, {"use", objectJson(st.blockEdit->use)}, {"members", st.blockEdit->members}, {"first", st.blockEdit->first}, {"left", st.blockEdit->left}};
  j["objects"] = json::array();
  for (auto& [id, o] : st.objects) {
    j["objects"].push_back(objectJson(o, &texts[next++]));
  }
  notejson::writeState(j, doc.state());
  steel::writeState(j, doc.state());
  if (!extras.empty()) j["extras"] = extras;
  if (doc.bimModel()) j["bim"] = toB64(*doc.bimModel());
  return j;
}
std::string akrDump(const json& j) { return j.dump(1, ' ', false, json::error_handler_t::replace); }
}  // namespace

std::string toAkrString(const Document& doc, const std::map<std::string, std::string>& extras) { return akrDump(akrJson(doc, extras)); }

void fromAkrString(Document& doc, const std::string& text, std::map<std::string, std::string>* extras) {
  json j = isPacked(text) ? json::parse(unpackText(text)) : json::parse(text);
  if (j.value("format", "") != "akriti") throw std::runtime_error("not an " AK_APP_NAME " document");
  doc.setBimModel(j.contains("bim") && j["bim"].is_string() ? fromB64(j["bim"].get<std::string>()) : std::string());
  if (extras) *extras = j.value("extras", std::map<std::string, std::string>{});
  Transaction tx(doc, "Open");
  doc.setView({});
  doc.clear();
  for (auto& jl : j.value("layers", json::array())) doc.setLayer(plotjson::layer(jl));
  plotjson::readState(j, doc);
  notejson::readState(j, doc);
  texjson::readState(j, doc);
  steel::readState(j, doc);
  std::string u = j.value("units", "mm");
  for (auto lu : {LengthUnit::Millimetre, LengthUnit::Centimetre, LengthUnit::Metre, LengthUnit::Inch, LengthUnit::Foot})
    if (u == unitName(lu)) doc.setUnits(lu);
  const json notes = j.value("notes", json::object());  // kept: items() only points into it
  for (auto& [k, v] : notes.items()) doc.setNote(k, v.get<std::string>());
  // Reading the shapes is most of the work, and each is by itself: they are read on several threads first.
  std::vector<const json*> kept;
  auto want = [&](const json& list) {
    for (auto& jo : list)
      if (jo.contains("brep") && !jo.contains("subd") && !jo.contains("mesh") && !jo.contains("block")) kept.push_back(&jo);
  };
  if (j.contains("blocks"))
    for (auto& jb : j["blocks"])
      if (jb.contains("objects")) want(jb["objects"]);
  const std::size_t inBlocks = kept.size();  // these stay exact: what the uses show is put together from them
  if (j.contains("objects")) want(j["objects"]);
  std::vector<Shape> shapes(kept.size());
  // Not where a display quality was chosen: that file is drawn as it was. "Normal" is the usual one, chosen by name.
  const std::string quality = notes.value("displayquality", std::string());
  const bool older = j.value("drawing", 1) < kDrawing && (quality.empty() || quality == "Normal");
  inParallel(kept.size(), [&](std::size_t i) {
    TopoDS_Shape exact = shapeFromText((*kept[i])["brep"].get_ref<const std::string&>());
    if (older && shadedFinerThanUsual(exact)) BRepTools::Clean(exact);
    shapes[i] = exact;
    if (i >= inBlocks) shapes[i].settle(true);
  });
  std::unordered_map<const json*, const Shape*> ready;
  for (std::size_t i = 0; i < kept.size(); ++i) ready.emplace(kept[i], &shapes[i]);
  auto read = [&](const json& jo) {
    const auto at = ready.find(&jo);
    return objectFrom(doc, jo, at == ready.end() ? nullptr : at->second);
  };
  if (j.contains("blocks")) {
    std::vector<BlockPtr> all;
    for (auto& jb : j["blocks"]) {
      auto b = std::make_shared<BlockDef>();
      b->id = jb.value("id", 0), b->name = jb.value("name", ""), b->description = jb.value("description", "");
      b->url = jb.value("url", ""), b->file = jb.value("file", ""), b->reference = jb.value("reference", false);
      if (jb.contains("objects"))
        for (auto& jo : jb["objects"]) b->objects.push_back(std::make_shared<const Object>(read(jo)));
      all.push_back(b);
    }
    doc.editState("Open", [&](Document::State& s) { s.blocks = all; });
  }
  if (j.contains("objects"))
    for (auto& jo : j["objects"]) {
      Object o = read(jo);
      if (o.block) {
        if (!blocks::find(doc, o.block->block)) continue;
        const Object at = blocks::use(doc, o.block->block, o.block->at);
        o.shape = at.shape;
      }
      doc.add(std::move(o));
    }
  if (j.contains("blockEdit")) {
    BlockEditing e;
    e.block = j["blockEdit"].value("block", 0);
    e.members = j["blockEdit"]["members"].get<std::vector<ObjectId>>();
    e.first = j["blockEdit"].value("first", ObjectId(0));
    e.left = j["blockEdit"].value("left", std::vector<ObjectId>{});
    Object u = objectFrom(doc, j["blockEdit"]["use"]);
    if (u.block && blocks::find(doc, e.block)) {
      u.shape = blocks::use(doc, e.block, u.block->at).shape;
      e.use = std::make_shared<const Object>(std::move(u));
      doc.editState("Open", [&](Document::State& s) { s.blockEdit = e; });
    }
  }
  annotation::refresh(doc);
  if (j.contains("currentLayer")) doc.setCurrentLayer(j["currentLayer"].get<LayerId>());
  if (!j.contains("textureSizes")) upgradeTextureSizes(doc);
  upgradeOldMaterials(doc);
}


std::string fileText(const std::string& path, const std::string& text) { return extOf(path) == "ish" ? packText(text) : text; }
std::function<std::string()> akrFileLater(const Document& doc, const std::string& path, const std::map<std::string, std::string>& extras) {
  const auto read = std::make_shared<const json>(akrJson(doc, extras));
  return [read, path] { return fileText(path, akrDump(*read)); };
}
void saveAkr(const Document& doc, const std::string& path) { writeAll(path, fileText(path, toAkrString(doc))); }
void loadAkr(Document& doc, const std::string& path) { fromAkrString(doc, readAll(path)); }

// ---- STEP / IGES / STL -------------------------------------------------------------------

namespace {

// A STEP string as the file holds it, to UTF-8: \X\hh, \X2\....\X0\, \X4\....\X0\ and \\ (ISO 10303-21).
// Text that the reader has already decoded has none of these and stays as it is.
std::string stepText(const Handle(TCollection_HAsciiString)& h) {
  if (h.IsNull()) return {};
  const std::string s = h->ToCString();
  std::string out;
  auto utf8 = [&](unsigned long c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | (c >> 6)), out += char(0x80 | (c & 63));
    else if (c < 0x10000) out += char(0xE0 | (c >> 12)), out += char(0x80 | ((c >> 6) & 63)), out += char(0x80 | (c & 63));
    else out += char(0xF0 | (c >> 18)), out += char(0x80 | ((c >> 12) & 63)), out += char(0x80 | ((c >> 6) & 63)), out += char(0x80 | (c & 63));
  };
  auto hex = [&](std::size_t at, int digits) -> long {
    if (at + std::size_t(digits) > s.size()) return -1;
    long v = 0;
    for (int i = 0; i < digits; ++i) {
      const char c = s[at + std::size_t(i)];
      const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (d < 0) return -1;
      v = v * 16 + d;
    }
    return v;
  };
  for (std::size_t i = 0; i < s.size();) {
    if (s.compare(i, 3, "\\X\\") == 0 && hex(i + 3, 2) >= 0) {
      utf8((unsigned long)hex(i + 3, 2));
      i += 5;
    } else if (s.compare(i, 4, "\\X2\\") == 0 || s.compare(i, 4, "\\X4\\") == 0) {
      const int digits = s[i + 2] == '2' ? 4 : 8;
      i += 4;
      long high = 0;
      for (long c; (c = hex(i, digits)) >= 0; i += std::size_t(digits)) {
        if (c >= 0xD800 && c < 0xDC00) high = c;
        else if (c >= 0xDC00 && c < 0xE000 && high) utf8((unsigned long)(0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00))), high = 0;
        else utf8((unsigned long)c);
      }
      if (s.compare(i, 4, "\\X0\\") == 0) i += 4;
    } else if (s.compare(i, 2, "\\\\") == 0) {
      out += '\\';
      i += 2;
    } else {
      out += s[i++];
    }
  }
  return out;
}

std::optional<Color> styleColour(const Handle(StepVisual_StyledItem)& item) {
  for (int i = 1; i <= item->NbStyles(); ++i) {
    const auto assigned = item->StylesValue(i);
    if (assigned.IsNull()) continue;
    for (int j = 1; j <= assigned->NbStyles(); ++j) {
      const auto usage = assigned->StylesValue(j).SurfaceStyleUsage();
      if (usage.IsNull() || usage->Style().IsNull()) continue;
      const auto side = usage->Style();
      for (int k = 1; k <= side->NbStyles(); ++k) {
        const auto area = side->StylesValue(k).SurfaceStyleFillArea();
        if (area.IsNull() || area->FillArea().IsNull()) continue;
        const auto fill = area->FillArea();
        for (int m = 1; m <= fill->NbFillStyles(); ++m) {
          const auto colour = fill->FillStylesValue(m).FillAreaStyleColour();
          if (colour.IsNull()) continue;
          const auto rgb = Handle(StepVisual_ColourRgb)::DownCast(colour->FillColour());
          if (rgb.IsNull()) continue;
          auto byte = [](double v) { return std::uint8_t(std::lround(std::clamp(v, 0.0, 1.0) * 255)); };
          return Color{byte(rgb->Red()), byte(rgb->Green()), byte(rgb->Blue())};
        }
      }
    }
  }
  return std::nullopt;
}

// Lapin's export names each product by its element's id, name and IFC class, and colours each solid.
bool fromLapin(const std::string& path) {
  std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
  std::string head(1024, '\0');
  f.read(head.data(), std::streamsize(head.size()));
  head.resize(std::size_t(f.gcount()));
  return head.find("Lapin STEP export") != std::string::npos;
}

ImportReport addElements(Document& doc, STEPControl_Reader& r, const std::string& layerName) {
  const auto model = r.StepModel();
  const auto process = r.WS()->TransferReader()->TransientProcess();
  std::map<const Standard_Transient*, Color> colours;  // by the item coloured
  for (int i = 1; i <= model->NbEntities(); ++i)
    if (const auto styled = Handle(StepVisual_StyledItem)::DownCast(model->Value(i)); !styled.IsNull() && !styled->Item().IsNull())
      if (const auto colour = styleColour(styled)) colours.emplace(styled->Item().get(), *colour);

  struct About {
    std::string element, name, cls;
    std::optional<Color> colour;
  };
  std::map<const void*, About> about;  // by the solid made
  for (int i = 1; i <= model->NbEntities(); ++i) {
    const auto link = Handle(StepShape_ShapeDefinitionRepresentation)::DownCast(model->Value(i));
    if (link.IsNull() || link->UsedRepresentation().IsNull()) continue;
    const auto property = link->Definition().PropertyDefinition();
    if (property.IsNull()) continue;
    const auto definition = property->Definition().ProductDefinition();
    if (definition.IsNull() || definition->Formation().IsNull() || definition->Formation()->OfProduct().IsNull()) continue;
    const auto product = definition->Formation()->OfProduct();
    const auto representation = link->UsedRepresentation();
    for (int k = 1; k <= representation->NbItems(); ++k) {
      const auto item = representation->ItemsValue(k);
      const TopoDS_Shape made = TransferBRep::ShapeResult(process, item);
      if (made.IsNull()) continue;
      About a{stepText(product->Id()), stepText(product->Name()), stepText(product->Description()), std::nullopt};
      if (const auto c = colours.find(item.get()); c != colours.end()) a.colour = c->second;
      for (auto& solid : children(made)) about.emplace(solid.TShape().get(), a);
    }
  }

  ImportReport rep;
  Transaction tx(doc, "Import");
  LayerId layer = doc.addLayer(layerName);
  rep.layers = 1;
  for (auto& s : children(r.OneShape())) {
    Object o;
    o.shape = s;
    o.names = nameFresh(s, nextTag("step"));
    o.layer = layer;
    if (const auto a = about.find(s.TShape().get()); a != about.end()) {
      o.name = a->second.name;
      o.color = a->second.colour;
      o.userText[bim::kViewElementKey] = a->second.element;
      o.userText[bim::kViewClassKey] = a->second.cls;
    }
    doc.add(std::move(o));
    rep.objects++;
  }
  return rep;
}

}  // namespace

// STEP and IGES keep their settings for the whole program, and a file may be written beside the window: one at a time.
static std::mutex& exchange() {
  static std::mutex m;
  return m;
}

ImportReport importStep(Document& doc, const std::string& path) {
  const std::lock_guard<std::mutex> alone(exchange());
  STEPControl_Reader r;
  if (r.ReadFile(path.c_str()) != IFSelect_RetDone) throw std::runtime_error("could not read STEP file " + path);
  r.TransferRoots();
  std::string base = path.substr(path.find_last_of("/\\") + 1);
  if (fromLapin(path)) return addElements(doc, r, base);
  return addShapes(doc, r.OneShape(), base, "step");
}

ImportReport importIges(Document& doc, const std::string& path) {
  const std::lock_guard<std::mutex> alone(exchange());
  IGESControl_Reader r;
  if (r.ReadFile(path.c_str()) != IFSelect_RetDone) throw std::runtime_error("could not read IGES file " + path);
  const auto& notes = doc.state().notes;
  auto said = [&](const char* k, const char* v) { auto it = notes.find(k); return it != notes.end() && it->second == v; };
  Interface_Static::SetIVal("read.iges.onlyvisible", said("iges.hidden", "No") ? 1 : 0);   // IgesImportOptions
  const std::string base = path.substr(path.find_last_of("/\\") + 1);
  if (said("iges.levels", "Yes")) {
    // Each level on a layer of its own.
    Transaction tx(doc, "Import");
    ImportReport all;
    std::map<int, LayerId> at;
    for (int i = 1, n = r.NbRootsForTransfer(); i <= n; ++i) {
      const auto e = Handle(IGESData_IGESEntity)::DownCast(r.RootForTransfer(i));
      const int level = e.IsNull() ? 0 : e->Level();
      r.ClearShapes();
      if (!r.TransferOneRoot(i) || r.NbShapes() == 0) continue;
      if (!at.count(level)) at[level] = doc.addLayer(base + " level " + std::to_string(level)), ++all.layers;
      for (auto& s : children(r.OneShape())) {
        Object o;
        o.shape = s, o.names = nameFresh(s, nextTag("iges")), o.layer = at[level];
        doc.add(std::move(o)), ++all.objects;
      }
    }
    return all;
  }
  r.TransferRoots();
  return addShapes(doc, r.OneShape(), base, "iges");
}

// STEP and IGES hold surfaces only.
static void withoutMeshes(std::vector<ObjectPtr>& objs, const char* what) {
  std::erase_if(objs, [](auto& o) { return o->kind() == GeomKind::Mesh; });
  if (objs.empty()) throw std::runtime_error(std::string("meshes cannot go into ") + what + "; use STL, OBJ or 3DM, or MeshToNURB first");
}

// Steel is shown as triangles. STEP and IGES get its exact solids, made from the numbers: members and
// plates with their true holes, and the bolts. A weld has no body of its own there and a joint's mark is
// not a part, so both stay out; grids and construction lines go as the lines they are.
static void withExactSteel(std::vector<ObjectPtr>& objs) {
  work::Job* job = work::current();
  std::vector<ObjectId> failed(objs.size(), 0);
  inParallel(objs.size(), [&](std::size_t i) {
    const steel::Entity* e = objs[i]->steel.get();
    if (!e || (job && job->cancelled())) return;
    if (e->as<steel::WeldData>() || e->as<steel::JointData>()) {
      objs[i] = nullptr;
    } else if (e->as<steel::PartData>() || e->as<steel::BoltData>()) {
      auto solid = std::make_shared<Object>(*objs[i]);
      solid->shape = steel::exactShape(*e, objs[i]->shape);
      if (solid->shape.IsNull() && !objs[i]->shape.IsNull()) failed[i] = objs[i]->id;
      objs[i] = solid->shape.IsNull() ? nullptr : ObjectPtr(solid);
    }
  });
  work::check();
  // A part that is on the screen is never left out of the file without a word.
  for (ObjectId id : failed)
    if (id) throw std::runtime_error("could not make the exact solid of steel object #" + std::to_string(id) + "; hide it or leave it out to export the rest");
  objs.erase(std::remove(objs.begin(), objs.end(), nullptr), objs.end());
}

void exportStep(const Document& doc, const std::string& path, const ExportOptions& opt) {
  auto objs = exportObjects(doc, opt);
  withExactSteel(objs);
  if (objs.empty()) throw std::runtime_error("nothing to export");
  withoutMeshes(objs, "STEP");
  const std::lock_guard<std::mutex> alone(exchange());
  STEPControl_Writer w;
  Interface_Static::SetCVal("write.step.unit", "MM");
  Interface_Static::SetCVal("write.step.schema", "AP214IS");
  if (std::any_of(objs.begin(), objs.end(), [](const ObjectPtr& o) { return o->steel != nullptr; })) {
    // Steel repeats itself: as one assembly, a part or bolt that stands in a thousand places is written once.
    // Without this 200 bolted joints took 100 MB and 1 GB of memory to write.
    TopoDS_Compound all;
    BRep_Builder build;
    build.MakeCompound(all);
    for (auto& o : objs) build.Add(all, o->shape);
    struct Assembly {  // the setting is the whole program's: put back whatever happens
      int before = Interface_Static::IVal("write.step.assembly");
      Assembly() { Interface_Static::SetIVal("write.step.assembly", 1); }
      ~Assembly() { Interface_Static::SetIVal("write.step.assembly", before); }
    } const assembly;
    const auto done = w.Transfer(all, STEPControl_AsIs, true, work::Progress().range());
    work::check();
    if (done != IFSelect_RetDone) throw std::runtime_error("could not convert the model to STEP");
  } else {
    // The writer looks through all it holds after each object, unless told not to: with many objects that
    // took longer and longer. Once, after the last, is enough.
    for (std::size_t i = 0; i < objs.size(); ++i) {
      work::check();
      if (w.Transfer(objs[i]->shape, STEPControl_AsIs, i + 1 == objs.size()) != IFSelect_RetDone)
        throw std::runtime_error("could not convert object #" + std::to_string(objs[i]->id) + " to STEP");
    }
  }
  if (w.Write(path.c_str()) != IFSelect_RetDone) throw std::runtime_error("could not write " + path);
}

void exportIges(const Document& doc, const std::string& path, const ExportOptions& opt) {
  auto objs = exportObjects(doc, opt);
  withExactSteel(objs);
  if (objs.empty()) throw std::runtime_error("nothing to export");
  withoutMeshes(objs, "IGES");
  const std::lock_guard<std::mutex> alone(exchange());
  IGESControl_Controller::Init();
  IGESControl_Writer w("MM", 1);  // 1 = B-rep faces
  for (auto& o : objs) work::check(), w.AddShape(o->shape);
  w.ComputeModel();
  if (!w.Write(path.c_str())) throw std::runtime_error("could not write " + path);
}

// ---- 2D: DXF and SVG ---------------------------------------------------------------------

namespace {

struct Seg2 {
  enum Kind { Polyline, Circle, Arc } kind = Polyline;
  std::vector<Vec3> pts;   // polyline points
  Vec3 center;
  double radius = 0, a0 = 0, a1 = 0;  // degrees, counter-clockwise
  std::string layer;
  std::string linetype;
  Color color;
};

struct Text2 {
  Vec3 p;               // centre of the baseline, XY
  double angleDeg = 0;  // reading direction, counter-clockwise from +X
  double height = 3.5;
  std::string text, layer;
  Color color;
};

std::vector<Text2> texts2D(const Document& doc, const ExportOptions& opt) {
  std::vector<Text2> out;
  for (auto& o : exportObjects(doc, opt)) {
    if (!o->annotation || o->annotation->display.empty()) continue;
    const auto& a = *o->annotation;
    for (auto& r : a.runs) {
      Text2 t;
      Vec3 c = r.at - r.dir * (annotation::textWidth(a, r.text, r.look) * r.height * 0.5 * r.align);
      t.p = {c.x, c.y, 0};
      t.angleDeg = std::atan2(r.dir.y, r.dir.x) * 180 / M_PI;
      t.height = r.height;
      t.text = r.text;
      t.layer = doc.layer(o->layer) ? doc.layerPath(o->layer) : "0";
      t.color = doc.displayColor(*o);
      out.push_back(std::move(t));
    }
  }
  return out;
}

std::string replaceAll(std::string s, const std::string& a, const std::string& b) {
  for (std::size_t pos = 0; (pos = s.find(a, pos)) != std::string::npos; pos += b.size()) s.replace(pos, a.size(), b);
  return s;
}

// Break every edge into DXF-friendly pieces, projected to XY.
std::vector<Seg2> flatten2D(const Document& doc, const ExportOptions& opt) {
  std::vector<Seg2> out;
  for (auto& o : exportObjects(doc, opt)) {
    std::string layer = doc.layer(o->layer) ? doc.layerPath(o->layer) : "0";
    std::string lt = o->drafting ? o->drafting->linetype : "ByLayer";
    Color col = doc.displayColor(*o);
    for (TopExp_Explorer e(o->shape, TopAbs_EDGE); e.More(); e.Next()) {
      const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
      if (BRep_Tool::Degenerated(edge)) continue;
      BRepAdaptor_Curve c(edge);
      Seg2 s;
      s.layer = layer;
      s.linetype = lt;
      s.color = col;
      if (c.GetType() == GeomAbs_Circle && std::abs(c.Circle().Axis().Direction().Z()) > 1 - 1e-9) {
        gp_Circ ci = c.Circle();
        s.center = {ci.Location().X(), ci.Location().Y(), 0};
        s.radius = ci.Radius();
        double f = c.FirstParameter(), l = c.LastParameter();
        if (std::abs(l - f - 2 * M_PI) < 1e-9) {
          s.kind = Seg2::Circle;
        } else {
          s.kind = Seg2::Arc;
          gp_Pnt p0 = c.Value(f), p1 = c.Value(l);
          double a0 = std::atan2(p0.Y() - s.center.y, p0.X() - s.center.x) * 180 / M_PI;
          double a1 = std::atan2(p1.Y() - s.center.y, p1.X() - s.center.x) * 180 / M_PI;
          // DXF arcs run counter-clockwise; a circle whose axis points down runs the other way.
          bool ccw = ci.Axis().Direction().Z() > 0;
          s.a0 = ccw ? a0 : a1;
          s.a1 = ccw ? a1 : a0;
        }
      } else {
        for (const gp_Pnt& p : occ::pointsAlong(c, opt.curveTolerance)) s.pts.push_back({p.X(), p.Y(), 0});
        if (s.pts.size() < 2) continue;
      }
      out.push_back(std::move(s));
    }
    if (o->annotation)  // arrowheads as outlines
      for (auto& f : o->annotation->fills) {
        if (f.mask) continue;
        Seg2 s;
        s.layer = layer, s.linetype = "Continuous", s.color = col;
        for (auto& q : f.loop) s.pts.push_back({q.x, q.y, 0});
        s.pts.push_back(s.pts.front());
        out.push_back(std::move(s));
      }
  }
  return out;
}

int aciColor(const Color& c) {
  // Nearest of the basic AutoCAD colour indices; 7 = black/white.
  struct E { int i; int r, g, b; };
  static const E t[] = {{1, 255, 0, 0}, {2, 255, 255, 0}, {3, 0, 255, 0}, {4, 0, 255, 255}, {5, 0, 0, 255},
                        {6, 255, 0, 255}, {7, 0, 0, 0}, {8, 128, 128, 128}, {9, 192, 192, 192}};
  int best = 7;
  long long bd = 1LL << 40;  // long is 32 bits on Windows
  for (auto& e : t) {
    long long d = (long long)(e.r - c.r) * (e.r - c.r) + (long long)(e.g - c.g) * (e.g - c.g) + (long long)(e.b - c.b) * (e.b - c.b);
    if (d < bd) bd = d, best = e.i;
  }
  return best;
}

std::string dxfLinetype(const std::string& lt) {
  if (lt == "Hidden" || lt == "Dashed") return "HIDDEN";
  if (lt == "Center") return "CENTER";
  return "BYLAYER";
}

}  // namespace

void exportDxf(const Document& doc, const std::string& path, const ExportOptions& opt) {
  auto segs = flatten2D(doc, opt);
  std::ostringstream o;
  o.precision(9);
  auto g = [&](int code, const auto& v) { o << code << "\n" << v << "\n"; };
  g(0, "SECTION");
  g(2, "HEADER");
  g(9, "$ACADVER");
  g(1, "AC1009");
  g(9, "$INSUNITS");
  g(70, 4);  // millimetres
  g(0, "ENDSEC");
  // Tables: line types and layers.
  g(0, "SECTION");
  g(2, "TABLES");
  g(0, "TABLE");
  g(2, "LTYPE");
  g(70, 3);
  for (auto [name, desc, n, pat] : std::vector<std::tuple<const char*, const char*, int, std::vector<double>>>{
           {"CONTINUOUS", "Solid line", 0, {}}, {"HIDDEN", "Hidden __ __ __", 2, {3.0, -1.5}},
           {"CENTER", "Center ____ _ ____", 4, {12.0, -3.0, 3.0, -3.0}}}) {
    g(0, "LTYPE");
    g(2, name);
    g(70, 0);
    g(3, desc);
    g(72, 65);
    g(73, n);
    double total = 0;
    for (double d : pat) total += std::abs(d);
    g(40, total);
    for (double d : pat) g(49, d);
  }
  g(0, "ENDTAB");
  g(0, "TABLE");
  g(2, "LAYER");
  std::vector<const Layer*> layers;
  for (auto& l : doc.state().layers) layers.push_back(&l);
  g(70, int(layers.size()));
  for (auto* l : layers) {
    g(0, "LAYER");
    g(2, doc.layerPath(l->id));
    g(70, 0);
    g(62, doc.layerLook(l->id, {}).visible ? aciColor(l->color) : -aciColor(l->color));
    g(6, "CONTINUOUS");
  }
  g(0, "ENDTAB");
  g(0, "ENDSEC");
  g(0, "SECTION");
  g(2, "ENTITIES");
  for (auto& s : segs) {
    auto common = [&](const char* type) {
      g(0, type);
      g(8, s.layer);
      std::string lt = dxfLinetype(s.linetype);
      if (lt != "BYLAYER") g(6, lt);
    };
    switch (s.kind) {
      case Seg2::Circle:
        common("CIRCLE");
        g(10, s.center.x);
        g(20, s.center.y);
        g(30, 0.0);
        g(40, s.radius);
        break;
      case Seg2::Arc:
        common("ARC");
        g(10, s.center.x);
        g(20, s.center.y);
        g(30, 0.0);
        g(40, s.radius);
        g(50, s.a0);
        g(51, s.a1);
        break;
      case Seg2::Polyline:
        if (s.pts.size() == 2) {
          common("LINE");
          g(10, s.pts[0].x);
          g(20, s.pts[0].y);
          g(30, 0.0);
          g(11, s.pts[1].x);
          g(21, s.pts[1].y);
          g(31, 0.0);
        } else {
          common("POLYLINE");
          g(66, 1);
          g(10, 0.0);
          g(20, 0.0);
          g(30, 0.0);
          g(70, 0);
          for (auto& p : s.pts) {
            g(0, "VERTEX");
            g(8, s.layer);
            g(10, p.x);
            g(20, p.y);
            g(30, 0.0);
          }
          g(0, "SEQEND");
          g(8, s.layer);
        }
        break;
    }
  }
  for (auto& t : texts2D(doc, opt)) {
    // R12 text uses %%c for the diameter sign and %%d for degrees.
    std::string txt = replaceAll(replaceAll(t.text, "\xC3\x98", "%%c"), "\xC2\xB0", "%%d");
    g(0, "TEXT");
    g(8, t.layer);
    g(10, t.p.x);
    g(20, t.p.y);
    g(30, 0.0);
    g(40, t.height);
    g(1, txt);
    g(50, t.angleDeg);
    g(72, 1);  // centred on the alignment point
    g(11, t.p.x);
    g(21, t.p.y);
    g(31, 0.0);
  }
  g(0, "ENDSEC");
  g(0, "EOF");
  writeAll(path, o.str());
}

void exportSvg(const Document& doc, const std::string& path, const ExportOptions& opt) {
  auto segs = flatten2D(doc, opt);
  auto texts = texts2D(doc, opt);
  BBox b;
  for (auto& t : texts) b.add(t.p);
  for (auto& s : segs) {
    if (s.kind == Seg2::Polyline)
      for (auto& p : s.pts) b.add(p);
    else {
      b.add(s.center - Vec3{s.radius, s.radius, 0});
      b.add(s.center + Vec3{s.radius, s.radius, 0});
    }
  }
  if (!b.valid()) b.add({0, 0, 0}), b.add({100, 100, 0});
  double m = std::max(1.0, b.diagonal() * 0.02);
  double w = b.size().x + 2 * m, h = b.size().y + 2 * m;
  std::ostringstream o;
  o.precision(9);
  // Millimetre units; y flipped so the drawing reads like the Top view.
  o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << w << "mm\" height=\"" << h << "mm\" viewBox=\"0 0 " << w
    << ' ' << h << "\">\n<g fill=\"none\" stroke-width=\"" << std::max(0.1, b.diagonal() * 0.001)
    << "\" transform=\"translate(" << m - b.min.x << ',' << h - m + b.min.y << ") scale(1,-1)\">\n";
  for (auto& s : segs) {
    std::string stroke = s.color.toHex();
    std::string dash = (s.linetype == "Hidden" || s.linetype == "Dashed") ? " stroke-dasharray=\"3 1.5\"" : "";
    if (s.kind == Seg2::Circle) {
      o << "<circle cx=\"" << s.center.x << "\" cy=\"" << s.center.y << "\" r=\"" << s.radius << "\" stroke=\"" << stroke
        << '"' << dash << "/>\n";
    } else if (s.kind == Seg2::Arc) {
      double a0 = s.a0 * M_PI / 180, a1 = s.a1 * M_PI / 180;
      double sweep = s.a1 - s.a0;
      while (sweep < 0) sweep += 360;
      o << "<path d=\"M" << s.center.x + s.radius * std::cos(a0) << ',' << s.center.y + s.radius * std::sin(a0) << " A"
        << s.radius << ',' << s.radius << " 0 " << (sweep > 180 ? 1 : 0) << " 1 " << s.center.x + s.radius * std::cos(a1)
        << ',' << s.center.y + s.radius * std::sin(a1) << "\" stroke=\"" << stroke << '"' << dash << "/>\n";
    } else {
      o << "<polyline points=\"";
      for (auto& p : s.pts) o << p.x << ',' << p.y << ' ';
      o << "\" stroke=\"" << stroke << '"' << dash << "/>\n";
    }
  }
  o << "</g>\n";
  // Text outside the flipped group so it reads the right way up.
  for (auto& t : texts) {
    double x = t.p.x + m - b.min.x, y = h - m + b.min.y - t.p.y;
    std::string txt = replaceAll(replaceAll(replaceAll(t.text, "&", "&amp;"), "<", "&lt;"), ">", "&gt;");
    o << "<text x=\"" << x << "\" y=\"" << y << "\" font-size=\"" << t.height
      << "\" font-family=\"sans-serif\" text-anchor=\"middle\" fill=\"" << t.color.toHex() << "\" transform=\"rotate("
      << -t.angleDeg << ' ' << x << ' ' << y << ")\">" << txt << "</text>\n";
  }
  o << "</svg>\n";
  writeAll(path, o.str());
}

}  // namespace ak::io

namespace ak::texjson {
std::string shapeText(const TopoDS_Shape& s) { return io::shapeToText(s); }
TopoDS_Shape textShape(const std::string& t) { return io::shapeFromText(t); }
}  // namespace ak::texjson
