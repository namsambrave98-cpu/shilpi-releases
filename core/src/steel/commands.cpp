// The Structural mode's modelling commands. Words and picks follow what steel detailers
// know from Tekla Structures: a column is one point, a beam two, a plate its corners.
#include <akriti/steel/handles.hpp>
#include <akriti/steel/commands.hpp>

#include <akriti/geometry.hpp>
#include <akriti/later.hpp>
#include <akriti/work.hpp>
#include <akriti/units.hpp>

#include <akriti/steel/assembly.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/drawing.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/joint_settings.hpp>
#include <akriti/steel/nc.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ak::steel {

namespace {
std::string lowered(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string num(double v) {
  char s[40];
  std::snprintf(s, sizeof s, "%.10g", std::round(v * 1000) / 1000);
  return s;
}
double toNumber(const std::string& v, const std::string& what) {
  char* end = nullptr;
  const double x = std::strtod(v.c_str(), &end);
  if (end == v.c_str() || *end || !std::isfinite(x)) throw GeometryError(what + ": '" + v + "' is not a number.");
  return x;
}
bool toYes(const std::string& v) {
  const std::string l = lowered(v);
  return l == "yes" || l == "on" || l == "true" || l == "1";
}
template <class E, std::size_t N>
E pick(const std::string& v, const char* const (&names)[N], const std::string& what) {
  for (std::size_t i = 0; i < N; ++i)
    if (lowered(names[i]) == lowered(v)) return E(i);
  std::string all;
  for (auto n : names) all += std::string(all.empty() ? "" : ", ") + n;
  throw GeometryError(what + ": '" + v + "' is not one of " + all + ".");
}
const char* const kOnPlane[] = {"Middle", "Left", "Right"};
const char* const kDepth[] = {"Middle", "Front", "Behind"};
const char* const kTurn[] = {"Front", "Top", "Back", "Below"};

void checkProfile(const std::string& name) {
  if (sectionFor(name)) return;
  std::string close;
  for (auto& s : parts::Catalogue::instance().search(name.substr(0, std::max<std::size_t>(2, name.size() / 2)), 3))
    close += (close.empty() ? " Close: " : ", ") + s;
  throw GeometryError("The profile '" + name + "' is not known." + close);
}

Vec3 pointOf(const std::string& v, const std::string& what) {
  const auto n = spread(v);
  if (n.size() != 3) throw GeometryError(what + ": give x,y,z.");
  return {n[0], n[1], n[2]};
}
}  // namespace

std::vector<double> spread(const std::string& text) {
  std::vector<double> out;
  std::string word;
  auto take = [&] {
    if (word.empty()) return;
    const auto star = word.find('*');
    if (star == std::string::npos) {
      out.push_back(toNumber(word, "Spacing"));
    } else {
      const int n = int(toNumber(word.substr(0, star), "Spacing"));
      const double v = toNumber(word.substr(star + 1), "Spacing");
      if (n < 0 || n > 1000) throw GeometryError("Spacing: that count is too large.");
      for (int i = 0; i < n; ++i) out.push_back(v);
    }
    word.clear();
  };
  for (char c : text) {
    if (c == ' ' || c == ',' || c == ';' || c == '\t') take();
    else word += c;
  }
  take();
  return out;
}

namespace {
std::string levelName(double z) { return std::string(z > 0 ? "+" : "") + num(z); }
std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> out;
  std::stringstream ss(text);
  for (std::string w; ss >> w;) out.push_back(w);
  return out;
}
// Labels for so many grid lines: those there are, then the next number or letter after the last.
std::vector<std::string> gridNames(std::vector<std::string> names, std::size_t count) {
  names.resize(std::min(names.size(), count));
  while (names.size() < count) {
    std::string next = names.empty() ? "1" : names.back();
    const std::size_t digits = next.find_last_not_of("0123456789") + 1;
    if (digits < next.size() && next.size() - digits < 9) {
      next = next.substr(0, digits) + std::to_string(std::stoi(next.substr(digits)) + 1);
    } else {  // A..Z, then AA
      std::size_t i = next.size();
      auto last = [](char c) { return c == 'Z' || c == 'z'; };
      while (i > 0 && last(next[i - 1])) next[i - 1] = next[i - 1] == 'Z' ? 'A' : 'a', --i;
      if (i > 0 && std::isalpha(static_cast<unsigned char>(next[i - 1]))) ++next[i - 1];
      else next.insert(i, 1, 'A');
    }
    while (std::find(names.begin(), names.end(), next) != names.end()) next += "'";
    names.push_back(next);
  }
  return names;
}
}  // namespace

std::vector<double> places(const std::string& text) {
  std::vector<double> out;
  double at = 0;
  for (double step : spread(text)) out.push_back(at += step);
  return out;
}

bool setProperty(Entity& e, const std::string& keyIn, const std::string& value) {
  const std::string k = lowered(keyIn);
  if (k == "phase") {
    e.phase = int(toNumber(value, keyIn));
    return true;
  }
  if (PartData* p = e.as<PartData>()) {
    if (k == "profile") {
      if (p->form == PartData::PlateForm) {
        if (plateThickness(value) <= 0) throw GeometryError("A plate takes a plate profile such as PL10.");
      } else {
        checkProfile(value);
      }
      p->profile = value;
    } else if (k == "material") p->material = value;
    else if (k == "finish") p->finish = value;
    else if (k == "name") p->name = value;
    else if (k == "type") p->type = value;
    else if (k == "class") p->klass = int(toNumber(value, keyIn));
    else if (k == "onplane") p->position.plane = pick<OnPlane>(value, kOnPlane, keyIn);
    else if (k == "onplaneoffset") p->position.planeOffset = toNumber(value, keyIn);
    else if (k == "rotation") p->position.rotation = pick<Turn>(value, kTurn, keyIn);
    else if (k == "rotationoffset") p->position.rotationOffset = toNumber(value, keyIn);
    else if (k == "depth") p->position.depth = pick<Depth>(value, kDepth, keyIn);
    else if (k == "depthoffset") p->position.depthOffset = toNumber(value, keyIn);
    else if (k == "startoffset") p->startOffset = pointOf(value, keyIn);
    else if (k == "endoffset") p->endOffset = pointOf(value, keyIn);
    else if (k == "startdx") p->startOffset.x = toNumber(value, keyIn);
    else if (k == "enddx") p->endOffset.x = toNumber(value, keyIn);
    else if (k == "partprefix") p->partSeries.prefix = value;
    else if (k == "partstart") p->partSeries.start = int(toNumber(value, keyIn));
    else if (k == "assemblyprefix") p->assemblySeries.prefix = value;
    else if (k == "assemblystart") p->assemblySeries.start = int(toNumber(value, keyIn));
    else if (k == "camber") p->camber = toNumber(value, keyIn);
    else if (k == "start" && !p->points.empty()) {  // millimetres, as every value typed here is
      p->points.front() = pointOf(value, keyIn);
      if (p->points.size() > 1 && (p->points[0] - p->points[1]).length() < 1) throw GeometryError("The two ends are the same (give them in mm).");
    } else if (k == "end" && p->points.size() > 1) {
      p->points.back() = pointOf(value, keyIn);
      if ((p->points.back() - p->points[p->points.size() - 2]).length() < 1) throw GeometryError("The two ends are the same (give them in mm).");
    }
    else if (k == "toplevel" || k == "bottomlevel") {
      if (p->points.size() != 2 || std::fabs(p->points[1].x - p->points[0].x) + std::fabs(p->points[1].y - p->points[0].y) > 1)
        throw GeometryError("Levels can be set on a vertical member.");
      const bool top = k == "toplevel";
      Vec3& q = p->points[0].z > p->points[1].z ? p->points[top ? 0 : 1] : p->points[top ? 1 : 0];
      q.z = toNumber(value, keyIn);
      if ((p->points[0] - p->points[1]).length() < 1) throw GeometryError("The top and bottom levels are the same.");
    } else if (k.rfind("uda.", 0) == 0) p->uda[keyIn.substr(4)] = value;
    else return false;
    return true;
  }
  if (BoltData* b = e.as<BoltData>()) {
    if (k == "size") b->size = toNumber(value, keyIn);
    else if (k == "standard") b->standard = boltStandard(value);
    else if (k == "type" || k == "boltat") b->site = lowered(value) != "workshop";
    else if (k == "x") b->dx = spread(value);
    else if (k == "y") b->dy = spread(value);
    else if (k == "tolerance") b->tolerance = toNumber(value, keyIn);
    else if (k == "cutlength") b->cutLength = toNumber(value, keyIn);
    else if (k == "extralength") b->extraLength = toNumber(value, keyIn);
    else if (k == "slotx") b->slotX = toNumber(value, keyIn);
    else if (k == "sloty") b->slotY = toNumber(value, keyIn);
    else if (k == "slotin") b->slotIn = int(toNumber(value, keyIn));
    else if (k == "thread") b->threadInMaterial = toYes(value);
    else if (k == "bolt") b->bolt = toYes(value);
    else if (k == "washer1") b->washer1 = toYes(value);
    else if (k == "washer2") b->washer2 = toYes(value);
    else if (k == "nut1") b->nut1 = toYes(value);
    else if (k == "nut2") b->nut2 = toYes(value);
    else if (k == "startdx") b->startDx = toNumber(value, keyIn);
    else return false;
    return true;
  }
  if (WeldData* w = e.as<WeldData>()) {
    if (k == "size" || k == "above") w->above.size = toNumber(value, keyIn);
    else if (k == "below") w->below.size = toNumber(value, keyIn), w->below.type = w->below.size > 0 ? (w->below.type ? w->below.type : 10) : 0;
    else if (k == "type") {   // by number, or by name as the pane and the lists say it; both sides alike
      int type = 0;
      for (int t : weldTypes())
        if (!value.empty() && weldTypeName(t).size() >= value.size() && lowered(weldTypeName(t)).rfind(lowered(value), 0) == 0) type = t;
      if (!type) type = int(toNumber(value, keyIn));
      w->above.type = type;
      if (w->below.type) w->below.type = type;
    }
    else if (k == "site") w->site = toYes(value);
    else if (k == "around") w->around = toYes(value);
    else return false;
    return true;
  }
  if (JointData* j = e.as<JointData>()) {
    const ComponentDef* def = componentByNumber(j->number);
    if (k == "up") {
      j->up = pointOf(value, keyIn);
      return true;
    }
    if (def)
      for (auto& f : def->fields)
        if (lowered(f.key) == k) {
          if (!f.choices.empty() && !value.empty() &&
              std::none_of(f.choices.begin(), f.choices.end(), [&](const std::string& c) { return lowered(c) == lowered(value); }))
          {
            std::string has;
            for (const auto& c : f.choices) has += (has.empty() ? "" : ", ") + c;
            throw GeometryError(f.label + ": '" + value + "' is not one of the choices (" + has + ").");
          }
          if (value.empty()) j->values.erase(f.key);
          else j->values[f.key] = value;
          return true;
        }
    return false;
  }
  if (GridData* g = e.as<GridData>()) {
    // A spacing changed here keeps the labels of the lines that stay and names the new ones.
    auto lines = [&](std::vector<double> at) {
      if (at.empty()) throw GeometryError("A grid needs X, Y and Z.");
      return at;
    };
    if (k == "x") g->x = lines(places(value)), g->xNames = gridNames(g->xNames, g->x.size());
    else if (k == "y") g->y = lines(places(value)), g->yNames = gridNames(g->yNames, g->y.size());
    else if (k == "z") {
      const std::vector<double> was = g->z;
      const std::vector<std::string> names = g->zNames;
      g->z = lines(spread(value)), g->zNames.clear();
      for (std::size_t i = 0; i < g->z.size(); ++i) {
        const bool own = i < was.size() && i < names.size() && names[i] != levelName(was[i]);   // one the person gave
        g->zNames.push_back(own ? names[i] : levelName(g->z[i]));
      }
    } else if (k == "labelsx") g->xNames = gridNames(words(value), g->x.size());
    else if (k == "labelsy") g->yNames = gridNames(words(value), g->y.size());
    else return false;
    return true;
  }
  return false;
}

