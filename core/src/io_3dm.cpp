// Reading and writing Rhino .3dm files through openNURBS (MIT).
//
// Import:  every curve becomes an exact B-spline (lines, arcs and polylines stay
//          exact); every NURBS surface and trimmed polysurface is rebuilt in
//          OpenCASCADE from its surface and its trim curves (p-curves), then
//          sewn and closed into a solid when it is watertight.
// Export:  shapes are converted to NURBS (BRepBuilderAPI_NurbsConvert), and each
//          face, loop, trim, edge and vertex is written to an ON_Brep with its
//          tolerance, so Rhino reads them as proper trimmed polysurfaces.
#include <akriti/units.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#if AKRITI_HAVE_3DM

#include "io_3dm_notes.hpp"
#include "io_3dm_plot.hpp"
#include "io_3dm_light.hpp"
#include "io_3dm_render.hpp"
#include <akriti/mapping.hpp>
#include "io_3dm_subd.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <stb_image.h>
#include <stb_image_write.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#include "opennurbs_public.h"

#include "on_convert.hpp"

#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <cstdlib>
#include <map>
#include <memory>
#include <akriti/blocks.hpp>
#include <functional>
#include <set>
#include <stdexcept>

namespace ak::io {

namespace {

constexpr int kRhino7 = 70;  // the version written: Rhino 7 and everything newer opens it

// Soft creases are new in Rhino 8's files and an older one drops them, so a model that has any is written as that.
int fileVersion(const Document& doc) {
  auto soft = [](const ObjectPtr& o) { return o->subd && std::any_of(o->subd->cage.crease.begin(), o->subd->cage.crease.end(), [](auto& c) { return c.second < kSharp; }); };
  for (auto& [id, o] : doc.state().objects)
    if (soft(o)) return 80;
  for (auto& b : doc.state().blocks)
    if (std::any_of(b->objects.begin(), b->objects.end(), soft)) return 80;
  return kRhino7;
}

std::string utf8(const ON_wString& w) {
  ON_String s(w);
  return s.Array() ? std::string(s.Array()) : std::string();
}

ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }
std::string uuidText(const ON_UUID& id) {
  char b[64];
  return ON_UuidToString(id, b);
}

// ---- openNURBS -> OpenCASCADE -------------------------------------------------------------

}  // namespace

bool has3dmSupport() { return true; }

static ImportReport importModel(Document& doc, const ONX_Model& model);
static void fillModel(ONX_Model& model, const Document& doc, const ExportOptions& opt);

ImportReport import3dm(Document& doc, const std::string& path) {
  ONX_Model model;
  ON_wString errs;
  ON_TextLog log(errs);
  if (!model.Read(path.c_str(), &log)) throw std::runtime_error("could not read " + path + ": " + utf8(errs));
  return importModel(doc, model);
}

ImportReport rescue3dm(Document& doc, const std::string& path) {
  ONX_Model model;
  ON_wString errs;
  ON_TextLog log(errs);
  const bool whole = model.Read(path.c_str(), &log);
  ImportReport rep = importModel(doc, model);
  if (!whole) rep.warnings.push_back("the file is damaged; this is what could be read");
  return rep;
}

ImportReport import3dmBytes(Document& doc, const std::vector<std::uint8_t>& bytes) {
  ONX_Model model;
  ON_wString errs;
  ON_TextLog log(errs);
  ON_Read3dmBufferArchive archive(bytes.size(), bytes.data(), false, 0, 0);
  if (!model.Read(archive, &log)) throw std::runtime_error("could not read the geometry: " + utf8(errs));
  return importModel(doc, model);
}

