#include "io_3dm_plot.hpp"

#if AKRITI_HAVE_3DM

#include "plot_json.hpp"

#include <akriti/clipping.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/materials.hpp>
#include <akriti/sections.hpp>

#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <set>

namespace ak::plot3dm {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr const wchar_t* kDocKey = L"akriti.plot";       // what .3dm has no place for: layer states and scales
constexpr const wchar_t* kDetailKey = L"akriti.detail";  // a detail's display mode when Rhino has none like it

constexpr const char* kSystemHatches[] = {"Solid", "Hatch1", "Hatch2", "Hatch3", "HatchDash", "Grid", "Grid60", "Plus", "Squares"};

std::string utf8(const ON_wString& w) {
  ON_String s(w);
  return s.Array() ? std::string(s.Array()) : std::string();
}
ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }
Color color(const ON_Color& c) { return Color{std::uint8_t(c.Red()), std::uint8_t(c.Green()), std::uint8_t(c.Blue()), 255}; }
ON_Color color(const Color& c) { return ON_Color(c.r, c.g, c.b); }
bool isSet(const ON_Color& c) { return c != ON_Color::UnsetColor; }
Vec3 vec(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }
Vec3 vec(const ON_3dVector& p) { return {p.x, p.y, p.z}; }
ON_3dPoint pnt(const Vec3& v) { return ON_3dPoint(v.x, v.y, v.z); }
ON_3dVector dir(const Vec3& v) { return ON_3dVector(v.x, v.y, v.z); }
// Rhino: 0 = default, -1 = no print; anything below 0 counts as no print.
double widthIn(double w) { return w < 0 || w != w ? kNoPrint : w; }

struct UuidLess {
  bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
};

const std::pair<const char*, const ON_UUID*> kDisplays[] = {
    {"Wireframe", &ON_StandardDisplayModeId::Wireframe}, {"Technical", &ON_StandardDisplayModeId::Technical},
    {"Shaded", &ON_StandardDisplayModeId::Shaded},       {"Ghosted", &ON_StandardDisplayModeId::Ghosted},
    {"Rendered", &ON_StandardDisplayModeId::Rendered},   {"Hidden", &ON_StandardDisplayModeId::Technical}};

// Corners run clockwise about the surface's normal when `turned`.
TopoDS_Shape rectangle(const ON_PlaneSurface& s, double scale, bool turned) {
  ON_Interval u = s.Extents(0), v = s.Extents(1);
  auto at = [&](double a, double b) {
    ON_3dPoint p = s.m_plane.PointAt(a, b) * scale;
    return gp_Pnt(p.x, p.y, p.z);
  };
  gp_Pnt b = at(u[1], v[0]), d = at(u[0], v[1]);
  if (turned) std::swap(b, d);
  return BRepBuilderAPI_MakePolygon(at(u[0], v[0]), b, at(u[1], v[1]), d, true).Wire();
}

std::vector<Vec3> corners(const TopoDS_Shape& s) {
  std::vector<Vec3> out;
  for (TopExp_Explorer e(s, TopAbs_VERTEX); e.More(); e.Next()) {
    gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(e.Current()));
    out.push_back({p.X(), p.Y(), p.Z()});
  }
  return out;
}

}  // namespace

// ================================================================ reading

struct Reader::Impl {
  const ONX_Model& model;
  Document& doc;
  double scale, pageScale = 1;
  Impl(const ONX_Model& m, Document& d, double s) : model(m), doc(d), scale(s) {}
  int count = 0;
  std::map<int, LayerId> layers;
  std::map<int, std::string> linetypes, hatches;
  std::map<ON_UUID, LayoutId, UuidLess> pages;       // by the page's viewport
  struct Detail {
    ObjectId id;
    ON_UUID viewport, object;
  };
  std::vector<Detail> details;
  std::map<ON_UUID, std::vector<ObjectId>, UuidLess> hiddenIn;
  struct Clip {
    ObjectId id;
    std::set<ON_UUID, UuidLess> views, objects;
  };
  std::vector<Clip> clips;
  std::map<ON_UUID, ObjectId, UuidLess> objects;     // by Rhino's id, for the lists of clipping planes

  // The model views of the file, by which of our four they are.
  std::map<ON_UUID, int, UuidLess> panes() const {
    std::map<ON_UUID, int, UuidLess> out;
    const auto& vs = model.m_settings.m_views;
    for (int i = 0; i < vs.Count(); ++i) {
      if (vs[i].m_view_type != ON::model_view_type) continue;
      const ON_3dVector d = vs[i].m_vp.CameraDirection().UnitVector();
      int at = 3;
      if (!vs[i].m_vp.IsPerspectiveProjection()) at = std::abs(d.z) > 0.999 ? 0 : std::abs(d.y) > 0.999 ? 1 : std::abs(d.x) > 0.999 ? 2 : 3;
      out[vs[i].m_vp.ViewportId()] = at;
    }
    return out;
  }

