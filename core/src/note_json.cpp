#include "note_json.hpp"

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>

#include <cstdio>
#include <sstream>

namespace ak::notejson {

namespace {
json v3(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
Vec3 v3(const json& v) { return {v.at(0).get<double>(), v.at(1).get<double>(), v.at(2).get<double>()}; }
json plane(const Plane& p) { return {{"origin", v3(p.origin)}, {"x", v3(p.xAxis)}, {"y", v3(p.yAxis)}}; }
Plane plane(const json& j) { return {v3(j.at("origin")), v3(j.at("x")), v3(j.at("y"))}; }
std::string figure(double d) {
  char b[32];
  std::snprintf(b, sizeof b, "%.9g", d);
  return b;
}
}  // namespace

json annotation(const Annotation& a) {
  json pts = json::array();
  for (auto& p : a.points) pts.push_back(v3(p));
  json j = {{"kind", a.kind}, {"points", pts}, {"text", a.text}, {"height", a.height}, {"plane", plane(a.plane)}, {"style", a.style}};
  if (!a.overrides.empty()) j["set"] = a.overrides;
  if (a.measureScale != 1) j["measureScale"] = a.measureScale;
  if (a.textAt) j["textAt"] = v3(*a.textAt);
  if (a.autoScale != 1) j["autoScale"] = a.autoScale;
  if (a.through) j["through"] = a.through;
  if (!a.ties.empty()) {
    static const char* const kinds[] = {"vertex", "along", "centre", "crossing"};
    json all = json::array();
    for (auto& t : a.ties) {
      json k = {{"kind", kinds[t.kind]}, {"point", t.point}, {"object", t.object}, {"index", t.index}, {"parts", t.parts}};
      if (t.kind == NoteTie::Along) k["t"] = t.t;
      if (t.other) k["other"] = t.other, k["otherIndex"] = t.otherIndex;
      all.push_back(k);
    }
    j["ties"] = all;
  }
  if (!a.refs.empty()) j["refs"] = a.refs, j["value"] = a.value;
  return j;
}

Annotation annotation(const json& j) {
  Annotation a;
  a.kind = j.value("kind", "Text");
  for (auto& p : j.value("points", json::array())) a.points.push_back(v3(p));
  a.text = j.value("text", "<>");
  if (j.contains("plane")) a.plane = plane(j["plane"]);
  if (j.contains("textAt")) a.textAt = v3(j["textAt"]);
  a.refs = j.value("refs", std::vector<ObjectId>{});
  a.value = j.value("value", 0.0);
  a.measureScale = j.value("measureScale", 1.0);
  a.autoScale = j.value("autoScale", 1.0);
  if (!(a.autoScale > 0)) a.autoScale = 1;
  a.through = j.value("through", kNoObject);
  for (auto& k : j.value("ties", json::array())) {
    NoteTie t;
    const std::string kind = k.value("kind", "vertex");
    t.kind = kind == "along" ? NoteTie::Along : kind == "centre" ? NoteTie::Centre : kind == "crossing" ? NoteTie::Crossing : NoteTie::Vertex;
    t.point = k.value("point", 0), t.object = k.value("object", kNoObject), t.index = k.value("index", 0), t.parts = k.value("parts", 0), t.t = k.value("t", 0.0);
    t.other = k.value("other", kNoObject), t.otherIndex = k.value("otherIndex", 0);
    a.ties.push_back(t);
  }
  a.style = j.value("style", "Default");
  a.overrides = j.value("set", std::map<std::string, std::string>{});
  if (!j.contains("style")) {
    // Files from before styles: a text height and nothing else.
    const double h = j.value("height", 3.5);
    a.overrides["TextHeight"] = figure(h);
    a.overrides["ArrowSize"] = a.overrides["LeaderArrowSize"] = figure(h * 0.9);
    a.overrides["ExtensionBeyond"] = figure(h * 0.5);
    a.overrides["ExtensionOffset"] = figure(h * 0.4);
    a.overrides["TextGap"] = figure(h * 0.35);
    if (a.kind == "Text") a.overrides["HorizontalAlign"] = "Center";
    if (a.kind == "Leader") a.overrides["LeaderTextPlace"] = "Above";
  }
  return a;
}

void writeDrafting(json& j, const DraftingComponent& d) {
  if (d.fill) {
    std::ostringstream os;
    BRepTools::Write(d.fill->region, os);
    j["fill"] = {{"region", os.str()}, {"plane", plane(d.fill->plane)}, {"scale", d.fill->scale}, {"angle", d.fill->angle}};
    if (d.fill->background) j["fill"]["background"] = d.fill->background->toHex();
    if (d.fill->border) j["fill"]["border"] = true;
    if (auto& g = d.fill->gradient) {
      json stops = json::array();
      for (auto& [t, c] : g->stops) stops.push_back({t, c.toHex()});
      j["fill"]["gradient"] = {{"kind", g->kind == HatchGradient::Radial ? "radial" : "linear"}, {"stops", stops}, {"from", v3(g->from)}, {"to", v3(g->to)}, {"repeat", g->repeat}, {"reflect", g->reflect}};
    }
    if (auto& s = d.fill->source) {
      json seeds = json::array();
      for (auto& p : s->seeds) seeds.push_back(v3(p));
      j["fill"]["source"] = {{"ids", s->ids}, {"seeds", seeds}, {"cells", s->cells}};
    }
  }
  if (d.arrows) j["arrows"] = {{"start", d.arrows->start}, {"end", d.arrows->end}, {"size", d.arrows->size}};
}

void readDrafting(const json& j, DraftingComponent& d) {
  if (j.contains("fill")) {
    auto& f = j["fill"];
    HatchFill h;
    std::istringstream is(f.value("region", ""));
    BRep_Builder b;
    BRepTools::Read(h.region, is, b);
    h.plane = plane(f.at("plane"));
    h.scale = f.value("scale", 1.0), h.angle = f.value("angle", 0.0);
    if (f.contains("background")) h.background = Color::fromHex(f["background"].get<std::string>());
    h.border = f.value("border", false);
    if (f.contains("gradient")) {
      auto& g = f["gradient"];
      HatchGradient r;
      r.kind = g.value("kind", "linear") == "radial" ? HatchGradient::Radial : HatchGradient::Linear;
      for (auto& s : g.value("stops", json::array())) r.stops.push_back({s.at(0).get<double>(), Color::fromHex(s.at(1).get<std::string>())});
      r.from = v3(g.at("from")), r.to = v3(g.at("to")), r.repeat = g.value("repeat", 1.0), r.reflect = g.value("reflect", false);
      if (r.stops.size() > 1) h.gradient = r;
    }
    if (f.contains("source")) {
      HatchSource s;
      s.ids = f["source"].value("ids", std::vector<ObjectId>{}), s.cells = f["source"].value("cells", false);
      for (auto& p : f["source"].value("seeds", json::array())) s.seeds.push_back(v3(p));
      if (!s.ids.empty() && !s.seeds.empty()) h.source = s;
    }
    if (!h.region.IsNull()) d.fill = h;
  }
  if (j.contains("arrows")) {
    auto& a = j["arrows"];
    d.arrows = CurveArrows{a.value("start", ""), a.value("end", ""), a.value("size", 3.0)};
  }
}

void writeState(json& j, const Document::State& s) {
  if (s.annotationStyles.empty() && s.annotationStyle == "Default") return;
  json all = json::array();
  for (auto& a : s.annotationStyles) all.push_back({{"name", a.name}, {"set", a.set}});
  j["annotationStyles"] = all;
  j["annotationStyle"] = s.annotationStyle;
}

void readState(const json& j, Document& doc) {
  std::vector<AnnotationStyle> all;
  for (auto& a : j.value("annotationStyles", json::array())) all.push_back({a.value("name", "Default"), a.value("set", std::map<std::string, std::string>{})});
  std::string current = j.value("annotationStyle", "Default");
  doc.editState("Open", [&](Document::State& s) { s.annotationStyles = all, s.annotationStyle = current; });
}

}  // namespace ak::notejson
