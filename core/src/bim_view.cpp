#include <akriti/bim_view.hpp>

#include <akriti/io.hpp>
#include <akriti/naming.hpp>
#include <akriti/units.hpp>

#include <BRepAlgoAPI_Section.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>

namespace ak::bim {

int showModel(Document& doc, const std::string& stepPath, const std::vector<Storey>& storeys) {
  Document scratch;
  scratch.setUnits(doc.state().units);  // so the millimetre file arrives at its real size
  if (!stepPath.empty()) io::importFile(scratch, stepPath);

  Transaction tx(doc, "BIM view");
  std::vector<ObjectId> old;
  for (auto& [id, o] : doc.state().objects)
    if (o->userText.count(kViewKey)) old.push_back(id);
  for (auto id : old) doc.remove(id);

  TopoDS_Compound all;
  BRep_Builder build;
  build.MakeCompound(all);
  auto put = [&](const TopoDS_Shape& shape, const std::string& name, LayerId layer) {
    Object o;
    o.shape = shape;
    o.names = nameFresh(shape, nextTag("bim"));
    o.name = name;
    o.layer = layer;
    o.locked = 1;
    o.userText[kViewKey] = "1";
    doc.add(std::move(o));
  };
  int solids = 0;
  if (scratch.objectCount()) {
    const LayerId layer = doc.addLayer("BIM");
    for (auto& [id, o] : scratch.state().objects) {
      put(o->shape, o->name, layer);
      build.Add(all, o->shape);
      ++solids;
    }
  }

  std::vector<Storey> up = storeys;
  std::sort(up.begin(), up.end(), [](auto& a, auto& b) { return a.elevation < b.elevation; });
  const double mm = units::mm(doc);
  bool lowest = true;
  for (auto& s : up) {
    if (!solids) break;
    const double cut = 1200.0 / mm;
    BRepAlgoAPI_Section section(all, gp_Pln(gp_Pnt(0, 0, s.elevation / mm + cut), gp_Dir(0, 0, 1)));
    section.Build();
    if (!section.IsDone()) continue;
    gp_Trsf down;
    down.SetTranslation(gp_Vec(0, 0, -cut));
    const TopoDS_Shape lines = BRepBuilderAPI_Transform(section.Shape(), down, true).Shape();
    LayerId layer = 0;
    bool any = false;
    for (TopExp_Explorer e(lines, TopAbs_EDGE); e.More(); e.Next()) {
      if (!any) layer = doc.addLayer("BIM plan::" + (s.name.empty() ? std::string("Storey") : s.name)), any = true;
      put(e.Current(), "plan", layer);
    }
    if (!any) continue;
    if (const Layer* l = doc.layer(layer)) {
      Layer changed = *l;
      changed.visible = lowest;
      doc.setLayer(changed);
    }
    lowest = false;
  }
  return solids;
}

}  // namespace ak::bim