  template <class T>
  void each(ON_ModelComponent::Type type, const std::function<void(const T&)>& f) const {
    ONX_ModelComponentIterator it(model, type);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent())
      if (const T* t = T::Cast(c)) f(*t);
  }

  void tables() {
    // Rhino's own linetypes and patterns have fixed negative numbers and are often not in the file's table.
    const char* lt[] = {"Hidden", "Dashed", "DashDot", "Center", "Border", "Dots"};
    for (int i = 0; i < 6; ++i) linetypes[-4 - i] = lt[i];
    for (int i = 0; i < 9; ++i) hatches[-1 - i] = kSystemHatches[i];
    each<ON_Linetype>(ON_ModelComponent::Type::LinePattern, [&](const ON_Linetype& l) {
      Linetype t;
      t.name = utf8(l.Name());
      if (t.name.empty()) t.name = "Linetype " + std::to_string(l.Index());
      // Rhino's segments may start with a gap or have two lines in a row; ours go dash, gap, dash, gap.
      for (int i = 0; i < l.SegmentCount(); ++i) {
        auto s = l.Segment(i);
        bool line = s.m_seg_type == ON_LinetypeSegment::eSegType::stLine;
        bool wantLine = t.dashes.size() % 2 == 0;
        if (line == wantLine) t.dashes.push_back(s.m_length);
        else if (t.dashes.empty()) t.dashes = {0, s.m_length};
        else t.dashes.back() += s.m_length;
      }
      if (t.dashes.size() % 2) t.dashes.push_back(0);
      if (t.length() <= 0 || t.dashes.size() < 2 || (t.dashes.size() == 2 && t.dashes[1] == 0)) t.dashes.clear();
      if (t.dashes.empty()) {
        linetypes[l.Index()] = kContinuous;
        return;
      }
      const std::string base = t.name;
      for (int n = 2;; ++n) {
        const Linetype* have = doc.linetype(t.name);
        if (!have) break;
        if (have->dashes == t.dashes) {
          linetypes[l.Index()] = have->name;
          return;
        }
        t.name = base + " " + std::to_string(n);
      }
      doc.editState("Import 3dm", [&](Document::State& s) { s.linetypes.push_back(t); });
      linetypes[l.Index()] = t.name;
    });
    each<ON_HatchPattern>(ON_ModelComponent::Type::HatchPattern, [&](const ON_HatchPattern& h) {
      HatchPattern p;
      p.name = utf8(h.Name());
      if (p.name.empty()) p.name = "Hatch " + std::to_string(h.Index());
      p.solid = h.FillType() == ON_HatchPattern::HatchFillType::Solid;
      auto us = h.PatternUnitSystem();
      double k = us == ON::LengthUnitSystem::None || us == ON::LengthUnitSystem::Unset
                     ? 1 : ON::UnitScale(us, ON::LengthUnitSystem::Millimeters);
      if (!(k > 0)) k = 1;
      for (int i = 0; i < h.HatchLineCount(); ++i) {
        const ON_HatchLine& l = *h.HatchLine(i);
        HatchLine hl;
        hl.angleDeg = l.AngleDegrees();
        hl.baseX = l.Base().x * k, hl.baseY = l.Base().y * k;
        hl.offsetX = l.Offset().x * k, hl.offsetY = l.Offset().y * k;
        std::vector<double> given;
        for (int d = 0; d < l.DashCount(); ++d) given.push_back(l.Dash(d) * k);
        double lead = 0;
        auto dashes = hatching::strokes(given, lead);
        if (!dashes) continue;
        hl.dashes = *dashes, hl.baseX += lead * std::cos(hl.angleDeg * kPi / 180), hl.baseY += lead * std::sin(hl.angleDeg * kPi / 180);
        p.lines.push_back(hl);
      }
      auto alike = [](const HatchPattern& a, const HatchPattern& b) {
        if (a.solid != b.solid || a.lines.size() != b.lines.size()) return false;
        for (std::size_t i = 0; i < a.lines.size(); ++i) {
          auto &x = a.lines[i], &y = b.lines[i];
          if (std::abs(x.angleDeg - y.angleDeg) + std::abs(x.offsetY - y.offsetY) + std::abs(x.offsetX - y.offsetX) > 1e-3 ||
              x.dashes.size() != y.dashes.size())
            return false;
        }
        return true;
      };
      const std::string base = p.name;
      for (int n = 2;; ++n) {
        const HatchPattern* have = doc.hatch(p.name);
        if (!have) break;
        if (alike(*have, p)) {
          hatches[h.Index()] = have->name;
          return;
        }
        p.name = base + " " + std::to_string(n);
      }
      if (!p.solid && p.lines.empty()) return;
      doc.editState("Import 3dm", [&](Document::State& s) { s.hatches.push_back(p); });
      hatches[h.Index()] = p.name;
    });
  }

  std::string linetype(int index) const {
    auto it = linetypes.find(index);
    return it == linetypes.end() ? kContinuous : it->second;
  }

  SectionStyle section(const ON_SectionStyle& s) const {
    SectionStyle o;
    auto opt = [](const ON_Color& print, const ON_Color& view) -> std::optional<Color> {
      if (isSet(view)) return color(view);
      if (isSet(print)) return color(print);
      return std::nullopt;
    };
    if (auto it = hatches.find(s.HatchIndex()); it != hatches.end()) o.hatch = it->second;
    o.hatchScale = s.HatchScale() > 0 ? s.HatchScale() : 1;
    o.hatchAngle = s.HatchRotation() * 180 / kPi;
    o.hatchColor = opt(s.HatchColor(true), s.HatchColor(false));
    o.background = SectionStyle::Background(std::clamp(int(s.BackgroundFillMode()), 0, 2));
    o.backgroundColor = opt(s.BackgroundFillColor(true), s.BackgroundFillColor(false));
    o.boundary = s.BoundaryVisible();
    o.boundaryWidthScale = s.BoundaryWidthScale();
    o.boundaryColor = opt(s.BoundaryColor(true), s.BoundaryColor(false));
    if (s.BoundaryLinetypeIndex() >= 0) o.boundaryLinetype = linetype(s.BoundaryLinetypeIndex());
    o.fillOpen = s.SectionFillRule() == ON::SectionFillRule::ClosedCurves;
    return o;
  }
  // Our own fill rule is the other way round by default, so only a style that is set at all comes in.
  template <class T>
  std::optional<SectionStyle> sectionOf(const T& from) const {
    if (const ON_SectionStyle* c = from.CustomSectionStyle()) return section(*c);
    if (int i = from.SectionStyleIndex(); i >= 0)
      if (auto* s = ON_SectionStyle::Cast(model.ComponentFromIndex(ON_ModelComponent::Type::SectionStyle, i).ModelComponent()))
        return section(*s);
    return std::nullopt;
  }

  void layerTable() {
    const bool fresh = doc.objectCount() == 0;
    std::map<ON_UUID, LayerId, UuidLess> done;
    std::vector<const ON_Layer*> all;
    each<ON_Layer>(ON_ModelComponent::Type::Layer, [&](const ON_Layer& l) { all.push_back(&l); });
    std::function<LayerId(const ON_Layer&, int)> bring = [&](const ON_Layer& l, int depth) -> LayerId {
      if (auto it = done.find(l.Id()); it != done.end()) return it->second;
      LayerId parent = kNoLayer;
      if (ON_UUID up = l.ParentLayerId(); ON_UuidIsNotNil(up) && depth < 64)
        if (auto* p = ON_Layer::Cast(model.ComponentFromId(ON_ModelComponent::Type::Layer, up).ModelComponent()); p && p != &l)
          parent = bring(*p, depth + 1);
      std::string name = utf8(l.Name());
      if (name.empty()) name = "Layer";
      LayerId id = kNoLayer;
      for (auto& x : doc.state().layers)
        if (x.parent == parent && x.name == name) id = x.id;
      // Layers that are there already keep their settings, unless the document is new.
      const bool made = id == kNoLayer;
      if (made) id = ak::layers::create(doc, parent, name, color(l.Color()));
      if (made || fresh) {
        Layer s = *doc.layer(id);
        s.color = color(l.Color());
        s.visible = l.PersistentVisibility();
        s.locked = l.PersistentLocking();
        s.expanded = l.m_bExpanded;
        s.linetype = linetype(l.LinetypeIndex());
        ON_Color pc = l.PlotColor();
        s.printColor = isSet(pc) ? color(pc) : s.color;
        s.printWidth = widthIn(l.PlotWeight());
        s.section = sectionOf(l);
        s.modelOn = l.ModelIsVisible();
        s.newDetailOn = l.PerViewportIsVisibleInNewDetails();
        if (int m = l.RenderMaterialIndex(); m >= 0)
          if (auto* mat = ON_Material::Cast(model.MaterialFromIndex(m).ModelComponent())) s.material = utf8(mat->Name());
        doc.setLayer(s);
      }
      ++count;
      layers[l.Index()] = id;
      return done[l.Id()] = id;
    };
    // In the table's order, which is the order the panel shows.
    for (auto* l : all) bring(*l, 0);
    if (fresh) {
      const ON_Layer* cur = ON_Layer::Cast(model.LayerFromIndex(model.m_settings.CurrentLayerIndex()).ModelComponent());
      if (auto* byId = ON_Layer::Cast(model.ComponentFromId(ON_ModelComponent::Type::Layer, model.m_settings.CurrentLayerId()).ModelComponent()))
        cur = byId;
      if (cur && layers.count(cur->Index())) doc.setCurrentLayer(layers[cur->Index()]);
    }
  }

  void pageTable() {
    pageScale = ON::UnitScale(model.m_settings.m_PageUnitsAndTolerances.m_unit_system, ON::LengthUnitSystem::Millimeters);
    if (!(pageScale > 0)) pageScale = 1;
    std::vector<const ON_3dmView*> v;
    for (int i = 0; i < model.m_settings.m_views.Count(); ++i)
      if (model.m_settings.m_views[i].m_view_type == ON::page_view_type) v.push_back(&model.m_settings.m_views[i]);
    std::stable_sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->m_page_settings.m_page_number < b->m_page_settings.m_page_number; });
    for (auto* view : v) {
      const ON_3dmPageSettings& s = view->m_page_settings;
      Layout l;
      l.name = layouts::freeName(doc, utf8(view->m_name));
      if (s.m_width_mm > 0 && s.m_height_mm > 0) l.width = s.m_width_mm, l.height = s.m_height_mm;
      l.marginLeft = std::max(0.0, s.m_left_margin_mm), l.marginRight = std::max(0.0, s.m_right_margin_mm);
      l.marginTop = std::max(0.0, s.m_top_margin_mm), l.marginBottom = std::max(0.0, s.m_bottom_margin_mm);
      l.printer = utf8(s.m_printer_name);
      ON_ClassArray<ON_UserString> words;      // Rhino keeps a layout's text on its viewport
      view->m_vp.GetUserStrings(words);
      for (int i = 0; i < words.Count(); ++i) l.userText[utf8(words[i].m_key)] = utf8(words[i].m_string_value);
      doc.editState("Import 3dm", [&](Document::State& st) {
        l.id = 1;
        for (auto& x : st.layouts) l.id = std::max(l.id, x.id + 1);
        st.layouts.push_back(l);
      });
      pages[view->m_vp.ViewportId()] = l.id;
    }
  }

  void own() {
    ON_wString text;
    if (!model.GetDocumentUserString(kDocKey, text)) {
      if (doc.objectCount() == 0 && model.m_settings.m_linetype_display_scale > 0)
        doc.editState("Import 3dm", [&](Document::State& s) { s.linetypeScale = model.m_settings.m_linetype_display_scale; });
      return;
    }
    try {
      auto j = nlohmann::json::parse(utf8(text));
      doc.editState("Import 3dm", [&](Document::State& s) {
        if (doc.objectCount() == 0) {
          s.linetypeScale = j.value("linetypeScale", 1.0);
          s.hatchScale = j.value("hatchScale", 1.0);
          s.defaultPrintWidth = j.value("defaultWidth", 0.25);
        }
        for (auto& st : plotjson::states(j.value("layerStates", nlohmann::json::array()))) {
          bool have = false;
          for (auto& x : s.layerStates) have |= x.name == st.name;
          if (!have) s.layerStates.push_back(st);
        }
      });
    } catch (const nlohmann::json::exception&) {
      // Someone else's text under our key: the drawing itself is still good.
    }
  }

  LayerOverrides overrides(const ON_UUID& a, const ON_UUID& b) const {
    LayerOverrides out;
    each<ON_Layer>(ON_ModelComponent::Type::Layer, [&](const ON_Layer& l) {
      auto to = layers.find(l.Index());
      if (to == layers.end()) return;
      LayerOverride o;
      for (const ON_UUID& id : {a, b}) {
        if (ON_UuidIsNil(id)) continue;
        if (l.HasPerViewportSettings(id, ON_Layer::per_viewport_visible)) o.visible = l.PerViewportPersistentVisibility(id);
        if (l.HasPerViewportSettings(id, ON_Layer::per_viewport_color)) o.color = color(l.PerViewportColor(id));
        if (l.HasPerViewportSettings(id, ON_Layer::per_viewport_plot_color)) o.printColor = color(l.PerViewportPlotColor(id));
        if (l.HasPerViewportSettings(id, ON_Layer::per_viewport_plot_weight)) o.printWidth = widthIn(l.PerViewportPlotWeight(id));
      }
      if (!o.empty()) out[to->second] = o;
    });
    return out;
  }
};