static ImportReport importModel(Document& doc, const ONX_Model& model) {
  ImportReport rep;
  double scale = ON::UnitScale(model.m_settings.m_ModelUnitsAndTolerances.m_unit_system, ON::LengthUnitSystem::Millimeters);
  if (!(scale > 0)) scale = 1.0;
  double tol = model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance * scale;

  Transaction tx(doc, "Import 3dm");
  const bool first = doc.objectCount() == 0;
  plot3dm::Reader plot(model, doc, scale);  // layers, linetypes, section styles and pages
  rep.layers = plot.layers();
  notes3dm::Reader notes(model, doc, scale, [&](int i) { return plot.hatchName(i); });  // text, dimensions, hatches
  render3dm::Reader looks(model, doc, scale);  // materials, pictures and texture mapping

  std::map<int, std::string> groupNames;
  {
    ONX_ModelComponentIterator git(model, ON_ModelComponent::Type::Group);
    for (const ON_ModelComponent* mc = git.FirstComponent(); mc; mc = git.NextComponent())
      if (const ON_Group* g = ON_Group::Cast(mc)) {
        std::string nm = utf8(g->Name());
        groupNames[g->Index()] = nm.empty() ? "Group" + std::to_string(g->Index() + 1) : nm;
      }
  }
  // Blocks: their numbers here, and which objects of the file are parts of one.
  std::map<std::string, int> blockIds;
  std::set<std::string> inBlocks;
  std::vector<const ON_InstanceDefinition*> definitions;
  {
    int id = 0;
    for (auto& b : doc.state().blocks) id = std::max(id, b->id);
    ONX_ModelComponentIterator dit(model, ON_ModelComponent::Type::InstanceDefinition);
    for (const ON_ModelComponent* mc = dit.FirstComponent(); mc; mc = dit.NextComponent())
      if (auto* d = ON_InstanceDefinition::Cast(mc)) {
        definitions.push_back(d);
        blockIds[uuidText(d->Id())] = ++id;
        for (int i = 0; i < d->InstanceGeometryIdList().Count(); ++i) inBlocks.insert(uuidText(d->InstanceGeometryIdList()[i]));
      }
  }
  std::map<std::string, Object> parts;                                      // members, by their id in the file
  std::vector<std::pair<Object, const ON_3dmObjectAttributes*>> blockUses;  // added last, when the blocks are known
  // The geometry of every object, converted on all cores before anything is added.
  std::vector<on3::Source> geometry;
  {
    ONX_ModelComponentIterator all(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* mc = all.FirstComponent(); mc; mc = all.NextComponent())
      if (auto* mg = ON_ModelGeometryComponent::Cast(mc); mg && mg->Geometry(nullptr))
        geometry.push_back({mg->Geometry(nullptr), plot.scaleOf(mg->Attributes(nullptr))});  // page units on layouts
  }
  const std::vector<on3::Converted> converted = on3::convertAll(geometry, tol);
  std::size_t next = 0;
  ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
  for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
    const ON_ModelGeometryComponent* mg = ON_ModelGeometryComponent::Cast(mc);
    if (!mg) continue;
    const ON_Geometry* g = mg->Geometry(nullptr);
    const ON_3dmObjectAttributes* a = mg->Attributes(nullptr);
    if (!g) continue;
    const on3::Converted& cv = converted[next++];
    if (plot.object(*g, a)) {  // details and clipping planes
      rep.objects++;
      continue;
    }
    Object o;
    const auto* ref = ON_InstanceRef::Cast(g);
    if (ref) {
      auto at = blockIds.find(uuidText(ref->m_instance_definition_uuid));
      if (at == blockIds.end()) {
        rep.skipped++;
        continue;
      }
      BlockRef r;
      r.block = at->second;
      const double k = plot.scaleOf(a);
      for (int i = 0; i < 3; ++i)
        for (int c = 0; c < 4; ++c) r.at[std::size_t(i * 4 + c)] = ref->m_xform.m_xform[i][c] * (c == 3 ? k : 1);
      o.block = r;
    }
    bool note = false;
    if (!ref) try {
      note = notes.object(*g, a, plot.scaleOf(a), o);
    } catch (const std::exception& e) {
      rep.warnings.push_back(std::string("object skipped: ") + e.what());
      rep.skipped++;
      continue;
    }
    const TopoDS_Shape& shape = note ? o.shape.get() : cv.shape;
    const int problems = note ? 0 : cv.notes;
    if (!note && !ref && !cv.error.empty()) rep.warnings.push_back("object skipped: " + cv.error);
    bool soft = false;
    if (const auto* sd = !ref && !note ? ON_SubD::Cast(g) : nullptr) try {
        if (auto s = subd3dm::read(*sd, plot.scaleOf(a))) o = subd::object(std::move(*s), "3dm"), soft = true;
      } catch (const std::exception& e) {
        rep.warnings.push_back(std::string("a SubD was skipped: ") + e.what());
      }
    if (shape.IsNull() && !note && !ref && !soft) {
      rep.skipped++;
      continue;
    }
    if (problems && !ref) rep.warnings.push_back(std::to_string(problems) + " damaged part(s) in one object as saved in the file; Check shows it");
    if (!note && !ref && !soft) {
      o.shape = shape;
      o.names = nameFresh(shape, nextTag("3dm"));
    }
    if (a) {
      o.name = utf8(a->m_name);
      plot.attributes(*a, o);
      if (ref) looks.instance(*a, o);
      else looks.object(*a, *g, o);
      if (a->ColorSource() == ON::color_from_object)
        o.color = Color{(std::uint8_t)a->m_color.Red(), (std::uint8_t)a->m_color.Green(), (std::uint8_t)a->m_color.Blue(), 255};
      ON_ClassArray<ON_UserString> us;
      a->GetUserStrings(us);
      for (int i = 0; i < us.Count(); ++i)
        if (utf8(us[i].m_key) == "AkritiIsocurves") o.isocurves = std::clamp(std::atoi(utf8(us[i].m_string_value).c_str()), 0, 50);
        else if (utf8(us[i].m_key) == "AkritiDisplayQuality") o.displayQuality = utf8(us[i].m_string_value);
        else if (utf8(us[i].m_key) != "Akriti" && utf8(us[i].m_key) != "AkritiByLayer") o.userText[utf8(us[i].m_key)] = utf8(us[i].m_string_value);
      o.castsShadows = a->m_rendering_attributes.m_bCastsShadows;
      o.receivesShadows = a->m_rendering_attributes.m_bReceivesShadows;
      ON_SimpleArray<int> gl;
      a->GetGroupList(gl);
      for (int i = 0; i < gl.Count(); ++i)
        if (groupNames.count(gl[i])) o.groups.push_back(groupNames[gl[i]]);
      if (a->Mode() == ON::hidden_object) o.hidden = 1;
      else if (a->Mode() == ON::locked_object) o.locked = 1;
    }
    if (a && a->m_object_decoration != ON::no_object_decoration && !note) {
      CurveArrows arrows;
      if (a->m_object_decoration & ON::start_arrowhead) arrows.start = "Triangle";
      if (a->m_object_decoration & ON::end_arrowhead) arrows.end = "Triangle";
      if (!o.drafting) o.drafting.emplace();
      o.drafting->arrows = arrows;
    }
    if (a && (a->Mode() == ON::idef_object || inBlocks.count(uuidText(a->m_uuid)))) {
      o.space = 0, o.hidden = o.locked = 0;
      mapping::follow(o);   // the document does this for what is in the model
      parts[uuidText(a->m_uuid)] = std::move(o);
      continue;
    }
    if (ref) {
      blockUses.push_back({std::move(o), a});
      continue;
    }
    const ObjectId added = doc.add(std::move(o));
    plot.added(a, added);
    notes.added(a, added);
    rep.objects++;
  }
  // Lights are kept apart from the rest in the file.
  int lamps = 0;
  {
    ONX_ModelComponentIterator lit(model, ON_ModelComponent::Type::RenderLight);
    for (const ON_ModelComponent* mc = lit.FirstComponent(); mc; mc = lit.NextComponent()) {
      const auto* mg = ON_ModelGeometryComponent::Cast(mc);
      const auto* l = mg ? ON_Light::Cast(mg->Geometry(nullptr)) : nullptr;
      const ON_3dmObjectAttributes* a = mg ? mg->Attributes(nullptr) : nullptr;
      if (!l) continue;
      Object o;
      if (!light3dm::read(*l, a, plot.scaleOf(a), o)) {
        rep.skipped++;
        continue;
      }
      o.name = utf8(a && a->m_name.IsNotEmpty() ? a->m_name : l->LightName());
      if (a) {
        plot.attributes(*a, o);
        if (a->Mode() == ON::hidden_object) o.hidden = 1;
        else if (a->Mode() == ON::locked_object) o.locked = 1;
      }
      const ObjectId added = doc.add(std::move(o));
      plot.added(a, added), notes.added(a, added);
      rep.objects++, ++lamps;
    }
  }
  if (first) light3dm::readSettings(model, doc, scale, lamps > 0);
  if (!definitions.empty()) {
    std::vector<BlockPtr> fresh;
    for (auto* d : definitions) {
      auto b = std::make_shared<BlockDef>();
      b->id = blockIds[uuidText(d->Id())];
      b->name = utf8(d->Name()), b->description = utf8(d->Description()), b->url = utf8(d->URL());
      if (b->name.empty()) b->name = "Block " + std::to_string(b->id);
      std::string name = b->name;
      auto taken = [&](const std::string& n) { return blocks::find(doc, n) || std::any_of(fresh.begin(), fresh.end(), [&](auto& f) { return f->name == n; }); };
      for (int i = 2; taken(name); ++i) name = b->name + " " + std::to_string(i);
      b->name = name;
      for (int i = 0; i < d->InstanceGeometryIdList().Count(); ++i)
        if (auto it = parts.find(uuidText(d->InstanceGeometryIdList()[i])); it != parts.end()) b->objects.push_back(std::make_shared<const Object>(it->second));
      fresh.push_back(b);
    }
    doc.editState("Import 3dm", [&](Document::State& s) { s.blocks.insert(s.blocks.end(), fresh.begin(), fresh.end()); });
    for (auto& [o, a] : blockUses) {
      try {
        o.shape = blocks::use(doc, o.block->block, o.block->at).shape;
      } catch (const std::exception&) {
        rep.skipped++;   // an empty block
        continue;
      }
      const ObjectId added = doc.add(std::move(o));
      plot.added(a, added);
      notes.added(a, added);
      rep.objects++;
    }
  }
  plot.finish();
  notes.finish();
  if (rep.skipped) rep.warnings.push_back(std::to_string(rep.skipped) + " object(s) of types " AK_APP_NAME " does not read yet (point clouds and the like) were skipped");
  looks.rest();
  for (auto& w : looks.said()) rep.warnings.push_back(w);
  return rep;
}

