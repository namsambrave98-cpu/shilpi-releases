// Reading and writing Rhino .3dm files through openNURBS (MIT).
//
// Import:  lines, arcs, circles and polylines stay what they are; every other curve
//          becomes the same B-spline (degree, control points, knots, weights,
//          periodic or not). Breps keep their own faces, edges, seams and poles;
//          nothing is sewn or refitted.
// Export:  the other way round. Planes, cylinders, cones, spheres, tori, revolutions
//          and extrusions are written as openNURBS's own surfaces of that kind.
// The geometry is in on_convert_in.cpp and on_convert_out.cpp; this file handles the
// rest of the file: layers, groups, names, attributes.
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>

#if AKRITI_HAVE_3DM

#include "opennurbs_public.h"

#include "on_convert.hpp"

#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

namespace ak::io {

namespace {

std::string utf8(const ON_wString& w) {
  ON_String s(w);
  return s.Array() ? std::string(s.Array()) : std::string();
}

ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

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
  std::map<int, LayerId> layerMap;
  ONX_ModelComponentIterator lit(model, ON_ModelComponent::Type::Layer);
  for (const ON_ModelComponent* mc = lit.FirstComponent(); mc; mc = lit.NextComponent()) {
    const ON_Layer* l = ON_Layer::Cast(mc);
    if (!l) continue;
    ON_Color c = l->Color();
    std::string name = utf8(l->Name());
    // Rhino nests layers; keep the full path so names stay unique.
    ON_UUID parent = l->ParentLayerId();
    while (ON_UuidIsNotNil(parent)) {
      const ON_Layer* p = ON_Layer::Cast(model.ComponentFromId(ON_ModelComponent::Type::Layer, parent).ModelComponent());
      if (!p) break;
      name = utf8(p->Name()) + "::" + name;
      parent = p->ParentLayerId();
    }
    LayerId id = doc.addLayer(name, Color{(std::uint8_t)c.Red(), (std::uint8_t)c.Green(), (std::uint8_t)c.Blue(), 255});
    Layer lay = *doc.layer(id);
    lay.visible = l->IsVisible();
    lay.locked = l->IsLocked();
    doc.setLayer(lay);
    layerMap[l->Index()] = id;
    rep.layers++;
  }

  std::map<int, std::string> groupNames;
  {
    ONX_ModelComponentIterator git(model, ON_ModelComponent::Type::Group);
    for (const ON_ModelComponent* mc = git.FirstComponent(); mc; mc = git.NextComponent())
      if (const ON_Group* g = ON_Group::Cast(mc)) {
        std::string nm = utf8(g->Name());
        groupNames[g->Index()] = nm.empty() ? "Group" + std::to_string(g->Index() + 1) : nm;
      }
  }
  // The geometry of every object, converted on all cores before anything is added.
  std::vector<const ON_Geometry*> geometry;
  {
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent())
      if (auto* mg = ON_ModelGeometryComponent::Cast(mc); mg && mg->Geometry(nullptr)) geometry.push_back(mg->Geometry(nullptr));
  }
  const std::vector<on3::Converted> converted = on3::convertAll(geometry, scale, tol);
  std::size_t next = 0;
  ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
  for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
    const ON_ModelGeometryComponent* mg = ON_ModelGeometryComponent::Cast(mc);
    if (!mg) continue;
    const ON_Geometry* g = mg->Geometry(nullptr);
    const ON_3dmObjectAttributes* a = mg->Attributes(nullptr);
    if (!g) continue;
    const on3::Converted& cv = converted[next++];
    const TopoDS_Shape& shape = cv.shape;
    const int problems = cv.notes;
    if (!cv.error.empty()) rep.warnings.push_back("object skipped: " + cv.error);
    if (shape.IsNull()) {
      rep.skipped++;
      continue;
    }
    if (problems) rep.warnings.push_back(std::to_string(problems) + " damaged part(s) in one object as saved in the file; Check shows it");
    Object o;
    o.shape = shape;
    o.names = nameFresh(shape, nextTag("3dm"));
    if (a) {
      o.name = utf8(a->m_name);
      auto lm = layerMap.find(a->m_layer_index);
      o.layer = lm != layerMap.end() ? lm->second : doc.state().currentLayer;
      if (a->ColorSource() == ON::color_from_object)
        o.color = Color{(std::uint8_t)a->m_color.Red(), (std::uint8_t)a->m_color.Green(), (std::uint8_t)a->m_color.Blue(), 255};
      ON_ClassArray<ON_UserString> us;
      a->GetUserStrings(us);
      for (int i = 0; i < us.Count(); ++i) o.userText[utf8(us[i].m_key)] = utf8(us[i].m_string_value);
      ON_SimpleArray<int> gl;
      a->GetGroupList(gl);
      for (int i = 0; i < gl.Count(); ++i)
        if (groupNames.count(gl[i])) o.groups.push_back(groupNames[gl[i]]);
      if (a->Mode() == ON::hidden_object) o.hidden = 1;
      else if (a->Mode() == ON::locked_object) o.locked = 1;
    }
    doc.add(std::move(o));
    rep.objects++;
  }
  if (rep.skipped) rep.warnings.push_back(std::to_string(rep.skipped) + " object(s) of types Akriti does not read yet (meshes, SubD, annotations) were skipped");
  return rep;
}