Reader::Reader(const ONX_Model& model, Document& doc, double modelScale) : p_(new Impl(model, doc, modelScale)) {
  p_->tables();
  p_->own();
  p_->layerTable();
  p_->pageTable();
}
Reader::~Reader() = default;
std::string Reader::hatchName(int index) const {
  auto it = p_->hatches.find(index);
  return it == p_->hatches.end() ? "" : it->second;
}
int Reader::layers() const { return p_->count; }

double Reader::scaleOf(const ON_3dmObjectAttributes* a) const {
  return a && a->m_space == ON::page_space && p_->pages.count(a->m_viewport_id) ? p_->pageScale : p_->scale;
}

void Reader::attributes(const ON_3dmObjectAttributes& a, Object& o) const {
  if (auto lm = p_->layers.find(a.m_layer_index); lm != p_->layers.end()) o.layer = lm->second;
  else o.layer = p_->doc.state().currentLayer;
  if (a.m_space == ON::page_space)
    if (auto pg = p_->pages.find(a.m_viewport_id); pg != p_->pages.end()) o.space = pg->second;
  PlotAttributes& q = o.plot;
  if (a.LinetypeSource() == ON::linetype_from_object) q.linetype = p_->linetype(a.m_linetype_index);
  if (a.LinetypePatternScale() > 0) q.linetypeScale = a.LinetypePatternScale();
  if (a.PlotColorSource() == ON::plot_color_from_object && isSet(a.m_plot_color)) q.printColor = color(a.m_plot_color);
  q.drawOrder = a.m_display_order;
  if (a.PlotColorSource() == ON::plot_color_from_display) q.printColorByDisplay = true;
  if (a.PlotWeightSource() == ON::plot_weight_from_object) q.printWidth = widthIn(a.m_plot_weight_mm);
  if (a.SectionAttributesSource() == ON::SectionAttributesSource::FromObject) q.section = p_->sectionOf(a);
  if (a.SectionAttributesSource() == ON::SectionAttributesSource::FromSectioner) q.sectionByPlane = true;
}