void export3dm(const Document& doc, const std::string& path, const ExportOptions& opt) {
  ONX_Model model;
  fillModel(model, doc, opt);
  ON_wString errs;
  ON_TextLog log(errs);
  if (!model.Write(path.c_str(), fileVersion(doc), &log)) throw std::runtime_error("could not write " + path + ": " + utf8(errs));
}

namespace {
constexpr const char* kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Text as "<length>:<zlib, in base64>": the user text of a .3dm holds only text.
std::string pack(const std::string& s) {
  int len = 0;
  unsigned char* z = stbi_zlib_compress(reinterpret_cast<unsigned char*>(const_cast<char*>(s.data())), int(s.size()), &len, 6);
  if (!z) throw std::runtime_error("out of memory");
  std::string out = std::to_string(s.size()) + ":";
  out.reserve(out.size() + (std::size_t(len) + 2) / 3 * 4);
  for (int i = 0; i < len; i += 3) {
    const int n = std::min(3, len - i);
    std::uint32_t v = 0;
    for (int k = 0; k < 3; ++k) v = v << 8 | (k < n ? z[i + k] : 0);
    for (int k = 0; k < 4; ++k) out += k <= n ? kBase64[v >> (18 - 6 * k) & 63] : '=';
  }
  STBIW_FREE(z);
  return out;
}
std::optional<std::string> unpack(const std::string& s) {
  const auto colon = s.find(':');
  if (colon == std::string::npos) return std::nullopt;
  const long long size = std::atoll(s.c_str());
  if (size < 0 || size > 0x7ffffff0) return std::nullopt;
  std::string z;
  std::uint32_t v = 0;
  int bits = 0;
  for (std::size_t i = colon + 1; i < s.size(); ++i) {
    const char* at = s[i] ? std::strchr(kBase64, s[i]) : nullptr;
    if (!at) continue;
    v = v << 6 | std::uint32_t(at - kBase64);
    bits += 6;
    if (bits >= 8) bits -= 8, z += char(v >> bits & 255);
  }
  std::string out(std::size_t(size), '\0');
  if (size && stbi_zlib_decode_buffer(out.data(), int(size), z.data(), int(z.size())) != int(size)) return std::nullopt;
  return out;
}

// Which geometry is in the file: it changes when anything was moved, added or taken away.
std::string fingerprint(const ONX_Model& model) {
  std::uint64_t sum = 0;
  int count = 0;
  ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
  for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
    const auto* g = ON_ModelGeometryComponent::Cast(c);
    if (!g || !g->Geometry(nullptr)) continue;
    const ON_BoundingBox b = g->Geometry(nullptr)->BoundingBox();
    std::uint64_t h = 1469598103934665603ull;
    const ON_UUID id = c->Id();
    auto mix = [&](const void* p, std::size_t n) {
      for (std::size_t i = 0; i < n; ++i) h = (h ^ static_cast<const unsigned char*>(p)[i]) * 1099511628211ull;
    };
    mix(&id, sizeof id);
    for (int k = 0; k < 3; ++k)
      for (double x : {b.m_min[k], b.m_max[k]}) {
        const long long q = std::isfinite(x) && std::fabs(x) < 1e15 ? std::llround(x * 100) : 0;
        mix(&q, sizeof q);
      }
    sum += h;
    ++count;
  }
  return std::to_string(count) + ":" + std::to_string(sum);
}
constexpr const wchar_t* kWriters[] = {L"" AK_APP_NAME, L"Shilpi", L"Akriti"};  // and the names before the renames
}  // namespace

