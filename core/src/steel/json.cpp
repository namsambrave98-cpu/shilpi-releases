#include "json.hpp"
#include <algorithm>

#include <akriti/steel/model.hpp>

namespace ak::steel {

using nlohmann::json;

namespace {
json v3(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 to3(const json& j, const Vec3& otherwise = {}) {
  if (!j.is_array() || j.size() != 3) return otherwise;
  return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()};
}
Vec3 get3(const json& j, const char* key, const Vec3& otherwise = {}) { return j.contains(key) ? to3(j[key], otherwise) : otherwise; }
json pts(const std::vector<Vec3>& p) {
  json a = json::array();
  for (auto& v : p) a.push_back(v3(v));
  return a;
}
std::vector<Vec3> topts(const json& j, const char* key) {
  std::vector<Vec3> out;
  if (j.contains(key))
    for (auto& v : j[key]) out.push_back(to3(v));
  return out;
}
template <class E>
E en(const json& j, const char* key, E otherwise, int max) {
  const int v = j.value(key, int(otherwise));
  return v < 0 || v > max ? otherwise : E(v);
}
json seriesJson(const Series& s) { return {s.prefix, s.start}; }
Series seriesFrom(const json& j, const char* key, const Series& otherwise) {
  if (!j.contains(key) || j[key].size() != 2) return otherwise;
  return {j[key][0].get<std::string>(), j[key][1].get<int>()};
}
json markJson(const Mark& m) { return {m.prefix, m.number, std::to_string(m.signature)}; }
Mark markFrom(const json& j, const char* key) {
  if (!j.contains(key) || j[key].size() != 3) return {};
  return {j[key][0].get<std::string>(), j[key][1].get<int>(), std::stoull(j[key][2].get<std::string>())};
}
json cutJson(const Cut& c) {
  json j{{"id", c.id}, {"kind", int(c.cut.kind)}};
  if (c.cut.kind == parts::Cut::Plane) {
    j["point"] = v3(c.cut.point), j["normal"] = v3(c.cut.normal);
    if (c.cut.fitting) j["fitting"] = c.cut.atEnd;
  } else {
    j["outline"] = pts(c.cut.outline), j["dir"] = v3(c.cut.dir), j["from"] = c.cut.from, j["to"] = c.cut.to;
  }
  if (c.owner != kNoObject) j["owner"] = c.owner, j["key"] = c.key;
  return j;
}
Cut cutFrom(const json& j) {
  Cut c;
  c.id = j.value("id", 0);
  c.cut.kind = en(j, "kind", parts::Cut::Plane, 1);
  c.cut.point = get3(j, "point"), c.cut.normal = get3(j, "normal");
  if (j.contains("fitting")) c.cut.fitting = true, c.cut.atEnd = j["fitting"].get<int>();
  c.cut.outline = topts(j, "outline"), c.cut.dir = get3(j, "dir"), c.cut.from = j.value("from", -1e5), c.cut.to = j.value("to", 1e5);
  c.owner = j.value("owner", ObjectId(0)), c.key = j.value("key", "");
  return c;
}
json weldSide(const WeldSide& w) { return {w.type, w.size, w.length, w.pitch}; }
WeldSide weldSideFrom(const json& j, const char* key, const WeldSide& otherwise) {
  if (!j.contains(key) || j[key].size() != 4) return otherwise;
  return {j[key][0].get<int>(), j[key][1].get<double>(), j[key][2].get<double>(), j[key][3].get<double>()};
}

json entityJson(const Entity& e) {
  json j;
  if (const PartData* p = e.as<PartData>()) {
    j = {{"is", "part"}, {"form", int(p->form)}, {"profile", p->profile}, {"material", p->material}, {"name", p->name},
         {"class", p->klass}, {"points", pts(p->points)}, {"planeNormal", v3(p->planeNormal)},
         {"position", {int(p->position.plane), p->position.planeOffset, int(p->position.rotation), p->position.rotationOffset,
                       int(p->position.depth), p->position.depthOffset}},
         {"partSeries", seriesJson(p->partSeries)}, {"assemblySeries", seriesJson(p->assemblySeries)}, {"type", p->type}};
    if (!p->finish.empty()) j["finish"] = p->finish;
    if (!p->chamfers.empty()) j["chamfers"] = p->chamfers;
    if (p->startOffset.length() > 0) j["startOffset"] = v3(p->startOffset);
    if (p->endOffset.length() > 0) j["endOffset"] = v3(p->endOffset);
    if (p->partMark.number) j["partMark"] = markJson(p->partMark);
    if (p->assemblyMark.number) j["assemblyMark"] = markJson(p->assemblyMark);
    if (!p->cuts.empty()) {
      j["cuts"] = json::array();
      for (auto& c : p->cuts) j["cuts"].push_back(cutJson(c));
    }
    if (p->camber != 0) j["camber"] = p->camber;
    if (!p->uda.empty()) j["uda"] = p->uda;
  } else if (const BoltData* b = e.as<BoltData>()) {
    j = {{"is", "bolts"}, {"boltTo", b->boltTo}, {"others", b->others}, {"origin", v3(b->origin)}, {"xDir", v3(b->xDir)},
         {"normal", v3(b->normal)}, {"standard", b->standard}, {"size", b->size}, {"site", b->site}, {"sub", b->asSubAssembly},
         {"thread", b->threadInMaterial}, {"shape", int(b->shape)}, {"dx", b->dx}, {"dy", b->dy}, {"count", b->count},
         {"diameter", b->diameter}, {"tolerance", b->tolerance}, {"extraLength", b->extraLength}, {"cutLength", b->cutLength},
         {"slot", {b->slotX, b->slotY, b->slotIn}}, {"set", {b->bolt, b->washer1, b->washer2, b->washer3, b->nut1, b->nut2}},
         {"startDx", b->startDx}};
  } else if (const WeldData* w = e.as<WeldData>()) {
    j = {{"is", "weld"}, {"main", w->main}, {"others", w->others}, {"above", weldSide(w->above)}, {"below", weldSide(w->below)},
         {"around", w->around}, {"site", w->site}};
    j["path"] = json::array();
    for (auto& [a, c] : w->path) j["path"].push_back({v3(a), v3(c)});
  } else if (const JointData* jd = e.as<JointData>()) {
    j = {{"is", "joint"}, {"number", jd->number}, {"name", jd->name}, {"inputs", jd->inputs}, {"picks", pts(jd->picks)},
         {"up", v3(jd->up)}, {"state", int(jd->state)}};
    if (!jd->values.empty()) j["values"] = jd->values;
    if (!jd->notes.empty()) j["notes"] = jd->notes;
  } else if (const GridData* g = e.as<GridData>()) {
    j = {{"is", "grid"}, {"x", g->x}, {"y", g->y}, {"z", g->z}, {"xNames", g->xNames}, {"yNames", g->yNames},
         {"zNames", g->zNames}, {"origin", v3(g->origin)}, {"angle", g->angle}, {"extension", g->extension}};
  } else if (const ConstructionData* c = e.as<ConstructionData>()) {
    j = {{"is", "line"}, {"a", v3(c->a)}, {"b", v3(c->b)}};
  }
  if (e.owner != kNoObject) j["owner"] = e.owner, j["key"] = e.key;
  if (e.phase != 1) j["phase"] = e.phase;
  j["guid"] = e.guid;
  return j;
}

Entity entityFrom(const json& j) {
  Entity e;
  const std::string is = j.value("is", "part");
  if (is == "bolts") {
    BoltData b;
    b.boltTo = j.value("boltTo", ObjectId(0));
    b.others = j.value("others", std::vector<ObjectId>{});
    b.origin = get3(j, "origin"), b.xDir = get3(j, "xDir", {1, 0, 0}), b.normal = get3(j, "normal", {0, 0, 1});
    b.standard = j.value("standard", b.standard), b.size = j.value("size", 20.0), b.site = j.value("site", true);
    b.asSubAssembly = j.value("sub", false), b.threadInMaterial = j.value("thread", true);
    b.shape = en(j, "shape", BoltData::Array, 2);
    b.dx = j.value("dx", std::vector<double>{0}), b.dy = j.value("dy", std::vector<double>{0});
    b.count = j.value("count", 4), b.diameter = j.value("diameter", 200.0), b.tolerance = j.value("tolerance", 2.0);
    b.extraLength = j.value("extraLength", 0.0), b.cutLength = j.value("cutLength", 100.0);
    if (j.contains("slot") && j["slot"].size() == 3) b.slotX = j["slot"][0], b.slotY = j["slot"][1], b.slotIn = j["slot"][2];
    if (j.contains("set") && j["set"].size() == 6)
      b.bolt = j["set"][0], b.washer1 = j["set"][1], b.washer2 = j["set"][2], b.washer3 = j["set"][3], b.nut1 = j["set"][4], b.nut2 = j["set"][5];
    b.startDx = j.value("startDx", 0.0);
    e.data = b;
  } else if (is == "weld") {
    WeldData w;
    w.main = j.value("main", ObjectId(0));
    w.others = j.value("others", std::vector<ObjectId>{});
    w.above = weldSideFrom(j, "above", w.above), w.below = weldSideFrom(j, "below", w.below);
    w.around = j.value("around", false), w.site = j.value("site", false);
    if (j.contains("path"))
      for (auto& s : j["path"]) w.path.push_back({to3(s.at(0)), to3(s.at(1))});
    e.data = w;
  } else if (is == "joint") {
    JointData d;
    d.number = j.value("number", 144), d.name = j.value("name", "");
    d.inputs = j.value("inputs", std::vector<ObjectId>{});
    d.picks = topts(j, "picks"), d.up = get3(j, "up", {0, 0, 1});
    d.state = en(j, "state", JointData::Ok, 2);
    d.values = j.value("values", std::map<std::string, std::string>{});
    d.notes = j.value("notes", std::vector<std::string>{});
    e.data = d;
  } else if (is == "grid") {
    GridData g;
    g.x = j.value("x", std::vector<double>{0}), g.y = j.value("y", std::vector<double>{0}), g.z = j.value("z", std::vector<double>{0});
    g.xNames = j.value("xNames", std::vector<std::string>{}), g.yNames = j.value("yNames", std::vector<std::string>{});
    g.zNames = j.value("zNames", std::vector<std::string>{});
    g.origin = get3(j, "origin"), g.angle = j.value("angle", 0.0), g.extension = j.value("extension", 2000.0);
    e.data = g;
  } else if (is == "line") {
    e.data = ConstructionData{get3(j, "a"), get3(j, "b")};
  } else {
    PartData p;
    p.form = en(j, "form", PartData::Beam, 1);
    p.profile = j.value("profile", ""), p.material = j.value("material", "E250BR"), p.name = j.value("name", "");
    p.finish = j.value("finish", ""), p.klass = j.value("class", 3), p.type = j.value("type", "Beam");
    p.points = topts(j, "points"), p.planeNormal = get3(j, "planeNormal", {0, 0, 1});
    if (j.contains("position") && j["position"].size() == 6) {
      const auto& q = j["position"];
      p.position = {OnPlane(std::clamp(q[0].get<int>(), 0, 2)), q[1].get<double>(), Turn(std::clamp(q[2].get<int>(), 0, 3)),
                    q[3].get<double>(), Depth(std::clamp(q[4].get<int>(), 0, 2)), q[5].get<double>()};
    }
    p.partSeries = seriesFrom(j, "partSeries", p.partSeries), p.assemblySeries = seriesFrom(j, "assemblySeries", p.assemblySeries);
    p.chamfers = j.value("chamfers", std::vector<double>{});
    p.startOffset = get3(j, "startOffset"), p.endOffset = get3(j, "endOffset");
    p.partMark = markFrom(j, "partMark"), p.assemblyMark = markFrom(j, "assemblyMark");
    if (j.contains("cuts"))
      for (auto& c : j["cuts"]) p.cuts.push_back(cutFrom(c));
    p.camber = j.value("camber", 0.0);
    p.uda = j.value("uda", std::map<std::string, std::string>{});
    e.data = p;
  }
  e.owner = j.value("owner", ObjectId(0)), e.key = j.value("key", "");
  e.phase = j.value("phase", 1), e.guid = j.value("guid", "");
  return e;
}
}  // namespace

void writeObject(json& jo, const Object& o) {
  if (o.steel) jo["steel"] = entityJson(*o.steel);
}

void readObject(const json& jo, Object& o) {
  if (jo.contains("steel")) o.steel = std::make_shared<const Entity>(entityFrom(jo["steel"]));
}

void writeState(json& j, const Document::State& st) {
  if (!st.steel) return;
  const Project& p = *st.steel;
  json s{{"version", p.version}, {"nextCut", p.nextCut}, {"settings", p.settings}};
  const NumberingSettings& n = p.numbering;
  s["numbering"] = {{"tolerance", n.tolerance}, {"separator", n.separator}, {"holes", n.holes}, {"name", n.name}, {"welds", n.welds},
                    {"bolts", n.bolts}, {"reuseOld", n.reuseOld}, {"beamOrientation", n.beamOrientation},
                    {"columnOrientation", n.columnOrientation}};
  s["numbers"] = json::array();
  for (auto& r : p.numbers) s["numbers"].push_back({r.series, r.number, std::to_string(r.form), r.assembly});
  s["drawings"] = json::array();
  for (auto& d : p.drawings)
    s["drawings"].push_back({{"id", d.id}, {"type", std::string(1, d.type)}, {"mark", d.mark}, {"name", d.name}, {"title1", d.title1},
                             {"title2", d.title2}, {"title3", d.title3}, {"sheet", d.sheet}, {"scale", d.scale},
                             {"madeFrom", std::to_string(d.madeFrom)}, {"issued", d.issued}, {"locked", d.locked}, {"frozen", d.frozen},
                             {"revision", d.revision}, {"view", d.view}});
  if (!p.jointSettings.empty()) s["jointSettings"] = p.jointSettings;
  j["steel"] = s;
}

void readState(const json& j, Document& doc) {
  ProjectPtr out;
  if (j.contains("steel") && j["steel"].is_object()) {
    const json& s = j["steel"];
    Project p;
    p.version = s.value("version", 1), p.nextCut = s.value("nextCut", 1);
    p.settings = s.value("settings", std::map<std::string, std::string>{});
    p.jointSettings = s.value("jointSettings", decltype(p.jointSettings){});
    if (s.contains("numbering")) {
      const json& n = s["numbering"];
      auto& q = p.numbering;
      q.tolerance = n.value("tolerance", 1.0), q.separator = n.value("separator", "/"), q.holes = n.value("holes", true);
      q.name = n.value("name", false), q.welds = n.value("welds", false), q.bolts = n.value("bolts", true);
      q.reuseOld = n.value("reuseOld", false), q.beamOrientation = n.value("beamOrientation", false);
      q.columnOrientation = n.value("columnOrientation", false);
    }
    for (auto& r : s.value("numbers", json::array()))
      p.numbers.push_back({r.at(0).get<std::string>(), r.at(1).get<int>(), std::stoull(r.at(2).get<std::string>()), r.at(3).get<bool>()});
    for (auto& d : s.value("drawings", json::array())) {
      DrawingRecord r;
      r.id = d.value("id", 0);
      const std::string t = d.value("type", "W");
      r.type = t.empty() ? 'W' : t[0];
      r.mark = d.value("mark", ""), r.name = d.value("name", ""), r.title1 = d.value("title1", ""), r.title2 = d.value("title2", "");
      r.title3 = d.value("title3", ""), r.sheet = d.value("sheet", ""), r.scale = d.value("scale", 0.0);
      r.madeFrom = std::stoull(d.value("madeFrom", std::string("0")));
      r.issued = d.value("issued", false), r.locked = d.value("locked", false), r.frozen = d.value("frozen", false);
      r.revision = d.value("revision", ""), r.view = d.value("view", "");
      p.drawings.push_back(r);
    }
    out = std::make_shared<const Project>(std::move(p));
  }
  if (doc.state().steel != out) doc.editState("Open", [&](Document::State& st) { st.steel = out; });
}

}  // namespace ak::steel