void Reader::added(const ON_3dmObjectAttributes* a, ObjectId id) {
  if (!a) return;
  p_->objects[a->m_uuid] = id;
  for (int i = 0; i < a->m_dmref.Count(); ++i)
    if (a->m_dmref[i].m_display_material_id == ON_DisplayMaterialRef::m_invisible_in_detail_id)
      p_->hiddenIn[a->m_dmref[i].m_viewport_id].push_back(id);
}

bool Reader::object(const ON_Geometry& g, const ON_3dmObjectAttributes* a) {
  Object o;
  if (a) {
    attributes(*a, o);
    o.name = utf8(a->m_name);
    if (a->ColorSource() == ON::color_from_object) o.color = color(a->m_color);
    if (a->Mode() == ON::hidden_object) o.hidden = 1;
    else if (a->Mode() == ON::locked_object) o.locked = 1;
  }
  if (auto* c = ON_ClippingPlaneSurface::Cast(&g)) {
    // Rhino's normal points to the side that stays, ours to the side that goes.
    const bool same = c->m_clipping_plane.m_plane.zaxis * c->m_plane.zaxis > 0;
    o.shape = rectangle(*c, scaleOf(a), same);
    if (o.name.empty()) o.name = "Clipping plane";
    o.userText[clip::kKey] = "on";
    if (a) o.plot.section = p_->sectionOf(*a);
    Impl::Clip k;
    const ON_UuidList& ids = c->m_clipping_plane.m_viewport_ids;
    for (int i = 0; i < ids.Count(); ++i) k.views.insert(ids.Array()[i]);
    if (!c->m_clipping_plane.m_bEnabled) k.views.clear();
    const ON_ClippingPlane& cp = c->m_clipping_plane;
    ClipOptions q;
    q.deep = cp.DepthEnabled();
    q.depth = cp.Depth() * p_->scale;
    if (cp.ParticipationListsEnabled()) {
      q.cuts = cp.ClipParticipationListsAreExclusionLists() ? ClipOptions::Cuts::Exclude : ClipOptions::Cuts::Include;
      if (auto* l = cp.ObjectClipParticipationList())
        for (int i = 0; i < l->Count(); ++i) k.objects.insert(l->Array()[i]);
      if (auto* l = cp.LayerClipParticipationList())
        for (int i = 0; i < l->Count(); ++i)
          if (auto it = p_->layers.find((*l)[i]); it != p_->layers.end()) q.layers.insert(it->second);
    }
    if (a) q.label = ClipOptions::Label(std::clamp(int(a->ClippingPlaneLabelStyle()), 0, 2));
    if (q != ClipOptions{}) o.clip = q;
    k.id = p_->doc.add(o);
    p_->clips.push_back(k);
    return true;
  }
  auto* d = ON_DetailView::Cast(&g);
  if (!d) return false;
  // A detail whose page is missing has nowhere to go.
  if (!o.space) return true;
  ON_BoundingBox bb = d->m_boundary.BoundingBox();
  const double ps = p_->pageScale, ms = p_->scale;
  layouts::Rect r{bb.m_min.x * ps, bb.m_min.y * ps, bb.m_max.x * ps, bb.m_max.y * ps};
  if (!(r.width() > 0.01 && r.height() > 0.01)) return true;
  o.shape = layouts::frameShape(r);
  const ON_Viewport& vp = d->m_view.m_vp;
  DetailView v;
  const bool parallel = vp.IsParallelProjection();
  layouts::setDirection(v, vec(vp.CameraDirection()), vec(vp.CameraUp()), parallel);
  double l, rt, b, t, n, f;
  if (!vp.GetFrustum(&l, &rt, &b, &t, &n, &f)) l = b = -1, rt = t = 1, n = 1, f = 10;
  const ON_3dPoint eye = vp.CameraLocation();
  double depth = (vp.TargetPoint() - eye) * vp.CameraDirection().UnitVector();
  if (!(depth > n * 1e-3) || !vp.TargetPoint().IsValid()) depth = (n + f) / 2;
  const double k = parallel ? 1 : depth / n;
  v.target = vec(eye + vp.CameraDirection().UnitVector() * depth + vp.CameraX() * ((l + rt) / 2 * k) + vp.CameraY() * ((b + t) / 2 * k)) * ms;
  v.distance = depth * ms;
  if (parallel) {
    v.scale = d->m_page_per_model_ratio > 0 ? 1 / d->m_page_per_model_ratio : (rt - l) * ms / r.width();
    // The box may not have the frame's proportions; the width is what counts, as Rhino fits it.
    if (std::abs(v.scale - std::round(v.scale)) < 1e-6 * v.scale) v.scale = std::round(v.scale);
  } else {
    v.fov = 2 * std::atan((t - b) / 2 / n) * 180 / kPi;
  }
  v.locked = d->m_view.m_bLockedProjection;
  v.title = utf8(d->m_view.m_name);
  v.display = "Wireframe";
  for (auto& [name, id] : kDisplays)
    if (d->m_view.m_display_mode_id == *id) {
      v.display = name;
      break;
    }
  if (ON_wString own; a && a->GetUserString(kDetailKey, own)) v.display = utf8(own);
  o.detail = v;
  ObjectId id = p_->doc.add(o);
  p_->details.push_back({id, vp.ViewportId(), a ? a->m_uuid : ON_nil_uuid});
  return true;
}