void save3dm(const Document& doc, const std::string& path, const std::map<std::string, std::string>& extras) {
  ONX_Model model;
  ExportOptions all;
  all.visibleOnly = false;
  if (doc.state().units == LengthUnit::Millimetre) fillModel(model, doc, all);
  else {  // written in mm, like the other formats, so it opens at its real size
    Document mm;
    units::copyInMm(doc, mm);
    fillModel(model, mm, all);
  }
  for (auto& [k, v] : extras) model.SetDocumentUserString(wide("Akriti." + k).Array(), wide(pack(v)).Array());
  // The fingerprint is taken from the file as Rhino and Akriti read it, not as it was built.
  auto write = [&] {
    ON_wString errs;
    ON_TextLog log(errs);
    if (!model.Write(path.c_str(), fileVersion(doc), &log)) throw std::runtime_error("could not write " + path + ": " + utf8(errs));
  };
  write();
  ONX_Model back;
  if (!back.Read(path.c_str())) throw std::runtime_error("could not read back " + path);
  model.SetDocumentUserString(L"Akriti.geometry", wide(fingerprint(back)).Array());
  write();
}

std::map<std::string, std::string> read3dmExtras(const std::string& path) {
  ONX_Model model;
  if (!model.Read(path.c_str())) return {};
  const ON_wString& writer = model.m_properties.m_Application.m_application_name;
  if (std::none_of(std::begin(kWriters), std::end(kWriters), [&](const wchar_t* w) { return writer == w; })) return {};
  ON_wString print;
  if (!model.GetDocumentUserString(L"Akriti.geometry", print) || utf8(print) != fingerprint(model)) return {};
  std::map<std::string, std::string> out;
  ON_ClassArray<ON_UserString> all;
  model.GetDocumentUserStrings(all);
  for (int i = 0; i < all.Count(); ++i) {
    const std::string key = utf8(all[i].m_key);
    if (key.rfind("Akriti.", 0) != 0 || key == "Akriti.geometry") continue;
    if (auto v = unpack(utf8(all[i].m_string_value))) out[key.substr(7)] = std::move(*v);
  }
  return out;
}

