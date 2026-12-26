#include <akriti/bim_view.hpp>

#include <akriti/io.hpp>
#include <akriti/naming.hpp>
#include <akriti/units.hpp>

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>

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

  if (solids) showPlans(doc, all, storeys, [&](const TopoDS_Shape& edge, LayerId layer) { put(edge, "plan", layer); });
  return solids;
}

}  // namespace ak::bim