void Reader::finish() {
  Document& doc = p_->doc;
  if (!p_->pages.empty())
    doc.editState("Import 3dm", [&](Document::State& s) {
      for (auto& [vp, id] : p_->pages)
        for (auto& l : s.layouts)
          if (l.id == id) l.layers = p_->overrides(vp, ON_nil_uuid);
    });
  std::set<ON_UUID, UuidLess> detailIds;
  for (auto& d : p_->details) detailIds.insert(d.viewport), detailIds.insert(d.object);
  const auto panes = p_->panes();
  for (auto& c : p_->clips) {
    // On in the model unless it cuts nothing, or only details.
    bool model = false;
    std::set<int> in, all;
    for (auto& [v, at] : panes) {
      all.insert(at);
      if (c.views.count(v)) in.insert(at);
    }
    for (auto& v : c.views) model |= !detailIds.count(v) && !p_->pages.count(v);
    Object o = *doc.get(c.id);
    if (!model) o.userText[clip::kKey] = "off";
    if (model && !in.empty() && in != all) {
      if (!o.clip) o.clip.emplace();
      o.clip->panes = in;
    }
    for (auto& u : c.objects)
      if (auto it = p_->objects.find(u); it != p_->objects.end()) o.clip->objects.insert(it->second);
    doc.replace(c.id, o);
  }
  for (auto& d : p_->details) {
    Object o = *doc.get(d.id);
    o.detail->layers = p_->overrides(d.viewport, ON_UuidCompare(d.viewport, d.object) ? d.object : ON_nil_uuid);
    for (auto& id : {d.viewport, d.object})
      if (auto it = p_->hiddenIn.find(id); it != p_->hiddenIn.end()) o.detail->hidden.insert(it->second.begin(), it->second.end());
    if (!p_->clips.empty()) {
      std::set<ObjectId> cut, on;
      for (auto& c : p_->clips) {
        if (c.views.count(d.viewport) || c.views.count(d.object)) cut.insert(c.id);
        if (clip::cutsView(doc, *doc.get(c.id), {o.space, d.id})) on.insert(c.id);
      }
      if (cut != on) o.detail->clipping = cut;
    }
    doc.replace(d.id, o);
  }
}

// ================================================================ writing

struct Writer::Impl {
  ONX_Model& model;
  const Document& doc;
  bool whole;
  Impl(ONX_Model& m, const Document& d, bool w) : model(m), doc(d), whole(w) {}
  std::map<LayerId, int> layers;
  std::map<std::string, int> linetypes, hatches;
  std::map<LayoutId, ON_UUID> pages;
  std::map<ObjectId, ON_UUID> details;
  std::vector<std::pair<int, ON_UUID>> modelViews;   // with which of the four views it is
  std::map<ObjectId, ON_UUID> listed;                // objects that clipping planes name

  static ON_UUID fresh() {
    ON_UUID u;
    ON_CreateUuid(u);
    return u;
  }

  int linetype(const std::string& name) {
    const Linetype* t = doc.linetype(name);
    if (!t || t->dashes.empty()) return -1;
    if (auto it = linetypes.find(t->name); it != linetypes.end()) return it->second;
    ON_Linetype l;
    l.SetName(wide(t->name).Array());
    for (std::size_t i = 0; i < t->dashes.size(); ++i)
      l.AppendSegment(ON_LinetypeSegment(t->dashes[i], i % 2 ? ON_LinetypeSegment::eSegType::stSpace : ON_LinetypeSegment::eSegType::stLine));
    auto* added = ON_Linetype::Cast(model.AddModelComponent(l, true).ModelComponent());
    return linetypes[t->name] = added ? added->Index() : -1;
  }
  int hatch(const std::string& name, bool inFile = false) {
    const HatchPattern* h = doc.hatch(name);
    if (!h) return ON_UNSET_INT_INDEX;
    for (int i = 0; i < 9 && !inFile; ++i)
      if (h->name == kSystemHatches[i] && *h == *std::find_if(standardHatches().begin(), standardHatches().end(), [&](auto& x) { return x.name == h->name; }))
        return -1 - i;
    if (auto it = hatches.find(h->name); it != hatches.end()) return it->second;
    ON_HatchPattern p;
    p.SetName(wide(h->name).Array());
    p.SetFillType(h->solid ? ON_HatchPattern::HatchFillType::Solid : ON_HatchPattern::HatchFillType::Lines);
    p.SetPatternUnitSystem(ON::LengthUnitSystem::Millimeters);
    for (auto& l : h->lines) {
      ON_SimpleArray<double> dashes;
      for (std::size_t i = 0; i < l.dashes.size(); ++i) dashes.Append(i % 2 ? -l.dashes[i] : l.dashes[i]);
      p.AddHatchLine(ON_HatchLine(l.angleDeg * kPi / 180, ON_2dPoint(l.baseX, l.baseY), ON_2dVector(l.offsetX, l.offsetY), dashes));
    }
    auto* added = ON_HatchPattern::Cast(model.AddModelComponent(p, true).ModelComponent());
    return hatches[h->name] = added ? added->Index() : ON_UNSET_INT_INDEX;
  }