std::vector<std::pair<std::string, std::string>> properties(const Entity& e) {
  std::vector<std::pair<std::string, std::string>> out;
  auto put = [&](const std::string& k, const std::string& v) { out.push_back({k, v}); };
  auto pt = [&](const Vec3& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); };
  auto list = [&](const std::vector<double>& v) {
    std::string s;
    for (double x : v) s += (s.empty() ? "" : " ") + num(x);
    return s;
  };
  if (const PartData* p = e.as<PartData>()) {
    put("name", p->name), put("profile", p->profile), put("material", p->material), put("finish", p->finish), put("class", num(p->klass));
    put("partPrefix", p->partSeries.prefix), put("partStart", num(p->partSeries.start));
    put("assemblyPrefix", p->assemblySeries.prefix), put("assemblyStart", num(p->assemblySeries.start));
    put("onPlane", kOnPlane[int(p->position.plane)]), put("onPlaneOffset", num(p->position.planeOffset));
    put("rotation", kTurn[int(p->position.rotation)]), put("rotationOffset", num(p->position.rotationOffset));
    put("depth", kDepth[int(p->position.depth)]), put("depthOffset", num(p->position.depthOffset));
    put("startOffset", pt(p->startOffset)), put("endOffset", pt(p->endOffset));
    if (p->form == PartData::Beam && p->points.size() >= 2) {
      put("start", pt(p->points.front())), put("end", pt(p->points.back()));
    }
    put("type", p->type), put("camber", num(p->camber));
  } else if (const BoltData* b = e.as<BoltData>()) {
    put("size", num(b->size)), put("standard", b->standard), put("type", b->site ? "site" : "workshop");
    put("x", list(b->dx)), put("y", list(b->dy)), put("tolerance", num(b->tolerance)), put("cutLength", num(b->cutLength));
    put("extraLength", num(b->extraLength)), put("slotX", num(b->slotX)), put("slotY", num(b->slotY));
    put("washer1", b->washer1 ? "yes" : "no"), put("washer2", b->washer2 ? "yes" : "no");
    put("nut1", b->nut1 ? "yes" : "no"), put("nut2", b->nut2 ? "yes" : "no");
  } else if (const WeldData* w = e.as<WeldData>()) {
    put("above", num(w->above.size)), put("below", num(w->below.size)), put("type", w->above.type ? weldTypeName(w->above.type) : "none");
    put("site", w->site ? "yes" : "no"), put("around", w->around ? "yes" : "no");
  } else if (const JointData* j = e.as<JointData>()) {
    if (const ComponentDef* def = componentByNumber(j->number))
      for (auto& f : def->fields) {
        auto it = j->values.find(f.key);
        put(f.key, it == j->values.end() ? "" : it->second);
      }
  } else if (const GridData* g = e.as<GridData>()) {
    std::vector<double> dx, dy;
    for (std::size_t i = 0; i < g->x.size(); ++i) dx.push_back(g->x[i] - (i ? g->x[i - 1] : 0));
    for (std::size_t i = 0; i < g->y.size(); ++i) dy.push_back(g->y[i] - (i ? g->y[i - 1] : 0));
    put("x", list(dx)), put("y", list(dy)), put("z", list(g->z));
    auto said = [](const std::vector<std::string>& names) {
      std::string s;
      for (const auto& n : names) s += (s.empty() ? "" : " ") + n;
      return s;
    };
    put("labelsX", said(g->xNames)), put("labelsY", said(g->yNames));
  }
  put("phase", num(e.phase));
  return out;
}

