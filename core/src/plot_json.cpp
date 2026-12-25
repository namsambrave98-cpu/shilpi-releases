#include "plot_json.hpp"

namespace ak::plotjson {

namespace {

json v3(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
Vec3 v3(const json& j) { return j.is_array() && j.size() == 3 ? Vec3{j[0].get<double>(), j[1].get<double>(), j[2].get<double>()} : Vec3{}; }
void put(json& j, const char* k, const std::optional<Color>& c) {
  if (c) j[k] = c->toHex();
}
std::optional<Color> color(const json& j, const char* k) {
  if (!j.contains(k)) return std::nullopt;
  return Color::fromHex(j[k].get<std::string>());
}

json section(const SectionStyle& s) {
  json j = {{"hatch", s.hatch}, {"scale", s.hatchScale}, {"angle", s.hatchAngle}, {"background", int(s.background)},
            {"boundary", s.boundary}, {"boundaryScale", s.boundaryWidthScale}, {"boundaryLinetype", s.boundaryLinetype},
            {"fillOpen", s.fillOpen}};
  put(j, "hatchColor", s.hatchColor);
  put(j, "backgroundColor", s.backgroundColor);
  put(j, "boundaryColor", s.boundaryColor);
  return j;
}
SectionStyle section(const json& j) {
  SectionStyle s;
  s.hatch = j.value("hatch", "");
  s.hatchScale = j.value("scale", 1.0);
  s.hatchAngle = j.value("angle", 0.0);
  s.background = SectionStyle::Background(std::clamp(j.value("background", 1), 0, 2));
  s.boundary = j.value("boundary", true);
  s.boundaryWidthScale = j.value("boundaryScale", 3.0);
  s.boundaryLinetype = j.value("boundaryLinetype", "");
  s.fillOpen = j.value("fillOpen", false);
  s.hatchColor = color(j, "hatchColor");
  s.backgroundColor = color(j, "backgroundColor");
  s.boundaryColor = color(j, "boundaryColor");
  return s;
}

json overrides(const LayerOverrides& m) {
  json out = json::array();
  for (auto& [id, o] : m) {
    json j = {{"layer", id}};
    if (o.visible) j["visible"] = *o.visible;
    put(j, "color", o.color);
    put(j, "printColor", o.printColor);
    if (o.printWidth) j["printWidth"] = *o.printWidth;
    out.push_back(j);
  }
  return out;
}
LayerOverrides overrides(const json& a) {
  LayerOverrides m;
  if (!a.is_array()) return m;
  for (auto& j : a) {
    LayerOverride o;
    if (j.contains("visible")) o.visible = j["visible"].get<bool>();
    o.color = color(j, "color");
    o.printColor = color(j, "printColor");
    if (j.contains("printWidth")) o.printWidth = j["printWidth"].get<double>();
    m[j.value("layer", 0u)] = o;
  }
  return m;
}

}  // namespace

json layer(const Layer& l) {
  json j = {{"id", l.id}, {"name", l.name}, {"color", l.color.toHex()}, {"visible", l.visible}, {"locked", l.locked},
            {"printColor", l.printColor.toHex()}};
  if (l.parent != kNoLayer) j["parent"] = l.parent;
  if (!l.expanded) j["expanded"] = false;
  if (!l.material.empty()) j["material"] = l.material;
  if (l.linetype != kContinuous) j["linetype"] = l.linetype;
  if (l.printWidth != 0) j["printWidth"] = l.printWidth;
  if (l.section) j["section"] = section(*l.section);
  if (!l.modelOn) j["modelOn"] = false;
  if (!l.newDetailOn) j["newDetailOn"] = false;
  return j;
}

Layer layer(const json& j) {
  Layer l;
  l.id = j.value("id", 0u);
  l.name = j.value("name", "Layer");
  l.color = Color::fromHex(j.value("color", "#000000"));
  l.visible = j.value("visible", true);
  l.locked = j.value("locked", false);
  l.parent = j.value("parent", kNoLayer);
  l.expanded = j.value("expanded", true);
  l.material = j.value("material", "");
  l.linetype = j.value("linetype", std::string(kContinuous));
  l.printColor = Color::fromHex(j.value("printColor", "#000000"));
  l.printWidth = j.value("printWidth", 0.0);
  if (j.contains("section")) l.section = section(j["section"]);
  l.modelOn = j.value("modelOn", true);
  l.newDetailOn = j.value("newDetailOn", true);
  return l;
}

json states(const std::vector<LayerState>& v) {
  json a = json::array();
  for (auto& s : v) {
    json js = {{"name", s.name}, {"current", s.current}, {"look", overrides(s.look)}, {"layers", json::array()}};
    for (auto& l : s.layers) js["layers"].push_back(layer(l));
    a.push_back(js);
  }
  return a;
}
std::vector<LayerState> states(const json& a) {
  std::vector<LayerState> v;
  if (!a.is_array()) return v;
  for (auto& js : a) {
    LayerState s;
    s.name = js.value("name", "State");
    s.current = js.value("current", 0u);
    s.look = overrides(js.value("look", json::array()));
    for (auto& jl : js.value("layers", json::array())) s.layers.push_back(layer(jl));
    v.push_back(s);
  }
  return v;
}

void writeState(json& j, const Document::State& s) {
  json p;
  p["linetypeScale"] = s.linetypeScale;
  p["hatchScale"] = s.hatchScale;
  p["defaultWidth"] = s.defaultPrintWidth;
  for (auto& l : s.linetypes) p["linetypes"].push_back({{"name", l.name}, {"dashes", l.dashes}});
  for (auto& h : s.hatches) {
    json jh = {{"name", h.name}, {"solid", h.solid}, {"lines", json::array()}};
    for (auto& l : h.lines)
      jh["lines"].push_back({{"angle", l.angleDeg}, {"base", {l.baseX, l.baseY}}, {"offset", {l.offsetX, l.offsetY}}, {"dashes", l.dashes}});
    p["hatches"].push_back(jh);
  }
  if (!s.layerStates.empty()) p["layerStates"] = states(s.layerStates);
  j["plot"] = p;
  for (auto& l : s.layouts)
    j["layouts"].push_back({{"id", l.id}, {"name", l.name}, {"width", l.width}, {"height", l.height},
                            {"margins", {l.marginLeft, l.marginRight, l.marginTop, l.marginBottom}},
                            {"printer", l.printer}, {"layers", overrides(l.layers)}});
  for (std::size_t i = 0; i < s.layouts.size(); ++i)
    if (!s.layouts[i].userText.empty()) j["layouts"][i]["userText"] = s.layouts[i].userText;
}

void readState(const json& j, Document& doc) {
  doc.editState("Open", [&](Document::State& s) {
    s.linetypes.clear(), s.hatches.clear(), s.layerStates.clear(), s.layouts.clear();
    s.linetypeScale = s.hatchScale = 1;
    s.defaultPrintWidth = 0.25;
    if (j.contains("plot")) {
      const json& p = j["plot"];
      s.linetypeScale = p.value("linetypeScale", 1.0);
      s.hatchScale = p.value("hatchScale", 1.0);
      s.defaultPrintWidth = p.value("defaultWidth", 0.25);
      for (auto& l : p.value("linetypes", json::array()))
        s.linetypes.push_back({l.value("name", "Linetype"), l.value("dashes", std::vector<double>{})});
      for (auto& h : p.value("hatches", json::array())) {
        HatchPattern hp{h.value("name", "Hatch"), h.value("solid", false), {}};
        for (auto& l : h.value("lines", json::array())) {
          HatchLine hl;
          hl.angleDeg = l.value("angle", 0.0);
          auto b = l.value("base", std::vector<double>{0, 0}), o = l.value("offset", std::vector<double>{0, 1});
          if (b.size() == 2) hl.baseX = b[0], hl.baseY = b[1];
          if (o.size() == 2) hl.offsetX = o[0], hl.offsetY = o[1];
          hl.dashes = l.value("dashes", std::vector<double>{});
          hp.lines.push_back(hl);
        }
        s.hatches.push_back(hp);
      }
      s.layerStates = states(p.value("layerStates", json::array()));
    }
    for (auto& jl : j.value("layouts", json::array())) {
      Layout l;
      l.id = jl.value("id", 0u);
      if (!l.id) continue;
      l.name = jl.value("name", "Page");
      l.width = jl.value("width", 420.0);
      l.height = jl.value("height", 297.0);
      auto m = jl.value("margins", std::vector<double>{});
      if (m.size() == 4) l.marginLeft = m[0], l.marginRight = m[1], l.marginTop = m[2], l.marginBottom = m[3];
      l.printer = jl.value("printer", "");
      l.userText = jl.value("userText", std::map<std::string, std::string>{});
      l.layers = overrides(jl.value("layers", json::array()));
      s.layouts.push_back(l);
    }
  });
}

json detail(const DetailView& d) {
  json j = {{"title", d.title}, {"kind", d.kind}, {"target", v3(d.target)}, {"distance", d.distance}, {"yaw", d.yaw},
            {"pitch", d.pitch}, {"roll", d.roll}, {"fov", d.fov}, {"parallel", d.parallel}, {"scale", d.scale},
            {"locked", d.locked}, {"display", d.display}, {"layers", overrides(d.layers)}, {"hidden", d.hidden}};
  if (d.clipping) j["clipping"] = *d.clipping;
  return j;
}
DetailView detail(const json& j) {
  DetailView d;
  d.title = j.value("title", "");
  d.kind = j.value("kind", "Top");
  d.target = v3(j.value("target", json::array()));
  d.distance = j.value("distance", 1000.0);
  d.yaw = j.value("yaw", -60.0);
  d.pitch = j.value("pitch", 30.0);
  d.roll = j.value("roll", 0.0);
  d.fov = j.value("fov", 35.0);
  d.parallel = j.value("parallel", true);
  d.scale = j.value("scale", 10.0);
  d.locked = j.value("locked", false);
  d.display = j.value("display", "Wireframe");
  d.layers = overrides(j.value("layers", json::array()));
  d.hidden = j.value("hidden", std::set<ObjectId>{});
  if (j.contains("clipping")) d.clipping = j["clipping"].get<std::set<ObjectId>>();
  return d;
}

namespace {
const char* const kCuts[] = {"All", "Include", "Exclude"};
const char* const kLabels[] = {"None", "Dot", "Text"};
int indexOf(const char* const (&names)[3], const std::string& s) {
  for (int i = 0; i < 3; ++i)
    if (s == names[i]) return i;
  return 0;
}
}  // namespace

void writeObject(json& j, const Object& o) {
  if (o.clip) {
    json c = json::object();
    if (o.clip->deep) c["depth"] = o.clip->depth;
    if (o.clip->cuts != ClipOptions::Cuts::All) c["cuts"] = kCuts[int(o.clip->cuts)];
    if (!o.clip->objects.empty()) c["objects"] = o.clip->objects;
    if (!o.clip->layers.empty()) c["layers"] = o.clip->layers;
    if (o.clip->panes) c["views"] = *o.clip->panes;
    if (o.clip->label != ClipOptions::Label::None) c["label"] = kLabels[int(o.clip->label)];
    j["clip"] = c;
  }
  if (o.space) j["space"] = o.space;
  if (o.detail) j["detail"] = detail(*o.detail);
  if (o.annotation && o.annotation->measureScale != 1) j["measureScale"] = o.annotation->measureScale;
  if (o.plot == PlotAttributes{}) return;
  json p;
  if (!o.plot.linetype.empty()) p["linetype"] = o.plot.linetype;
  if (o.plot.linetypeScale != 1) p["linetypeScale"] = o.plot.linetypeScale;
  if (o.plot.printColorByDisplay) p["printColorByDisplay"] = true;
  put(p, "printColor", o.plot.printColor);
  if (o.plot.printWidth) p["printWidth"] = *o.plot.printWidth;
  if (o.plot.sectionByPlane) p["sectionByPlane"] = true;
  if (o.plot.section) p["section"] = section(*o.plot.section);
  if (!o.plot.display.empty()) p["display"] = o.plot.display;
  if (o.plot.drawOrder) p["drawOrder"] = o.plot.drawOrder;
  j["plot"] = p;
}

void readObject(const json& j, Object& o) {
  if (j.contains("clip")) {
    const json& c = j["clip"];
    ClipOptions q;
    q.deep = c.contains("depth");
    if (q.deep) q.depth = c["depth"].get<double>();
    q.cuts = ClipOptions::Cuts(indexOf(kCuts, c.value("cuts", "All")));
    q.objects = c.value("objects", std::set<ObjectId>{});
    q.layers = c.value("layers", std::set<LayerId>{});
    if (c.contains("views")) q.panes = c["views"].get<std::set<int>>();
    q.label = ClipOptions::Label(indexOf(kLabels, c.value("label", "None")));
    o.clip = q;
  }
  o.space = j.value("space", 0u);
  if (j.contains("detail")) o.detail = detail(j["detail"]);
  if (!j.contains("plot")) return;
  const json& p = j["plot"];
  o.plot.linetype = p.value("linetype", "");
  o.plot.linetypeScale = p.value("linetypeScale", 1.0);
  o.plot.printColorByDisplay = p.value("printColorByDisplay", false);
  o.plot.printColor = color(p, "printColor");
  if (p.contains("printWidth")) o.plot.printWidth = p["printWidth"].get<double>();
  o.plot.sectionByPlane = p.value("sectionByPlane", false);
  if (p.contains("section")) o.plot.section = section(p["section"]);
  o.plot.display = p.value("display", "");
  o.plot.drawOrder = p.value("drawOrder", 0);
}

}  // namespace ak::plotjson