  ON_SectionStyle section(const SectionStyle& s) {
    ON_SectionStyle o;
    auto c = [](const std::optional<Color>& v) { return v ? color(*v) : ON_Color(ON_Color::UnsetColor); };
    if (!s.hatch.empty()) o.SetHatchIndex(hatch(s.hatch));
    o.SetHatchScale(s.hatchScale);
    o.SetHatchRotation(s.hatchAngle * kPi / 180);
    o.SetHatchColor(c(s.hatchColor), false), o.SetHatchColor(c(s.hatchColor), true);
    o.SetBackgroundFillMode(ON_SectionStyle::SectionBackgroundFillMode(int(s.background)));
    o.SetBackgroundFillColor(c(s.backgroundColor), false), o.SetBackgroundFillColor(c(s.backgroundColor), true);
    o.SetBoundaryVisible(s.boundary);
    o.SetBoundaryWidthScale(s.boundaryWidthScale);
    o.SetBoundaryColor(c(s.boundaryColor), false), o.SetBoundaryColor(c(s.boundaryColor), true);
    if (!s.boundaryLinetype.empty())
      if (int i = linetype(s.boundaryLinetype); i >= 0) o.SetBoundaryLinetypeIndex(i);
    o.SetSectionFillRule(s.fillOpen ? ON::SectionFillRule::ClosedCurves : ON::SectionFillRule::SolidObjects);
    return o;
  }

  int material(const std::string& id) {
    if (id.empty()) return -1;
    auto known = documentMaterial(doc, id);   // written already, by io_3dm_render.cpp
    const std::string name = known ? known->name : id;
    ON_ModelComponentReference have = model.ComponentFromName(ON_ModelComponent::Type::RenderMaterial, ON_nil_uuid, wide(name).Array());
    if (auto* m = ON_Material::Cast(have.ModelComponent())) return m->Index();
    ON_Material m;
    m.SetName(wide(name).Array());
    if (auto* r = findMaterial(name)) {
      m.SetDiffuse(color(r->base));
      m.SetTransparency(1.0 - r->opacity);
      m.SetShine((1.0 - r->roughness) * ON_Material::MaxShine);
    }
    auto* added = ON_Material::Cast(model.AddModelComponent(m, true).ModelComponent());
    return added ? added->Index() : -1;
  }

  void apply(ON_Layer& to, const ON_UUID& vp, const LayerOverrides& from, LayerId id) const {
    auto it = from.find(id);
    if (it == from.end()) return;
    const LayerOverride& o = it->second;
    if (o.color) to.SetPerViewportColor(vp, color(*o.color));
    if (o.printColor) to.SetPerViewportPlotColor(vp, color(*o.printColor));
    if (o.printWidth) to.SetPerViewportPlotWeight(vp, *o.printWidth);
    if (o.visible) {
      to.SetPerViewportVisible(vp, *o.visible);
      if (ON_UuidIsNotNil(to.ParentLayerId())) to.SetPerViewportPersistentVisibility(vp, *o.visible);
    }
  }

  void layerTable() {
    // Parents first: a sublayer needs its parent's id.
    std::map<LayerId, ON_UUID> ids;
    for (auto& row : ak::layers::tree(doc, true)) {
      const Layer& l = *doc.layer(row.id);
      ON_Layer o;
      ON_UUID id = ids[l.id] = fresh();
      o.SetId(id);
      o.SetName(wide(l.name).Array());
      bool upOn = true, upLocked = false;
      if (l.parent != kNoLayer) {
        o.SetParentLayerId(ids[l.parent]);
        for (const Layer* p = doc.layer(l.parent); p; p = p->parent == kNoLayer ? nullptr : doc.layer(p->parent))
          upOn &= p->visible, upLocked |= p->locked;
      }
      o.SetColor(color(l.color));
      o.SetVisible(l.visible && upOn);
      o.SetLocked(l.locked || upLocked);
      if (l.parent != kNoLayer) o.SetPersistentVisibility(l.visible), o.SetPersistentLocking(l.locked);
      o.m_bExpanded = l.expanded;
      o.SetPlotColor(color(l.printColor));
      o.SetPlotWeight(l.printWidth);
      o.SetLinetypeIndex(linetype(l.linetype));
      if (int m = material(l.material); m >= 0) o.SetRenderMaterialIndex(m);
      if (l.section) o.SetCustomSectionStyle(section(*l.section));
      if (!l.modelOn) o.SetModelVisible(false);
      if (!l.newDetailOn) o.SetPerViewportIsVisibleInNewDetails(false);
      if (whole) {
        for (auto& pg : doc.state().layouts) apply(o, pages[pg.id], pg.layers, l.id);
        for (auto& [oid, vp] : details) apply(o, vp, doc.get(oid)->detail->layers, l.id);
      }
      if (auto* added = ON_Layer::Cast(model.AddModelComponent(o, true).ModelComponent())) layers[l.id] = added->Index();
    }
    if (auto it = layers.find(doc.state().currentLayer); it != layers.end()) model.m_settings.SetCurrentLayerId(ids[it->first]);
  }

  BBox modelBox() const {
    BBox b;
    for (auto& [id, o] : doc.state().objects)
      if (o->space == 0) b.add(geom::boundingBox(o->shape));
    if (!b.valid()) b.add(Vec3{0, 0, 0}), b.add(Vec3{100, 100, 100});
    return b;
  }