namespace {
// Connections, hand-made bolts and welds that hold `from` hold `to` instead, where they stand at a
// place that says so. The joints that moved are told, for their cuts.
std::vector<ObjectId> handOver(Document& doc, ObjectId from, ObjectId to, const std::function<bool(const Vec3&)>& there) {
  std::vector<ObjectId> moved;
  for (ObjectId id : steelObjects(doc)) {
    const Entity& was = *entityOf(doc, id);
    if (was.owner != kNoObject) continue;   // the joint makes these again
    Entity e = was;
    auto swap = [&](ObjectId& at) {
      if (at == from) at = to;
    };
    if (JointData* j = e.as<JointData>()) {
      if (j->picks.empty() || !there(j->picks.front())) continue;
      for (ObjectId& in : j->inputs) swap(in);
      if (!(e == was)) moved.push_back(id);
    } else if (BoltData* b = e.as<BoltData>()) {
      if (!there(was.boltAt.empty() ? b->origin : was.boltAt.front())) continue;
      swap(b->boltTo);
      for (ObjectId& o : b->others) swap(o);
    } else if (WeldData* w = e.as<WeldData>()) {
      if (w->path.empty() || !there((w->path.front().first + w->path.front().second) * 0.5)) continue;
      swap(w->main);
      for (ObjectId& o : w->others) swap(o);
    }
    if (!(e == was)) update(doc, id, e);
  }
  return moved;
}

// ---- command plumbing -------------------------------------------------------------------------
OptionSpec text(const std::string& name, const std::string& value) { return OptionSpec::text(name, value); }
// One that is for this run only: a number, a file or settings that the next run must not find again.
OptionSpec once(const std::string& name, const std::string& value) { return OptionSpec::text(name, value, false); }
OptionSpec list(const std::string& name, std::vector<std::string> values, const std::string& def) {
  return OptionSpec::list(name, std::move(values), def);
}

InputSpec pointSpec(const std::string& key, const std::string& prompt, bool repeat, int minCount, const std::vector<OptionSpec>& opts) {
  InputSpec s;
  s.kind = InputKind::Point;
  s.key = key;
  s.prompt = prompt;
  s.repeat = repeat;
  s.minCount = minCount;
  s.options = opts;
  return s;
}
InputSpec objectSpec(const std::string& key, const std::string& prompt, int maxCount, const std::vector<OptionSpec>& opts,
                     bool fresh = false) {
  InputSpec s;
  s.kind = InputKind::Objects;
  s.key = key;
  s.prompt = prompt;
  s.minCount = 1;
  s.maxCount = maxCount;
  s.repeat = maxCount != 1;  // picks add up until Enter or the count is reached
  s.fresh = fresh;
  s.options = opts;
  s.filter = [](const Object& o) { return o.steel && o.steel->as<PartData>(); };
  return s;
}
InputSpec anySteel(const std::string& key, const std::string& prompt, const std::vector<OptionSpec>& opts) {
  InputSpec s = objectSpec(key, prompt, 0, opts);
  s.filter = [](const Object& o) { return o.steel != nullptr; };
  return s;
}
InputSpec textSpec(const std::string& key, const std::string& prompt, const std::string& def) {
  InputSpec s;
  s.kind = InputKind::Text;
  s.key = key;
  s.prompt = prompt;
  s.defaultValue = def;
  return s;
}
InputSpec numberSpec(const std::string& key, const std::string& prompt, const std::string& def, const std::vector<OptionSpec>& opts = {}) {
  InputSpec s;
  s.kind = InputKind::Number;
  s.key = key;
  s.prompt = prompt;
  s.defaultValue = def;
  s.asTyped = true;
  s.options = opts;
  return s;
}

CommandDef def(const std::string& name, std::vector<std::string> aliases, const std::string& help,
               std::function<std::optional<InputSpec>(const Answers&)> next, CommandFn run, bool modifies = true) {
  CommandDef d;
  d.name = name;
  d.aliases = std::move(aliases);
  d.help = help;
  d.group = "Steel";
  d.persona = Persona::Structural;
  d.next = std::move(next);
  d.run = std::move(run);
  d.modifiesDocument = modifies;
  return d;
}

const std::vector<std::string> kPlanes{"Middle", "Left", "Right"}, kDepths{"Middle", "Front", "Behind"}, kTurns{"Front", "Top", "Back", "Below"};

std::vector<OptionSpec> memberOptions(const std::string& profile, const std::string& klass, const std::string& depth,
                                      const std::string& rotation, const std::string& name) {
  return {text("Profile", profile), text("Material", "IS2062"), text("Class", klass), list("Rotation", kTurns, rotation),
          text("RotationOffset", "0"), list("OnPlane", kPlanes, "Middle"), text("OnPlaneOffset", "0"),
          list("Depth", kDepths, depth), text("DepthOffset", "0"), text("Name", name), text("Finish", "")};
}

void readMember(const Answers& a, PartData& p) {
  Entity e;
  e.data = p;
  for (const char* k : {"Profile", "Material", "Class", "Rotation", "RotationOffset", "OnPlane", "OnPlaneOffset", "Depth", "DepthOffset",
                        "Name", "Finish"}) {
    const std::string v = a.opt(k);
    if (!v.empty() || std::string(k) == "Finish") setProperty(e, k, v);
  }
  p = *e.as<PartData>();
}

ObjectId addPart(CommandContext& c, const PartData& p) {
  Entity e;
  e.data = p;
  const ObjectId id = add(c.doc(), e);
  c.created.push_back(id);
  return id;
}

// Steel's numbers are millimetres; what is picked or typed as a point is in the model's unit.
Vec3 placeAt(CommandContext& c, const char* key) { return c.a().point(key) * units::mm(c.doc()); }
std::vector<Vec3> placesAt(CommandContext& c, const char* key) {
  std::vector<Vec3> out = c.a().points(key);
  for (Vec3& p : out) p = p * units::mm(c.doc());
  return out;
}

// What a member's rotation and depth are read about. An elevation is only another way to look at the
// model: a beam drawn there stands upright and hangs below its points just as one drawn in plan.
Vec3 uprightNormal(CommandContext& c) {
  const Vec3 n = c.cplane().normal();
  return std::fabs(n.z) < 1e-6 ? Vec3{0, 0, 1} : n;
}

std::vector<ObjectId> partsAmong(CommandContext& c, const std::string& key) {
  std::vector<ObjectId> out;
  for (ObjectId id : c.a().objects(key)) {
    const Entity* e = entityOf(c.doc(), refObject(id));
    if (e) out.push_back(refObject(id));
  }
  if (out.empty()) throw GeometryError("Pick steel objects.");
  return out;
}
ObjectId partAt(CommandContext& c, const std::string& key) {
  const ObjectId id = partsAmong(c, key).front();
  if (!partOf(c.doc(), id)) throw GeometryError("Pick a steel member or plate.");
  return id;
}

void addCut(Document& doc, ObjectId part, parts::Cut cut) {
  const Entity* e = entityOf(doc, part);
  if (!e || !e->as<PartData>()) throw GeometryError("Cuts go on members and plates.");
  Entity n = *e;
  Project pr = project(doc);
  Cut c;
  c.id = pr.nextCut++;
  c.cut = std::move(cut);
  n.as<PartData>()->cuts.push_back(c);
  setProject(doc, pr);
  update(doc, part, n);
}

// The end of a member nearer to a point: 0 or 1.
int nearerEnd(const PartData& p, const Vec3& q) {
  double len = 0;
  const parts::Frame f = memberFrame(p, 0, &len);
  return (q - f.origin).length() <= (q - (f.origin + f.x * len)).length() ? 0 : 1;
}

std::string noComponent(int number) {
  std::string all;
  for (const ComponentDef& d : components()) all += (all.empty() ? "" : ", ") + std::to_string(d.number) + " " + d.name;
  return "There is no component number " + std::to_string(number) + ". There are: " + all + ".";
}
std::string noSetting(const ComponentDef& def, const std::string& key) {
  std::string all;
  for (const Field& f : def.fields) all += (all.empty() ? "" : ", ") + f.key;
  return def.name + " has no setting '" + key + "'. Its settings: " + all + ".";
}
// "tp:12;rows:3" as fields and values. A key with nothing after it goes back to the default.
JointValues jointValues(const std::string& set) {
  JointValues out;
  std::stringstream ss(set);
  std::string item;
  while (std::getline(ss, item, ';')) {
    const auto colon = item.find(':');
    if (colon != std::string::npos) out[item.substr(0, colon)] = item.substr(colon + 1);
  }
  return out;
}
// Puts them on one joint, refusing a field the component has not got or a value it would not take.
void putValues(Entity& e, const ComponentDef& def, const JointValues& values) {
  for (const auto& [key, value] : values)
    if (!setProperty(e, key, value)) throw GeometryError(noSetting(def, key));
}

void jointCommandRun(CommandContext& c, bool detail) {
  const Answers a = c.a();
  const int number = int(a.number("number"));
  const ComponentDef* cd = componentByNumber(number);
  if (!cd) throw GeometryError(noComponent(number));
  JointData j;
  j.number = number;
  j.name = cd->name;
  if (detail) {
    j.inputs = {partAt(c, "part")};
    j.picks = {placeAt(c, "at")};
  } else {
    j.inputs = {partAt(c, "main")};
    for (ObjectId id : a.objects("secondary")) {
      const ObjectId s = refObject(id);
      if (s != j.inputs.front() && partOf(c.doc(), s)) j.inputs.push_back(s);
    }
    if (int(j.inputs.size()) - 1 < cd->minSecondaries) throw GeometryError(cd->name + " needs " + cd->picks + ".");
    if (cd->maxSecondaries > 0 && int(j.inputs.size()) - 1 > cd->maxSecondaries) j.inputs.resize(std::size_t(cd->maxSecondaries) + 1);
  }
  Entity e;
  e.data = j;
  // Saved settings first, then what is set here.
  if (const std::string saved = a.opt("Settings"); !saved.empty()) putValues(e, *cd, loadSettings("", c.doc(), number, saved));
  putValues(e, *cd, jointValues(a.opt("Set")));
  // The joint's place: where the first secondary meets the main part, or the picked point.
  if (!detail) {
    const PartData* m = partOf(c.doc(), j.inputs[0]);
    const PartData* s = partOf(c.doc(), j.inputs[1]);
    double lm = 0, ls = 0;
    const parts::Frame fm = memberFrame(*m, 0, &lm), fs = memberFrame(*s, 0, &ls);
    auto off = [&](const Vec3& q) {
      const double t = std::clamp((q - fm.origin).dot(fm.x), 0.0, lm);
      return (q - fm.origin - fm.x * t).length();
    };
    const Vec3 a0 = fs.origin, a1 = fs.origin + fs.x * ls;
    e.as<JointData>()->picks = {off(a0) <= off(a1) ? a0 : a1};
  }
  const ObjectId id = add(c.doc(), e);
  c.created.push_back(id);
}

// Joints for the member ends that meet another member and have none yet: 144 on a column, 146
// on a beam, 77 between two beams in one line. Braces and slopes in plan are left to the person.
void autoConnect(CommandContext& c) {
  struct Member {
    ObjectId id;
    parts::Frame frame;
    double length;
    parts::Section section;
    bool column, beam;
  };
  std::vector<ObjectId> asked;
  for (ObjectId ref : c.a().objects("objects")) asked.push_back(refObject(ref));
  std::vector<Member> all;
  std::vector<std::pair<ObjectId, Vec3>> taken;  // member, place of a joint it is in
  for (ObjectId id : steelObjects(c.doc())) {
    const Entity* e = entityOf(c.doc(), id);
    if (const auto* j = e->as<JointData>())
      for (ObjectId in : j->inputs)
        if (!j->picks.empty()) taken.push_back({in, j->picks.front()});
    const auto* p = e->as<PartData>();
    if (!p || p->form != PartData::Beam || e->owner != kNoObject) continue;
    const auto section = sectionFor(p->profile);
    if (!section) continue;
    Member m{id, {}, 0, *section, false, false};
    m.frame = memberFrame(*p, 0, &m.length);
    m.column = std::fabs(m.frame.x.z) > 0.9;
    m.beam = std::fabs(m.frame.x.z) < 0.5 && p->type != "Brace";
    all.push_back(std::move(m));
  }
  int made = 0;
  std::map<int, int> byNumber;
  for (const Member& s : all) {
    if (!s.beam || (!asked.empty() && std::find(asked.begin(), asked.end(), s.id) == asked.end())) continue;
    for (int end : {0, 1}) {
      const Vec3 at = s.frame.origin + s.frame.x * (end ? s.length : 0.0);
      const bool has = std::any_of(taken.begin(), taken.end(), [&](const auto& t) { return t.first == s.id && (t.second - at).length() < s.length / 2; });
      if (has) continue;
      // The member this end runs into: a column first, then a beam across, then one in line.
      const Member* main = nullptr;
      int number = 0, rank = 0;
      for (const Member& m : all) {
        if (m.id == s.id) continue;
        const double along = (at - m.frame.origin).dot(m.frame.x);
        const Vec3 off = at - m.frame.origin - m.frame.x * along;
        const double reach = std::max(m.section.h, m.section.b) / 2 + 60;
        const bool inLine = std::fabs(m.frame.x.dot(s.frame.x)) > 0.999;
        if (inLine) {
          const Vec3 a = m.frame.origin, b = a + m.frame.x * m.length;
          if (rank < 1 && m.beam && m.id > s.id && std::min((at - a).length(), (at - b).length()) < 20) main = &m, number = 77, rank = 1;
          continue;
        }
        if (along < -reach || along > m.length + reach || off.length() > reach + s.section.h / 2) continue;
        if (m.column && rank < 3) main = &m, number = 144, rank = 3;
        else if (m.beam && rank < 2 && along > reach && along < m.length - reach && std::fabs(m.frame.x.dot(s.frame.x)) < 0.5) main = &m, number = 146, rank = 2;
      }
      if (!main) continue;
      const ComponentDef* cd = componentByNumber(number);
      JointData j;
      j.number = number;
      j.name = cd->name;
      j.inputs = {main->id, s.id};
      j.picks = {at};
      Entity e;
      e.data = j;
      c.created.push_back(add(c.doc(), e));
      taken.push_back({s.id, at});
      if (number == 77) taken.push_back({main->id, at});
      ++made, ++byNumber[number];
    }
  }
  std::string what;
  for (const auto& [number, n] : byNumber) what += (what.empty() ? "" : ", ") + std::to_string(n) + " x " + std::to_string(number);
  c.resultMessage = made ? "Connected " + std::to_string(made) + " ends (" + what + "). SteelComponents lists what else there is."
                         : "No open member ends that meet another member.";
}
}  // namespace