std::vector<std::uint8_t> export3dmBytes(const Document& doc, const ExportOptions& opt, int version) {
  ONX_Model model;
  fillModel(model, doc, opt);
  ON_wString errs;
  ON_TextLog log(errs);
  ON_Write3dmBufferArchive archive(0, 0, version ? version * 10 : 0, ON::Version());
  if (!model.Write(archive, version, &log)) throw std::runtime_error("could not pack the geometry: " + utf8(errs));
  auto* b = static_cast<const std::uint8_t*>(archive.Buffer());
  return {b, b + archive.SizeOfArchive()};
}

static void fillModel(ONX_Model& model, const Document& doc, const ExportOptions& opt) {
  model.m_settings.m_ModelUnitsAndTolerances.m_unit_system = ON_UnitSystem(ON::LengthUnitSystem::Millimeters);
  model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance = doc.state().absoluteTolerance;
  model.m_properties.m_Application.m_application_name = L"" AK_APP_NAME;
  model.m_properties.m_Application.m_application_details = L"Open-source CAD (OpenCASCADE + openNURBS)";

  render3dm::Writer looks(model, doc, !opt.selectedOnly);  // materials, pictures and texture mapping
  const plot3dm::Writer plot(model, doc, !opt.selectedOnly);  // layers, linetypes, section styles and pages
  notes3dm::Writer notes(model, doc, [&](const std::string& h) { return plot.hatchIndex(h); });  // text, dimensions, hatches

  if (!opt.selectedOnly) light3dm::writeSettings(model, doc);

  std::map<std::string, int> groupIndex;
  for (auto& [id, o] : doc.state().objects)
    for (auto& g : o->groups)
      if (!groupIndex.count(g)) {
        ON_Group grp;
        grp.SetName(wide(g).Array());
        auto ref = model.AddModelComponent(grp, true);
        if (const ON_Group* added = ON_Group::Cast(ref.ModelComponent())) groupIndex[g] = added->Index();
      }

  int written = 0;
  std::string problems;
  ExportOptions whole = opt;
  whole.keepBlocks = true;
  auto objects = exportObjects(doc, whole);
  for (auto& o : plot.pageObjects()) objects.push_back(o);
  std::map<int, ON_UUID> blockIds;
  // Writes one object; member: as part of a block. Gives the ids it got in the file.
  auto put = [&](const ObjectPtr& o, bool member) {
    std::vector<ON_UUID> ids;
    auto* attr = new ON_3dmObjectAttributes();
    std::vector<ON_Object*> more;         // a table is several objects
    ON_Object* geom = plot.geometry(*o);  // details and clipping planes
    if (!geom && o->block) {
      if (auto at = blockIds.find(o->block->block); at != blockIds.end()) {
        auto* ref = new ON_InstanceRef();
        ref->m_instance_definition_uuid = at->second;
        ref->m_xform = ON_Xform::IdentityTransformation;
        for (int i = 0; i < 3; ++i)
          for (int c = 0; c < 4; ++c) ref->m_xform.m_xform[i][c] = o->block->at[std::size_t(i * 4 + c)];
        const BBox b = geom::boundingBox(o->shape);
        if (b.valid()) ref->m_bbox = ON_BoundingBox(ON_3dPoint(b.min.x, b.min.y, b.min.z), ON_3dPoint(b.max.x, b.max.y, b.max.z));
        geom = ref;
      }
    }
    if (!geom && o->subd) geom = subd3dm::write(o->subd->cage);
    if (!geom && o->light) geom = light3dm::write(*o, *attr);
    if (!geom) geom = notes.geometry(*o, *attr, more);
    if (!geom) switch (o->kind()) {
      case GeomKind::Point: {
        TopExp_Explorer e(o->shape, TopAbs_VERTEX);
        gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(e.Current()));
        geom = new ON_Point(ON_3dPoint(p.X(), p.Y(), p.Z()));
        break;
      }
      case GeomKind::Curve:
        try {
          geom = on3::shapeToCurve(o->shape);
        } catch (const Standard_Failure&) {
          geom = nullptr;
        }
        break;
      case GeomKind::Surface:
      case GeomKind::PolySurface:
      case GeomKind::Solid: {
        std::string why;
        try {
          geom = on3::shapeToBrep(o->shape, why);
        } catch (const Standard_Failure& e) {
          why = std::string("a surface could not be written: ") + e.GetMessageString();
          geom = nullptr;
        }
        if (!why.empty()) problems = why;
        if (std::getenv("AKRITI_DEBUG_3DM")) std::fprintf(stderr, "export #%d: %s%s\n", int(o->id), geom ? "ok" : "FAILED ", why.c_str());
        break;
      }
      case GeomKind::Mesh:
        geom = on3::shapeToMesh(o->shape);
        break;
      default:
        break;
    }
    if (!geom) {
      delete attr;
      return ids;
    }
    if (member) ON_CreateUuid(attr->m_uuid);
    else attr->m_uuid = notes.uuid(o->id);
    attr->m_layer_index = plot.layerIndex(o->layer);
    attr->m_name = wide(o->name);
    if (o->color) {
      attr->SetColorSource(ON::color_from_object);
      attr->m_color = ON_Color(o->color->r, o->color->g, o->color->b);
    }
    for (auto& [k, v] : o->userText) attr->SetUserString(wide(k).Array(), wide(v).Array());
    for (auto& g : o->groups)
      if (groupIndex.count(g)) attr->AddToGroup(groupIndex[g]);
    if (member) attr->SetMode(ON::idef_object);
    else if (o->hidden) attr->SetMode(ON::hidden_object);
    else if (o->locked) attr->SetMode(ON::locked_object);
    if (o->bim) {
      attr->SetUserString(L"IfcClass", wide(o->bim->ifcClass).Array());
      if (!o->bim->level.empty()) attr->SetUserString(L"Level", wide(o->bim->level).Array());
      if (!o->bim->material.empty()) attr->SetUserString(L"Material", wide(o->bim->material).Array());
    }
    plot.attributes(*o, *attr);
    attr->m_rendering_attributes.m_bCastsShadows = o->castsShadows;
    attr->m_rendering_attributes.m_bReceivesShadows = o->receivesShadows;
    // Rhino's wires are only shown by Akriti where Akriti was asked to, so a file from Rhino looks as before.
    if (o->isocurves > 0) {
      attr->m_wire_density = o->isocurves;
      attr->SetUserString(L"AkritiIsocurves", wide(std::to_string(o->isocurves)).Array());
    }
    if (!o->displayQuality.empty()) attr->SetUserString(L"AkritiDisplayQuality", wide(o->displayQuality).Array());
    looks.object(*o, *attr, geom);
    for (auto* g : more) {
      auto* part = new ON_3dmObjectAttributes(*attr);
      if (member) ON_CreateUuid(part->m_uuid), ids.push_back(part->m_uuid);
      else part->m_uuid = ON_nil_uuid;
      model.AddManagedModelGeometryComponent(g, part);
    }
    ids.push_back(attr->m_uuid);
    model.AddManagedModelGeometryComponent(geom, attr);
    ++written;
    return ids;
  };
  // Blocks first, those inside others before them.
  std::set<int> wanted;
  std::function<void(const Object&)> want = [&](const Object& o) {
    if (!o.block || !wanted.insert(o.block->block).second) return;
    if (auto b = blocks::find(doc, o.block->block))
      for (auto& m : b->objects) want(*m);
  };
  for (auto& o : objects) want(*o);
  if (!opt.selectedOnly)
    for (auto& b : doc.state().blocks) {
      wanted.insert(b->id);
      for (auto& m : b->objects) want(*m);
    }
  std::function<void(int)> putBlock = [&](int id) {
    auto b = blocks::find(doc, id);
    if (!b || blockIds.count(id)) return;
    for (auto& m : b->objects)
      if (m->block) putBlock(m->block->block);
    ON_InstanceDefinition d;
    d.SetName(wide(b->name).Array());
    d.SetDescription(wide(b->description).Array());
    d.SetURL(wide(b->url).Array());
    d.SetUnitSystem(ON::LengthUnitSystem::Millimeters);
    d.SetInstanceDefinitionType(ON_InstanceDefinition::IDEF_UPDATE_TYPE::Static);
    ON_SimpleArray<ON_UUID> list;
    for (auto& m : b->objects)
      for (auto& u : put(m, true)) list.Append(u);
    d.SetInstanceGeometryIdList(list);
    auto ref = model.AddModelComponent(d, true);
    if (auto* added = ref.ModelComponent()) blockIds[id] = added->Id();
  };
  for (int id : wanted) putBlock(id);
  for (auto& o : objects) put(o, false);
}

}  // namespace ak::io

#else  // no openNURBS in this build

namespace ak::io {
bool has3dmSupport() { return false; }
ImportReport import3dm(Document&, const std::string&) {
  throw std::runtime_error("this build was made without .3dm support");
}
void export3dm(const Document&, const std::string&, const ExportOptions&) {
  throw std::runtime_error("this build was made without .3dm support");
}
ImportReport rescue3dm(Document& d, const std::string& p) { return import3dm(d, p); }
void save3dm(const Document&, const std::string&, const std::map<std::string, std::string>&) {
  throw std::runtime_error("this build was made without .3dm support");
}
std::map<std::string, std::string> read3dmExtras(const std::string&) { return {}; }
ImportReport import3dmBytes(Document&, const std::vector<std::uint8_t>&) {
  throw std::runtime_error("this build was made without .3dm support");
}
std::vector<std::uint8_t> export3dmBytes(const Document&, const ExportOptions&, int) {
  throw std::runtime_error("this build was made without .3dm support");
}
}  // namespace ak::io

#endif