  // The four usual views, so the file opens with the model on screen as well as its pages.
  void views() {
    const BBox b = modelBox();
    const ON_BoundingBox box(pnt(b.min), pnt(b.max));
    const struct {
      const wchar_t* name;
      int pane;
      Vec3 dir, up;
      bool parallel;
      double l, r, t, b;
    } v[] = {{L"Top", 0, {0, 0, -1}, {0, 1, 0}, true, 0, 0.5, 0, 0.5},
             {L"Perspective", 3, {-0.5, 0.75, -0.45}, {0, 0, 1}, false, 0.5, 1, 0, 0.5},
             {L"Front", 1, {0, 1, 0}, {0, 0, 1}, true, 0, 0.5, 0.5, 1},
             {L"Right", 2, {-1, 0, 0}, {0, 0, 1}, true, 0.5, 1, 0.5, 1}};
    for (auto& s : v) {
      ON_3dmView w;
      w.Default();
      w.m_name = s.name;
      w.m_view_type = ON::model_view_type;
      w.m_position.m_wnd_left = s.l, w.m_position.m_wnd_right = s.r;
      w.m_position.m_wnd_top = s.t, w.m_position.m_wnd_bottom = s.b;
      w.m_vp.SetProjection(s.parallel ? ON::parallel_view : ON::perspective_view);
      w.m_vp.SetCameraDirection(dir(s.dir));
      w.m_vp.SetCameraUp(dir(s.up));
      w.m_vp.SetScreenPort(0, 800, 600, 0, 0, 0xffff);
      w.m_vp.SetFrustumAspect(800.0 / 600);
      w.m_vp.Extents(25 * kPi / 180, box);
      w.SetTargetPoint(box.Center());
      ON_UUID id = fresh();
      w.m_vp.SetViewportId(id);
      modelViews.push_back({s.pane, id});
      model.m_settings.m_views.Append(w);
    }
  }

  void pageTable() {
    int n = 0;
    for (auto& l : doc.state().layouts) {
      ON_3dmView w;
      w.Default();
      w.m_name = wide(l.name);
      w.m_view_type = ON::page_view_type;
      w.m_page_settings.m_page_number = n++;
      w.m_page_settings.m_width_mm = l.width, w.m_page_settings.m_height_mm = l.height;
      w.m_page_settings.m_left_margin_mm = l.marginLeft, w.m_page_settings.m_right_margin_mm = l.marginRight;
      w.m_page_settings.m_top_margin_mm = l.marginTop, w.m_page_settings.m_bottom_margin_mm = l.marginBottom;
      w.m_page_settings.m_printer_name = wide(l.printer);
      w.m_vp.SetProjection(ON::parallel_view);
      w.m_vp.SetCameraLocation(ON_3dPoint(l.width / 2, l.height / 2, 100));
      w.m_vp.SetCameraDirection(ON_3dVector(0, 0, -100));
      w.m_vp.SetCameraUp(ON_3dVector(0, 1, 0));
      w.m_vp.SetFrustum(-l.width / 2, l.width / 2, -l.height / 2, l.height / 2, 1, 200);
      w.m_vp.SetScreenPort(0, int(std::lround(l.width * 4)), int(std::lround(l.height * 4)), 0, 0, 0xffff);
      w.SetTargetPoint(ON_3dPoint(l.width / 2, l.height / 2, 0));
      w.m_vp.SetViewportId(pages[l.id]);
      for (auto& [k, v] : l.userText) w.m_vp.SetUserString(wide(k), wide(v));
      model.m_settings.m_views.Append(w);
    }
  }
};

Writer::Writer(ONX_Model& model, const Document& doc, bool wholeDocument) : p_(new Impl(model, doc, wholeDocument)) {
  model.m_settings.m_PageUnitsAndTolerances.m_unit_system = ON_UnitSystem(ON::LengthUnitSystem::Millimeters);
  model.m_settings.m_linetype_display_scale = doc.state().linetypeScale;
  if (wholeDocument) {
    for (auto& l : doc.state().layouts) {
      p_->pages[l.id] = Impl::fresh();
      for (auto& d : layouts::detailsOn(doc, l.id)) p_->details[d->id] = Impl::fresh();
    }
    nlohmann::json j = {{"linetypeScale", doc.state().linetypeScale}, {"hatchScale", doc.state().hatchScale},
                        {"defaultWidth", doc.state().defaultPrintWidth}};
    if (!doc.state().layerStates.empty()) j["layerStates"] = plotjson::states(doc.state().layerStates);
    model.SetDocumentUserString(kDocKey, wide(j.dump()).Array());
  }
  p_->layerTable();
  bool clips = false;
  for (auto& [id, o] : doc.state().objects) {
    if (!clip::isClippingPlane(*o)) continue;
    clips = true;
    if (o->clip)
      for (auto x : o->clip->objects) p_->listed.emplace(x, Impl::fresh());
  }
  if (clips || !p_->pages.empty()) p_->views();
  if (wholeDocument) p_->pageTable();
}
Writer::~Writer() = default;
int Writer::hatchIndex(const std::string& name) const { return p_->hatch(name, true); }

int Writer::layerIndex(LayerId id) const {
  auto it = p_->layers.find(id);
  return it == p_->layers.end() ? 0 : it->second;
}

std::vector<ObjectPtr> Writer::pageObjects() const {
  std::vector<ObjectPtr> out;
  if (p_->whole)
    for (auto& l : p_->doc.state().layouts)
      for (auto& o : layouts::objectsOn(p_->doc, l.id)) out.push_back(o);
  return out;
}