namespace {
std::string& outputFolder() {
  static std::string folder;
  return folder;
}
std::string inOutputFolder(const std::string& given) {
  const std::filesystem::path p(given);
  return outputFolder().empty() || p.is_absolute() ? given : (std::filesystem::path(outputFolder()) / p).lexically_normal().generic_string();
}
}  // namespace
void setOutputFolder(const std::string& folder) { outputFolder() = folder; }

void registerSteelCommands(CommandRegistry& r) {
  // ---- members and plates
  r.add(def("SteelColumn", {"SColumn"}, "Steel column: pick its place; top and bottom levels are options",
            [](const Answers& a) -> std::optional<InputSpec> {
              auto o = memberOptions("ISMB300", "2", "Middle", "Front", "COLUMN");
              o.push_back(text("Top", "4000")), o.push_back(text("Bottom", "0"));
              if (!a.has("pts")) return pointSpec("pts", "Pick the position of the column", true, 1, o);
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              const double top = toNumber(a.opt("Top"), "Top"), bottom = toNumber(a.opt("Bottom"), "Bottom");
              if (std::fabs(top - bottom) < 1) throw GeometryError("The top and bottom levels are the same.");
              for (const Vec3& q : placesAt(c, "pts")) {
                PartData p;
                readMember(a, p);
                p.type = "Column";
                p.partSeries = {"c", 1001}, p.assemblySeries = {"C", 1};
                p.points = {{q.x, q.y, std::min(top, bottom)}, {q.x, q.y, std::max(top, bottom)}};
                addPart(c, p);
              }
            }));
  r.add(def("SteelBeam", {"SBeam"}, "Steel beam between two points",
            [](const Answers& a) -> std::optional<InputSpec> {
              const auto o = memberOptions("ISMB300", "3", "Behind", "Top", "BEAM");
              if (!a.has("from")) return pointSpec("from", "Pick the start point for the beam", false, 1, o);
              if (!a.has("to")) return pointSpec("to", "Pick the end point for the beam", false, 1, o);
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              PartData p;
              readMember(a, p);
              p.points = {placeAt(c, "from"), placeAt(c, "to")};
              if ((p.points[0] - p.points[1]).length() < 1) throw GeometryError("The two points are the same.");
              p.planeNormal = uprightNormal(c);
              const Vec3 d = (p.points[1] - p.points[0]).normalized();
              p.type = std::fabs(d.z) > 0.98 ? "Column" : std::fabs(d.z) > 0.05 && std::fabs(d.z) < 0.98 ? "Brace" : "Beam";
              addPart(c, p);
            }));
  r.add(def("SteelBrace", {"SBrace"}, "Steel brace between two points (middle of the section on the points)",
            [](const Answers& a) -> std::optional<InputSpec> {
              const auto o = memberOptions("ISA75X75X8", "4", "Middle", "Top", "BRACE");
              if (!a.has("from")) return pointSpec("from", "Pick the start point for the brace", false, 1, o);
              if (!a.has("to")) return pointSpec("to", "Pick the end point for the brace", false, 1, o);
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              PartData p;
              readMember(a, p);
              p.type = "Brace";
              p.partSeries = {"br", 1001}, p.assemblySeries = {"BR", 1};
              p.points = {placeAt(c, "from"), placeAt(c, "to")};
              p.planeNormal = uprightNormal(c);
              addPart(c, p);
            }));
  r.add(def("SteelPolyBeam", {}, "A beam through several points",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("pts")) return pointSpec("pts", "Pick the points of the polybeam", true, 2,
                                                  memberOptions("ISMB200", "3", "Middle", "Top", "BEAM"));
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              PartData p;
              readMember(a, p);
              p.points = placesAt(c, "pts");
              p.planeNormal = uprightNormal(c);
              addPart(c, p);
            }));
  r.add(def("SteelPlate", {"SPlate", "ContourPlate"}, "Contour plate: pick its corners",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("pts")) return pointSpec("pts", "Pick the first corner point for the plate, then the others", true, 3,
                                                  {text("Profile", "PL10"), text("Material", "IS2062"), text("Class", "6"),
                                                   list("Depth", kDepths, "Middle"), text("DepthOffset", "0"), text("Chamfer", "0"),
                                                   text("Name", "PLATE"), text("Finish", "")});
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              PartData p;
              p.form = PartData::PlateForm;
              p.type = "Plate";
              p.points = placesAt(c, "pts");
              p.planeNormal = c.cplane().normal();
              p.partSeries = {"p", 1001}, p.assemblySeries = {"P", 1};
              Entity e;
              e.data = p;
              for (const char* k : {"Profile", "Material", "Class", "Depth", "DepthOffset", "Name", "Finish"}) setProperty(e, k, a.opt(k));
              p = *e.as<PartData>();
              const double ch = toNumber(a.opt("Chamfer"), "Chamfer");
              if (ch > 0) p.chamfers.assign(p.points.size(), ch);
              addPart(c, p);
            }));

  // ---- grid and construction
  r.add(def("SteelGrid", {"SGrid"}, "Grid: X and Y as distances (0 4*6000), Z as levels (0 4000 8000)",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{text("X", "0 3*6000"), text("Y", "0 2*6000"), text("Z", "0 4000"), text("LabelsX", "1 2 3 4 5 6 7 8 9 10 11 12"),
                                              text("LabelsY", "A B C D E F G H I J K L"), text("LabelsZ", "")};
              if (!a.has("at")) {
                InputSpec s = pointSpec("at", "Pick the grid origin", false, 1, o);
                s.defaultValue = "0,0,0";
                return s;
              }
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              GridData g;
              g.x = places(a.opt("X"));
              g.y = places(a.opt("Y"));
              g.z = spread(a.opt("Z"));
              if (g.x.empty() || g.y.empty() || g.z.empty()) throw GeometryError("A grid needs X, Y and Z.");
              const auto across = words(a.opt("LabelsY")), levels = words(a.opt("LabelsZ"));
              g.xNames = gridNames(words(a.opt("LabelsX")), g.x.size());
              g.yNames = gridNames(across.empty() ? std::vector<std::string>{"A"} : across, g.y.size());
              for (std::size_t i = 0; i < g.z.size(); ++i) g.zNames.push_back(i < levels.size() ? levels[i] : levelName(g.z[i]));
              g.origin = placeAt(c, "at");
              // One grid: a new one takes the place of the old.
              for (ObjectId id : steelObjects(c.doc()))
                if (entityOf(c.doc(), id)->as<GridData>()) c.doc().remove(id);
              Entity e;
              e.data = g;
              c.created.push_back(add(c.doc(), e));
            }));
  r.add(def("SteelLine", {"ConstructionLine"}, "Construction line between two points",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("from")) return pointSpec("from", "Pick the start of the line", false, 1, {});
              if (!a.has("to")) return pointSpec("to", "Pick the end of the line", false, 1, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              Entity e;
              e.data = ConstructionData{placeAt(c, "from"), placeAt(c, "to")};
              c.created.push_back(add(c.doc(), e));
            }));

  // ---- bolts and welds
  r.add(def("SteelBolt", {"SBolt"}, "Bolt group: the part to bolt to, the parts bolted, the first position and the direction",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{text("Size", "20"), text("Standard", "IS1364-8.8"), list("Type", {"Site", "Workshop"}, "Site"),
                                              text("X", "0 70"), text("Y", "60"), text("StartDx", "0"), list("Shape", {"Array", "Circle", "XY"}, "Array"),
                                              text("Count", "4"), text("Diameter", "200"), text("Tolerance", "2"), text("CutLength", "100"),
                                              text("SlotX", "0"), text("SlotY", "0"), text("SlotIn", "1"), OptionSpec::toggle("Washer2", false),
                                              OptionSpec::toggle("Nut2", false), OptionSpec::toggle("HolesOnly", false)};
              if (!a.has("main")) return objectSpec("main", "Pick the part to bolt to", 1, o, true);
              if (!a.has("others")) return objectSpec("others", "Pick the parts to be bolted", 0, o, true);
              if (!a.has("at")) return pointSpec("at", "Pick the first position of the bolt group", false, 1, o);
              if (!a.has("dir")) return pointSpec("dir", "Pick the second position (the group's x direction)", false, 1, o);
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              BoltData b;
              b.boltTo = partAt(c, "main");
              for (ObjectId id : a.objects("others"))
                if (refObject(id) != b.boltTo && partOf(c.doc(), refObject(id))) b.others.push_back(refObject(id));
              b.origin = placeAt(c, "at");
              b.xDir = placeAt(c, "dir") - placeAt(c, "at");
              if (b.xDir.length() < 1e-6) throw GeometryError("The second position is the same as the first.");
              b.xDir = b.xDir.normalized();
              // Bolts run at right angles to the part bolted to, through the face the points lie on.
              const PartData* m = partOf(c.doc(), b.boltTo);
              Vec3 n;
              if (m->form == PartData::PlateForm) {
                n = plateFrame(*m).z;
              } else {
                const parts::Frame f = memberFrame(*m);
                const Vec3 l = f.localPoint(b.origin);
                const auto s = sectionFor(m->profile);
                const double ry = s ? std::fabs(l.y) / (s->h / 2) : 1, rz = s ? std::fabs(l.z) / (s->b / 2) : 0;
                n = ry >= rz ? f.y * (l.y >= 0 ? 1.0 : -1.0) : f.z * (l.z >= 0 ? 1.0 : -1.0);
              }
              if (std::fabs(b.xDir.dot(n)) > 0.99) n = c.cplane().normal();
              b.normal = (n - b.xDir * n.dot(b.xDir)).normalized();
              Entity e;
              e.data = b;
              for (auto [opt, key] : {std::pair{"Size", "size"}, {"Standard", "standard"}, {"Type", "type"}, {"X", "x"}, {"Y", "y"},
                                      {"StartDx", "startdx"}, {"Tolerance", "tolerance"}, {"CutLength", "cutlength"}, {"SlotX", "slotx"},
                                      {"SlotY", "sloty"}, {"SlotIn", "slotin"}, {"Washer2", "washer2"}, {"Nut2", "nut2"}})
                setProperty(e, key, a.opt(opt));
              BoltData& d = *e.as<BoltData>();
              const std::string shape = lowered(a.opt("Shape"));
              d.shape = shape == "circle" ? BoltData::Circle : shape == "xy" ? BoltData::List : BoltData::Array;
              d.count = int(toNumber(a.opt("Count"), "Count"));
              d.diameter = toNumber(a.opt("Diameter"), "Diameter");
              // "0 70" reads as places from the first bolt: the leading 0 is the first bolt itself.
              if (d.shape == BoltData::Array) {
                std::erase(d.dx, 0.0);
                std::erase(d.dy, 0.0);
                if (d.dx.empty()) d.dx = {0};
                if (d.dy.empty()) d.dy = {0};
              }
              if (a.on("HolesOnly")) d.bolt = d.washer1 = d.washer2 = d.washer3 = d.nut1 = d.nut2 = false;
              c.created.push_back(add(c.doc(), e));
            }));
  r.add(def("SteelWeld", {"SWeld"}, "Weld parts to a main part",
            [](const Answers& a) -> std::optional<InputSpec> {
              OptionSpec weldKind = list("Type", {"Fillet", "Square", "V", "Bevel"}, "Fillet");
              weldKind.sameAs = {{"10", "Fillet"}, {"2", "Square"}, {"3", "V"}, {"4", "Bevel"}};
              const std::vector<OptionSpec> o{text("Size", "6"), text("Below", "6"), weldKind, OptionSpec::toggle("Site", false),
                                              OptionSpec::toggle("Around", false)};
              if (!a.has("main")) return objectSpec("main", "Select the part to weld to", 1, o, true);
              if (!a.has("others")) return objectSpec("others", "Select the parts to be welded to it", 0, o, true);
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Answers a = c.a();
              WeldData w;
              w.main = partAt(c, "main");
              for (ObjectId id : a.objects("others"))
                if (refObject(id) != w.main && partOf(c.doc(), refObject(id))) w.others.push_back(refObject(id));
              if (w.others.empty()) throw GeometryError("Pick a second part to weld.");
              // The bead runs where the secondary meets the main part: the edges of its box nearest it.
              const Entity* m = entityOf(c.doc(), w.main);
              const double mm = units::mm(c.doc());
              const auto boxOf = [&](ObjectId id) {  // in millimetres
                BBox b = geom::boundingBox(c.doc().get(id)->shape);
                if (b.valid()) b.min = b.min * mm, b.max = b.max * mm;
                return b;
              };
              const BBox mb = boxOf(w.main);
              for (ObjectId id : w.others) {
                const BBox sb = boxOf(id);
                if (!sb.valid() || !mb.valid()) continue;
                const Vec3 lo{std::max(mb.min.x, sb.min.x), std::max(mb.min.y, sb.min.y), std::max(mb.min.z, sb.min.z)};
                const Vec3 hi{std::min(mb.max.x, sb.max.x), std::min(mb.max.y, sb.max.y), std::min(mb.max.z, sb.max.z)};
                Vec3 mid = (lo + hi) * 0.5;
                const Vec3 size = hi - lo;
                // Two plates lapped: a bead in the middle of the lap would lie unseen between them, so it
                // runs at the edge of the plate welded on.
                if (partOf(c.doc(), w.main)->form == PartData::PlateForm && partOf(c.doc(), id)->form == PartData::PlateForm) {
                  double Vec3::*axes[] = {&Vec3::x, &Vec3::y, &Vec3::z};
                  std::sort(std::begin(axes), std::end(axes), [&](auto a, auto b) { return size.*a > size.*b; });
                  if (const auto side = axes[1]; size.*side > 30)
                    mid.*side = sb.min.*side > mb.min.*side + 1 || sb.max.*side > mb.max.*side - 1 ? lo.*side : hi.*side;
                }
                if (size.x >= size.y && size.x >= size.z) w.path.push_back({{lo.x, mid.y, mid.z}, {hi.x, mid.y, mid.z}});
                else if (size.y >= size.z) w.path.push_back({{mid.x, lo.y, mid.z}, {mid.x, hi.y, mid.z}});
                else w.path.push_back({{mid.x, mid.y, lo.z}, {mid.x, mid.y, hi.z}});
              }
              (void)m;
              Entity e;
              e.data = w;
              for (auto [opt, key] : {std::pair{"Size", "size"}, {"Below", "below"}, {"Type", "type"}, {"Site", "site"}, {"Around", "around"}})
                setProperty(e, key, a.opt(opt));
              c.created.push_back(add(c.doc(), e));
            }));

  // ---- cuts
  r.add(def("SteelFit", {"FitPartEnd"}, "Fit a part's end to a line: the end nearest the line moves to it",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("part")) return objectSpec("part", "Pick the part to fit", 1, {}, true);
              if (!a.has("from")) return pointSpec("from", "Pick the first point of the fitting line", false, 1, {});
              if (!a.has("to")) return pointSpec("to", "Pick the second point of the fitting line", false, 1, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              const ObjectId id = partAt(c, "part");
              const PartData p = *partOf(c.doc(), id);
              const Vec3 a = placeAt(c, "from"), b = placeAt(c, "to");
              Vec3 n = (b - a).cross(c.cplane().normal()).normalized();
              if (n.length() < 0.5) throw GeometryError("Pick two different points.");
              const parts::Frame f = memberFrame(p);
              const int end = nearerEnd(p, (a + b) * 0.5);
              const Vec3 out = end == 0 ? f.x * -1.0 : f.x;
              if (std::fabs(n.dot(out)) < 0.1) throw GeometryError("The line runs along the part.");
              if (n.dot(out) < 0) n = n * -1.0;
              parts::Cut cut;
              cut.kind = parts::Cut::Plane, cut.fitting = true, cut.atEnd = end, cut.point = a, cut.normal = n;
              // A new fitting at an end takes the place of the one before.
              Entity e = *entityOf(c.doc(), id);
              std::erase_if(e.as<PartData>()->cuts, [&](const Cut& k) { return k.owner == kNoObject && k.cut.fitting && k.cut.atEnd == end; });
              update(c.doc(), id, e);
              addCut(c.doc(), id, cut);
            }));
  r.add(def("SteelLineCut", {"LineCut"}, "Cut a part along a line, removing the side you pick",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("part")) return objectSpec("part", "Pick the part to cut", 1, {}, true);
              if (!a.has("from")) return pointSpec("from", "Pick the first point of the cut line", false, 1, {});
              if (!a.has("to")) return pointSpec("to", "Pick the second point of the cut line", false, 1, {});
              if (!a.has("side")) return pointSpec("side", "Pick the side to remove", false, 1, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Vec3 a = placeAt(c, "from"), b = placeAt(c, "to"), s = placeAt(c, "side");
              Vec3 n = (b - a).cross(c.cplane().normal()).normalized();
              if (n.length() < 0.5) throw GeometryError("Pick two different points.");
              if ((s - a).dot(n) < 0) n = n * -1.0;
              parts::Cut cut;
              cut.kind = parts::Cut::Plane, cut.point = a, cut.normal = n;
              addCut(c.doc(), partAt(c, "part"), cut);
            }));
  r.add(def("SteelPolygonCut", {"PolygonCut"}, "Cut a polygon out of a part",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("part")) return objectSpec("part", "Pick the part to cut", 1, {}, true);
              if (!a.has("pts")) return pointSpec("pts", "Pick the corners of the cut", true, 3, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              parts::Cut cut;
              cut.kind = parts::Cut::Prism;
              cut.outline = placesAt(c, "pts");
              cut.dir = c.cplane().normal();
              cut.from = -2000, cut.to = 2000;
              addCut(c.doc(), partAt(c, "part"), cut);
            }));
  r.add(def("SteelPartCut", {"PartCut"}, "Cut one part with another (its box in the cutter's own axes)",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{text("Clearance", "0"), OptionSpec::toggle("DeleteCutter", false, false)};
              if (!a.has("part")) return objectSpec("part", "Pick the part to cut", 1, o, true);
              if (!a.has("cutter")) return objectSpec("cutter", "Pick the cutting part", 1, o, true);
              return std::nullopt;
            },
            [](CommandContext& c) {
              const ObjectId id = partAt(c, "part"), with = partAt(c, "cutter");
              if (id == with) throw GeometryError("A part cannot cut itself.");
              const Entity e = *entityOf(c.doc(), with);
              const auto placed = placedParts(e);
              if (placed.empty()) throw GeometryError("The cutting part has no shape.");
              const double gap = toNumber(c.a().opt("Clearance"), "Clearance");
              for (auto& one : placed) {
                const BBox b = localBox(e);
                const parts::Frame& f = one.frame;
                parts::Cut cut;
                cut.kind = parts::Cut::Prism;
                cut.dir = f.z;
                cut.from = b.min.z - gap, cut.to = b.max.z + gap;
                cut.outline = {f.point({b.min.x - gap, b.min.y - gap, 0}), f.point({b.max.x + gap, b.min.y - gap, 0}),
                               f.point({b.max.x + gap, b.max.y + gap, 0}), f.point({b.min.x - gap, b.max.y + gap, 0})};
                addCut(c.doc(), id, cut);
              }
              if (c.a().on("DeleteCutter")) c.doc().remove(with);
            }));
  r.add(def("SteelChamfer", {"ChamferPlate"}, "Chamfer a plate's corner",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("part")) return objectSpec("part", "Pick the plate", 1, {}, true);
              if (!a.has("at")) return pointSpec("at", "Pick the corner", false, 1, {});
              if (!a.has("size")) return numberSpec("size", "Chamfer size", "20");
              return std::nullopt;
            },
            [](CommandContext& c) {
              const ObjectId id = partAt(c, "part");
              Entity e = *entityOf(c.doc(), id);
              PartData& p = *e.as<PartData>();
              if (p.form != PartData::PlateForm) throw GeometryError("Pick a plate.");
              const Vec3 q = placeAt(c, "at");
              std::size_t best = 0;
              for (std::size_t i = 1; i < p.points.size(); ++i)
                if ((p.points[i] - q).length() < (p.points[best] - q).length()) best = i;
              p.chamfers.resize(p.points.size(), 0);
              p.chamfers[best] = std::max(0.0, c.a().number("size"));
              update(c.doc(), id, e);
            }));
  r.add(def("SteelRemoveCuts", {}, "Remove the hand-made cuts and fittings of parts",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("parts")) return objectSpec("parts", "Pick the parts", 0, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              for (ObjectId id : partsAmong(c, "parts")) {
                const Entity* e = entityOf(c.doc(), id);
                if (!e->as<PartData>()) continue;
                Entity n = *e;
                std::erase_if(n.as<PartData>()->cuts, [](const Cut& k) { return k.owner == kNoObject; });
                update(c.doc(), id, n);
              }
            }));
  r.add(def("SteelSplit", {}, "Split a member at a point",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("part")) return objectSpec("part", "Pick the member to split", 1, {}, true);
              if (!a.has("at")) return pointSpec("at", "Pick the split point", false, 1, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              const ObjectId id = partAt(c, "part");
              Entity e = *entityOf(c.doc(), id);
              PartData& p = *e.as<PartData>();
              if (p.form != PartData::Beam || p.points.size() != 2) throw GeometryError("Straight members can be split.");
              const Vec3 d = p.points[1] - p.points[0];
              const double t = (placeAt(c, "at") - p.points[0]).dot(d) / d.dot(d);
              if (t < 0.01 || t > 0.99) throw GeometryError("Pick a point along the member.");
              const Vec3 m = p.points[0] + d * t;
              PartData q = p;
              p.points[1] = m, p.endOffset = {};
              q.points[0] = m, q.startOffset = {};
              q.partMark = {}, q.assemblyMark = {};
              std::erase_if(p.cuts, [](const Cut& k) { return k.cut.fitting && k.cut.atEnd == 1; });
              std::erase_if(q.cuts, [](const Cut& k) { return k.cut.fitting && k.cut.atEnd == 0; });
              update(c.doc(), id, e);
              const ObjectId far = addPart(c, q);
              // What holds the far half goes with it: a connection stays at the end it was made for.
              const auto moved = handOver(c.doc(), id, far, [&](const Vec3& at) { return (at - m).dot(d) > 0; });
              const auto went = [&](ObjectId owner) { return std::find(moved.begin(), moved.end(), owner) != moved.end(); };
              Entity near = *entityOf(c.doc(), id), other = *entityOf(c.doc(), far);
              std::erase_if(near.as<PartData>()->cuts, [&](const Cut& k) { return k.owner != kNoObject && went(k.owner); });
              std::erase_if(other.as<PartData>()->cuts, [&](const Cut& k) { return k.owner != kNoObject && !went(k.owner); });
              update(c.doc(), id, near);
              update(c.doc(), far, other);
            }));
  r.add(def("SteelCombine", {}, "Make two members in line into one",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("parts")) return objectSpec("parts", "Pick the two members", 2, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              const auto ids = partsAmong(c, "parts");
              if (ids.size() != 2) throw GeometryError("Pick two members.");
              Entity e = *entityOf(c.doc(), ids[0]);
              const PartData* q = partOf(c.doc(), ids[1]);
              PartData& p = *e.as<PartData>();
              if (!q || p.points.size() != 2 || q->points.size() != 2) throw GeometryError("Pick two straight members.");
              if (p.profile != q->profile || p.material != q->material)
                throw GeometryError("The two differ (" + p.profile + " " + p.material + ", " + q->profile + " " + q->material + "): only equal members make one.");
              const Vec3 d = (p.points[1] - p.points[0]).normalized();
              for (const Vec3& v : q->points) {
                const Vec3 off = v - p.points[0];
                if ((off - d * off.dot(d)).length() > 1) throw GeometryError("The two members are not in one line.");
              }
              std::vector<Vec3> all{p.points[0], p.points[1], q->points[0], q->points[1]};
              std::sort(all.begin(), all.end(), [&](const Vec3& a, const Vec3& b) { return a.dot(d) < b.dot(d); });
              // The ends that stay keep their offsets and hand-made fittings; what was cut where the two met goes.
              const PartData one = p;
              const bool along = (q->points[1] - q->points[0]).dot(d) > 0;
              std::vector<Cut> cuts;
              for (int end : {0, 1}) {
                const Vec3& at = end ? all.back() : all.front();
                const bool own = (at - one.points[std::size_t(end)]).length() < 1e-6;
                const int theirs = along ? end : 1 - end;
                const PartData& from = own ? one : *q;
                const int i = own ? end : theirs;
                Vec3 offset = i ? from.endOffset : from.startOffset;
                if (!own && !along) offset.x = -offset.x;
                (end ? p.endOffset : p.startOffset) = offset;
                for (Cut k : from.cuts)
                  if (k.owner == kNoObject && k.cut.fitting && k.cut.atEnd == i) k.cut.atEnd = end, cuts.push_back(k);
              }
              for (const PartData* from : {&one, q})
                for (const Cut& k : from->cuts)
                  if (k.owner == kNoObject && !k.cut.fitting) cuts.push_back(k);
              p.cuts = cuts;
              p.points = {all.front(), all.back()};
              // A splice between the two has nothing left to join.
              for (ObjectId id : steelObjects(c.doc())) {
                const Entity* x = entityOf(c.doc(), id);
                const JointData* j = x ? x->as<JointData>() : nullptr;
                if (!j) continue;
                const auto in = [&](ObjectId part) { return std::find(j->inputs.begin(), j->inputs.end(), part) != j->inputs.end(); };
                if (in(ids[0]) && in(ids[1])) c.doc().remove(id);
              }
              handOver(c.doc(), ids[1], ids[0], [](const Vec3&) { return true; });
              update(c.doc(), ids[0], e);
              c.doc().remove(ids[1]);
            }));
  r.add(def("SteelSwapEnds", {}, "Swap the start and end of members",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("parts")) return objectSpec("parts", "Pick members", 0, {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              for (ObjectId id : partsAmong(c, "parts")) {
                const Entity* e = entityOf(c.doc(), id);
                if (!e->as<PartData>() || e->as<PartData>()->form != PartData::Beam) continue;
                Entity n = *e;
                PartData& p = *n.as<PartData>();
                std::reverse(p.points.begin(), p.points.end());
                std::swap(p.startOffset, p.endOffset);
                if (p.position.plane == OnPlane::Left) p.position.plane = OnPlane::Right;
                else if (p.position.plane == OnPlane::Right) p.position.plane = OnPlane::Left;
                for (auto& k : p.cuts)
                  if (k.cut.atEnd >= 0) k.cut.atEnd = 1 - k.cut.atEnd;
                update(c.doc(), id, n);
              }
            }));

  // ---- numbering
  auto tellNumbers = [](CommandContext& c, const NumberResult& n, bool preview) {
    std::ostringstream os;
    for (const NumberChange& k : n.changes) {
      const Entity* e = entityOf(c.doc(), k.id);
      os << (k.assembly ? "assembly " : "part ") << "#" << k.id << " " << e->as<PartData>()->profile << ": "
         << (k.before.empty() ? "-" : k.before) << " -> " << (k.after.empty() ? "-" : k.after) << "\n";
    }
    os << (preview ? "Would give " : "") << n.partMarks << " part marks and " << n.assemblyMarks << " assembly marks";
    c.resultMessage = os.str();
  };
  r.add(def("NumberModified", {"Numbering", "SteelNumber"}, "Number every part and assembly that is new or changed",
            [](const Answers&) -> std::optional<InputSpec> { return std::nullopt; },
            [tellNumbers](CommandContext& c) { tellNumbers(c, number(c.doc()), false); }));
  r.add(def("NumberSelected", {}, "Number the picked parts only",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("objects")) return anySteel("objects", "Pick parts to number", {});
              return std::nullopt;
            },
            [tellNumbers](CommandContext& c) { tellNumbers(c, number(c.doc(), partsAmong(c, "objects")), false); }));
  r.add(def("NumberPreview", {}, "Show what numbering would change, without changing it",
            [](const Answers&) -> std::optional<InputSpec> { return std::nullopt; },
            [tellNumbers](CommandContext& c) { tellNumbers(c, number(c.doc(), {}, true), true); }, false));
  r.add(def("ChangeNumber", {}, "Give a part's mark (and its equals) another number. Assembly=Yes for the assembly mark",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{OptionSpec::toggle("Assembly", false, false)};
              if (!a.has("object")) return objectSpec("object", "Pick a numbered part", 1, o);
              if (!a.has("number")) return numberSpec("number", "New number", "1", o);
              return std::nullopt;
            },
            [](CommandContext& c) {
              changeNumber(c.doc(), partAt(c, "object"), int(c.a().number("number")), c.a().on("Assembly"));
            }));
  r.add(def("ClearNumbers", {}, "Take all marks off and forget the numbers used",
            [](const Answers&) -> std::optional<InputSpec> { return std::nullopt; },
            [](CommandContext& c) { clearNumbers(c.doc()); }));
  r.add(def("NumberingSettings", {}, "Numbering settings: tolerance, separator, holes, name, welds, bolts, reuseOld, beamOrientation, columnOrientation",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("key")) return textSpec("key", "Setting", "tolerance");
              if (!a.has("value")) return textSpec("value", "Value", "");
              return std::nullopt;
            },
            [](CommandContext& c) {
              Project pr = project(c.doc());
              NumberingSettings& s = pr.numbering;
              std::string key = c.a().text("key");
              for (char& ch : key) ch = char(std::tolower(static_cast<unsigned char>(ch)));
              const std::string v = c.a().text("value");
              const bool yes = v == "1" || v == "yes" || v == "Yes" || v == "true" || v == "on";
              if (key == "tolerance") s.tolerance = std::clamp(std::atof(v.c_str()), 0.01, 50.0);
              else if (key == "separator") s.separator = v;
              else if (key == "holes") s.holes = yes;
              else if (key == "name") s.name = yes;
              else if (key == "welds") s.welds = yes;
              else if (key == "bolts") s.bolts = yes;
              else if (key == "reuseold") s.reuseOld = yes;
              else if (key == "beamorientation") s.beamOrientation = yes;
              else if (key == "columnorientation") s.columnOrientation = yes;
              else throw GeometryError("No numbering setting '" + c.a().text("key") + "'.");
              setProject(c.doc(), pr);
            }));

  // ---- cutting files and reports
  auto writeFiles = [](const std::vector<OutputFile>& files, const std::string& folder, const char* what) {
    namespace fs = std::filesystem;
    if (files.empty()) throw GeometryError(std::string("There are no ") + what + " to write.");
    const fs::path dir = folder;
    fs::create_directories(dir);
    for (const OutputFile& f : files) {
      work::check();
      std::ofstream out(dir / f.name, std::ios::binary);
      out.write(f.text.data(), std::streamsize(f.text.size()));
      if (!out.good()) throw GeometryError("Could not write " + (dir / f.name).string());
    }
    return "Wrote " + std::to_string(files.size()) + " " + what + " to " + folder;
  };
  r.add(def("ExportNC", {"NCFiles", "CreateNCFiles"}, "Write DSTV cutting files (.nc1), one for each part mark",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("folder")) return textSpec("folder", "Folder for the files", "NC_Files");
              return std::nullopt;
            },
            [writeFiles](CommandContext& c) {
              const std::string folder = inOutputFolder(c.a().text("folder"));
              c.resultMessage = later::write(c.doc(), "Writing the NC files", [=](const Document& d) { return writeFiles(ncFiles(d), folder, "NC files"); });
            }, false));
  r.add(def("ExportPlateDXF", {"PlateDXF"}, "Write the outline of each plate mark as a DXF file",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("folder")) return textSpec("folder", "Folder for the files", "Plates");
              return std::nullopt;
            },
            [writeFiles](CommandContext& c) {
              const std::string folder = inOutputFolder(c.a().text("folder"));
              c.resultMessage = later::write(c.doc(), "Writing the plate DXF files", [=](const Document& d) { return writeFiles(plateDxfFiles(d), folder, "plate DXF files"); });
            }, false));
  r.add(def("SteelReport", {"Report"}, "A list from the model: assembly, assemblyparts, part, material, bolt, weld, connection, drawing. File=list.csv writes it",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("kind")) {
                InputSpec s = textSpec("kind", "Report (assembly, part, material, bolt, weld, connection, drawing)", "assembly");
                s.options = {once("File", "")};
                return s;
              }
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Table t = report(c.doc(), c.a().text("kind"));
              const std::string file = c.a().opt("File").empty() ? "" : inOutputFolder(c.a().opt("File"));
              if (file.empty()) {
                c.resultMessage = t.text();
                return;
              }
              std::ofstream out(std::filesystem::path(file), std::ios::binary);
              out << t.csv();
              if (!out.good()) throw GeometryError("Could not write " + file);
              c.resultMessage = "Wrote " + std::to_string(t.rows.size()) + " rows to " + file;
            }, false));

  // ---- drawings
  auto idList = [](const std::string& s) {
    std::vector<int> out;
    std::string word;
    std::istringstream in(s);
    while (std::getline(in, word, ','))
      if (!word.empty() && word != "all" && word != "All") out.push_back(std::atoi(word.c_str()));
    return out;
  };
  r.add(def("SteelCreateDrawings", {"CreateDrawings"}, "Make drawings: W single parts, A assemblies, J connections, G plans and elevations",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("type")) {
                InputSpec s = textSpec("type", "Drawing type: W, A, J, G or All", "All");
                s.options = {OptionSpec::toggle("Selected", false, false)};
                return s;
              }
              return std::nullopt;
            },
            [](CommandContext& c) {
              std::string type = c.a().text("type");
              for (char& ch : type) ch = char(std::toupper(static_cast<unsigned char>(ch)));
              std::vector<ObjectId> only;
              if (c.a().on("Selected")) {
                for (ObjectId id : c.doc().selection())
                  if (entityOf(c.doc(), id)) only.push_back(id);
                if (only.empty()) throw GeometryError("Select steel objects first.");
              }
              std::size_t n = 0;
              std::string skipped;
              if (type == "ALL")
                for (char t : {'W', 'A', 'J', 'G'}) {
                  try {
                    n += createDrawings(c.doc(), t, only).size();
                  } catch (const std::exception& e) {
                    if (std::string(e.what()) != "There is nothing to draw.") skipped = e.what();
                  }
                }
              else if (type.size() == 1) n = createDrawings(c.doc(), type[0], only).size();
              else throw GeometryError("Drawing type: W, A, J, G or All.");
              c.resultMessage = std::to_string(n) + (n == 1 ? " drawing" : " drawings") + (skipped.empty() ? "" : ". " + skipped);
            }));
  r.add(def("SteelDrawings", {"DrawingList", "DocumentManager"}, "List the drawings and whether they are up to date",
            [](const Answers&) -> std::optional<InputSpec> { return std::nullopt; },
            [](CommandContext& c) {
              const Project pr = project(c.doc());
              std::ostringstream os;
              for (const DrawingRecord& d : pr.drawings)
                os << d.id << "  " << d.type << "  " << d.mark << "  " << d.name << "  " << drawingState(c.doc(), d)
                   << (d.issued ? "  issued rev " + d.revision : "") << "\n";
              os << pr.drawings.size() << (pr.drawings.size() == 1 ? " drawing" : " drawings");
              c.resultMessage = os.str();
            },
            false));
  r.add(def("SteelExportDrawings", {"ExportDrawings", "PrintDrawings"}, "Write drawings as pdf, dxf or svg. Drawings: all, or numbers like 1,3",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("folder")) {
                InputSpec s = textSpec("folder", "Folder for the drawings", "Drawings");
                s.options = {list("Format", {"pdf", "dxf", "svg", "png"}, "pdf"), once("Drawings", "all")};
                return s;
              }
              return std::nullopt;
            },
            [idList](CommandContext& c) {
              const std::vector<int> ids = idList(c.a().opt("Drawings"));
              const std::string folder = inOutputFolder(c.a().text("folder")), format = c.a().opt("Format");
              const auto make = [=](const Document& d) {
                const auto files = exportDrawings(d, ids, folder, format);
                return "Wrote " + std::to_string(files.size()) + (files.size() == 1 ? " drawing to " : " drawings to ") + folder;
              };
              // Pictures may be drawn by the graphics card, which belongs to the window.
              c.resultMessage = format == "png" ? make(c.doc()) : later::write(c.doc(), "Writing the drawings", make);
            },
            false));
  r.add(def("SteelDeleteDrawings", {}, "Delete drawings by number (locked ones stay)",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("numbers")) return textSpec("numbers", "Drawing numbers, like 1,3, or all", "");
              return std::nullopt;
            },
            [idList](CommandContext& c) {
              std::vector<int> ids = idList(c.a().text("numbers"));
              if (ids.empty())
                for (const auto& d : project(c.doc()).drawings) ids.push_back(d.id);
              deleteDrawings(c.doc(), ids);
            }));
  r.add(def("SteelIssueDrawings", {"IssueDrawings"}, "Mark drawings as issued, with a revision",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("numbers")) return textSpec("numbers", "Drawing numbers, or all", "all");
              if (!a.has("revision")) return textSpec("revision", "Revision", "A");
              return std::nullopt;
            },
            [idList](CommandContext& c) { issueDrawings(c.doc(), idList(c.a().text("numbers")), c.a().text("revision")); }));

  // ---- properties
  r.add(def("SteelModify", {"SModify"}, "Change properties of steel objects: SteelModify ids key value",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("objects")) return anySteel("objects", "Pick steel objects", {});
              if (!a.has("key")) return textSpec("key", "Property (profile, material, class, name...)", "profile");
              if (!a.has("value")) return textSpec("value", "Value", "");
              return std::nullopt;
            },
            [](CommandContext& c) {
              const std::string key = c.a().text("key"), value = c.a().text("value");
              int changed = 0;
              for (ObjectId id : partsAmong(c, "objects")) {
                Entity e = *entityOf(c.doc(), id);
                if (!setProperty(e, key, value)) continue;
                ++changed;
                if (!(e == *entityOf(c.doc(), id))) update(c.doc(), id, e);
              }
              if (!changed) throw GeometryError("None of those has a property '" + key + "'.");
              c.resultMessage = std::to_string(changed) + " changed";
            }));

  // ---- components
  r.add(def("SteelConnect", {"SConnect"}, "Connection component by number: main part, then secondaries. Set=tp:12;rows:3",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{once("Set", ""), once("Settings", "")};
              if (!a.has("number")) return numberSpec("number", "Component number (144 end plate, 146 shear plate, 141 clip angle...)", "144", o);
              if (!a.has("main")) return objectSpec("main", "Pick the main part", 1, o, true);
              if (!a.has("secondary")) {
                const ComponentDef* cd = componentByNumber(int(a.number("number")));
                const int many = cd ? cd->maxSecondaries : 1;
                return objectSpec("secondary", many == 1 ? "Pick the secondary part" : "Pick the secondary parts",
                                  many == 1 ? 1 : many, o, true);
              }
              return std::nullopt;
            },
            [](CommandContext& c) { jointCommandRun(c, false); }));
  r.add(def("SteelDetail", {"SDetail"}, "Detail component by number: a part, then a point (1004 base plate, 1003 stiffeners, 1002 cap)",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{once("Set", ""), once("Settings", "")};
              if (!a.has("number")) return numberSpec("number", "Component number (1004 base plate, 1003 stiffeners, 1002 cap plate)", "1004", o);
              if (!a.has("part")) return objectSpec("part", "Pick the part", 1, o, true);
              if (!a.has("at")) return pointSpec("at", "Pick the position on the part", false, 1, o);
              return std::nullopt;
            },
            [](CommandContext& c) { jointCommandRun(c, true); }));
  r.add(def("SteelAutoConnect", {"AutoConnection"}, "Connect the open ends of beams: end plate on columns, shear plate on beams, splice in line",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (a.has("objects")) return std::nullopt;
              InputSpec s = anySteel("objects", "Pick the beams to connect. Enter for all", {});
              s.minCount = 0;
              return s;
            },
            [](CommandContext& c) { autoConnect(c); }));
  {
    // Origin and destination, as Move asks them: the handles go by the difference. Several are
    // given as "start,end", and those of other pieces as "12:end".
    using Picked = std::vector<std::pair<ObjectId, Grip>>;
    auto grips = [](CommandContext& c) {
      const ObjectId first = partsAmong(c, "object").front();
      Picked out;
      const std::string all = c.a().text("handle") + ",";
      for (std::size_t from = 0, comma; (comma = all.find(',', from)) != std::string::npos; from = comma + 1) {
        std::string name = all.substr(from, comma - from);
        if (name.empty()) continue;
        ObjectId id = first;
        if (const auto colon = name.find(':'); colon != std::string::npos)
          id = ObjectId(std::stoul(name.substr(0, colon))), name = name.substr(colon + 1);
        const Entity* e = entityOf(c.doc(), id);
        if (!e) throw GeometryError("Object " + std::to_string(id) + " is not a steel piece.");
        const auto has = handlesOf(*e, true);
        const auto g = std::find_if(has.begin(), has.end(), [&](const Grip& x) { return x.name == name; });
        if (g == has.end()) moveHandle(*e, name, {});  // throws with the reason
        if (g == has.end()) throw GeometryError("It has no such handle.");
        out.push_back({id, *g});
      }
      if (out.empty()) throw GeometryError("Name a handle.");
      return out;
    };
    // The pieces as they would be. Handles of one piece are moved one after another, each
    // from where it was, so two ends moved together keep their distance.
    auto moved = [](CommandContext& c, const Picked& picked, const Vec3& by) {
      std::map<ObjectId, Entity> out;
      std::map<ObjectId, std::vector<const Grip*>> per;
      for (const auto& [id, g] : picked) per[id].push_back(&g);
      for (const auto& [id, list] : per) {
        const Entity& was = *entityOf(c.doc(), id);
        if (list.size() == 1) {
          out.emplace(id, moveHandle(was, list.front()->name, list.front()->at + by));
          continue;
        }
        std::vector<std::string> names;
        for (const Grip* g : list) names.push_back(g->name);
        Entity n = moveHandles(was, names, by);
        out.emplace(id, std::move(n));
      }
      return out;
    };
    CommandDef move = def("SteelMoveHandle", {"MoveHandle"}, "Move handles: start, end, p3, middle, edge2, origin",
                          [](const Answers& a) -> std::optional<InputSpec> {
                            if (!a.has("object")) return objectSpec("object", "Pick the part", 1, {}, false);
                            if (!a.has("handle")) return textSpec("handle", "Handle: start, end, p1, middle, edge1", "end");
                            if (!a.has("from")) return pointSpec("from", "Pick where to move from", false, 1, {});
                            if (!a.has("to")) return pointSpec("to", "Pick the new place", false, 1, {});
                            return std::nullopt;
                          },
                          [grips, moved](CommandContext& c) {
                            const auto all = moved(c, grips(c), placeAt(c, "to") - placeAt(c, "from"));
                            std::vector<ObjectId> ids;
                            for (const auto& [id, n] : all) update(c.doc(), id, n), ids.push_back(id);
                            c.doc().selectOnly(ids);
                          });
    // The piece's line as it would be, with its new length and how far the handle goes.
    move.preview = [grips, moved](CommandContext& c, CommandPreview& out) {
      if (!c.a().has("to")) return;
      const Vec3 by = placeAt(c, "to") - placeAt(c, "from");
      const Picked picked = grips(c);
      std::string text;
      for (const auto& [id, n] : moved(c, picked, by)) {
        if (const PartData* p = n.as<PartData>()) {
          const bool ring = p->form == PartData::PlateForm;
          for (std::size_t i = 0; i + (ring ? 0 : 1) < p->points.size(); ++i)
            out.lines.push_back({p->points[i], p->points[(i + 1) % p->points.size()]});
          if (!ring && p->points.size() == 2) text = "L " + std::to_string(std::llround((p->points[1] - p->points[0]).length())) + "   ";
        }
      }
      const Vec3 at = picked.front().second.at;
      out.lines.push_back({at, at + by});
      const double per = 1 / units::mm(c.doc());  // the lines are drawn in the model's unit
      for (auto& [from, to] : out.lines) from = from * per, to = to * per;
      char b[96];
      std::snprintf(b, sizeof b, "dx %.0f  dy %.0f  dz %.0f  (%.0f)", by.x, by.y, by.z, by.length());
      out.label = text + b;
    };
    r.add(std::move(move));
  }
  r.add(def("SteelExplode", {}, "Explode a component into its own plates, bolts and welds",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("objects")) return anySteel("objects", "Pick components or their objects", {});
              return std::nullopt;
            },
            [](CommandContext& c) {
              std::vector<ObjectId> joints;
              for (ObjectId id : partsAmong(c, "objects")) {
                const Entity* e = entityOf(c.doc(), id);
                const ObjectId j = e->as<JointData>() ? id : e->owner;
                if (j != kNoObject && std::find(joints.begin(), joints.end(), j) == joints.end()) joints.push_back(j);
              }
              if (joints.empty()) throw GeometryError("Pick a component.");
              for (ObjectId j : joints) {
                const JointData joint = *entityOf(c.doc(), j)->as<JointData>();
                for (ObjectId id : steelObjects(c.doc())) {
                  const Entity* e = entityOf(c.doc(), id);
                  if (e->owner != j) continue;
                  Entity n = *e;
                  n.owner = kNoObject, n.key.clear();
                  update(c.doc(), id, n);
                }
                for (ObjectId in : joint.inputs) {
                  const Entity* e = entityOf(c.doc(), in);
                  if (!e || !e->as<PartData>()) continue;
                  Entity n = *e;
                  for (auto& k : n.as<PartData>()->cuts)
                    if (k.owner == j) k.owner = kNoObject, k.key.clear();
                  update(c.doc(), in, n);
                }
                c.doc().remove(j);
              }
            }));
  r.add(def("SteelJointSettings", {"JointSettings"}, "Change components' settings in one step: Set=tp:12;rows:4, Settings=a saved name",
            [](const Answers& a) -> std::optional<InputSpec> {
              const std::vector<OptionSpec> o{once("Set", ""), once("Settings", "")};
              if (!a.has("objects")) return anySteel("objects", "Pick components or their objects", o);
              return std::nullopt;
            },
            [](CommandContext& c) {
              std::vector<ObjectId> joints;
              for (ObjectId id : partsAmong(c, "objects")) {
                const Entity* e = entityOf(c.doc(), id);
                const ObjectId j = e->as<JointData>() ? id : e->owner;
                if (j != kNoObject && std::find(joints.begin(), joints.end(), j) == joints.end()) joints.push_back(j);
              }
              if (joints.empty()) throw GeometryError("Pick a component.");
              const std::string saved = c.a().opt("Settings");
              const JointValues typed = jointValues(c.a().opt("Set"));
              if (saved.empty() && typed.empty()) throw GeometryError("Give Set=key:value;key:value or Settings=name.");
              int changed = 0;
              for (ObjectId id : joints) {
                Entity e = *entityOf(c.doc(), id);
                const int number = e.as<JointData>()->number;
                const ComponentDef* cd = componentByNumber(number);
                if (!cd) continue;
                // Saved settings stand for the whole dialog: what they leave blank goes back to the default.
                if (!saved.empty()) e.as<JointData>()->values.clear(), putValues(e, *cd, loadSettings("", c.doc(), number, saved));
                putValues(e, *cd, typed);
                if (!(e == *entityOf(c.doc(), id))) update(c.doc(), id, e), ++changed;
              }
              c.resultMessage = std::to_string(changed) + " of " + std::to_string(joints.size()) + " components changed";
            }));
  r.add(def("SteelSaveSettings", {}, "Keep a component's settings under a name, in the model",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("object")) return anySteel("object", "Pick a component", {});
              if (!a.has("name")) return textSpec("name", "Name for these settings", "");
              return std::nullopt;
            },
            [](CommandContext& c) {
              const Entity* e = entityOf(c.doc(), refObject(c.a().objects("object").front()));
              const Entity* j = e && !e->as<JointData>() && e->owner != kNoObject ? entityOf(c.doc(), e->owner) : e;
              if (!j || !j->as<JointData>()) throw GeometryError("Pick a component.");
              const std::string name = c.a().text("name");
              if (name.empty() || name == "standard") throw GeometryError("Give a name other than 'standard'.");
              rememberSettings(c.doc(), j->as<JointData>()->number, name, j->as<JointData>()->values);
            }));
  r.add(def("SteelProject", {}, "What the title blocks and cutting files say: Project=, Client=, Job=",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (a.has("ok")) return std::nullopt;
              InputSpec s = textSpec("ok", "Project details: set the options, then Enter", "ok");
              s.options = {text("Project", ""), text("Client", ""), text("Job", "")};
              return s;
            },
            [](CommandContext& c) {
              Project pr = project(c.doc());
              for (const auto& [option, key] : {std::pair{"Project", "project"}, {"Client", "client"}, {"Job", "job"}})
                if (const std::string v = c.a().opt(option); !v.empty()) pr.settings[key] = v;
              setProject(c.doc(), pr);
            }));
  r.add(def("SteelComponents", {}, "List the components and their numbers",
            [](const Answers&) -> std::optional<InputSpec> { return std::nullopt; },
            [](CommandContext& c) {
              std::ostringstream os;
              for (auto& d : components()) os << d.number << "  " << d.name << "  (" << d.group << "): " << d.picks << "\n";
              c.resultMessage = os.str();
            },
            false));
  // ---- assemblies
  r.add(def("SteelMakeAssembly", {"MakeAssembly"}, "Join parts to a main part's assembly (as workshop welds)",
            [](const Answers& a) -> std::optional<InputSpec> {
              if (!a.has("main")) return objectSpec("main", "Pick the main part", 1, {}, true);
              if (!a.has("others")) return objectSpec("others", "Pick the parts to add", 0, {}, true);
              return std::nullopt;
            },
            [](CommandContext& c) {
              WeldData w;
              w.main = partAt(c, "main");
              for (ObjectId id : c.a().objects("others"))
                if (refObject(id) != w.main && partOf(c.doc(), refObject(id))) w.others.push_back(refObject(id));
              if (w.others.empty()) throw GeometryError("Pick a part to add.");
              w.above = {0, 0, 0, 0}, w.below = {0, 0, 0, 0};
              Entity e;
              e.data = w;
              add(c.doc(), e, "ASSEMBLY LINK");
            }));
}

}  // namespace ak::steel
