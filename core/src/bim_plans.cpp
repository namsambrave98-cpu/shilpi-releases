// The plans of the BIM model: each storey cut 1200 mm above its floor, the lines drawn at the floor.
#include <akriti/bim_view.hpp>

#include <akriti/units.hpp>

#include <BRepAlgoAPI_Section.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>

namespace ak::bim {

void showPlans(Document& doc, const TopoDS_Shape& all, const std::vector<Storey>& storeys,
               const std::function<void(const TopoDS_Shape&, LayerId)>& put) {
  std::vector<Storey> up = storeys;
  std::sort(up.begin(), up.end(), [](auto& a, auto& b) { return a.elevation < b.elevation; });
  const double mm = units::mm(doc);
  bool lowest = true;
  for (auto& s : up) {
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
      put(e.Current(), layer);
    }
    if (!any) continue;
    if (const Layer* l = doc.layer(layer)) {
      Layer changed = *l;
      changed.visible = lowest;
      doc.setLayer(changed);
    }
    lowest = false;
  }
}

}  // namespace ak::bim