void export3dm(const Document& doc, const std::string& path, const ExportOptions& opt) {
  ONX_Model model;
  fillModel(model, doc, opt);
  ON_wString errs;
  ON_TextLog log(errs);
  if (!model.Write(path.c_str(), 0, &log)) throw std::runtime_error("could not write " + path + ": " + utf8(errs));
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
  model.m_properties.m_Application.m_application_name = L"Akriti";
  model.m_properties.m_Application.m_application_details = L"Open-source CAD (OpenCASCADE + openNURBS)";

  std::map<LayerId, int> layerIndex;
  for (auto& l : doc.state().layers) {
    ON_Layer layer;
    layer.SetName(wide(l.name).Array());
    layer.SetColor(ON_Color(l.color.r, l.color.g, l.color.b));
    layer.SetVisible(l.visible);
    layer.SetLocked(l.locked);
    auto ref = model.AddModelComponent(layer, true);
    const ON_Layer* added = ON_Layer::Cast(ref.ModelComponent());
    if (added) layerIndex[l.id] = added->Index();
  }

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
  for (auto& o : exportObjects(doc, opt)) {
    ON_Object* geom = nullptr;
    switch (o->kind()) {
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
      default:
        break;
    }
    if (!geom) continue;
    auto* attr = new ON_3dmObjectAttributes();
    attr->m_layer_index = layerIndex.count(o->layer) ? layerIndex[o->layer] : 0;
    attr->m_name = wide(o->name);
    if (o->color) {
      attr->SetColorSource(ON::color_from_object);
      attr->m_color = ON_Color(o->color->r, o->color->g, o->color->b);
    }
    for (auto& [k, v] : o->userText) attr->SetUserString(wide(k).Array(), wide(v).Array());
    for (auto& g : o->groups)
      if (groupIndex.count(g)) attr->AddToGroup(groupIndex[g]);
    if (o->hidden) attr->SetMode(ON::hidden_object);
    else if (o->locked) attr->SetMode(ON::locked_object);
    if (o->bim) {
      attr->SetUserString(L"IfcClass", wide(o->bim->ifcClass).Array());
      if (!o->bim->level.empty()) attr->SetUserString(L"Level", wide(o->bim->level).Array());
      if (!o->bim->material.empty()) attr->SetUserString(L"Material", wide(o->bim->material).Array());
    }
    model.AddManagedModelGeometryComponent(geom, attr);
    ++written;
  }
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
ImportReport import3dmBytes(Document&, const std::vector<std::uint8_t>&) {
  throw std::runtime_error("this build was made without .3dm support");
}
std::vector<std::uint8_t> export3dmBytes(const Document&, const ExportOptions&, int) {
  throw std::runtime_error("this build was made without .3dm support");
}
}  // namespace ak::io

#endif