ON_Object* Writer::geometry(const Object& o) const {
  const Document& doc = p_->doc;
  if (clip::isClippingPlane(o)) {
    clip::ClipPlane c = clip::planeOf(o);
    Plane f = sections::frameOf(c);
    // Rhino's plane looks at what stays.
    ON_Plane pl(pnt(c.origin), dir(f.yAxis), dir(f.xAxis));
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
    for (auto& p : corners(o.shape)) {
      double u, v;
      pl.ClosestPointTo(pnt(p), &u, &v);
      u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
    }
    auto* s = new ON_ClippingPlaneSurface(pl);
    s->SetExtents(0, ON_Interval(u0, u1), true);
    s->SetExtents(1, ON_Interval(v0, v1), true);
    ON_ClippingPlane& k = s->m_clipping_plane;
    k.m_plane = pl;
    k.m_plane_id = Impl::fresh();
    for (auto& [pane, v] : p_->modelViews)
      if (clip::cutsView(doc, o, {0, 0, pane})) k.m_viewport_ids.AddUuid(v);
    for (auto& [id, vp] : p_->details) {
      auto d = doc.get(id);
      if (clip::cutsView(doc, o, {d->space, id})) k.m_viewport_ids.AddUuid(vp);
    }
    if (o.clip) {
      k.SetDepth(std::max(0.0, o.clip->depth));
      k.SetDepthEnabled(o.clip->deep);
      ON_SimpleArray<ON_UUID> ids;
      ON_SimpleArray<int> on;
      for (auto x : o.clip->objects)
        if (doc.get(x)) ids.Append(p_->listed.at(x));
      for (auto l : o.clip->layers) on.Append(layerIndex(l));
      if (o.clip->cuts != ClipOptions::Cuts::All) {
        k.SetParticipationLists(&ids, &on, o.clip->cuts == ClipOptions::Cuts::Exclude);
        k.SetParticipationListsEnabled(true);
      }
    }
    k.m_bEnabled = k.m_viewport_ids.Count() > 0;
    return s;
  }
  if (!o.detail || !p_->details.count(o.id)) return nullptr;
  const DetailView& v = *o.detail;
  const layouts::Rect r = layouts::frameOf(o);
  auto* d = new ON_DetailView();
  ON_3dPointArray pts;
  for (auto& q : {ON_3dPoint(r.x0, r.y0, 0), ON_3dPoint(r.x1, r.y0, 0), ON_3dPoint(r.x1, r.y1, 0), ON_3dPoint(r.x0, r.y1, 0), ON_3dPoint(r.x0, r.y0, 0)})
    pts.Append(q);
  ON_PolylineCurve(pts).GetNurbForm(d->m_boundary);
  d->m_page_per_model_ratio = v.isParallel() && v.scale > 0 ? 1 / v.scale : 0;
  ON_3dmView& w = d->m_view;
  w.Default();
  w.m_view_type = ON::nested_view_type;
  w.m_name = wide(v.title);
  w.m_bLockedProjection = v.locked;
  for (auto& [name, id] : kDisplays)
    if (v.display == name) w.m_display_mode_id = *id;
  const layouts::Axes a = layouts::axesOf(v);
  const BBox box = p_->modelBox();
  const double reach = std::max(box.diagonal(), 1.0);
  // Far enough back to see all of the model in parallel views.
  double back = v.isParallel() ? std::max(v.distance, (v.target - box.center()).length() + reach) : v.distance;
  w.m_vp.SetProjection(v.isParallel() ? ON::parallel_view : ON::perspective_view);
  w.m_vp.SetCameraLocation(pnt(v.target - a.dir * back));
  w.m_vp.SetCameraDirection(dir(a.dir * back));
  w.m_vp.SetCameraUp(dir(a.up));
  double n = std::max(back * 0.001, v.isParallel() ? 0.01 : 1.0), farAt = back + (v.target - box.center()).length() + reach;
  double hw, hh;
  if (v.isParallel()) hw = r.width() * v.scale / 2, hh = r.height() * v.scale / 2;
  else hh = n * std::tan(v.fov * kPi / 360), hw = hh * r.width() / r.height();
  w.m_vp.SetFrustum(-hw, hw, -hh, hh, n, farAt);
  w.m_vp.SetScreenPort(0, int(std::lround(r.width() * 4)), int(std::lround(r.height() * 4)), 0, 0, 0xffff);
  w.SetTargetPoint(pnt(v.target));
  w.m_vp.SetViewportId(p_->details.at(o.id));
  return d;
}

void Writer::attributes(const Object& o, ON_3dmObjectAttributes& a) const {
  if (auto pg = p_->pages.find(o.space); pg != p_->pages.end()) {
    a.m_space = ON::page_space;
    a.m_viewport_id = pg->second;
  }
  if (auto d = p_->details.find(o.id); d != p_->details.end()) {
    a.m_uuid = d->second;     // the detail and its view share an id
    if (o.detail->display == "Hidden") a.SetUserString(kDetailKey, L"Hidden");
  } else if (auto u = p_->listed.find(o.id); u != p_->listed.end()) {
    a.m_uuid = u->second;
  }
  if (o.clip) a.SetClippingPlaneLabelStyle(ON::SectionLabelStyle(int(o.clip->label)));
  if (clip::isClippingPlane(o)) a.SetUserString(wide(clip::kKey).Array(), nullptr);
  const PlotAttributes& q = o.plot;
  if (!q.linetype.empty()) {
    a.SetLinetypeSource(ON::linetype_from_object);
    a.m_linetype_index = p_->linetype(q.linetype);
  }
  if (q.linetypeScale != 1) a.SetLinetypePatternScale(q.linetypeScale);
  if (q.printColorByDisplay) a.SetPlotColorSource(ON::plot_color_from_display);
  else if (q.printColor) a.SetPlotColorSource(ON::plot_color_from_object), a.m_plot_color = color(*q.printColor);
  if (q.printWidth) a.SetPlotWeightSource(ON::plot_weight_from_object), a.m_plot_weight_mm = *q.printWidth;
  a.m_display_order = q.drawOrder;
  if (q.section) a.SetCustomSectionStyle(p_->section(*q.section)), a.SetSectionAttributesSource(ON::SectionAttributesSource::FromObject);
  if (q.sectionByPlane) a.SetSectionAttributesSource(ON::SectionAttributesSource::FromSectioner);
  for (auto& [id, vp] : p_->details)
    if (p_->doc.get(id)->detail->hidden.count(o.id)) {
      ON_DisplayMaterialRef r;
      r.m_viewport_id = vp;
      r.m_display_material_id = ON_DisplayMaterialRef::m_invisible_in_detail_id;
      a.AddDisplayMaterialRef(r);
    }
}

}  // namespace ak::plot3dm

#endif
